#include "engine/runtime_mesh.hpp"
#include "engine/actor.hpp"
#include "engine/physics.hpp"
#include "engine/scene.hpp"
#include "engine/route.hpp"
#include <array>
#include <iostream>
#include <limits>

namespace {
using namespace engine;
void check(bool good,const char* message) {
    if(!good)throw std::runtime_error(message);
}
template<class Work> void rejects(Work apply,const char* message) {
    try {apply();}
    catch(const std::invalid_argument&) {return;}
    catch(const std::out_of_range&) {return;}
    throw std::runtime_error(message);
}
void checkGeometryAndCollision() {
    Scene scene;
    Mesh seed;
    seed.vertices={{{-1,0,-1},{0,1,0},{0,0}},{{1,0,-1},{0,1,0},{1,0}},
                   {{-1,0,1},{0,1,0},{0,1}},{{1,0,1},{0,1,0},{1,1}}};
    seed.indices={0,2,1,1,2,3};
    auto& editable=scene.spawn("Surface").addComponent<RuntimeMeshComponent>("Editable",seed,true);
    scene.synchronize();
    const auto hitHeight=[&] {
        const auto hit=scene.physics().raycast({0,5,0},{0,-1,0},10);
        check(bool(hit),"Static body should intersect the surface");
        return hit->point.y;
    };
    check(std::abs(hitHeight())<.01f,"Initial shape occupies original surface");
    const auto original=editable.mesh;
    auto raised=seed.vertices;
    for(auto& vertex:raised)vertex.position.y=2;
    const std::array<std::uint32_t,3> reordered{3,1,2};
    editable.updateGeometry({0,3,raised,reordered});
    const auto changed=editable.mesh;
    const auto* revision=changed->runtimeRevision();
    check(revision&&revision->number==2&&revision->previous.lock()==original,
          "Adjacent versions carry immutable identities and share no mutable vertex data");
    check(revision->vertices.count==4&&revision->indices.offset==3&&revision->indices.count==3,
          "Reported dirty ranges cover the successful transaction");
    check(original->vertices.front().position.y==0&&original->indices.back()==3,
          "Previously held snapshot retains its attributes and topology");
    const auto collected=scene.collect();
    check(collected.meshes.size()==1&&collected.meshes.front().mesh==changed&&
          collected.meshes.front().sourceBounds.maximum.y==2,"Collection observes refreshed bounds and geometry");
    scene.synchronize();
    check(std::abs(hitHeight()-2)<.01f,"Collision shape refresh follows scene synchronization");
    const std::array<std::uint32_t,1> badIndex{800};
    rejects([&]{editable.updateGeometry({0,0,{},badIndex});},"Out-of-range index accepted");
    const std::array<std::uint32_t,3> collapsed{0,0,0};
    rejects([&]{editable.updateGeometry({0,0,{},collapsed});},"Degenerate collidable triangle accepted");
    raised.front().normal.x=std::numeric_limits<float>::infinity();
    rejects([&]{editable.updateGeometry({0,0,raised,{}});},"Nonfinite attributes accepted");
    rejects([&]{editable.updateGeometry({999,0,raised,{}});},"Out-of-range vertex patch accepted");
    editable.updateGeometry({});
    scene.synchronize();
    check(editable.mesh==changed&&editable.revision()==2&&std::abs(hitHeight()-2)<.01f,
          "Failed/no-op edits preserve mesh identity, revision and collider");
    editable.replaceGeometry(seed.vertices,std::span(seed.indices).first(3));
    check(editable.revision()==3&&editable.mesh->indices.size()==3&&editable.mesh->runtimeRevision()->previous.expired(),
          "Size-changing topology replacement publishes a complete resource");
    const Mesh copied=*editable.mesh;
    check(!copied.runtimeRevision(),"Copying a mesh cannot inherit update ranges for another snapshot");
}

void checkSplineUpdates() {
    auto curved=[](float x) {
        SplineData curve;
        curve.points={{{0,0,0},{0,0,6},0},{{x,0,6},{0,0,6},0}};
        RouteData route;
        route.spline=SplineAsset::create(curve);
        route.profile=SweepProfile::create({});
        return RouteAsset::create(route);
    };
    Scene scene;
    const auto straight=curved(0),arc=curved(.4f);
    auto& editable=scene.spawn("Road").addComponent<RuntimeMeshComponent>("Sweep",*straight->mesh());
    editable.replaceGeometry(arc->mesh()->vertices,arc->mesh()->indices,arc->mesh()->parts);
    check(editable.mesh->localBounds().maximum.x>straight->mesh()->localBounds().maximum.x,
          "Runtime mesh accepts a rebuilt swept road and updates its bounds");
}

void checkBreakablePropComposition() {
    Scene scene;
    const auto cube=Mesh::cube();
    auto& intact=scene.spawn("Static prop");
    auto& base=intact.addComponent<RuntimeMeshComponent>("Base and detachable panel",*cube,true);
    auto& piece=scene.spawn("Supplied panel");
    piece.enabled=false;
    piece.transform.position.x=.25f;
    auto& panelMesh=piece.addComponent<MeshComponent>("Panel",cube);
    panelMesh.transform.scale.x=.5f;
    RigidBodySettings settings;
    settings.gravityFactor=0;
    auto& body=piece.addComponent<RigidBodyComponent>("Detached rigid body",settings);
    piece.addComponent<ColliderComponent>("Panel collision",CollisionShape::box({.25f,.5f,.5f}));
    scene.synchronize();
    const auto hit=[&] {return scene.physics().raycast({.25f,0,3},{0,0,-1},10);};
    check(hit()&&hit()->actor==intact.id()&&!body.hasBody(),"The supplied panel begins inside the intact prop");
    auto remaining=cube->vertices;
    for(auto& vertex:remaining)vertex.position.x=vertex.position.x*.5f-.25f;
    base.replaceGeometry(remaining,cube->indices,cube->parts);
    piece.enabled=true;
    scene.synchronize();
    check(hit()&&hit()->actor==piece.id()&&body.hasBody(),"A detached panel uses its own body and collision");
    body.addImpulse({1,0,0});
    scene.fixedUpdate(1./60);
    check(body.linearVelocity().x>0,"A supplied piece can move independently after release");
}
}

int main() {
    try {
        checkGeometryAndCollision();
        checkSplineUpdates();
        checkBreakablePropComposition();
        std::cout<<"Runtime mesh snapshots, edits, collision, sweep and prop composition passed\n";
    }catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
