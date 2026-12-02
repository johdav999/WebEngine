#pragma once
#include "engine/actor.hpp"

namespace engine {
class Scene;
struct Frustum;

struct SceneSpatialIndexOptions {
    bool actors=true;
    bool renderMeshes=true;
};

struct SceneSpatialIndexStats {
    std::size_t actors=0;
    std::size_t boundedMeshes=0;
    std::size_t unboundedMeshes=0;
    bool rebuiltActorTree=false;
    bool rebuiltMeshTree=false;
};

// Optional owner-thread cache. A refresh publishes world positions and bounds
// for a batch of queries. Refresh after scene edits or simulation before relying
// on new positions, enable state, membership, or mesh data. Render meshes capture
// the scene's current presentation poses, including physics interpolation.
class SceneSpatialIndex {
public:
    explicit SceneSpatialIndex(SceneSpatialIndexOptions options={});
    ~SceneSpatialIndex();
    SceneSpatialIndex(const SceneSpatialIndex&)=delete;
    SceneSpatialIndex& operator=(const SceneSpatialIndex&)=delete;

    // Refresh with a different Scene to replace the snapshot. The index stores
    // only copied bounds, masks and handles and does not retain a Scene borrow.
    void refresh(const Scene& scene);
    void clear();
    SceneSpatialIndexStats stats() const;

    // Results replace caller-owned storage in ascending handle-slot order.
    // Detached, disabled and pending-removal nodes are filtered at query time.
    // A scene without a matching publication is rejected.
    void queryActors(const Scene&,Vec3 minimum,Vec3 maximum,std::vector<ActorId>&) const;
    void queryActors(const Scene&,Vec3 center,float radius,std::vector<ActorId>&) const;
    void queryActors(const Scene&,const Frustum&,std::vector<ActorId>&) const;

    // Ordinary meshes use world AABBs for box/sphere queries and transformed
    // local bounds for frustum queries. Bulk instances return one handle for the
    // conservative component bound. Unbounded meshes are frustum candidates only.
    void queryMeshes(const Scene&,Vec3 minimum,Vec3 maximum,std::vector<ComponentId>&,
        std::uint32_t visibilityMask=0xffffffffu) const;
    void queryMeshes(const Scene&,Vec3 center,float radius,std::vector<ComponentId>&,
        std::uint32_t visibilityMask=0xffffffffu) const;
    void queryMeshes(const Scene&,const Frustum&,std::vector<ComponentId>&,
        std::uint32_t visibilityMask=0xffffffffu) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace engine
