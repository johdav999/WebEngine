#include "engine/procedural.hpp"
#include "engine/scene_archive.hpp"
#include <algorithm>
#include <iostream>
#include <limits>
#include <set>

using namespace engine;
namespace {
int checks=0;
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
template<class Work> void rejects(Work work){
    bool rejected=false;
    try{work();}catch(const std::invalid_argument&){rejected=true;}
    check(rejected,"Invalid procedural operation must be rejected");
}
ProceduralDefinition definition(){
    ProceduralDefinition settings;
    settings.cellSize=7;
    settings.seed=9001;
    ProceduralRule rule;
    rule.id=12;
    rule.density=.75f;
    rule.minimumSpacing=.8f;
    rule.minimumHeight=-2;rule.maximumHeight=3;
    rule.surfaceMask=1;
    rule.variants={{2,8,Mesh::cube()},{1,1,Mesh::cube()}};
    settings.rules.push_back(std::move(rule));
    return settings;
}
std::optional<ProceduralSurface> flat(Vec2){return ProceduralSurface{0,{0,1,0},1};}
bool equal(const ProceduralPlacement& a,const ProceduralPlacement& b){
    return a.id==b.id&&a.variant==b.variant&&a.transform.matrix().m==b.transform.matrix().m;
}

void deterministicGeneration(){
    auto settings=definition();
    const auto catalog=ProceduralCatalog::create(settings);
    auto left=generateProceduralCell(*catalog,{-1,0},flat);
    auto right=generateProceduralCell(*catalog,{0,0},flat);
    check(!left.empty()&&!right.empty(),"Adjacent cells produce placements");
    check(std::ranges::equal(left,generateProceduralCell(*catalog,{-1,0},flat),equal),"Generation is independent of request order");
    std::ranges::reverse(settings.rules[0].variants);
    const auto reordered=ProceduralCatalog::create(settings);
    check(std::ranges::equal(right,generateProceduralCell(*reordered,{0,0},flat),equal),"Stable variant IDs make catalogue reordering inert");
    std::set<ProceduralPlacementId> identities;
    int common=0,uncommon=0;
    for(auto cell:{ProceduralCell{-1,0},ProceduralCell{0,0}}){
        const auto& group=cell.x<0?left:right;
        for(const auto& item:group){
            check(identities.insert(item.id).second&&item.transform.position.x>=cell.x*7&&item.transform.position.x<(cell.x+1)*7,
                  "Half-open ownership gives unique candidates at signed cell boundaries");
            if(item.variant==2)++common;else ++uncommon;
        }
    }
    check(common>uncommon&&uncommon>0,"Weighted variants select independent reusable assets");
    for(const auto& a:left)for(const auto& b:right){
        const auto p=a.transform.position-b.transform.position;
        check(p.x*p.x+p.z*p.z>=.8f*.8f-1e-5f,"Minimum spacing survives cell seams");
    }
    const ProceduralArea exclusion[]{{{0,0},{7,7}}};
    check(generateProceduralCell(*catalog,{0,0},flat,exclusion).empty(),"Exclusion masks the expected world area");
    for(const auto sample:{ProceduralSurface{4,{0,1,0},1},ProceduralSurface{0,{1,0,0},1},ProceduralSurface{0,{0,1,0},2}})
        check(generateProceduralCell(*catalog,{0,0},[sample](Vec2){return std::optional{sample};}).empty(),"Height, slope and surface rules filter placements");
    settings.rules[0].variants[0].weight=0;
    rejects([&]{ProceduralCatalog::create(settings);});
    settings=definition();settings.maxCandidatesPerCell=1;
    rejects([&]{ProceduralCatalog::create(settings);});
}

void splineGeneration(){
    auto settings=definition();
    settings.cellSize=4;
    SplineData route;
    route.points={{{-8,20,0},{8,0,0}},{{0,20,0},{8,0,0}},{{8,20,0},{8,0,0}}};
    auto& rule=settings.rules.front();
    rule.splinePlacement=ProceduralSplinePlacement{SplineAsset::create(route),4,0,2,true};
    const auto catalog=ProceduralCatalog::create(settings);
    for(int cell=-2;cell<=2;++cell){
        const auto placement=generateProceduralCell(*catalog,{cell,-1},flat);
        check(placement.size()==1,"An exact spline station belongs to one half-open cell");
        const auto& item=placement.front();
        const auto& transform=item.transform;
        check(item.id==ProceduralPlacementId{rule.id,cell+2,0}&&
              std::abs(transform.position.x-cell*4.f)<1e-5f&&transform.position.y==0&&transform.position.z==-2&&
              std::abs(transform.rotation.y-pi/2)<1e-5f,"Spline stations keep identity, tangent, offset and sampled height");
    }
    const ProceduralArea exclusion[]{{{0,-3},{1,-1}}};
    check(generateProceduralCell(*catalog,{0,-1},flat,exclusion).empty(),"Spline stations respect local exclusions");
    check(generateProceduralCell(*catalog,{0,-1},[](Vec2){return std::optional<ProceduralSurface>{};}).empty(),
          "Spline stations respect missing source surfaces");
    Scene scene;
    ProceduralStream stream(scene,catalog,flat,{0,0,1,1});
    stream.setFocus({0,-2});stream.update();
    const auto expected=generateProceduralCell(*catalog,{0,-1},flat);
    check(std::ranges::equal(expected,stream.placements({0,-1}),equal),"Stream publishes indexed spline stations");
    stream.setFocus({8,-2});stream.update();
    stream.setFocus({0,-2});stream.update();
    check(std::ranges::equal(expected,stream.placements({0,-1}),equal),"Returning to a route cell reproduces its transforms");

    rule.splinePlacement->phase=4;
    rejects([&]{ProceduralCatalog::create(settings);});
    rule.splinePlacement->phase=0;
    rule.splinePlacement->spacing=.5;
    settings.maxCandidatesPerCell=1;
    rejects([&]{ProceduralCatalog::create(settings);});
    settings.maxCandidatesPerCell=128;
    route.closed=true;
    route.points={{{2,0,1},{0,0,1}},{{3,0,2},{1,0,0}},{{2,0,3},{0,0,-1}},{{1,0,2},{-1,0,0}}};
    auto closed=SplineAsset::create(route);
    rule.splinePlacement=ProceduralSplinePlacement{closed,closed->length()/2,0,0,true};
    const auto loop=ProceduralCatalog::create(settings);
    const auto stations=generateProceduralCell(*loop,{0,0},flat);
    check(stations.size()==2&&stations[0].id.x==0&&stations[1].id.x==1,"Closed routes skip the duplicated end station");
}

void runtimePublication(){
    const auto catalog=ProceduralCatalog::create(definition());
    Scene scene;
    scene.environment.reset();
    const auto persistent=SceneArchive::save(scene);
    float surfaceHeight=0;
    auto sample=[&](Vec2 p)->std::optional<ProceduralSurface>{
        return {ProceduralSurface{p.x>=0&&p.x<7&&p.y>=0&&p.y<7?surfaceHeight:0,{0,1,0},1}};
    };
    ProceduralStreamSettings limits;
    limits.maxResidentCells=9;limits.cellsPerUpdate=2;
    ProceduralStream stream(scene,catalog,sample,limits);
    stream.setFocus({0,0});stream.update();
    check(stream.stats().residentCells==2&&stream.stats().pending==7,"Per-update budget limits publication");
    const auto initial=stream.cellActor({0,0});
    check(initial&&scene.collect().meshes.size()>0&&!scene.physicsIfCreated(),"Normal scene collection draws generated instances without adding collision");
    stream.cancelPending();stream.update();
    check(stream.stats().residentCells==2&&stream.stats().pending==0&&stream.cellActor({0,0})==initial,"Cancelling pending generation preserves resident cells");
    stream.setFocus({0,0});
    for(int i=0;i<4;++i)stream.update();
    const auto neighbor=stream.cellActor({-1,0});
    check(stream.stats().residentCells==9&&stream.stats().pending==0&&neighbor,"Explicit focus resumes bounded generation");
    check(SceneArchive::save(scene)==persistent,"Generated runtime cells and resources are transient");

    surfaceHeight=std::numeric_limits<float>::quiet_NaN();
    stream.invalidate({{0,0},{7,7}});
    rejects([&]{stream.update();});
    check(stream.cellActor({0,0})==initial&&stream.cellActor({-1,0})==neighbor,"Failed preparation keeps existing cells and geometry");
    surfaceHeight=2;
    stream.update();
    const auto updated=stream.cellActor({0,0});
    check(updated&&updated!=initial&&stream.cellActor({-1,0})==neighbor&&!stream.placements({0,0}).empty()&&
          std::ranges::all_of(stream.placements({0,0}),[](const auto& p){return p.transform.position.y==2;}),
          "Local terrain invalidation refreshes only intersecting cells");

    stream.setExclusions({{{0,0},{7,7}}});stream.update();
    check(stream.placements({0,0}).empty()&&stream.cellActor({-1,0})==neighbor,"Local exclusion leaves neighbors unchanged");
    stream.setExclusions({});stream.update();
    check(!stream.placements({0,0}).empty(),"Removing exclusion restores seeded placements");
    const auto replay=std::vector<ProceduralPlacement>(stream.placements({0,0}).begin(),stream.placements({0,0}).end());
    stream.setFocus({84,84});stream.update();
    check(!stream.cellActor({0,0})&&stream.stats().residentCells<=9,"Departed cells retire under the resident budget");
    stream.setFocus({0,0});stream.update();
    check(std::ranges::equal(replay,stream.placements({0,0}),equal),"Return traversal reproduces placement identity and transform");
    stream.clear();
    check(scene.children().empty()&&stream.stats().residentCells==0,"Explicit cleanup removes generated projections");
}
}

int main(){
    try{
        deterministicGeneration();
        splineGeneration();
        runtimePublication();
        std::cout<<checks<<" procedural runtime checks passed\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"Procedural check "<<checks<<": "<<e.what()<<'\n';return 1;}
}
