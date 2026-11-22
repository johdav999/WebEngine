#pragma once
#include "engine/math.hpp"
#include <cstdint>

namespace engine {
// The author supplies the weight-bearing phase. Heel and ball are separate
// landmarks so a roll or pivot can retain one contact across a phase boundary.
enum class SoleContact : unsigned { Swing=0, Heel=1, Ball=2, Flat=3 };
struct FootSupport {
    std::uint64_t id=1;
    Mat4 localToWorld=Mat4::identity(); // Rigid support pose at this sample.
};
struct SoleSurface { Vec3 point{},normal{0,1,0}; };
struct FootPlantSample {
    std::uint64_t plant=0; // Continuous per-landmark plant serial; zero during swing.
    Vec3 world{},supportLocal{};
    float drift=0,gap=0; // Tangential distance from plant anchor, signed surface clearance, metres.
};
class FootPlant {
public:
    // Authored heel/ball world positions and their independent support projections.
    // Returns the rigid world correction to apply to the ankle's IK goal.
    Mat4 advance(SoleContact, const FootSupport&, const std::array<Vec3,2>& sole,
                 const std::array<SoleSurface,2>& ground);
    // Measure the final skinned sole AFTER solving and applying IK.
    FootPlantSample measure(std::size_t landmark,const FootSupport&,Vec3 renderedWorld,SoleSurface) const;
    void release() noexcept { active_={}; }
    bool active(std::size_t landmark) const { return active_.at(landmark)!=0; }
private:
    std::uint64_t support_=0,serial_=0;
    std::array<Vec3,2> anchors_{};
    std::array<std::uint64_t,2> active_{};
};
}
