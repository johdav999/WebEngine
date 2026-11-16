#pragma once
#include "ocean_gallery.hpp"
#include "engine/scene.hpp"
#include "engine/physics.hpp"
#include "engine/collider_component.hpp"

namespace engine::ocean_example {
// Demo policy, shared by browser and Windows. Jolt alone owns the actor pose.
class FloatingBoat final : public Actor {
public:
    explicit FloatingBoat(std::shared_ptr<Surface> surface):Actor("Buoyant ocean boat"),surface_(std::move(surface)) {
        setTickEnabled(true);
        surface_->physicsDriven=true;
        RigidBodySettings settings;settings.mass=120;settings.centerOfMassOffset={0,-.18f,0};
        settings.linearDamping=.04f;settings.angularDamping=.12f;
        body_=&addComponent<RigidBodyComponent>("Floating hull body",settings);
        addComponent<ColliderComponent>("Displacement hull",CollisionShape::box({.55f,.3f,1.1f}));
        visual_=&addComponent<MeshComponent>("Yellow floating hull",Mesh::cube());
        visual_->transform.scale={1.1f,.6f,2.2f};visual_->color={1,.65f,.06f};visual_->castsShadow=false;
        auto& cabin=addComponent<MeshComponent>("Boat cabin",Mesh::cube());
        cabin.transform.position={0,.42f,-.25f};cabin.transform.scale={.65f,.3f,.7f};cabin.color={.9f,.94f,1};cabin.castsShadow=false;
        cabin_=&cabin;
        reset();
    }
    int interactionMode=1;
    bool propulsion=true,visible=true,buoyancyEnabled=true;
    float linearDrag=.7f,angularDrag=.3f;
    double seconds=0;
    std::uint64_t wetSteps=0,queryMisses=0;
    float surfaceHeight=0;
    Vec3 surfaceNormal{0,1,0};
    RigidBodyComponent& body(){return *body_;}
    void setVisible(bool value){visible=value;visual_->enabled=cabin_->enabled=value;}
    float pitch()const {return std::asin(std::clamp(transformDirection(worldMatrix(),{0,0,1}).y,-1.f,1.f));}
    float roll()const {return std::asin(std::clamp(transformDirection(worldMatrix(),{1,0,0}).y,-1.f,1.f));}
    void reset() {
        seconds=0;wetSteps=queryMisses=0;generation_=surface_->generation;
        const auto frame=surface_->simulation.update(0);
        Transform pose;pose.position={3,.2f,0};
        if(auto q=frame->surfaceAt({3,0}))pose.position.y=q->position.y+.12f;
        if(body_->hasBody())body_->teleport(pose);else transform=pose;
        previous_.reset();
    }
    // Explicit deterministic inspection hook. Ordinary execution uses Scene fixed ticks.
    void seek(double target) {
        if(!std::isfinite(target)||target<0||target>120)throw std::invalid_argument("Ocean demo seek must be 0..120 seconds");
        if(target+1e-7<seconds){surface_->reset(surface_->simulation.settings().cascadeCount,surface_->simulation.settings().amplitude==0);reset();}
        scene()->synchronize();
        while(seconds+1e-7<target)scene()->fixedUpdate(std::min(1.0/60,target-seconds));
        scene()->physics().setInterpolationAlpha(1);
    }
protected:
    void fixedTick(double dt) override {
        if(generation_!=surface_->generation)reset();
        if(!body_->hasBody())return;
        seconds+=dt;
        const Vec3 position=transform.position,velocity=body_->linearVelocity();
        const Vec3 forward=normalized(transformDirection(worldMatrix(),{0,0,1}));
        std::array<WaterInteraction,2> sources{};std::size_t count=0;
        if(interactionMode==1||interactionMode==3) {
            auto& w=sources[count++];w.position={position.x,0,position.z};
            w.direction=normalized(Vec3{velocity.x,0,velocity.z});
            if(dot(w.direction,w.direction)<.5f)w.direction=normalized(Vec3{forward.x,0,forward.z});
            w.startTime=seconds-dt;w.wakeLength=4;w.radius=.45f;w.wavelength=.7f;
            w.strength=std::min(.9f,std::sqrt(velocity.x*velocity.x+velocity.z*velocity.z)*.65f);
        }
        if(interactionMode==2||interactionMode==1) {
            auto& r=sources[count++];r.position={-4,0,2};r.startTime=std::floor(seconds/4)*4;
            r.radius=.55f;r.speed=1.5f;r.strength=.85f;
        }
        if(interactionMode>=4) {
            count=1;auto& w=sources[0];w.position={0,interactionMode==7?10.f:0.f,0};w.direction={1,0,0};
            w.startTime=0;w.strength=1;w.radius=.65f;w.wavelength=.7f;w.wakeLength=interactionMode==5?5.f:0.f;
            if(interactionMode==6)w.visibilityMask=0;
        }
        auto frame=surface_->simulation.update(seconds,{sources.data(),count});
        // Fit a hull-footprint plane from physical positions, not displaced grid parameters.
        const auto c=frame->surfaceAt({position.x,position.z});
        const auto right=transformDirection(worldMatrix(),{1,0,0});
        const auto l=frame->surfaceAt({position.x-.55f*right.x,position.z-.55f*right.z}),r=frame->surfaceAt({position.x+.55f*right.x,position.z+.55f*right.z});
        const auto back=frame->surfaceAt({position.x-1.1f*forward.x,position.z-1.1f*forward.z}),front=frame->surfaceAt({position.x+1.1f*forward.x,position.z+1.1f*forward.z});
        if(c&&l&&r&&back&&front) {
            surfaceHeight=(c->position.y+l->position.y+r->position.y+back->position.y+front->position.y)/5;
            surfaceNormal=normalized(cross(front->position-back->position,r->position-l->position));
            if(surfaceNormal.y<0)surfaceNormal=surfaceNormal*-1;
            if(surfaceNormal.y<.05f)surfaceNormal=c->normal;
            BuoyancySettings fluid;fluid.surfacePosition={position.x,surfaceHeight,position.z};fluid.surfaceNormal=surfaceNormal;
            fluid.linearDrag=linearDrag;fluid.angularDrag=angularDrag;
            const auto current=frame->settings().current;fluid.fluidVelocity={current.x,0,current.y};
            if(previous_)if(auto old=previous_->surfaceAt({position.x,position.z}))
                fluid.fluidVelocity.y=std::clamp(float((c->position.y-old->position.y)/dt),-8.f,8.f);
            if(buoyancyEnabled&&body_->applyBuoyancyImpulse(fluid,dt))++wetSteps;
        } else ++queryMisses; // Never replace a failed inverse query with an invented height.
        previous_=std::move(frame);
        if(propulsion) {
            const auto target=movingWake(seconds);const Vec3 error=target.position-position;
            const Vec3 desired{float(-1.05*std::sin(seconds*.35))+.7f*error.x,0,float(.7*std::cos(seconds*.35))+.7f*error.z};
            Vec3 acceleration{(desired.x-velocity.x)*1.8f,0,(desired.z-velocity.z)*1.8f};
            const float magnitude=std::sqrt(dot(acceleration,acceleration));if(magnitude>4)acceleration=acceleration*(4/magnitude);
            body_->addForce(acceleration*body_->settings().mass);
            const float yawError=std::atan2(cross(forward,target.direction).y,dot(Vec3{forward.x,0,forward.z},target.direction));
            body_->addTorque({0,body_->settings().mass*(1.2f*yawError-.7f*body_->angularVelocity().y),0});
        }
        setVisible(visible);
    }
private:
    std::shared_ptr<Surface> surface_;
    std::shared_ptr<const OceanFrame> previous_;
    RigidBodyComponent* body_=nullptr;MeshComponent* visual_=nullptr;MeshComponent* cabin_=nullptr;
    std::uint64_t generation_=0;
};
}
