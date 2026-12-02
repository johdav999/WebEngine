#include "metahuman_dna_fixture.hpp"
#include "engine/metahuman_dna.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
int main(int argc,char** argv){try{
    if(argc!=2)throw std::invalid_argument("Usage: metahuman_fixture output.dna");
    auto bytes=makeMetaHumanDnaFixture();auto asset=engine::MetaHumanDnaAsset::load(bytes);
    auto path=std::filesystem::path(argv[1]);if(!path.parent_path().empty())std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path,std::ios::binary);output.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());if(!output)throw std::runtime_error("DNA write failed");
    path.replace_extension(".surface.json");std::ofstream surface(path);auto& mesh=*asset->meshes()[0].mesh;
    surface<<"{\"mesh\":\"head\",\"positions\":[";for(std::size_t i=0;i<mesh.vertices.size();++i){if(i)surface<<',';auto p=mesh.vertices[i].position;surface<<'['<<p.x<<','<<p.y<<','<<p.z<<']';}
    surface<<"],\"indices\":[";for(std::size_t i=0;i<mesh.indices.size();++i){if(i)surface<<',';surface<<mesh.indices[i];}surface<<"],\"rawControls\":[";
    for(std::size_t i=0;i<asset->rawControlNames().size();++i){if(i)surface<<',';surface<<'\"'<<asset->rawControlNames()[i]<<'\"';}surface<<"],\"meshNames\":[";
    for(std::size_t i=0;i<asset->meshes().size();++i){if(i)surface<<',';surface<<'\"'<<asset->meshes()[i].name<<'\"';}surface<<"]}";
    std::cout<<"Synthetic DNA fixture: "<<bytes.size()<<" bytes, "<<asset->meshes().size()<<" meshes\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
