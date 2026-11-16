#include "engine/hair_dynamics.hpp"
#include <algorithm>
#include <limits>

namespace engine {
namespace {
void require(bool value,const char* text){if(!value)throw std::invalid_argument(text);}
bool finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
bool bounded(Vec3 p,float maximum=1000){return finite(p)&&std::abs(p.x)<=maximum&&std::abs(p.y)<=maximum&&std::abs(p.z)<=maximum;}
float length(Vec3 p){return std::sqrt(dot(p,p));}
Vec3 unit(Vec3 p,Vec3 fallback={0,1,0}){const float n=dot(p,p);return n>1e-20f?p*(1/std::sqrt(n)):fallback;}
Vec3 perpendicular(Vec3 t){const Vec3 a=std::abs(t.x)<.6f?Vec3{1,0,0}:Vec3{0,1,0};return unit(a-t*dot(a,t));}
Vec3 rotate(Vec3 p,Vec3 from,Vec3 to){
    const auto axis=cross(from,to);const float c=std::clamp(dot(from,to),-1.f,1.f);
    if(c<-.9999f){const auto n=perpendicular(from);return n*(2*dot(n,p))-p;}
    return p+cross(axis,p)+cross(axis,cross(axis,p))*(1/(1+c));
}
bool same(Vec3 a,Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}
void forcesValid(Vec3 gravity,Vec3 wind){require(bounded(gravity,100)&&bounded(wind,100),"Invalid hair dynamics acceleration");}
void optionsValid(const HairStrandDynamicsOptions& o){
    require(std::isfinite(o.fixedStep)&&o.fixedStep>=1.0/1000&&o.fixedStep<=1.0/30&&o.maxSubsteps>0&&o.maxSubsteps<=32&&
        o.constraintIterations>0&&o.constraintIterations<=16&&std::isfinite(o.damping)&&o.damping>=0&&o.damping<=120&&
        std::isfinite(o.shapeStiffness)&&o.shapeStiffness>=0&&o.shapeStiffness<=120&&std::isfinite(o.maxDisplacement)&&o.maxDisplacement>0&&o.maxDisplacement<=2&&
        std::isfinite(o.collisionFriction)&&o.collisionFriction>=0&&o.collisionFriction<=1&&o.maxParticles>=2&&o.maxParticles<=2097152,
        "Invalid hair dynamics options");forcesValid(o.gravity,o.windAcceleration);
}
}

struct HairStrandDynamics::Impl {
    struct Curve {std::size_t first,count,vertex;};
    std::shared_ptr<const HairStrandBinding> binding;
    HairStrandDynamicsOptions options;
    std::uint32_t sides=3;
    std::vector<Curve> curves;
    std::vector<float> lengths,radii;
    std::vector<Vec3> positions,previous,surfacePositions;
    std::vector<std::uint32_t> surfaceIndices;
    std::vector<HairStrandCollider> colliders;
    std::shared_ptr<const MorphPose> attached,published;
    HairStrandDynamicsDiagnostics diagnostics;
    double accumulator=0;
    std::uint64_t revision=0;
    bool collidersChanged=false;

