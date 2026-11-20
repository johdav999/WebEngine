#include "engine/scene_spatial_index.hpp"
#include "engine/camera_component.hpp"
#include "engine/mesh_instances.hpp"
#include "engine/physics.hpp"
#include "engine/scene.hpp"
#include "engine/skeletal_mesh_component.hpp"
#include <numeric>

namespace engine {
namespace {
struct Box {
    Vec3 min, max;
};

bool finite(Vec3 p) {
    return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);
}

bool valid(Box box) {
    return finite(box.min)&&finite(box.max)&&box.min.x<=box.max.x&&box.min.y<=box.max.y&&box.min.z<=box.max.z;
}

Box merge(Box a,Box b) {
    return {{std::min(a.min.x,b.min.x),std::min(a.min.y,b.min.y),std::min(a.min.z,b.min.z)},
            {std::max(a.max.x,b.max.x),std::max(a.max.y,b.max.y),std::max(a.max.z,b.max.z)}};
}

Box transformBounds(const MeshBounds& bounds,const Mat4& model) {
    std::array<float,3> minimum{},maximum{};
    const std::array<double,3> lower{bounds.minimum.x,bounds.minimum.y,bounds.minimum.z};
    const std::array<double,3> upper{bounds.maximum.x,bounds.maximum.y,bounds.maximum.z};
    for(std::size_t axis=0;axis<3;++axis) {
        double lo=model.m[12+axis],hi=lo,error=std::abs(lo);
        for(std::size_t local=0;local<3;++local) {
            const auto basis=model.m[local*4+axis];
            const auto a=lower[local]*basis,b=upper[local]*basis;
            lo+=std::min(a,b);
            hi+=std::max(a,b);
            error+=std::max(std::abs(a),std::abs(b));
        }
        // The transformed frustum leaf admits a tolerance relative to local
        // support terms. Preserve those candidates in the tree as well.
        const auto padding=2e-5*error+1e-5;
        minimum[axis]=static_cast<float>(lo-padding);
        maximum[axis]=static_cast<float>(hi+padding);
    }
    return {{minimum[0],minimum[1],minimum[2]},{maximum[0],maximum[1],maximum[2]}};
}

struct BoxQuery {
    Box box;
    BoxQuery(Vec3 min,Vec3 max):box{min,max} {
        if(!valid(box)) throw std::invalid_argument("Invalid spatial query bounds");
    }
    bool intersects(Box other) const {
        return box.min.x<=other.max.x&&box.max.x>=other.min.x
            &&box.min.y<=other.max.y&&box.max.y>=other.min.y
            &&box.min.z<=other.max.z&&box.max.z>=other.min.z;
    }
};

struct RadiusQuery {
    Vec3 center;
    double squared;
    RadiusQuery(Vec3 point,float radius):center(point),squared(double(radius)*radius) {
        if(!finite(point)||!std::isfinite(radius)||radius<0) throw std::invalid_argument("Invalid spatial query radius");
    }
    bool intersects(Box other) const {
        const double x=double(center.x)-std::clamp(center.x,other.min.x,other.max.x);
        const double y=double(center.y)-std::clamp(center.y,other.min.y,other.max.y);
        const double z=double(center.z)-std::clamp(center.z,other.min.z,other.max.z);
        return x*x+y*y+z*z<=squared;
    }
};

struct FrustumQuery {
    const Frustum& frustum;
    explicit FrustumQuery(const Frustum& view):frustum(view) {
        for(const auto& plane:view.planes) {
            if(!finite(plane.normal)||!std::isfinite(plane.distance)||dot(plane.normal,plane.normal)<=0)
                throw std::invalid_argument("Invalid spatial query frustum");
        }
    }
    bool intersects(Box box) const {
        for(const auto& plane:frustum.planes) {
            const auto n=plane.normal;
            const auto support=Vec3{n.x>=0 ? box.max.x : box.min.x,
                n.y>=0 ? box.max.y : box.min.y,n.z>=0 ? box.max.z : box.min.z};
            const auto x=double(n.x)*support.x,y=double(n.y)*support.y,z=double(n.z)*support.z;
            const auto distance=x+y+z+plane.distance;
            const auto tolerance=1e-5*(1+std::abs(x)+std::abs(y)+std::abs(z)+std::abs(double(plane.distance)));
            if(distance < -tolerance) return false;
        }
        return true;
    }
};

template<class Entry> class Tree {
public:
    void build(const std::vector<Entry>& entries) {
        order_.resize(entries.size());
        std::iota(order_.begin(),order_.end(),std::size_t{0});
        if(!entries.empty()) buildNode(entries,0,entries.size());
    }

    void refit(const std::vector<Entry>& entries) {
        for(auto count=nodes_.size();count>0;--count) {
            const auto index=count-1;
            auto& node=nodes_[index];
            if(node.rightChild) {
                node.bounds=merge(nodes_[index+1].bounds,nodes_[node.rightChild].bounds);
            } else {
                node.bounds=bounds(entries,node.begin,node.end);
            }
        }
    }

    template<class Query,class Visitor>
    void query(const std::vector<Entry>& entries,const Query& query,const Visitor& visit) const {
        if(!nodes_.empty()) queryNode(entries,query,visit,0);
    }

private:
    struct TreeNode {
        Box bounds;
        std::size_t begin,end,rightChild=0;
    };
    std::vector<std::size_t> order_;
    std::vector<TreeNode> nodes_;

    Box bounds(const std::vector<Entry>& entries,std::size_t begin,std::size_t end) const {
        auto combined=entries[order_[begin]].bounds;
        for(auto i=begin+1;i<end;++i) combined=merge(combined,entries[order_[i]].bounds);
        return combined;
    }

    void buildNode(const std::vector<Entry>& entries,std::size_t begin,std::size_t end) {
        const auto node=nodes_.size();
        const auto combined=bounds(entries,begin,end);
        nodes_.push_back({combined,begin,end});
        constexpr std::size_t leafSize=8;
        if(end-begin<=leafSize) return;

        const auto extent=combined.max-combined.min;
        const auto axis=extent.x>=std::max(extent.y,extent.z) ? 0 : extent.y>=extent.z ? 1 : 2;
        const auto key=[axis](Box box) {
            if(axis==0) return double(box.min.x)+box.max.x;
            if(axis==1) return double(box.min.y)+box.max.y;
            return double(box.min.z)+box.max.z;
        };
        const auto split=begin+(end-begin)/2;
        std::nth_element(order_.begin()+begin,order_.begin()+split,order_.begin()+end,[&](std::size_t a,std::size_t b) {
            const auto ka=key(entries[a].bounds),kb=key(entries[b].bounds);
            return ka==kb ? a<b : ka<kb;
        });
        buildNode(entries,begin,split);
        nodes_[node].rightChild=nodes_.size();
        buildNode(entries,split,end);
    }

    template<class Query,class Visitor>
    void queryNode(const std::vector<Entry>& entries,const Query& query,const Visitor& visit,std::size_t index) const {
        const auto& node=nodes_[index];
        if(!query.intersects(node.bounds)) return;
        if(node.rightChild) {
            queryNode(entries,query,visit,index+1);
            queryNode(entries,query,visit,node.rightChild);
        } else {
            for(auto i=node.begin;i<node.end;++i) {
                const auto& entry=entries[order_[i]];
                if(query.intersects(entry.bounds)) visit(entry);
            }
        }
    }
};

struct ActorEntry {
    ActorId id;
    Box bounds;
};

struct MeshEntry {
    ComponentId id;
    Box bounds;
    std::uint32_t mask;
    Mat4 model;
    MeshBounds local;
};

struct UnboundedMesh {
    ComponentId id;
    std::uint32_t mask;
};

template<class Entry>
bool sameEntries(const std::vector<Entry>& a,const std::vector<Entry>& b) {
    return a.size()==b.size()&&std::equal(a.begin(),a.end(),b.begin(),[](const Entry& l,const Entry& r){return l.id==r.id;});
}

template<class Id>
void sortHandles(std::vector<Id>& result) {
    std::sort(result.begin(),result.end(),[](Id a,Id b){return a.index<b.index;});
}
}

