#include "engine/metahuman.hpp"
#include "engine/glb_importer.hpp"
#include "material_delivery.hpp"
#include <bit>
#include <set>

namespace engine {
namespace {
using Json=material_delivery::Json;
void need(bool ok,const char* message){if(!ok)throw std::invalid_argument(std::string("MetaHuman package: ")+message);}
struct Reader {
    std::span<const std::byte> bytes;std::size_t pos=0;
    std::span<const std::byte> take(std::size_t n){need(n<=bytes.size()-pos,"truncated package");auto out=bytes.subspan(pos,n);pos+=n;return out;}
    std::uint32_t u32(){auto b=take(4);return std::to_integer<unsigned>(b[0])|(std::to_integer<unsigned>(b[1])<<8)|(std::to_integer<unsigned>(b[2])<<16)|(std::to_integer<unsigned>(b[3])<<24);}
    float f32(){float f=std::bit_cast<float>(u32());need(std::isfinite(f),"nonfinite binding");return f;}
};
void keys(const Json& j,std::initializer_list<std::string_view> allowed){need(j.type==Json::Type::Object,"expected object");for(auto& [k,v]:j.object){(void)v;need(std::find(allowed.begin(),allowed.end(),k)!=allowed.end(),"unknown manifest field");}}
float number(const Json& j,float lo,float hi){double v=j.value();need(v>=lo&&v<=hi,"number outside limits");return float(v);}
std::size_t integer(const Json& j,std::size_t hi){double v=j.value();need(v>=0&&v<=double(hi)&&std::floor(v)==v,"invalid integer");return std::size_t(v);}
Vec3 vector(const Json& j){need(j.type==Json::Type::Array&&j.array.size()==3,"expected vector3");return {number(j.array[0],-10000,10000),number(j.array[1],-10000,10000),number(j.array[2],-10000,10000)};}
std::string parseName(const Json& j){auto s=j.text();need(!s.empty()&&s.size()<=256,"invalid name");return std::string(s);}
std::string canonical(std::string s){if(!s.empty()&&s[0]>='a'&&s[0]<='z')s[0]-='a'-'A';return s;}
const std::vector<Json>& array(const Json& j,std::size_t max){need(j.type==Json::Type::Array&&j.array.size()<=max,"invalid array");return j.array;}
}
std::shared_ptr<const MetaHumanHeadAsset> MetaHumanHeadAsset::load(std::span<const std::byte> bytes){
    need(bytes.size()>=16&&bytes.size()<=512u*1024u*1024u,"file size outside limits");Reader r{bytes};
    need(material_delivery::bytesText(r.take(8))=="WEMH0001","unsupported package version");
    const auto manifestSize=r.u32(),count=r.u32();need(manifestSize<=4*1024*1024&&count>0&&count<=128,"package budgets exceeded");
    const auto manifest=material_delivery::Parser(material_delivery::bytesText(r.take(manifestSize))).parse();
    keys(manifest,{"version","name","dna","lod","controls","materials","hair","strands","gaze"});need(manifest.at("version").value()==1,"unsupported manifest version");
    std::map<std::string,std::span<const std::byte>,std::less<>> files;std::size_t textureBytes=0;
    for(std::uint32_t i=0;i<count;++i){auto n=r.u32(),size=r.u32();need(n>0&&n<=256&&size>0,"invalid member");std::string path(material_delivery::bytesText(r.take(n)));need(path.find("..") == std::string::npos&&path.find_first_of("\\:") == std::string::npos&&path.front()!='/',"invalid member path");need(files.emplace(path,r.take(size)).second,"duplicate member");}
    need(r.pos==bytes.size(),"trailing bytes");std::set<std::string> used;std::size_t cardVertices=0;
    auto file=[&](const Json& j){auto p=parseName(j);auto i=files.find(p);need(i!=files.end(),"missing member");used.insert(p);return i->second;};
    auto result=std::make_shared<MetaHumanHeadAsset>();result->name=parseName(manifest.at("name"));
    MetaHumanDnaOptions options;if(auto* lod=manifest.find("lod"))options.lod=std::uint16_t(integer(*lod,7));
    result->dna=MetaHumanDnaAsset::load(file(manifest.at("dna")),options);result->meshes=result->dna->meshes();
    auto meshIndex=[&](std::string_view n){auto i=std::find_if(result->meshes.begin(),result->meshes.end(),[&](const auto& m){return m.name==n;});need(i!=result->meshes.end(),"unknown DNA mesh");return std::size_t(i-result->meshes.begin());};
    std::set<std::string> targets;
    for(const auto& c:array(manifest.at("controls"),2048)){keys(c,{"source","target","scale","offset"});MetaHumanControlBinding b{canonical(parseName(c.at("source"))),parseName(c.at("target"))};if(auto* v=c.find("scale"))b.scale=number(*v,-8,8);if(auto* v=c.find("offset"))b.offset=number(*v,-1,1);need(targets.insert(b.target).second,"duplicate control destination");const auto& raw=result->dna->rawControlNames();need(std::find(raw.begin(),raw.end(),b.target)!=raw.end(),"unknown DNA control");result->controls.push_back(std::move(b));}
    if(auto* materials=manifest.find("materials")){std::set<std::size_t> assigned;for(const auto& m:array(*materials,64)){
        keys(m,{"mesh","baseColor","roughness","subsurface","subsurfaceColor","baseColorTexture","normalTexture","metallicRoughnessTexture","occlusionTexture","occlusionStrength","normalScale","specular","clearcoat","clearcoatRoughness","opacity","alphaMode","alphaCutoff","doubleSided","anisotropy"});auto index=meshIndex(m.at("mesh").text());need(assigned.insert(index).second,"duplicate material assignment");auto material=std::make_shared<Material>();material->name=result->meshes[index].name;
        if(auto* v=m.find("baseColor")){material->baseColor=vector(*v);need(material->baseColor.x>=0&&material->baseColor.x<=1&&material->baseColor.y>=0&&material->baseColor.y<=1&&material->baseColor.z>=0&&material->baseColor.z<=1,"invalid base color");}
        if(auto* v=m.find("roughness"))material->roughness=number(*v,0,1);if(auto* v=m.find("subsurface"))material->advanced.subsurface=number(*v,0,1);if(auto* v=m.find("anisotropy"))material->advanced.anisotropy=number(*v,0,1);if(auto* v=m.find("opacity"))material->opacity=number(*v,0,1);
        if(auto* v=m.find("normalScale"))material->normalScale=number(*v,0,16);
        if(auto* v=m.find("occlusionStrength"))material->occlusionStrength=number(*v,0,1);
        if(auto* v=m.find("alphaCutoff"))material->alphaCutoff=number(*v,0,1);
        if(auto* v=m.find("specular"))material->advanced.specular=number(*v,0,1);
        if(auto* v=m.find("clearcoat"))material->advanced.clearcoat=number(*v,0,1);
        if(auto* v=m.find("clearcoatRoughness"))material->advanced.clearcoatRoughness=number(*v,0,1);
        if(auto* v=m.find("subsurfaceColor"))material->advanced.subsurfaceColor=vector(*v);
        if(auto* v=m.find("alphaMode")){auto t=v->text();need(t=="opaque"||t=="mask"||t=="blend","invalid alpha mode");material->alphaMode=t=="mask"?AlphaMode::Mask:t=="blend"?AlphaMode::Blend:AlphaMode::Opaque;}
        if(auto* v=m.find("doubleSided")){need(v->type==Json::Type::Boolean,"invalid doubleSided");material->doubleSided=v->boolean;}
        auto texture=[&](const char* field,std::shared_ptr<const Texture>& dest){if(auto* v=m.find(field)){dest=Texture::loadMemory(file(*v),parseName(*v));textureBytes+=dest->pixels.size();need(textureBytes<=256u*1024u*1024u,"decoded texture budget exceeded");}};
        texture("baseColorTexture",material->baseColorTexture);texture("normalTexture",material->normalTexture);texture("metallicRoughnessTexture",material->metallicRoughnessTexture);texture("occlusionTexture",material->occlusionTexture);material->validate();auto mesh=std::make_shared<Mesh>(*result->meshes[index].mesh);mesh->materials={material};mesh->parts={{0,std::uint32_t(mesh->indices.size()),0}};result->meshes[index].mesh=mesh;
    }}
    if(auto* hair=manifest.find("hair")){std::set<std::string> names;for(const auto& h:array(*hair,16)){
        keys(h,{"name","surface","glb","bindings"});MetaHumanHairPart part;part.name=parseName(h.at("name"));need(names.insert(part.name).second,"duplicate hair name");part.surface=meshIndex(h.at("surface").text());GlbImportOptions cardOptions;cardOptions.optimizeMeshes=false;cardOptions.maxVertices=262144-cardVertices;cardOptions.maxTextureBytes=256u*1024u*1024u-textureBytes;GlbImportMeasurements cardMeasurements;cardOptions.measurements=&cardMeasurements;auto cards=GlbImporter::loadMemory(file(h.at("glb")),cardOptions);cardVertices+=cards->vertices.size();textureBytes+=cardMeasurements.decodedTextureBytes;need(cardVertices<=262144&&textureBytes<=256u*1024u*1024u,"aggregate card resource budget exceeded");need(!cards->skeleton&&cards->morphTargets.empty(),"hair cards must be static in head-local meters");Reader roots{file(h.at("bindings"))};need(material_delivery::bytesText(roots.take(8))=="WEHB0001","invalid hair binding version");auto n=roots.u32();need(n==cards->vertices.size()&&n<=262144,"hair binding count mismatch");std::vector<HairCardVertexBinding> bindings;bindings.reserve(n);for(std::size_t i=0;i<n;++i)bindings.push_back({roots.u32(),{roots.f32(),roots.f32(),roots.f32()}});need(roots.pos==roots.bytes.size(),"trailing hair bindings");part.binding=HairCardBinding::create(cards,*result->meshes[part.surface].mesh,bindings);result->hair.push_back(std::move(part));
    }}
    if(auto* strands=manifest.find("strands")){
        std::set<std::string> names;std::size_t strandVertices=0,strandIndices=0,sourcePoints=0;
        for(const auto& h:array(*strands,16)){
            keys(h,{"name","surface","curves","bindings","density","maxStrands","maxPointsPerStrand","tubeSides","radiusScale","baseColor","roughness","specular","anisotropy","shading","physics"});
            MetaHumanStrandPart part;part.name=parseName(h.at("name"));need(names.insert(part.name).second,"duplicate strand part");part.surface=meshIndex(h.at("surface").text());
            HairStrandLimits limits;limits.maxPoints=8388608-sourcePoints;need(limits.maxPoints>0,"aggregate source strand budget exceeded");
            auto curves=HairStrandAsset::load(file(h.at("curves")),limits);sourcePoints+=curves->points().size();
            HairStrandGeometryOptions options;
            if(auto* v=h.find("density"))options.density=number(*v,.000001f,1);
            if(auto* v=h.find("maxStrands"))options.maxCurves=std::uint32_t(integer(*v,262144));
            if(auto* v=h.find("maxPointsPerStrand"))options.maxPointsPerCurve=std::uint32_t(integer(*v,256));
            if(auto* v=h.find("tubeSides"))options.tubeSides=std::uint32_t(integer(*v,6));
            if(auto* v=h.find("radiusScale"))options.radiusScale=number(*v,.01f,16);
            options.maxVertices=2000000-strandVertices;options.maxIndices=12000000-strandIndices;
            need(options.maxVertices>0&&options.maxIndices>0,"aggregate strand geometry budget exceeded");
            auto material=std::make_shared<Material>();material->name=part.name;material->baseColor={.025f,.014f,.008f};material->roughness=.65f;material->advanced.specular=.3f;material->advanced.anisotropy=.65f;
            if(auto* v=h.find("baseColor"))material->baseColor=vector(*v);
            if(auto* v=h.find("roughness"))material->roughness=number(*v,0,1);
            if(auto* v=h.find("specular"))material->advanced.specular=number(*v,0,1);
            if(auto* v=h.find("anisotropy"))material->advanced.anisotropy=number(*v,-1,1);
            if(auto* v=h.find("shading")){const auto name=v->text();need(name=="hair"||name=="pbr","unknown strand shading");material->shader=name=="hair"?MaterialShader::Hair:MaterialShader::Pbr;}
            material->validate();
            auto geometry=HairStrandGeometry::create(curves,options,material);
            strandVertices+=geometry->vertexCount();strandIndices+=geometry->mesh()->indices.size();
            Reader roots{file(h.at("bindings"))};need(material_delivery::bytesText(roots.take(8))=="WESB0001","invalid strand binding version");
            auto count=roots.u32();need(count==curves->curves().size(),"strand binding count mismatch");
            const auto& surface=*result->meshes[part.surface].mesh;
            std::vector<HairStrandRootBinding> allRoots;allRoots.reserve(count);
            for(std::size_t i=0;i<count;++i){HairStrandRootBinding root{roots.u32(),{roots.f32(),roots.f32(),roots.f32()}};
                need(root.triangle<surface.indices.size()/3&&root.barycentric.x>=0&&root.barycentric.y>=0&&root.barycentric.z>=0&&std::abs(root.barycentric.x+root.barycentric.y+root.barycentric.z-1)<.0001f,"invalid strand root");allRoots.push_back(root);}
            need(roots.pos==roots.bytes.size(),"trailing strand bindings");
            std::vector<HairStrandRootBinding> selected;selected.reserve(geometry->curveCount());for(auto i:geometry->selectedCurveIndices())selected.push_back(allRoots.at(i));
            part.binding=HairStrandBinding::create(geometry,surface,selected);
            if(auto* p=h.find("physics")){
                keys(*p,{"fixedStep","maxSubsteps","iterations","damping","shapeStiffness","maxDisplacement","gravity","wind","colliders"});
                HairStrandDynamicsOptions settings;
                if(auto* v=p->find("fixedStep")){settings.fixedStep=v->value();need(std::isfinite(settings.fixedStep)&&settings.fixedStep>=1.0/1000&&settings.fixedStep<=1.0/30,"invalid hair fixed step");}
                if(auto* v=p->find("maxSubsteps"))settings.maxSubsteps=std::uint32_t(integer(*v,16));
                if(auto* v=p->find("iterations"))settings.constraintIterations=std::uint32_t(integer(*v,16));
                if(auto* v=p->find("damping"))settings.damping=number(*v,0,100);
                if(auto* v=p->find("shapeStiffness"))settings.shapeStiffness=number(*v,0,120);
                if(auto* v=p->find("maxDisplacement"))settings.maxDisplacement=number(*v,.0001f,.25f);
                if(auto* v=p->find("gravity"))settings.gravity=vector(*v);
                if(auto* v=p->find("wind"))settings.windAcceleration=vector(*v);
                if(auto* c=p->find("colliders"))for(const auto& entry:array(*c,16)){
                    keys(entry,{"a","b","radius"});HairStrandCollider collider;collider.a=vector(entry.at("a"));collider.b=collider.a;
                    if(auto* v=entry.find("b"))collider.b=vector(*v);collider.radius=number(entry.at("radius"),.0001f,2);part.colliders.push_back(collider);
                }
                HairStrandDynamics validate(part.binding,settings);validate.setColliders(part.colliders);part.dynamics=settings;
            }
            result->strands.push_back(std::move(part));
        }
    }
    if(auto* g=manifest.find("gaze")){keys(*g,{"leftEye","rightEye","forward","right","up"});auto& s=result->performance.gaze;s.leftEye=vector(g->at("leftEye"));s.rightEye=vector(g->at("rightEye"));if(auto* v=g->find("forward"))s.forward=vector(*v);if(auto* v=g->find("right"))s.right=vector(*v);if(auto* v=g->find("up"))s.up=vector(*v);}
    FacialPerformance validate(result->performance);(void)validate;need(used.size()==files.size(),"unreferenced package members");
    if(!result->dna->animatedMapNames().empty())result->warnings.push_back("Animated wrinkle maps are evaluated but not applied to materials.");
    if(result->hair.empty()&&result->strands.empty())result->warnings.push_back("No hair supplied.");
    return result;
}
MetaHumanHeadInstance::MetaHumanHeadInstance(std::shared_ptr<const MetaHumanHeadAsset> a):asset_(std::move(a)),dna_(asset_?asset_->dna:nullptr){
    need(bool(asset_),"null head asset");for(const auto& part:asset_->strands){std::unique_ptr<HairStrandDynamics> instance;if(part.dynamics){instance=std::make_unique<HairStrandDynamics>(part.binding,*part.dynamics);instance->setColliders(part.colliders);}dynamics_.push_back(std::move(instance));}evaluate({});
}
void MetaHumanHeadInstance::setHairPhysicsEnabled(bool enabled){if(enabled==hairPhysicsEnabled_)return;hairPhysicsEnabled_=enabled;hairDirty_=true;for(auto& simulation:dynamics_)if(simulation)simulation->reset();}
void MetaHumanHeadInstance::setHairWind(Vec3 acceleration){
    need(std::isfinite(acceleration.x)&&std::isfinite(acceleration.y)&&std::isfinite(acceleration.z)&&dot(acceleration,acceleration)<=10000,"invalid hair wind");
    for(std::size_t i=0;i<dynamics_.size();++i)if(dynamics_[i])dynamics_[i]->setForces(asset_->strands[i].dynamics->gravity,acceleration);
    hairDirty_=true;
}
HairStrandDynamicsDiagnostics MetaHumanHeadInstance::hairDiagnostics() const{
    HairStrandDynamicsDiagnostics out;for(const auto& simulation:dynamics_)if(simulation){const auto& d=simulation->diagnostics();out.simulatedSteps+=d.simulatedSteps;out.droppedSeconds=std::max(out.droppedSeconds,d.droppedSeconds);out.maxDisplacement=std::max(out.maxDisplacement,d.maxDisplacement);out.sleeping=out.sleeping&&d.sleeping;}return out;
}
void MetaHumanHeadInstance::evaluate(std::span<const FacialChannelValue> controls,double dt){
    need(std::isfinite(dt)&&dt>=0&&dt<=1,"invalid hair delta");
    need(controls.size()<=2048,"too many input controls");std::map<std::string,float,std::less<>> input;
    for(const auto& c:controls){need(!c.channel.empty()&&std::isfinite(c.value)&&c.value>=0&&c.value<=1,"invalid input control");need(input.emplace(canonical(c.channel),c.value).second,"duplicate input control");}
    std::vector<FacialChannelValue> raw;raw.reserve(asset_->controls.size());for(const auto& b:asset_->controls){auto i=input.find(b.source);raw.push_back({b.target,std::clamp((i==input.end()?0:i->second)*b.scale+b.offset,0.f,1.f)});}
    // RigLogic and root attachment have no internal time. Reuse a completed pose
    // for identical controls, avoiding large strand deformation/uploads at rest.
    const bool same=frame_&&raw.size()==evaluatedControls_.size()&&std::equal(raw.begin(),raw.end(),evaluatedControls_.begin(),[](const auto& a,const auto& b){return a.channel==b.channel&&a.value==b.value;});
    const bool dynamic=hairPhysicsEnabled_&&std::any_of(dynamics_.begin(),dynamics_.end(),[](const auto& v){return bool(v);});
    if(same&&!hairDirty_&&(!dynamic||dt==0))return;
    const auto& dna=same?dna_.frame():dna_.evaluate(raw);auto next=std::make_shared<MetaHumanHeadFrame>();next->meshes=dna.meshes;next->revision=frame_?frame_->revision+1:1;
    need(next->revision!=0,"head revision overflow");
    for(std::size_t i=0;i<asset_->hair.size();++i){const auto& h=asset_->hair[i];next->meshes.push_back(same?frame_->meshes[asset_->meshes.size()+i]:h.binding->deform(dna.meshes.at(h.surface)->vertices,asset_->meshes[h.surface].mesh->indices,dna.revision));}
    for(std::size_t i=0;i<asset_->strands.size();++i){const auto& h=asset_->strands[i];const auto& vertices=dna.meshes.at(h.surface)->vertices;const auto& indices=asset_->meshes[h.surface].mesh->indices;
        if(hairPhysicsEnabled_&&dynamics_[i])next->meshes.push_back(dynamics_[i]->update(vertices,indices,dt,dna.revision));
        else next->meshes.push_back(same&&!hairDirty_?frame_->meshes[asset_->meshes.size()+asset_->hair.size()+i]:h.binding->deform(vertices,indices,dna.revision));
    }
    if(!frame_||frame_->meshes!=next->meshes)frame_=std::move(next);evaluatedControls_=std::move(raw);hairDirty_=false;
}
namespace {std::shared_ptr<const Mesh> partMesh(const std::shared_ptr<MetaHumanHeadInstance>& i,std::size_t part){need(bool(i),"null instance");const auto& a=*i->asset();if(part<a.meshes.size())return a.meshes[part].mesh;part-=a.meshes.size();if(part<a.hair.size())return a.hair[part].binding->mesh();part-=a.hair.size();need(part<a.strands.size(),"part out of range");return a.strands[part].binding->mesh();}}
MetaHumanMeshComponent::MetaHumanMeshComponent(std::string name,std::shared_ptr<MetaHumanHeadInstance> i,std::size_t part):MeshComponent(std::move(name),partMesh(i,part)),instance_(std::move(i)),part_(part){color={1,1,1};}
std::shared_ptr<const MorphPose> MetaHumanMeshComponent::morphPose() const {if(mesh!=partMesh(instance_,part_))return {};return instance_->frame()->meshes.at(part_);}
} // namespace engine
