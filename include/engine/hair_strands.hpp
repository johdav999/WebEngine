#pragma once
#include "engine/mesh.hpp"
#include <span>

namespace engine {
// Source curves use common mesh-local right-handed Y-up meters. Radius is a
// physical radius, not diameter. A zero tip radius is allowed.
struct HairStrandPoint { Vec3 position; float radius=.00004f; };
struct HairStrandCurve {
    std::uint32_t firstPoint=0,pointCount=0;
    Vec2 rootUv{};
    std::uint32_t seed=0;
};
struct HairStrandLimits {
    std::size_t maxFileBytes=256u*1024u*1024u;
    std::size_t maxCurves=262144,maxPoints=8388608,maxPointsPerCurve=4096;
};
// Immutable, IO-free source data. WEHS0001 is documented in docs/hair-strands.md.
class HairStrandAsset final {
public:
    static std::shared_ptr<const HairStrandAsset> load(std::span<const std::byte>,const HairStrandLimits& ={});
    static std::shared_ptr<const HairStrandAsset> create(std::span<const HairStrandCurve>,std::span<const HairStrandPoint>,const HairStrandLimits& ={});
    const std::vector<HairStrandCurve>& curves() const noexcept {return curves_;}
    const std::vector<HairStrandPoint>& points() const noexcept {return points_;}
private:
    std::vector<HairStrandCurve> curves_;
    std::vector<HairStrandPoint> points_;
};
struct HairStrandGeometryOptions {
    float density=1,radiusScale=1;
    std::uint32_t maxCurves=12000,maxPointsPerCurve=24,tubeSides=3;
    std::size_t maxVertices=2000000,maxIndices=12000000;
};
struct HairStrandVertexRange {std::uint32_t firstVertex=0,vertexCount=0;};
// Preparation-only density/resampling; it never advances simulation. Individually
// tessellated tapered tubes have transported radial frames and strand tangents,
// and use ordinary portable mesh/PBR rendering on every backend, not hair cards.
class HairStrandGeometry final {
public:
    static std::shared_ptr<const HairStrandGeometry> create(std::shared_ptr<const HairStrandAsset>,
        const HairStrandGeometryOptions& ={},std::shared_ptr<const Material> material={});
    const std::shared_ptr<const HairStrandAsset>& asset() const noexcept {return asset_;}
    const std::shared_ptr<const Mesh>& mesh() const noexcept {return mesh_;}
    const std::vector<std::uint32_t>& selectedCurveIndices() const noexcept {return selected_;}
    const std::vector<HairStrandVertexRange>& vertexRanges() const noexcept {return ranges_;}
    std::size_t curveCount() const noexcept {return selected_.size();}
    std::size_t pointCount() const noexcept {return pointCount_;}
    std::size_t vertexCount() const noexcept {return mesh_->vertices.size();}
private:
    std::shared_ptr<const HairStrandAsset> asset_;
    std::shared_ptr<const Mesh> mesh_;
    std::vector<std::uint32_t> selected_;
    std::vector<HairStrandVertexRange> ranges_;
    std::size_t pointCount_=0;
};
struct HairStrandRootBinding {std::uint32_t triangle=0;Vec3 barycentric{1,0,0};};
struct HairStrandBindingLimits {
    std::size_t maxSurfaceVertices=1048576,maxSurfaceIndices=3145728;
    float maxRootDistance=.1f,maxStrandOffset=2;
};
// Roots cover the geometry's SELECTED curves, in selectedCurveIndices() order.
// Each root frame rigidly transports its strand's authored shape. This is scalp
// attachment, not strand dynamics or a second skeletal skinning pass.
class HairStrandBinding final {
public:
    static std::shared_ptr<const HairStrandBinding> create(std::shared_ptr<const HairStrandGeometry>,
        const Mesh& neutralSurface,std::span<const HairStrandRootBinding>,const HairStrandBindingLimits& ={});
    const std::shared_ptr<const HairStrandGeometry>& geometry() const noexcept {return geometry_;}
    const std::shared_ptr<const Mesh>& mesh() const noexcept {return geometry_->mesh();}
    const std::vector<HairStrandRootBinding>& roots() const noexcept {return roots_;}
    std::shared_ptr<const MorphPose> deform(std::span<const Vertex> finalSurface,
        std::span<const std::uint32_t> surfaceIndices,std::uint64_t revision) const;
private:
    struct RestFrame {Vec3 origin,x,y,z;};
    std::shared_ptr<const HairStrandGeometry> geometry_;
    std::vector<HairStrandRootBinding> roots_;
    std::vector<RestFrame> restFrames_;
    std::vector<std::uint32_t> surfaceIndices_;
    std::size_t surfaceVertexCount_=0;
};
} // namespace engine