struct SceneSpatialIndex::Impl {
    explicit Impl(SceneSpatialIndexOptions options):options(options) {}
    SceneSpatialIndexOptions options;
    std::uint64_t identity=0;
    SceneSpatialIndexStats stats;
    Tree<ActorEntry> actorTree;
    Tree<MeshEntry> meshTree;
    struct Snapshot {
        std::vector<ActorEntry> actors;
        std::vector<MeshEntry> meshes;
        std::vector<UnboundedMesh> unboundedMeshes;
    } published,staging;

    void checkScene(const Scene& scene) const {
        if(scene.runtimeIdentity()!=identity) throw std::invalid_argument("Spatial index has no publication for this scene");
    }

    template<class Query>
    void queryActors(const Scene& scene,const Query& query,std::vector<ActorId>& result) const {
        checkScene(scene);
        result.clear();
        actorTree.query(published.actors,query,[&](const auto& entry) {
            if constexpr(std::is_same_v<Query,FrustumQuery>) {
                if(!query.frustum.containsPoint(entry.bounds.min)) return;
            }
            const auto* actor=scene.findActor(entry.id);
            if(actor&&actor->isActiveInHierarchy()) result.push_back(entry.id);
        });
        sortHandles(result);
    }

    template<class Query>
    void queryMeshes(const Scene& scene,const Query& query,std::vector<ComponentId>& result,std::uint32_t mask) const {
        checkScene(scene);
        result.clear();
        if(!mask) return;
        const auto append=[&](ComponentId id) {
            const auto* mesh=scene.findComponent(id);
            if(mesh&&mesh->isActiveInHierarchy()) result.push_back(id);
        };
        meshTree.query(published.meshes,query,[&](const auto& entry) {
            if(!(mask&entry.mask)) return;
            if constexpr(std::is_same_v<Query,FrustumQuery>) {
                if(!query.frustum.intersectsTransformedAabb(entry.local.minimum,entry.local.maximum,entry.model)) return;
            }
            append(entry.id);
        });
        if constexpr(std::is_same_v<Query,FrustumQuery>) {
            for(const auto& entry:published.unboundedMeshes) {
                if(entry.mask&mask) append(entry.id);
            }
        }
        sortHandles(result);
    }
};

