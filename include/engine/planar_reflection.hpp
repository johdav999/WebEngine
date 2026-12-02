#pragma once
#include "engine/math.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace engine {
class Scene;
struct MeshDraw;

struct PlanarReflection {
    std::array<float,4> plane{}; // World plane oriented toward the viewing eye.
    Mat4 mirror=Mat4::identity();
};

// One shared opaque capture per view. Receivers use their transformed local XZ plane.
bool planarReflectionRequired(const Scene&,std::uint32_t visibilityMask=0xffffffffu);
std::optional<PlanarReflection> planarReflection(std::span<const MeshDraw>,Vec3 eye);
} // namespace engine
