#include "engine/procedural.hpp"
#include "engine/mesh_instances.hpp"
#include "spatial_scatter.hpp"
#include <algorithm>
#include <iterator>
#include <map>
#include <tuple>

namespace engine {
namespace {
constexpr float worldLimit=100000;
void require(bool ok,const char* message){if(!ok)throw std::invalid_argument(message);}
bool finite(Vec2 v){return std::isfinite(v.x)&&std::isfinite(v.y);}
bool bounded(Vec2 v){return finite(v)&&std::abs(v.x)<=worldLimit&&std::abs(v.y)<=worldLimit;}
bool usable(ProceduralCell cell,float size){
    return std::abs(double(cell.x)*size)<=worldLimit+size&&std::abs(double(cell.z)*size)<=worldLimit+size;
}
auto areaOrder(const ProceduralArea& area){
    return std::tie(area.minimum.x,area.minimum.y,area.maximum.x,area.maximum.y);
}
void checkArea(ProceduralArea area){
    require(bounded(area.minimum)&&bounded(area.maximum)&&area.minimum.x<area.maximum.x&&area.minimum.y<area.maximum.y,
            "Invalid procedural area");
}
void checkAreas(std::span<const ProceduralArea> areas){
    require(areas.size()<=128,"Procedural exclusion count exceeded");
    for(auto area:areas)checkArea(area);
}
bool contains(ProceduralArea a,Vec2 point){
    return point.x>=a.minimum.x&&point.x<a.maximum.x&&point.y>=a.minimum.y&&point.y<a.maximum.y;
}
bool overlaps(ProceduralArea area,ProceduralCell cell,float size){
    const double x=double(cell.x)*size,z=double(cell.z)*size;
    return x<area.maximum.x&&x+size>area.minimum.x&&z<area.maximum.y&&z+size>area.minimum.y;
}
template<class Value>
void orderIds(std::vector<Value>& values){
    std::ranges::sort(values,{},&Value::id);
    require(values.front().id&&std::ranges::adjacent_find(values,{},&Value::id)==values.end(),
            "Invalid or duplicate procedural identifier");
}
std::uint64_t instanceKey(ProceduralPlacementId id) {
    return (std::uint64_t(std::uint32_t(id.x))<<32|std::uint32_t(id.z))^0x8000000000000000ull;
}
}

std::shared_ptr<const ProceduralCatalog> ProceduralCatalog::create(ProceduralDefinition definition){
    const auto size=definition.cellSize;
    require(std::isfinite(size)&&size>=1&&size<=1024,"Invalid procedural cell size");
    require(!definition.rules.empty()&&definition.rules.size()<=16&&definition.maxCandidatesPerCell&&
            definition.maxCandidatesPerCell<=16384&&definition.maxPlacementsPerCell&&
            definition.maxPlacementsPerCell<=8192,"Invalid procedural work budget");
    orderIds(definition.rules);
    std::size_t candidates=0,totalVariants=0;
    std::vector<SplineCandidate> stations;
    std::vector<std::shared_ptr<const Mesh>> checkedMeshes;
    for(auto& rule:definition.rules){
        require(!rule.variants.empty()&&rule.variants.size()<=32,"Invalid procedural variant count");
        totalVariants+=rule.variants.size();
        require(totalVariants<=128,"Procedural catalogue variant budget exceeded");
        orderIds(rule.variants);
        for(const auto& variant:rule.variants){
            require(variant.weight&&variant.weight<=1000000&&variant.mesh,"Invalid procedural mesh weight or source");
            if(std::ranges::find(checkedMeshes,variant.mesh)==checkedMeshes.end()){
                MeshInstanceSet::create(variant.mesh,{});
                checkedMeshes.push_back(variant.mesh);
            }
        }
        require(std::isfinite(rule.density)&&rule.density>=0&&rule.density<=100&&std::isfinite(rule.minimumSpacing)&&
                rule.minimumSpacing>=.1f&&rule.minimumSpacing<=1024,"Invalid procedural density or spacing");
        require(std::isfinite(rule.minimumHeight)&&std::isfinite(rule.maximumHeight)&&rule.minimumHeight>=-worldLimit&&
                rule.maximumHeight<=worldLimit&&rule.minimumHeight<=rule.maximumHeight&&std::isfinite(rule.maximumSlope)&&
                rule.maximumSlope>=0&&rule.maximumSlope<=pi/2,"Invalid procedural height or slope range");
        require(std::isfinite(rule.minimumScale)&&std::isfinite(rule.maximumScale)&&rule.minimumScale>=.01f&&
                rule.maximumScale<=100&&rule.minimumScale<=rule.maximumScale&&rule.surfaceMask,"Invalid procedural scale or surface mask");
        if(rule.splinePlacement){
            const auto& route=*rule.splinePlacement;
            require(route.spline&&std::isfinite(route.spacing)&&route.spacing>=.1&&route.spacing<=1024&&
                    std::isfinite(route.phase)&&route.phase>=0&&route.phase<route.spacing&&
                    std::isfinite(route.lateralOffset)&&std::abs(route.lateralOffset)<=1024,
                    "Invalid procedural spline placement");
            const auto length=route.spline->length();
            const bool closed=route.spline->data().closed;
            const auto closedCount=std::max(1.0,std::floor(length/route.spacing));
            for(std::int32_t index=0;;++index){
                const double distance=route.phase+index*route.spacing;
                if(closed?(index>=closedCount||distance>=length):distance>length)break;
                require(stations.size()<262144,"Procedural spline station budget exceeded");
                const auto station=route.spline->atDistance(distance);
                const auto tangentLength=std::hypot(station.tangent.x,station.tangent.z);
                const bool needsHeading=route.alignToTangent||route.lateralOffset!=0;
                require(!needsHeading||(std::isfinite(tangentLength)&&tangentLength>1e-5f),
                        "Procedural spline station requires a horizontal tangent");
                Vec2 point{station.position.x,station.position.z};
                if(route.lateralOffset!=0){
                    const auto offset=route.lateralOffset/tangentLength;
                    point.x+=offset*station.tangent.z;
                    point.y-=offset*station.tangent.x;
                }
                require(bounded(point),"Procedural spline station outside finite supported world");
                const ProceduralCell cell{std::int32_t(std::floor(double(point.x)/size)),
                                          std::int32_t(std::floor(double(point.y)/size))};
                const auto heading=route.alignToTangent?std::atan2(station.tangent.x,station.tangent.z):0.f;
                stations.push_back({cell,rule.id,index,point,heading});
            }
        }else if(rule.density>0){
            const auto step=spatial_scatter::step(rule.minimumSpacing,rule.density);
            const auto count=std::size_t(std::ceil(size/step))+3;
            candidates+=count*count;
        }
    }
    require(candidates<=definition.maxCandidatesPerCell,"Procedural candidate budget is too small for the catalogue");
    std::ranges::sort(stations,{},[](const auto& station){return std::tuple{station.cell,station.rule,station.station};});
    for(auto first=stations.begin();first!=stations.end();){
        const auto last=std::ranges::upper_bound(first,stations.end(),first->cell,{},&SplineCandidate::cell);
        require(candidates+std::size_t(last-first)<=definition.maxCandidatesPerCell,
                "Procedural candidate budget is too small for a spline cell");
        first=last;
    }
    return std::shared_ptr<const ProceduralCatalog>(new ProceduralCatalog(std::move(definition),std::move(stations)));
}

std::vector<ProceduralPlacement> generateProceduralCell(const ProceduralCatalog& catalog,ProceduralCell cell,
    const ProceduralSampler& sample,std::span<const ProceduralArea> exclusions){
    const auto& definition=catalog.definition();
    const double size=definition.cellSize;
    require(bool(sample)&&usable(cell,definition.cellSize),"Invalid procedural sampler or cell");
    checkAreas(exclusions);
    const double left=cell.x*size,top=cell.z*size;
    std::vector<ProceduralPlacement> result;
    std::size_t candidates=0;
    const auto stations=std::ranges::equal_range(catalog.stations_,cell,{},&ProceduralCatalog::SplineCandidate::cell);
    auto nextStation=stations.begin();
    for(const auto& rule:definition.rules){
        if(!rule.splinePlacement&&rule.density==0)continue;
        const auto slope=std::cos(rule.maximumSlope);
        std::uint64_t weight=0;
        for(const auto& variant:rule.variants)weight+=variant.weight;
        const auto place=[&](ProceduralPlacementId id,Vec2 point,std::uint64_t hash,float heading){
            if(std::ranges::any_of(exclusions,[&](auto area){return contains(area,point);}))return;
            const auto surface=sample(point);
            if(!surface)return;
            const double normalLength=std::hypot(double(surface->normal.x),double(surface->normal.y),double(surface->normal.z));
            require(std::isfinite(surface->height)&&std::abs(surface->height)<=worldLimit&&
                    std::isfinite(normalLength)&&normalLength>1e-4,"Invalid procedural surface sample");
            if(surface->height<rule.minimumHeight||surface->height>rule.maximumHeight||
               surface->normal.y/normalLength+1e-6<slope||!(surface->mask&rule.surfaceMask))return;
            auto draw=spatial_scatter::mix(hash+5)%weight;
            auto selected=rule.variants.begin();
            while(draw>=selected->weight){draw-=selected->weight;++selected;}
            require(result.size()<definition.maxPlacementsPerCell,"Procedural placement budget exceeded");
            const auto scale=rule.minimumScale+(rule.maximumScale-rule.minimumScale)*spatial_scatter::unit(hash+4);
            Transform transform;
            transform.position={point.x,surface->height,point.y};
            transform.rotation.y=heading;
            transform.scale={scale,scale,scale};
            result.push_back({id,selected->id,transform});
        };
        if(rule.splinePlacement){
            for(;nextStation!=stations.end()&&nextStation->rule==rule.id;++nextStation){
                require(++candidates<=definition.maxCandidatesPerCell,"Procedural candidate budget exceeded");
                const auto hash=spatial_scatter::identity(definition.seed,rule.id,nextStation->station,0);
                const auto heading=rule.splinePlacement->alignToTangent?nextStation->heading:spatial_scatter::unit(hash+3)*2*pi;
                place({rule.id,nextStation->station,0},nextStation->point,hash,heading);
            }
            continue;
        }
        const auto step=spatial_scatter::step(rule.minimumSpacing,rule.density);
        const auto firstX=std::int32_t(std::floor(left/step))-1,lastX=std::int32_t(std::ceil((left+size)/step));
        const auto firstZ=std::int32_t(std::floor(top/step))-1,lastZ=std::int32_t(std::ceil((top+size)/step));
        const auto density=std::min(1.0,double(rule.density)*step*step);
        for(auto z=firstZ;z<=lastZ;++z)for(auto x=firstX;x<=lastX;++x){
            require(++candidates<=definition.maxCandidatesPerCell,"Procedural candidate budget exceeded");
            const auto hash=spatial_scatter::identity(definition.seed,rule.id,x,z);
            const auto point=spatial_scatter::jitter(x,z,step,hash);
            if(point.x<left||point.x>=left+size||point.y<top||point.y>=top+size||
               spatial_scatter::unit(hash+2)>=density)continue;
            place({rule.id,x,z},point,hash,spatial_scatter::unit(hash+3)*2*pi);
        }
    }
    return result;
}

struct ProceduralStream::Impl {
    struct Resident {
        ProceduralCell key;
        ActorId actor;
        std::shared_ptr<const std::vector<ProceduralPlacement>> placements;
        bool dirty=false;
    };
    struct Prepared {Resident resident;std::unique_ptr<Actor> actor;};
    Scene& scene;
    std::shared_ptr<const ProceduralCatalog> catalog;
    ProceduralSampler sample;
    ProceduralStreamSettings settings;
    std::optional<ProceduralCell> focus;
    std::vector<Resident> residents;
    std::vector<ProceduralArea> exclusions;
    ProceduralStreamStats stats;
    bool updating=false;

