// GPU hierarchy selection and depth occlusion for single-sample window World views.
static constexpr UINT maxCullCandidates=256,clusterTileSize=16;
static constexpr std::size_t clusterHierarchyUploadBudget=2*1024*1024;
static constexpr UINT maxHierarchyFeedbackWords=128*1024;
using ClusterDrawArgs=D3D12_DRAW_INDEXED_ARGUMENTS;
static_assert(sizeof(ClusterDrawArgs)==20);
struct alignas(16) ClusterCandidate {
    Mat4 projection;
    std::array<float,4> minimum,maximum;
    UINT firstIndex,indexCount,instanceCount,selectionIndex;
};
static_assert(sizeof(ClusterCandidate)==112);

struct ClusterCullPlan {
    std::vector<ClusterCandidate> candidates;
    std::vector<UINT> batches;
    std::uint64_t triangles=0;
};
struct alignas(16) ClusterHierarchyParameters {
    Mat4 clip,model;
    std::array<float,4> viewport;
    std::array<UINT,4> counts;
    float scale;
    UINT frustum,statsOffset,padding=0;
};
static_assert(sizeof(ClusterHierarchyParameters)==176);
struct ClusterHierarchyDispatch {
    std::vector<GpuHierarchyNode> nodes;
    std::vector<UINT> ready;
    std::vector<ClusterHierarchyParameters> parameters;
    std::size_t uploadBytes=0;
};
struct ClusterHierarchySample {
    std::vector<GpuHierarchyFeedbackSource> sources;
    ComponentId camera;
    std::uint64_t sceneIdentity=0,epoch=0;
    UINT firstWord=0;
};
struct ClusterCullFrame {
    ComPtr<ID3D12Resource> tiles,arguments,readback;
    ComPtr<ID3D12Resource> selection,feedback,feedbackReadback;
    std::vector<ClusterHierarchySample> hierarchySamples;
    std::uint64_t tileCapacity=0,candidateCount=0,triangles=0;
    std::size_t hierarchyUploadBytes=0;
    UINT viewCount=0,hierarchyWords=0,hierarchyPlans=0;
};
std::array<ClusterCullFrame,frameCount> clusterCullFrames_;
ComPtr<ID3D12RootSignature> clusterCullRoot_;
ComPtr<ID3D12PipelineState> clusterDepthPipeline_,clusterCullPipeline_,clusterHierarchyPipeline_;
ComPtr<ID3D12CommandSignature> clusterDrawSignature_;
std::uint64_t clusterCullSampleSerial_=0,clusterCullSampleTriangles_=0,clusterCullVisibleTriangles_=0;
std::uint64_t clusterCullCandidates_=0,clusterCullCandidateTriangles_=0;
std::uint64_t clusterHierarchyEpoch_=0,clusterHierarchySampleSerial_=0;
std::uint64_t clusterHierarchyVisited_=0,clusterHierarchySelected_=0,clusterHierarchyRequests_=0,clusterHierarchyFallback_=0;
UINT clusterHierarchyPlans_=0;

ClusterCullPlan planClusterCull(const RenderFrame& collected,std::span<const InstanceBatch> batches,const Mat4& viewProjection,bool hierarchy=false) const {
    ClusterCullPlan plan;
    for(UINT i=0;i<batches.size();++i) {
        const auto& batch=batches[i];
        if(!batch.clusterBounds.valid||!batch.indexCount||batch.instanceCount!=1)continue;
        const auto& draw=collected.instanceDraw(batch.firstInstance);
        if(draw.morphPose||draw.skinPose||draw.bend||draw.material.shader==MaterialShader::Water||draw.material.advanced.usesSceneInputs()) {
            if(batch.selectionIndex!=gpuHierarchyLeaf)return {};
            continue;
        }
        if(plan.candidates.size()==(hierarchy?gpuHierarchyMaxCandidates:maxCullCandidates))return {};
        const auto& minimum=batch.clusterBounds.minimum;
        const auto& maximum=batch.clusterBounds.maximum;
        plan.triangles+=batch.indexCount/3;
        plan.batches.push_back(i);
        plan.candidates.push_back({viewProjection*draw.model,
            {minimum.x,minimum.y,minimum.z,0},{maximum.x,maximum.y,maximum.z,0},
            batch.firstIndex,batch.indexCount,batch.instanceCount,batch.selectionIndex});
    }
    return plan;
}

