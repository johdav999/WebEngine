#pragma once
#include "engine/animation_library.hpp"

namespace engine {
// Capture a studio's actual donor rest skeleton. No guessed bone lengths or axes.
// Profiles contain no skin bindings, animation samples or renderer state.
class MixamoRigProfile {
public:
    static constexpr unsigned version = 1;
    explicit MixamoRigProfile(const Skeleton& reference);
    const auto& joints() const { return rest_.joints; }
    // Same exact name/hierarchy/local matrix checks as AnimationLibrary::append.
    void validate(const Skeleton& candidate) const;
    // Direct import only. Never falls back to retargeting on a mismatch.
    std::shared_ptr<const AnimationLibrary> import(
        const AnimationLibrary& destination, const Skeleton& source) const;
private:
    Skeleton rest_;
};

struct MixamoMotionReport {
    Vec3 hipTravel{};
    float loopError = 0;            // largest endpoint joint gap after removing planar travel
    float maxJointStepRadians = 0;  // largest consecutive local rotation
    std::string fastestJoint;
    float lowestToe = 0;            // Y relative to the supplied floor
    float maxContactSpeed = 0;      // XZ speed of low toe joints, including actor movement
    std::size_t contactIntervals = 0;
};
// Model space, metres, Y up. Supply actor velocity only for in-place clips.
// Toe measurements are contact proxies. Inspect actual skinned soles separately.
MixamoMotionReport inspectMixamoMotion(const Skeleton&, std::size_t clip, Vec3 velocity = {},
                                       float floor = 0, float contactHeight = .025f);
}
