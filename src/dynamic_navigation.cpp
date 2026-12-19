#include "engine/dynamic_navigation.hpp"
#include "engine/collider_component.hpp"
#include "engine/scene.hpp"
#include "engine/performance_timeline.hpp"

namespace engine {
namespace {
bool validBounds(PhysicsBounds b) {
    return std::isfinite(b.minimum.x)&&std::isfinite(b.minimum.y)&&std::isfinite(b.minimum.z)&&
        std::isfinite(b.maximum.x)&&std::isfinite(b.maximum.y)&&std::isfinite(b.maximum.z)&&
        b.minimum.x<=b.maximum.x&&b.minimum.y<=b.maximum.y&&b.minimum.z<=b.maximum.z;
}

float delta(Vec3 a,Vec3 b) {
    return std::max({std::abs(a.x-b.x),std::abs(a.y-b.y),std::abs(a.z-b.z)});
}
}

void DynamicNavigationSettings::validate() const {
    if(tiles)tiles->validate(build);
    else build.validate();
    if(!std::isfinite(rebuildInterval)||rebuildInterval<0||rebuildInterval>10||
        !std::isfinite(movementThreshold)||movementThreshold<0||movementThreshold>1||
        tilesPerPrepare==0||tilesPerPrepare>8)
        throw std::invalid_argument("Invalid dynamic navigation settings");
}

DynamicNavigation::DynamicNavigation(DynamicNavigationSettings settings):settings_(std::move(settings)) {
    settings_.validate();
    if(settings_.tiles) {
        const auto count=std::size_t(settings_.tiles->columns)*settings_.tiles->rows;
        tiles_.resize(count);
        dirtyTiles_.resize(count,true);
        stats_.pendingTiles=count;
    }
}

NavMesh::TileRegion DynamicNavigation::region(std::size_t index) const {
    const auto& layout=*settings_.tiles;
    const auto x=std::uint32_t(index%layout.columns),z=std::uint32_t(index/layout.columns);
    const auto pitch=layout.cells*settings_.build.cellSize;
    const auto lower=layout.origin+Vec3{x*pitch,0,z*pitch};
    const Vec3 upper{layout.origin.x+(x+1)*pitch,layout.top,layout.origin.z+(z+1)*pitch};
    return {lower,upper,x,z,layout.cells};
}

bool DynamicNavigation::markTiles(PhysicsBounds bounds) {
    if(!settings_.tiles)return true;
    const auto& build=settings_.build;
    const auto padding=(std::ceil(build.agentRadius/build.cellSize)+3)*build.cellSize;
    bool affected=false;
    for(std::size_t i=0;i<tiles_.size();++i) {
        const auto tile=region(i);
        if(bounds.maximum.x<tile.minimum.x-padding||bounds.minimum.x>tile.maximum.x+padding||
            bounds.maximum.z<tile.minimum.z-padding||bounds.minimum.z>tile.maximum.z+padding||
            bounds.maximum.y<tile.minimum.y||bounds.minimum.y>tile.maximum.y+build.agentHeight)continue;
        dirtyTiles_[i]=true;
        affected=true;
    }
    return affected;
}

void DynamicNavigation::markChanged() {
    source_->invalidate();
    stats_.dirty=true;
    stats_.cancelled=false;
    stats_.pendingTiles=std::size_t(std::ranges::count(dirtyTiles_,true));
    failed_=false;
    stats_.error.clear();
}

void DynamicNavigation::invalidate() {
    geometry_.reset();
    std::fill(dirtyTiles_.begin(),dirtyTiles_.end(),true);
    markChanged();
}

void DynamicNavigation::invalidate(PhysicsBounds changed) {
    if(!validBounds(changed))throw std::invalid_argument("Invalid navigation change bounds");
    geometry_.reset();
    if(markTiles(changed))markChanged();
}

void DynamicNavigation::track(Scene& scene,ComponentId id) {
    scene.synchronize();
    auto* body=dynamic_cast<RigidBodyComponent*>(scene.findComponent(id));
    if(!body||!body->isActiveInHierarchy()||body->settings().isSensor||(scene_&&scene_!=id.scene))
        throw std::invalid_argument("Track a solid body in the bound navigation scene");
    if(std::ranges::any_of(entries_,[&](const auto& entry){return entry.body==id;}))return;
    if(entries_.size()==64)throw std::invalid_argument("Dynamic navigation tracks at most 64 bodies");
    const auto bounds=scene.physics().bodyBounds(id);
    if(!validBounds(bounds))throw std::invalid_argument("Invalid navigation obstacle bounds");
    entries_.push_back({id,bounds});
    invalidate(bounds);
    scene_=id.scene;
}

bool DynamicNavigation::untrack(ComponentId id) {
    const auto it=std::ranges::find_if(entries_,[&](const auto& entry){return entry.body==id;});
    if(it==entries_.end())return false;
    if(it->bounds)invalidate(*it->bounds);
    else if(!settings_.tiles)invalidate();
    entries_.erase(it);
    return true;
}

void DynamicNavigation::cancelPending() noexcept {
    if(!source_->ready())stats_.cancelled=true;
}

void DynamicNavigation::retry() {
    failed_=false;
    remaining_=0;
    stats_.cancelled=false;
    stats_.error.clear();
}

bool DynamicNavigation::prepareTiles(Scene& scene,std::span<const NavMeshObstacle> obstacles,
    const PhysicsQueryFilter& filter) {
    if(!geometry_) {
        const auto* world=scene.physicsIfCreated();
        if(!world)throw std::invalid_argument("Synchronize static collision before baking navigation");
        geometry_=world->triangleGeometry(filter);
    }
    for(std::size_t i=0;i<tiles_.size()&&stats_.tilesLastPrepare<settings_.tilesPerPrepare;++i) {
        if(!dirtyTiles_[i])continue;
        tiles_[i]=NavMesh::bakeDynamicTile(scene,*geometry_,obstacles,settings_.build,filter,region(i));
        dirtyTiles_[i]=false;
        --stats_.pendingTiles;
        ++stats_.tilesLastPrepare;
        ++stats_.tileBuilds;
    }
    if(stats_.pendingTiles)return false;
    auto candidate=NavMesh::assemble(tiles_,settings_.build,&*settings_.tiles);
    return source_->publish(source_->revision(),std::move(candidate));
}

bool DynamicNavigation::prepare(Scene& scene,double seconds) {
    ProfileScope profile(ProfileCategory::AI,"Dynamic navigation preparation");
    if(!std::isfinite(seconds)||seconds<0||seconds>.25)throw std::invalid_argument("Invalid dynamic navigation time step");
    if(scene_&&scene.runtimeIdentity()!=scene_)throw std::invalid_argument("Dynamic navigation belongs to another scene");
    scene.synchronize();
    scene_=scene.runtimeIdentity();
    remaining_=std::max(0.,remaining_-seconds);
    stats_.tilesLastPrepare=0;
    bool changed=false;
    std::vector<NavMeshObstacle> obstacles;
    auto filter=settings_.geometry;
    filter.includeDynamic=filter.includeKinematic=filter.includeSensors=false;
    for(auto& entry:entries_) {
        std::optional<PhysicsBounds> now;
        auto* body=dynamic_cast<RigidBodyComponent*>(scene.findComponent(entry.body));
        if(body&&body->isActiveInHierarchy()&&!body->settings().isSensor)
            now=scene.physics().bodyBounds(entry.body);
        filter.excludedBodies.push_back(entry.body);
        const bool moved=now.has_value()!=entry.bounds.has_value()||
            (now&&entry.bounds&&(delta(now->minimum,entry.bounds->minimum)>settings_.movementThreshold||
            delta(now->maximum,entry.bounds->maximum)>settings_.movementThreshold));
        if(moved) {
            if(entry.bounds)changed|=markTiles(*entry.bounds);
            if(now)changed|=markTiles(*now);
            entry.bounds=now;
        }
        const auto& sampled=settings_.tiles?entry.bounds:now;
        if(sampled)obstacles.push_back({sampled->minimum,sampled->maximum});
    }
    if(changed)markChanged();
    stats_.obstacles=obstacles.size();
    if(source_->ready()||failed_||stats_.cancelled||remaining_>0)return false;

    try {
        if(settings_.tiles) {
            if(!prepareTiles(scene,obstacles,filter))return false;
        } else {
            remaining_=settings_.rebuildInterval;
            auto candidate=NavMesh::bakeWithObstacles(scene,obstacles,settings_.build,filter);
            if(!source_->publish(source_->revision(),std::move(candidate)))return false;
        }
        remaining_=settings_.rebuildInterval;
        ++stats_.builds;
        stats_.dirty=false;
        stats_.error.clear();
        return true;
    } catch(const std::exception& e) {
        ++stats_.failures;
        stats_.error=e.what();
        failed_=true;
        return false;
    }
}
}
