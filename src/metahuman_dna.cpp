#include "engine/metahuman_dna.hpp"
#include <riglogic/RigLogic.h>
#include <dna/BinaryStreamReader.h>
#include <pma/MemoryResource.h>
#include <trio/streams/MemoryStream.h>
#include <status/Status.h>
#include <algorithm>
#include <functional>
#include <limits>
#include <new>
#include <unordered_map>
#include <unordered_set>

namespace engine {
namespace {
void require(bool ok,const char* message) { if(!ok) throw std::invalid_argument(message); }
bool finite(Vec3 p) { return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z); }
template<class T> struct EpicDelete { void operator()(T* p)const { if(p)T::destroy(p); } };
template<class T> using EpicPtr=std::unique_ptr<T,EpicDelete<T>>;
class Budget final:public pma::MemoryResource {
    std::size_t limit_,used_=0;
public:
    explicit Budget(std::size_t limit):limit_(limit){}
    void* allocate(std::size_t size,std::size_t alignment)override {
        if(size>limit_-used_)throw std::length_error("MetaHuman DNA allocation budget exceeded");
        alignment=std::max(alignment,alignof(std::max_align_t));
        auto* p=::operator new(std::max(size,std::size_t{1}),std::align_val_t(alignment));used_+=size;return p;
    }
    void deallocate(void* p,std::size_t size,std::size_t alignment)override {
        ::operator delete(p,std::align_val_t(std::max(alignment,alignof(std::max_align_t))));used_-=size;
    }
};
std::string text(dna::StringView s) {
    require(s.size()>0&&s.size()<=1024,"Invalid DNA name");
    std::string result(s.data(),s.size());
    require(result.find('\0')==std::string::npos,"Embedded zero in DNA name");return result;
}
Quaternion multiply(Quaternion a,Quaternion b) {
    return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
        a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};
}
struct Influence {std::uint16_t joint;float weight;};
struct Shape {std::uint16_t channel;std::vector<std::uint32_t> indices;std::vector<Vec3> deltas;};
struct Geometry {
    std::vector<Vec3> positions;
    std::vector<std::vector<Influence>> weights;
    std::vector<std::uint32_t> positionIndices,normalIndices;
    std::size_t normalCount=0;
    std::vector<Shape> shapes;
};
// Keeps the imported vertex topology stable, including normal and UV seams.
void updateSurface(std::vector<Vertex>& vertices,const Mesh& mesh,const Geometry& geometry) {
    std::vector<Vec3> normals(geometry.normalCount),tangents(vertices.size()),bitangents(vertices.size());
    for(std::size_t i=0;i<mesh.indices.size();i+=3) {
        auto a=mesh.indices[i],b=mesh.indices[i+1],c=mesh.indices[i+2];
        const auto& va=vertices[a];const auto& vb=vertices[b];const auto& vc=vertices[c];
        auto e1=vb.position-va.position,e2=vc.position-va.position,n=cross(e1,e2);
        for(auto index:{a,b,c})normals[geometry.normalIndices[index]]=normals[geometry.normalIndices[index]]+n;
        float u1=vb.uv.x-va.uv.x,v1=vb.uv.y-va.uv.y,u2=vc.uv.x-va.uv.x,v2=vc.uv.y-va.uv.y;
        float det=u1*v2-v1*u2;
        if(std::abs(det)>1e-12f)for(auto index:{a,b,c}) {
            tangents[index]=tangents[index]+(e1*v2-e2*v1)*(1/det);
            bitangents[index]=bitangents[index]+(e2*u1-e1*u2)*(1/det);
        }
    }
    for(std::size_t i=0;i<vertices.size();++i) {
        auto n=normalized(normals[geometry.normalIndices[i]]);
        if(dot(n,n)<.5f)n=mesh.vertices[i].normal;
        auto t=normalized(tangents[i]-n*dot(n,tangents[i]));
        if(dot(t,t)<.5f)t=normalized(cross(std::abs(n.y)<.9f?Vec3{0,1,0}:Vec3{1,0,0},n));
        vertices[i].normal=n;vertices[i].tangent={t.x,t.y,t.z,dot(cross(n,t),bitangents[i])<0?-1.f:1.f};
        require(finite(vertices[i].position)&&finite(n)&&finite(t),"Nonfinite DNA deformation");
    }
}
}
struct MetaHumanDnaAsset::Impl {
    Budget budget;
    EpicPtr<trio::MemoryStream> stream;
    EpicPtr<dna::BinaryStreamReader> reader;
    EpicPtr<rl4::RigLogic> rig;
    std::vector<MetaHumanDnaMesh> meshes;
    std::vector<Geometry> geometry;
    std::vector<std::string> controls,maps;
    std::unordered_map<std::string,std::size_t> controlIndices;
    std::vector<std::uint16_t> parents,order;
    std::vector<JointPose> neutral;
    std::vector<Mat4> inverseBinds;
    std::string name;
    std::uint16_t lod=0,generation=0,version=0;
    float unit=1;
    std::size_t instanceBudget=0;
    explicit Impl(std::size_t limit):budget(limit),instanceBudget(limit){}
};
MetaHumanDnaAsset::MetaHumanDnaAsset(std::unique_ptr<Impl> p):impl_(std::move(p)){}
MetaHumanDnaAsset::~MetaHumanDnaAsset()=default;
const std::vector<MetaHumanDnaMesh>& MetaHumanDnaAsset::meshes()const{return impl_->meshes;}
const std::vector<std::string>& MetaHumanDnaAsset::rawControlNames()const{return impl_->controls;}
const std::vector<std::string>& MetaHumanDnaAsset::animatedMapNames()const{return impl_->maps;}
const std::string& MetaHumanDnaAsset::name()const{return impl_->name;}
std::size_t MetaHumanDnaAsset::jointCount()const{return impl_->neutral.size();}
std::uint16_t MetaHumanDnaAsset::lod()const{return impl_->lod;}
std::uint16_t MetaHumanDnaAsset::formatGeneration()const{return impl_->generation;}
std::uint16_t MetaHumanDnaAsset::formatVersion()const{return impl_->version;}

