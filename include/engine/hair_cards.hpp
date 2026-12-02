#pragma once
#include "engine/mesh.hpp"
#include <span>

namespace engine {
// One attachment per card vertex. Several vertices may share the same root to
// preserve an entire card's rest shape. Triangle is an index into indices/3.
struct HairCardVertexBinding {
    std::uint32_t triangle=0;
    Vec3 barycentric{1,0,0};
};
struct HairCardLimits {
    std::size_t maxCardVertices=262144, maxSurfaceVertices=1048576;
    std::size_t maxSurfaceIndices=3145728;
    float maxRootOffset=2; // Meters in common mesh-local coordinates.
};
// Immutable surface attachment. No scene, clock, IO, simulation or renderer.
// Source and cards use the same right-handed, Y-up meter space. Supply the final
// morphed AND skinned surface to deform(); do not skin the resulting cards again.
class HairCardBinding final {
public:
    static std::shared_ptr<const HairCardBinding> create(
        std::shared_ptr<const Mesh> cards, const Mesh& neutralSurface,
        std::span<const HairCardVertexBinding> roots, const HairCardLimits& limits={});
    // Bounded preparation helper for explicitly authored root positions, one per
    // card vertex (repeat a root to bind a whole card). Brute-force nearest-triangle
    // projection; repeated root positions share one search. Equal-distance ties
    // choose the first triangle. No tip/root guess.
    static std::shared_ptr<const HairCardBinding> project(
        std::shared_ptr<const Mesh> cards, const Mesh& neutralSurface,
        std::span<const Vec3> rootPositions, float maxDistance=.02f,
        std::size_t maxTriangleTests=64000000, const HairCardLimits& limits={});
    const std::shared_ptr<const Mesh>& mesh() const noexcept { return mesh_; }
    const std::vector<HairCardVertexBinding>& roots() const noexcept { return roots_; }
    std::uint64_t surfaceTopologyHash() const noexcept { return topologyHash_; }
    // Every candidate is completely validated before returning a new immutable
    // snapshot. Existing published output is never modified on success or error.
    // Exact source index ordering is checked as well as its fingerprint/count.
    std::shared_ptr<const MorphPose> deform(std::span<const Vertex> finalSurface,
        std::span<const std::uint32_t> surfaceIndices, std::uint64_t revision) const;
private:
    struct LocalVertex { Vec3 offset,normal,tangent; };
    std::shared_ptr<const Mesh> mesh_;
    std::vector<HairCardVertexBinding> roots_;
    std::vector<LocalVertex> local_;
    std::vector<std::uint32_t> surfaceIndices_;
    std::size_t surfaceVertexCount_=0;
    std::uint64_t topologyHash_=0;
};
} // namespace engine
