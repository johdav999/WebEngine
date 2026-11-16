#include "engine/metahuman_dna.hpp"
#include "engine/hair_cards.hpp"
#include "engine/glb_importer.hpp"
#include <bit>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
void require(bool ok,const char* message){if(!ok)throw std::invalid_argument(message);}
std::vector<std::byte> read(const std::filesystem::path& path,std::size_t limit){
    std::ifstream input(path,std::ios::binary|std::ios::ate);require(bool(input),"Cannot open input");
    auto size=input.tellg();require(size>0&&size<=std::streamoff(limit),"Input exceeds file budget");
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));input.seekg(0);require(bool(input.read(reinterpret_cast<char*>(bytes.data()),size)),"Incomplete input");return bytes;
}
class RootsParser {
    std::string_view source;std::size_t pos=0;
    void whitespace(){while(pos<source.size()&&(source[pos]==' '||source[pos]=='\t'||source[pos]=='\r'||source[pos]=='\n'))++pos;}
    bool take(char c){whitespace();if(pos<source.size()&&source[pos]==c){++pos;return true;}return false;}
    void expect(char c){require(take(c),"Malformed roots JSON; expected array of [x,y,z]");}
    bool digit()const{return pos<source.size()&&source[pos]>='0'&&source[pos]<='9';}
    float number(){
        whitespace();const auto start=pos;if(pos<source.size()&&source[pos]=='-')++pos;
        require(digit(),"Expected root coordinate");if(source[pos]=='0')++pos;else while(digit())++pos;
        if(pos<source.size()&&source[pos]=='.'){++pos;require(digit(),"Malformed decimal root coordinate");while(digit())++pos;}
        if(pos<source.size()&&(source[pos]=='e'||source[pos]=='E')){++pos;if(pos<source.size()&&(source[pos]=='+'||source[pos]=='-'))++pos;require(digit(),"Malformed exponent root coordinate");while(digit())++pos;}
        require(pos-start<=64,"Root coordinate token too long");float value=0;
        auto result=std::from_chars(source.data()+start,source.data()+pos,value);
        require(result.ec==std::errc{}&&result.ptr==source.data()+pos&&std::isfinite(value)&&std::abs(value)<=1000000,"Invalid root coordinate");return value;
    }
public:
    explicit RootsParser(std::span<const std::byte> bytes):source(reinterpret_cast<const char*>(bytes.data()),bytes.size()){}
    std::vector<engine::Vec3> parse(){
        std::vector<engine::Vec3> roots;expect('[');if(!take(']')){do{require(roots.size()<262144,"Too many hair roots");expect('[');float x=number();expect(',');float y=number();expect(',');float z=number();expect(']');roots.push_back({x,y,z});}while(take(','));expect(']');}
        whitespace();require(pos==source.size(),"Trailing roots JSON data");return roots;
    }
};
float option(std::string_view value){float v=0;auto r=std::from_chars(value.data(),value.data()+value.size(),v);require(r.ec==std::errc{}&&r.ptr==value.data()+value.size()&&std::isfinite(v),"Invalid numeric option");return v;}
void u32(std::ostream& out,std::uint32_t value){for(unsigned i=0;i<4;++i)out.put(char((value>>(i*8))&255));}
void write(const std::filesystem::path& path,std::span<const engine::HairCardVertexBinding> roots){
    if(!path.parent_path().empty())std::filesystem::create_directories(path.parent_path());
    auto temporary=path;temporary+= ".tmp-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    try{
        std::ofstream output(temporary,std::ios::binary|std::ios::trunc);require(bool(output),"Cannot create temporary output");
        output.write("WEHB0001",8);u32(output,static_cast<std::uint32_t>(roots.size()));
        for(auto& root:roots){u32(output,root.triangle);u32(output,std::bit_cast<std::uint32_t>(root.barycentric.x));u32(output,std::bit_cast<std::uint32_t>(root.barycentric.y));u32(output,std::bit_cast<std::uint32_t>(root.barycentric.z));}
        output.flush();require(bool(output),"Hair binding write failed");output.close();require(bool(output),"Hair binding close failed");
#ifdef _WIN32
        if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Cannot atomically publish hair binding output");
#else
        std::filesystem::rename(temporary,path);
#endif
    }catch(...){std::error_code ignored;std::filesystem::remove(temporary,ignored);throw;}
}
}
int main(int argc,char** argv){try{
    if(argc<6||argc>8){std::cerr<<"metahuman_bind_cards head.dna cards.glb roots.json output.bind surfaceName [lod=0] [maxDistance=0.05]\nRoots: one authored [x,y,z] in head-local meters for every imported GLB vertex; repeat each card root for all its vertices. Mesh optimization is disabled.\n";return 1;}
    const std::filesystem::path output=argv[4];const auto resolved=std::filesystem::weakly_canonical(output);
    for(int i=1;i<=3;++i)require(resolved!=std::filesystem::weakly_canonical(argv[i]),"Output cannot replace an input");
    engine::MetaHumanDnaOptions options;if(argc>=7){float lod=option(argv[6]);require(lod>=0&&lod<=7&&std::floor(lod)==lod,"LOD must be 0..7");options.lod=std::uint16_t(lod);}
    const float maxDistance=argc==8?option(argv[7]):.05f;
    auto dna=engine::MetaHumanDnaAsset::load(read(argv[1],256u*1024u*1024u),options);
    auto surface=std::find_if(dna->meshes().begin(),dna->meshes().end(),[&](const auto& m){return m.name==argv[5];});require(surface!=dna->meshes().end(),"Unknown DNA surface mesh name");
    engine::GlbImportOptions glb;glb.optimizeMeshes=false;glb.maxVertices=262144;
    auto cards=engine::GlbImporter::loadMemory(read(argv[2],32u*1024u*1024u),glb);
    for(auto& warning:cards->warnings)std::cerr<<"GLB warning: "<<warning<<'\n';
    auto rootsBytes=read(argv[3],32u*1024u*1024u);auto positions=RootsParser(rootsBytes).parse();
    auto binding=engine::HairCardBinding::project(cards,*surface->mesh,positions,maxDistance);
    write(output,binding->roots());std::cout<<"Bound "<<binding->roots().size()<<" card vertices to "<<surface->name<<" at LOD "<<options.lod<<"; source topology "<<binding->surfaceTopologyHash()<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
