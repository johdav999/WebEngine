#pragma once
#include "engine/scene.hpp"
#include "engine/spline.hpp"
#include <compare>
#include <functional>
#include <optional>
#include <span>

namespace engine {
struct ProceduralCell {
    std::int32_t x=0,z=0;
    auto operator<=>(const ProceduralCell&) const=default;
};
struct ProceduralPlacementId {
    std::uint32_t rule=0;
    std::int32_t x=0,z=0; // Scatter lattice coordinates, or spline station ordinal and zero.
    auto operator<=>(const ProceduralPlacementId&) const=default;
};
struct ProceduralArea {Vec2 minimum{},maximum{};}; // World X/Z
struct ProceduralSurface {
    float height=0;
    Vec3 normal{0,1,0};
    std::uint32_t mask=0xffffffff;
};
using ProceduralSampler=std::function<std::optional<ProceduralSurface>(Vec2)>;
struct ProceduralVariant {
    std::uint32_t id=1,weight=1;
    std::shared_ptr<const Mesh> mesh;
};
struct ProceduralSplinePlacement {
    std::shared_ptr<const SplineAsset> spline; // World-space X/Z path.
    double spacing=4,phase=0;                  // Arc-length metres.
    float lateralOffset=0;                    // Right of travel, in world metres.
    bool alignToTangent=true;                 // Local +Z follows the horizontal tangent.
};
struct ProceduralRule {
    std::uint32_t id=1;
    std::vector<ProceduralVariant> variants;
    float density=.1f,minimumSpacing=1;
    float minimumHeight=-100000,maximumHeight=100000,maximumSlope=pi/3;
    float minimumScale=.8f,maximumScale=1.2f;
    std::uint32_t surfaceMask=0xffffffff;
    bool castsShadow=true;
    std::optional<ProceduralSplinePlacement> splinePlacement; // Uses stations in place of lattice density/spacing.
};
struct ProceduralDefinition {
    std::uint64_t seed=1;
    float cellSize=16;
    std::uint32_t maxCandidatesPerCell=4096,maxPlacementsPerCell=2048;
    std::vector<ProceduralRule> rules;
};
struct ProceduralPlacement;
class ProceduralCatalog final {
public:
    static std::shared_ptr<const ProceduralCatalog> create(ProceduralDefinition);
    const ProceduralDefinition& definition() const {return definition_;}
private:
    struct SplineCandidate {
        ProceduralCell cell;
        std::uint32_t rule;
        std::int32_t station;
        Vec2 point;
        float heading;
    };
    ProceduralCatalog(ProceduralDefinition value,std::vector<SplineCandidate> stations)
        :definition_(std::move(value)),stations_(std::move(stations)) {}
    friend std::vector<ProceduralPlacement> generateProceduralCell(const ProceduralCatalog&,ProceduralCell,
        const ProceduralSampler&,std::span<const ProceduralArea>);
    ProceduralDefinition definition_;
    std::vector<SplineCandidate> stations_;
};
struct ProceduralPlacement {
    ProceduralPlacementId id;
    std::uint32_t variant=0;
    Transform transform;
};
// Bounded deterministic generation; candidates belong to half-open cells.
std::vector<ProceduralPlacement> generateProceduralCell(const ProceduralCatalog&,ProceduralCell,
    const ProceduralSampler&,std::span<const ProceduralArea> exclusions={});

struct ProceduralStreamSettings {
    std::uint32_t radius=1,hysteresisCells=1,maxResidentCells=32,cellsPerUpdate=2;
};
struct ProceduralStreamStats {
    std::size_t residentCells=0,placements=0,pending=0;
    std::uint64_t built=0,retired=0;
};
// Owner-thread decorative projection. The Scene outlives the stream. The
// sampler uses source-space simulation data and must not mutate this owner.
class ProceduralStream final {
public:
    ProceduralStream(Scene&,std::shared_ptr<const ProceduralCatalog>,ProceduralSampler,ProceduralStreamSettings={});
    ~ProceduralStream();
    ProceduralStream(const ProceduralStream&)=delete;
    ProceduralStream& operator=(const ProceduralStream&)=delete;

    void setFocus(Vec2);
    void update(); // Processes a bounded number of requested/dirty cells.
    void cancelPending(); // Suspend generation; resident results remain visible.
    void invalidate(ProceduralArea); // Mark intersecting resident cells dirty.
    void setExclusions(std::vector<ProceduralArea>);
    void clear();
    const ProceduralStreamStats& stats() const;
    ActorId cellActor(ProceduralCell) const;
    std::span<const ProceduralPlacement> placements(ProceduralCell) const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
