#include "engine/metahuman.hpp"
#include <fstream>
#include <iostream>
#include <filesystem>
#include <chrono>
#include <iomanip>

namespace {
void quoted(std::ostream& out,std::string_view value){out<<'"';for(unsigned char c:value){if(c=='"'||c=='\\')out<<'\\'<<c;else if(c<32)out<<"\\u00"<<std::hex<<std::setw(2)<<std::setfill('0')<<int(c)<<std::dec;else out<<c;}out<<'"';}
void strings(std::ostream& out,const std::vector<std::string>& values){out<<'[';for(std::size_t i=0;i<values.size();++i){if(i)out<<',';quoted(out,values[i]);}out<<']';}
void surfaces(const engine::MetaHumanDnaAsset& dna,const std::filesystem::path& directory){
    std::filesystem::create_directories(directory);std::ofstream metadata(directory/"metadata.json");metadata<<"{\"name\":";quoted(metadata,dna.name());metadata<<",\"lod\":"<<dna.lod()<<",\"rawControls\":";strings(metadata,dna.rawControlNames());metadata<<",\"meshes\":[";
    for(std::size_t mi=0;mi<dna.meshes().size();++mi){const auto& part=dna.meshes()[mi];const auto& mesh=*part.mesh;auto filename=part.name;for(auto& c:filename)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'))c='_';filename=std::to_string(mi)+"_"+filename+".surface.json";
        engine::Vec3 lo=mesh.vertices[0].position,hi=lo;for(const auto& v:mesh.vertices){lo={std::min(lo.x,v.position.x),std::min(lo.y,v.position.y),std::min(lo.z,v.position.z)};hi={std::max(hi.x,v.position.x),std::max(hi.y,v.position.y),std::max(hi.z,v.position.z)};}
        if(mi)metadata<<',';metadata<<"{\"mesh\":";quoted(metadata,part.name);metadata<<",\"file\":";quoted(metadata,filename);metadata<<",\"center\":["<<(lo.x+hi.x)*.5f<<','<<(lo.y+hi.y)*.5f<<','<<(lo.z+hi.z)*.5f<<"],\"minimum\":["<<lo.x<<','<<lo.y<<','<<lo.z<<"],\"maximum\":["<<hi.x<<','<<hi.y<<','<<hi.z<<"]}";
        std::ofstream out(directory/filename);out<<std::setprecision(9)<<"{\"mesh\":";quoted(out,part.name);out<<",\"positions\":[";
        for(std::size_t i=0;i<mesh.vertices.size();++i){if(i)out<<',';auto p=mesh.vertices[i].position;out<<'['<<p.x<<','<<p.y<<','<<p.z<<']';}out<<"],\"normals\":[";
        for(std::size_t i=0;i<mesh.vertices.size();++i){if(i)out<<',';auto p=mesh.vertices[i].normal;out<<'['<<p.x<<','<<p.y<<','<<p.z<<']';}out<<"],\"uv\":[";
        for(std::size_t i=0;i<mesh.vertices.size();++i){if(i)out<<',';auto p=mesh.vertices[i].uv;out<<'['<<p.x<<','<<p.y<<']';}out<<"],\"indices\":[";
        for(std::size_t i=0;i<mesh.indices.size();++i){if(i)out<<',';out<<mesh.indices[i];}out<<"],\"rawControls\":";strings(out,dna.rawControlNames());out<<'}';if(!out)throw std::runtime_error("Surface export failed");
    }metadata<<"]}";if(!metadata)throw std::runtime_error("Metadata export failed");
}
}

