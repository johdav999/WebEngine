#include "engine/physics.hpp"
#include "engine/collider_component.hpp"
#include "engine/scene.hpp"
#include "../examples/ocean_boat.hpp"
#include <iostream>
#include <limits>
using namespace engine;
namespace {
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
template<class F> bool rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
void fluidCommands(){
    Scene scene;auto& actor=scene.spawn("Hull");RigidBodySettings s;s.mass=120;s.linearDamping=s.angularDamping=0;
    auto& body=actor.addComponent<RigidBodyComponent>("Body",s);
    actor.addComponent<ColliderComponent>("Hull",CollisionShape::box({.55f,.3f,1.1f}));scene.synchronize();
    BuoyancySettings fluid;
    Transform dry;dry.position={0,4,0};body.teleport(dry);
    check(!body.applyBuoyancyImpulse(fluid,1.0/60),"Dry hull received buoyancy");
    check(dot(body.linearVelocity(),body.linearVelocity())==0,"Dry hull velocity changed");
    Transform tilted;tilted.rotation.z=.2f;body.teleport(tilted);body.applyBuoyancyImpulse(fluid,1.0/60);
    check(body.angularVelocity().z<-.001f,"Submerged center did not generate restoring roll torque");
    body.teleport({});
    for(int i=0;i<360;++i){body.applyBuoyancyImpulse(fluid,1.0/60);scene.fixedUpdate(1.0/60);}
    check(std::abs(actor.transform.position.y)<.06f,"Half-density hull failed to float half submerged");
    check(std::abs(body.linearVelocity().y)<.1f,"Floating equilibrium did not settle");
    Transform wet;wet.position={0,-2,0};body.teleport(wet);body.setLinearVelocity({3,0,0});body.setAngularVelocity({1,.5f,1});
    fluid.buoyancy=1;fluid.angularDrag=.3f;
    const float oldAngular=dot(body.angularVelocity(),body.angularVelocity());
    check(body.applyBuoyancyImpulse(fluid,.1),"Submerged hull received no impulse");
    check(body.linearVelocity().x<3&&body.linearVelocity().x>=0,"Linear fluid drag did not oppose motion");
    check(dot(body.angularVelocity(),body.angularVelocity())<oldAngular,"Angular fluid drag did not damp rotation");
    const auto before=body.linearVelocity();fluid.surfaceNormal={};
    check(rejects([&]{body.applyBuoyancyImpulse(fluid,.1);}),"Zero normal accepted");
    check(dot(body.linearVelocity()-before,body.linearVelocity()-before)==0,"Invalid input changed velocity");
    fluid={};check(rejects([&]{body.applyBuoyancyImpulse(fluid,0);}),"Zero dt accepted");
    check(rejects([&]{body.applyBuoyancyImpulse(fluid,std::numeric_limits<double>::quiet_NaN());}),"NaN dt accepted");
    fluid.linearDrag=-1;check(rejects([&]{body.applyBuoyancyImpulse(fluid,.1);}),"Negative drag accepted");
    fluid={};s.motion=BodyMotion::Static;body.configure(s);scene.synchronize();
    check(rejects([&]{body.applyBuoyancyImpulse(fluid,.1);}),"Static hull accepted buoyancy");
    s.motion=BodyMotion::Dynamic;s.isSensor=true;body.configure(s);scene.synchronize();
    check(rejects([&]{body.applyBuoyancyImpulse(fluid,.1);}),"Sensor accepted buoyancy");
    body.enabled=false;scene.synchronize();check(rejects([&]{body.applyBuoyancyImpulse(fluid,.1);}),"Disabled body accepted buoyancy");
}
void inverseQueries(){
    OceanSettings s;s.resolution=32;s.choppiness=.7f;OceanSimulation ocean(s);auto frame=ocean.update(2);
    int hits=0;
    for(int x=-8;x<=8;++x)for(int z=-8;z<=8;++z){
        const Vec2 p{float(x),float(z)};auto q=frame->surfaceAt(p);if(!q)continue;++hits;
        const auto v=frame->sample(q->parameter);
        check(std::abs(q->parameter.x+v.displacement.x-p.x)<.0011f&&std::abs(q->parameter.y+v.displacement.z-p.y)<.0011f,"Inverse surface query missed physical XZ");
        check(std::abs(v.displacement.y-q->position.y)<1e-6f,"Surface height differs from rendered field");
    }
    check(hits>280,"Ordinary spectral surface queries did not converge");
    check(rejects([&]{frame->surfaceAt({std::numeric_limits<float>::infinity(),0});}),"Nonfinite surface query accepted");
}
void floatingDemo(){
    Scene scene;auto water=std::make_shared<ocean_example::Surface>();auto settings=ocean_example::settings();settings.resolution=32;
    water->simulation.configure(settings);auto& boat=scene.spawn<ocean_example::FloatingBoat>(water);boat.interactionMode=0;
    scene.synchronize();float minY=100,maxY=-100,maxPitch=0,maxRoll=0,maxDepthError=0;
    for(int i=0;i<720;++i){scene.fixedUpdate(1.0/60);const auto p=boat.transform.position,r=boat.transform.rotation;
        check(std::isfinite(p.y)&&std::isfinite(r.x)&&std::isfinite(r.z),"Boat pose became nonfinite");
        minY=std::min(minY,p.y);maxY=std::max(maxY,p.y);maxPitch=std::max(maxPitch,std::abs(boat.pitch()));maxRoll=std::max(maxRoll,std::abs(boat.roll()));
        check(transformDirection(boat.worldMatrix(),{0,1,0}).y>.4f,"Boat capsized");
        maxDepthError=std::max(maxDepthError,std::abs(p.y-boat.surfaceHeight));
    }
    std::cout<<"Boat: heave="<<maxY-minY<<" pitch="<<maxPitch<<" roll="<<maxRoll<<" depthError="<<maxDepthError<<" wet="<<boat.wetSteps<<" misses="<<boat.queryMisses<<'\n';
    check(boat.wetSteps>500,"Boat buoyancy did not run in fixed ticks");
    check(maxY-minY>.2f&&maxPitch>.03f&&maxRoll>.03f,"Boat did not heave, pitch and roll with waves");
    check(maxDepthError<2&&maxPitch<1.5f&&maxRoll<1.5f,"Boat lost stable flotation");
    boat.propulsion=false;boat.interactionMode=3;
    for(int i=0;i<360;++i){scene.fixedUpdate(1.0/60);check(transformDirection(boat.worldMatrix(),{0,1,0}).y>.4f,"Unpowered boat capsized");}
    check(std::abs(boat.transform.position.y-boat.surfaceHeight)<.7f,"Drifting boat lost flotation");
    const auto old=boat.transform;const auto revision=water->simulation.frame()->revision();scene.synchronize();scene.update(0);
    check(boat.transform.position.y==old.position.y&&water->simulation.frame()->revision()==revision,"Presentation advanced boat physics");
    boat.reset();check(boat.seconds==0&&dot(boat.body().linearVelocity(),boat.body().linearVelocity())==0,"Boat reset retained momentum");
    const auto id=boat.id();boat.destroy();scene.synchronize();check(!scene.findActor(id)&&scene.physics().stats().bodies==0,"Boat teardown leaked physics body");
}
void framePartition(){
    const auto run=[](double dt,int frames){Scene scene;auto ocean=std::make_shared<ocean_example::Surface>();
        auto s=ocean_example::settings();s.resolution=16;ocean->simulation.configure(s);
        auto& boat=scene.spawn<ocean_example::FloatingBoat>(ocean);boat.interactionMode=3;scene.synchronize();FixedStepClock clock;
        for(int i=0;i<frames;++i){scene.update(dt);clock.advance(scene,dt);}
        return boat.transform;};
    const auto a=run(1.0/30,60),b=run(1.0/120,240);
    check(dot(a.position-b.position,a.position-b.position)<1e-8f&&dot(a.rotation-b.rotation,a.rotation-b.rotation)<1e-8f,"Render frame rate changed authoritative buoyancy");
}
}
int main(){try{fluidCommands();inverseQueries();floatingDemo();framePartition();std::cout<<"Buoyancy contracts passed\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
