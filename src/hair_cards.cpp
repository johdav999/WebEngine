#include "engine/hair_cards.hpp"
#include <algorithm>
#include <limits>
#include <map>
#include <tuple>

namespace engine {
namespace {
void require(bool valid,const char* message) { if(!valid) throw std::invalid_argument(message); }
bool finite(Vec3 v) { return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z); }
bool bounded(Vec3 v) { return finite(v)&&std::abs(v.x)<=1000000&&std::abs(v.y)<=1000000&&std::abs(v.z)<=1000000; }
void validateLimits(const HairCardLimits& limits) {
    require(limits.maxCardVertices>0&&limits.maxCardVertices<=1048576&&limits.maxSurfaceVertices>0&&
        limits.maxSurfaceVertices<=4194304&&limits.maxSurfaceIndices>0&&limits.maxSurfaceIndices<=12582912&&
        std::isfinite(limits.maxRootOffset)&&limits.maxRootOffset>0&&limits.maxRootOffset<=100,
        "Invalid hair card limits");
}
struct Frame {
    Vec3 origin,x,y,z;
    Vec3 local(Vec3 v) const { return {dot(v,x),dot(v,y),dot(v,z)}; }
    Vec3 world(Vec3 v) const { return x*v.x+y*v.y+z*v.z; }
};
Frame frame(std::span<const Vertex> vertices,std::span<const std::uint32_t> indices,
            const HairCardVertexBinding& root) {
    const auto first=std::size_t(root.triangle)*3;
    require(first<indices.size()&&indices.size()-first>=3,"Hair root triangle out of range");
    auto a=vertices[indices[first]].position,b=vertices[indices[first+1]].position,c=vertices[indices[first+2]].position;
    const Vec3 edge=b-a,other=c-a;
    const double e2=dot(edge,edge),o2=dot(other,other);
    const Vec3 area=cross(edge,other);
    const double a2=dot(area,area);
    require(e2>1e-16&&o2>1e-16&&a2>1e-12*e2*o2,"Degenerate hair attachment triangle");
    const Vec3 x=edge*float(1/std::sqrt(e2)),z=area*float(1/std::sqrt(a2));
    return {a*root.barycentric.x+b*root.barycentric.y+c*root.barycentric.z,x,cross(z,x),z};
}
std::uint64_t hash(std::size_t count,std::span<const std::uint32_t> indices) {
    std::uint64_t value=14695981039346656037ull;
    auto mix=[&](std::uint64_t v) { for(unsigned i=0;i<8;++i){value^=(v>>(i*8))&255;value*=1099511628211ull;} };
    mix(count);mix(indices.size());for(auto i:indices)mix(i);return value;
}
void validateSurface(std::span<const Vertex> vertices,std::span<const std::uint32_t> indices) {
    require(!vertices.empty()&&!indices.empty()&&indices.size()%3==0,"Invalid hair attachment surface");
    for(auto& v:vertices)require(bounded(v.position),"Invalid hair attachment surface position");
    for(auto i:indices)require(i<vertices.size(),"Hair attachment surface index out of range");
}
// Closest point on a nondegenerate triangle, expressed in barycentric coordinates.
Vec3 closest(Vec3 p,Vec3 a,Vec3 b,Vec3 c) {
    const auto ab=b-a,ac=c-a,ap=p-a;
    const float d1=dot(ab,ap),d2=dot(ac,ap);
    if(d1<=0&&d2<=0)return {1,0,0};
    const auto bp=p-b;const float d3=dot(ab,bp),d4=dot(ac,bp);
    if(d3>=0&&d4<=d3)return {0,1,0};
    const float vc=d1*d4-d3*d2;
    if(vc<=0&&d1>=0&&d3<=0){const float v=d1/(d1-d3);return {1-v,v,0};}
    const auto cp=p-c;const float d5=dot(ab,cp),d6=dot(ac,cp);
    if(d6>=0&&d5<=d6)return {0,0,1};
    const float vb=d5*d2-d1*d6;
    if(vb<=0&&d2>=0&&d6<=0){const float w=d2/(d2-d6);return {1-w,0,w};}
    const float va=d3*d6-d5*d4;
    if(va<=0&&(d4-d3)>=0&&(d5-d6)>=0){const float w=(d4-d3)/((d4-d3)+(d5-d6));return {0,1-w,w};}
    const float divisor=1/(va+vb+vc),v=vb*divisor,w=vc*divisor;return {1-v-w,v,w};
}
}
std::shared_ptr<const HairCardBinding> HairCardBinding::project(std::shared_ptr<const Mesh> cards,
    const Mesh& neutral,std::span<const Vec3> positions,float maxDistance,
    std::size_t maxTests,const HairCardLimits& limits) {
    validateLimits(limits);
    require(cards&&!positions.empty()&&positions.size()==cards->vertices.size()&&positions.size()<=limits.maxCardVertices,
        "Hair projection requires an explicit root for every card vertex");
    require(neutral.vertices.size()<=limits.maxSurfaceVertices&&neutral.indices.size()<=limits.maxSurfaceIndices,
        "Hair projection surface budget exceeded");
    require(std::isfinite(maxDistance)&&maxDistance>0&&maxDistance<=100&&maxTests>0&&maxTests<=256000000,
        "Invalid hair projection limits");
    validateSurface(neutral.vertices,neutral.indices);
    const auto triangles=neutral.indices.size()/3;
    // Authored strips commonly repeat one root for every vertex. Project each
    // distinct root once; admission still bounds all actual triangle tests.
    std::map<std::tuple<float,float,float>,HairCardVertexBinding> projected;
    for(auto p:positions){require(bounded(p),"Invalid hair root position");projected.try_emplace({p.x,p.y,p.z});}
    require(triangles<=maxTests/projected.size(),"Hair projection work budget exceeded; use authored triangle bindings");
    std::vector<HairCardVertexBinding> roots;roots.reserve(positions.size());
    for(auto& [key,result]:projected) {
        const Vec3 p{std::get<0>(key),std::get<1>(key),std::get<2>(key)};
        HairCardVertexBinding best;float bestDistance=std::numeric_limits<float>::infinity();
        for(std::size_t t=0;t<triangles;++t) {
            const auto a=neutral.vertices[neutral.indices[t*3]].position,b=neutral.vertices[neutral.indices[t*3+1]].position,
                c=neutral.vertices[neutral.indices[t*3+2]].position;
            const auto ab=b-a,ac=c-a,area=cross(ab,ac);
            if(dot(ab,ab)<=1e-16f||dot(ac,ac)<=1e-16f||double(dot(area,area))<=1e-12*double(dot(ab,ab))*dot(ac,ac))continue;
            const auto bary=closest(p,a,b,c),delta=a*bary.x+b*bary.y+c*bary.z-p;const float distance=dot(delta,delta);
            if(distance<bestDistance){bestDistance=distance;best={std::uint32_t(t),bary};}
        }
        require(bestDistance<=maxDistance*maxDistance,"No nondegenerate surface within hair root projection distance");
        result=best;
    }
    for(auto p:positions)roots.push_back(projected.at({p.x,p.y,p.z}));
    return create(std::move(cards),neutral,roots,limits);
}
std::shared_ptr<const HairCardBinding> HairCardBinding::create(std::shared_ptr<const Mesh> cards,
    const Mesh& neutral,std::span<const HairCardVertexBinding> roots,const HairCardLimits& limits) {
    validateLimits(limits);
    require(cards&& !cards->vertices.empty()&&cards->vertices.size()<=limits.maxCardVertices,
        "Hair card vertex budget exceeded");
    require(cards->skin.empty()&&!cards->skeleton&&cards->morphTargets.empty()&&cards->lods.empty()&&
        !cards->clusterLod&&!cards->clusterStream,"Hair cards require static single-LOD geometry");
    require(roots.size()==cards->vertices.size(),"Hair roots must cover every card vertex");
    require(neutral.vertices.size()<=limits.maxSurfaceVertices&&neutral.indices.size()<=limits.maxSurfaceIndices,
        "Hair attachment surface budget exceeded");
    require(cards->indices.size()<=limits.maxSurfaceIndices,"Hair card index budget exceeded");
    validateSurface(neutral.vertices,neutral.indices);validateSurface(cards->vertices,cards->indices);
    for(auto& part:cards->parts)require(part.firstIndex<=cards->indices.size()&&
        part.indexCount<=cards->indices.size()-part.firstIndex&&part.indexCount%3==0&&
        part.materialIndex<cards->materials.size(),"Invalid hair card material range");
    auto out=std::shared_ptr<HairCardBinding>(new HairCardBinding);
    // Own a private geometry snapshot; shared materials/textures remain immutable
    // ordinary resources. Caller mutation of its input Mesh cannot alter bindings.
    out->mesh_=std::make_shared<const Mesh>(*cards);
    out->surfaceVertexCount_=neutral.vertices.size();out->surfaceIndices_=neutral.indices;
    out->topologyHash_=hash(neutral.vertices.size(),neutral.indices);
    out->roots_.assign(roots.begin(),roots.end());out->local_.reserve(roots.size());
    for(std::size_t i=0;i<roots.size();++i) {
        auto& root=out->roots_[i];auto& v=cards->vertices[i];
        require(finite(root.barycentric)&&root.barycentric.x>=0&&root.barycentric.y>=0&&root.barycentric.z>=0&&
            std::abs(root.barycentric.x+root.barycentric.y+root.barycentric.z-1)<=1e-5f,
            "Invalid hair root barycentric coordinates");
        const float sum=root.barycentric.x+root.barycentric.y+root.barycentric.z;
        root.barycentric=root.barycentric*(1/sum);
        const Frame f=frame(neutral.vertices,neutral.indices,root);
        const Vec3 offset=v.position-f.origin,tangent{v.tangent[0],v.tangent[1],v.tangent[2]};
        require(dot(offset,offset)<=limits.maxRootOffset*limits.maxRootOffset,"Hair root offset exceeds budget");
        require(finite(v.normal)&&dot(v.normal,v.normal)>1e-12f&&finite(tangent)&&dot(tangent,tangent)>1e-12f&&
            std::isfinite(v.uv.x)&&std::isfinite(v.uv.y)&&std::isfinite(v.tangent[3])&&
            std::abs(std::abs(v.tangent[3])-1)<1e-5f,"Invalid hair card vertex attributes");
        out->local_.push_back({f.local(offset),f.local(normalized(v.normal)),f.local(normalized(tangent))});
    }
    return out;
}
std::shared_ptr<const MorphPose> HairCardBinding::deform(std::span<const Vertex> vertices,
    std::span<const std::uint32_t> indices,std::uint64_t revision) const {
    require(revision!=0,"Hair pose revision must be nonzero");
    require(vertices.size()==surfaceVertexCount_&&indices.size()==surfaceIndices_.size()&&
        hash(vertices.size(),indices)==topologyHash_&&std::equal(indices.begin(),indices.end(),surfaceIndices_.begin()),
        "Hair attachment surface topology changed; rebind required");
    validateSurface(vertices,indices);
    auto output=std::make_shared<MorphPose>();output->vertices=mesh_->vertices;output->revision=revision;
    for(std::size_t i=0;i<roots_.size();++i) {
        const Frame f=frame(vertices,indices,roots_[i]);auto& v=output->vertices[i];const auto& local=local_[i];
        v.position=f.origin+f.world(local.offset);v.normal=normalized(f.world(local.normal));
        const Vec3 t=normalized(f.world(local.tangent));v.tangent[0]=t.x;v.tangent[1]=t.y;v.tangent[2]=t.z;
        require(bounded(v.position)&&finite(v.normal)&&finite(t),"Invalid deformed hair vertex");
    }
    return output;
}
} // namespace engine
