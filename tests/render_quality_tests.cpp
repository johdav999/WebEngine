#include "engine/render_quality.hpp"
#include "engine/renderer.hpp" // Public facade must compile without browser/backend headers.
#include "engine/texture.hpp"
#include "../src/screen_aa.hpp"
#include "../src/screen_space_ao.hpp"
#include <cassert>
#include <limits>

using namespace engine;
template<class F> void rejects(F f) {
    try { f(); } catch(const std::invalid_argument&) { return; }
    throw std::runtime_error("Expected an invalid render quality setting to be rejected");
}
int main() {
    {
        Scene scene;
        PostProcessVolume exterior,interior;
        exterior.saturation=.5f;exterior.localExposureStrength=.2f;exterior.blendDistance=2;
        interior.minimum={0,-1,-1};interior.maximum={1,1,1};
        interior.priority=2;interior.exposure=-2.f;interior.saturation=1.5f;interior.blendDistance=2;
        interior.localExposureStrength=.8f;
        scene.setPostProcessVolumes({interior,exterior});
        const auto inside=blendPostProcessing({},scene.postProcessVolumes(),{.5f,0,0});
        assert(inside.exposure==-2&&inside.saturation==1.5f);
        if(inside.localExposure.strength!=.8f)
            throw std::runtime_error("Local exposure did not resolve the interior volume");
        const auto doorway=blendPostProcessing({},scene.postProcessVolumes(),{-1,0,0});
        assert(doorway.exposure==-1&&doorway.saturation==1);
        if(std::abs(doorway.localExposure.strength-.5f)>=1e-6f)
            throw std::runtime_error("Local exposure did not blend at the doorway");
        interior.localExposureStrength=1.1f;
        rejects([&]{scene.setPostProcessVolumes({interior});});
        interior.localExposureStrength=.8f;
        interior.exposure=100.f;
        rejects([&]{scene.setPostProcessVolumes({interior});});
        assert(scene.postProcessVolumes().size()==2);

        MeshDraw draw{};
        draw.mesh=Mesh::cube();draw.component={1,1,1};draw.layer=RenderLayer::World;
        draw.material.shader=MaterialShader::Water;draw.material.water.spectralSurface=true;
        assert(ScreenAaFrame::reactiveDrawEligible(draw)&&!ScreenAaFrame::motionDrawEligible(draw));
        draw.material.water.spectralSurface=false;
        assert(!ScreenAaFrame::reactiveDrawEligible(draw));
        draw.material.shader=MaterialShader::Pbr;
        assert(ScreenAaFrame::motionDrawEligible(draw)&&!ScreenAaFrame::reactiveDrawEligible(draw));
        draw.morphPose=std::make_shared<MorphPose>();
        assert(ScreenAaFrame::reactiveDrawEligible(draw)&&!ScreenAaFrame::motionDrawEligible(draw));
        draw.material.alphaMode=AlphaMode::Mask;
        assert(!ScreenAaFrame::reactiveDrawEligible(draw)&&!ScreenAaFrame::motionDrawEligible(draw));
        draw.material.alphaMode=AlphaMode::Opaque;
        draw.skinPose=std::make_shared<SkinPose>();
        assert(!ScreenAaFrame::reactiveDrawEligible(draw)&&!ScreenAaFrame::motionDrawEligible(draw));
    }
    {
        RenderQuality quality;
        auto& ao=quality.screenSpaceAmbientOcclusion;
        assert(!ao.active()&&ao.radius==.65f&&ao.strength==1);
        ao.enabled=true;
        quality.validate();
        assert(ao.active());
        ao.strength=0;
        quality.validate();
        assert(!ao.active());
        for(const auto invalid:{-.01f,2.01f,std::numeric_limits<float>::infinity()}) {
            ao.strength=invalid;
            rejects([&]{quality.validate();});
        }
        ao.strength=1;
        for(const auto invalid:{.009f,25.01f,std::numeric_limits<float>::quiet_NaN()}) {
            ao.radius=invalid;
            rejects([&]{quality.validate();});
        }
        ao.radius=.65f;
        Scene scene("Ambient occlusion");
        auto& camera=scene.addChild<CameraComponent>("Camera");
        camera.setOrthographic(4,.1f,50);
        const auto matrix=camera.projection(2);
        const ResolvedRenderView view{0,{80,20,160,80},80,20,160,80};
        const auto parameters=prepareScreenSpaceAo(ao,matrix,ProjectionMode::Orthographic,view);
        assert((parameters.bounds==std::array{80.f,20.f,240.f,100.f}));
        assert(parameters.options[2]==std::abs(matrix.m[0])*80&&parameters.options[3]==0);
        const auto gl=prepareScreenSpaceAo(ao,matrix,ProjectionMode::Orthographic,view,200);
        assert((gl.bounds==std::array{80.f,100.f,240.f,180.f}));
        assert((gl.viewport==std::array{80.f,100.f,160.f,80.f}));
    }
    {
        Scene scene("Temporal motion history");
        auto& camera=scene.addChild<CameraComponent>("Camera");
        camera.setOrthographic(4,.1f,50);
        RenderViews views;
        const RenderView view{&camera};
        views.set({&view,1});
        std::vector<ResolvedRenderView> resolved;
        views.resolve(640,480,resolved);
        assert(resolved.size()==1);
        const auto viewport=resolved.front().viewport;
        const auto projection=camera.viewProjection(640.f/480.f);
        const RenderExtent extent{640,480};
        MeshDraw rigid;
        rigid.mesh=Mesh::cube();rigid.model=Mat4::identity();
        rigid.layer=RenderLayer::World;rigid.indexCount=36;
        rigid.component={1,1,scene.runtimeIdentity()};
        auto skinned=rigid;
        skinned.component.index=2;
        auto palette=std::make_shared<SkinPose>();
        palette->bones={{Mat4::identity(),Mat4::identity()}};
        skinned.skinPose=palette;
        ScreenAaFrame aa;
        aa.begin(ScreenAntiAliasing::Taau,views.views(),resolved);
        assert(aa.motionView()&&!aa.reuse);
        assert(ScreenAaFrame::motionDrawEligible(rigid));
        assert(aa.motionDraw(rigid,projection,viewport,extent).first.previous.m==Mat4{}.m);
        aa.motionDraw(skinned,projection,viewport,extent);
        rigid.model.m[12]=1;
        palette->bones.front().transform.m[12]=.7f;
        ++palette->revision;

        aa.begin(ScreenAntiAliasing::Taau,views.views(),resolved);
        assert(aa.reuse);
        const auto [motion,oldPose]=aa.motionDraw(skinned,projection,viewport,extent);
        assert(motion.previous.m==projection.m);
        assert(oldPose&&oldPose->revision==0&&oldPose->bones.front().transform.m[12]==0);
        const auto [translation,noPose]=aa.motionDraw(rigid,projection,viewport,extent);
        assert(translation.previous.m==projection.m && translation.model.m[12]==1 && !noPose);

        // A reused scene slot or a distinct bulk instance has no correspondence.
        ++rigid.component.generation;
        assert(aa.motionDraw(rigid,projection,viewport,extent).first.previous.m==Mat4{}.m);
        --rigid.component.generation;
        rigid.instanceKey=1;
        assert(aa.motionDraw(rigid,projection,viewport,extent).first.previous.m==Mat4{}.m);
        auto overlay=rigid;overlay.layer=RenderLayer::Overlay;
        assert(!ScreenAaFrame::motionDrawEligible(overlay));
        camera.transform.position.x=5;
        aa.begin(ScreenAntiAliasing::Taau,views.views(),resolved);
        assert(!aa.reuse);
        assert(aa.motionDraw(skinned,projection,viewport,extent).first.previous.m==Mat4{}.m);
        aa.begin(ScreenAntiAliasing::Fxaa,views.views(),resolved);
        assert(!aa.motionView()&&!aa.reuse);
    }
    {
        RenderQuality q;assert(q.screenAntiAliasing==ScreenAntiAliasing::Off);
        q.screenAntiAliasing=ScreenAntiAliasing::Taau;q.temporalRenderScale=.5f;q.validate();
        const auto scene=antiAliasingSceneExtent({101,51},q);assert(scene.width==51&&scene.height==26);
        q.screenAntiAliasing=ScreenAntiAliasing::Taa;assert(antiAliasingSceneExtent({101,51},q).width==101);
        q.temporalRenderScale=.49f;rejects([&]{q.validate();});q.temporalRenderScale=.67f;
        q.screenAntiAliasing=static_cast<ScreenAntiAliasing>(10);rejects([&]{q.validate();});
    }
    { RenderQuality post;assert(!post.post.enabled&&post.post.toneMapper==ToneMapper::Reinhard&&post.directionalCascades==1);
    post.post.enabled=true;post.post.exposure=2;post.directionalCascades=4;post.validate();
    post.post.toneMapper=ToneMapper::PbrNeutral;post.validate();
    auto invalid=post;invalid.post.exposure=std::numeric_limits<float>::quiet_NaN();rejects([&]{invalid.validate();});
    post.post.autoExposure=true;post.post.exposureHalfLife=.5f;
    assert(post.post.exposureBlend(0,false)==1&&std::abs(post.post.exposureBlend(500,true)-.5f)<1e-5f);
    invalid=post;invalid.post.exposureHalfLife=-1;rejects([&]{invalid.validate();});
    invalid=post;invalid.post.bloomStrength=-1;rejects([&]{invalid.validate();});
    post.post.localExposure={.7f,30,3,1};post.validate();
    invalid=post;invalid.post.localExposure.strength=1.1f;rejects([&]{invalid.validate();});
    invalid=post;invalid.post.localExposure.radiusPixels=0;rejects([&]{invalid.validate();});
    invalid=post;invalid.post.toneMapper=static_cast<ToneMapper>(-1);rejects([&]{invalid.validate();});
    invalid=post;invalid.directionalCascades=5;rejects([&]{invalid.validate();});
    invalid=post;invalid.shadowDistance=0;rejects([&]{invalid.validate();}); }
    {
        RenderQuality clouds;
        assert(clouds.volumetricCloudSteps==0&&clouds.volumetricCloudDepth&&!clouds.volumetricCloudShadows&&
               clouds.volumetricCloudShadowDistance==8000&&clouds.volumetricCloudShadowStrength==.8f);
        for(const auto budget:{0u,1u,32u,64u}) {
            clouds.volumetricCloudSteps=budget;
            clouds.validate();
        }
        for(const auto invalid:{65u,std::numeric_limits<std::uint32_t>::max()}) {
            clouds.volumetricCloudSteps=invalid;
            rejects([&]{clouds.validate();});
        }
        clouds.volumetricCloudSteps=32;
        for(const auto distance:{128.f,100000.f}) {
            clouds.volumetricCloudShadowDistance=distance;
            clouds.validate();
        }
        for(const auto distance:{127.f,100001.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
            auto invalid=clouds;invalid.volumetricCloudShadowDistance=distance;
            rejects([&]{invalid.validate();});
        }
        for(const auto strength:{0.f,1.f}) {
            clouds.volumetricCloudShadowStrength=strength;
            clouds.validate();
        }
        for(const auto strength:{-.001f,1.001f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
            auto invalid=clouds;invalid.volumetricCloudShadowStrength=strength;
            rejects([&]{invalid.validate();});
        }
    }
    {
        RenderQuality fog;
        assert(!fog.volumetricFogSurfaceShadows&&!fog.volumetricFogSoftShadows&&
               !fog.volumetricFogLightCache&&fog.volumetricFogMaxLights==1);
        fog.volumetricFogMaxLights=4;
        fog.validate();
        for(const auto invalidBudget:{0u,5u}) {
            fog.volumetricFogMaxLights=invalidBudget;
            rejects([&]{fog.validate();});
        }
    }
    RenderCapabilities caps;
    assert(caps.backend==RenderBackend::WebGpu&&caps.shadowMaps&&caps.pbr&&caps.instancing);
    const auto low=RenderQuality::profile(QualityProfile::Low), balanced=RenderQuality::profile(QualityProfile::Balanced);
    const auto high=RenderQuality::profile(QualityProfile::High);
    for(const auto& q:{low,balanced,high}) q.validate();
    assert(low.msaaSamples==1&&balanced.msaaSamples==1&&high.msaaSamples==1);
    auto antialiased=balanced;antialiased.msaaSamples=4;
    assert(resolveMsaaSamples(antialiased,caps)==1);
    caps.msaa4x=true;assert(resolveMsaaSamples(antialiased,caps)==4);
    assert(resolveMsaaSamples(balanced,caps)==1);
    for(auto samples:{0u,2u,8u,std::numeric_limits<std::uint32_t>::max()}) {
        auto bad=balanced;bad.msaaSamples=samples;rejects([&]{resolveMsaaSamples(bad,caps);});
    }
    assert(low.maxShadowMaps==1&&low.shadowFilterTaps==1&&high.shadowResolution==2048);
    auto extent=resolveResolution(1000,500,3,balanced.resolution,caps);
    assert(extent.width==2000&&extent.height==1000);
    extent=resolveResolution(1000,500,3,low.resolution,caps);assert(extent.width==750&&extent.height==375);
    auto budget=high.resolution;budget.maxPixels=1000000;
    extent=resolveResolution(4000,2000,2,budget,caps);
    assert(std::uint64_t(extent.width)*extent.height<=budget.maxPixels&&extent.width<=caps.maxTextureDimension2D);
    assert(std::abs(double(extent.width)/extent.height-2)<0.005);
    caps.maxTextureDimension2D=512;extent=resolveResolution(2000,1000,4,high.resolution,caps);
    assert(extent.width==512&&extent.height==256);
    extent=resolveResolution(1000,500,0,balanced.resolution,RenderCapabilities{});assert(extent.width==1000);
    assert(resolveResolution(0,20,1,budget,caps).width==1);
    assert(resolveResolution(std::numeric_limits<double>::infinity(),20,1,budget,caps).height==1);
    for(float value:{0.f,-1.f,3.f,std::numeric_limits<float>::quiet_NaN()}) {
        auto invalid=balanced;invalid.resolution.scale=value;rejects([&]{invalid.validate();});
    }
    auto invalid=balanced;invalid.maxShadowMaps=5;rejects([&]{invalid.validate();});
    invalid=balanced;invalid.shadowResolution=123;rejects([&]{invalid.validate();});
    invalid=balanced;invalid.resolution.maxPixels=0;rejects([&]{invalid.validate();});
    rejects([]{RenderQuality::profile(static_cast<QualityProfile>(42));});
    for(auto format:{TextureCompression::BC7,TextureCompression::ETC2RGBA,TextureCompression::ASTC4x4}) {
        CompressedTexture variant;variant.format=format;
        for(auto size:{8u,4u,2u,1u}) variant.levels.push_back({size,size,std::vector<std::uint8_t>(((size+3)/4)*((size+3)/4)*16)});
        variant.validate(8,8);
        auto broken=variant;broken.levels.pop_back();rejects([&]{broken.validate(8,8);});
        broken=variant;broken.levels[1].pixels.pop_back();rejects([&]{broken.validate(8,8);});
        broken=variant;broken.levels[2].width=3;rejects([&]{broken.validate(8,8);});
        broken=variant;broken.levels.push_back(variant.levels.back());rejects([&]{broken.validate(8,8);});
        rejects([&]{variant.validate(7,8);});
    }
    // Adding a variant preserves semantic RGBA fallback and ordinary imports.
    Texture texture;texture.width=texture.height=4;texture.pixels.resize(64,255);
    const auto before=texture.mipChain(TextureSemantic::Color);
    texture.compressed.push_back({TextureCompression::BC7,TextureSemantic::Color,{{4,4,std::vector<std::uint8_t>(16)}, {2,2,std::vector<std::uint8_t>(16)}, {1,1,std::vector<std::uint8_t>(16)}}});
    texture.compressed.front().validate(4,4);
    assert(texture.mipChain(TextureSemantic::Color).back().pixels==before.back().pixels);
}
