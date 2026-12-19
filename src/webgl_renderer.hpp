#pragma once
#include "screen_aa.hpp"
#include "engine/renderer.hpp"
#include "engine/mesh_instances.hpp"
#include "engine/gui.hpp"
#include "engine/view_lighting.hpp"
#include "lighting_zones_render.hpp"
#include "fog_light_cache.hpp"
#include "cloud_render.hpp"
#include "texture_mip_residency.hpp"
#include <emscripten/html5.h>
#include <GLES3/gl3.h>
#include <unordered_map>

namespace engine {
// Browser-only backend. All scene, camera and GUI references are borrowed.
class RenderPreparationWork;
class WebGlRenderer {
public:
    explicit WebGlRenderer(Scene& scene):scene_(&scene) {}
    ~WebGlRenderer();
    void initialize();
    void serviceRecovery();
    void retryRecovery();
    void simulateDeviceLoss();
    void setScene(Scene& scene,std::span<const RenderView> views);
    void setViews(std::span<const RenderView> views);
    std::span<const RenderView> views() const { return views_.views(); }
    void setQuality(const RenderQuality& quality);
    void setWaterTime(double seconds) { validateWaterTime(seconds);waterTime_=seconds; }
    double waterTime() const { return waterTime_; }
    void setWaterInteractions(const WaterInteractions& values) { waterInteractions_=values; }
    const RenderQuality& quality() const { return quality_; }
    const RenderCapabilities& capabilities() const { return capabilities_; }
    std::uint32_t effectiveMsaaSamples() const { return sampleCount_; }
    void resizeCanvas();
    void refreshQualityReport();
    void render(double updateMs,double intervalMs);
    void setRenderPreparation(std::shared_ptr<RenderPreparationWork> work) {renderPreparation_=std::move(work);}
    void setAssetUploadBudget(UploadBudget budget) { budget.validate();uploadBudget_=budget; }
    const UploadBudget& assetUploadBudget() const { return uploadBudget_; }
    void resetMeasurements() { measurements_.reset();lastReport_=-1000; }
    void setInstancingEnabled(bool value) {instancing_=value;}
    void setFrustumCullingEnabled(bool enabled) { culling_=enabled; }
    void setShadowsEnabled(bool value) {shadowsEnabled_=value;}
    void setLodEnabled(bool enabled) { quality_.lod=enabled; }
    void setShadowLodEnabled(bool enabled) { quality_.shadowLod=enabled; }
    void setShadowCastingEnabled(bool value) {shadowCasting_=value;}
    void setShadowReceivingEnabled(bool value) {shadowReceiving_=value;}
    void setShadowCullingEnabled(bool value) {shadowCulling_=value;}
    void setShadowQuality(std::uint32_t resolution,std::uint32_t taps);
    void setGui(GuiSystem* gui) { gui_=gui; }
    bool ready() const { return ready_; }
private:
    GLuint shadowTexture_=0,shadowFramebuffer_=0;
    std::uint32_t shadowSize_=0,shadowLayers_=0;
    bool shadowPass_=false,shadowsEnabled_=true,shadowCasting_=true,shadowReceiving_=true,shadowCulling_=true;
    std::vector<ViewLightSelection> lightSelection_;
    ViewLighting activeLighting_,reportedLighting_;
    void drawShadows(const ClusterPageUpload&);
    void releaseShadows(bool lost=false);
    double waterTime_=0;
    WaterInteractions waterInteractions_;
    WaterInteractionParameters interactionParameters_;
    UploadBudget uploadBudget_;
    UploadAdmission uploadAdmission_;
    double uploadStarted_=0;
    bool budgeted_=false;
    void admitUpload(std::uint64_t bytes);
    struct GpuMesh {
        std::weak_ptr<const Mesh> source;
        GLuint vao=0,vertices=0,indices=0;
        std::uint64_t bytes=0;
        bool deformed=false;
    };
    struct GpuTexture {
        std::weak_ptr<const Texture> source;
        GLuint image=0;
        std::uint64_t bytes=0;
        TextureMipRange mips;
        std::vector<TextureMip> generated;
    };
    struct GpuSurface {
        std::weak_ptr<const RenderSurface> source;
        GLuint framebuffer=0,color=0,depth=0;
        bool captured=false;
    };
    Scene* scene_;
    GuiSystem* gui_=nullptr;
    RenderViews views_;
    std::vector<ResolvedRenderView> resolved_;
    std::vector<ResolvedRenderView> resolvedSurfaces_;
    RenderFrame frame_;
    FxFrame fx_;
    std::vector<Vertex> deformed_;
    std::unordered_map<const Mesh*,GpuMesh> meshes_;
    std::unordered_map<const Texture*,GpuTexture> textures_,anisotropicTextures_,residentMaterialTextures_;
    TextureMipRequests textureMipRequests_;
    MaterialTextureBudget materialTextureBudget_;
    GLuint streamedTexture(const std::shared_ptr<const Texture>& texture);
    GLuint allocateStreamedTexture(const Texture&,GpuTexture&);
    void promoteTextureMips();
    float maxMaterialAnisotropy_=1;
    std::unordered_map<const RenderSurface*,GpuSurface> surfaces_;
    GLuint environmentAtlas_=0;
    std::shared_ptr<const Environment> environmentSource_;
    LightingZoneSources environmentZones_;
    std::shared_ptr<const Environment> reflectionProbeSource_;
    std::array<std::array<float,4>,9> environmentRects_{};
    std::uint64_t environmentBytes_=0;
    bool effectiveCompactPbr_=false,environmentUnavailable_=false;
    bool screenReflectionUnavailable_=false;
    void bindCompactLighting();
    void releaseCompactLighting(bool lost=false);
    GLuint diffuseGiTexture_=0;
    std::array<std::array<float,4>,3> diffuseGiMetadata_{};
    std::shared_ptr<const DiffuseGiSnapshot> diffuseGiSource_;
    void uploadDiffuseGi();
    struct GpuBend {std::weak_ptr<const MeshBend> source;GLuint buffer=0;};
    std::unordered_map<const MeshBend*,GpuBend> bends_;
    GLuint objects_=0,extendedLightBuffer_=0;
    std::uint32_t uploadedExtraLights_=0;
    std::size_t objectCapacity_=0;
    bool instancing_=true;
    std::array<float,8> windValues_{};
    bool windValuesValid_=false;
    GLuint windProgram_=0;
    std::vector<std::byte> packedObjects_;
    void prepareObjects();
    RenderQuality quality_;
    RenderCapabilities capabilities_;
    EMSCRIPTEN_WEBGL_CONTEXT_HANDLE context_=0;
    GLuint meshProgram_=0,basicMeshProgram_=0,compactMeshProgram_=0,screenReflectionMeshProgram_=0;
    GLuint guiProgram_=0,guiVao_=0,guiVertices_=0,guiIndices_=0,particleVao_=0,particleBuffer_=0,ribbonVao_=0,ribbonBuffer_=0;
    GLuint skyProgram_=0,skyVao_=0,skySampler_=0;
    GLuint cloudGridProgram_=0,cloudShadowProgram_=0;
    SkyUniform activeSky_{};
    CloudUniform activeCloud_{};
    Mat4 cloudViewProjection_=Mat4::identity(),cloudInverseVp_=Mat4::identity();
    std::array<float,4> cloudViewport_{};
    bool cloudAtlas_=false,fogCacheAtlas_=false,cloudGridUnavailable_=false,cloudShadowsFrame_=false;
    void bindClouds(GLuint program);
    void cloudProducerUniforms(GLuint program);
    void drawCloudGrid();
    void drawCloudShadow();
    GLuint fogGridProgram_=0,fogGridTexture_=0,fogGridFramebuffer_=0;
    GLuint fogGridCachedProgram_=0,fogGridBuildTexture_=0,fogGridBuildFramebuffer_=0,fogLightCacheProgram_=0;
    std::uint32_t fogAtlasWidth_=0,fogAtlasHeight_=0;
    fog_light_cache::Cache fogLightCache_;
    FogUniform activeFog_;
    bool fogLightCacheUnavailable_=false;
    bool fogGridUnavailable_=false;
    bool hdr_=false,targetHdr_=false;
    RenderExtent aaOutput_{};
    ScreenAaFrame aaFrame_;
    GLuint aaTexture_[3]{},aaFbo_[3]{},aaProgram_=0;
    GLuint aaMotionTexture_=0,aaMotionFbo_=0,aaMotionProgram_=0,aaMotionVertices_=0,aaMotionVao_=0;
    std::vector<Vec3> aaMotionPositions_;
    bool aaMotionEncoded_=false;
    std::uint32_t aaMotionRigidDraws_=0,aaMotionSkinDraws_=0;
    RenderExtent aaInputExtent_{0,0},aaHistoryExtent_{0,0};
    unsigned aaIndex_=0;
    void prepareAa();
    void releaseAa(bool lost=false);
    void drawAa();
    void drawAaMotion(const ResolvedRenderView&,const SceneFrame&,const Mat4&);
    bool waterCapture_=false;
    GLuint postProgram_=0,postVao_=0,bloomFramebuffer_=0,bloomTexture_=0;
    std::uint32_t bloomWidth_=0,bloomHeight_=0;
    GLuint meterFbos_[2]{},meterTextures_[2]{};
    unsigned meterIndex_=0;
    bool meterValid_=false;
    void drawPost(double intervalMs);
    void releasePost(bool lost=false);
    std::uint32_t samplesFor(const RenderQuality& q) const {return q.post.enabled&&capabilities_.hdrPostProcessing&&!hdrMsaa_?1:resolveMsaaSamples(q,capabilities_);}
    bool hdrMsaa_=false;
    std::vector<std::optional<UnderwaterView>> underwaterViews_;
    GLuint underwaterProgram_=0,underwaterVao_=0;
    GLuint screenSpaceAoProgram_=0;
    void drawScreenSpaceAo(const ResolvedRenderView&,const CameraComponent&,const Mat4&);
    void drawUnderwater(const UnderwaterView&,const CameraComponent&,const ResolvedRenderView&);
    bool reflectionPass_=false;
    GLuint reflectionFramebuffer_=0,reflectionColor_=0,reflectionDepth_=0;
    std::uint32_t reflectionWidth_=0,reflectionHeight_=0;
    void prepareReflectionTargets(bool required);
    void releaseReflectionTargets(bool lost=false);
    GLuint sceneFramebuffer_=0,sceneColor_=0,sceneDepth_=0,waterFramebuffer_=0,waterColor_=0,waterDepth_=0;
    std::uint32_t waterWidth_=0,waterHeight_=0;
    void prepareWaterTargets(bool required);
    void releaseWaterTargets(bool lost=false);
    void captureWater();
    GLuint msaaFramebuffer_=0,msaaColor_=0,msaaDepth_=0;
    std::uint32_t targetWidth_=0,targetHeight_=0,sampleCount_=1;
    void resizeTargets(std::uint32_t width,std::uint32_t height,std::uint32_t samples);
    bool ready_=false,failed_=false,restorePending_=false,culling_=true;
    std::uint32_t width_=0,height_=0,generation_=0;
    double lastReport_=-1000;
    PerformanceMonitor measurements_;
    FrameCounters counters_;
    std::shared_ptr<RenderPreparationWork> renderPreparation_;
    std::weak_ptr<RenderPreparationWork> preparationFenceOwner_;
    std::shared_ptr<const int> preparationDevice_;
    GLsync preparationFence_=nullptr;
    std::uint64_t preparationEpoch_=0;
    void serviceRenderPreparation();
    void createResources();
    void releaseResources(bool lost=false);
    void fail(const std::string& message);
    GpuMesh& mesh(const MeshDraw& draw);
    GLuint texture(const std::shared_ptr<const Texture>& source,bool material=false);
    float materialAnisotropy() const {return std::min(float(quality_.materialAnisotropy()),maxMaterialAnisotropy_);}
    static void deleteSurface(const GpuSurface& surface);
    GpuSurface* prepareSurface(const RenderSurfaceHandle& target);
    GLuint surfaceTexture(const RenderSurfaceHandle& target) const;
    void drawSurfaces(const ClusterPageUpload& uploadCluster,FrameTiming& timing,double started);
    void drawMesh(const MeshDraw& draw,const Mat4& vp,bool capturingSurface=false);
    void bindFogLights(GLuint program);
    void bindExtendedLights(const struct ExtendedLightUniform& lights);
    void releaseFogGrid(bool lost=false);
    bool prepareFogGrid(bool required,bool cacheRequired,bool cloudRequired=false);
    bool drawFogLightCache(FogUniform& fog);
    void drawFogGrid(const CameraComponent& camera,float aspect,const FogUniform& fog);
    void bindFogGrid(GLuint program,const CameraComponent& camera,float aspect);
    void drawMesh(const MeshDraw& draw,const Mat4& vp,const SceneFrame& frame,std::uint32_t instances=1,std::uint32_t firstInstance=0,bool instanced=false,bool capturingSurface=false);
    void drawGui(GuiSystem& gui,Vec2 logical,std::uint32_t width,std::uint32_t height,double seconds);
    void drawSky(const RenderView& view,float aspect,bool capturingSurface=false);
    void drawRibbon(const FxBatch& batch,const Mat4& vp);
    void drawParticles(const FxBatch& batch,const CameraComponent& camera,const Mat4& vp);
    static bool lost(int,const void*,void* data);
    static bool restored(int,const void*,void* data);
};
}