bool prepareClusterHierarchy(const ClusterCullFrame& gpu,GpuHierarchyExpansion& expansion,const ClusterCullPlan& cull,
                             std::size_t uploadLimit,ClusterHierarchyDispatch& dispatch) const {
    if(cull.candidates.empty())return false;
    std::size_t nodeCount=0,feedbackWords=0;
    for(const auto& plan:expansion.plans) {
        nodeCount+=plan.nodes.size();
        feedbackWords+=plan.pageReady.size()+gpuHierarchyStatsWords;
    }
    const auto bytes=nodeCount*sizeof(GpuHierarchyNode)+feedbackWords*sizeof(UINT)+
        expansion.plans.size()*sizeof(ClusterHierarchyParameters)+cull.candidates.size()*sizeof(ClusterCandidate)+64;
    if(gpu.hierarchyWords+feedbackWords>maxHierarchyFeedbackWords||gpu.hierarchyUploadBytes+bytes>uploadLimit)return false;
    dispatch.nodes.reserve(nodeCount);dispatch.ready.reserve(feedbackWords);dispatch.parameters.reserve(expansion.plans.size());
    for(std::size_t i=0;i<expansion.plans.size();++i) {
        const auto& plan=expansion.plans[i];
        auto& source=expansion.sources[i];
        source.requestOffset=UINT(dispatch.ready.size());
        source.statsOffset=source.requestOffset+source.pageCount;
        dispatch.parameters.push_back({plan.clip,plan.model,plan.viewport,
            {UINT(plan.nodes.size()),source.pageCount,UINT(dispatch.nodes.size()),source.requestOffset},
            plan.scale,plan.frustumCulling?1u:0u,source.statsOffset});
        dispatch.nodes.insert(dispatch.nodes.end(),plan.nodes.begin(),plan.nodes.end());
        dispatch.ready.insert(dispatch.ready.end(),plan.pageReady.begin(),plan.pageReady.end());
        dispatch.ready.resize(dispatch.ready.size()+gpuHierarchyStatsWords);
    }
    dispatch.uploadBytes=bytes;
    return true;
}

void initializeClusterCull() {
    if(clusterDrawSignature_)return;
    const D3D12_DESCRIPTOR_RANGE depthRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
    std::array<D3D12_ROOT_PARAMETER,10> parameters{};
    parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[0].DescriptorTable={1,&depthRange};
    parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[1].Descriptor={1,0};
    for(UINT i=0;i<2;++i) {
        parameters[2+i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
        parameters[2+i].Descriptor={i,0};
    }
    parameters[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[4].Constants={0,0,6};
    for(UINT i=0;i<2;++i) {
        parameters[5+i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
        parameters[5+i].Descriptor={2+i,0};
    }
    for(UINT i=0;i<3;++i) {
        parameters[7+i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[7+i].Descriptor={2+i,0};
    }
    D3D12_ROOT_SIGNATURE_DESC rootDescription{};
    rootDescription.NumParameters=UINT(parameters.size());
    rootDescription.pParameters=parameters.data();
    ComPtr<ID3DBlob> rootBlob,errors;
    checked(D3D12SerializeRootSignature(&rootDescription,D3D_ROOT_SIGNATURE_VERSION_1,&rootBlob,&errors),"Serialize cluster culling root");
    checked(device_->CreateRootSignature(0,rootBlob->GetBufferPointer(),rootBlob->GetBufferSize(),IID_PPV_ARGS(&clusterCullRoot_)),"Create cluster culling root");
    D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
    pipeline.pRootSignature=clusterCullRoot_.Get();
    pipeline.CS={d3d12_shaders::clusterDepthCS,sizeof(d3d12_shaders::clusterDepthCS)};
    checked(device_->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&clusterDepthPipeline_)),"Create cluster depth pipeline");
    pipeline.CS={d3d12_shaders::clusterCullCS,sizeof(d3d12_shaders::clusterCullCS)};
    checked(device_->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&clusterCullPipeline_)),"Create cluster culling pipeline");
    pipeline.CS={d3d12_shaders::clusterHierarchyCS,sizeof(d3d12_shaders::clusterHierarchyCS)};
    checked(device_->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&clusterHierarchyPipeline_)),"Create cluster hierarchy pipeline");
    const D3D12_INDIRECT_ARGUMENT_DESC argument{D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED};
    D3D12_COMMAND_SIGNATURE_DESC command{};
    command.ByteStride=sizeof(ClusterDrawArgs);
    command.NumArgumentDescs=1;
    command.pArgumentDescs=&argument;
    checked(device_->CreateCommandSignature(&command,nullptr,IID_PPV_ARGS(&clusterDrawSignature_)),"Create cluster draw signature");
}

ComPtr<ID3D12Resource> clusterUav(std::uint64_t bytes,D3D12_RESOURCE_STATES state) {
    auto description=bufferDescription(bytes);
    description.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    const auto properties=heap(D3D12_HEAP_TYPE_DEFAULT);
    ComPtr<ID3D12Resource> resource;
    checked(device_->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&description,state,nullptr,IID_PPV_ARGS(&resource)),"Allocate GPU cluster buffer");
    return resource;
}

