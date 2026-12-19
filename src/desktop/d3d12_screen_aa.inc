std::size_t motionUploadBudget() const {
    if(!aaMotion_||!aaFrame_.motionView()||preflight_.meshes.size()>ScreenAaFrame::motionDrawBudget)return 0;
    std::size_t bytes=0;
    std::set<const SkinPose*> palettes;
    for(const auto& draw:preflight_.meshes) {
        if(!ScreenAaFrame::motionDrawEligible(draw)&&
           !(quality_.temporalReactiveMeshes&&ScreenAaFrame::reactiveDrawEligible(draw)))continue;
        bytes+=256;
        if(draw.skinPose&&palettes.insert(draw.skinPose.get()).second)
            bytes+=draw.skinPose->bones.size()*sizeof(BoneUniform)+256;
        if(bytes>ScreenAaFrame::motionUploadBudget)return 0;
    }
    return bytes;
}
ID3D12PipelineState* motionPipeline(bool skinned) {
    auto& cached=aaMotionPipelines_[skinned];
    if(!cached) {
        constexpr D3D12_INPUT_ELEMENT_DESC inputs[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,offsetof(Vertex,position),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDINDICES",0,DXGI_FORMAT_R32G32B32A32_UINT,1,offsetof(SkinVertex,joints),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,1,offsetof(SkinVertex,weights),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        auto p=fullPipeline();
        p.VS=skinned
            ?D3D12_SHADER_BYTECODE{d3d12_shaders::motionSkinVS,sizeof(d3d12_shaders::motionSkinVS)}
            :D3D12_SHADER_BYTECODE{d3d12_shaders::motionRigidVS,sizeof(d3d12_shaders::motionRigidVS)};
        p.PS={d3d12_shaders::motionPS,sizeof(d3d12_shaders::motionPS)};
        p.InputLayout={inputs,skinned?3u:1u};
        p.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;p.DSVFormat=DXGI_FORMAT_D32_FLOAT;
        p.DepthStencilState.DepthEnable=TRUE;p.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
        p.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_EQUAL;
        checked(device_->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&cached)),"Create motion vector pipeline");
    }
    return cached.Get();
}
void drawScreenMotion(Frame& frame,const SceneFrame& scene,const Mat4& projection,
                      const ResolvedRenderView& resolved,D3D12_CPU_DESCRIPTOR_HANDLE depthView) {
    const auto target=rtv(frameCount+13);
    const float zero[4]{};
    list_->ClearRenderTargetView(target,zero,0,nullptr);
    list_->OMSetRenderTargets(1,&target,FALSE,&depthView);
    const PixelViewport viewport{float(resolved.x),float(resolved.y),float(resolved.width),float(resolved.height)};
    std::map<const ScreenAaFrame::SkinMotion*,D3D12_GPU_VIRTUAL_ADDRESS> oldPalettes;
    for(const auto& draw:scene.meshes) {
        const bool reactive=quality_.temporalReactiveMeshes&&ScreenAaFrame::reactiveDrawEligible(draw);
        if(!reactive&&!ScreenAaFrame::motionDrawEligible(draw))continue;
        const auto mesh=meshes_.find(draw.mesh.get());
        if(mesh==meshes_.end())continue;
        const auto* current=draw.skinPose.get();
        const auto skin=skins_.find(current);
        if(current&&(skin==skins_.end()||skin->second.revision!=current->revision))continue;
        auto [motion,previous]=aaFrame_.motionDraw(draw,projection,viewport,{width_,height_});
        if(!aaFrame_.reuse)continue;
        auto vertexView=mesh->second.vb;
        if(reactive) {
            motion.previous={};
            if(draw.morphPose) {
                const auto morph=morphs_.find(draw.morphPose.get());
                if(morph==morphs_.end()||morph->second.revision!=draw.morphPose->revision)continue;
                vertexView={morph->second.image->GetGPUVirtualAddress(),
                            UINT(draw.morphPose->vertices.size()*sizeof(Vertex)),sizeof(Vertex)};
            }
        }
        struct MotionObject {Mat4 model,previous;std::array<float,4> scaleAndJitter;};
        const MotionObject object{motion.model,motion.previous,motion.scaleAndJitter};
        list_->SetGraphicsRootConstantBufferView(1,upload(frame,&object,sizeof(object)));
        if(current) {
            const auto address=skin->second.image->GetGPUVirtualAddress();
            auto old=address;
            if(previous&&previous->revision!=current->revision) {
                auto [it,inserted]=oldPalettes.try_emplace(previous.get());
                if(inserted)it->second=upload(frame,previous->bones.data(),previous->bones.size()*sizeof(BoneUniform));
                old=it->second;
            }
            list_->SetGraphicsRootShaderResourceView(10,address);
            list_->SetGraphicsRootShaderResourceView(23,old);
            list_->IASetVertexBuffers(1,1,&mesh->second.skinVb);
        }
        list_->IASetVertexBuffers(0,1,&vertexView);list_->IASetIndexBuffer(&mesh->second.ib);
        list_->SetPipelineState(motionPipeline(current!=nullptr));
        list_->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        ++(current?aaMotionSkinDraws_:aaMotionRigidDraws_);
    }
    aaMotionEncoded_=true;
}
void drawScreenAa(Frame& frame,UINT index) {
    if(!aaPipeline_) {
        auto p=fullPipeline();p.VS={d3d12_shaders::fullVS,sizeof(d3d12_shaders::fullVS)};
        p.PS={d3d12_shaders::screenAaPS,sizeof(d3d12_shaders::screenAaPS)};
        p.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;
        checked(device_->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&aaPipeline_)),"Create screen anti-aliasing pipeline");
    }
    const auto params=aaFrame_.parameters(aaOutput_,false,aaMotionEncoded_);
    list_->SetGraphicsRootConstantBufferView(8,upload(frame,params.data(),sizeof(params)));
    auto* target=targets_[index].Get();
    transition(*list_.Get(),target,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_RENDER_TARGET);
    transition(*list_.Get(),aaInput_.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    if(aaHistory_&&!aaHistoryInitialized_) {
        transition(*list_.Get(),aaHistory_.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        aaHistoryInitialized_=true;
    }
    if(aaMotionEncoded_)
        transition(*list_.Get(),aaMotion_.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    const auto first=reserveDescriptors(frame,3);
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};srv.Format=DXGI_FORMAT_R8G8B8A8_UNORM;srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;srv.Texture2D.MipLevels=1;
    device_->CreateShaderResourceView(aaInput_.Get(),&srv,srvCpu(frame,first));
    device_->CreateShaderResourceView(aaHistory_?aaHistory_.Get():aaInput_.Get(),&srv,srvCpu(frame,first+1));
    device_->CreateShaderResourceView(aaMotionEncoded_?aaMotion_.Get():aaInput_.Get(),&srv,srvCpu(frame,first+2));
    const auto dest=rtv(index);const D3D12_VIEWPORT viewport{0,0,float(aaOutput_.width),float(aaOutput_.height),0,1};
    const D3D12_RECT rect{0,0,LONG(aaOutput_.width),LONG(aaOutput_.height)};
    list_->RSSetViewports(1,&viewport);list_->RSSetScissorRects(1,&rect);list_->OMSetRenderTargets(1,&dest,FALSE,nullptr);
    list_->SetGraphicsRootDescriptorTable(9,srvGpu(frame,first));
    list_->SetGraphicsRootDescriptorTable(24,srvGpu(frame,first+2));
    auto* pipeline=aaPipeline_.Get();
#ifdef WEBENGINE_NEURAL_TAAU
    if(aaMode_==ScreenAntiAliasing::Taau) {
        prepareNeuralResolve(frame);
        if(neuralPipeline_) {
            list_->SetGraphicsRootShaderResourceView(25,neuralWeights_->GetGPUVirtualAddress());
            pipeline=neuralPipeline_.Get();
        }
    }
#endif
    list_->SetPipelineState(pipeline);list_->DrawInstanced(3,1,0,0);
    if(aaMotionEncoded_)
        transition(*list_.Get(),aaMotion_.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
    transition(*list_.Get(),aaInput_.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
    if(aaHistory_) {
        transition(*list_.Get(),target,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(*list_.Get(),aaHistory_.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
        list_->CopyResource(aaHistory_.Get(),target);
        transition(*list_.Get(),aaHistory_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(*list_.Get(),target,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
}
