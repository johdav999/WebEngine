#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace engine {
enum class ToneMapper { Reinhard, PbrNeutral };
enum class ScreenAntiAliasing { Off, Fxaa, Taa, Taau };
struct LocalExposure {
    float strength=0;
    float radiusPixels=24;
    float maxStops=2;
    float edgeSensitivity=1;
    void validate() const {
        if(!std::isfinite(strength)||strength<0||strength>1||
           !std::isfinite(radiusPixels)||radiusPixels<1||radiusPixels>128||
           !std::isfinite(maxStops)||maxStops<0||maxStops>4||
           !std::isfinite(edgeSensitivity)||edgeSensitivity<0||edgeSensitivity>4)
            throw std::invalid_argument("Invalid local exposure settings");
    }
};
struct PostProcessing {
    bool enabled=false;
    float exposure=0, bloomStrength=.15f, bloomThreshold=1, saturation=1, contrast=1;
    ToneMapper toneMapper=ToneMapper::Reinhard;
    bool autoExposure=false;
    float exposureHalfLife=.5f; // Seconds to move halfway to the metered EV.
    LocalExposure localExposure;
    float exposureBlend(double frameMs,bool previous) const {
        if(!previous || exposureHalfLife==0) return 1;
        return std::isfinite(frameMs)?float(-std::expm1(-.6931471805599453*std::max(0.0,frameMs)/1000/exposureHalfLife)):1.f;
    }
    void validate() const {
        localExposure.validate();
        if(!std::isfinite(exposureHalfLife)||exposureHalfLife<0||exposureHalfLife>60||
           !std::isfinite(exposure)||exposure< -8||exposure>8||!std::isfinite(bloomStrength)||bloomStrength<0||bloomStrength>2||
           !std::isfinite(bloomThreshold)||bloomThreshold<0||bloomThreshold>32||!std::isfinite(saturation)||saturation<0||saturation>2||
           !std::isfinite(contrast)||contrast<0||contrast>2||
           (toneMapper!=ToneMapper::Reinhard&&toneMapper!=ToneMapper::PbrNeutral))
            throw std::invalid_argument("Invalid post-processing settings");
    }
};
enum class QualityProfile { Low, Balanced, High };
enum class RenderBackend { WebGpu, WebGl2, Direct3D12 };
enum class RenderBackendPreference { Automatic, WebGpu, WebGl2 };
struct RenderCapabilities {
    std::uint32_t maxTextureDimension2D=4096, maxTextureArrayLayers=256;
    std::uint64_t maxBufferSize=0;
    bool timestampQuery=false, compressionBC=false, compressionETC2=false, compressionASTC=false;
    RenderBackend backend=RenderBackend::WebGpu;
    bool shadowMaps=true, pbr=true, instancing=true;
    std::uint32_t maxLights=8; // Shared across light types per view.
    bool spotLights=true,spotLightShadows=true, hdrPostProcessing=false;
    bool msaa4x=false; // Actual color/depth attachment support; false before acquisition.
    bool compactPbr=false; // Optional reduced WebGL2 metallic/roughness and baked environment tier.
    bool rectangleLights=true;
    std::uint32_t maxExtendedLocalLights=0; // Total primary and extra direct lights on WebGPU, WebGL2 and Dawn.
    std::uint32_t maxClusteredLights=0; // Additional direct-lighting tier when supported by the backend.
};
struct ResolutionBudget {
    float scale=1, maxPixelRatio=2;
    std::uint32_t maxDimension=4096;
    std::uint64_t maxPixels=16777216;
    void validate() const {
        if(!std::isfinite(scale)||scale<0.25f||scale>2||!std::isfinite(maxPixelRatio)||maxPixelRatio<0.5f||maxPixelRatio>4||
           !maxDimension||maxDimension>16384||!maxPixels||maxPixels>268435456)
            throw std::invalid_argument("Invalid rendering resolution budget");
    }
};
struct TextureMipResidencySettings {
    bool enabled=false;
    std::uint32_t initialMaxDimension=128;
    std::uint32_t promotionsPerFrame=4;
    std::uint64_t promotionBytesPerFrame=8*1024*1024;
    // Optional resident material image payload target across the renderer.
    // Visible coarse tails remain drawable if their minimum exceeds it.
    std::uint64_t maxResidentBytes=0;
    void validate() const {
        if(!initialMaxDimension||initialMaxDimension>4096||!promotionsPerFrame||promotionsPerFrame>256||
           !promotionBytesPerFrame||promotionBytesPerFrame>256*1024*1024)
            throw std::invalid_argument("Invalid material texture mip residency settings");
    }
};
struct ScreenSpaceAmbientOcclusion {
    bool enabled=false;
    float radius=.65f; // View-space distance in world units.
    float strength=1;
    bool active() const { return enabled&&strength>0; }
    void validate() const {
        if(!std::isfinite(radius)||radius<.01f||radius>25||
           !std::isfinite(strength)||strength<0||strength>2)
            throw std::invalid_argument("Invalid screen-space ambient occlusion settings");
    }
};
struct RenderQuality {
    PostProcessing post;
    std::uint32_t directionalCascades=1; // 1 preserves authored fixed volumes; 2..4 fit camera slices.
    float shadowDistance=80, cascadeLambda=.6f;
    ResolutionBudget resolution;
    std::uint32_t shadowResolution=1024, shadowFilterTaps=9, maxShadowMaps=4;
    bool lod=true, shadowLod=true, compressedTextures=true;
    bool gpuClusterCulling=false; // WebGPU, Dawn and D3D12 World color with single-sample depth.
    bool gpuClusterHierarchy=false; // WebGPU, Dawn and D3D12 GPU camera LOD cut and streaming feedback.
    float detailScale=1; // Projected LOD pixels/texels multiplier; .25..1, presentation only.
    std::uint32_t msaaSamples=1; // Presentation only: 1 (off) or 4.
    ScreenAntiAliasing screenAntiAliasing=ScreenAntiAliasing::Off;
    float temporalRenderScale=.67f; // TAAU scene extent relative to budgeted output.
    bool temporalReactiveMeshes=false; // Reject history on depth-matched dynamic morph and spectral water draws.
    std::uint32_t volumetricFogSteps=16; // Zero selects analytic fog.
    std::uint32_t volumetricCloudSteps=0; // Zero keeps legacy 2D sky clouds; maximum 64.
    bool volumetricCloudDepth=true,volumetricCloudShadows=false;
    float volumetricCloudShadowDistance=8000,volumetricCloudShadowStrength=.8f;
    bool volumetricFogGrid=true; // Reuse per-view fog integration when supported.
    bool volumetricFogSelfShadows=false; // Attenuate selected spotlights through active fog boxes.
    bool volumetricFogLightCache=false; // Reuse spotlight optical depth in a bounded light-space cache.
    bool webGlPbr=false; // Opt in to the WebGL2 compact PBR path where available.
    bool screenSpaceReflections=false; // Perspective World receivers; requires effective HDR.
    ScreenSpaceAmbientOcclusion screenSpaceAmbientOcclusion;
    bool volumetricFogSurfaceShadows=false; // Attenuate direct World surface lighting through fog.
    bool volumetricFogSoftShadows=false; // Filter geometric visibility for volume samples.
    std::uint32_t volumetricFogMaxLights=1;
    bool rankedLights=false; // Opt in to view-dependent selection with authored light priorities.
    bool extendedLocalLights=false; // Opt in to the larger direct-light list on WebGPU, WebGL2 and Dawn.
    bool d3d12ClusteredLighting=false; // Opt in to the direct D3D12 local-light grid.
    std::uint32_t localShadowReserve=0; // Maximum maps to reserve for selected shadowed spotlights.
    bool anisotropicMaterialFiltering=false; // 8x on material maps; capped by the backend.
    static constexpr std::uint16_t anisotropicMaterialSamples=8;
    TextureMipResidencySettings textureMipResidency;
    std::uint32_t desktopStaticUploadMiB=0; // Per-frame soft limit for new Direct D3D12 draw resources.
    std::uint16_t materialAnisotropy() const {return anisotropicMaterialFiltering?anisotropicMaterialSamples:1;}
    void validate() const {
        post.validate();
        textureMipResidency.validate();
        screenSpaceAmbientOcclusion.validate();
        if(screenAntiAliasing<ScreenAntiAliasing::Off || screenAntiAliasing>ScreenAntiAliasing::Taau ||
           !std::isfinite(temporalRenderScale) || temporalRenderScale<.5f || temporalRenderScale>1)
            throw std::invalid_argument("Invalid screen anti-aliasing policy");
        if(volumetricFogSteps>32) throw std::invalid_argument("Invalid volumetric fog sample budget");
        if(volumetricCloudSteps>64) throw std::invalid_argument("Invalid volumetric cloud sample budget");
        if(!std::isfinite(volumetricCloudShadowDistance)||volumetricCloudShadowDistance<128||volumetricCloudShadowDistance>100000||
           !std::isfinite(volumetricCloudShadowStrength)||volumetricCloudShadowStrength<0||volumetricCloudShadowStrength>1)
            throw std::invalid_argument("Invalid volumetric cloud shadow policy");
        if(volumetricFogMaxLights<1||volumetricFogMaxLights>4) throw std::invalid_argument("Invalid volumetric fog light budget");
        if(directionalCascades<1||directionalCascades>4||!std::isfinite(shadowDistance)||shadowDistance<=0||
           !std::isfinite(cascadeLambda)||cascadeLambda<0||cascadeLambda>1) throw std::invalid_argument("Invalid shadow cascades");
        resolution.validate();
        if(!std::isfinite(detailScale)||detailScale<.25f||detailScale>1)throw std::invalid_argument("Invalid rendering detail scale");
        if(msaaSamples!=1&&msaaSamples!=4)
            throw std::invalid_argument("MSAA requires 1 or 4 samples");
        if((shadowResolution!=256&&shadowResolution!=512&&shadowResolution!=1024&&shadowResolution!=2048)||
           (shadowFilterTaps!=1&&shadowFilterTaps!=9)||maxShadowMaps>4||localShadowReserve>4)
            throw std::invalid_argument("Invalid rendering shadow budget");
    }
    static RenderQuality profile(QualityProfile profile) {
        RenderQuality q;
        switch(profile) {
        case QualityProfile::Low: q.resolution={0.75f,1,2048,2073600};q.shadowResolution=512;q.shadowFilterTaps=1;q.maxShadowMaps=1;break;
        case QualityProfile::Balanced: break;
        case QualityProfile::High: q.resolution={1,2,8192,33554432};q.shadowResolution=2048;break;
        default: throw std::invalid_argument("Unknown rendering quality profile");
        }
        return q;
    }
};
struct RenderExtent { std::uint32_t width=1,height=1; };
inline RenderExtent antiAliasingSceneExtent(RenderExtent output,const RenderQuality& quality) {
    if(quality.screenAntiAliasing!=ScreenAntiAliasing::Taau) return output;
    return {std::max(1u,std::uint32_t(std::ceil(output.width*quality.temporalRenderScale))),
            std::max(1u,std::uint32_t(std::ceil(output.height*quality.temporalRenderScale)))};
}
inline std::uint32_t resolveMsaaSamples(const RenderQuality& quality,const RenderCapabilities& caps) {
    quality.validate();
    return quality.msaaSamples==4&&caps.msaa4x ? 4u : 1u;
}
// Shrink both axes together, preserving the view's aspect under all budgets.
inline RenderExtent resolveResolution(double cssWidth,double cssHeight,double pixelRatio,
                                      const ResolutionBudget& budget,const RenderCapabilities& caps) {
    budget.validate();
    if(!std::isfinite(cssWidth)||!std::isfinite(cssHeight)||cssWidth<=0||cssHeight<=0||!caps.maxTextureDimension2D) return {};
    if(!std::isfinite(pixelRatio)||pixelRatio<=0) pixelRatio=1;
    double w=cssWidth,h=cssHeight;
    const double factor=std::min(pixelRatio,double(budget.maxPixelRatio))*budget.scale;
    const double dimension=std::min(budget.maxDimension,caps.maxTextureDimension2D);
    const double ratio=std::min({factor,dimension/w,dimension/h,std::sqrt(double(budget.maxPixels)/w/h)});
    return {std::uint32_t(std::max(1.0,std::floor(w*ratio))),std::uint32_t(std::max(1.0,std::floor(h*ratio)))};
}
} // namespace engine