void pollClusterCull(ClusterCullFrame& gpu) {
    if(!gpu.viewCount)return;
    const auto bytes=gpu.candidateCount*sizeof(ClusterDrawArgs);
    const D3D12_RANGE read{0,SIZE_T(bytes)},noWrite{};
    void* data=nullptr;
    checked(gpu.readback->Map(0,&read,&data),"Read completed cluster arguments");
    const auto* commands=static_cast<const ClusterDrawArgs*>(data);
    clusterCullVisibleTriangles_=0;
    for(std::uint64_t i=0;i<gpu.candidateCount;++i)
        clusterCullVisibleTriangles_+=std::uint64_t(commands[i].IndexCountPerInstance/3)*commands[i].InstanceCount;
    gpu.readback->Unmap(0,&noWrite);
    ++clusterCullSampleSerial_;
    clusterCullSampleTriangles_=gpu.triangles;
    gpu.viewCount=0;
    gpu.candidateCount=gpu.triangles=0;
}

void invalidateClusterHierarchy() {
    ++clusterHierarchyEpoch_;
    clusterHierarchyPlans_=0;
    clusterHierarchySampleSerial_=0;
    clusterHierarchyVisited_=clusterHierarchySelected_=clusterHierarchyRequests_=clusterHierarchyFallback_=0;
}

void pollClusterHierarchy(ClusterCullFrame& gpu) {
    if(gpu.hierarchySamples.empty())return;
    const D3D12_RANGE read{0,SIZE_T(gpu.hierarchyWords)*sizeof(UINT)},noWrite{};
    void* data=nullptr;
    checked(gpu.feedbackReadback->Map(0,&read,&data),"Read completed cluster hierarchy feedback");
    const auto* words=static_cast<const UINT*>(data);
    std::uint64_t visited=0,selected=0,requested=0,fallback=0;
    bool valid=false;
    for(const auto& sample:gpu.hierarchySamples) {
        if(!scene_||sample.epoch!=clusterHierarchyEpoch_||sample.sceneIdentity!=scene_->runtimeIdentity())continue;
        const auto* camera=dynamic_cast<const CameraComponent*>(scene_->findComponent(sample.camera));
        if(!camera||!camera->active()||!std::any_of(views_.views().begin(),views_.views().end(),
            [camera](const auto& view){return view.camera==camera&&!view.target;}))continue;
        valid=true;
        const auto* viewWords=words+sample.firstWord;
        for(const auto& source:sample.sources) {
            const auto* stats=viewWords+source.statsOffset;
            visited+=stats[0];selected+=stats[1];requested+=stats[2];fallback+=stats[3];
            const auto stream=source.stream.lock();
            const auto* owner=dynamic_cast<const MeshComponent*>(scene_->findComponent(source.component));
            if(!stream||!owner||!owner->enabled||!owner->mesh||owner->mesh!=source.sourceMesh.lock()||owner->mesh->clusterStream!=stream)continue;
            for(UINT page=1;page<source.pageCount;++page) {
                const auto priority=viewWords[source.requestOffset+page];
                if(priority)stream->demand(page,double(priority)/256.0,source.generation);
            }
        }
    }
    gpu.feedbackReadback->Unmap(0,&noWrite);
    if(valid) {
        clusterHierarchyVisited_=visited;clusterHierarchySelected_=selected;
        clusterHierarchyRequests_=requested;clusterHierarchyFallback_=fallback;
        ++clusterHierarchySampleSerial_;
    }
    gpu.hierarchySamples.clear();gpu.hierarchyWords=gpu.hierarchyPlans=0;gpu.hierarchyUploadBytes=0;
}

