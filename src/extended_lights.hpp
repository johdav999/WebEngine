#pragma once

#include "area_light_render.hpp"
#include "engine/camera_component.hpp"
#include "engine/view_lighting.hpp"

namespace engine {
inline constexpr std::size_t extendedLightCapacity=24;

struct DirectLightUniform {
    std::array<float,4> positionType,directionRange,colorIntensity,cone;
};
static_assert(sizeof(DirectLightUniform)==64);

inline DirectLightUniform directLightUniform(const SceneLight& light) {
    return {{light.position.x,light.position.y,light.position.z,float(light.type)},
            {light.direction.x,light.direction.y,light.direction.z,light.range},
            {light.color.x,light.color.y,light.color.z,light.intensity},lightShapeParameters(light)};
}

struct alignas(16) ExtendedLightUniform {
    std::array<float,4> options{}; // x: count
    std::array<DirectLightUniform,extendedLightCapacity> lights{};
};
static_assert(sizeof(ExtendedLightUniform)==16+64*extendedLightCapacity);

// The primary list owns the shadow and volume indices. Keep that list stable
// and select extra direct lights from the same visibility-filtered scene frame.
inline ExtendedLightUniform selectExtendedLights(std::span<const SceneLight> lights,
                                                  const ViewLighting& primary,const Frustum& frustum) {
    ExtendedLightUniform result;
    std::size_t count=0;
    const auto selected=std::span(primary.lights).first(primary.lightCount);
    for(const auto& light:lights) {
        if(light.type==LightType::Directional||!(light.intensity>0)||!(light.range>0)) continue;
        if(std::any_of(selected.begin(),selected.end(),[&](const auto& entry){return entry.component==light.component;})) continue;
        // Each rectangle sample has its own range measured from the emitter.
        const float radius=light.range+(light.type==LightType::Rectangle?
            .5f*std::hypot(light.areaSize.x,light.areaSize.y):0.f);
        if(!frustum.intersectsSphere(light.position,radius)) continue;
        result.lights[count++]=directLightUniform(light);
        if(count==result.lights.size()) break;
    }
    result.options[0]=float(count);
    return result;
}
} // namespace engine
