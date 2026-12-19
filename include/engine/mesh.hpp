#pragma once
#include "engine/math.hpp"
#include "engine/texture.hpp"
#include "engine/material.hpp"
#include "engine/animation.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace engine {
// UV origin is top-left, matching Texture pixel storage and WebGPU sampling.
struct Vertex { Vec3 position; Vec3 normal; Vec2 uv; std::array<float,4> tangent{1,0,0,1}; };
struct MeshPart { std::uint32_t firstIndex=0,indexCount=0,materialIndex=0; };
struct MeshBounds { Vec3 minimum{},maximum{}; bool valid=false; };
struct Mesh;
class RuntimeMeshComponent;
struct MeshEditRange {
    std::size_t offset=0,count=0;
};
struct MeshRevision {
    std::weak_ptr<const Mesh> current,previous;
    std::uint64_t number=0;
    MeshEditRange vertices,indices;
};
class ClusterLod;
class ClusterPageStream;
struct MeshLod { std::shared_ptr<const Mesh> mesh; float maxPixels=0; };
// Presentation-only selection, applied independently to camera pixels and shadow
// texels. Negative fixed levels select automatically; level zero is full detail.
struct MeshLodPolicy {
    float cameraScale=1,shadowScale=1;
    int cameraLevel=-1,shadowLevel=-1;
    void validate() const {
        if(!std::isfinite(cameraScale)||!std::isfinite(shadowScale)||cameraScale<=0||shadowScale<=0||cameraScale>64||shadowScale>64||
            cameraLevel < -1||shadowLevel < -1||cameraLevel>16||shadowLevel>16) throw std::invalid_argument("Invalid mesh LOD policy");
    }
};
// Additive offsets in mesh-local space, before skeletal skinning. Empty normal or
// tangent streams preserve the base attribute. Position offsets cover every vertex.
struct MorphTarget {
    std::string name;
    std::vector<Vec3> positions,normals,tangents;
    float defaultWeight=0;
};
struct MorphPose {
    std::vector<Vertex> vertices;
    std::uint64_t revision=0;
};
// Versioned, bounded preparation recipe. Caches remain transient; archives rebuild
// them before publishing a resource. Locks refer to the exact saved base vertices.
struct MeshLodRecipe {
    std::uint32_t version=1,levels=3;
    bool lockBorders=true;
    std::vector<std::uint8_t> lockedVertices;
};
struct Mesh {
    std::vector<MeshLod> lods; // Shared derived static geometry; level zero is this mesh.
    std::shared_ptr<const ClusterLod> clusterLod; // Optional derived static geometry.
    std::shared_ptr<ClusterPageStream> clusterStream; // Optional owner-thread presentation residency.
    std::optional<MeshLodRecipe> lodRecipe;
    std::vector<Vertex> vertices;
    std::vector<MorphTarget> morphTargets;
    std::vector<SkinVertex> skin; // Empty for static meshes; one entry per vertex otherwise.
    std::shared_ptr<const Skeleton> skeleton;
    std::vector<std::uint32_t> indices;
    std::vector<std::shared_ptr<const Material>> materials;
    std::vector<MeshPart> parts;
    std::vector<std::string> warnings;
    static std::shared_ptr<const Mesh> cube();
    static std::shared_ptr<const Mesh> plane(float size=1);
    static std::shared_ptr<const Mesh> sphere(std::uint32_t segments=32,std::uint32_t rings=16);
    void generateTangents(); // Call after final UV/geometry conversion, before publishing.
    void validateMorphTargets() const;
    const MeshBounds& localBounds() const;
    // Revision metadata belongs to the exact runtime snapshot, including after copies.
    const MeshRevision* runtimeRevision() const {
        return revision_.number&&revision_.current.lock().get()==this?&revision_:nullptr;
    }
    // Call after editing positions in place; published mesh resources are immutable.
    void invalidateBounds() { boundsData_=nullptr;clusterLod.reset();clusterStream.reset(); }
private:
    friend class RuntimeMeshComponent;
    MeshRevision revision_;
    mutable MeshBounds bounds_;
    mutable const Vertex* boundsData_=nullptr;
    mutable std::size_t boundsSize_=0;
};
} // namespace engine
