#pragma once

#include "engine/scene.hpp"
#include <array>

namespace engine {
// Reuse the cone slot in every light payload. Rectangles have no spotlight angles.
inline std::array<float,4> lightShapeParameters(const SceneLight& light) {
    if(light.type==LightType::Rectangle) {
        const Vec3 right=light.areaRight*(light.areaSize.x*.5f);
        return {right.x,right.y,right.z,light.areaSize.y*.5f};
    }
    return {std::cos(light.innerAngle),std::cos(light.outerAngle),0,0};
}
} // namespace engine
