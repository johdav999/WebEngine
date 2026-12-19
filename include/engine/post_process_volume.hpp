#pragma once
#include "engine/math.hpp"
#include <cstdint>
#include <optional>
#include <span>

namespace engine {
struct PostProcessing;

// World-space box and soft exterior transition. Overrides compose from lower
// to higher priority; ties keep the order provided by the application.
struct PostProcessVolume {
    Vec3 minimum{-1,-1,-1},maximum{1,1,1};
    float blendDistance=0,weight=1;
    std::int32_t priority=0;
    std::optional<float> exposure,bloomStrength,saturation,contrast;
    std::optional<float> localExposureStrength;
    void validate() const;
};

// Consumes validated volumes in ascending priority order.
PostProcessing blendPostProcessing(PostProcessing base,std::span<const PostProcessVolume> volumes,Vec3 position);
}
