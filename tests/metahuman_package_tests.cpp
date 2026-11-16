#include "engine/metahuman.hpp"
#include "metahuman_dna_fixture.hpp"
#include <bit>
#include <iostream>
#include <limits>
#include <sstream>

using namespace engine;
namespace {
using Bytes=std::vector<std::byte>;
void check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
template<class F>void rejects(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}check(rejected,"Expected package rejection");}
void append(Bytes& out,std::span<const std::byte> b){out.insert(out.end(),b.begin(),b.end());}
void text(Bytes& out,std::string_view s){append(out,{reinterpret_cast<const std::byte*>(s.data()),s.size()});}
void u32(Bytes& out,std::uint32_t v){for(unsigned i=0;i<4;++i)out.push_back(std::byte((v>>(i*8))&255));}
void f32(Bytes& out,float v){u32(out,std::bit_cast<std::uint32_t>(v));}
using Members=std::vector<std::pair<std::string,Bytes>>;
Bytes package(std::string_view manifest,const Members& members){Bytes out;text(out,"WEMH0001");u32(out,std::uint32_t(manifest.size()));u32(out,std::uint32_t(members.size()));text(out,manifest);for(const auto& [name,data]:members){u32(out,std::uint32_t(name.size()));u32(out,std::uint32_t(data.size()));text(out,name);append(out,data);}return out;}
std::string manifest(std::string_view extra={}){return "{\"version\":1,\"name\":\"Synthetic validation rig\",\"dna\":\"head.dna\",\"controls\":[{\"source\":\"JawOpen\",\"target\":\"jawOpen\"}]"+std::string(extra)+"}";}
void replace(std::string& text,std::string_view before,std::string_view after){auto p=text.find(before);check(p!=std::string::npos,"Test replacement exists");text.replace(p,before.size(),after);}
struct Cards {Bytes glb,bindings;};
Cards makeCards(const Mesh& surface){
    std::size_t first=0;Vec3 normal;
    for(;first<surface.indices.size();first+=3){const auto a=surface.vertices[surface.indices[first]].position,b=surface.vertices[surface.indices[first+1]].position,c=surface.vertices[surface.indices[first+2]].position;normal=normalized(cross(b-a,c-a));if(dot(normal,normal)>.9f)break;}
    check(first<surface.indices.size(),"Fixture has nondegenerate surface triangle");
    Bytes binary;for(unsigned i=0;i<3;++i){auto p=surface.vertices[surface.indices[first+i]].position+normal*.001f;f32(binary,p.x);f32(binary,p.y);f32(binary,p.z);}
    for(unsigned i=0;i<3;++i){f32(binary,normal.x);f32(binary,normal.y);f32(binary,normal.z);}
    for(unsigned i=0;i<3;++i){f32(binary,i==1?1.f:0.f);f32(binary,i==2?1.f:0.f);}
    for(unsigned i=0;i<3;++i)u32(binary,i);
    std::string json=R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],"buffers":[{"byteLength":108}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":36},{"buffer":0,"byteOffset":72,"byteLength":24},{"buffer":0,"byteOffset":96,"byteLength":12}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":2,"componentType":5126,"count":3,"type":"VEC2"},{"bufferView":3,"componentType":5125,"count":3,"type":"SCALAR"}],"materials":[{"name":"Hair","alphaMode":"MASK","doubleSided":true,"pbrMetallicRoughness":{"baseColorFactor":[0.08,0.03,0.01,1],"roughnessFactor":0.7,"metallicFactor":0}}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3,"material":0}]}]})";
    while(json.size()%4)json+=' ';
    Cards out;u32(out.glb,0x46546c67);u32(out.glb,2);u32(out.glb,std::uint32_t(28+json.size()+binary.size()));u32(out.glb,std::uint32_t(json.size()));u32(out.glb,0x4e4f534a);text(out.glb,json);u32(out.glb,std::uint32_t(binary.size()));u32(out.glb,0x004e4942);append(out.glb,binary);
    text(out.bindings,"WEHB0001");u32(out.bindings,3);for(unsigned i=0;i<3;++i){u32(out.bindings,std::uint32_t(first/3));f32(out.bindings,i==0?1.f:0.f);f32(out.bindings,i==1?1.f:0.f);f32(out.bindings,i==2?1.f:0.f);}return out;
}
void envelope(const Bytes& dna){
    const auto valid=package(manifest(),{{"head.dna",dna}});
    for(std::size_t n=0;n<16;++n)rejects([&]{MetaHumanHeadAsset::load(std::span(valid).first(n));});
    auto corrupt=valid;corrupt[7]=std::byte('2');rejects([&]{MetaHumanHeadAsset::load(corrupt);});
    corrupt=valid;corrupt.pop_back();rejects([&]{MetaHumanHeadAsset::load(corrupt);});
    corrupt=valid;corrupt.push_back(std::byte(0));rejects([&]{MetaHumanHeadAsset::load(corrupt);});
    corrupt=valid;for(unsigned i=8;i<12;++i)corrupt[i]=std::byte(255);rejects([&]{MetaHumanHeadAsset::load(corrupt);});
    rejects([&]{MetaHumanHeadAsset::load(package(manifest(),{{"head.dna",dna},{"head.dna",dna}}));});
    rejects([&]{MetaHumanHeadAsset::load(package(manifest(),{{"../head.dna",dna}}));});
    rejects([&]{MetaHumanHeadAsset::load(package(manifest(),{{"other.dna",dna}}));});
    rejects([&]{MetaHumanHeadAsset::load(package(manifest(),{{"head.dna",dna},{"unused.bin",Bytes{std::byte(1)}}}));});
    rejects([&]{MetaHumanHeadAsset::load(package(manifest(",\"unexpected\":true"),{{"head.dna",dna}}));});
    rejects([&]{MetaHumanHeadAsset::load(package(manifest(",\"lod\":99"),{{"head.dna",dna}}));});
    auto duplicate=manifest();replace(duplicate,"\"version\":1","\"version\":1,\"version\":1");rejects([&]{MetaHumanHeadAsset::load(package(duplicate,{{"head.dna",dna}}));});
    auto badControl=manifest();replace(badControl,"\"target\":\"jawOpen\"","\"target\":\"missing\"");rejects([&]{MetaHumanHeadAsset::load(package(badControl,{{"head.dna",dna}}));});
    auto invalidDna=dna;invalidDna.resize(12);rejects([&]{MetaHumanHeadAsset::load(package(manifest(),{{"head.dna",invalidDna}}));});
}
void runtimeAndHair(const Bytes& dna){
    const auto source=MetaHumanDnaAsset::load(dna);check(!source->meshes().empty(),"Fixture mesh");const auto& mesh=source->meshes()[0];
    const auto cards=makeCards(*mesh.mesh);
    const auto manifestText=manifest(",\"materials\":[{\"mesh\":\""+mesh.name+"\",\"roughness\":0.8,\"subsurface\":0.2}],\"hair\":[{\"name\":\"Fixture hair\",\"surface\":\""+mesh.name+"\",\"glb\":\"hair.glb\",\"bindings\":\"hair.bind\"}]");
    Members members{{"head.dna",dna},{"hair.glb",cards.glb},{"hair.bind",cards.bindings}};
    auto asset=MetaHumanHeadAsset::load(package(manifestText,members));check(asset->hair.size()==1,"Imported hair card part");
    check(asset->hair[0].binding->mesh()->materials[0]->alphaMode==AlphaMode::Mask,"Hair mask material retained");
    auto instance=std::make_shared<MetaHumanHeadInstance>(asset);auto initial=instance->frame();check(initial&&initial->meshes.size()==asset->meshes.size()+1,"Complete DNA plus hair frame published");
    MetaHumanMeshComponent component("Hair",instance,asset->meshes.size());check(component.morphPose()==initial->meshes.back(),"Component uses ordinary dynamic vertex path");
    const std::array<FacialChannelValue,1> open{{{"jawOpen",.7f}}};instance->evaluate(open);check(instance->frame()!=initial&&instance->frame()->revision>initial->revision,"Canonical speech mapping evaluates new frame");
    auto good=instance->frame();const std::array<FacialChannelValue,2> duplicates{{{"jawOpen",.2f},{"JawOpen",.4f}}};rejects([&]{instance->evaluate(duplicates);});
    const std::array<FacialChannelValue,1> bad{{{"JawOpen",std::numeric_limits<float>::quiet_NaN()}}};rejects([&]{instance->evaluate(bad);});check(instance->frame()==good,"Invalid input preserves entire visible head and hair frame");
    instance.reset();check(component.morphPose()==good->meshes.back(),"Scene component retains runtime lifetime");
    auto originalMesh=component.mesh;component.mesh=std::make_shared<Mesh>();check(!component.morphPose(),"External mesh replacement cannot reuse incompatible MetaHuman vertex streams");component.mesh=originalMesh;
    auto malformed=members;malformed[2].second[12]=std::byte(255);malformed[2].second[13]=std::byte(255);rejects([&]{MetaHumanHeadAsset::load(package(manifestText,malformed));});
    malformed=members;malformed[2].second.push_back(std::byte(0));rejects([&]{MetaHumanHeadAsset::load(package(manifestText,malformed));});
    auto badSurface=manifestText;replace(badSurface,"\"surface\":\""+mesh.name+"\"","\"surface\":\"missing\"");rejects([&]{MetaHumanHeadAsset::load(package(badSurface,members));});
    auto badGaze=manifestText;badGaze.pop_back();badGaze+=",\"gaze\":{\"leftEye\":[0,0,0],\"rightEye\":[0,0,0],\"forward\":[0,0,0]}}";rejects([&]{MetaHumanHeadAsset::load(package(badGaze,members));});
}
void portraitMaterials(const Bytes& dna){
    const auto source=MetaHumanDnaAsset::load(dna);const auto name=source->meshes()[0].name;
    auto load=[&](std::string_view fields){return MetaHumanHeadAsset::load(package(manifest(",\"materials\":[{\"mesh\":\""+name+"\","+std::string(fields)+"}]"),{{"head.dna",dna}}));};
    auto asset=load(R"("normalScale":1.05,"occlusionStrength":0.65,"specular":0.399,"clearcoat":1,"clearcoatRoughness":0.08,"subsurfaceColor":[1,0.45,0.3],"alphaCutoff":0.18)");
    const auto& m=*asset->meshes[0].mesh->materials[0];
    check(m.advanced.clearcoat==1&&std::abs(m.advanced.clearcoatRoughness-.08f)<1e-6f&&std::abs(m.normalScale-1.05f)<1e-6f,"Portrait factors survive package loading");
    check(m.advanced.subsurfaceColor.y==.45f&&m.occlusionStrength==.65f&&m.alphaCutoff==.18f,"Subsurface color, cavity and coverage factors retained");
    for(auto bad:{R"("specular":1.1)",R"("clearcoatRoughness":-0.1)",R"("normalScale":17)",R"("occlusionStrength":2)",R"("subsurfaceColor":[1,-0.1,0])",R"("alphaCutoff":2)",R"("occlusionTexture":"missing.png")"})rejects([&]{load(bad);});
}
void strandPackages(const Bytes& dna){
    auto source=MetaHumanDnaAsset::load(dna);const auto& surface=*source->meshes()[0].mesh;
    std::size_t tri=0;Vec3 root{},normal{};
    for(;tri<surface.indices.size()/3;++tri){const auto a=surface.vertices[surface.indices[tri*3]].position,b=surface.vertices[surface.indices[tri*3+1]].position,c=surface.vertices[surface.indices[tri*3+2]].position;normal=normalized(cross(b-a,c-a));if(dot(normal,normal)>.9f){root=(a+b+c)*(1.f/3);break;}}
    check(tri<surface.indices.size()/3,"Strand fixture attachment triangle");
    Bytes curves;text(curves,"WEHS0001");u32(curves,2);u32(curves,6);
    for(unsigned i=0;i<2;++i){u32(curves,i*3);u32(curves,3);f32(curves,.5f);f32(curves,.5f);u32(curves,i);}
    for(unsigned i=0;i<2;++i)for(unsigned j=0;j<3;++j){const auto p=root+normal*(.001f+j*.01f);f32(curves,p.x);f32(curves,p.y);f32(curves,p.z);f32(curves,.0001f*(3-j));}
    Bytes bindings;text(bindings,"WESB0001");u32(bindings,2);for(unsigned i=0;i<2;++i){u32(bindings,std::uint32_t(tri));f32(bindings,1.f/3);f32(bindings,1.f/3);f32(bindings,1.f/3);}
    const auto description=manifest(",\"strands\":[{\"name\":\"Source strands\",\"surface\":\""+source->meshes()[0].name+"\",\"curves\":\"hair.wehs\",\"bindings\":\"hair.wesb\",\"maxStrands\":1,\"tubeSides\":3,\"roughness\":0.65}]");
    Members members{{"head.dna",dna},{"hair.wehs",curves},{"hair.wesb",bindings}};
    auto asset=MetaHumanHeadAsset::load(package(description,members));check(asset->strands.size()==1&&asset->hair.empty(),"Actual strands loaded without card substitution");
    check(asset->strands[0].binding->geometry()->curveCount()==1,"Density chooses matching subset of full-source roots");
    auto runtime=std::make_shared<MetaHumanHeadInstance>(asset);auto frame=runtime->frame();
    check(frame->meshes.size()==asset->meshes.size()+1,"Strands publish in complete head frame");
    MetaHumanMeshComponent component("Strands",runtime,asset->meshes.size());check(component.morphPose()==frame->meshes.back(),"Strand component retains ordinary pose resource");
    runtime->evaluate({});check(runtime->frame()==frame,"Identical validated controls reuse the completed pose");
    auto bad=members;bad[2].second[8]=std::byte(1);rejects([&]{MetaHumanHeadAsset::load(package(description,bad));});
    bad=members;bad[2].second[12]=std::byte(255);bad[2].second[13]=std::byte(255);rejects([&]{MetaHumanHeadAsset::load(package(description,bad));});
    bad=members;bad[1].second[0]=std::byte('X');rejects([&]{MetaHumanHeadAsset::load(package(description,bad));});
    auto invalid=description;replace(invalid,"\"tubeSides\":3","\"tubeSides\":2");rejects([&]{MetaHumanHeadAsset::load(package(invalid,members));});
    invalid=description;replace(invalid,"\"maxStrands\":1","\"maxStrands\":0");rejects([&]{MetaHumanHeadAsset::load(package(invalid,members));});
    auto dynamicDescription=description;replace(dynamicDescription,"\"roughness\":0.65","\"roughness\":0.65,\"shading\":\"hair\",\"physics\":{\"wind\":[1,0,0],\"maxDisplacement\":0.01}");
    auto dynamicAsset=MetaHumanHeadAsset::load(package(dynamicDescription,members));
    check(dynamicAsset->strands[0].binding->mesh()->materials[0]->shader==MaterialShader::Hair,"Dedicated fiber material survives package loading");
    auto moving=std::make_shared<MetaHumanHeadInstance>(dynamicAsset);auto original=moving->frame();
    for(int i=0;i<8;++i)moving->evaluate({},1./120);
    check(moving->frame()!=original&&moving->hairDiagnostics().simulatedSteps>0,"Physics advances with unchanged facial controls");
    check(moving->frame()->meshes[0]==original->meshes[0],"Physics does not reevaluate the unchanged DNA face");
    auto before=moving->frame();rejects([&]{moving->evaluate({},-1);});check(moving->frame()==before,"Invalid delta preserves whole published frame");
    moving->setHairPhysicsEnabled(false);moving->evaluate({});before=moving->frame();moving->evaluate({},.02);check(moving->frame()==before,"Disabled physics keeps cached frame");
    invalid=dynamicDescription;replace(invalid,"\"hair\",\"physics\"","\"unknown\",\"physics\"");rejects([&]{MetaHumanHeadAsset::load(package(invalid,members));});
    invalid=dynamicDescription;replace(invalid,"\"maxDisplacement\":0.01","\"maxDisplacement\":-1");rejects([&]{MetaHumanHeadAsset::load(package(invalid,members));});
}
}
int main(){try{const auto dna=makeMetaHumanDnaFixture();envelope(dna);runtimeAndHair(dna);portraitMaterials(dna);strandPackages(dna);std::cout<<"metahuman_package tests passed\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