    Impl(Scene& scene,std::shared_ptr<const ProceduralCatalog> catalog,ProceduralSampler sample,ProceduralStreamSettings settings)
        :scene(scene),catalog(std::move(catalog)),sample(std::move(sample)),settings(settings){}
    float cellSize() const{return catalog->definition().cellSize;}
    void idle() const{
        scene.requireIdle();
        require(!updating,"Procedural stream is already updating");
        require(scene.worldMatrix().m==Mat4::identity().m,"Procedural stream requires identity scene transform");
        for(const auto& cell:residents)if(auto* actor=scene.findActor(cell.actor))
            require(actor->parent()==&scene&&!actor->subtreePending(),"Procedural cell was reparented or queued for removal");
    }
    auto find(ProceduralCell key)const{return std::ranges::find(residents,key,&Resident::key);}
    Prepared prepare(ProceduralCell key) const{
        auto placements=std::make_shared<const std::vector<ProceduralPlacement>>(generateProceduralCell(*catalog,key,sample,exclusions));
        auto root=std::make_unique<Actor>("Procedural cell");
        root->archiveTransient_=true;
        std::map<std::pair<std::uint32_t,std::uint32_t>,std::vector<MeshInstance>> groups;
        for(const auto& placed:*placements)
            groups[{placed.id.rule,placed.variant}].push_back({placed.transform,{1,1,1},instanceKey(placed.id)});
        const auto& rules=catalog->definition().rules;
        for(auto& [group,instances]:groups){
            const auto& rule=*std::ranges::lower_bound(rules,group.first,{},&ProceduralRule::id);
            const auto& variant=*std::ranges::lower_bound(rule.variants,group.second,{},&ProceduralVariant::id);
            auto& component=root->addComponent<MeshInstancesComponent>("Procedural instances",variant.mesh);
            component.castsShadow=rule.castsShadow;
            component.setInstances(MeshInstanceSet::create(variant.mesh,std::move(instances)));
        }
        return {{key,{},std::move(placements)},std::move(root)};
    }
    void retire(ActorId id){
        if(auto* actor=scene.findActor(id)){auto removed=scene.detachChild(*actor);}
    }
    void mark(ProceduralArea area){
        for(auto& resident:residents)if(overlaps(area,resident.key,cellSize()))resident.dirty=true;
    }
};

ProceduralStream::ProceduralStream(Scene& scene,std::shared_ptr<const ProceduralCatalog> catalog,ProceduralSampler sample,
                                   ProceduralStreamSettings settings){
    require(bool(catalog)&&bool(sample),"Procedural stream requires a catalogue and sampler");
    require(settings.radius<=8&&settings.hysteresisCells<=4&&settings.maxResidentCells<=384&&
            settings.cellsPerUpdate>0&&settings.cellsPerUpdate<=16,"Invalid procedural streaming budget");
    const auto width=2*settings.radius+1;
    require(settings.maxResidentCells>=width*width,"Procedural residency must fit the generation radius");
    impl_=std::make_unique<Impl>(scene,std::move(catalog),std::move(sample),settings);
    impl_->idle();
}
ProceduralStream::~ProceduralStream(){try{clear();}catch(...){/* Remaining transient actors belong to Scene. */}}
void ProceduralStream::setFocus(Vec2 value){
    auto& s=*impl_;
    s.idle();require(bounded(value),"Procedural focus outside finite supported world");
    const auto size=s.cellSize();
    s.focus=ProceduralCell{std::int32_t(std::floor(double(value.x)/size)),std::int32_t(std::floor(double(value.y)/size))};
}
void ProceduralStream::cancelPending(){
    auto& s=*impl_;
    s.idle();s.focus.reset();s.stats.pending=0;
}
void ProceduralStream::invalidate(ProceduralArea area){
    auto& s=*impl_;
    s.idle();checkArea(area);s.mark(area);
}
void ProceduralStream::setExclusions(std::vector<ProceduralArea> areas){
    auto& s=*impl_;
    s.idle();checkAreas(areas);
    const auto less=[](auto a,auto b){return areaOrder(a)<areaOrder(b);};
    std::ranges::sort(areas,less);
    areas.erase(std::unique(areas.begin(),areas.end(),[](auto a,auto b){return areaOrder(a)==areaOrder(b);}),areas.end());
    std::vector<ProceduralArea> changed;
    std::ranges::set_symmetric_difference(s.exclusions,areas,std::back_inserter(changed),less);
    for(auto area:changed)s.mark(area);
    s.exclusions=std::move(areas);
}
void ProceduralStream::update(){
    auto& s=*impl_;
    s.idle();
    if(!s.focus||!s.scene.isActiveInHierarchy())return;
    struct UpdateGuard {bool& active;explicit UpdateGuard(bool& value):active(value){active=true;}~UpdateGuard(){active=false;}} guard(s.updating);
    const auto focus=*s.focus;
    const int radius=int(s.settings.radius),outer=radius+int(s.settings.hysteresisCells);
    struct Wanted {ProceduralCell cell;int distance;};
    std::vector<Wanted> wanted;
    for(int z=-radius;z<=radius;++z)for(int x=-radius;x<=radius;++x){
        const ProceduralCell cell{focus.x+x,focus.z+z};
        if(usable(cell,s.cellSize()))wanted.push_back({cell,x*x+z*z});
    }
    for(const auto& old:s.residents){
        const auto dx=std::abs(old.key.x-focus.x),dz=std::abs(old.key.z-focus.z);
        if(std::max(dx,dz)>radius&&std::max(dx,dz)<=outer&&s.scene.findActor(old.actor))
            wanted.push_back({old.key,dx*dx+dz*dz});
    }
    const auto rank=[&](const Wanted& request){
        const auto retained=std::max(std::abs(request.cell.x-focus.x),std::abs(request.cell.z-focus.z))>radius;
        return std::tuple{retained,request.distance,request.cell};
    };
    std::ranges::sort(wanted,{},rank);
    wanted.resize(std::min(wanted.size(),std::size_t(s.settings.maxResidentCells)));
    std::vector<Impl::Resident> next;
    std::vector<Impl::Prepared> prepared;
    next.reserve(wanted.size());
    prepared.reserve(s.settings.cellsPerUpdate);
    std::size_t pending=0;
    for(const auto& request:wanted){
        const auto old=s.find(request.cell);
        const bool available=old!=s.residents.end()&&s.scene.findActor(old->actor);
        if(available&&!old->dirty){next.push_back(*old);continue;}
        if(prepared.size()<s.settings.cellsPerUpdate){prepared.push_back(s.prepare(request.cell));continue;}
        if(available)next.push_back(*old);
        ++pending;
    }
    std::size_t installed=0;
    try{
        for(auto& item:prepared){
            auto* actor=item.actor.get();
            s.scene.adoptChild(std::move(item.actor));
            item.resident.actor=actor->id();
            ++installed;
        }
    }catch(...){
        for(std::size_t i=0;i<installed;++i)s.retire(prepared[i].resident.actor);
        throw;
    }
    for(const auto& old:s.residents)
        if(std::ranges::find(next,old.actor,&Impl::Resident::actor)==next.end()){
            s.retire(old.actor);++s.stats.retired;
        }
    for(auto& item:prepared)next.push_back(std::move(item.resident));
    s.residents.swap(next);
    s.stats.built+=prepared.size();s.stats.pending=pending;s.stats.residentCells=s.residents.size();s.stats.placements=0;
    for(const auto& resident:s.residents)s.stats.placements+=resident.placements->size();
}
void ProceduralStream::clear(){
    auto& s=*impl_;
    s.idle();
    for(const auto& resident:s.residents)s.retire(resident.actor);
    s.stats.retired+=s.residents.size();
    s.residents.clear();s.focus.reset();s.stats.residentCells=s.stats.placements=s.stats.pending=0;
}
const ProceduralStreamStats& ProceduralStream::stats() const{return impl_->stats;}
ActorId ProceduralStream::cellActor(ProceduralCell key) const{
    const auto found=impl_->find(key);
    return found!=impl_->residents.end()&&impl_->scene.findActor(found->actor)?found->actor:ActorId{};
}
std::span<const ProceduralPlacement> ProceduralStream::placements(ProceduralCell key) const{
    const auto found=impl_->find(key);
    if(found!=impl_->residents.end()&&impl_->scene.findActor(found->actor))return *found->placements;
    return {};
}
}
