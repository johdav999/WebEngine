#pragma once
#include "engine/hair_strands.hpp"

namespace engine {
// All positions/accelerations use the same mesh-local metre frame as the groom.
// Equal endpoints describe a sphere; otherwise this is a capsule.
struct HairStrandCollider { Vec3 a{},b{};float radius=.01f; };
struct HairStrandDynamicsOptions {
    double fixedStep=1.0/120.0;
    std::uint32_t maxSubsteps=4,constraintIterations=4;
    float damping=8,shapeStiffness=40,maxDisplacement=.025f,collisionFriction=.2f;
    Vec3 gravity{},windAcceleration{};
    std::size_t maxParticles=1048576;
};
struct HairStrandDynamicsDiagnostics {
    std::uint64_t simulatedSteps=0;
    double droppedSeconds=0;
    float maxDisplacement=0;
    bool sleeping=true;
};
// Caller-owned, noncopyable simulation. Shared immutable bindings never contain
// mutable particle state. Call once with the caller's chosen simulation delta;
// neither visibility, camera, culling nor renderer clocks are inputs.
class HairStrandDynamics final {
public:
    explicit HairStrandDynamics(std::shared_ptr<const HairStrandBinding>,const HairStrandDynamicsOptions& ={});
    ~HairStrandDynamics();
    HairStrandDynamics(HairStrandDynamics&&) noexcept;
    HairStrandDynamics& operator=(HairStrandDynamics&&) noexcept;
    HairStrandDynamics(const HairStrandDynamics&)=delete;
    HairStrandDynamics& operator=(const HairStrandDynamics&)=delete;
    std::shared_ptr<const MorphPose> update(std::span<const Vertex> finalSurface,
        std::span<const std::uint32_t> indices,double deltaSeconds,std::uint64_t surfaceRevision);
    void setForces(Vec3 gravity,Vec3 windAcceleration);
    void setColliders(std::span<const HairStrandCollider>);
    // Clears inertia and accumulated time. Next update starts from its attached
    // groom. Previously returned immutable poses remain valid.
    void reset();
    const std::shared_ptr<const MorphPose>& pose() const noexcept;
    const HairStrandDynamicsDiagnostics& diagnostics() const noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace engine
