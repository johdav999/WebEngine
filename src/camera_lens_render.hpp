#pragma once
#include "engine/render_view.hpp"
#include "engine/render_quality.hpp"
#include "engine/scene.hpp"

namespace engine {
struct LensUniform {
    using Vector=std::array<float,4>;
    Vector rect{},effects{},focus{},options{};
    std::array<Vector,CameraLens::maxInstructions> instructions{},constants{};
};
struct LocalExposureUniform {
    std::array<float,4> parameters{},rect{};
};
inline LocalExposureUniform prepareLocalExposure(const PostProcessing& post,const ResolvedRenderView* view) {
    if(!view||post.localExposure.strength==0||post.localExposure.maxStops==0)return {};
    const auto& local=post.localExposure;
    return {{local.strength,local.radiusPixels,local.maxStops,local.edgeSensitivity},
            {float(view->x),float(view->y),float(view->width),float(view->height)}};
}
inline LensUniform prepareLens(const CameraComponent& camera,const ResolvedRenderView& view,double seconds) {
    const auto& lens=camera.lens();LensUniform data;
    data.rect={float(view.x),float(view.y),float(view.width),float(view.height)};
    data.effects={lens.vignette,lens.filmGrain,lens.chromaticAberration,lens.scanlines};
    data.focus={lens.focusDistance,lens.focusBlur,camera.nearPlane,camera.farPlane};
    data.options={float(std::fmod(seconds,4096.0)),lens.diffusion,float(lens.program.size()),camera.projectionMode()==ProjectionMode::Orthographic?1.f:0.f};
    for(std::size_t n=0;n<lens.program.size();++n) {
        const auto& i=lens.program[n];data.instructions[n]={float(i.op),float(i.destination),float(i.left),float(i.right)};
        data.constants[n]=i.value;
    }
    return data;
}
// The neutral first draw covers margins. Recompose window rectangles in order
// from the first affected view so a later neutral inset overrides earlier effects.
template<class Draw> void forLensViews(const RenderViews& views,std::span<const ResolvedRenderView> resolved,double seconds,Draw draw,
                                       bool recomposeAll=false) {
    bool started=recomposeAll;
    for(const auto& view:resolved) {
        const auto& camera=*views.views()[view.index].camera;
        started|=camera.lens().active();
        if(started)draw(view,camera.lens().active()?prepareLens(camera,view,seconds):LensUniform{});
    }
}
inline PostProcessing cameraPostProcessing(const Scene& scene,const RenderViews& views,const ResolvedRenderView& view,
                                           const PostProcessing& base) {
    return blendPostProcessing(base,scene.postProcessVolumes(),views.views()[view.index].camera->worldPosition());
}
inline bool anyPostBloom(const Scene& scene,const RenderViews& views,std::span<const ResolvedRenderView> resolved,const PostProcessing& base) {
    return base.bloomStrength>0||std::ranges::any_of(resolved,[&](const auto& view) {
        return cameraPostProcessing(scene,views,view,base).bloomStrength>0;
    });
}
}
