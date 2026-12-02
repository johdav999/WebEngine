#include "engine/foot_plant.hpp"
#include "engine/animation.hpp"
#include <limits>

namespace engine {
namespace {
bool finitePoint(Vec3 p) { return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z); }
float length(Vec3 p) { return std::sqrt(dot(p,p)); }
void validateSurface(const SoleSurface& ground) {
    if(!finitePoint(ground.point)||!finitePoint(ground.normal)||std::abs(length(ground.normal)-1.f)>.001f)
        throw std::invalid_argument("Invalid sole support surface");
}
Mat4 supportInverse(const FootSupport& support) {
    if(!support.id) throw std::invalid_argument("Invalid foot support identity");
    for(float v:support.localToWorld.m) if(!std::isfinite(v)) throw std::invalid_argument("Invalid foot support transform");
    const auto& m=support.localToWorld.m;
    const Vec3 x{m[0],m[1],m[2]},y{m[4],m[5],m[6]},z{m[8],m[9],m[10]};
    if(m[3]!=0||m[7]!=0||m[11]!=0||m[15]!=1||std::abs(length(x)-1)>.001f||
       std::abs(length(y)-1)>.001f||std::abs(length(z)-1)>.001f||
       std::abs(dot(x,y))>.001f||std::abs(dot(y,z))>.001f||std::abs(dot(z,x))>.001f||dot(cross(x,y),z)<.998f)
        throw std::invalid_argument("Foot supports require a rigid transform");
    return inverseAffine(support.localToWorld);
}
Mat4 align(Vec3 from,Vec3 to) {
    const float cosine=std::clamp(dot(from,to),-1.f,1.f);
    if(cosine>1.f-1e-7f) return Mat4::identity();
    Vec3 axis=cross(from,to);
    if(length(axis)<1e-6f) axis=cross(from,std::abs(from.y)<.8f?Vec3{0,1,0}:Vec3{1,0,0});
    axis=normalized(axis);
    const float half=.5f*std::acos(cosine),s=std::sin(half);
    return RootMotionDelta{{},{axis.x*s,axis.y*s,axis.z*s,std::cos(half)}}.matrix();
}
}

Mat4 FootPlant::advance(SoleContact phase,const FootSupport& support,const std::array<Vec3,2>& sole,
                        const std::array<SoleSurface,2>& ground) {
    if(static_cast<unsigned>(phase)>3 || !finitePoint(sole[0]) || !finitePoint(sole[1]))
        throw std::invalid_argument("Invalid authored sole contact");
    const auto inverse=supportInverse(support);
    for(const auto& g:ground) validateSurface(g);
    const Vec3 soleLine=sole[1]-sole[0];
    const float span=length(soleLine);
    if(!std::isfinite(span)||span<1e-5f) throw std::invalid_argument("Coincident sole landmarks");
    auto next=support.id==support_?active_:std::array<std::uint64_t,2>{};
    auto anchor=anchors_;
    auto serial=serial_;
    const std::array<bool,2> wanted{(unsigned(phase)&1)!=0,(unsigned(phase)&2)!=0};
    std::array<Vec3,2> goal{};
    for(std::size_t i=0;i<2;++i) {
        if(!wanted[i]) next[i]=0;
        goal[i]=next[i]?transformPoint(support.localToWorld,anchor[i]):ground[i].point;
    }
    if(wanted[0]&&wanted[1]&&(!next[0]||!next[1])) {
        // Fit the real boot length to the measured slope. Preserve the prior
        // pivot, including ball-to-flat on landing.
        const auto slope=ground[1].point-ground[0].point;
        if(length(slope)<1e-6f) throw std::invalid_argument("Degenerate sole projection");
        const Vec3 line=normalized(slope)*span;
        if(next[1]) goal[0]=goal[1]-line;
        else goal[1]=goal[0]+line;
    }
    for(std::size_t i=0;i<2;++i) if(wanted[i]&&!next[i]) {
        if(serial==std::numeric_limits<std::uint64_t>::max()) throw std::overflow_error("Foot plant serial exhausted");
        next[i]=++serial;
        anchor[i]=transformPoint(inverse,goal[i]);
    }
    auto correction=Mat4::identity();
    if(wanted[0]||wanted[1]) {
        const auto pivot=wanted[0]?0u:1u;
        if(wanted[0]&&wanted[1]) correction=align(soleLine*(1/span),normalized(goal[1]-goal[0]));
        const Vec3 offset=goal[pivot]-transformPoint(correction,sole[pivot]);
        correction.m[12]=offset.x;correction.m[13]=offset.y;correction.m[14]=offset.z;
    }
    active_=next;anchors_=anchor;serial_=serial;support_=support.id;
    return correction;
}

FootPlantSample FootPlant::measure(std::size_t landmark,const FootSupport& support,Vec3 world,SoleSurface ground) const {
    const auto inverse=supportInverse(support);
    validateSurface(ground);
    if(!finitePoint(world)||landmark>=2) throw std::invalid_argument("Invalid rendered sole sample");
    const auto id=support_==support.id?active_[landmark]:0;
    const Vec3 delta=world-transformPoint(support.localToWorld,anchors_[landmark]);
    return {id,world,transformPoint(inverse,world),id?length(delta-ground.normal*dot(delta,ground.normal)):0,
            dot(world-ground.point,ground.normal)};
}
}
