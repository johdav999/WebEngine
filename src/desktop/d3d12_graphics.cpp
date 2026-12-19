#include "desktop_graphics.hpp"
#include "../render_preparation_work.hpp"
#include <chrono>
#include "../texture_upload.hpp"
#include "../texture_mip_residency.hpp"
#include "engine/render_frame.hpp"
#include "engine/cluster_stream.hpp"
#include "../gpu_hierarchy_plan.hpp"
#include "engine/mesh_instances.hpp"
#include "engine/fx_frame.hpp"
#include "engine/performance.hpp"
#include "engine/view_lighting.hpp"
#include "engine/performance_timeline.hpp"
#include "d3d12_shaders.hpp"
#include "../fog_grid.hpp"
#include "../cloud_render.hpp"
#include "../fog_light_cache.hpp"
#include "../fog_render.hpp"
#include "../lighting_zones_render.hpp"
#include "../diffuse_gi_gpu.hpp"
#include "../area_light_render.hpp"
#include "light_clusters.hpp"
#include "underwater_render.hpp"
#include "screen_reflections.hpp"
#include "screen_space_ao.hpp"
#include "screen_aa.hpp"
#include <Windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#ifdef WEBENGINE_NEURAL_TAAU
#include "temporal_linalg.hpp"
#include "temporal_scalar.hpp"
#endif
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <iomanip>
#include <locale>
#include <utility>

#include "../camera_lens_render.hpp"
namespace engine {
namespace {
using Microsoft::WRL::ComPtr;
void checked(HRESULT hr,const char* action) {
    if(FAILED(hr)){std::ostringstream s;s<<action<<" failed (0x"<<std::hex<<static_cast<unsigned long>(hr)<<')';if(hr==DXGI_ERROR_DEVICE_REMOVED||hr==DXGI_ERROR_DEVICE_RESET||hr==DXGI_ERROR_DEVICE_HUNG||hr==DXGI_ERROR_DRIVER_INTERNAL_ERROR)throw DesktopDeviceLost(s.str());throw std::runtime_error(s.str());}
}
std::string jsonString(std::string value){std::string out="\"";for(unsigned char c:value){if(c=='"'||c=='\\'){out+='\\';out+=c;}else if(c<32)out+=' ';else out+=c;}return out+'"';}
D3D12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE type){D3D12_HEAP_PROPERTIES p{};p.Type=type;p.CreationNodeMask=p.VisibleNodeMask=1;return p;}
// Zero is not a valid blend, comparison or stencil-operation enum. Initialize
// disabled state too: software drivers may compile it when creating a PSO.
D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDescription(){
    D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
    p.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS;
    p.DepthStencilState.StencilReadMask=D3D12_DEFAULT_STENCIL_READ_MASK;
    p.DepthStencilState.StencilWriteMask=D3D12_DEFAULT_STENCIL_WRITE_MASK;
    p.DepthStencilState.FrontFace=p.DepthStencilState.BackFace={D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS};
    for(auto& b:p.BlendState.RenderTarget){
        b.SrcBlend=b.SrcBlendAlpha=D3D12_BLEND_ONE;
        b.DestBlend=b.DestBlendAlpha=D3D12_BLEND_ZERO;
        b.BlendOp=b.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        b.LogicOp=D3D12_LOGIC_OP_NOOP;
        b.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    }
    return p;
}
D3D12_RESOURCE_DESC bufferDescription(std::uint64_t bytes){D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=bytes;d.Height=1;d.DepthOrArraySize=d.MipLevels=1;d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;return d;}
void transition(ID3D12GraphicsCommandList& list,ID3D12Resource* resource,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to,UINT subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={resource,subresource,from,to};list.ResourceBarrier(1,&b);}
using Float4=std::array<float,4>;
struct LightConstants {Float4 positionType,directionRange,colorIntensity,cone;};
LightConstants packLight(const SceneLight& light) {
    return {{light.position.x,light.position.y,light.position.z,float(light.type)},
            {light.direction.x,light.direction.y,light.direction.z,light.range},
            {light.color.x,light.color.y,light.color.z,light.intensity},lightShapeParameters(light)};
}
using ExtraClusteredLights=std::array<LightConstants,desktop_light_clusters::maxLights-8>;
constexpr std::size_t clusteredLightUploadBudget=sizeof(desktop_light_clusters::Grid::cells)+sizeof(ExtraClusteredLights)+512;
struct ShadowConstants {Mat4 matrix;Float4 options,selection;};
struct FrameConstants {Mat4 viewProjection;Float4 ambientCount;std::array<LightConstants,8> lights{};Float4 cameraEnvironment,environmentOptions;std::array<ShadowConstants,4> shadows{};Float4 forward;FogUniform fog;Float4 output;
    Float4 waterClock;Mat4 inverseViewProjection;Float4 viewport,extent;Mat4 reflectionViewProjection;Float4 reflectionPlane,reflectionOptions;WaterInteractionParameters interactions;LightingZoneConstants lightingZones;Float4 lightingZoneRotations;ReflectionProbeConstants reflectionProbe;CloudUniform cloud;
    Float4 clusteredViewport,clusteredViewDepth,clusteredDepthOptions;
};
struct SkyConstants {SkyUniform sky;Float4 output;};
struct ObjectConstants {Mat4 model,normal;Float4 tint,surface,emission,uv,options,maps;std::array<float,56> layers;std::array<float,28> water;std::array<float,36> advanced;Float4 windPlant;};
static_assert(sizeof(FrameConstants)==2944&&sizeof(LightConstants)==64&&sizeof(ObjectConstants)==720&&sizeof(SkyConstants)==800);

class D3D12Graphics final:public DesktopGraphics {
    static constexpr UINT frameCount=2,descriptorCount=65536;
    using TextureKey=std::tuple<const Texture*,TextureSemantic,bool,bool>; // RGBA-only, streamed material.
    struct SurfaceTarget {
        std::weak_ptr<const RenderSurface> source;
        ComPtr<ID3D12Resource> color,depth;
        ComPtr<ID3D12DescriptorHeap> rtv,dsv;
        bool captured=false;
    };
    using MaterialKey=std::tuple<std::array<const Texture*,9>,bool,bool,const SurfaceTarget*>;
    struct Frame {
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12Resource> upload;
        ComPtr<ID3D12DescriptorHeap> descriptors;
        unsigned char* mapped=nullptr;
        std::uint64_t fence=0;
        std::size_t used=0,capacity=0;
        UINT descriptorUsed=0;
        std::vector<ComPtr<ID3D12Resource>> retained;
        std::vector<std::shared_ptr<SurfaceTarget>> retainedSurfaces;
        std::map<TextureKey,UINT> textureSlots;
        std::map<MaterialKey,UINT> materialSlots;
    };
    struct GpuMesh {std::weak_ptr<const Mesh> source;ComPtr<ID3D12Resource> vertices,indices,skin;D3D12_VERTEX_BUFFER_VIEW vb{},skinVb{};D3D12_INDEX_BUFFER_VIEW ib{};UINT maxJoint=0;};
    template<class Source> struct PoseBuffer {std::weak_ptr<const Source> source;ComPtr<ID3D12Resource> image;std::size_t capacity=0;std::uint64_t revision=0;};
    struct GpuTexture {
        std::weak_ptr<const Texture> source;
        ComPtr<ID3D12Resource> image;
        DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
        bool compressed=false;
        std::uint64_t bytes=0;
        TextureMipRange mips;
        const CompressedTexture* variant=nullptr; // Borrowed only while source is locked.
        std::vector<TextureMip> generated;
    };
    struct GpuEnvironment {std::weak_ptr<const Environment> source;LightingZoneSources zoneSources;std::shared_ptr<const Environment> reflectionSource;std::array<ComPtr<ID3D12Resource>,3> images;UINT levels=0,cubeCount=1;};
    SDL_Window& window_;GuiSystem& gui_;
    Scene* scene_=nullptr;RenderViews views_;
    std::vector<ComponentId> viewCameraIds_;
    RenderQuality quality_;RenderCapabilities capabilities_;
    ComPtr<IDXGIFactory6> factory_;ComPtr<IDXGISwapChain3> swapchain_;
#ifdef WEBENGINE_NEURAL_TAAU
    ComPtr<ID3D12DeviceFactory> neuralFactory_;
    ComPtr<ID3D12PipelineState> neuralPipeline_;
    ComPtr<ID3D12Resource> neuralWeights_;
    std::string neuralRequest_,neuralStatus_="off";
    bool neuralAttempted_=false,neuralSdkDevice_=false;
#endif
    ComPtr<ID3D12Device> device_;ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12GraphicsCommandList> list_;ComPtr<ID3D12Fence> fence_;
    ComPtr<ID3D12DescriptorHeap> rtvs_,dsv_;
    std::array<ComPtr<ID3D12Resource>,frameCount> targets_;
    ComPtr<ID3D12Resource> depth_,msaaColor_,shadowMaps_,hdrColor_,bloom_;ComPtr<ID3D12RootSignature> root_;
    std::map<std::array<UINT,8>,ComPtr<ID3D12PipelineState>> meshPipelines_;
    std::map<const MeshBend*,PoseBuffer<MeshBend>> bends_;
    std::map<const MeshWindState*,PoseBuffer<MeshWindState>> winds_;
    std::uint64_t windUploadBytes_=0,bendUploadBytes_=0,windDraws_=0;
    ComPtr<ID3D12PipelineState> guiPipeline_;
    ComPtr<ID3D12PipelineState> bloomPipeline_,compositePipeline_,meterPipeline_;
    std::array<ComPtr<ID3D12Resource>,2> meterTargets_;
    unsigned meterIndex_=0;
    bool meterValid_=false;
    ComPtr<ID3D12Resource> fogGrid_;
    ComPtr<ID3D12PipelineState> fogGridPipeline_;
    ComPtr<ID3D12PipelineState> cloudGridPipeline_,cloudShadowPipeline_;
    std::uint64_t cloudGridPasses_=0,cloudShadowPasses_=0;
    ComPtr<ID3D12Resource> fogLightCache_;
    ComPtr<ID3D12PipelineState> fogLightCachePipeline_;
    fog_light_cache::Cache fogLightCacheState_;
    std::uint64_t fogLightCacheBuilds_=0,fogLightCacheSlots_=0;
    std::map<std::array<UINT,4>,ComPtr<ID3D12PipelineState>> skyPipelines_;
    std::array<Frame,frameCount> frames_;
    std::map<const Mesh*,GpuMesh> meshes_;
    std::map<const SkinPose*,PoseBuffer<SkinPose>> skins_;
    std::map<const MorphPose*,PoseBuffer<MorphPose>> morphs_;
    std::map<TextureKey,GpuTexture> textures_;
    TextureMipRequests textureMipRequests_;
    TextureMipPromotionBudget textureMipPromotions_;
    MaterialTextureBudget materialTextureBudget_;
    GpuEnvironment environment_;
    ComPtr<ID3D12Resource> diffuseGiBuffer_;
    std::shared_ptr<const DiffuseGiSnapshot> diffuseGiSource_;
    std::array<RenderFrame,32> viewFrames_;
    std::array<ViewLightSelection,32> lightSelection_;
    ViewLighting reportedLighting_;
    FxFrame transparent_;
    template<class T> struct FxStream {ComPtr<ID3D12Resource> image;std::size_t capacity=0;std::vector<T> shadow;};
    std::array<FxStream<ParticleInstance>,32> particleStreams_;
    std::array<FxStream<RibbonVertex>,32> ribbonStreams_;
    std::map<std::array<UINT,4>,ComPtr<ID3D12PipelineState>> fxPipelines_;
    std::size_t fxUploadBudget_=0;
    std::uint64_t particles_=0,meshParticles_=0,particleDraws_=0,trailDraws_=0,trailSegments_=0,particleUploadBytes_=0,trailUploadBytes_=0;
    SceneFrame preflight_;
    std::vector<ResolvedRenderView> resolved_;
    std::vector<ResolvedRenderView> drawViews_;
    std::map<const RenderSurface*,std::shared_ptr<SurfaceTarget>> surfaceTargets_;
    std::vector<SurfaceTarget*> recordedSurfaces_;
    std::size_t surfacePasses_=0;
    bool surfacePass_=false;
    HANDLE event_=nullptr;
    UINT rtvStride_=0,srvStride_=0,dsvStride_=0,width_=0,height_=0,sampleCount_=1,shadowResolution_=0,shadowLayers_=0;
    RenderExtent aaOutput_{0,0};ScreenAntiAliasing aaMode_=ScreenAntiAliasing::Off;
    ScreenAaFrame aaFrame_;ComPtr<ID3D12Resource> aaInput_,aaHistory_;
    ComPtr<ID3D12PipelineState> aaPipeline_;bool aaHistoryInitialized_=false;
    ComPtr<ID3D12Resource> aaMotion_;
    std::array<ComPtr<ID3D12PipelineState>,2> aaMotionPipelines_;
    bool aaMotionEncoded_=false;
    std::uint32_t aaMotionRigidDraws_=0,aaMotionSkinDraws_=0;
    std::uint64_t nextFence_=0,presented_=0,generation_=0,draws_=0,triangles_=0,guiDraws_=0;
    std::uint64_t staticUploadBytes_=0;
    bool staticUploadsPending_=false;
    std::shared_ptr<RenderPreparationWork> renderPreparation_;
    std::weak_ptr<RenderPreparationWork> preparationFenceOwner_;
    std::shared_ptr<const int> preparationDevice_;
    std::uint64_t preparationFence_=0,preparationEpoch_=0;
    std::string error_,adapter_,captureError_;
    bool initialized_=false,debug_=false;
    bool shadowsEnabled_=true;
    bool hdr_=false,hdrMsaa_=false;
    std::uint64_t skyDraws_=0,postPasses_=0,bloomPasses_=0;
    std::uint64_t shadowDraws_=0,shadowPasses_=0,shadowTriangles_=0,fogGridPasses_=0;
    std::uint64_t skinnedDraws_=0,morphDraws_=0,skinUploads_=0,morphUploads_=0,skinUploadBytes_=0,morphUploadBytes_=0;
    std::uint64_t layeredDraws_=0,cameraLodParts_=0,shadowLodParts_=0,shadowCulledParts_=0;
    WaterInteractions waterInteractions_;
    double waterTime_=0;
    ComPtr<ID3D12Resource> waterScene_,waterColor_,waterDepth_,reflectionColor_,reflectionDepth_;
    std::map<std::array<UINT,3>,ComPtr<ID3D12PipelineState>> waterPipelines_;
    UINT waterWidth_=0,waterHeight_=0,reflectionWidth_=0,reflectionHeight_=0,waterSamples_=0;
    bool waterCapture_=false,waterHdr_=false,waterDirty_=false,reflectionPass_=false;
    std::uint64_t waterDraws_=0,waterSnapshots_=0,reflectionPasses_=0,reflectionDraws_=0,reflectionTriangles_=0,underwaterPasses_=0,waterPresentCopies_=0;
    std::uint64_t screenReflectionSnapshots_=0;
    std::uint64_t screenSpaceAmbientOcclusionPasses_=0;
    std::map<std::array<UINT,2>,ComPtr<ID3D12PipelineState>> screenSpaceAoPipelines_;
    std::uint64_t clusteredLightingViews_=0,clusteredAdditionalLights_=0;
    std::size_t deformationUploadBytes_=0;
    std::uint64_t textureUploadBytes_=0;
    ComPtr<ID3D12InfoQueue> debugQueue_;std::uint64_t checkedMessages_=0;
    std::filesystem::path capturePath_;
    ComPtr<ID3D12Resource> captureBuffer_;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT captureLayout_{};
    std::uint64_t captureFence_=0,captureBytes_=0;
    UINT captureWidth_=0,captureHeight_=0;
    struct ClipReadback {
        ComPtr<ID3D12Resource> buffer;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
        std::uint64_t fence=0, capacity=0, bytes=0;
        std::uint32_t width=0, height=0;
        bool bgra=false;
        ClipFrameCallback callback;
    };
    std::array<ClipReadback,clipReadbackSlots> clipSlots_;
    ClipFrameCallback requestedClip_;