int main(int argc,char** argv){try{
    if(argc<2){std::cout<<"metahuman_inspect head.dna [lod] [--surface directory] [--exercise] | character.wemh\n";return 1;}
    engine::MetaHumanDnaOptions options;std::filesystem::path surfaceDirectory;bool exercise=false;
    for(int i=2;i<argc;++i){std::string arg=argv[i];if(arg=="--surface"&&i+1<argc)surfaceDirectory=argv[++i];else if(arg=="--exercise")exercise=true;else{const auto n=std::stoi(arg);if(n<0||n>7)throw std::invalid_argument("LOD must be 0..7");options.lod=std::uint16_t(n);}}
    std::ifstream in(argv[1],std::ios::binary|std::ios::ate);if(!in||in.tellg()<0||in.tellg()>512ll*1024*1024)throw std::runtime_error("Cannot read bounded input");
    std::vector<std::byte> bytes(std::size_t(in.tellg()));in.seekg(0);if(!in.read(reinterpret_cast<char*>(bytes.data()),bytes.size()))throw std::runtime_error("Incomplete input");
    std::shared_ptr<const engine::MetaHumanDnaAsset> dna;
    if(std::string_view(argv[1]).ends_with(".wemh")){auto package=engine::MetaHumanHeadAsset::load(bytes);engine::MetaHumanHeadInstance instance(package);dna=package->dna;std::cout<<"Package: "<<package->name<<"\nHair parts: "<<package->hair.size()<<'\n';for(auto& warning:package->warnings)std::cout<<"Warning: "<<warning<<'\n';}
    else dna=engine::MetaHumanDnaAsset::load(bytes,options);
    std::cout<<"DNA: "<<dna->name()<<" format "<<dna->formatGeneration()<<'.'<<dna->formatVersion()<<" LOD "<<dna->lod()<<" joints "<<dna->jointCount()<<'\n';
    for(auto& m:dna->meshes())std::cout<<"Mesh: "<<m.name<<" vertices "<<m.mesh->vertices.size()<<" triangles "<<m.mesh->indices.size()/3<<'\n';
    for(auto& c:dna->rawControlNames())std::cout<<"Control: "<<c<<'\n';
    if(!surfaceDirectory.empty())surfaces(*dna,surfaceDirectory);
    if(exercise){engine::MetaHumanDnaInstance instance(dna);auto neutral=instance.frame();auto start=std::chrono::steady_clock::now();std::size_t count=0;float neutralMaximumError=0;
        for(std::size_t m=0;m<dna->meshes().size();++m)for(std::size_t v=0;v<dna->meshes()[m].mesh->vertices.size();++v){auto d=neutral.meshes[m]->vertices[v].position-dna->meshes()[m].mesh->vertices[v].position;neutralMaximumError=std::max(neutralMaximumError,std::sqrt(engine::dot(d,d)));}
        for(const auto& name:dna->rawControlNames()){const engine::FacialChannelValue value[]{ {name,1} };const auto& frame=instance.evaluate(value);++count;
            if(name=="CTRL_expressions.eyeLookLeftL"||name=="CTRL_expressions.eyeLookRightL"||name=="CTRL_expressions.eyeLookUpL")for(std::size_t m=0;m<dna->meshes().size();++m)if(dna->meshes()[m].name.starts_with("eyeLeft_")){
                const auto& vertices=neutral.meshes[m]->vertices;auto front=std::min_element(vertices.begin(),vertices.end(),[](const auto& a,const auto& b){return a.position.z<b.position.z;});auto index=std::size_t(front-vertices.begin());auto delta=frame.meshes[m]->vertices[index].position-front->position;
                std::cout<<"Eye front displacement "<<name<<": "<<delta.x<<", "<<delta.y<<", "<<delta.z<<" metres\n";
            }
        }instance.evaluate({});
        const auto milliseconds=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();std::cout<<"Exercised "<<count<<" raw controls and neutral successfully in "<<milliseconds<<" ms\n";
        std::cout<<"Neutral maximum error: "<<neutralMaximumError<<" metres\n";
        if(!surfaceDirectory.empty()){std::ofstream report(surfaceDirectory/"exercise.json");report<<"{\"passed\":true,\"controls\":"<<count<<",\"milliseconds\":"<<milliseconds<<",\"averageMilliseconds\":"<<milliseconds/(count+1)<<",\"neutralMaximumErrorMetres\":"<<neutralMaximumError<<"}\n";}
    }return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
