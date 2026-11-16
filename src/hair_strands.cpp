#include "engine/hair_strands.hpp"
#include <algorithm>
#include <bit>
#include <limits>

namespace engine {
namespace {
void require(bool valid,const char* text){if(!valid)throw std::invalid_argument(text);}
bool finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
bool bounded(Vec3 p){return finite(p)&&std::abs(p.x)<=1000&&std::abs(p.y)<=1000&&std::abs(p.z)<=1000;}
void limitsValid(const HairStrandLimits& l){
    require(l.maxFileBytes>=16&&l.maxFileBytes<=512u*1024u*1024u&&l.maxCurves>0&&l.maxCurves<=1048576&&
        l.maxPoints>=2&&l.maxPoints<=16777216&&l.maxPointsPerCurve>=2&&l.maxPointsPerCurve<=16384,"Invalid strand asset limits");
}
void sourceValid(std::span<const HairStrandCurve> curves,std::span<const HairStrandPoint> points,const HairStrandLimits& l){
    limitsValid(l);
    require(!curves.empty()&&curves.size()<=l.maxCurves&&points.size()>=2&&points.size()<=l.maxPoints,"Strand source count budget exceeded");
    require(16ull+20ull*curves.size()+16ull*points.size()<=l.maxFileBytes,"Strand source byte budget exceeded");
    std::size_t end=0;
    for(const auto& c:curves){
        require(c.firstPoint==end&&c.pointCount>=2&&c.pointCount<=l.maxPointsPerCurve&&c.pointCount<=points.size()-end,
            "Strand curves must cover contiguous points exactly");
        require(std::isfinite(c.rootUv.x)&&std::isfinite(c.rootUv.y)&&std::abs(c.rootUv.x)<=10000&&std::abs(c.rootUv.y)<=10000,"Invalid strand root UV");
        bool positive=false;
        for(std::size_t j=0;j<c.pointCount;++j){const auto& p=points[end+j];
            require(bounded(p.position)&&std::isfinite(p.radius)&&p.radius>=0&&p.radius<=.02f,"Invalid strand point or radius");
            positive=positive||p.radius>0;
            if(j){const auto delta=p.position-points[end+j-1].position;require(dot(delta,delta)>1e-20f,"Coincident consecutive strand points");}
        }
        require(positive,"Strand must have a positive radius");end+=c.pointCount;
    }
    require(end==points.size(),"Unreferenced strand points");
}
struct Reader {
    std::span<const std::byte> bytes;std::size_t offset=0;
    std::uint32_t u32(){require(offset<=bytes.size()&&bytes.size()-offset>=4,"Truncated strand source");std::uint32_t v=0;for(unsigned i=0;i<4;++i)v|=std::to_integer<std::uint32_t>(bytes[offset++])<<(i*8);return v;}
    float f32(){return std::bit_cast<float>(u32());}
};
Vec3 unit(Vec3 v){const float length2=dot(v,v);require(finite(v)&&length2>1e-20f,"Degenerate strand direction");return v*(1/std::sqrt(length2));}
Vec3 perpendicular(Vec3 tangent){
    const Vec3 axis=std::abs(tangent.x)<.6f?Vec3{1,0,0}:std::abs(tangent.y)<.6f?Vec3{0,1,0}:Vec3{0,0,1};
    return unit(axis-tangent*dot(axis,tangent));
}
struct StrandSamples {std::vector<HairStrandPoint> points;std::vector<float> arc;};
StrandSamples sample(const HairStrandAsset& a,std::uint32_t index,std::uint32_t maximum){
    const auto& c=a.curves()[index];const auto input=std::span(a.points()).subspan(c.firstPoint,c.pointCount);
    std::vector<float> length(input.size(),0);
    for(std::size_t i=1;i<input.size();++i){const auto d=input[i].position-input[i-1].position;length[i]=length[i-1]+std::sqrt(dot(d,d));}
    require(std::isfinite(length.back())&&length.back()>0,"Invalid strand arc length");
    StrandSamples out;
    const auto count=std::min(c.pointCount,maximum);out.points.reserve(count);out.arc.reserve(count);
    if(count==c.pointCount){out.points.assign(input.begin(),input.end());for(auto x:length)out.arc.push_back(x/length.back());return out;}
    std::size_t segment=1;
    for(std::uint32_t i=0;i<count;++i){
        const float u=float(i)/float(count-1),distance=u*length.back();
        while(segment+1<length.size()&&length[segment]<distance)++segment;
        const float weight=std::clamp((distance-length[segment-1])/(length[segment]-length[segment-1]),0.f,1.f);
        const auto& p=input[segment-1];const auto& q=input[segment];
        out.points.push_back({p.position+(q.position-p.position)*weight,p.radius+(q.radius-p.radius)*weight});out.arc.push_back(u);
    }
    return out;
}
struct Frame {
    Vec3 origin,x,y,z;
    Vec3 local(Vec3 p)const{return {dot(p,x),dot(p,y),dot(p,z)};}
    Vec3 world(Vec3 p)const{return x*p.x+y*p.y+z*p.z;}
};
Frame rootFrame(std::span<const Vertex> vertices,std::span<const std::uint32_t> indices,const HairStrandRootBinding& root){
    const auto first=std::size_t(root.triangle)*3;
    require(first<indices.size()&&indices.size()-first>=3,"Strand root triangle outside surface");
    const auto a=vertices[indices[first]].position,b=vertices[indices[first+1]].position,c=vertices[indices[first+2]].position;
    const auto edge=b-a,other=c-a,area=cross(edge,other);const double e2=dot(edge,edge),o2=dot(other,other),a2=dot(area,area);
    require(e2>1e-16&&o2>1e-16&&a2>1e-12*e2*o2,"Degenerate strand attachment triangle");
    const auto x=unit(edge),z=unit(area);
    return {a*root.barycentric.x+b*root.barycentric.y+c*root.barycentric.z,x,cross(z,x),z};
}
void surfaceValid(std::span<const Vertex> vertices,std::span<const std::uint32_t> indices){
    require(!vertices.empty()&&!indices.empty()&&indices.size()%3==0,"Invalid strand attachment surface");
    for(const auto& v:vertices)require(bounded(v.position),"Invalid strand surface position");
    for(auto i:indices)require(i<vertices.size(),"Strand surface index out of range");
}
}

std::shared_ptr<const HairStrandAsset> HairStrandAsset::create(std::span<const HairStrandCurve> curves,
    std::span<const HairStrandPoint> points,const HairStrandLimits& limits){
    sourceValid(curves,points,limits);auto out=std::shared_ptr<HairStrandAsset>(new HairStrandAsset);
    out->curves_.assign(curves.begin(),curves.end());out->points_.assign(points.begin(),points.end());return out;
}
std::shared_ptr<const HairStrandAsset> HairStrandAsset::load(std::span<const std::byte> bytes,const HairStrandLimits& limits){
    limitsValid(limits);require(bytes.size()>=16&&bytes.size()<=limits.maxFileBytes,"Strand source byte budget exceeded");
    constexpr char magic[]="WEHS0001";for(std::size_t i=0;i<8;++i)require(bytes[i]==std::byte(magic[i]),"Unsupported strand source format");
    Reader reader{bytes,8};const auto count=reader.u32(),points=reader.u32();
    require(count>0&&count<=limits.maxCurves&&points>=2&&points<=limits.maxPoints,"Strand source count budget exceeded");
    require(16ull+20ull*count+16ull*points==bytes.size(),"Strand source length does not match counts");
    std::vector<HairStrandCurve> curves;std::vector<HairStrandPoint> vertices;curves.reserve(count);vertices.reserve(points);
    for(std::uint32_t i=0;i<count;++i){HairStrandCurve c;c.firstPoint=reader.u32();c.pointCount=reader.u32();c.rootUv={reader.f32(),reader.f32()};c.seed=reader.u32();curves.push_back(c);}
    for(std::uint32_t i=0;i<points;++i){HairStrandPoint p;p.position={reader.f32(),reader.f32(),reader.f32()};p.radius=reader.f32();vertices.push_back(p);}
    sourceValid(curves,vertices,limits);auto out=std::shared_ptr<HairStrandAsset>(new HairStrandAsset);
    out->curves_=std::move(curves);out->points_=std::move(vertices);return out;
}

std::shared_ptr<const HairStrandGeometry> HairStrandGeometry::create(std::shared_ptr<const HairStrandAsset> asset,
    const HairStrandGeometryOptions& options,std::shared_ptr<const Material> material){
    require(bool(asset),"Missing strand source");
    require(std::isfinite(options.density)&&options.density>0&&options.density<=1&&std::isfinite(options.radiusScale)&&options.radiusScale>0&&options.radiusScale<=16&&
        options.maxCurves>0&&options.maxCurves<=262144&&options.maxPointsPerCurve>=2&&options.maxPointsPerCurve<=256&&options.tubeSides>=3&&options.tubeSides<=6&&
        options.maxVertices>0&&options.maxVertices<=4000000&&options.maxIndices>0&&options.maxIndices<=24000000,"Invalid strand geometry options");
    const auto sourceCount=asset->curves().size();
    const auto count=std::min<std::size_t>(options.maxCurves,std::max<std::size_t>(1,std::size_t(std::floor(double(sourceCount)*options.density))));
    auto out=std::shared_ptr<HairStrandGeometry>(new HairStrandGeometry);out->asset_=std::move(asset);out->selected_.reserve(count);out->ranges_.reserve(count);
    std::size_t vertexCount=0,indexCount=0;
    for(std::size_t i=0;i<count;++i){
        // The midpoint of each equal source-index stratum covers the complete
        // authored distribution instead of retaining only the first clump.
        const auto index=std::uint32_t((std::uint64_t(2*i+1)*sourceCount)/(2*count));out->selected_.push_back(index);
        const auto points=std::min(out->asset_->curves()[index].pointCount,options.maxPointsPerCurve);
        const std::size_t vertices=std::size_t(points)*options.tubeSides+2,indices=std::size_t(points)*options.tubeSides*6;
        require(vertices<=options.maxVertices-vertexCount&&indices<=options.maxIndices-indexCount,"Strand geometry budget exceeded");
        vertexCount+=vertices;indexCount+=indices;out->pointCount_+=points;
    }
    auto mesh=std::make_shared<Mesh>();mesh->vertices.reserve(vertexCount);mesh->indices.reserve(indexCount);
    auto m=material?std::make_shared<Material>(*material):std::make_shared<Material>();
    if(!material){m->name="Strand hair";m->baseColor={.035f,.02f,.012f};m->roughness=.6f;m->advanced.specular=.3f;m->advanced.anisotropy=.7f;}
    m->validate();mesh->materials={m};
    for(auto index:out->selected_){
        auto samples=sample(*out->asset_,index,options.maxPointsPerCurve);const auto n=samples.points.size();
        const auto first=std::uint32_t(mesh->vertices.size());
        std::vector<Vec3> tangents(n);float largestRadius=0;
        const auto& sourceCurve=out->asset_->curves()[index];
        for(std::size_t p=sourceCurve.firstPoint;p<std::size_t(sourceCurve.firstPoint)+sourceCurve.pointCount;++p)
            largestRadius=std::max(largestRadius,out->asset_->points()[p].radius);
        for(std::size_t i=0;i<n;++i){
            const auto before=unit(samples.points[i?i:1].position-samples.points[i?i-1:0].position);
            const auto after=unit(samples.points[i+1<n?i+1:i].position-samples.points[i+1<n?i:i-1].position);
            const auto average=before+after;tangents[i]=dot(average,average)>1e-12f?unit(average):after;
        }
        Vec3 radial=perpendicular(tangents.front()),firstRadial=radial;
        const float seed=float(double(out->asset_->curves()[index].seed)/4294967296.0);
        for(std::size_t i=0;i<n;++i){
            const auto t=tangents[i];
            const auto transported=radial-t*dot(radial,t);
            radial=dot(transported,transported)>1e-12f?unit(transported):perpendicular(t);
            const auto bitangent=cross(t,radial);
            // Keep zero-radius source tips numerically nondegenerate. The floor
            // is submicron for ordinary hair and does not depend on the camera.
            const float radius=std::max(samples.points[i].radius,largestRadius*.001f)*options.radiusScale;
            require(radius>0&&std::isfinite(radius),"Resampling produced a radiusless strand");
            for(std::uint32_t side=0;side<options.tubeSides;++side){
                const float angle=2*pi*float(side)/float(options.tubeSides);const auto normal=radial*std::cos(angle)+bitangent*std::sin(angle);
                mesh->vertices.push_back({samples.points[i].position+normal*radius,normal,{samples.arc[i],seed},{t.x,t.y,t.z,1}});
            }
        }
        const auto rootCenter=std::uint32_t(mesh->vertices.size()),tipCenter=rootCenter+1;
        const auto rootT=tangents.front(),tipT=tangents.back();
        mesh->vertices.push_back({samples.points.front().position,rootT*-1,{0,seed},{firstRadial.x,firstRadial.y,firstRadial.z,1}});
        mesh->vertices.push_back({samples.points.back().position,tipT,{1,seed},{radial.x,radial.y,radial.z,1}});
        for(std::size_t ring=0;ring+1<n;++ring)for(std::uint32_t side=0;side<options.tubeSides;++side){
            const auto a=first+std::uint32_t(ring)*options.tubeSides+side,b=first+std::uint32_t(ring)*options.tubeSides+(side+1)%options.tubeSides,c=a+options.tubeSides,d=b+options.tubeSides;
            mesh->indices.insert(mesh->indices.end(),{a,b,c,b,d,c});
        }
        for(std::uint32_t side=0;side<options.tubeSides;++side){
            auto next=(side+1)%options.tubeSides;mesh->indices.insert(mesh->indices.end(),{rootCenter,first+next,first+side});
            const auto last=first+std::uint32_t(n-1)*options.tubeSides;mesh->indices.insert(mesh->indices.end(),{tipCenter,last+side,last+next});
        }
        out->ranges_.push_back({first,std::uint32_t(mesh->vertices.size())-first});
    }
    require(mesh->vertices.size()==vertexCount&&mesh->indices.size()==indexCount,"Internal strand geometry count mismatch");
    mesh->parts={{0,std::uint32_t(mesh->indices.size()),0}};out->mesh_=std::move(mesh);return out;
}

std::shared_ptr<const HairStrandBinding> HairStrandBinding::create(std::shared_ptr<const HairStrandGeometry> geometry,
    const Mesh& neutral,std::span<const HairStrandRootBinding> roots,const HairStrandBindingLimits& limits){
    require(geometry&&roots.size()==geometry->curveCount(),"Strand roots must cover selected curves");
    require(limits.maxSurfaceVertices>0&&limits.maxSurfaceVertices<=4194304&&limits.maxSurfaceIndices>0&&limits.maxSurfaceIndices<=12582912&&
        std::isfinite(limits.maxRootDistance)&&limits.maxRootDistance>0&&limits.maxRootDistance<=10&&
        std::isfinite(limits.maxStrandOffset)&&limits.maxStrandOffset>0&&limits.maxStrandOffset<=100,"Invalid strand binding limits");
    require(neutral.vertices.size()<=limits.maxSurfaceVertices&&neutral.indices.size()<=limits.maxSurfaceIndices,"Strand attachment surface budget exceeded");
    surfaceValid(neutral.vertices,neutral.indices);
    auto out=std::shared_ptr<HairStrandBinding>(new HairStrandBinding);out->geometry_=std::move(geometry);out->surfaceIndices_=neutral.indices;out->surfaceVertexCount_=neutral.vertices.size();
    out->roots_.assign(roots.begin(),roots.end());out->restFrames_.reserve(roots.size());
    for(std::size_t i=0;i<roots.size();++i){auto& root=out->roots_[i];
        const auto b=root.barycentric;require(finite(b)&&b.x>=0&&b.y>=0&&b.z>=0&&std::abs(b.x+b.y+b.z-1)<=1e-5f,"Invalid strand root barycentric coordinates");
        root.barycentric=b*(1/(b.x+b.y+b.z));const auto f=rootFrame(neutral.vertices,neutral.indices,root);
        out->restFrames_.push_back({f.origin,f.x,f.y,f.z});
        const auto& source=*out->geometry_->asset();const auto& curve=source.curves()[out->geometry_->selectedCurveIndices()[i]];
        const auto distance=source.points()[curve.firstPoint].position-f.origin;
        require(dot(distance,distance)<=limits.maxRootDistance*limits.maxRootDistance,"Strand root exceeds attachment distance");
        const auto range=out->geometry_->vertexRanges()[i];
        for(std::size_t v=range.firstVertex;v<std::size_t(range.firstVertex)+range.vertexCount;++v){
            const auto& p=out->mesh()->vertices[v];const auto offset=p.position-f.origin;
            require(dot(offset,offset)<=limits.maxStrandOffset*limits.maxStrandOffset,"Strand extent exceeds attachment budget");
        }
    }
    return out;
}
std::shared_ptr<const MorphPose> HairStrandBinding::deform(std::span<const Vertex> vertices,
    std::span<const std::uint32_t> indices,std::uint64_t revision) const{
    require(revision!=0,"Strand pose revision must be nonzero");
    require(vertices.size()==surfaceVertexCount_&&indices.size()==surfaceIndices_.size()&&std::equal(indices.begin(),indices.end(),surfaceIndices_.begin()),"Strand attachment topology changed; rebind required");
    surfaceValid(vertices,indices);
    // Validate all root frames before allocating/publishing the candidate pose.
    std::vector<Frame> frames;frames.reserve(roots_.size());for(const auto& root:roots_)frames.push_back(rootFrame(vertices,indices,root));
    auto out=std::make_shared<MorphPose>();out->vertices=mesh()->vertices;out->revision=revision;
    for(std::size_t i=0;i<frames.size();++i){const auto& f=frames[i];const auto& rest=restFrames_[i];const auto range=geometry_->vertexRanges()[i];
        // Compose rest-to-current orientation once per curve. Keeping only a
        // rest frame avoids a duplicate position/normal/tangent array per vertex.
        const auto x=f.world({rest.x.x,rest.y.x,rest.z.x}),y=f.world({rest.x.y,rest.y.y,rest.z.y}),z=f.world({rest.x.z,rest.y.z,rest.z.z});
        auto rotate=[&](Vec3 p){return x*p.x+y*p.y+z*p.z;};
        for(std::size_t v=range.firstVertex;v<std::size_t(range.firstVertex)+range.vertexCount;++v){
            auto& vertex=out->vertices[v];vertex.position=f.origin+rotate(vertex.position-rest.origin);vertex.normal=rotate(vertex.normal);const auto t=rotate({vertex.tangent[0],vertex.tangent[1],vertex.tangent[2]});
            vertex.tangent[0]=t.x;vertex.tangent[1]=t.y;vertex.tangent[2]=t.z;
            require(bounded(vertex.position)&&finite(vertex.normal)&&finite(t),"Invalid deformed strand vertex");
        }
    }
    return out;
}
} // namespace engine
