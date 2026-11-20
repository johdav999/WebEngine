#include "engine/ai.hpp"
#include "engine/camera_component.hpp"
#include "engine/collider_component.hpp"
#include "engine/mesh_instances.hpp"
#include "engine/scene.hpp"
#include "engine/scene_spatial_index.hpp"
#include "engine/skeletal_mesh_component.hpp"
#include <chrono>
#include <iostream>

using namespace engine;
namespace {
constexpr int side=112;
constexpr int queryCount=64;
constexpr float radius=14;

void require(bool pass,const char* what) {
    if(!pass) throw std::runtime_error(what);
}

class BrokenBoundsMesh final : public MeshComponent {
public:
    BrokenBoundsMesh():MeshComponent("Bounds",Mesh::cube()) {}
    bool fail=false;
    std::shared_ptr<const MorphPose> morphPose() const override {
        if(fail) throw std::runtime_error("Bad mesh publication");
        return {};
    }
};

void checkQueries() {
    Scene scene{"Spatial contracts"};
    auto& observer=scene.spawn("Observer");
    auto& parent=scene.addChild<Node>("Parent");
    parent.transform.position={0,0,-8};
    auto& target=parent.addChild<Actor>("Target");
    auto& mesh=target.addComponent<BrokenBoundsMesh>();
    auto& offscreen=scene.addChild<MeshComponent>("Offscreen caster",Mesh::cube());
    offscreen.transform.position={100,0,-8};
    offscreen.visibilityMask=2;
    auto& unbounded=scene.addChild<MeshComponent>("Bypass",Mesh::cube());
    unbounded.frustumCulling=false;
    unbounded.transform.position={100,0,-8};
    auto& bulk=scene.addChild<MeshInstancesComponent>("Bulk",Mesh::cube());
    bulk.setInstances(MeshInstanceSet::create(bulk.mesh,{{{{0,0,-9}},{1,1,1},1}}));
    bulk.visibilityMask=2;

    CameraComponent camera;
    const auto& frustum=camera.frustum(1);
    SceneSpatialIndex index;
    index.refresh(scene);
    require(index.stats().actors==2&&index.stats().boundedMeshes==3&&index.stats().unboundedMeshes==1,"Initial publication");
    require(index.stats().rebuiltActorTree&&index.stats().rebuiltMeshTree,"Initial trees");

    std::vector<ActorId> actors;
    std::vector<ComponentId> meshes;
    index.queryActors(scene,frustum,actors);
    require(actors==std::vector{target.id()},"Actor frustum result");
    index.queryActors(scene,{-1,-1,-9},{1,1,-7},actors);
    require(actors==std::vector{target.id()},"Actor box result");
    index.queryActors(scene,{0,0,-8},0,actors);
    require(actors==std::vector{target.id()},"Inclusive zero-radius actor");
    index.queryMeshes(scene,frustum,meshes,1);
    require(meshes==std::vector{mesh.id(),unbounded.id()},"Visible meshes respect opt-out");
    index.queryMeshes(scene,frustum,meshes,2);
    require(meshes==std::vector{bulk.id()},"Bulk visibility and masks");
    index.queryMeshes(scene,{-1,-1,-9},{1,1,-7},meshes,1);
    require(meshes==std::vector{mesh.id()},"Mesh bounds with mask");
    index.queryMeshes(scene,{0,0,-8},0.5f,meshes,1);
    require(meshes==std::vector{mesh.id()},"Mesh sphere overlap");
    const auto gathered=scene.collect(2,&frustum);
    require(std::any_of(gathered.meshes.begin(),gathered.meshes.end(),[&](const MeshDraw& draw) {
        return draw.component==offscreen.id()&&draw.castsShadow&&!draw.cameraVisible;
    }),"Collection preserves offscreen shadow submissions");

    SightSettings sight;
    sight.range=5;
    sight.eyeOffset={0,0,-1};
    sight.targetOffset={0,0,2};
    querySightCandidates(scene,index,observer.id(),actors,sight);
    require(actors==std::vector{target.id()},"Sight range and eye/target offsets");
    require(observeActor(scene,observer.id(),actors.front(),{0,0,-1},sight).has_value(),"Sight narrow phase");
    require(!observeActor(scene,observer.id(),actors.front(),{0,0,1},sight),"Candidate remains a broad-phase result");

    parent.transform.position={40,0,-8};
    index.refresh(scene);
    require(!index.stats().rebuiltActorTree&&!index.stats().rebuiltMeshTree,"Direct transform writes refit both trees");
    index.queryActors(scene,{40,0,-8},0,actors);
    require(actors==std::vector{target.id()},"Movement detected through ancestor");
    index.queryMeshes(scene,frustum,meshes,1);
    require(meshes==std::vector{unbounded.id()},"Moved mesh no longer visible");

    parent.enabled=false;
    index.queryActors(scene,{40,0,-8},0,actors);
    require(actors.empty(),"Disabled ancestor immediately filters results");
    index.refresh(scene);
    require(index.stats().actors==1&&index.stats().rebuiltActorTree,"Disabled actor removed on refresh");
    parent.enabled=true;
    target.reparent(scene);
    index.refresh(scene);
    index.queryActors(scene,{},0,actors);
    require(actors==std::vector{observer.id(),target.id()},"Reparented transform and stable handle order");

    mesh.fail=true;
    try {
        index.refresh(scene);
        require(false,"Throwing refresh accepted");
    } catch(const std::runtime_error& error) {
        require(std::string_view(error.what())=="Bad mesh publication","Unexpected refresh failure");
    }
    index.queryActors(scene,{},0,actors);
    require(actors==std::vector{observer.id(),target.id()},"Failed refresh preserves prior tree");
    mesh.fail=false;

    const auto old=target.id();
    target.destroy();
    index.queryActors(scene,{},0,actors);
    require(actors==std::vector{observer.id()},"Deferred destruction immediately filters handles");
    scene.flushPendingDestroy();
    auto& replacement=scene.spawn("Replacement");
    require(replacement.id().index==old.index&&replacement.id()!=old,"Fixture recycles handle slot");
    index.queryActors(scene,{},0,actors);
    require(actors==std::vector{observer.id()},"Recycled handle excluded until refresh");
    index.refresh(scene);
    index.queryActors(scene,{},0,actors);
    require(actors==std::vector{observer.id(),replacement.id()},"New generation published");
    try {
        index.queryActors(scene,{},-1,actors);
        require(false,"Negative radius accepted");
    } catch(const std::invalid_argument&) {
        require(actors.size()==2,"Validation preserves prior output");
    }
    Scene foreign{"Foreign"};
    try {
        index.queryActors(foreign,{},1,actors);
        require(false,"Foreign scene query accepted");
    } catch(const std::invalid_argument&) {}
    index.clear();
    index.refresh(foreign);
    index.queryActors(foreign,{},1,actors);
    require(actors.empty(),"Index can be reused across scenes");

    SceneSpatialIndex actorIndex({.actors=true,.renderMeshes=false});
    actorIndex.refresh(scene);
    require(actorIndex.stats().actors==2&&actorIndex.stats().boundedMeshes==0&&actorIndex.stats().unboundedMeshes==0,
        "Actor-only refresh skips geometry");
}

void checkAnimatedAndInterpolatedBounds() {
    Scene scene{"Animated spatial bounds"};
    CameraComponent camera;
    auto skeleton=std::make_shared<Skeleton>();
    skeleton->joints={{"Root",-1,{}}};
    skeleton->bindings={{},{0,Mat4::identity()}};
    auto animated=std::make_shared<Mesh>(*Mesh::cube());
    animated->skeleton=skeleton;
    animated->skin.resize(animated->vertices.size());
    for(auto& skin:animated->skin) skin.joints[0]=1;
    auto& skinned=scene.addChild<SkeletalMeshComponent>("Bone-driven",animated);
    skinned.transform.position={0,0,-5};
    SceneSpatialIndex index;
    std::vector<ComponentId> meshes;
    index.refresh(scene);
    index.queryMeshes(scene,camera.frustum(1),meshes);
    require(meshes==std::vector{skinned.id()},"Bind pose visible");
    std::array<JointPose,1> pose{};
    pose.front().translation={20,0,0};
    skinned.skeleton().setPose(pose);
    index.refresh(scene);
    index.queryMeshes(scene,camera.frustum(1),meshes);
    require(meshes.empty()&&!index.stats().rebuiltMeshTree,"Skin-pose change refits visible bounds");
    skinned.skeleton().resetPose();
    index.refresh(scene);
    index.queryMeshes(scene,camera.frustum(1),meshes);
    require(meshes==std::vector{skinned.id()},"Restored skin bounds visible");

    Scene physical{"Interpolated spatial bounds"};
    physical.physics().setGravity({});
    auto& actor=physical.spawn();
    RigidBodySettings settings;
    settings.linearDamping=0;
    auto& rigid=actor.addComponent<RigidBodyComponent>("Body",settings);
    actor.addComponent<ColliderComponent>("Collider",CollisionShape::box({.5f,.5f,.5f}));
    auto& mesh=actor.addComponent<MeshComponent>("Visual",Mesh::cube());
    physical.synchronize();
    rigid.setLinearVelocity({90,0,0});
    physical.fixedUpdate(1.0/60);
    const auto authoritative=transformPoint(actor.worldMatrix(),{});
    physical.physics().setInterpolationAlpha(0);
    const auto previous=transformPoint(physical.physics().presentationMatrix(mesh),{});
    require(authoritative.x-previous.x>1,"Fixture has separated previous and current poses");
    std::vector<ActorId> actors;
    index.refresh(physical);
    index.queryActors(physical,authoritative,0,actors);
    require(actors==std::vector{actor.id()},"Actor origin uses authoritative position while renderer interpolates");
    index.queryActors(physical,previous,0,actors);
    require(actors.empty(),"Actor queries ignore interpolated pose");
    index.queryMeshes(physical,previous,0,meshes);
    require(meshes==std::vector{mesh.id()},"Mesh query uses interpolated pose");
    index.queryMeshes(physical,authoritative,0,meshes);
    require(meshes.empty(),"Interpolation shifts mesh bounds away from authoritative point");
    physical.physics().setInterpolationAlpha(1);
    index.refresh(physical);
    index.queryMeshes(physical,authoritative,0,meshes);
    require(meshes==std::vector{mesh.id()},"Presentation refresh moves mesh to current pose");
}

struct Fixture {
    Scene scene{"Dense scene spatial queries"};
    std::vector<const Actor*> actors;
    std::vector<const MeshComponent*> meshes;
    std::array<Vec3,queryCount> centers;
    std::array<Frustum,queryCount> frustums;