SceneSpatialIndex::SceneSpatialIndex(SceneSpatialIndexOptions options):impl_(std::make_unique<Impl>(options)) {}
SceneSpatialIndex::~SceneSpatialIndex()=default;

void SceneSpatialIndex::clear() {
    *impl_=Impl(impl_->options);
}

SceneSpatialIndexStats SceneSpatialIndex::stats() const {
    return impl_->stats;
}

void SceneSpatialIndex::refresh(const Scene& scene) {
    auto& index=*impl_;
    auto& candidate=index.staging;
    candidate.actors.clear();
    candidate.meshes.clear();
    candidate.unboundedMeshes.clear();
    const auto* physics=scene.physicsIfCreated();
    scene.visit([&](const Node& node,const Mat4& world) {
        if(index.options.actors) {
            if(const auto* actor=dynamic_cast<const Actor*>(&node)) {
                const auto point=transformPoint(world,{});
                if(finite(point)) candidate.actors.push_back({actor->id(),{point,point}});
            }
        }
        if(!index.options.renderMeshes) return;
        const auto* mesh=dynamic_cast<const MeshComponent*>(&node);
        if(!mesh||!mesh->mesh||mesh->mesh->indices.empty()||!mesh->visibilityMask) return;
        const auto* bulk=dynamic_cast<const MeshInstancesComponent*>(mesh);
        if(bulk&&(!bulk->instances()||bulk->instances()->values().empty())) return;
        if(!mesh->frustumCulling) {
            candidate.unboundedMeshes.push_back({mesh->id(),mesh->visibilityMask});
            return;
        }
        const auto model=physics ? physics->presentationMatrix(node) : world;
        MeshBounds local;
        if(bulk) {
            local=meshWindBounds(bulk->instances()->bounds(),model,bulk->wind().get());
        } else {
            const auto* skinned=dynamic_cast<const SkeletalMeshComponent*>(mesh);
            local=mesh->localBounds(skinned ? skinned->skinPose() : nullptr);
        }
        if(local.valid&&valid({local.minimum,local.maximum})) {
            const auto bounds=transformBounds(local,model);
            if(valid(bounds)) {
                candidate.meshes.push_back({mesh->id(),bounds,mesh->visibilityMask,model,local});
                return;
            }
        }
        candidate.unboundedMeshes.push_back({mesh->id(),mesh->visibilityMask});
    });

    const auto rebuildActors=!sameEntries(candidate.actors,index.published.actors);
    const auto rebuildMeshes=!sameEntries(candidate.meshes,index.published.meshes);
    Tree<ActorEntry> newActors;
    Tree<MeshEntry> newMeshes;
    // Allocations and user-overridable bounds evaluation finish before publication.
    if(rebuildActors) newActors.build(candidate.actors);
    if(rebuildMeshes) newMeshes.build(candidate.meshes);
    if(rebuildActors) index.actorTree=std::move(newActors);
    else index.actorTree.refit(candidate.actors);
    if(rebuildMeshes) index.meshTree=std::move(newMeshes);
    else index.meshTree.refit(candidate.meshes);
    index.stats={candidate.actors.size(),candidate.meshes.size(),candidate.unboundedMeshes.size(),rebuildActors,rebuildMeshes};
    std::swap(index.published,candidate);
    index.identity=scene.runtimeIdentity();
}

void SceneSpatialIndex::queryActors(const Scene& scene,Vec3 min,Vec3 max,std::vector<ActorId>& result) const {
    impl_->queryActors(scene,BoxQuery(min,max),result);
}
void SceneSpatialIndex::queryActors(const Scene& scene,Vec3 center,float radius,std::vector<ActorId>& result) const {
    impl_->queryActors(scene,RadiusQuery(center,radius),result);
}
void SceneSpatialIndex::queryActors(const Scene& scene,const Frustum& frustum,std::vector<ActorId>& result) const {
    impl_->queryActors(scene,FrustumQuery(frustum),result);
}
void SceneSpatialIndex::queryMeshes(const Scene& scene,Vec3 min,Vec3 max,std::vector<ComponentId>& result,std::uint32_t mask) const {
    impl_->queryMeshes(scene,BoxQuery(min,max),result,mask);
}
void SceneSpatialIndex::queryMeshes(const Scene& scene,Vec3 center,float radius,std::vector<ComponentId>& result,std::uint32_t mask) const {
    impl_->queryMeshes(scene,RadiusQuery(center,radius),result,mask);
}
void SceneSpatialIndex::queryMeshes(const Scene& scene,const Frustum& frustum,std::vector<ComponentId>& result,std::uint32_t mask) const {
    impl_->queryMeshes(scene,FrustumQuery(frustum),result,mask);
}
} // namespace engine
