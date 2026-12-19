#pragma once
#include "engine/mesh_component.hpp"

namespace engine {
class ColliderComponent;
class RigidBodyComponent;
class CollisionShape;

struct RuntimeMeshUpdate {
    std::size_t firstVertex=0,firstIndex=0;
    std::span<const Vertex> vertices;
    std::span<const std::uint32_t> indices;
};

// Edit on the idle scene owner. Every successful commit publishes a new immutable
// mesh usable by ordinary passes and geometry queries. Runtime state is game-owned.
class RuntimeMeshComponent final : public MeshComponent {
public:
    static constexpr std::size_t maxVertices=262144,maxIndices=786432;
    RuntimeMeshComponent(std::string name,const Mesh& source,bool staticCollision=false);
    std::string_view typeName() const noexcept override {return "RuntimeMeshComponent";}
    std::uint64_t revision() const {return revision_;}
    void updateGeometry(const RuntimeMeshUpdate&);
    // Replaces topology and parts; material definitions are retained.
    void replaceGeometry(std::span<const Vertex>,std::span<const std::uint32_t>,std::span<const MeshPart> parts={});
    bool staticCollision() const {return collider_!=nullptr;}
    void validate() const override;
private:
    void publish(std::shared_ptr<Mesh>,MeshEditRange vertices={},MeshEditRange indices={});
    std::shared_ptr<const Mesh> current_,previous_;
    std::shared_ptr<const CollisionShape> collision_;
    ColliderComponent* collider_=nullptr;
    RigidBodyComponent* body_=nullptr;
    std::uint64_t revision_=0;
};
}
