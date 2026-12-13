#pragma once

#include "engine/camera_component.hpp"
#include "engine/render_quality.hpp"
#include "engine/render_view.hpp"

namespace engine {
struct ScreenSpaceAoUniform {
    Mat4 inverseProjection;
    std::array<float,4> viewport, bounds, options;
};
static_assert(sizeof(ScreenSpaceAoUniform)==112);

inline ScreenSpaceAoUniform prepareScreenSpaceAo(const ScreenSpaceAmbientOcclusion& settings,
                                                const Mat4& projection, ProjectionMode mode,
                                                const ResolvedRenderView& view, float glHeight=0) {
    const auto& viewport=view.viewport;
    const float top=glHeight>0 ? glHeight-viewport.y-viewport.height : viewport.y;
    const float boundsY=glHeight>0 ? glHeight-float(view.y+view.height) : float(view.y);
    return {
        inverse(projection),
        {viewport.x,top,viewport.width,viewport.height},
        {float(view.x),boundsY,float(view.x+view.width),boundsY+float(view.height)},
        {settings.radius,settings.strength,
         std::abs(projection.m[0])*viewport.width*.5f,
         mode==ProjectionMode::Perspective ? 1.f : 0.f}
    };
}
}
