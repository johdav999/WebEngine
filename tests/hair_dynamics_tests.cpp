#include "engine/hair_dynamics.hpp"
#include <algorithm>
#include <iostream>
#include <limits>

using namespace engine;
namespace {
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class F>void rejects(F&& f){bool caught=false;try{f();}catch(const std::exception&){caught=true;}check(caught,"Expected rejection");}
float distance(Vec3 a,Vec3 b){const auto d=a-b;return std::sqrt(dot(d,d));}
struct Fixture {
    Mesh surface;
    std::shared_ptr<const HairStrandBinding> binding;
    Fixture(){
        surface.vertices={{{-.1f,-.1f,0},{0,0,1},{}},{{.1f,-.1f,0},{0,0,1},{}},{{-.1f,.1f,0},{0,0,1},{}}};surface.indices={0,1,2};
        std::vector<HairStrandCurve> curves{{0,5,{.5f,.5f},17}};
        std::vector<HairStrandPoint> points;for(unsigned i=0;i<5;++i)points.push_back({{0,0,float(i)*.02f},i==4?0.f:.0001f});
        auto geometry=HairStrandGeometry::create(HairStrandAsset::create(curves,points));
        const std::array<HairStrandRootBinding,1> roots{{{0,{0,.5f,.5f}}}};binding=HairStrandBinding::create(geometry,surface,roots);
    }
    std::shared_ptr<const MorphPose> update(HairStrandDynamics& simulation,double dt=1.0/120,std::uint64_t revision=1){return simulation.update(surface.vertices,surface.indices,dt,revision);}
};
Vec3 center(const MorphPose& pose,unsigned index){if(index==0)return pose.vertices[15].position;if(index==4)return pose.vertices[16].position;Vec3 p{};for(unsigned s=0;s<3;++s)p=p+pose.vertices[index*3+s].position;return p*(1.f/3);}
void restAndForces(){
    Fixture f;HairStrandDynamics simulation(f.binding);auto rest=f.update(simulation,0);
    check(rest&&rest->vertices.size()==17,"Dynamics returns complete geometry");
    auto idle=f.update(simulation);check(idle==rest&&simulation.diagnostics().sleeping,"Idle solver sleeps and reuses immutable pose");
    simulation.setForces({},{4,0,0});auto moved=f.update(simulation);
    check(moved!=rest&&moved->revision>rest->revision,"Advancing physics revises pose even with unchanged attachment");
    check(center(*moved,4).x>0,"Wind accelerates free particles");check(distance(center(*moved,0),{})<1e-8f,"Root remains pinned");
    for(unsigned step=0;step<90;++step)moved=f.update(simulation);
    check(center(*moved,4).x>.0001f&&simulation.diagnostics().maxDisplacement<.026f,"Wind response remains bounded by shape and displacement constraints");
    for(unsigned i=1;i<5;++i)check(std::abs(distance(center(*moved,i),center(*moved,i-1))-.02f)<.002f,"Distance constraints preserve strand segments");
    for(const auto& v:moved->vertices){Vec3 tangent{v.tangent[0],v.tangent[1],v.tangent[2]};check(std::isfinite(v.position.x)&&std::abs(dot(v.normal,v.normal)-1)<1e-4f&&std::abs(dot(tangent,tangent)-1)<1e-4f&&std::abs(dot(v.normal,tangent))<1e-3f,"Solved geometry has finite orthonormal frames");}
    check(center(*rest,4).x==0,"Published prior pose remains immutable");
    simulation.setForces({},{});for(unsigned step=0;step<600;++step)moved=f.update(simulation);
    check(std::abs(center(*moved,4).x)<.00001f,"Damping and shape preservation settle back to the groom");
}
void partitionAndIsolation(){
    Fixture f;HairStrandDynamicsOptions options;options.gravity={1,-2,0};
    HairStrandDynamics a(f.binding,options),b(f.binding,options),independent(f.binding);
    for(unsigned i=0;i<30;++i)f.update(a,1.0/60);
    for(unsigned i=0;i<60;++i)f.update(b,1.0/120);
    for(unsigned i=0;i<a.pose()->vertices.size();++i)check(distance(a.pose()->vertices[i].position,b.pose()->vertices[i].position)<1e-7f,"Fixed steps independent of delta partition");
    auto neutral=f.update(independent);check(std::abs(center(*neutral,4).x)<1e-8f,"Independent instances do not share particles");
    const auto previous=a.pose();const auto before=a.diagnostics().simulatedSteps;f.update(a,1);
    check(a.diagnostics().simulatedSteps-before==options.maxSubsteps&&a.diagnostics().droppedSeconds>.9,"Catch-up is capped and dropped time reported");
    a.reset();auto reset=f.update(a,0);check(distance(center(*reset,4),center(*neutral,4))<1e-7f,"Reset removes inertia");check(previous!=reset,"Reset retains previous immutable output");
}
void rootsAndCollisions(){
    Fixture f;HairStrandDynamics simulation(f.binding);
    auto first=f.update(simulation,0);for(auto& v:f.surface.vertices)v.position.x+=.002f;
    auto changed=f.update(simulation,0,2);check(std::abs(center(*changed,0).x-.002f)<1e-7f,"Root follows attachment without consuming time");
    check(changed!=first,"Changed attachment publishes a new pose");
    simulation.reset();HairStrandCollider capsule{{-.005f,0,.035f},{-.005f,0,.065f},.006f};simulation.setColliders({&capsule,1});
    simulation.setForces({},{-5,0,0});std::shared_ptr<const MorphPose> pose;
    for(unsigned i=0;i<100;++i)pose=f.update(simulation);
    for(unsigned i=1;i<5;++i){const auto p=center(*pose,i);const float z=std::clamp(p.z,capsule.a.z,capsule.b.z);check(distance(p,{capsule.a.x,0,z})>=capsule.radius-1e-6f,"Capsule collision keeps sampled strand centres outside scalp proxy");}
    check(std::abs(center(*pose,0).x-.002f)<1e-7f,"Collision does not move pinned root");
    HairStrandCollider sphere{{-.003f,0,.06f},{-.003f,0,.06f},.006f};simulation.setColliders({&sphere,1});
    for(unsigned i=0;i<40;++i)pose=f.update(simulation);
    for(unsigned i=1;i<5;++i)check(distance(center(*pose,i),sphere.a)>=sphere.radius-1e-6f,"Sphere collision handles equal capsule endpoints");
}
void invalidAndPublication(){
    Fixture f;HairStrandDynamicsOptions bad;bad.fixedStep=0;rejects([&]{HairStrandDynamics x(f.binding,bad);});bad={};bad.maxParticles=4;rejects([&]{HairStrandDynamics x(f.binding,bad);});
    HairStrandDynamics simulation(f.binding);auto good=f.update(simulation);const auto diagnostics=simulation.diagnostics();
    rejects([&]{f.update(simulation,-1);});rejects([&]{f.update(simulation,std::numeric_limits<double>::quiet_NaN());});rejects([&]{f.update(simulation,0,0);});
    rejects([&]{simulation.setForces({std::numeric_limits<float>::infinity(),0,0},{});});
    HairStrandCollider invalid;invalid.radius=-1;rejects([&]{simulation.setColliders({&invalid,1});});
    auto topology=f.surface.indices;topology[0]=1;rejects([&]{simulation.update(f.surface.vertices,topology,1.0/120,2);});
    auto positions=f.surface.vertices;positions[0].position.x=std::numeric_limits<float>::quiet_NaN();rejects([&]{simulation.update(positions,f.surface.indices,1.0/120,2);});
    positions=f.surface.vertices;positions[1].position=positions[0].position;rejects([&]{simulation.update(positions,f.surface.indices,1.0/120,2);});
    check(simulation.pose()==good&&simulation.diagnostics().simulatedSteps==diagnostics.simulatedSteps,"Invalid input preserves pose, clock and state");
    simulation.setForces({},{1,0,0});auto next=f.update(simulation);check(next!=good&&center(*next,4).x>0,"Valid update still works after rejected input");
}
}
int main(){try{restAndForces();partitionAndIsolation();rootsAndCollisions();invalidAndPublication();std::cout<<"hair_dynamics tests passed\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