    Fixture() {
        auto mesh=Mesh::cube();
        for(int z=0;z<side;++z) for(int x=0;x<side;++x) {
            auto& actor=scene.spawn();
            actor.transform.position={float(x*4-2*side),0,float(z*4-2*side)};
            auto& component=actor.addComponent<MeshComponent>("Box",mesh);
            component.transform.rotation.y=float((x+z)%7)*.2f;
            actors.push_back(&actor);
            meshes.push_back(&component);
        }
        CameraComponent camera;
        camera.setOrthographic(38,.1f,36);
        for(int i=0;i<queryCount;++i) {
            const auto center=Vec3{float((i*7)%side*4-2*side),0,float((i*13)%side*4-2*side)};
            centers[i]=center;
            camera.transform.position=center+Vec3{0,14,-15};
            camera.lookAt(center);
            frustums[i]=camera.frustum(1);
        }
    }

    void scanActors(Vec3 center,std::vector<ActorId>& result) const {
        result.clear();
        for(const auto* actor:actors) {
            const auto delta=transformPoint(actor->worldMatrix(),{})-center;
            if(actor->isActiveInHierarchy()&&dot(delta,delta)<=radius*radius) result.push_back(actor->id());
        }
    }

    void scanMeshes(const Frustum& frustum,std::vector<ComponentId>& result) const {
        result.clear();
        for(const auto* mesh:meshes) {
            const auto bounds=mesh->localBounds();
            if(frustum.intersectsTransformedAabb(bounds.minimum,bounds.maximum,mesh->worldMatrix()))
                result.push_back(mesh->id());
        }
    }
};

template<class F>
void measure(const char* name,F&& sample) {
    using Clock=std::chrono::steady_clock;
    constexpr int repeats=5;
    std::array<double,repeats> times{};
    std::size_t hits=0;
    for(auto& ms:times){
        const auto start=Clock::now();
        hits=sample();
        ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    }
    std::sort(times.begin(),times.end());
    std::cout<<name<<" median_ms="<<times[repeats/2]<<" hits="<<hits<<'\n';
}
}

