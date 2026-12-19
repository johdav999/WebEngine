#include "engine/runtime_mesh.hpp"
#include "engine/actor.hpp"
#include "engine/collider_component.hpp"
#include "engine/rigid_body_component.hpp"
#include "engine/scene.hpp"
#include <algorithm>
#include <limits>

namespace engine {
namespace {
void checkSize(std::size_t vertices,std::size_t indices,std::size_t parts,bool collision) {
    if(vertices<3||vertices>RuntimeMeshComponent::maxVertices||indices<3||
       indices>RuntimeMeshComponent::maxIndices||indices%3||parts>1024||
       (collision&&(vertices>100000||indices>300000)))
        throw std::invalid_argument("Invalid runtime mesh size");
}
void checkGeometry(const Mesh& mesh) {
    for(const auto& v:mesh.vertices) {
        const auto finite=[](Vec3 x) {return std::isfinite(x.x)&&std::isfinite(x.y)&&std::isfinite(x.z);};
        if(!finite(v.position)||!finite(v.normal)||!std::isfinite(v.uv.x)||!std::isfinite(v.uv.y)||
           !std::ranges::all_of(v.tangent,[](float x){return std::isfinite(x);}))
            throw std::invalid_argument("Nonfinite runtime mesh vertex");
    }
    for(auto index:mesh.indices)if(index>=mesh.vertices.size())
        throw std::invalid_argument("Runtime mesh index out of bounds");
    std::size_t covered=0;
    for(const auto& part:mesh.parts) {
        if(part.firstIndex!=covered||!part.indexCount||part.indexCount%3||part.indexCount>mesh.indices.size()-covered||
           part.materialIndex>=std::max<std::size_t>(1,mesh.materials.size()))
            throw std::invalid_argument("Invalid runtime mesh part");
        covered+=part.indexCount;
    }
    if(!mesh.parts.empty()&&covered!=mesh.indices.size())throw std::invalid_argument("Runtime mesh parts must cover all indices");
}
std::shared_ptr<Mesh> geometry(std::span<const Vertex> vertices,std::span<const std::uint32_t> indices,
                               std::span<const MeshPart> parts) {
    auto result=std::make_shared<Mesh>();
    result->vertices.assign(vertices.begin(),vertices.end());
    result->indices.assign(indices.begin(),indices.end());
    result->parts.assign(parts.begin(),parts.end());
    return result;
}
}

RuntimeMeshComponent::RuntimeMeshComponent(std::string name,const Mesh& source,bool staticCollision)
    :MeshComponent(std::move(name),{}) {
    checkSize(source.vertices.size(),source.indices.size(),source.parts.size(),staticCollision);
    if(source.skeleton||!source.skin.empty()||!source.morphTargets.empty()||source.materials.size()>1024)
        throw std::invalid_argument("Runtime meshes require rigid base geometry and at most 1024 materials");
    for(const auto& material:source.materials)if(material)material->validate();
    auto initial=geometry(source.vertices,source.indices,source.parts);
    initial->materials=source.materials;
    if(staticCollision) {
        RigidBodySettings settings;
        settings.motion=BodyMotion::Static;
        body_=&addChild<RigidBodyComponent>("Runtime mesh static body",settings);
        collider_=&addChild<ColliderComponent>("Runtime mesh collision",CollisionShape::box({.1f,.1f,.1f}));
        protectChild(*body_);
        protectChild(*collider_);
    }
    publish(std::move(initial));
}

void RuntimeMeshComponent::updateGeometry(const RuntimeMeshUpdate& update) {
    requireIdle();
    validate();
    if(update.vertices.empty()&&update.indices.empty())return;
    const auto fits=[](std::size_t offset,std::size_t count,std::size_t size){return offset<=size&&count<=size-offset;};
    if((!update.vertices.empty()&&!fits(update.firstVertex,update.vertices.size(),current_->vertices.size()))||
       (!update.indices.empty()&&!fits(update.firstIndex,update.indices.size(),current_->indices.size())))
        throw std::out_of_range("Runtime mesh edit exceeds its vertex or index range");
    auto next=geometry(current_->vertices,current_->indices,current_->parts);
    next->materials=current_->materials;
    if(!update.vertices.empty())std::ranges::copy(update.vertices,next->vertices.begin()+update.firstVertex);
    if(!update.indices.empty())std::ranges::copy(update.indices,next->indices.begin()+update.firstIndex);
    publish(std::move(next),{update.firstVertex,update.vertices.size()},{update.firstIndex,update.indices.size()});
}

void RuntimeMeshComponent::replaceGeometry(std::span<const Vertex> vertices,std::span<const std::uint32_t> indices,
                                           std::span<const MeshPart> parts) {
    requireIdle();
    validate();
    checkSize(vertices.size(),indices.size(),parts.size(),staticCollision());
    auto next=geometry(vertices,indices,parts);
    next->materials=current_->materials;
    publish(std::move(next));
}

void RuntimeMeshComponent::publish(std::shared_ptr<Mesh> next,MeshEditRange vertices,MeshEditRange indices) {
    checkGeometry(*next);
    if(revision_==std::numeric_limits<std::uint64_t>::max())throw std::overflow_error("Runtime mesh revision exhausted");
    std::shared_ptr<const CollisionShape> shape;
    if(collider_) {
        std::vector<Vec3> positions;
        positions.reserve(next->vertices.size());
        for(const auto& vertex:next->vertices)positions.push_back(vertex.position);
        shape=CollisionShape::triangleMesh(positions,next->indices);
    }
    (void)next->localBounds();
    const bool partial=vertices.count||indices.count;
    next->revision_={next,partial?current_:nullptr,revision_+1,vertices,indices};
    if(collider_)collider_->setShape(shape);
    collision_=std::move(shape);
    previous_=partial?current_:nullptr;
    current_=std::move(next);
    mesh=current_;
    ++revision_;
}

void RuntimeMeshComponent::validate() const {
    MeshComponent::validate();
    if(mesh!=current_)throw std::invalid_argument("Use runtime mesh editing APIs to replace its geometry");
    if(!collider_)return;
    if(collider_->shape()!=collision_||!body_->enabled||!collider_->enabled||
       body_->settings().motion!=BodyMotion::Static||body_->settings().isSensor||
       transform.matrix().m!=Mat4::identity().m||collider_->transform.matrix().m!=Mat4::identity().m)
        throw std::invalid_argument("Runtime mesh collision requires its managed identity-local static components");
    if(owner()&&(owner()->parent()!=scene()||owner()->getComponents<RigidBodyComponent>().size()!=1||
                 owner()->getComponents<ColliderComponent>().size()!=1))
        throw std::invalid_argument("Runtime mesh collision requires its own scene-root actor");
}
}