    D3D12_CPU_DESCRIPTOR_HANDLE rtv(UINT index) const {auto h=rtvs_->GetCPUDescriptorHandleForHeapStart();h.ptr+=index*rtvStride_;return h;}
    void wait(std::uint64_t value) {
        checked(device_->GetDeviceRemovedReason(),"D3D12 fence device");
        if(!value||fence_->GetCompletedValue()>=value)return;
        checked(fence_->SetEventOnCompletion(value,event_),"Fence event");
        if(WaitForSingleObject(event_,10000)!=WAIT_OBJECT_0)throw std::runtime_error("D3D12 GPU fence wait timed out");
        checked(device_->GetDeviceRemovedReason(),"D3D12 device");
    }
    void idle(){if(!queue_||!fence_)return;checked(queue_->Signal(fence_.Get(),++nextFence_),"Queue idle signal");wait(nextFence_);}
    ComPtr<ID3D12Resource> buffer(std::uint64_t bytes,D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES state) {
        auto p=heap(type);auto d=bufferDescription(bytes);ComPtr<ID3D12Resource> result;
        checked(device_->CreateCommittedResource(&p,D3D12_HEAP_FLAG_NONE,&d,state,nullptr,IID_PPV_ARGS(&result)),"Create buffer");return result;
    }
    void bindDiffuseGi(Frame& frame) {
        const auto& source=scene_->diffuseGi();
        if(!diffuseGiBuffer_||source!=diffuseGiSource_) {
            const auto data=packDiffuseGi(source.get());
            auto bufferCandidate=buffer(sizeof(data),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
            const auto bytes=sizeof(data.metadata)+(source?source->probes.size()*sizeof(DiffuseGiProbe):0);
            void* mapped=nullptr;D3D12_RANGE unread{};
            checked(bufferCandidate->Map(0,&unread,&mapped),"Map diffuse GI probes");
            std::memcpy(mapped,&data,bytes);
            const D3D12_RANGE written{0,bytes};bufferCandidate->Unmap(0,&written);
            diffuseGiBuffer_=std::move(bufferCandidate);
            diffuseGiSource_=source;
        }
        frame.retained.push_back(diffuseGiBuffer_);
        list_->SetGraphicsRootConstantBufferView(18,diffuseGiBuffer_->GetGPUVirtualAddress());
    }
    static constexpr std::size_t frameUploadLimit=64*1024*1024;
    void prepareUpload(Frame& frame,std::size_t bytes) {
        if(bytes>frameUploadLimit)throw std::runtime_error("Direct D3D12 per-frame upload budget exceeded");
        if(frame.capacity>=bytes)return;
        if(frame.upload)frame.upload->Unmap(0,nullptr);
        frame.capacity=std::max(bytes,std::size_t(8*1024*1024));frame.upload=buffer(frame.capacity,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
        D3D12_RANGE empty{};checked(frame.upload->Map(0,&empty,reinterpret_cast<void**>(&frame.mapped)),"Map frame upload");
    }
    D3D12_GPU_VIRTUAL_ADDRESS upload(Frame& frame,const void* data,std::size_t bytes,std::size_t alignment=256) {
        const auto at=(frame.used+alignment-1)&~(alignment-1);
        if(at+bytes>frame.capacity)throw std::runtime_error("Direct D3D12 frame upload exhausted");
        std::memcpy(frame.mapped+at,data,bytes);frame.used=at+bytes;return frame.upload->GetGPUVirtualAddress()+at;
    }
    struct ClusterBindings {
        D3D12_GPU_VIRTUAL_ADDRESS masks=0,lights=0;
    };
    ClusterBindings uploadLightClusters(Frame& frame,FrameConstants& constants,const ViewLighting& selected,
                                       std::span<const SceneLight> lights,const CameraComponent& camera,
                                       const Mat4& projection,PixelViewport viewport) {
        namespace clusters=desktop_light_clusters;
        if(!quality_.d3d12ClusteredLighting) return {};
        const auto& view=camera.view();
        clusters::Grid grid(view,camera.nearPlane,camera.farPlane,camera.projectionMode()==ProjectionMode::Perspective);
        if(!grid.valid()) return {};
        const auto insert=[&](unsigned slot,const SceneLight& light){
            const double halfDiagonal=light.type==LightType::Rectangle?.5*std::hypot(double(light.areaSize.x),double(light.areaSize.y)):0;
            return grid.insert(slot,light.position,light.range+halfDiagonal,view,projection);
        };
        const auto primary=std::span(selected.lights).first(selected.lightCount);
        std::uint32_t directionalMask=0;
        for(unsigned i=0;i<primary.size();++i) {
            const auto& light=primary[i];
            if(light.type==LightType::Directional) directionalMask|=std::uint32_t(1)<<i;
            else insert(i,light);
        }
        for(auto& mask:grid.cells) mask[0]|=directionalMask;

        ExtraClusteredLights additional{};
        unsigned count=0;
        for(const auto& light:lights) {
            if(count==additional.size()) break;
            if(light.type==LightType::Directional||light.intensity<=0||(light.color.x==0&&light.color.y==0&&light.color.z==0)) continue;
            if(std::any_of(primary.begin(),primary.end(),[&](const SceneLight& candidate){return candidate.component==light.component;})) continue;
            if(insert(8+count,light)) additional[count++]=packLight(light);
        }

        constants.clusteredViewport={viewport.x,viewport.y,viewport.width,viewport.height};
        constants.clusteredViewDepth=grid.viewDepth;
        constants.clusteredDepthOptions={1,grid.nearPlane,grid.depthScale,grid.perspective?1.f:0.f};
        ++clusteredLightingViews_;
        clusteredAdditionalLights_+=count;
        return {upload(frame,grid.cells.data(),sizeof(grid.cells)),
                count?upload(frame,additional.data(),count*sizeof(LightConstants)):0};
    }
    ComPtr<ID3D12Resource> uploadStatic(Frame& frame,const void* data,std::size_t bytes,D3D12_RESOURCE_STATES final) {
        if(!bytes||bytes>256*1024*1024)throw std::runtime_error("Direct D3D12 mesh allocation budget exceeded");
        auto target=buffer(bytes,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);
        auto staging=buffer(bytes,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);void* mapped=nullptr;D3D12_RANGE empty{};
        checked(staging->Map(0,&empty,&mapped),"Map mesh upload");std::memcpy(mapped,data,bytes);staging->Unmap(0,nullptr);
        list_->CopyBufferRegion(target.Get(),0,staging.Get(),0,bytes);transition(*list_.Get(),target.Get(),D3D12_RESOURCE_STATE_COPY_DEST,final);
        frame.retained.push_back(std::move(staging));return target;
    }
    GpuMesh& mesh(Frame& frame,const std::shared_ptr<const Mesh>& source) {
        if(auto found=meshes_.find(source.get());found!=meshes_.end()&&found->second.source.lock()==source)return found->second;
        if(meshes_.size()>=4096)throw std::runtime_error("Direct D3D12 mesh cache budget exceeded");
        GpuMesh next;next.source=source;
        const auto* revision=source->runtimeRevision();
        const auto previous=revision?revision->previous.lock():nullptr;
        const auto parent=meshes_.find(previous.get());
        const bool patch=previous&&parent!=meshes_.end()&&parent->second.source.lock()==previous;
        const auto uploadRange=[&](const void* input,std::size_t bytes,std::size_t stride,MeshEditRange edit,
                                   D3D12_RESOURCE_STATES state,const ComPtr<ID3D12Resource>& base) {
            if(!patch)return uploadStatic(frame,input,bytes,state);
            if(!edit.count)return base;
            const auto offset=edit.offset*stride;
            const auto length=edit.count*stride;
            const auto end=offset+length;
            auto target=buffer(bytes,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);
            auto staging=buffer(length,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
            void* mapped=nullptr;D3D12_RANGE empty{};
            checked(staging->Map(0,&empty,&mapped),"Map runtime mesh update");
            std::memcpy(mapped,static_cast<const std::byte*>(input)+offset,length);
            staging->Unmap(0,nullptr);
            frame.retained.push_back(staging);
            if(length<bytes) {
                transition(*list_.Get(),base.Get(),state,D3D12_RESOURCE_STATE_COPY_SOURCE);
                if(offset)list_->CopyBufferRegion(target.Get(),0,base.Get(),0,offset);
                if(end<bytes)list_->CopyBufferRegion(target.Get(),end,base.Get(),end,bytes-end);
                transition(*list_.Get(),base.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,state);
            }
            list_->CopyBufferRegion(target.Get(),offset,staging.Get(),0,length);
            transition(*list_.Get(),target.Get(),D3D12_RESOURCE_STATE_COPY_DEST,state);
            return target;
        };
        next.vertices=uploadRange(source->vertices.data(),source->vertices.size()*sizeof(Vertex),sizeof(Vertex),
            patch?revision->vertices:MeshEditRange{},D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER,
            patch?parent->second.vertices:ComPtr<ID3D12Resource>{});
        next.indices=uploadRange(source->indices.data(),source->indices.size()*sizeof(std::uint32_t),sizeof(std::uint32_t),
            patch?revision->indices:MeshEditRange{},D3D12_RESOURCE_STATE_INDEX_BUFFER,
            patch?parent->second.indices:ComPtr<ID3D12Resource>{});
        next.vb={next.vertices->GetGPUVirtualAddress(),UINT(source->vertices.size()*sizeof(Vertex)),sizeof(Vertex)};
        next.ib={next.indices->GetGPUVirtualAddress(),UINT(source->indices.size()*sizeof(std::uint32_t)),DXGI_FORMAT_R32_UINT};
        if(!source->skin.empty()){
            next.skin=uploadStatic(frame,source->skin.data(),source->skin.size()*sizeof(SkinVertex),D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
            next.skinVb={next.skin->GetGPUVirtualAddress(),UINT(source->skin.size()*sizeof(SkinVertex)),sizeof(SkinVertex)};
            for(const auto& skin:source->skin)for(auto joint:skin.joints)next.maxJoint=std::max(next.maxJoint,joint);
        }
        if(auto stale=meshes_.find(source.get());stale!=meshes_.end()) {
            frame.retained.push_back(stale->second.vertices);
            frame.retained.push_back(stale->second.indices);
            frame.retained.push_back(stale->second.skin);
        }
        return meshes_.insert_or_assign(source.get(),std::move(next)).first->second;
    }
#include "d3d12_profiling.inc"
#include "d3d12_images.inc"
#include "d3d12_deformation.inc"
    void prune(Frame& frame){
        for(auto it=meshes_.begin();it!=meshes_.end();)if(it->second.source.expired()){frame.retained.push_back(it->second.vertices);frame.retained.push_back(it->second.indices);frame.retained.push_back(it->second.skin);it=meshes_.erase(it);}else ++it;
        for(auto it=textures_.begin();it!=textures_.end();) {
            if(it->second.source.expired()) {
                if(quality_.textureMipResidency.maxResidentBytes&&std::get<3>(it->first))
                    materialTextureBudget_.replace(it->second.mips.allocationBytes,0);
                frame.retained.push_back(it->second.image);
                it=textures_.erase(it);
            }else ++it;
        }
        prunePoses(frame,skins_);prunePoses(frame,morphs_);prunePoses(frame,bends_);prunePoses(frame,winds_);
    }
#include "d3d12_pipelines.inc"
#include "d3d12_environment.inc"
#include "d3d12_screen_aa.inc"
#ifdef WEBENGINE_NEURAL_TAAU
#include "d3d12_neural_taau.inc"
#endif
#include "d3d12_instancing.inc"
#include "d3d12_cluster_culling.inc"
#include "d3d12_water.inc"
#include "d3d12_screen_space_ao.inc"
#include "d3d12_fx.inc"
#include "d3d12_surfaces.inc"
    void initialize() {
        wchar_t validation[4]{};
        if(GetEnvironmentVariableW(L"WEBENGINE_D3D12_VALIDATION",validation,4)&&validation[0]==L'1'){
            ComPtr<ID3D12Debug> debug;checked(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"Requested D3D12 debug layer");debug->EnableDebugLayer();debug_=true;
            wchar_t gpuValidation[4]{};
            if(GetEnvironmentVariableW(L"WEBENGINE_D3D12_GPU_VALIDATION",gpuValidation,4)&&gpuValidation[0]==L'1'){
                ComPtr<ID3D12Debug1> gpu;checked(debug.As(&gpu),"Requested D3D12 GPU validation");gpu->SetEnableGPUBasedValidation(TRUE);
            }
        }
        checked(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory_)),"Create DXGI factory");
#ifdef WEBENGINE_NEURAL_TAAU
        initializeNeuralRuntime();
#endif
        ComPtr<IDXGIAdapter1> adapter;
        // Explicit diagnostic selection, never an implicit fallback from hardware.
        wchar_t warp[4]{};
        const bool software=GetEnvironmentVariableW(L"WEBENGINE_D3D12_WARP",warp,4)&&warp[0]==L'1';
        if(software){
            checked(factory_->EnumWarpAdapter(IID_PPV_ARGS(&adapter)),"Enumerate WARP adapter");
            checked(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device_)),"Create WARP D3D12 device");
        }else for(UINT i=0;;++i){
            ComPtr<IDXGIAdapter1> next;
            const auto result=factory_->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&next));
            if(result==DXGI_ERROR_NOT_FOUND)break;
            checked(result,"Enumerate hardware adapter");
            if(!next)throw std::runtime_error("DXGI returned a null hardware adapter");
            DXGI_ADAPTER_DESC1 desc{};checked(next->GetDesc1(&desc),"Hardware adapter description");
            if(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)continue;
            HRESULT created=E_FAIL;
#ifdef WEBENGINE_NEURAL_TAAU
            if(neuralFactory_) {
                created=neuralFactory_->CreateDevice(next.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device_));
                neuralSdkDevice_=SUCCEEDED(created);
            }
#endif
            if(FAILED(created))created=D3D12CreateDevice(next.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device_));
            if(SUCCEEDED(created)){adapter=std::move(next);break;}
        }
        if(!device_)throw std::runtime_error("No hardware D3D12 adapter available; no implicit WARP/Dawn fallback");
        if(debug_)checked(device_.As(&debugQueue_),"D3D12 debug queue");
        DXGI_ADAPTER_DESC1 info{};checked(adapter->GetDesc1(&info),"Adapter description");char utf8[1024]{};WideCharToMultiByte(CP_UTF8,0,info.Description,-1,utf8,sizeof(utf8),nullptr,nullptr);
        adapter_="{\"device\":"+jsonString(utf8)+",\"vendorId\":"+std::to_string(info.VendorId)+",\"deviceId\":"+std::to_string(info.DeviceId)+",\"backend\":\"D3D12\",\"software\":"+(software?"true":"false")+"}";
        D3D12_COMMAND_QUEUE_DESC q{};q.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;checked(device_->CreateCommandQueue(&q,IID_PPV_ARGS(&queue_)),"Create command queue");
        checked(device_->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence_)),"Create fence");event_=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!event_)throw std::runtime_error("Create fence event failed");
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=frameCount+14;checked(device_->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtvs_)),"Create RTV heap");hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;hd.NumDescriptors=7;checked(device_->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&dsv_)),"Create DSV heap");
        dsvStride_=device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);rtvStride_=device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);srvStride_=device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        for(auto& frame:frames_){checked(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&frame.allocator)),"Create command allocator");hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;hd.NumDescriptors=descriptorCount;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;checked(device_->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&frame.descriptors)),"Create frame descriptor heap");prepareUpload(frame,8*1024*1024);}
        checked(device_->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,frames_[0].allocator.Get(),nullptr,IID_PPV_ARGS(&list_)),"Create command list");checked(list_->Close(),"Close initial list");
        DXGI_SWAP_CHAIN_DESC1 swap{};swap.Width=swap.Height=1;swap.Format=DXGI_FORMAT_R8G8B8A8_UNORM;swap.SampleDesc.Count=1;swap.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;swap.BufferCount=frameCount;swap.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;swap.Scaling=DXGI_SCALING_STRETCH;
        auto* hwnd=static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(&window_),SDL_PROP_WINDOW_WIN32_HWND_POINTER,nullptr));if(!hwnd)throw std::runtime_error("SDL native HWND missing");
        ComPtr<IDXGISwapChain1> chain;checked(factory_->CreateSwapChainForHwnd(queue_.Get(),hwnd,&swap,nullptr,nullptr,&chain),"Create HWND swapchain");checked(chain.As(&swapchain_),"Query swapchain");checked(factory_->MakeWindowAssociation(hwnd,DXGI_MWA_NO_ALT_ENTER),"Window association");
        capabilities_.msaa4x=true;
        for(auto format:{DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_D32_FLOAT}){
            D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS support{format,4,D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE,0};
            if(FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS,&support,sizeof(support)))||!support.NumQualityLevels)capabilities_.msaa4x=false;
        }
        queryPostSupport();pipelines();initializeGpuTiming();initialized_=true;++generation_;
        capabilities_.compressionBC=true;
        for(auto format:{DXGI_FORMAT_BC7_UNORM,DXGI_FORMAT_BC7_UNORM_SRGB}){
            D3D12_FEATURE_DATA_FORMAT_SUPPORT support{format};const auto required=D3D12_FORMAT_SUPPORT1_TEXTURE2D|D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE;
            if(FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT,&support,sizeof(support)))||(support.Support1&required)!=required)capabilities_.compressionBC=false;
        }
    }
    void resize(UINT w,UINT h) {
        const RenderExtent output{w,h};const auto internal=antiAliasingSceneExtent(output,quality_);
        w=internal.width;h=internal.height;
        const bool hdr=quality_.post.enabled&&capabilities_.hdrPostProcessing;
        const UINT samples=hdr&&!hdrMsaa_?1:resolveMsaaSamples(quality_,capabilities_);
        if(w==width_&&h==height_&&output.width==aaOutput_.width&&output.height==aaOutput_.height&&
           samples==sampleCount_&&hdr==hdr_&&aaMode_==quality_.screenAntiAliasing)return;
        idle();finishCapture();aaInput_.Reset();aaHistory_.Reset();aaMotion_.Reset();aaFrame_.reset();aaHistoryInitialized_=false;
        aaOutput_=output;aaMode_=quality_.screenAntiAliasing;meterValid_=false;
        for(auto& target:targets_)target.Reset();depth_.Reset();msaaColor_.Reset();hdrColor_.Reset();bloom_.Reset();
        hdr_=hdr;sampleCount_=samples;
        checked(swapchain_->ResizeBuffers(frameCount,output.width,output.height,DXGI_FORMAT_R8G8B8A8_UNORM,0),"Resize swapchain");
        for(UINT i=0;i<frameCount;++i){checked(swapchain_->GetBuffer(i,IID_PPV_ARGS(&targets_[i])),"Acquire backbuffer");device_->CreateRenderTargetView(targets_[i].Get(),nullptr,rtv(i));}
        D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=w;d.Height=h;d.DepthOrArraySize=d.MipLevels=1;
        d.Format=DXGI_FORMAT_R32_TYPELESS;d.SampleDesc.Count=samples;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        auto properties=heap(D3D12_HEAP_TYPE_DEFAULT);D3D12_CLEAR_VALUE clear{};clear.Format=DXGI_FORMAT_D32_FLOAT;clear.DepthStencil.Depth=1;
        checked(device_->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,IID_PPV_ARGS(&depth_)),"Create depth target");
        D3D12_DEPTH_STENCIL_VIEW_DESC depthView{};depthView.Format=DXGI_FORMAT_D32_FLOAT;depthView.ViewDimension=samples>1?D3D12_DSV_DIMENSION_TEXTURE2DMS:D3D12_DSV_DIMENSION_TEXTURE2D;
        device_->CreateDepthStencilView(depth_.Get(),&depthView,dsv_->GetCPUDescriptorHandleForHeapStart());
        if(hdr_){hdrColor_=colorTarget(w,h,colorFormat(),1,rtv(frameCount+1));bloom_=colorTarget(std::max(1u,(w+3)/4),std::max(1u,(h+3)/4),colorFormat(),1,rtv(frameCount+2));}
        if(samples>1)msaaColor_=colorTarget(w,h,colorFormat(),samples,rtv(frameCount));
        if(aaMode_!=ScreenAntiAliasing::Off)
            aaInput_=colorTarget(w,h,DXGI_FORMAT_R8G8B8A8_UNORM,1,rtv(frameCount+9));
        if(aaMode_==ScreenAntiAliasing::Taa||aaMode_==ScreenAntiAliasing::Taau)
            aaHistory_=colorTarget(output.width,output.height,DXGI_FORMAT_R8G8B8A8_UNORM,1,rtv(frameCount+10));
        if(aaHistory_&&samples==1)aaMotion_=colorTarget(w,h,DXGI_FORMAT_R8G8B8A8_UNORM,1,rtv(frameCount+13));
        width_=w;height_=h;sampleCount_=samples;resetGpuTiming();
    }
    void validateScene(const Scene& scene,std::span<const RenderView> views) {
        if(views.size()>32)throw std::invalid_argument("Direct D3D12 view budget exceeded");
        if(scene.sky())scene.sky()->validate();
        if(scene.fog())scene.fog()->validate();
        std::uint32_t mask=0;for(const auto& view:views)if(view.camera&&view.camera->active())mask|=view.camera->visibilityMask();
        scene.collect(preflight_,mask);
        if(!std::isfinite(scene.environmentIntensity)||scene.environmentIntensity<0||!std::isfinite(scene.environmentRotation))throw std::invalid_argument("Invalid environment settings");
        if(scene.environment&&environment_.source.lock()!=scene.environment)scene.environment->validate();
        auto validateTexture=[](const std::shared_ptr<const Texture>& texture){if(texture){
            for(const auto& variant:texture->compressed)variant.validate(texture->width,texture->height);
            if(!texture->width||!texture->height||texture->width>16384||texture->height>16384||texture->pixels.size()!=std::size_t(texture->width)*texture->height*4||texture->pixels.size()>256*1024*1024)throw std::invalid_argument("Invalid D3D12 texture pixels or dimensions");
            if((texture->wrapU!=TextureWrap::Repeat&&texture->wrapU!=TextureWrap::Clamp)||(texture->wrapV!=TextureWrap::Repeat&&texture->wrapV!=TextureWrap::Clamp))throw std::invalid_argument("Invalid D3D12 texture wrapping");
            std::uint64_t bytes=0;for(UINT w=texture->width,h=texture->height;;w=std::max(1u,w/2),h=std::max(1u,h/2)){
                bytes+=std::uint64_t((w*4+255)&~255u)*h+512;
                if(w==1&&h==1)break;
            }
            if(bytes>256*1024*1024)throw std::invalid_argument("D3D12 texture mip upload budget exceeded");
        }};
        for(const auto& draw:preflight_.meshes)for(const auto& texture:drawTextures(draw))validateTexture(texture);
        for(const auto& p:preflight_.particles)validateTexture(p.texture);
        for(const auto& r:preflight_.ribbons)validateTexture(r.texture);
        // Reserve a conservative complete-candidate bound before recording. Each
        // view may expand every segment to six vertices, even with no camera culling.
        const auto fxBytes=std::uint64_t(preflight_.particles.size())*sizeof(ParticleInstance)+std::uint64_t(preflight_.ribbons.size())*6*sizeof(RibbonVertex)+512;
        const auto windowViews=std::count_if(views.begin(),views.end(),[](const RenderView& view){return !view.target;});
        if(fxBytes*windowViews>32*1024*1024)throw std::invalid_argument("Direct D3D12 FX upload budget exceeded");
        fxUploadBudget_=std::size_t(fxBytes*windowViews);
        const auto cameraViews=std::count_if(views.begin(),views.end(),[](const RenderView& view){return view.camera!=nullptr;});
        const auto objectBytes=std::uint64_t(preflight_.meshes.size())*RenderFrame::objectStride*cameraViews;
        if(objectBytes>32*1024*1024)throw std::invalid_argument("D3D12 instance upload budget exceeded");
        instanceUploadBudget_=std::size_t(objectBytes);
        validateDeformation();
    }
    bool admitStaticUpload(std::uint64_t bytes) {
        const auto limit=std::uint64_t(quality_.desktopStaticUploadMiB)*1024*1024;
        if(!limit)return true;
        // Let one resource cross the soft limit so a large mesh or texture makes progress.
        if(staticUploadBytes_>=limit) {
            staticUploadsPending_=true;
            return false;
        }
        staticUploadBytes_+=bytes;
        return true;
    }
    void draw(Frame& frame,const MeshDraw& draw,bool shadow=false,UINT instances=1,D3D12_GPU_VIRTUAL_ADDRESS objects=0,
              ID3D12Resource* indirect=nullptr,UINT64 indirectOffset=0) {
        if(draws_>=40960)throw std::runtime_error("Direct D3D12 total draw budget exceeded");
        const Mesh& source=*draw.mesh;
        if(quality_.desktopStaticUploadMiB&&!meshes_.contains(&source)&&!admitStaticUpload(source.vertices.size()*sizeof(Vertex)+
            source.indices.size()*sizeof(std::uint32_t)+source.skin.size()*sizeof(SkinVertex)))return;
        auto& gpu=mesh(frame,draw.mesh);const auto& m=draw.material;
        UINT wraps=0;const auto textures=drawTextures(draw);for(UINT i=0;i<9;++i)if(textures[i]){
            const UINT mode=(textures[i]->wrapU==TextureWrap::Clamp?1u:0u)|(textures[i]->wrapV==TextureWrap::Clamp?2u:0u);wraps|=mode<<(i*2);
        }
        const auto surface=sampledSurface(m,shadow);
        auto material=materialBinding(frame,draw,surface,textures);
        if(!material.ptr)return;
        if(surface)wraps|=3u;
        std::array<float,28> water{};const auto parameters=waterParameters(m.water);std::copy_n(parameters.begin(),water.size(),water.begin());
        water[27]=m.planarCaptureStrength();
        const ObjectConstants object{draw.model,draw.normal,{draw.color.x,draw.color.y,draw.color.z,draw.opacity},
            {m.roughness,m.metallic,m.normalScale,m.occlusionStrength},{m.emissive.x,m.emissive.y,m.emissive.z,m.alphaCutoff},
            {m.uvScale.x,m.uvScale.y,m.uvOffset.x,m.uvOffset.y},
            {float(m.shader),float(m.alphaMode),m.doubleSided?1.f:0.f,draw.receivesShadow?1.f:0.f},
            {m.normalTexture?1.f:0.f,float(wraps),draw.layer==RenderLayer::World?(draw.blend==BlendMode::Additive?2.f:1.f):0.f,m.layers.enabled?1.f:0.f},materialLayerParameters(m.layers),water,materialAdvancedParameters(m.advanced),{draw.windPhase,0,0,0}};
        list_->SetGraphicsRootConstantBufferView(1,upload(frame,&object,sizeof(object)));
        list_->SetGraphicsRootDescriptorTable(2,material);material.ptr+=5*srvStride_;list_->SetGraphicsRootDescriptorTable(11,material);
        if(m.layers.enabled)++layeredDraws_;if(m.shader==MaterialShader::Water)++waterDraws_;
        auto vertices=gpu.vb;
        if(draw.morphPose){auto& image=poseBuffer(frame,draw.morphPose,morphs_,draw.morphPose->vertices.data(),draw.morphPose->vertices.size()*sizeof(Vertex),D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER,morphUploads_,morphUploadBytes_);
            vertices={image.GetGPUVirtualAddress(),UINT(draw.morphPose->vertices.size()*sizeof(Vertex)),sizeof(Vertex)};++morphDraws_;}
        if(draw.skinPose){auto& image=poseBuffer(frame,draw.skinPose,skins_,draw.skinPose->bones.data(),draw.skinPose->bones.size()*sizeof(BoneUniform),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,skinUploads_,skinUploadBytes_);
            list_->SetGraphicsRootShaderResourceView(10,image.GetGPUVirtualAddress());list_->IASetVertexBuffers(1,1,&gpu.skinVb);++skinnedDraws_;}
        if(objects)list_->SetGraphicsRootShaderResourceView(16,objects);
        if(draw.bend){list_->SetGraphicsRootShaderResourceView(21,bendBuffer(frame,draw.bend).GetGPUVirtualAddress());list_->SetGraphicsRootConstantBufferView(22,windBuffer(frame,draw.wind).GetGPUVirtualAddress());++windDraws_;}
        list_->SetPipelineState(materialPipeline(draw,shadow,objects!=0));list_->IASetVertexBuffers(0,1,&vertices);list_->IASetIndexBuffer(&gpu.ib);
        if(indirect)list_->ExecuteIndirect(clusterDrawSignature_.Get(),1,indirect,indirectOffset,nullptr,0);
        else list_->DrawIndexedInstanced(draw.indexCount,instances,draw.firstIndex,0,0);
        ++draws_;const auto triangles=std::uint64_t(draw.indexCount/3)*instances;triangles_+=triangles;
        submittedInstances_+=instances;instancedDraws_+=instances>1;maxInstances_=std::max(maxInstances_,std::uint64_t(instances));
        if(shadow){++shadowDraws_;shadowTriangles_+=triangles;}else if(reflectionPass_){++reflectionDraws_;reflectionTriangles_+=triangles;}
    }
    void gui(Frame& frame,const GuiDrawList& data,Vec2 logical,UINT width,UINT height,
             D3D12_CPU_DESCRIPTOR_HANDLE target) {
        if(data.indices.empty())return;
        const auto vertexBytes=data.vertices.size()*sizeof(GuiVertex);
        const auto indexBytes=data.indices.size()*sizeof(std::uint32_t);
        const auto vb=upload(frame,data.vertices.data(),vertexBytes,16);
        const auto ib=upload(frame,data.indices.data(),indexBytes,16);
        const D3D12_VERTEX_BUFFER_VIEW vertex{vb,UINT(vertexBytes),sizeof(GuiVertex)};
        const D3D12_INDEX_BUFFER_VIEW index{ib,UINT(indexBytes),DXGI_FORMAT_R32_UINT};
        list_->SetPipelineState(guiPipeline_.Get());
        list_->IASetVertexBuffers(0,1,&vertex);
        list_->IASetIndexBuffer(&index);
        const float screen[]{logical.x,logical.y,0,0};
        list_->SetGraphicsRoot32BitConstants(3,4,screen,0);

        const D3D12_VIEWPORT viewport{0,0,float(width),float(height),0,1};
        list_->RSSetViewports(1,&viewport);
        list_->OMSetRenderTargets(1,&target,FALSE,nullptr);
        for(const auto& command:data.commands) {
            const auto& c=command.clip;
            const D3D12_RECT rect{
                LONG(std::max(0.f,std::floor(c.x*width/logical.x))),
                LONG(std::max(0.f,std::floor(c.y*height/logical.y))),
                LONG(std::min(float(width),std::ceil((c.x+c.width)*width/logical.x))),
                LONG(std::min(float(height),std::ceil((c.y+c.height)*height/logical.y)))};
            if(rect.right<=rect.left||rect.bottom<=rect.top)continue;
            list_->RSSetScissorRects(1,&rect);
            list_->SetGraphicsRootDescriptorTable(2,texture(frame,command.texture,false,true));
            list_->DrawIndexedInstanced(command.indexCount,1,command.firstIndex,0,0);
            ++guiDraws_;
        }
    }
    void copyReadback(ID3D12Resource* target,ID3D12Resource* readback,const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& layout) {
        D3D12_TEXTURE_COPY_LOCATION source{},destination{};
        source.pResource=target;
        source.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        destination.pResource=readback;
        destination.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        destination.PlacedFootprint=layout;
        list_->CopyTextureRegion(&destination,0,0,0,&source,nullptr);
    }
    void copyCapture(ID3D12Resource* target) {
        const auto desc=target->GetDesc();device_->GetCopyableFootprints(&desc,0,1,0,&captureLayout_,nullptr,nullptr,&captureBytes_);
        if(captureBytes_>256*1024*1024)throw std::runtime_error("Capture exceeds 256 MiB");
        captureBuffer_=buffer(captureBytes_,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);captureWidth_=UINT(desc.Width);captureHeight_=desc.Height;
        copyReadback(target,captureBuffer_.Get(),captureLayout_);
    }
    ClipReadback* prepareClipReadback(ID3D12Resource* target) {
        if(!requestedClip_)return nullptr;
        auto callback=std::exchange(requestedClip_,{});
        const auto free=std::ranges::find_if(clipSlots_,[](const auto& slot){return !slot.fence;});
        if(free==clipSlots_.end())return nullptr;
        auto& slot=*free;
        const auto desc=target->GetDesc();
        const bool bgra=desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM||desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        if(!bgra&&desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM&&desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)return nullptr;
        device_->GetCopyableFootprints(&desc,0,1,0,&slot.layout,nullptr,nullptr,&slot.bytes);
        if(!slot.bytes||slot.bytes>maxClipReadbackBytes)return nullptr;
        if(slot.capacity<slot.bytes) {
            try {
                slot.buffer=buffer(slot.bytes,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
            } catch(const DesktopDeviceLost&) {
                throw;
            } catch(const std::exception&) {
                return nullptr;
            }
            slot.capacity=slot.bytes;
        }
        slot.width=std::uint32_t(desc.Width);
        slot.height=desc.Height;
        slot.bgra=bgra;
        slot.callback=std::move(callback);
        return &slot;
    }
    void finishClipFrames() {
        if(std::ranges::none_of(clipSlots_,[](const auto& slot){return slot.fence!=0;}))return;
        const auto completed=fence_->GetCompletedValue();
        for(;;) {
            ClipReadback* oldest=nullptr;
            for(auto& slot:clipSlots_) {
                if(slot.fence&&slot.fence<=completed&&(!oldest||slot.fence<oldest->fence))oldest=&slot;
            }
            if(!oldest)return;
            auto callback=std::exchange(oldest->callback,{});
            if(!callback) {
                *oldest={};
                continue;
            }
            void* data=nullptr;
            const D3D12_RANGE read{SIZE_T(oldest->layout.Offset),SIZE_T(oldest->bytes)};
            if(SUCCEEDED(oldest->buffer->Map(0,&read,&data))) {
                if(data) {
                    const auto* pixels=static_cast<const std::uint8_t*>(data)+oldest->layout.Offset;
                    const auto bytes=std::size_t(oldest->bytes-oldest->layout.Offset);
                    deliverClipFrame(callback,{{pixels,bytes},oldest->width,oldest->height,oldest->layout.Footprint.RowPitch,oldest->bgra});
                }
                const D3D12_RANGE written{};
                oldest->buffer->Unmap(0,&written);
                oldest->fence=0;
            } else {
                *oldest={};
            }
        }
    }
    void finishCapture() {
        if(!captureBuffer_||!captureFence_||fence_->GetCompletedValue()<captureFence_)return;
        try{const unsigned char* pixels=nullptr;D3D12_RANGE range{0,SIZE_T(captureBytes_)};checked(captureBuffer_->Map(0,&range,reinterpret_cast<void**>(const_cast<unsigned char**>(&pixels))),"Map framebuffer readback");
            try{std::ofstream out(capturePath_,std::ios::binary);out.exceptions(std::ios::badbit|std::ios::failbit);out<<"P6\n"<<captureWidth_<<' '<<captureHeight_<<"\n255\n";for(UINT y=0;y<captureHeight_;++y)for(UINT x=0;x<captureWidth_;++x)out.write(reinterpret_cast<const char*>(pixels+captureLayout_.Offset+std::size_t(y)*captureLayout_.Footprint.RowPitch+x*4),3);}catch(...){captureBuffer_->Unmap(0,nullptr);throw;}captureBuffer_->Unmap(0,nullptr);
        }catch(const std::exception& e){captureError_=e.what();}
        captureBuffer_.Reset();capturePath_.clear();captureFence_=0;
    }
    void cancelCapture(){if(capturePending())captureError_="Framebuffer capture cancelled by shutdown";capturePath_.clear();captureBuffer_.Reset();captureFence_=0;}
    void clearCollectedFrames(){viewFrames_={};preflight_={};transparent_={};resolved_.clear();drawViews_.clear();
        // Existing submissions may still reference streams after a scene/view edit.
        for(auto& frame:frames_)for(auto& stream:particleStreams_)if(stream.image){frame.retained.push_back(stream.image);}
        for(auto& frame:frames_)for(auto& stream:ribbonStreams_)if(stream.image){frame.retained.push_back(stream.image);}
        for(auto& frame:frames_)for(auto& stream:instanceStreams_)if(stream.image)frame.retained.push_back(stream.image);
        particleStreams_={};ribbonStreams_={};instanceStreams_={};}
public:
    D3D12Graphics(SDL_Window& window,GuiSystem& gui,const RenderQuality& quality):window_(window),gui_(gui),quality_(quality) {
        capabilities_.backend=RenderBackend::Direct3D12;capabilities_.maxTextureDimension2D=16384;capabilities_.maxBufferSize=256*1024*1024;
        capabilities_.maxTextureArrayLayers=D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION;
        capabilities_.shadowMaps=capabilities_.spotLightShadows=capabilities_.pbr=capabilities_.spotLights=true;capabilities_.instancing=true;capabilities_.maxLights=8;
        capabilities_.maxClusteredLights=desktop_light_clusters::maxLights;
        try{initialize();}catch(...){if(event_)CloseHandle(event_);event_=nullptr;throw;}
    }
    ~D3D12Graphics() override {try{idle();}catch(...){}cancelCapture();cancelClipFrames();for(auto& f:frames_)if(f.upload)f.upload->Unmap(0,nullptr);if(event_)CloseHandle(event_);}
    void bind(Scene* scene,std::span<const RenderView> views) override {
        if(!scene){
            // Teardown must release scene borrows even after a removed device or
            // timed-out fence. Never throw through DesktopHost's destructor.
            try{idle();}catch(const std::exception& e){error_=e.what();}
            lightSelection_={};reportedLighting_={};invalidateClusterHierarchy();
            meterValid_=false;cancelCapture();cancelClipFrames();views_.set({});viewCameraIds_.clear();scene_=nullptr;waterInteractions_={};surfaceTargets_.clear();clearCollectedFrames();resetGpuTiming();return;
        }
        RenderViews candidate;candidate.set(views);validateScene(*scene,views);
        invalidateClusterHierarchy();
        if(scene_!=scene){meterValid_=false;aaFrame_.reset();lightSelection_={};reportedLighting_={};}
        views_=std::move(candidate);viewCameraIds_.clear();for(const auto& view:views)viewCameraIds_.push_back(view.camera?view.camera->id():ComponentId{});scene_=scene;waterInteractions_={};surfaceTargets_.clear();clearCollectedFrames();resetGpuTiming();
    }
    void setViews(std::span<const RenderView> views) override {
        RenderViews candidate;candidate.set(views);
        if(scene_)validateScene(*scene_,candidate.views());
        std::vector<ComponentId> ids;for(const auto& view:views)ids.push_back(view.camera?view.camera->id():ComponentId{});
        const auto previous=views_.views();bool same=ids==viewCameraIds_&&views.size()==previous.size();
        bool sameRefresh=same;
        if(same)for(std::size_t i=0;i<views.size();++i){
            const auto& a=views[i];const auto& b=previous[i];
            same&=a.camera==b.camera&&a.clearColor==b.clearColor&&a.skyEnabled==b.skyEnabled&&a.fogEnabled==b.fogEnabled&&a.target==b.target&&a.surfaceGui==b.surfaceGui;
            sameRefresh&=a.refreshSurface==b.refreshSurface;
        }
        // DesktopHost resolves the current camera handles every frame. Identical
        // snapshots retain LOD history and paused FX streams; new camera identities
        // invalidate even if an allocator reused a former camera's address.
        if(same&&sameRefresh)return;
        views_=std::move(candidate);
        if(same)return;
        std::erase_if(surfaceTargets_,[this](const auto& entry){
            return entry.second->source.expired()||!views_.hasSurface(entry.first);
        });
        viewCameraIds_=std::move(ids);invalidateClusterHierarchy();clearCollectedFrames();resetGpuTiming();
    }
    void checkValidation() {
        if(debugQueue_){const auto end=debugQueue_->GetNumStoredMessages();
            for(;checkedMessages_<end;++checkedMessages_){SIZE_T bytes=0;debugQueue_->GetMessage(checkedMessages_,nullptr,&bytes);if(bytes>16384)continue;std::vector<unsigned char> data(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());if(SUCCEEDED(debugQueue_->GetMessage(checkedMessages_,message,&bytes))&&(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR||message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION))error_=std::string("D3D12 validation: ")+message->pDescription;}
        }
        if(!error_.empty())throw std::runtime_error(error_);
    }
    void service() override {
        checked(device_->GetDeviceRemovedReason(),"D3D12 device service");
        collectGpuTimings();
        finishCapture();
        checkValidation();
        finishClipFrames();
    }
    void setRenderPreparation(std::shared_ptr<RenderPreparationWork> work) override {renderPreparation_=std::move(work);}
    bool serviceRenderPreparation(Frame& frame) {
        if(!renderPreparation_||renderPreparation_->terminal())return false;
        if(!preparationDevice_)preparationDevice_=std::make_shared<const int>(0);
        auto& work=*renderPreparation_;
        work.attach(preparationDevice_);
        try {
            return work.advance([] {
                return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
            },[this,&frame](const MeshDraw& draw) {
                const auto before=textureUploadBytes_;
                const bool newMesh=!meshes_.contains(draw.mesh.get());
                mesh(frame,draw.mesh);
                const auto sources=drawTextures(draw);
                const auto semantics=materialTextureSemantics(draw.material);
                for(std::size_t i=0;i<sources.size();++i)
                    prepareTexture(frame,sources[i],semantics[i],false,streamsMaterialTexture(*sources[i],quality_.textureMipResidency));
                materialPipeline(draw,false);
                if(draw.blend==BlendMode::Opaque)materialPipeline(draw,false,true);
                if(draw.castsShadow) {
                    materialPipeline(draw,true);
                    materialPipeline(draw,true,true);
                }
                return textureUploadBytes_-before+(newMesh?draw.mesh->vertices.size()*sizeof(Vertex)+
                    draw.mesh->indices.size()*sizeof(std::uint32_t)+draw.mesh->skin.size()*sizeof(SkinVertex):0);
            });
        }catch(const DesktopDeviceLost&){throw;}
        catch(const std::exception& e){work.fail(e.what());return false;}
    }
    void render(double seconds,double intervalMs) override {
        ProfileScope cpuProfile(ProfileCategory::Render,"Direct D3D12 render");
        if(!scene_||!initialized_||(SDL_GetWindowFlags(&window_)&SDL_WINDOW_MINIMIZED))return;
        const auto logical=desktopLogicalSize(window_);if(logical.width<=0||logical.height<=0)return;
        validateScene(*scene_,views_.views());
        try {
            if(preparationFence_&&fence_->GetCompletedValue()>=preparationFence_) {
                if(const auto owner=preparationFenceOwner_.lock())owner->gpuComplete(preparationEpoch_);
                preparationFence_=0;
            }
            const auto extent=resolveResolution(logical.width,logical.height,logical.pixelRatio,quality_.resolution,capabilities_);
            resize(extent.width,extent.height);prepareShadowTargets();
            views_.resolve(width_,height_,resolved_);
            aaFrame_.begin(quality_.screenAntiAliasing,views_.views(),resolved_,true);
            aaMotionEncoded_=false;aaMotionRigidDraws_=aaMotionSkinDraws_=0;
            const auto motionBytes=motionUploadBudget();
            views_.resolveSurfaces(drawViews_);
            drawViews_.insert(drawViews_.end(),resolved_.begin(),resolved_.end());
            std::uint32_t waterMask=0;bool submerged=false;
            for(const auto& resolved:resolved_){const auto& camera=*views_.views()[resolved.index].camera;waterMask|=camera.visibilityMask();submerged|=bool(underwaterView(*scene_,camera.worldPosition(),camera.visibilityMask()));}
            const bool lensDepth=hdr_&&std::any_of(resolved_.begin(),resolved_.end(),[&](const auto& v){return views_.views()[v.index].camera->lens().focusBlur>0;});
            prepareWaterTargets(lensDepth||(hdr_&&quality_.screenSpaceReflections)||submerged||waterSceneInputsRequired(*scene_,waterMask)||softParticlesRequired(*scene_,waterMask),planarReflectionRequired(*scene_,waterMask));
            const UINT index=swapchain_->GetCurrentBackBufferIndex();auto& frame=frames_[index];wait(frame.fence);
            auto& clusterCull=clusterCullFrames_[index];pollClusterCull(clusterCull);pollClusterHierarchy(clusterCull);
            frame.retained.clear();frame.retainedSurfaces.clear();frame.textureSlots.clear();frame.materialSlots.clear();frame.used=frame.descriptorUsed=0;
            recordedSurfaces_.clear();
            surfacePass_=false;
            const auto guiUploadBytes=[](const GuiDrawList& data) {
                return data.vertices.size()*sizeof(GuiVertex)+data.indices.size()*sizeof(std::uint32_t);
            };
            struct GuiSurfaceDraw {
                std::size_t viewIndex;
                GuiDrawList data;
            };
            std::vector<GuiSurfaceDraw> guiSurfaces;
            std::size_t surfaceGuiUploadBytes=0;
            bool sharedWindowGui=false;
            const auto views=views_.views();
            for(std::size_t i=0;i<views.size();++i) {
                const auto& view=views[i];
                if(!view.surfaceGui||!view.refreshSurface)continue;
                view.surfaceGui->layout({float(view.target->width()),float(view.target->height())});
                const auto& draw=view.surfaceGui->draw(seconds);
                surfaceGuiUploadBytes+=guiUploadBytes(draw);
                // Drawing a GuiSystem again replaces its list, including when a
                // single source is used by panels at different resolutions.
                guiSurfaces.push_back({i,draw});
                sharedWindowGui|=view.surfaceGui.get()==&gui_;
            }
            if(sharedWindowGui)gui_.layout({logical.width,logical.height});
            const auto& guiData=gui_.draw(seconds);
            const auto uploadBytes=40960*768+32*12288+deformationUploadBytes_+fxUploadBudget_+
                instanceUploadBudget_+motionBytes+guiUploadBytes(guiData)+surfaceGuiUploadBytes+4096+
                (quality_.d3d12ClusteredLighting?views.size()*clusteredLightUploadBudget:0)+
                (quality_.gpuClusterCulling?views.size()*maxCullCandidates*sizeof(ClusterCandidate):0);
            const auto hierarchyUploadLimit=quality_.lod&&quality_.gpuClusterCulling&&quality_.gpuClusterHierarchy&&uploadBytes<frameUploadLimit?
                std::min(clusterHierarchyUploadBudget,frameUploadLimit-uploadBytes):0;
            prepareUpload(frame,uploadBytes+hierarchyUploadLimit);
            checked(frame.allocator->Reset(),"Reset frame allocator");checked(list_->Reset(frame.allocator.Get(),nullptr),"Reset command list");prune(frame);
            list_->SetGraphicsRootSignature(root_.Get());ID3D12DescriptorHeap* heaps[]{frame.descriptors.Get()};list_->SetDescriptorHeaps(1,heaps);list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            bindDiffuseGi(frame);
            draws_=triangles_=guiDraws_=shadowDraws_=shadowPasses_=shadowTriangles_=fogGridPasses_=skyDraws_=postPasses_=bloomPasses_=0;
            staticUploadBytes_=0;staticUploadsPending_=false;
            fogLightCacheBuilds_=0;fogLightCacheSlots_=0;
            cloudGridPasses_=cloudShadowPasses_=0;
            reportedLighting_={};
            skinnedDraws_=morphDraws_=skinUploads_=morphUploads_=skinUploadBytes_=morphUploadBytes_=0;
            layeredDraws_=cameraLodParts_=shadowLodParts_=shadowCulledParts_=0;
            waterDraws_=waterSnapshots_=reflectionPasses_=reflectionDraws_=reflectionTriangles_=underwaterPasses_=waterPresentCopies_=0;textureUploadBytes_=0;
            promoteTextureMips(frame);
            screenReflectionSnapshots_=0;
            screenSpaceAmbientOcclusionPasses_=0;
            clusteredLightingViews_=clusteredAdditionalLights_=0;
            particles_=meshParticles_=particleDraws_=trailDraws_=trailSegments_=particleUploadBytes_=trailUploadBytes_=0;submittedInstances_=instancedDraws_=maxInstances_=objectUploadBytes_=0;windUploadBytes_=bendUploadBytes_=windDraws_=0;
            beginGpuTiming();const auto gpuFrame=beginGpuSpan("Frame");
            {GpuSpan timing(*this,"Initialize targets");initializeWaterTargets();list_->SetGraphicsRootDescriptorTable(12,waterBinding(frame));}
            auto* target=targets_[index].Get();
            auto* display=aaInput_?aaInput_.Get():target;
            const auto displayState=aaInput_?D3D12_RESOURCE_STATE_RENDER_TARGET:D3D12_RESOURCE_STATE_PRESENT;
            if(sampleCount_==1&&!hdr_&&!waterCapture_&&!aaInput_)transition(*list_.Get(),target,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_RENDER_TARGET);
            auto* sceneTarget=sampleCount_>1?msaaColor_.Get():hdr_?hdrColor_.Get():waterCapture_?waterScene_.Get():display;
            const auto presentationView=rtv(sampleCount_>1?frameCount:hdr_?frameCount+1:waterCapture_?frameCount+3:aaInput_?frameCount+9:index);
            const auto presentationDepth=dsv_->GetCPUDescriptorHandleForHeapStart();
            const float background[]{.018f,.026f,.042f,1};
            list_->ClearRenderTargetView(presentationView,background,0,nullptr);
            for(const auto& draw:guiSurfaces) {
                const auto& view=views[draw.viewIndex];
                const auto surface=ensureSurfaceTarget(view.target,false);
                if(!surface)continue;
                GpuSpan timing(*this,"GUI render surface",int(draw.viewIndex));
                frame.retainedSurfaces.push_back(surface);
                const auto targetView=surface->rtv->GetCPUDescriptorHandleForHeapStart();
                transition(*list_.Get(),surface->color.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
                list_->ClearRenderTargetView(targetView,view.clearColor?view.clearColor->data():background,0,nullptr);
                const auto width=view.target->width(),height=view.target->height();
                gui(frame,draw.data,{float(width),float(height)},width,height,targetView);
                list_->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
                transition(*list_.Get(),surface->color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                recordedSurfaces_.push_back(surface.get());
            }
            ClusterUploadBudget clusterUploads;
            const ClusterPageUpload uploadCluster=[&](const auto& resource,bool pinned) {
                if(meshes_.contains(resource.get()))return true;
                if(meshes_.size()>=4096||(!pinned&&!clusterUploads.admit(*resource)))return false;
                mesh(frame,resource);
                return true;
            };
            for(const auto& resolved:drawViews_){
                const auto& view=views_.views()[resolved.index];auto& camera=*view.camera;auto& collected=viewFrames_[resolved.index];
                const auto surface=view.target?ensureSurfaceTarget(view.target):nullptr;
                if(view.target&&!surface)continue;
                surfacePass_=bool(surface);
                GpuSpan gpuView(*this,surfacePass_?"Render surface":"View",int(resolved.index));
                const auto targetView=surface?surface->rtv->GetCPUDescriptorHandleForHeapStart():presentationView;
                const auto depthView=surface?surface->dsv->GetCPUDescriptorHandleForHeapStart():presentationDepth;
                if(surface){
                    frame.retainedSurfaces.push_back(surface);
                    transition(*list_.Get(),surface->color.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
                    list_->ClearRenderTargetView(targetView,background,0,nullptr);
                }
                const float aspect=surface?resolved.viewport.width/resolved.viewport.height:float(resolved.width)/resolved.height;
                const float detailWidth=surface?resolved.viewport.width:float(resolved.width);
                const float detailHeight=surface?resolved.viewport.height:float(resolved.height);
                const DetailView detail{camera.viewProjection(aspect),detailWidth*quality_.detailScale,detailHeight*quality_.detailScale};
                const auto* detailView=quality_.lod?&detail:nullptr;
                const auto& frustum=camera.frustum(aspect);
                const bool clusterCamera=quality_.gpuClusterCulling&&sampleCount_==1&&!surface;
                const bool hierarchyCamera=clusterCamera&&hierarchyUploadLimit&&detailView;
                collected.collect(*scene_,true,camera.visibilityMask(),&frustum,detailView,uploadCluster,hierarchyCamera);
                const auto& scene=collected.sceneFrame();
                const bool splitWater=!surface&&waterCapture_&&std::any_of(scene.meshes.begin(),scene.meshes.end(),[](const MeshDraw& d){return d.cameraVisible&&d.layer==RenderLayer::World&&(d.material.shader==MaterialShader::Water&&d.material.water.usesSceneInputs()||d.material.advanced.usesSceneInputs());});
                const bool screenReflection=!surface&&hdr_&&quality_.screenSpaceReflections&&camera.projectionMode()==ProjectionMode::Perspective&&hasScreenReflectionReceivers(scene);
                const auto viewProjection=aaFrame_.projection(camera.viewProjection(aspect),detailWidth,detailHeight,bool(surface));
                GpuHierarchyExpansion hierarchyExpansion;
                ClusterHierarchyDispatch hierarchyDispatch;
                ClusterCullPlan hierarchyCull;
                const auto worldBatches=collected.cameraBatches(RenderLayer::World);
                if(hierarchyCamera&&std::any_of(worldBatches.begin(),worldBatches.end(),[](const auto& batch){return batch.hierarchyRoot;})) {
                    const auto indices=[&](const std::shared_ptr<const Mesh>& resource) {return bool(mesh(frame,resource).indices);};
                    if(!splitWater&&!screenReflection&&expandGpuHierarchies(worldBatches,collected,detail,true,uploadCluster,indices,hierarchyExpansion)) {
                        hierarchyCull=planClusterCull(collected,hierarchyExpansion.batches,viewProjection,true);
                        prepareClusterHierarchy(clusterCull,hierarchyExpansion,hierarchyCull,hierarchyUploadLimit,hierarchyDispatch);
                    }
                    if(hierarchyDispatch.parameters.empty())
                        collected.collect(*scene_,true,camera.visibilityMask(),&frustum,detailView,uploadCluster);
                }
                textureMipRequests_.observe(collected.sceneFrame(),detail.viewProjection,detailWidth,detailHeight,quality_.textureMipResidency);
                cameraLodParts_+=collected.cameraLodParts();
                D3D12_GPU_VIRTUAL_ADDRESS objects=0;{GpuSpan timing(*this,"Object uploads",int(resolved.index));objects=instanceObjects(frame,collected,resolved.index);}
                FrameConstants constants{};constants.viewProjection=viewProjection;
                constants.fog=prepareRenderFog(scene_->fog(),camera,view.fogEnabled,quality_,bool(surface));
                constants.cloud=prepareRenderClouds(scene_->sky(),camera,quality_,view.skyEnabled,shadowResolution_,shadowsEnabled_&&!surface);
                if(!capabilities_.hdrPostProcessing)constants.cloud.layer[3]=0;
                const bool grid=!surface&&quality_.volumetricFogGrid&&constants.fog.volumeLighting[0]==1&&capabilities_.hdrPostProcessing;
                constants.fog.volumeOptions[1]=grid?1.f:0.f;constants.output={hdr_&&!surface?1.f:0.f,0,quality_.anisotropicMaterialFiltering?1.f:0.f,0};
                constants.waterClock={float(waterTime_),0,0,0};constants.inverseViewProjection=aaFrame_.jitter.x==0||surface?camera.inverseViewProjection(aspect):inverse(constants.viewProjection);
                constants.viewport={resolved.viewport.x,resolved.viewport.y,resolved.viewport.width,resolved.viewport.height};
                constants.extent={float(surface?view.target->width():width_),float(surface?view.target->height():height_),0,0};
                constants.interactions=waterInteractionParameters(waterInteractions_,waterTime_,camera.visibilityMask(),scene.waterRipples);
                constants.extent[2]=splitWater?1.f:0.f;
                const auto reflection=surface?std::nullopt:planarReflection(scene.meshes,camera.worldPosition());if(reflection){constants.reflectionViewProjection=constants.viewProjection*reflection->mirror;constants.reflectionPlane=reflection->plane;constants.reflectionOptions[0]=1;}
                const auto lighting=lightSelection_[resolved.index].prepare(scene.lights,camera,aspect,quality_,shadowResolution_,!surface&&shadowsEnabled_);
                if(!surface&&resolved.index==resolved_.front().index) reportedLighting_=lighting;
                const auto count=lighting.lightCount;constants.ambientCount={scene_->ambient.x,scene_->ambient.y,scene_->ambient.z,float(count)};
                const auto position=camera.worldPosition(),forward=camera.forward();
                constants.cameraEnvironment={position.x,position.y,position.z,scene_->environment?scene_->environmentIntensity:0};
                const auto environment=environmentBinding(frame);
                constants.lightingZones=lightingZoneConstants(scene_->lightingZones());
                constants.lightingZoneRotations=lightingZoneRotations(scene_->lightingZones());
                constants.reflectionProbe=reflectionProbeConstants(scene_->reflectionProbe().get(),1+scene_->lightingZones().size());
                constants.environmentOptions={scene_->environmentRotation,float(environment_.levels-1),0,float(quality_.shadowFilterTaps)};constants.forward={forward.x,forward.y,forward.z,0};
                for(std::size_t i=0;i<count;++i)constants.lights[i]=packLight(lighting.lights[i]);
                const auto& plan=lighting.shadows;
                for(auto& shadow:constants.shadows)shadow.options[0]=-1;
                if(plan.count){
                    list_->SetGraphicsRootConstantBufferView(0,upload(frame,&constants,sizeof(constants)));
                    transition(*list_.Get(),shadowMaps_.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
                    const D3D12_VIEWPORT viewport{0,0,float(shadowResolution_),float(shadowResolution_),0,1};const D3D12_RECT rect{0,0,LONG(shadowResolution_),LONG(shadowResolution_)};
                    list_->RSSetViewports(1,&viewport);list_->RSSetScissorRects(1,&rect);
                    for(UINT i=0;i<plan.count;++i){const auto& map=plan.maps[i];const auto& light=lighting.lights[map.light];
                        GpuSpan timing(*this,"Shadow map",int(resolved.index),int(i));
                        constants.shadows[i]={map.matrix,{float(i),light.shadow.depthBias,light.shadow.normalBias,1.f/shadowResolution_},{float(map.light),map.nearDistance,map.farDistance,map.cascade?1.f:0.f}};
                        collected.prepareShadow(i,{map.matrix,float(shadowResolution_)*quality_.detailScale,float(shadowResolution_)*quality_.detailScale},quality_.shadowLod,true,true,uploadCluster);
                        auto depth=dsv_->GetCPUDescriptorHandleForHeapStart();depth.ptr+=(i+1)*dsvStride_;
                        list_->OMSetRenderTargets(0,nullptr,FALSE,&depth);list_->ClearDepthStencilView(depth,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
                        list_->SetGraphicsRootConstantBufferView(6,upload(frame,&map.matrix,sizeof(map.matrix)));++shadowPasses_;
                        for(const auto& batch:collected.shadowBatches(i))drawBatch(frame,collected,batch.instances,objects,true,&batch);
                    }
                    transition(*list_.Get(),shadowMaps_.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                }
                shadowLodParts_+=collected.shadowLodParts();shadowCulledParts_+=collected.shadowCulledParts();
                const bool buildFogLightCache=prepareFogLightCache(frame,constants.fog,lighting);
                const auto clusterViewport=surface?resolved.viewport:PixelViewport{float(resolved.x),float(resolved.y),detailWidth,detailHeight};
                const auto clusterProjection=aaFrame_.projection(camera.projection(aspect),detailWidth,detailHeight,bool(surface));
                const auto clusterBindings=uploadLightClusters(frame,constants,lighting,scene.lights,camera,clusterProjection,clusterViewport);
                const auto cameraConstants=upload(frame,&constants,sizeof(constants));
                list_->SetGraphicsRootConstantBufferView(0,cameraConstants);
                list_->SetGraphicsRootShaderResourceView(26,clusterBindings.masks?clusterBindings.masks:cameraConstants);
                list_->SetGraphicsRootShaderResourceView(27,clusterBindings.lights?clusterBindings.lights:cameraConstants);
                list_->SetGraphicsRootDescriptorTable(4,shadowBinding(frame));list_->SetGraphicsRootDescriptorTable(5,environment);
                list_->SetGraphicsRootDescriptorTable(19,fogLightCacheBinding(frame,false));
                if(buildFogLightCache){GpuSpan timing(*this,"Fog light cache",int(resolved.index));drawFogLightCache();}
                fogLightCacheSlots_+=static_cast<std::uint64_t>(constants.fog.volumeLighting[2]);
                list_->SetGraphicsRootDescriptorTable(19,fogLightCacheBinding(frame,fogLightCacheState_.active()));
                if(grid||constants.cloud.layer[3]>.5f)prepareFogGridTarget(frame,constants.cloud.layer[3]>.5f);
                if(grid){GpuSpan timing(*this,"Volumetric fog",int(resolved.index));drawFogGrid();}
                list_->SetGraphicsRootDescriptorTable(17,fogGridBinding(frame,grid||constants.cloud.layer[3]>.5f));
                std::optional<SkyConstants> cloudSky;
                if(constants.cloud.layer[3]>.5f||constants.cloud.sun[3]>0) {
                    cloudSky=SkyConstants{prepareSky(*scene_->sky(),camera,aspect,quality_.volumetricCloudSteps),constants.output};
                    cloudSky->sky.fog=constants.fog;cloudSky->sky.cloud=constants.cloud;
                    list_->SetGraphicsRootDescriptorTable(20,texture(frame,skyCloudNoiseTexture(),false,true));
                    if(constants.cloud.sun[3]>0){GpuSpan timing(*this,"Cloud shadow",int(resolved.index));drawCloudShadow(frame,*cloudSky);}
                }
                const D3D12_RECT rect{LONG(resolved.x),LONG(resolved.y),LONG(resolved.x+resolved.width),LONG(resolved.y+resolved.height)};
                const D3D12_VIEWPORT viewport=surface
                    ?D3D12_VIEWPORT{resolved.viewport.x,resolved.viewport.y,resolved.viewport.width,resolved.viewport.height,0,1}
                    :D3D12_VIEWPORT{float(resolved.x),float(resolved.y),float(resolved.width),float(resolved.height),0,1};
                list_->RSSetViewports(1,&viewport);list_->RSSetScissorRects(1,&rect);
                if(reflection){GpuSpan timing(*this,"Reflection",int(resolved.index));drawReflection(frame,collected,objects,*reflection,constants,rect,viewport,cloudSky?&*cloudSky:nullptr);list_->SetGraphicsRootConstantBufferView(0,cameraConstants);}
                if(constants.cloud.layer[3]>.5f){GpuSpan timing(*this,"Cloud grid",int(resolved.index));drawCloudGrid(frame,*cloudSky);}
                list_->SetGraphicsRootDescriptorTable(12,waterBinding(frame));list_->RSSetViewports(1,&viewport);list_->RSSetScissorRects(1,&rect);
                list_->OMSetRenderTargets(1,&targetView,FALSE,&depthView);if(view.clearColor)list_->ClearRenderTargetView(targetView,view.clearColor->data(),1,&rect);
                if(scene_->sky()&&view.skyEnabled){GpuSpan timing(*this,"Sky",int(resolved.index));drawSky(frame,view,aspect,constants.fog,constants.cloud);}
                D3D12_VERTEX_BUFFER_VIEW particleVertices{},ribbonVertices{};
                if(!surface){
                    transparent_.prepare(scene,camera.view());
                    GpuSpan timing(*this,"FX uploads",int(resolved.index));
                    particleVertices=fxStream(frame,particleStreams_[resolved.index],transparent_.instances(),particleUploadBytes_);
                    ribbonVertices=fxStream(frame,ribbonStreams_[resolved.index],transparent_.ribbonVertices(),trailUploadBytes_);
                    particles_+=transparent_.instances().size();meshParticles_+=scene.meshParticleCount;
                }
                const bool softDepth=!surface&&(std::any_of(scene.particles.begin(),scene.particles.end(),[](const ParticleDraw& p){return p.softDistance>0;})||std::any_of(scene.ribbons.begin(),scene.ribbons.end(),[](const RibbonDraw& r){return r.softDistance>0;}));
                for(UINT layer=0;layer<UINT(RenderLayer::Count);++layer){
                    GpuSpan gpuLayer(*this,"Layer",int(resolved.index),int(layer));
                    const bool splitReflection=screenReflection&&layer==UINT(RenderLayer::World);
                    const bool gpuHierarchy=layer==UINT(RenderLayer::World)&&!hierarchyDispatch.parameters.empty();
                    const auto batches=gpuHierarchy?std::span<const InstanceBatch>(hierarchyExpansion.batches):collected.cameraBatches(RenderLayer(layer));
                    {GpuSpan timing(*this,"Opaque",int(resolved.index),int(layer));
                    list_->ClearDepthStencilView(depthView,D3D12_CLEAR_FLAG_DEPTH,1,0,1,&rect);
                    const bool split=splitWater&&layer==UINT(RenderLayer::World);
                    const auto clusterPlan=gpuHierarchy?std::move(hierarchyCull):
                        clusterCamera&&layer==UINT(RenderLayer::World)&&!split&&!splitReflection?
                        planClusterCull(collected,batches,constants.viewProjection):ClusterCullPlan{};
                    ID3D12Resource* indirect=nullptr;
                    UINT candidateIndex=0;
                    for(UINT batchIndex=0;batchIndex<batches.size();++batchIndex){
                        const auto& batch=batches[batchIndex];
                        const auto& draw=collected.instanceDraw(batch.firstInstance);
                        if(((split&&(draw.material.shader==MaterialShader::Water||draw.material.advanced.usesSceneInputs()))||(surface&&draw.material.shader==MaterialShader::Water))||(splitReflection&&screenReflectionReceiver(draw)))continue;
                        if(candidateIndex<clusterPlan.batches.size()&&clusterPlan.batches[candidateIndex]==batchIndex) {
                            if(!indirect) {
                                GpuSpan clusterTiming(*this,gpuHierarchy?"Cluster hierarchy and occlusion":"Cluster occlusion",int(resolved.index));
                                indirect=dispatchClusterCull(frame,clusterCull,clusterPlan,resolved,hierarchyDispatch,
                                    std::move(hierarchyExpansion.sources),camera.id());
                                list_->OMSetRenderTargets(1,&targetView,FALSE,&depthView);
                            }
                            drawBatch(frame,collected,batch,objects,false,nullptr,indirect,UINT64(candidateIndex)*sizeof(ClusterDrawArgs));
                            ++candidateIndex;
                        }else drawBatch(frame,collected,batch,objects);
                    }
                    }
                    if(surface)continue;
                    if(splitReflection){
                        GpuSpan timing(*this,"Screen-space reflections",int(resolved.index),int(layer));
                        captureWater(frame,sceneTarget,rect,false);++screenReflectionSnapshots_;
                        list_->RSSetViewports(1,&viewport);list_->OMSetRenderTargets(1,&targetView,FALSE,&depthView);
                        auto receiverConstants=constants;receiverConstants.output[1]=1;
                        list_->SetGraphicsRootConstantBufferView(0,upload(frame,&receiverConstants,sizeof(receiverConstants)));
                        for(const auto& batch:batches)
                            if(screenReflectionReceiver(collected.instanceDraw(batch.firstInstance)))drawBatch(frame,collected,batch,objects);
                        list_->SetGraphicsRootConstantBufferView(0,cameraConstants);
                    }
                    if(layer==UINT(RenderLayer::World)&&!batches.empty()&&quality_.screenSpaceAmbientOcclusion.active()) {
                        GpuSpan timing(*this,"Screen-space ambient occlusion",int(resolved.index),int(layer));
                        const auto projection=aaFrame_.projection(camera.projection(aspect),detailWidth,detailHeight);
                        drawScreenSpaceAo(frame,targetView,resolved,projection,camera.projectionMode(),rect,viewport);
                        list_->RSSetViewports(1,&viewport);list_->OMSetRenderTargets(1,&targetView,FALSE,&depthView);
                    }
                    const bool split=splitWater&&layer==UINT(RenderLayer::World);
                    if(split||(softDepth&&layer==UINT(RenderLayer::World))){
                        {GpuSpan timing(*this,"Water snapshot",int(resolved.index),int(layer));captureWater(frame,sceneTarget,rect);list_->RSSetViewports(1,&viewport);list_->OMSetRenderTargets(1,&targetView,FALSE,&depthView);}
                        if(split){GpuSpan timing(*this,"Water surface",int(resolved.index),int(layer));for(const auto& batch:collected.cameraBatches(RenderLayer(layer)))if(collected.instanceDraw(batch.firstInstance).material.shader==MaterialShader::Water||collected.instanceDraw(batch.firstInstance).material.advanced.usesSceneInputs())drawBatch(frame,collected,batch,objects);}}
                    {GpuSpan timing(*this,"Transparent / FX",int(resolved.index),int(layer));
                    for(const auto& batch:transparent_.batches(RenderLayer(layer))){
                        if(batch.particle||batch.ribbon)drawFx(frame,batch,camera,particleVertices,ribbonVertices,RenderLayer(layer));
                        else draw(frame,scene.meshes[batch.first]);
                    }
                    }
                    if(layer==UINT(RenderLayer::World)&&!surface&&motionBytes&&!submerged) {
                        list_->SetGraphicsRootConstantBufferView(0,cameraConstants);
                        drawScreenMotion(frame,scene,constants.viewProjection,resolved,depthView);
                        list_->OMSetRenderTargets(1,&targetView,FALSE,&depthView);
                    }
                    if(layer==UINT(RenderLayer::World))if(const auto water=underwaterView(*scene_,position,camera.visibilityMask())){GpuSpan timing(*this,"Underwater",int(resolved.index),int(layer));drawUnderwater(frame,sceneTarget,targetView,camera,resolved,*water,waterTime_,rect);list_->RSSetViewports(1,&viewport);list_->OMSetRenderTargets(1,&targetView,FALSE,&depthView);}
                    if(!surface&&hdr_&&layer==UINT(RenderLayer::World)&&camera.lens().focusBlur>0) {
                        captureWater(frame,sceneTarget,rect,false);
                        list_->RSSetViewports(1,&viewport);list_->OMSetRenderTargets(1,&targetView,FALSE,&depthView);
                    }
                }
                if(surface){
                    list_->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
                    transition(*list_.Get(),surface->color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                    recordedSurfaces_.push_back(surface.get());
                }
            }
            surfacePass_=false;
            if(sampleCount_>1){
                GpuSpan timing(*this,"MSAA resolve");
                transition(*list_.Get(),msaaColor_.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
                auto* destination=hdr_?hdrColor_.Get():display;
                transition(*list_.Get(),destination,hdr_?D3D12_RESOURCE_STATE_RENDER_TARGET:displayState,D3D12_RESOURCE_STATE_RESOLVE_DEST);
                list_->ResolveSubresource(destination,0,msaaColor_.Get(),0,colorFormat());
                transition(*list_.Get(),msaaColor_.Get(),D3D12_RESOURCE_STATE_RESOLVE_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
                transition(*list_.Get(),destination,D3D12_RESOURCE_STATE_RESOLVE_DEST,hdr_?D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_RENDER_TARGET);
            }
            else if(hdr_)transition(*list_.Get(),hdrColor_.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            else if(waterCapture_){GpuSpan timing(*this,"Scene copy");transition(*list_.Get(),waterScene_.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);transition(*list_.Get(),display,displayState,D3D12_RESOURCE_STATE_COPY_DEST);list_->CopyResource(display,waterScene_.Get());transition(*list_.Get(),waterScene_.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);transition(*list_.Get(),display,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_RENDER_TARGET);++waterPresentCopies_;}
            if(hdr_)drawPost(frame,index,intervalMs);
            else meterValid_=false;
            if(aaInput_)drawScreenAa(frame,index);
            {GpuSpan timing(*this,"GUI");gui(frame,guiData,{logical.width,logical.height},aaOutput_.width,aaOutput_.height,rtv(index));}
            const auto preparationSubmitted=serviceRenderPreparation(frame);
            const bool copying=!capturePath_.empty()&&!captureBuffer_;
            auto* clip=prepareClipReadback(target);
            if(copying||clip) {
                GpuSpan timing(*this,"Framebuffer capture");
                transition(*list_.Get(),target,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
                if(copying)copyCapture(target);
                if(clip)copyReadback(target,clip->buffer.Get(),clip->layout);
                transition(*list_.Get(),target,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PRESENT);
            } else transition(*list_.Get(),target,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PRESENT);
            endGpuSpan(gpuFrame);resolveGpuTiming();
            checked(list_->Close(),"Close draw list");checkValidation();ID3D12CommandList* commands[]{list_.Get()};
            queue_->ExecuteCommandLists(1,commands);
            frame.fence=++nextFence_;checked(queue_->Signal(fence_.Get(),frame.fence),"Submit frame fence");if(copying)captureFence_=frame.fence;
            if(preparationSubmitted) {
                preparationFence_=frame.fence;
                preparationFenceOwner_=renderPreparation_;
                preparationEpoch_=renderPreparation_->epoch();
            }
            if(clip)clip->fence=frame.fence;
            for(auto* surface:recordedSurfaces_)surface->captured=true;
            surfacePasses_=recordedSurfaces_.size();
            recordedSurfaces_.clear();
            submitGpuTiming(frame.fence);
            checked(swapchain_->Present(1,0),"Present swapchain");++presented_;
            clusterCullCandidates_=clusterCull.candidateCount;
            clusterCullCandidateTriangles_=clusterCull.triangles;
            clusterHierarchyPlans_=clusterCull.hierarchyPlans;
            if(renderPreparation_&&!resolved_.empty())renderPreparation_->presented(*scene_);
        }catch(const DesktopDeviceLost&){throw;}catch(const std::exception& e){checked(device_->GetDeviceRemovedReason(),"D3D12 render device");error_=e.what();throw;}
    }
    void setQuality(const RenderQuality& quality) override {
        quality.validate();
        if(quality.gpuClusterCulling!=quality_.gpuClusterCulling||quality.gpuClusterHierarchy!=quality_.gpuClusterHierarchy||
           quality.lod!=quality_.lod||quality.detailScale!=quality_.detailScale||quality.msaaSamples!=quality_.msaaSamples)
            invalidateClusterHierarchy();
        if(quality.compressedTextures!=quality_.compressedTextures||
           textureMipAllocationChanged(quality_.textureMipResidency,quality.textureMipResidency)) {
            idle();finishCapture();textures_.clear();textureMipRequests_.clear();materialTextureBudget_={};
            preparationDevice_.reset();
            if(renderPreparation_)renderPreparation_->restart();
        }
        quality_=quality;resetGpuTiming();
    }
    void setWaterTime(double seconds) override {validateWaterTime(seconds);waterTime_=seconds;}
    const RenderCapabilities& capabilities() const override{return capabilities_;}
    void setShadows(bool enabled) override {if(shadowsEnabled_!=enabled)resetGpuTiming();shadowsEnabled_=enabled;}
    void setWaterInteractions(const WaterInteractions& values) override {if(!scene_)throw std::logic_error("Water interactions require an active scene");waterInteractions_=values;}
    DesktopDiagnostics diagnostics() const override {
        std::ostringstream state,performance;
        std::uint64_t gpuTextureBytes=(fogGrid_?fogGrid_->GetDesc().Width*fogGrid_->GetDesc().Height*8:0)+(fogLightCache_?fog_light_cache::bytes:0),compressedCount=0;
        std::uint64_t partialMipTextures=0,textureMipResidentBytes=0,textureMipFullBytes=0;
        for(const auto& [key,gpu]:textures_) {
            gpuTextureBytes+=gpu.mips.allocationBytes;
            compressedCount+=gpu.compressed;
            if(std::get<3>(key)) {
                partialMipTextures+=gpu.mips.first!=0;
                textureMipResidentBytes+=gpu.mips.uploadedBytes;
                textureMipFullBytes+=gpu.bytes;
            }
        }
        std::uint64_t surfaceBytes=0;
        for(const auto& [source,target]:surfaceTargets_)if(const auto desc=target->source.lock()) {
            const auto colorBytes=std::uint64_t(desc->width())*desc->height()*4;
            surfaceBytes+=colorBytes*(target->depth?2:1);
            gpuTextureBytes+=colorBytes;
        }
        state<<"{\"backend\":\"d3d12\",\"desktopBackend\":\"direct-d3d12\",\"state\":\""<<(error_.empty()?"ready":"failed")<<"\",\"generation\":"<<generation_
             <<",\"validation\":"<<(debug_?"true":"false")<<",\"milestone\":8,\"particles\":true,\"ribbons\":true,\"meshParticles\":true,\"softParticles\":true,\"water\":true,\"waterCapture\":"<<(waterCapture_?"true":"false")<<",\"waterTargetWidth\":"<<waterWidth_<<",\"reflectionTargetWidth\":"<<reflectionWidth_<<",\"terrainLayers\":true,\"heightBlend\":true,\"triplanar\":true,\"skinning\":true,\"morphTargets\":true,\"pbr\":true,\"sky\":true,\"fog\":true,\"spotLights\":true,\"spotLightShadows\":true,\"shadows\":"<<(shadowsEnabled_?"true":"false")
             <<",\"instancing\":true,\"compressionBC\":"<<(capabilities_.compressionBC?"true":"false")<<",\"compressedTextures\":"<<(quality_.compressedTextures?"true":"false")<<",\"msaa4x\":"<<(capabilities_.msaa4x?"true":"false")<<",\"msaaSamples\":"<<quality_.msaaSamples<<",\"effectiveMsaaSamples\":"<<sampleCount_
             <<",\"rectangleLights\":true,\"maxClusteredLights\":"<<capabilities_.maxClusteredLights
             <<",\"screenAntiAliasing\":"<<int(aaMode_)<<",\"outputWidth\":"<<aaOutput_.width<<",\"outputHeight\":"<<aaOutput_.height
             <<",\"temporalMotionRigidDraws\":"<<aaMotionRigidDraws_<<",\"temporalMotionSkinnedDraws\":"<<aaMotionSkinDraws_
#ifdef WEBENGINE_NEURAL_TAAU
             <<",\"neuralTaau\":"<<jsonString(aaMode_==ScreenAntiAliasing::Taau?neuralStatus_:"off")
             <<",\"neuralAgilityDevice\":"<<(neuralSdkDevice_?"true":"false")
#endif
             <<",\"hdrPostProcessing\":"<<(capabilities_.hdrPostProcessing?"true":"false")<<",\"hdrMsaa4x\":"<<(hdrMsaa_?"true":"false")
             <<",\"materialAnisotropy\":"<<quality_.materialAnisotropy()
             <<",\"textureMipResidency\":"<<(quality_.textureMipResidency.enabled?"true":"false")
             <<",\"postEnabled\":"<<(quality_.post.enabled?"true":"false")<<",\"effectivePost\":"<<(hdr_?"true":"false")
             <<",\"autoExposure\":"<<(quality_.post.autoExposure?"true":"false")<<",\"exposureHalfLife\":"<<quality_.post.exposureHalfLife
             <<",\"postExposure\":"<<quality_.post.exposure<<",\"postBloom\":"<<quality_.post.bloomStrength<<",\"postThreshold\":"<<quality_.post.bloomThreshold
             <<",\"postSaturation\":"<<quality_.post.saturation<<",\"postContrast\":"<<quality_.post.contrast
             <<",\"postToneMapper\":"<<int(quality_.post.toneMapper)
             <<",\"diffuseGiProbeCount\":"<<(scene_&&diffuseGiSource_?diffuseGiSource_->probes.size():0)
             <<",\"shadowResolution\":"<<shadowResolution_<<",\"maxShadowMaps\":"<<quality_.maxShadowMaps<<",\"directionalCascades\":"<<quality_.directionalCascades
             <<",\"width\":"<<width_<<",\"height\":"<<height_<<",\"adapter\":"<<adapter_<<"}";
        performance<<"{\"backend\":\"d3d12\",\"counters\":{\"drawCalls\":"<<draws_<<",\"triangles\":"<<triangles_<<",\"guiDrawCalls\":"<<guiDraws_
                    <<",\"layeredDrawCalls\":"<<layeredDraws_<<",\"cameraLodParts\":"<<cameraLodParts_<<",\"shadowLodParts\":"<<shadowLodParts_<<",\"shadowCulledParts\":"<<shadowCulledParts_<<",\"shadowTriangles\":"<<shadowTriangles_<<",\"colorTriangles\":"<<(triangles_-shadowTriangles_-reflectionTriangles_)
                    <<",\"waterDrawCalls\":"<<waterDraws_<<",\"waterSnapshots\":"<<waterSnapshots_<<",\"reflectionPasses\":"<<reflectionPasses_<<",\"reflectionDrawCalls\":"<<reflectionDraws_<<",\"reflectionTriangles\":"<<reflectionTriangles_<<",\"underwaterPasses\":"<<underwaterPasses_<<",\"waterPresentCopies\":"<<waterPresentCopies_
                   <<",\"shadowPasses\":"<<shadowPasses_<<",\"shadowDrawCalls\":"<<shadowDraws_<<",\"skyDrawCalls\":"<<skyDraws_<<",\"postPasses\":"<<postPasses_<<",\"bloomPasses\":"<<bloomPasses_
                   <<",\"renderSurfacePasses\":"<<surfacePasses_<<",\"renderSurfaceBytes\":"<<surfaceBytes
                   <<",\"screenReflectionSnapshots\":"<<screenReflectionSnapshots_
                   <<",\"screenSpaceAmbientOcclusionPasses\":"<<screenSpaceAmbientOcclusionPasses_
                   <<",\"clusteredLightingViews\":"<<clusteredLightingViews_<<",\"clusteredAdditionalLights\":"<<clusteredAdditionalLights_
                   <<",\"gpuClusterBins\":"<<clusterCullCandidates_<<",\"gpuClusterCandidates\":"<<clusterCullCandidates_
                   <<",\"gpuClusterCandidateTriangles\":"<<clusterCullCandidateTriangles_<<",\"gpuClusterSampleSerial\":"<<clusterCullSampleSerial_
                   <<",\"gpuClusterSampleTriangles\":"<<clusterCullSampleTriangles_<<",\"gpuClusterVisibleTriangles\":"<<clusterCullVisibleTriangles_
                   <<",\"gpuHierarchyPlans\":"<<clusterHierarchyPlans_<<",\"gpuHierarchyVisited\":"<<(clusterHierarchyPlans_?clusterHierarchyVisited_:0)
                   <<",\"gpuHierarchySelected\":"<<(clusterHierarchyPlans_?clusterHierarchySelected_:0)<<",\"gpuHierarchyRequests\":"<<(clusterHierarchyPlans_?clusterHierarchyRequests_:0)
                   <<",\"gpuHierarchyFallback\":"<<(clusterHierarchyPlans_?clusterHierarchyFallback_:0)<<",\"gpuHierarchySampleSerial\":"<<(clusterHierarchyPlans_?clusterHierarchySampleSerial_:0)
                   <<",\"fogLightCacheBuilds\":"<<fogLightCacheBuilds_<<",\"fogLightCacheBytes\":"<<(fogLightCache_?fog_light_cache::bytes:0)
                   <<",\"cloudGridPasses\":"<<cloudGridPasses_<<",\"cloudShadowPasses\":"<<cloudShadowPasses_
                   <<",\"fogLightCacheSlots\":"<<fogLightCacheSlots_
                   <<",\"partialMipTextures\":"<<partialMipTextures
                   <<",\"textureMipResidentBytes\":"<<textureMipResidentBytes
                   <<",\"materialTextureBudgetBytes\":"<<(quality_.textureMipResidency.enabled?quality_.textureMipResidency.maxResidentBytes:0)
                   <<",\"managedMaterialTextureBytes\":"<<materialTextureBudget_.bytes
                   <<",\"textureMipFullBytes\":"<<textureMipFullBytes
                   <<",\"textureMipPromotions\":"<<textureMipPromotions_.count
                   <<",\"textureMipPromotionBytes\":"<<textureMipPromotions_.bytes
                   <<",\"skinnedDrawCalls\":"<<skinnedDraws_<<",\"morphDrawCalls\":"<<morphDraws_<<",\"skinUploads\":"<<skinUploads_<<",\"morphUploads\":"<<morphUploads_<<",\"skinUploadBytes\":"<<skinUploadBytes_<<",\"morphUploadBytes\":"<<morphUploadBytes_
                   <<",\"particles\":"<<particles_<<",\"meshParticles\":"<<meshParticles_<<",\"particleDrawCalls\":"<<particleDraws_<<",\"trailDrawCalls\":"<<trailDraws_<<",\"trailSegments\":"<<trailSegments_<<",\"particleUploadBytes\":"<<particleUploadBytes_<<",\"trailUploadBytes\":"<<trailUploadBytes_
                    <<",\"windUploadBytes\":"<<windUploadBytes_<<",\"bendUploadBytes\":"<<bendUploadBytes_<<",\"windDraws\":"<<windDraws_<<",\"submittedInstances\":"<<submittedInstances_<<",\"instancedDrawCalls\":"<<instancedDraws_<<",\"maxInstancesPerDraw\":"<<maxInstances_<<",\"objectUploadBytes\":"<<objectUploadBytes_<<",\"textureUploadBytes\":"<<textureUploadBytes_<<",\"gpuTextureBytes\":"<<gpuTextureBytes<<",\"compressedTextureCount\":"<<compressedCount<<",\"fogGridPasses\":"<<fogGridPasses_
                      <<",\"cachedSkinPoses\":"<<skins_.size()<<",\"cachedMorphPoses\":"<<morphs_.size()<<",\"cachedMeshes\":"<<meshes_.size()<<",\"cachedTextures\":"<<textures_.size()<<",\"cachedMaterialPipelines\":"<<meshPipelines_.size()<<"},\"gpu\":"<<gpuMeasurements_.gpuJson(gpuNow(),gpuState())<<",\"gpuProfile\":"<<gpuProfileCached_<<",\"lightingSlots\":"<<reportedLighting_.diagnosticsJson()<<'}';
        DesktopDiagnostics diagnostics{initialized_&&scene_&&error_.empty(),presented_,aaOutput_.width,aaOutput_.height,sampleCount_,error_,state.str(),performance.str()};
        diagnostics.staticUploadsPending=staticUploadsPending_;
        return diagnostics;
    }
    void retry() override {throw std::logic_error("Direct D3D12 milestone requires restarting the host after device failure");}
    bool simulateLoss() override {ComPtr<ID3D12Device5> device;if(!initialized_||FAILED(device_.As(&device)))return false;device->RemoveDevice();return true;}
    DesktopBackend backend() const override {return DesktopBackend::Direct3D12;}
    std::string gpuProfileTrace()const override{return gpuTrace();}
    void capture(const std::filesystem::path& path) override {if(capturePending())throw std::logic_error("Framebuffer capture already pending");captureError_.clear();capturePath_=path;}
    bool capturePending() const override{return !capturePath_.empty();}
    std::string captureError() const override{return captureError_;}
    bool requestClipFrame(ClipFrameCallback callback) override {
        if(!callback||requestedClip_||!scene_||!initialized_||!error_.empty())return false;
        if(std::ranges::none_of(clipSlots_,[](const auto& slot){return !slot.fence;}))return false;
        requestedClip_=std::move(callback);
        return true;
    }
    void cancelClipFrames() override {
        requestedClip_={};
        for(auto& slot:clipSlots_) {
            slot.callback={};
            if(!slot.fence)slot={};
        }
    }
};
}
std::unique_ptr<DesktopGraphics> makeD3D12Graphics(SDL_Window& window,GuiSystem& gui,const RenderQuality& quality){return std::make_unique<D3D12Graphics>(window,gui,quality);}
}