void benchmark() {
    Fixture fixture;
    std::vector<ActorId> actors;
    std::vector<ComponentId> meshes;
    std::vector<ActorId> indexedActors;
    std::vector<ComponentId> indexedMeshes;
    SceneSpatialIndex index;
    SceneFrame frame;
    fixture.scene.collect(frame,1,&fixture.frustums.front());
    index.refresh(fixture.scene);
    for(std::size_t i=0;i<fixture.centers.size();++i) {
        fixture.scanActors(fixture.centers[i],actors);
        index.queryActors(fixture.scene,fixture.centers[i],radius,indexedActors);
        require(actors==indexedActors,"Dense actor candidate parity");
        fixture.scanMeshes(fixture.frustums[i],meshes);
        index.queryMeshes(fixture.scene,fixture.frustums[i],indexedMeshes,1);
        require(meshes==indexedMeshes,"Dense mesh visibility parity");
    }
    std::cout<<"actors="<<fixture.actors.size()<<" meshes="<<fixture.meshes.size()<<" queries_per_batch="<<queryCount<<'\n';
    measure("linear_actor_candidates",[&] {
        std::size_t hits=0;
        for(auto center:fixture.centers) {
            fixture.scanActors(center,actors);
            hits+=actors.size();
        }
        return hits;
    });
    measure("linear_mesh_frustum",[&] {
        std::size_t hits=0;
        for(const auto& frustum:fixture.frustums) {
            fixture.scanMeshes(frustum,meshes);
            hits+=meshes.size();
        }
        return hits;
    });
    measure("scene_collect",[&] {
        std::size_t hits=0;
        for(const auto& frustum:fixture.frustums) {
            fixture.scene.collect(frame,1,&frustum);
            hits+=frame.meshCount-frame.culledMeshes;
        }
        return hits;
    });
    measure("spatial_initial_build",[&] {
        index.clear();
        index.refresh(fixture.scene);
        return index.stats().actors+index.stats().boundedMeshes;
    });
    // Warm both reusable arrays before timing refreshes.
    index.refresh(fixture.scene);
    auto& moving=*fixture.scene.findActor(fixture.actors.front()->id());
    measure("spatial_moving_actor_mesh_refit",[&] {
        moving.transform.position.x+=0.01f;
        index.refresh(fixture.scene);
        require(!index.stats().rebuiltActorTree&&!index.stats().rebuiltMeshTree,"Unexpected topology rebuild for movement");
        return index.stats().actors+index.stats().boundedMeshes;
    });
    measure("indexed_actor_candidates",[&] {
        std::size_t hits=0;
        for(auto center:fixture.centers) {
            index.queryActors(fixture.scene,center,radius,actors);
            hits+=actors.size();
        }
        return hits;
    });
    measure("indexed_mesh_frustum",[&] {
        std::size_t hits=0;
        for(const auto& frustum:fixture.frustums) {
            index.queryMeshes(fixture.scene,frustum,meshes,1);
            hits+=meshes.size();
        }
        return hits;
    });
}

int main(int argc,char** argv) {
    try {
        checkQueries();
        checkAnimatedAndInterpolatedBounds();
        std::cout<<"Scene spatial queries passed\n";
        if(argc==2&&std::string_view(argv[1])=="--benchmark") benchmark();
    } catch(const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
