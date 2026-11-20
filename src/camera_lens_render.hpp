#pragma once
#include "engine/render_view.hpp"

namespace engine {
struct LensUniform {
    using Vector=std::array<float,4>;
    Vector rect{},effects{},focus{},options{};
    std::array<Vector,CameraLens::maxInstructions> instructions{},constants{};
};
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
template<class Draw> void forLensViews(const RenderViews& views,std::span<const ResolvedRenderView> resolved,double seconds,Draw draw) {
    bool started=false;
    for(const auto& view:resolved) {
        const auto& camera=*views.views()[view.index].camera;
        started|=camera.lens().active();
        if(started)draw(view,camera.lens().active()?prepareLens(camera,view,seconds):LensUniform{});
    }
}
}
