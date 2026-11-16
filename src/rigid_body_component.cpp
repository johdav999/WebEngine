#include "engine/rigid_body_component.hpp"
#include "engine/physics.hpp"
#include "engine/scene.hpp"

namespace engine {
void BuoyancySettings::validate() const {
    for(auto v:{surfacePosition,surfaceNormal,fluidVelocity})
        for(float f:{v.x,v.y,v.z}) if(!std::isfinite(f)) throw std::invalid_argument("Invalid buoyancy vector");
    const float n=dot(surfaceNormal,surfaceNormal);
    if(!std::isfinite(n)||n<1e-8f) throw std::invalid_argument("Invalid buoyancy surface normal");
    for(float f:{buoyancy,linearDrag,angularDrag})
        if(!std::isfinite(f)||f<0||f>100) throw std::invalid_argument("Invalid buoyancy coefficient (0..100)");
}
void RigidBodySettings::validate() const {
    for(float value:{centerOfMassOffset.x,centerOfMassOffset.y,centerOfMassOffset.z}) if(!std::isfinite(value)||std::abs(value)>100) throw std::invalid_argument("Invalid COM offset");
    for(float value:{inertiaScale.x,inertiaScale.y,inertiaScale.z}) if(!std::isfinite(value)||value<.001f||value>1000) throw std::invalid_argument("Invalid inertia scale");
    if(motion!=BodyMotion::Static&&motion!=BodyMotion::Dynamic&&motion!=BodyMotion::Kinematic) throw std::invalid_argument("Invalid body motion");
    if(!std::isfinite(mass)||mass<=0||!std::isfinite(friction)||friction<0||friction>1
        ||!std::isfinite(restitution)||restitution<0||restitution>1||!std::isfinite(gravityFactor)
        ||!std::isfinite(linearDamping)||linearDamping<0||linearDamping>1
        ||!std::isfinite(angularDamping)||angularDamping<0||angularDamping>1||collisionLayer>=16)
        throw std::invalid_argument("Invalid rigid body settings");
}
RigidBodyComponent::RigidBodyComponent(std::string name,RigidBodySettings settings):Component(std::move(name)) { configure(settings); }
void RigidBodyComponent::configure(const RigidBodySettings& settings) { settings.validate();settings_=settings; }
void RigidBodyComponent::validate() const {
    Component::validate();settings_.validate();
    const auto& t=transform;
    if(t.position.x||t.position.y||t.position.z||t.rotation.x||t.rotation.y||t.rotation.z||t.scale.x!=1||t.scale.y!=1||t.scale.z!=1)
        throw std::invalid_argument("Rigid body component transform must be identity; position its actor");
}
namespace {
PhysicsWorld& world(const RigidBodyComponent& body) {
    if(!body.scene()||!body.scene()->physicsIfCreated()||!body.hasBody()) throw std::logic_error("Rigid body is not active; call scene.update(0) first");
    return *const_cast<Scene*>(body.scene())->physicsIfCreated();
}
}
bool RigidBodyComponent::hasBody() const { return scene()&&scene()->physicsIfCreated()&&scene()->physicsIfCreated()->hasBody(id()); }
Vec3 RigidBodyComponent::linearVelocity() const { return world(*this).velocity(id(),false); }
Vec3 RigidBodyComponent::angularVelocity() const { return world(*this).velocity(id(),true); }
void RigidBodyComponent::setLinearVelocity(Vec3 value) { world(*this).command(id(),value,0); }
void RigidBodyComponent::setAngularVelocity(Vec3 value) { world(*this).command(id(),value,1); }
void RigidBodyComponent::addForce(Vec3 value) { world(*this).command(id(),value,2); }
void RigidBodyComponent::addTorque(Vec3 value) { world(*this).command(id(),value,4); }
void RigidBodyComponent::addForceAtPosition(Vec3 value,Vec3 point) {world(*this).bodyPointCommand(id(),value,point,0);}
void RigidBodyComponent::addImpulseAtPosition(Vec3 value,Vec3 point) {world(*this).bodyPointCommand(id(),value,point,1);}
Vec3 RigidBodyComponent::pointVelocity(Vec3 point) const {return world(*this).pointVelocity(id(),point);}
void RigidBodyComponent::addImpulse(Vec3 value) { world(*this).command(id(),value,3); }
bool RigidBodyComponent::applyBuoyancyImpulse(const BuoyancySettings& settings,double seconds) {
    settings.validate();
    if(!std::isfinite(seconds)||seconds<=0||seconds>.25) throw std::invalid_argument("Invalid buoyancy step");
    return world(*this).buoyancyImpulse(id(),settings,seconds);
}
void RigidBodyComponent::teleport(const Transform& pose,bool clearVelocity) { world(*this).teleport(id(),pose,clearVelocity); }
void RigidBodyComponent::moveKinematic(const Transform& pose) { world(*this).moveKinematic(id(),pose); }
void RigidBodyComponent::onDetach() noexcept { if(scene()&&scene()->physicsIfCreated()) scene()->physicsIfCreated()->removeBody(id()); }
void RigidBodyComponent::onDisable() noexcept { onDetach(); }
void RigidBodyComponent::onOwnerChanged(Actor*,Actor*) noexcept { onDetach(); }
} // namespace engine