void dispatchClusterHierarchy(Frame& frame,ClusterCullFrame& gpu,const ClusterHierarchyDispatch& hierarchy,
                              std::vector<GpuHierarchyFeedbackSource> sources,ComponentId camera) {
    constexpr auto capacity=std::uint64_t(maxHierarchyFeedbackWords)*sizeof(UINT);
    if(!gpu.feedback)gpu.feedback=clusterUav(capacity,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    if(!gpu.feedbackReadback)gpu.feedbackReadback=buffer(capacity,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    const auto bytes=hierarchy.ready.size()*sizeof(UINT);
    list_->SetComputeRootUnorderedAccessView(6,gpu.feedback->GetGPUVirtualAddress());
    list_->SetComputeRootShaderResourceView(7,upload(frame,hierarchy.nodes.data(),hierarchy.nodes.size()*sizeof(GpuHierarchyNode),16));
    list_->SetComputeRootShaderResourceView(8,upload(frame,hierarchy.ready.data(),bytes,16));
    list_->SetComputeRootShaderResourceView(9,upload(frame,hierarchy.parameters.data(),hierarchy.parameters.size()*sizeof(ClusterHierarchyParameters),16));

    D3D12_RESOURCE_BARRIER selectionBarrier{};
    selectionBarrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;
    selectionBarrier.UAV.pResource=gpu.selection.Get();
    list_->ResourceBarrier(1,&selectionBarrier);
    list_->SetPipelineState(clusterHierarchyPipeline_.Get());
    list_->Dispatch(UINT(hierarchy.parameters.size()),1,1);
    list_->ResourceBarrier(1,&selectionBarrier);
    transition(*list_.Get(),gpu.feedback.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    list_->CopyBufferRegion(gpu.feedbackReadback.Get(),std::uint64_t(gpu.hierarchyWords)*sizeof(UINT),gpu.feedback.Get(),0,bytes);
    transition(*list_.Get(),gpu.feedback.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    gpu.hierarchySamples.push_back({std::move(sources),camera,scene_->runtimeIdentity(),clusterHierarchyEpoch_,gpu.hierarchyWords});
    gpu.hierarchyWords+=UINT(hierarchy.ready.size());
    gpu.hierarchyPlans+=UINT(hierarchy.parameters.size());
    gpu.hierarchyUploadBytes+=hierarchy.uploadBytes;
}

ID3D12Resource* dispatchClusterCull(Frame& frame,ClusterCullFrame& gpu,const ClusterCullPlan& plan,const ResolvedRenderView& view,
                                  const ClusterHierarchyDispatch& hierarchy,std::vector<GpuHierarchyFeedbackSource> sources,ComponentId camera) {
    initializeClusterCull();
    const UINT tilesWide=(view.width+clusterTileSize-1)/clusterTileSize;
    const UINT tilesHigh=(view.height+clusterTileSize-1)/clusterTileSize;
    const auto tileBytes=std::uint64_t(tilesWide)*tilesHigh*sizeof(float);
    if(tileBytes>gpu.tileCapacity) {
        if(gpu.tiles)frame.retained.push_back(gpu.tiles);
        gpu.tiles=clusterUav(tileBytes,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        gpu.tileCapacity=tileBytes;
    }
    constexpr auto argumentCapacity=gpuHierarchyMaxCandidates*sizeof(ClusterDrawArgs);
    if(!gpu.arguments)gpu.arguments=clusterUav(argumentCapacity,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
    if(!gpu.readback)gpu.readback=buffer(argumentCapacity*viewFrames_.size(),D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    if(!gpu.selection)gpu.selection=clusterUav(gpuHierarchyMaxCandidates*sizeof(UINT),D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

    const std::array constants{view.x,view.y,view.width,view.height,tilesWide,UINT(plan.candidates.size())};
    const auto slot=reserveDescriptors(frame,1);
    imageView(frame,slot,depth_.Get(),DXGI_FORMAT_R32_FLOAT);
    const auto input=upload(frame,plan.candidates.data(),plan.candidates.size()*sizeof(ClusterCandidate),16);
    list_->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
    transition(*list_.Get(),depth_.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    transition(*list_.Get(),gpu.arguments.Get(),D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    list_->SetComputeRootSignature(clusterCullRoot_.Get());
    list_->SetComputeRootDescriptorTable(0,srvGpu(frame,slot));
    list_->SetComputeRootShaderResourceView(1,input);
    list_->SetComputeRootUnorderedAccessView(2,gpu.tiles->GetGPUVirtualAddress());
    list_->SetComputeRootUnorderedAccessView(3,gpu.arguments->GetGPUVirtualAddress());
    list_->SetComputeRoot32BitConstants(4,UINT(constants.size()),constants.data(),0);
    list_->SetComputeRootUnorderedAccessView(5,gpu.selection->GetGPUVirtualAddress());
    if(!hierarchy.parameters.empty())dispatchClusterHierarchy(frame,gpu,hierarchy,std::move(sources),camera);
    D3D12_RESOURCE_BARRIER tileBarrier{};
    tileBarrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;
    tileBarrier.UAV.pResource=gpu.tiles.Get();
    list_->ResourceBarrier(1,&tileBarrier);
    list_->SetPipelineState(clusterDepthPipeline_.Get());
    list_->Dispatch(tilesWide,tilesHigh,1);
    list_->ResourceBarrier(1,&tileBarrier);
    list_->SetPipelineState(clusterCullPipeline_.Get());
    list_->Dispatch((UINT(plan.candidates.size())+63)/64,1,1);
    transition(*list_.Get(),depth_.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    transition(*list_.Get(),gpu.arguments.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    list_->CopyBufferRegion(gpu.readback.Get(),gpu.candidateCount*sizeof(ClusterDrawArgs),gpu.arguments.Get(),0,
                            plan.candidates.size()*sizeof(ClusterDrawArgs));
    transition(*list_.Get(),gpu.arguments.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
    ++gpu.viewCount;
    gpu.candidateCount+=plan.candidates.size();
    gpu.triangles+=plan.triangles;
    return gpu.arguments.Get();
}
