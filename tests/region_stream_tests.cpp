#include "engine/editor.hpp"
#include "engine/physics.hpp"
#include "../src/region_example.hpp"
#include <iostream>
using namespace engine;
namespace {
int checks=0;void check(bool v,const char* m){++checks;if(!v)throw std::runtime_error(m);}
template<class F>void rejects(F f){bool bad=false;try{f();}catch(const std::exception&){bad=true;}check(bad,"Invalid data rejected");}
struct Fixture {
    Scene scene;AssetManager assets;std::shared_ptr<const RegionManifest> manifest=exampleRegionManifest();
    std::vector<std::pair<std::string,AssetLoadContext>> pending;
    Fixture(){scene.environment.reset();auto& a=scene.spawn("Manifest");a.addComponent<RegionManifestComponent>("Regions",manifest);
        for(int i=0;i<7;++i)for(auto p:{RegionPart::Visual,RegionPart::Collision}){auto key=p==RegionPart::Visual?manifest->data().regions[i].visualAsset:manifest->data().regions[i].collisionAsset;
            assets.registerAsset<RegionSource>(AssetId{key},[this,key](AssetLoadContext c){pending.emplace_back(key,c);return AssetCancel{};});}}
    void complete(int i,RegionPart p){const auto key=p==RegionPart::Visual?manifest->data().regions[i].visualAsset:manifest->data().regions[i].collisionAsset;bool found=false;for(auto& [id,c]:pending)if(id==key&&!c.cancelled()){c.complete(exampleRegionSource(i,p));found=true;}check(found,"Expected pending source");assets.update();}
    void pump(RegionStream& s,std::span<const RegionInterest> interests,int n=4){for(int j=0;j<n;++j){assets.update();s.update(interests);}}
};

void checkHlod() {
    Fixture fixture;
    const RegionHlodRecord rules[]={{"road0","example/road/0/proxy",20,30,65536}};
    const RegionInterest interests[]={{"road0"}};
    const RegionBounds query{{-1,-1,-3},{1,4,3}};
    const Vec3 close{},distant{80,0,0},between{35,0,0};
    fixture.assets.registerAsset<RegionSource>(AssetId{rules[0].proxyAsset},[&](AssetLoadContext context){
        fixture.pending.emplace_back(rules[0].proxyAsset,context);
        return AssetCancel{};
    });
    const auto proxyRequest=[&] {
        const auto match=std::find_if(fixture.pending.rbegin(),fixture.pending.rend(),[&](const auto& entry){
            return entry.first==rules[0].proxyAsset&&!entry.second.cancelled();
        });
        check(match!=fixture.pending.rend(),"Expected pending HLOD proxy");
        return match->second;
    };
    auto invalid=rules[0];
    invalid.enterDetailDistance=invalid.enterProxyDistance;
    rejects([&]{RegionStream bad(fixture.scene,fixture.assets,fixture.manifest,{},std::span{&invalid,1});});
    RegionStreamSettings budget;
    budget.maxReservedBytes=3072;
    rejects([&]{RegionStream bad(fixture.scene,fixture.assets,fixture.manifest,budget,rules);});
    RegionStream stream(fixture.scene,fixture.assets,fixture.manifest,{},rules);
    auto update=[&](Vec3 view){fixture.assets.update();stream.updateHlod(view,interests);};
    update(close);
    update(close);
    fixture.complete(0,RegionPart::Visual);
    fixture.complete(0,RegionPart::Collision);
    update(close);
    const auto* detail=dynamic_cast<const Actor*>(stream.resolve("road0",RegionPart::Visual,"road"));
    check(detail&&fixture.scene.collect().meshes.size()==2&&stream.collisionReady(query),"Near cell submits original meshes and collision");
    const auto detailId=detail->id();
    const auto* collision=stream.resolve("road0",RegionPart::Collision,"road");
    const auto saved=SceneArchive::save(fixture.scene);

    update(distant);
    update(distant);
    auto cancelled=proxyRequest();
    check(stream.residency()[0].proxy==RegionStatus::Loading&&fixture.scene.findActor(detailId),"Near visuals stay bound while proxy loads");
    update(close);
    fixture.assets.update();
    check(cancelled.cancelled()&&stream.residency()[0].proxy==RegionStatus::Absent,"Reversing the camera cancels the obsolete request");
    cancelled.complete(RegionSource::create(RegionPart::Proxy,{std::byte{1}}));
    update(close);
    check(stream.visualReady("road0")&&stream.stats().failed==0,"Late completion of an obsolete proxy is inert");

    update(distant);
    update(distant);
    proxyRequest().complete(RegionSource::create(RegionPart::Proxy,{std::byte{1}}));
    update(distant);
    check(stream.residency()[0].proxy==RegionStatus::Failed&&!stream.residency()[0].proxyError.empty()&&
          fixture.scene.findActor(detailId),"Invalid proxy retains the last valid representation");
    fixture.assets.collectUnused();
    stream.retryFailed();
    update(distant);
    update(distant);
    Scene proxy;
    auto& district=proxy.spawn("Distant road");
    district.setSavedId("district");
    district.addComponent<MeshComponent>("Distant silhouette",Mesh::cube());
    const Actor* roots[]{&district};
    proxyRequest().complete(RegionSource::capture(RegionPart::Proxy,roots));
    update(distant);
    const auto* far=dynamic_cast<const Actor*>(stream.resolve("road0",RegionPart::Proxy,"district"));
    check(far&&far->archiveTransient()&&stream.regionOf(far->id())=="road0"&&
          stream.residency()[0].representation==RegionVisualRepresentation::Proxy&&stream.visualReady("road0"),
          "Far proxy publishes with a transient identity");
    const auto proxyId=far->id();
    check(!fixture.scene.findActor(detailId)&&fixture.scene.collect().meshes.size()==1,"A completed handoff renders only the replacement proxy");
    check(stream.resolve("road0",RegionPart::Collision,"road")==collision&&stream.collisionReady(query)&&
          SceneArchive::save(fixture.scene)==saved,"Proxy promotion preserves simulation and archives");
    update(between);
    check(fixture.scene.findActor(proxyId)&&stream.residency()[0].representation==RegionVisualRepresentation::Proxy,"Hysteresis avoids swapping in the threshold band");
    rejects([&]{stream.updateHlod({NAN,0,0},interests);});
    update(close);
    check(fixture.scene.findActor(proxyId)!=nullptr,"Proxy remains through the detailed replacement request");
    update(close);
    check(!fixture.scene.findActor(proxyId)&&fixture.scene.collect().meshes.size()==2&&
          stream.residency()[0].representation==RegionVisualRepresentation::Detail,"Approaching restores detailed visuals at a publication boundary");
    check(stream.resolve("road0",RegionPart::Collision,"road")==collision,"Returning to detail keeps the same collider handle");

    check(stream.clear(),"Release the cell before testing a cold start");
    fixture.assets.collectUnused();
    update(distant);
    update(distant);
    proxyRequest().complete(RegionSource::create(RegionPart::Proxy,{std::byte{1}}));
    update(distant);
    check(!stream.visualReady("road0")&&stream.residency()[0].proxy==RegionStatus::Failed,"A cold failure does not expose a partial proxy");
    update(distant);
    update(distant);
    fixture.complete(0,RegionPart::Visual);
    update(distant);
    check(stream.visualReady("road0")&&fixture.scene.collect().meshes.size()==2,"A cold proxy failure falls back to the available detail asset");

    Fixture restricted;
    RegionStreamSettings headroom;
    headroom.maxReservedBytes=2*3*65536;
    RegionStream budgeted(restricted.scene,restricted.assets,restricted.manifest,headroom,rules);
    restricted.pump(budgeted,interests);
    restricted.complete(0,RegionPart::Visual);
    restricted.complete(0,RegionPart::Collision);
    budgeted.updateHlod(close,interests);
    budgeted.updateHlod(distant,interests);
    check(budgeted.residency()[0].proxy==RegionStatus::WaitingBudget&&
          budgeted.residency()[0].representation==RegionVisualRepresentation::Detail&&
          budgeted.collisionReady(query)&&budgeted.stats().reservedBytes==headroom.maxReservedBytes,
          "Overlap pressure retains previous visuals and collision without exceeding the budget");
}
}
int main(){try{
 auto invalid=exampleRegionManifest()->data();invalid.regions.push_back(invalid.regions[0]);rejects([&]{RegionManifest::create(invalid);});invalid=exampleRegionManifest()->data();invalid.requiredOnRestore={"missing"};rejects([&]{RegionManifest::create(invalid);});invalid=exampleRegionManifest()->data();invalid.regions[0].bounds.maximum.x=-11;rejects([&]{RegionManifest::create(invalid);});
 RegionStreamSettings bad;bad.maxInFlight=0;rejects([&]{bad.validate();});RegionBounds query{{-1,-1,-3},{1,4,3}};
 Fixture f;f.scene.physics();EditorSession editor(f.scene);auto* manifest=f.scene.children()[0]->children()[0].get();editor.select(manifest->savedId());auto edited=f.manifest->data();edited.scope="other";auto replacement=RegionManifest::create(edited);check(editor.setRegionManifest(replacement),"Manifest editor command");check(editor.undo()&&editor.selectedRegionManifest()->manifest()==f.manifest&&editor.redo(),"Exact undo redo");check(editor.undo(),"Restore source manifest");auto bytes=SceneArchive::save(f.scene);auto round=SceneArchive::load(bytes);check(SceneArchive::save(*round.scene)==bytes,"Manifest exact persistence");
 RegionStream stream(f.scene,f.assets,f.manifest);RegionInterest first[]={ {"road0"} };f.pump(stream,first);check(!stream.collisionReady(query),"Pending collision blocks movement");f.complete(0,RegionPart::Visual);stream.update(first);check(stream.visualReady("road0")&&!stream.collisionReady(query),"Visual ready is not collision ready");f.complete(0,RegionPart::Collision);stream.update(first);check(stream.collisionReady(query),"Collision ready after physics registration");check(f.scene.physics().raycast({0,3,0},{0,-1,0},10).has_value(),"Published Jolt collision query");
 const auto* root=dynamic_cast<const Actor*>(stream.resolve("road0",RegionPart::Visual,"road"));check(root&&root->archiveTransient()&&stream.regionOf(root->id())=="road0","Scoped source identity");const auto runtimeId=root->id();const auto saved=root->savedId();editor.select(root->savedId());check(!editor.propertyReadOnlyReason(*root).empty()&&!editor.setTransform({}),"Residents read only in editor");check(SceneArchive::save(f.scene)==bytes,"Resident caches omitted from scene and resource collection");rejects([&]{SceneArchive::duplicateSubtree(*root);});
 check(stream.clear(),"Unpinned clear");check(!f.scene.findActor(runtimeId),"Eviction invalidates handles");f.pump(stream,first);check(stream.visualReady("road0"),"Cached source reload");root=dynamic_cast<const Actor*>(stream.resolve("road0",RegionPart::Visual,"road"));check(root&&root->savedId()==saved&&root->id()!=runtimeId,"Stable saved ID fresh runtime handle");
 auto car=makeVehicleExample();auto* body=car->getComponent<RigidBodyComponent>();auto* carPtr=&f.scene.adoptChild(std::move(car));f.scene.synchronize();stream.update({});check(stream.stats().pinnedRegions>=1&&stream.collisionReady(query)&&!stream.visualReady("road0"),"Simulated body pins required collision only");check(!stream.clear(),"Clear refuses to remove occupied support");
 const std::string required[]={"road0"};const std::byte data[]={std::byte{42}};auto checkpoint=stream.checkpoint(required,data);auto restored=SceneArchive::load(checkpoint);check(restored.applicationData==std::vector<std::byte>{std::byte{42}},"Application selected world state retained");RegionManifestComponent* restoredManifest=nullptr;restored.scene->visit([&](const Node& n,const Mat4&){if(auto* r=dynamic_cast<const RegionManifestComponent*>(&n))restoredManifest=const_cast<RegionManifestComponent*>(r);});AssetManager missing;RegionStream restore(*restored.scene,missing,restoredManifest->manifest());restore.update({});missing.update();restore.update({});check(!restore.restorationReady()&&!restore.finishRestore()&&restore.stats().failed==1,"Missing required source prevents restore handoff");
 auto removed=f.scene.detachChild(*carPtr);f.scene.synchronize();check(stream.clear(),"Removed body releases support pin");
 // Adjacent collision coverage and a hole outside all manifest regions.
 RegionInterest adjacent[]={{"road0"},{"road1"}};f.pump(stream,adjacent);f.complete(1,RegionPart::Collision);f.pump(stream,adjacent);check(stream.collisionReady({{-1,-1,18},{1,4,22}}),"Union coverage spans a border");check(!stream.collisionReady({{-1,-1,-22},{1,4,-18}}),"Outside manifest remains blocked");
 // Cancellation drops consumers; a delayed callback cannot publish into the scene.
 RegionInterest far[]={{"road6"}};f.pump(stream,far);auto late=f.pending.back().second;stream.update({});f.assets.update();check(late.cancelled(),"Fast focus change cancels requests");late.complete(exampleRegionSource(6,RegionPart::Visual));f.assets.update();stream.update({});check(stream.stats().residentRegions==0,"Cancelled late completion is inert");
 // Corrupt source failure preserves the independent valid visual phase.
 f.assets.clear();f.pump(stream,first);f.complete(0,RegionPart::Visual);for(auto& [id,c]:f.pending)if(id==f.manifest->data().regions[0].collisionAsset&&!c.cancelled())c.complete(RegionSource::create(RegionPart::Collision,{std::byte{1}}));f.assets.update();stream.update(first);check(stream.visualReady("road0")&&stream.stats().failed==1&&!stream.collisionReady(query),"Bad collision publishes no partial state");f.assets.collectUnused();stream.retryFailed();f.pump(stream,first);f.complete(0,RegionPart::Collision);stream.update(first);check(stream.collisionReady(query),"Explicit retry recovers failed source");
 // Resident count budget never evicts body-pinned support for distant focus.
 Fixture tight;RegionStreamSettings limits;limits.maxResidentRegions=1;RegionStream limited(tight.scene,tight.assets,tight.manifest,limits);tight.pump(limited,first);tight.complete(0,RegionPart::Collision);tight.pump(limited,first);auto& k=tight.scene.spawn("Kinematic");RigidBodySettings ks;ks.motion=BodyMotion::Kinematic;k.addComponent<RigidBodyComponent>("Body",ks);k.addComponent<ColliderComponent>("Box",CollisionShape::box({1,1,1}));tight.scene.synchronize();tight.pump(limited,far);check(limited.collisionReady(query)&&limited.stats().residentRegions==1&&limited.stats().waitingBudget>0,"Kinematic pin wins residency pressure");

 // Successful restoration keeps required support requested until explicit handoff.
 auto readyManifest=f.manifest->data();readyManifest.requiredOnRestore={"road0"};auto requiredAsset=RegionManifest::create(readyManifest);
 Scene restoredScene;AssetManager restoredAssets;auto source0=exampleRegionSource(0,RegionPart::Collision);restoredAssets.registerAsset<RegionSource>(AssetId{readyManifest.regions[0].collisionAsset},[source0](AssetLoadContext c){c.complete(source0);return AssetCancel{};});RegionStream successful(restoredScene,restoredAssets,requiredAsset);
 check(!successful.restorationReady()&&!successful.finishRestore(),"Restore cannot finish before load");for(int i=0;i<4;++i){restoredAssets.update();successful.update({});}check(successful.restorationReady()&&successful.stats().restoring,"Required restore source loads without gameplay interests");check(successful.finishRestore(),"Explicit restore handoff");successful.update({});check(successful.restorationReady()&&!successful.stats().restoring&&successful.stats().residentRegions==0,"Completed restore releases automatic interest");
 // Invalid sources and per-phase decoded/encoded budgets never publish partial content.
 for(int mode=0;mode<4;++mode){Fixture invalidSource;auto d=invalidSource.manifest->data();if(mode==1)d.regions[0].collisionBytes=1024;auto m=RegionManifest::create(d);RegionStream s(invalidSource.scene,invalidSource.assets,m);invalidSource.pump(s,first);
     for(auto& [id,c]:invalidSource.pending)if(id==d.regions[0].collisionAsset){if(mode==0)c.complete(exampleRegionSource(1,RegionPart::Collision));else if(mode==1){auto bytes=std::vector<std::byte>(2048);c.complete(RegionSource::create(RegionPart::Collision,std::move(bytes)));}else if(mode==2)c.complete(exampleRegionSource(0,RegionPart::Visual));else {Scene wrong;auto& a=wrong.spawn("Moving");a.addComponent<RigidBodyComponent>();a.addComponent<ColliderComponent>("Box",CollisionShape::box({1,1,1}));wrong.synchronize();c.complete(RegionSource::create(RegionPart::Collision,SceneArchive::save(wrong)));}}
     invalidSource.assets.update();s.update(first);check(s.stats().failed==1&&!s.collisionReady(query)&&invalidSource.scene.children().size()==1,"Bounds, budget, part and dynamic source rejected atomically");}
 // Collision discovery is independent of culling/rendering, and handles both sleeping and sensor bodies.
 Scene excessive;AssetManager unused;RegionStreamSettings small;small.maxTrackedBodies=1;RegionStream guarded(excessive,unused,f.manifest,small);
 for(int i=0;i<2;++i){auto& a=excessive.spawn("Body");a.transform.position={0,2,float(i)};RigidBodySettings sensor;sensor.isSensor=true;a.addComponent<RigidBodyComponent>("Body",sensor);a.addComponent<ColliderComponent>("Box",CollisionShape::box({.2f,.2f,.2f}));}guarded.update({});check(guarded.stats().safetyBlocked&&guarded.stats().pinnedRegions==7&&!guarded.collisionReady(query),"Body scan cap fails closed");
 // Tiny byte budgets expose backpressure rather than overcommitting.
 Fixture byteLimit;RegionStreamSettings tiny;tiny.maxReservedBytes=3072;RegionStream budgeted(byteLimit.scene,byteLimit.assets,byteLimit.manifest,tiny);byteLimit.pump(budgeted,first);check(budgeted.stats().waitingBudget==2&&budgeted.stats().reservedBytes==0&&budgeted.stats().started==0,"Reservation limit prevents starts");
 // A detached immutable source clone preserves saved IDs but duplicateSubtree regenerates them.
 auto& original=f.scene.spawn("Clone");auto& mesh=original.addComponent<MeshComponent>("Mesh",Mesh::cube());const auto clone=SceneArchive::cloneSubtree(original);check(clone->savedId()==original.savedId()&&clone->children()[0]->savedId()==mesh.savedId()&&static_cast<MeshComponent*>(clone->children()[0].get())->mesh==mesh.mesh,"Payload clone preserves local identities and shares immutable resources");

 // Disabled payload branches must not bypass validation, bounds or saved-ID remapping.
 Scene disabled;auto& hidden=disabled.spawn("Disabled actor");hidden.enabled=false;hidden.addComponent<MeshComponent>("Hidden",Mesh::cube());const Actor* hiddenRoots[]={&hidden};rejects([&]{RegionSource::capture(RegionPart::Visual,hiddenRoots);});
 // Readiness fails closed if the owner scene is disabled, even before another update.
 const auto supportBefore=stream.stats().residentRegions;f.scene.enabled=false;check(!stream.collisionReady(query),"Inactive owner scene is not collision ready");stream.update({});check(stream.stats().safetyBlocked&&stream.stats().residentRegions==supportBefore,"Inactive scene suspends publication and eviction");f.scene.enabled=true;stream.update(first);check(!stream.stats().safetyBlocked,"Scene reactivation resumes scheduler");
 // Sleeping bodies retain support and a destroyed stream never removes occupied collision.
 Fixture sleeping;sleeping.scene.physics().setGravity({});std::string retained;
 {RegionStream keeper(sleeping.scene,sleeping.assets,sleeping.manifest);sleeping.pump(keeper,first);sleeping.complete(0,RegionPart::Collision);sleeping.pump(keeper,first);auto& a=sleeping.scene.spawn("Sleeper");a.transform.position={0,2,0};a.addComponent<RigidBodyComponent>();a.addComponent<ColliderComponent>("Box",CollisionShape::sphere(.2f));sleeping.scene.synchronize();for(int i=0;i<120;++i)sleeping.scene.fixedUpdate(1.f/60);check(sleeping.scene.physics().stats().activeBodies==0,"Body actually sleeps");keeper.update({});check(keeper.collisionReady(query)&&!keeper.clear(),"Sleeping body retains support");retained=keeper.resolve("road0",RegionPart::Collision,"road")->savedId();}
 check(sleeping.scene.findSavedNode(retained)!=nullptr&&sleeping.scene.physics().raycast({2,2,0},{0,-1,0},5).has_value(),"Stream destruction preserves scene-owned support until scene teardown");

 // Explicit contact-footprint pins and atomic collision-identity conflict rejection.
 Fixture explicitPins;RegionStream pinned(explicitPins.scene,explicitPins.assets,explicitPins.manifest);const RegionBounds extra[]={query};pinned.update({},extra);explicitPins.assets.update();explicitPins.complete(0,RegionPart::Collision);pinned.update({},extra);check(pinned.collisionReady(query)&&!pinned.clear(),"Explicit suspension/contact footprint pins required collision");pinned.update({});check(pinned.clear(),"Clearing extra pins releases collision");
 Fixture conflicting;auto& conflict=conflicting.scene.spawn("Persistent reserved identity");conflict.setSavedId("rg:route:road0:c:road");RegionStream conflicts(conflicting.scene,conflicting.assets,conflicting.manifest);conflicting.pump(conflicts,first);conflicting.complete(0,RegionPart::Collision);conflicts.update(first);check(conflicts.stats().failed==1&&conflicting.scene.findSavedNode(conflict.savedId())==&conflict&&conflicting.scene.children().size()==2,"Identity conflict preserves persistent scene without partial publication");

 Scene maximum;auto& full=maximum.spawn("Maximum payload");full.addComponent<MeshComponent>("Mesh",Mesh::cube());for(int i=0;i<510;++i)full.addChild<Node>("Grouping");const Actor* maximumRoots[]={&full};check(!RegionSource::capture(RegionPart::Visual,maximumRoots)->bytes().empty(),"512 payload nodes fit alongside the archive scene root");full.addChild<Node>("Overflow");rejects([&]{RegionSource::capture(RegionPart::Visual,maximumRoots);});

 Scene transformed;transformed.transform.position.x=1;AssetManager transformedAssets;rejects([&]{RegionStream badScene(transformed,transformedAssets,f.manifest);});EditorSession transformedEditor(transformed);rejects([&]{transformedEditor.createRegionManifest(f.manifest);});check(transformed.children().empty(),"Transformed scene rejects manifest before publication");
 RegionExample demo(exampleRegionManifest());demo.drive=true;demo.delayFrames=45;for(int i=0;i<330;++i)demo.advance();check(demo.peakSpeed>40&&demo.travel>150&&demo.car()->transform.position.y>0,"High speed vehicle traverses streamed collision");check(demo.stream->stats().evicted>0&&demo.stream->stats().residentRegions<=8,"Traversal evicts departed content within budget");
 RegionExample failure(exampleRegionManifest());failure.drive=true;failure.failCollision=1;for(int i=0;i<180;++i)failure.advance();check(failure.blocked>0&&failure.position()<17&&failure.position()>0&&failure.car()->transform.position.y>0,"Missing support gates high speed movement at border");failure.failCollision=-1;failure.stream->retryFailed();failure.assets.collectUnused();for(int i=0;i<100;++i)failure.advance();check(failure.position()>40,"Retry resumes retained driving speed safely");
 checkHlod();
 std::cout<<checks<<" region streaming checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<"Region check "<<checks<<": "<<e.what()<<'\n';return 1;}}