    std::vector<Vec3> centers(const MorphPose& source) const {
        std::vector<Vec3> out;out.reserve(lengths.size());
        for(const auto& c:curves){
            for(std::size_t j=0;j<c.count;++j){
                Vec3 center{};for(unsigned side=0;side<sides;++side)center=center+source.vertices[c.vertex+j*sides+side].position;
                center=center*(1.f/sides);
                // End-cap vertices retain the exact source centre, avoiding ring
                // summation roundoff at pinned roots and zero-radius tips.
                if(j==0)center=source.vertices[c.vertex+c.count*sides].position;
                if(j+1==c.count)center=source.vertices[c.vertex+c.count*sides+1].position;
                out.push_back(center);
            }
        }
        return out;
    }
    bool sameSurface(std::span<const Vertex> vertices,std::span<const std::uint32_t> indices) const {
        require(!vertices.empty()&&!indices.empty()&&indices.size()%3==0,"Invalid dynamics attachment surface");
        for(const auto& v:vertices)require(bounded(v.position),"Invalid dynamics surface position");
        for(auto index:indices)require(index<vertices.size(),"Dynamics surface index out of range");
        if(!attached)return false;
        require(indices.size()==surfaceIndices.size()&&std::equal(indices.begin(),indices.end(),surfaceIndices.begin())&&vertices.size()==surfacePositions.size(),
            "Hair dynamics attachment topology changed");
        for(std::size_t i=0;i<vertices.size();++i)if(!same(vertices[i].position,surfacePositions[i]))return false;
        return true;
    }
    bool collide(Vec3& p,Vec3 target,float particleRadius) const {
        bool hit=false;
        for(const auto& collider:colliders){
            const auto axis=collider.b-collider.a;const auto axis2=dot(axis,axis);
            const float t=axis2>1e-20f?std::clamp(dot(p-collider.a,axis)/axis2,0.f,1.f):0.f;
            const auto nearest=collider.a+axis*t,delta=p-nearest;const float distance2=dot(delta,delta),radius=collider.radius+particleRadius;
            if(distance2<radius*radius){p=nearest+unit(delta,unit(target-nearest))*radius;hit=true;}
        }
        return hit;
    }
};

HairStrandDynamics::HairStrandDynamics(std::shared_ptr<const HairStrandBinding> binding,const HairStrandDynamicsOptions& options):impl_(std::make_unique<Impl>()){
    optionsValid(options);require(bool(binding),"Missing hair dynamics binding");auto& d=*impl_;d.binding=std::move(binding);d.options=options;
    const auto& geometry=*d.binding->geometry();const auto& mesh=*geometry.mesh();
    require(mesh.indices.size()>=3,"Invalid dynamics geometry");d.sides=mesh.indices[2]-mesh.indices[0];
    require(d.sides>=3&&d.sides<=6&&geometry.pointCount()<=options.maxParticles,"Hair dynamics particle budget exceeded");
    std::size_t first=0;for(const auto& range:geometry.vertexRanges()){
        require(range.vertexCount>=2+2*d.sides&&(range.vertexCount-2)%d.sides==0,"Unsupported strand dynamics tube topology");
        const auto count=(range.vertexCount-2)/d.sides;d.curves.push_back({first,count,range.firstVertex});first+=count;
    }
    require(first==geometry.pointCount(),"Inconsistent strand dynamics samples");
    d.lengths.resize(first);d.radii.resize(first);
    MorphPose neutral;neutral.vertices=mesh.vertices;const auto centers=d.centers(neutral);
    for(const auto& c:d.curves)for(std::size_t j=0;j<c.count;++j){const auto index=c.first+j;
        d.lengths[index]=j?length(centers[index]-centers[index-1]):0;
        require(!j||d.lengths[index]>1e-10f,"Degenerate dynamics segment");
        d.radii[index]=length(mesh.vertices[c.vertex+j*d.sides].position-centers[index]);
    }
}
HairStrandDynamics::~HairStrandDynamics()=default;
HairStrandDynamics::HairStrandDynamics(HairStrandDynamics&&) noexcept=default;
HairStrandDynamics& HairStrandDynamics::operator=(HairStrandDynamics&&) noexcept=default;
void HairStrandDynamics::setForces(Vec3 gravity,Vec3 wind){forcesValid(gravity,wind);impl_->options.gravity=gravity;impl_->options.windAcceleration=wind;}
void HairStrandDynamics::setColliders(std::span<const HairStrandCollider> input){
    require(input.size()<=32,"Hair collider budget exceeded");for(const auto& c:input)require(bounded(c.a)&&bounded(c.b)&&std::isfinite(c.radius)&&c.radius>0&&c.radius<=2,"Invalid hair collider");
    std::vector<HairStrandCollider> candidate(input.begin(),input.end());impl_->colliders=std::move(candidate);impl_->collidersChanged=true;
}
void HairStrandDynamics::reset(){auto& d=*impl_;d.positions.clear();d.previous.clear();d.surfacePositions.clear();d.surfaceIndices.clear();d.attached.reset();d.published.reset();d.accumulator=0;d.diagnostics={};}
const std::shared_ptr<const MorphPose>& HairStrandDynamics::pose() const noexcept{return impl_->published;}
const HairStrandDynamicsDiagnostics& HairStrandDynamics::diagnostics() const noexcept{return impl_->diagnostics;}

std::shared_ptr<const MorphPose> HairStrandDynamics::update(std::span<const Vertex> surface,std::span<const std::uint32_t> indices,double delta,std::uint64_t surfaceRevision){
    auto& d=*impl_;const auto& o=d.options;
    require(std::isfinite(delta)&&delta>=0&&delta<=60&&surfaceRevision!=0,"Invalid hair simulation delta or revision");
    const bool unchanged=d.sameSurface(surface,indices);
    const auto attached=unchanged?d.attached:d.binding->deform(surface,indices,surfaceRevision);
    const double total=d.accumulator+delta;
    const auto due=std::uint64_t(std::floor(total/o.fixedStep+1e-9));const auto steps=std::min<std::uint64_t>(due,o.maxSubsteps);
    const double accumulator=std::max(0.0,total-double(due)*o.fixedStep);
    auto diagnostics=d.diagnostics;diagnostics.droppedSeconds+=double(due-steps)*o.fixedStep;
    require(steps<=std::numeric_limits<std::uint64_t>::max()-diagnostics.simulatedSteps,"Hair simulation step counter overflow");diagnostics.simulatedSteps+=steps;
    const auto acceleration=o.gravity+o.windAcceleration;const bool noForce=dot(acceleration,acceleration)<1e-20f;
    if(unchanged&&d.published&&(!steps||(diagnostics.sleeping&&noForce&&!d.collidersChanged))){
        d.accumulator=accumulator;d.diagnostics=diagnostics;return d.published;
    }
    const auto target=d.centers(*attached);
    auto positions=d.positions.empty()?target:d.positions,previous=d.previous.empty()?target:d.previous;
    const float h=float(o.fixedStep),damping=std::exp(-o.damping*h),shape=1-std::exp(-o.shapeStiffness*h);
    for(std::uint64_t step=0;step<steps;++step){
        for(const auto& c:d.curves){
            positions[c.first]=previous[c.first]=target[c.first];
            for(std::size_t j=1;j<c.count;++j){const auto p=c.first+j;const auto old=positions[p];
                positions[p]=old+(old-previous[p])*damping+acceleration*(h*h);previous[p]=old;
                positions[p]=positions[p]+(target[p]-positions[p])*shape;
                auto displacement=positions[p]-target[p];const float distance=length(displacement);
                if(distance>o.maxDisplacement)positions[p]=target[p]+displacement*(o.maxDisplacement/distance);
            }
            for(unsigned iteration=0;iteration<o.constraintIterations;++iteration){
                positions[c.first]=target[c.first];
                for(std::size_t j=1;j<c.count;++j){const auto p=c.first+j;const auto v=positions[p]-positions[p-1];
                    const float distance=length(v);const auto correction=unit(v,unit(target[p]-target[p-1]))*(distance-d.lengths[p]);
                    if(j==1)positions[p]=positions[p]-correction;
                    else {positions[p]=positions[p]-correction*.5f;positions[p-1]=positions[p-1]+correction*.5f;}
                }
                for(std::size_t j=1;j<c.count;++j){const auto p=c.first+j;if(d.collide(positions[p],target[p],d.radii[p]))previous[p]=previous[p]+(positions[p]-previous[p])*o.collisionFriction;}
            }
        }
    }
    // Root attachment is instantaneous even if less than one fixed step elapsed.
    for(const auto& c:d.curves)positions[c.first]=previous[c.first]=target[c.first];
    diagnostics.maxDisplacement=0;diagnostics.sleeping=noForce;
    for(std::size_t i=0;i<positions.size();++i){require(bounded(positions[i])&&bounded(previous[i]),"Nonfinite hair dynamics state");
        diagnostics.maxDisplacement=std::max(diagnostics.maxDisplacement,length(positions[i]-target[i]));
        if(length(positions[i]-target[i])>1e-6f||length(positions[i]-previous[i])>1e-7f)diagnostics.sleeping=false;
    }
    if(diagnostics.sleeping&&d.colliders.empty()){positions=target;previous=target;}
    require(d.revision!=std::numeric_limits<std::uint64_t>::max(),"Hair pose revision overflow");
    auto output=std::make_shared<MorphPose>(*attached);output->revision=d.revision+1;
    for(const auto& c:d.curves){
        for(std::size_t j=0;j<c.count;++j){const auto p=c.first+j;
            const auto current=unit(j==0?positions[p+1]-positions[p]:j+1==c.count?positions[p]-positions[p-1]:positions[p+1]-positions[p-1]);
            const auto& base=attached->vertices[c.vertex+j*d.sides];const Vec3 original{base.tangent[0],base.tangent[1],base.tangent[2]};
            for(unsigned side=0;side<d.sides;++side){auto& v=output->vertices[c.vertex+j*d.sides+side];
                v.position=positions[p]+rotate(v.position-target[p],original,current);v.normal=unit(rotate(v.normal,original,current));v.tangent={current.x,current.y,current.z,v.tangent[3]};
            }
            if(j==0||j+1==c.count){auto& cap=output->vertices[c.vertex+c.count*d.sides+(j?1:0)];const auto tangent=rotate({cap.tangent[0],cap.tangent[1],cap.tangent[2]},original,current);
                cap.position=positions[p];cap.normal=current*(j?1.f:-1.f);cap.tangent={tangent.x,tangent.y,tangent.z,cap.tangent[3]};}
        }
    }
    // Publish state only after every solver/output allocation and validation.
    std::vector<Vec3> newSurface;if(!unchanged){newSurface.reserve(surface.size());for(const auto& v:surface)newSurface.push_back(v.position);}
    std::vector<std::uint32_t> newIndices;if(!unchanged)newIndices.assign(indices.begin(),indices.end());
    d.positions=std::move(positions);d.previous=std::move(previous);d.attached=attached;d.published=std::move(output);++d.revision;
    if(!unchanged){d.surfacePositions=std::move(newSurface);d.surfaceIndices=std::move(newIndices);}
    d.accumulator=accumulator;d.diagnostics=diagnostics;d.collidersChanged=false;return d.published;
}
} // namespace engine