std::shared_ptr<const MetaHumanDnaAsset> MetaHumanDnaAsset::load(std::span<const std::byte> bytes,const MetaHumanDnaOptions& o) {
    require(!bytes.empty()&&bytes.size()<=o.maxFileBytes&&o.maxFileBytes<=1024u*1024u*1024u,"DNA file budget exceeded");
    require(o.maxMemoryBytes>=1024&&o.maxMemoryBytes<=1536u*1024u*1024u&&o.maxWorkingBytes>0&&o.maxWorkingBytes<=512u*1024u*1024u&&o.maxVertices>0&&o.maxVertices<=2000000&&o.maxTriangles>0&&o.maxTriangles<=4000000,"Invalid DNA import budget");
    auto p=std::make_unique<Impl>(o.maxMemoryBytes);p->lod=o.lod;
    p->stream.reset(trio::MemoryStream::create(&p->budget));p->stream->open();
    require(p->stream->write(reinterpret_cast<const char*>(bytes.data()),bytes.size())==bytes.size(),"DNA memory stream write failed");p->stream->seek(0);
    // Validate source metadata before asking Epic's converter to operate on it.
    dna::Configuration descriptorConfig;descriptorConfig.layer=dna::DataLayer::Descriptor;
    descriptorConfig.unknownLayerPolicy=dna::UnknownLayerPolicy::Ignore;
    EpicPtr<dna::BinaryStreamReader> descriptor(dna::BinaryStreamReader::create(p->stream.get(),descriptorConfig,&p->budget));
    descriptor->read();require(sc::Status::isOk(),"Invalid DNA descriptor");
    require(descriptor->getFileFormatGeneration()==2&&descriptor->getFileFormatVersion()>=1&&descriptor->getFileFormatVersion()<=8,"Unsupported DNA format version (expected 2.1..2.8)");
    require(descriptor->getCoordinateSystem().valid<float>(),"Invalid DNA coordinate axes");
    require(descriptor->getTranslationUnit()==dna::TranslationUnit::cm||descriptor->getTranslationUnit()==dna::TranslationUnit::m,"Unsupported DNA translation units");
    require(descriptor->getRotationUnit()==dna::RotationUnit::degrees||descriptor->getRotationUnit()==dna::RotationUnit::radians,"Unsupported DNA rotation units");
    const auto sequence=descriptor->getRotationSequence();require(sequence>=dna::RotationSequence::xyz&&sequence<=dna::RotationSequence::zyx,"Invalid DNA rotation sequence");
    const auto sign=descriptor->getRotationSign();for(auto direction:{sign.x,sign.y,sign.z})require(direction==dna::RotationDirection::negative||direction==dna::RotationDirection::positive,"Invalid DNA rotation direction");
    require(descriptor->getFaceWindingOrder()==dna::FaceWindingOrder::ccw||descriptor->getFaceWindingOrder()==dna::FaceWindingOrder::cw,"Invalid DNA winding order");
    require(o.lod<descriptor->getLODCount()&&descriptor->getLODCount()<=16,"Invalid DNA LOD");
    descriptor.reset();p->stream->seek(0);
    dna::Configuration config;
    config.unknownLayerPolicy=dna::UnknownLayerPolicy::Ignore;
    config.coordinateSystemTransformPolicy=dna::CoordinateSystemTransformPolicy::Transform;
    config.coordinateSystem={dna::Direction::right,dna::Direction::up,dna::Direction::back};
    config.rotationSequence=dna::RotationSequence::xyz;
    config.faceWindingOrder=dna::FaceWindingOrder::ccw;
    p->reader.reset(dna::BinaryStreamReader::create(p->stream.get(),config,&p->budget));
    p->reader->read();require(sc::Status::isOk(),"Invalid or unsupported MetaHuman DNA");
    auto& r=*p->reader;
    require(o.lod<r.getLODCount()&&r.getLODCount()<=16,"Invalid DNA LOD");
    require(r.getJointCount()>0&&r.getJointCount()<=4096&&r.getRawControlCount()>0&&r.getRawControlCount()<=4096,"DNA rig capacity exceeded");
    require(r.getMeshCount()<=256&&r.getBlendShapeChannelCount()<=4096&&r.getAnimatedMapCount()<=4096,"DNA channel capacity exceeded");
    p->name=text(r.getName());p->generation=r.getFileFormatGeneration();p->version=r.getFileFormatVersion();
    require(p->generation==2&&p->version>=1&&p->version<=8,"Unsupported DNA format version (expected 2.1..2.8)");
    require(r.getTranslationUnit()==dna::TranslationUnit::cm||r.getTranslationUnit()==dna::TranslationUnit::m,"Unsupported DNA translation units");
    require(r.getRotationUnit()==dna::RotationUnit::degrees||r.getRotationUnit()==dna::RotationUnit::radians,"Unsupported DNA rotation units");
    p->unit=r.getTranslationUnit()==dna::TranslationUnit::cm?.01f:1.f;
    for(std::uint16_t i=0;i<r.getRawControlCount();++i){auto n=text(r.getRawControlName(i));require(p->controlIndices.emplace(n,i).second,"Duplicate DNA raw control");p->controls.push_back(std::move(n));}
    for(std::uint16_t i=0;i<r.getAnimatedMapCount();++i)p->maps.push_back(text(r.getAnimatedMapName(i)));
    p->parents.resize(r.getJointCount());
    std::vector<unsigned char> seen(r.getJointCount());
    std::function<void(std::uint16_t,std::size_t)> visit=[&](std::uint16_t joint,std::size_t depth){
        require(depth<256,"DNA joint hierarchy too deep");if(seen[joint]==2)return;
        require(!seen[joint],"DNA joint hierarchy cycle");seen[joint]=1;
        auto parent=r.getJointParentIndex(joint);require(parent<r.getJointCount(),"Invalid DNA joint parent");p->parents[joint]=parent;
        if(parent!=joint)visit(parent,depth+1);seen[joint]=2;p->order.push_back(joint);
    };
    for(std::uint16_t i=0;i<r.getJointCount();++i)visit(i,0);
    rl4::Configuration rc;rc.calculationType=rl4::CalculationType::Scalar;rc.floatingPointType=rl4::FloatingPointType::Float;
    rc.rotationType=rl4::RotationType::Quaternions;
    p->rig.reset(rl4::RigLogic::create(&r,rc,&p->budget));require(bool(p->rig),"DNA rig creation failed");
    auto neutral=p->rig->getNeutralJointValues();require(neutral.size()==std::size_t(r.getJointCount())*10,"Invalid DNA joint data");
    p->neutral.resize(r.getJointCount());p->inverseBinds.resize(r.getJointCount());std::vector<Mat4> globals(r.getJointCount());
    for(auto j:p->order){const auto k=std::size_t(j)*10;auto& q=p->neutral[j];
        q.translation={neutral[k]*p->unit,neutral[k+1]*p->unit,neutral[k+2]*p->unit};
        q.rotation={neutral[k+3],neutral[k+4],neutral[k+5],neutral[k+6]};q.scale={neutral[k+7],neutral[k+8],neutral[k+9]};
        require(finite(q.translation)&&finite(q.scale)&&std::isfinite(q.rotation.x)&&std::isfinite(q.rotation.y)&&std::isfinite(q.rotation.z)&&std::isfinite(q.rotation.w),"Nonfinite DNA joint");
        globals[j]=p->parents[j]==j?q.matrix():globals[p->parents[j]]*q.matrix();p->inverseBinds[j]=inverseAffine(globals[j]);
    }
    auto meshIndices=r.getMeshIndicesForLOD(o.lod);require(meshIndices.size()>0,"DNA LOD has no geometry");
    std::size_t vertexTotal=0,triangleTotal=0;std::unordered_set<std::uint16_t> meshSet;std::unordered_set<std::string> meshNames;
    for(auto mi:meshIndices){
        require(mi<r.getMeshCount()&&meshSet.insert(mi).second,"Invalid DNA mesh list");
        Geometry g;auto mesh=std::make_shared<Mesh>();auto count=r.getVertexPositionCount(mi),layoutCount=r.getVertexLayoutCount(mi);
        require(count>0&&count<=o.maxVertices&&layoutCount>0&&layoutCount<=o.maxVertices-vertexTotal,"DNA vertex budget exceeded");vertexTotal+=layoutCount;
        g.normalCount=r.getVertexNormalCount(mi);require(g.normalCount>0&&g.normalCount<=o.maxVertices,"Invalid DNA normal count");
        g.positions.reserve(count);g.weights.resize(count);
        require(r.getSkinWeightsCount(mi)==count,"Incomplete DNA skin weights");
        for(std::uint32_t v=0;v<count;++v){auto point=r.getVertexPosition(mi,v);Vec3 position{point.x*p->unit,point.y*p->unit,point.z*p->unit};require(finite(position),"Nonfinite DNA geometry");g.positions.push_back(position);
            auto weights=r.getSkinWeightsValues(mi,v);auto joints=r.getSkinWeightsJointIndices(mi,v);require(weights.size()==joints.size()&&weights.size()<=64,"Invalid DNA skin influences");
            double total=0;for(std::size_t k=0;k<weights.size();++k){require(joints[k]<r.getJointCount()&&std::isfinite(weights[k])&&weights[k]>=0,"Invalid DNA skin influence");total+=weights[k];}
            require(total>0&&std::isfinite(total),"DNA vertex has no skin weight");
            for(std::size_t k=0;k<weights.size();++k)g.weights[v].push_back({joints[k],float(weights[k]/total)});
        }
        for(std::uint32_t v=0;v<layoutCount;++v){auto l=r.getVertexLayout(mi,v);require(l.position<count&&l.normal<g.normalCount&&l.textureCoordinate<r.getVertexTextureCoordinateCount(mi),"Invalid DNA vertex layout");
            auto n=r.getVertexNormal(mi,l.normal);auto uv=r.getVertexTextureCoordinate(mi,l.textureCoordinate);Vec3 normal{n.x,n.y,n.z};
            require(finite(normal)&&std::isfinite(uv.u)&&std::isfinite(uv.v),"Nonfinite DNA vertex attribute");
            mesh->vertices.push_back({g.positions[l.position],normalized(normal),{uv.u,1-uv.v}});g.positionIndices.push_back(l.position);g.normalIndices.push_back(l.normal);
        }
        require(r.getFaceCount(mi)<=o.maxTriangles,"DNA face budget exceeded");
        for(std::uint32_t f=0;f<r.getFaceCount(mi);++f){auto face=r.getFaceVertexLayoutIndices(mi,f);require(face.size()>=3&&face.size()<=4,"DNA importer supports triangle and quad faces");
            require(face.size()-2<=o.maxTriangles-triangleTotal,"DNA triangle budget exceeded");triangleTotal+=face.size()-2;
            for(auto index:face)require(index<layoutCount,"Invalid DNA face index");
            for(std::size_t k=1;k+1<face.size();++k)mesh->indices.insert(mesh->indices.end(),{face[0],face[k],face[k+1]});
        }
        std::size_t deltaTotal=0;
        for(std::uint16_t s=0;s<r.getBlendShapeTargetCount(mi);++s){Shape shape;shape.channel=r.getBlendShapeChannelIndex(mi,s);require(shape.channel<r.getBlendShapeChannelCount(),"Invalid DNA shape channel");
            auto indices=r.getBlendShapeTargetVertexIndices(mi,s);require(indices.size()==r.getBlendShapeTargetDeltaCount(mi,s)&&indices.size()<=count,"Invalid DNA shape deltas");
            deltaTotal+=indices.size();require(deltaTotal<=o.maxMemoryBytes/(sizeof(Vec3)+sizeof(std::uint32_t)),"DNA shape memory budget exceeded");
            for(std::uint32_t k=0;k<indices.size();++k){require(indices[k]<count,"Invalid DNA shape vertex");auto d=r.getBlendShapeTargetDelta(mi,s,k);Vec3 delta{d.x*p->unit,d.y*p->unit,d.z*p->unit};require(finite(delta),"Nonfinite DNA shape");shape.indices.push_back(indices[k]);shape.deltas.push_back(delta);}
            g.shapes.push_back(std::move(shape));
        }
        mesh->parts.push_back({0,static_cast<std::uint32_t>(mesh->indices.size()),0});updateSurface(mesh->vertices,*mesh,g);
        auto meshName=text(r.getMeshName(mi));require(meshNames.insert(meshName).second,"Duplicate DNA mesh name");
        p->meshes.push_back({std::move(meshName),std::move(mesh)});p->geometry.push_back(std::move(g));
    }
    std::size_t largestMeshScratch=0;
    for(std::size_t i=0;i<p->geometry.size();++i){const auto& g=p->geometry[i];
        largestMeshScratch=std::max(largestMeshScratch,(g.positions.size()+g.normalCount+2*p->meshes[i].mesh->vertices.size())*sizeof(Vec3));}
    const auto workingBytes=vertexTotal*sizeof(Vertex)+largestMeshScratch+p->neutral.size()*2*sizeof(Mat4)+p->controls.size()*(sizeof(float)+1)+p->maps.size()*sizeof(float);
    require(workingBytes<=o.maxWorkingBytes,"DNA evaluation working budget exceeded");
    return std::shared_ptr<const MetaHumanDnaAsset>(new MetaHumanDnaAsset(std::move(p)));
}
struct MetaHumanDnaInstance::Impl {
    std::shared_ptr<const MetaHumanDnaAsset> asset;
    Budget budget;
    EpicPtr<rl4::RigInstance> rig;
    MetaHumanDnaFrame frame;
    explicit Impl(std::shared_ptr<const MetaHumanDnaAsset> a):asset(std::move(a)),budget(asset->impl_->instanceBudget) {
        rig.reset(rl4::RigInstance::create(asset->impl_->rig.get(),&budget));rig->setLOD(asset->lod());
    }
};
MetaHumanDnaInstance::MetaHumanDnaInstance(std::shared_ptr<const MetaHumanDnaAsset> asset){require(bool(asset),"Null DNA asset");impl_=std::make_unique<Impl>(std::move(asset));evaluate({});}
MetaHumanDnaInstance::~MetaHumanDnaInstance()=default;
const MetaHumanDnaFrame& MetaHumanDnaInstance::frame()const{return impl_->frame;}
const MetaHumanDnaFrame& MetaHumanDnaInstance::evaluate(std::span<const FacialChannelValue> input){
    auto& p=*impl_;auto& a=*p.asset->impl_;require(input.size()<=a.controls.size(),"Too many DNA controls");
    require(p.frame.revision!=std::numeric_limits<std::uint64_t>::max(),"DNA frame revision exhausted");
    std::vector<float> values(a.controls.size());std::vector<bool> written(values.size());
    for(auto& channel:input){auto it=a.controlIndices.find(channel.channel);require(it!=a.controlIndices.end(),"Unknown DNA raw control");require(!written[it->second]&&std::isfinite(channel.value)&&channel.value>=-8&&channel.value<=8,"Invalid or duplicate DNA raw control");written[it->second]=true;values[it->second]=channel.value;}
    for(std::size_t i=0;i<values.size();++i)p.rig->setRawControl(static_cast<std::uint16_t>(i),values[i]);a.rig->calculate(p.rig.get());
    auto joints=p.rig->getJointOutputs();require(joints.size()==a.neutral.size()*10,"Invalid DNA joint output size");
    std::vector<Mat4> global(a.neutral.size()),skin(a.neutral.size());
    for(auto j:a.order){auto k=std::size_t(j)*10;JointPose pose=a.neutral[j];
        pose.translation=pose.translation+Vec3{joints[k],joints[k+1],joints[k+2]}*a.unit;
        pose.rotation=multiply(pose.rotation,{joints[k+3],joints[k+4],joints[k+5],joints[k+6]});
        pose.scale=pose.scale+Vec3{joints[k+7],joints[k+8],joints[k+9]};
        global[j]=a.parents[j]==j?pose.matrix():global[a.parents[j]]*pose.matrix();skin[j]=global[j]*a.inverseBinds[j];
        for(auto value:skin[j].m)require(std::isfinite(value),"Nonfinite DNA joint output");
    }
    MetaHumanDnaFrame next;next.revision=p.frame.revision+1;auto shapes=p.rig->getBlendShapeOutputs();
    for(std::size_t m=0;m<a.meshes.size();++m){auto& g=a.geometry[m];auto& base=*a.meshes[m].mesh;auto positions=g.positions;
        for(auto& shape:g.shapes){require(shape.channel<shapes.size(),"Invalid evaluated shape channel");float w=shapes[shape.channel];require(std::isfinite(w),"Nonfinite DNA shape output");if(w==0)continue;
            for(std::size_t i=0;i<shape.indices.size();++i)positions[shape.indices[i]]=positions[shape.indices[i]]+shape.deltas[i]*w;}
        for(std::size_t i=0;i<positions.size();++i){Vec3 transformed{};for(auto weight:g.weights[i])transformed=transformed+transformPoint(skin[weight.joint],positions[i])*weight.weight;positions[i]=transformed;}
        auto pose=std::make_shared<MorphPose>();pose->vertices=base.vertices;pose->revision=next.revision;
        for(std::size_t i=0;i<pose->vertices.size();++i)pose->vertices[i].position=positions[g.positionIndices[i]];
        updateSurface(pose->vertices,base,g);next.meshes.push_back(std::move(pose));
    }
    auto maps=p.rig->getAnimatedMapOutputs();for(auto value:maps){require(std::isfinite(value),"Nonfinite DNA animated map");next.animatedMaps.push_back(value);}
    p.frame=std::move(next);return p.frame;
}
} // namespace engine
