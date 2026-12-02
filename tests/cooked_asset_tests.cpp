#include "engine/cooked_asset.hpp"
#include "engine/scene_archive.hpp"
#include "../src/texture_upload.hpp"
#include <iostream>

using namespace engine;
namespace {
void check(bool value,const char* message) {
    if(!value) throw std::runtime_error(message);
}
template<class Fn> void rejects(Fn attempt,const char* message) {
    try {attempt();} catch(const std::exception&) {return;}
    throw std::runtime_error(message);
}

void textures() {
    Texture source;
    source.width=source.height=4;
    source.pixels.resize(64);
    for(unsigned i=0;i<source.pixels.size();++i) source.pixels[i]=static_cast<std::uint8_t>(19*i);
    CompressedTexture compressed;
    for(auto w:{4u,2u,1u}) compressed.levels.push_back({w,w,std::vector<std::uint8_t>(16,0x42)});
    source.compressed.push_back(compressed);
    const auto bytes=saveCookedTexture(source);
    const auto texture=loadCookedTexture(bytes);
    check(texture->compressed.at(0).levels.at(2).pixels==compressed.levels[2].pixels,"Compressed chain changed");
    for(auto semantic:{TextureSemantic::Color,TextureSemantic::Data,TextureSemantic::Normal}) {
        auto expected=source.mipChain(semantic);
        auto tail=texture->cookedMipTail(semantic);
        check(tail.size()==expected.size()-1,"Incomplete semantic chain");
        for(std::size_t i=0;i<tail.size();++i) check(tail[i].pixels==expected[i+1].pixels,"Cooked mip differs from offline filter");
    }
    // Authored levels distinguish direct consumption from silent regeneration.
    auto authored=*texture;
    authored.cookedMipTails[0].back().pixels={10,22,34,46};
    const auto restored=loadCookedTexture(saveCookedTexture(authored));
    check(restored->mipChain(TextureSemantic::Color).back().pixels==authored.cookedMipTails[0].back().pixels,"Authored mip was regenerated");
    std::vector<TextureMip> scratch;
    auto upload=textureUploadLevels(*restored,TextureSemantic::Color,nullptr,scratch);
    check(scratch.empty()&&upload.front().pixels.data()==restored->pixels.data()&&
        upload.back().pixels.data()==restored->cookedMipTails[0].back().pixels.data(),"Renderer copied or generated cooked upload data");
    rejects([&]{loadCookedTexture(bytes,32);},"Allocation cap ignored");
    rejects([&]{loadCookedMesh(bytes);},"Wrong package type accepted");
    rejects([&]{SceneArchive::loadAssets(bytes);},"Cooked package accepted as an authoring archive");
    auto corrupt=bytes;corrupt.back()^=std::byte{1};
    rejects([&]{loadCookedTexture(corrupt);},"Damaged package accepted");
    corrupt=bytes;corrupt.pop_back();
    rejects([&]{loadCookedTexture(corrupt);},"Truncated package accepted");
}

void meshes() {
    Mesh mesh=*Mesh::cube();
    auto material=std::make_shared<Material>();
    auto image=std::make_shared<Texture>();
    image->width=image->height=2;image->pixels.resize(16,128);
    material->baseColorTexture=material->emissiveTexture=image;
    mesh.materials={material};
    auto custom=std::make_shared<Mesh>(*Mesh::plane(17));
    custom->materials=mesh.materials;
    mesh.lods={{custom,123}};
    mesh.lodRecipe=MeshLodRecipe{};
    auto restored=loadCookedMesh(saveCookedMesh(mesh));
    check(restored->lodRecipe.has_value(),"LOD recipe lost");
    check(restored->lods.size()==1&&restored->lods[0].maxPixels==123,"Authored LOD was regenerated");
    const auto& level=*restored->lods[0].mesh;
    check(level.indices==custom->indices&&level.vertices[0].position.x==custom->vertices[0].position.x,"Finished LOD geometry changed");
    check(level.materials[0]==restored->materials[0],"Shared material identity lost");
    const auto& base=level.materials[0]->baseColorTexture;
    check(base==level.materials[0]->emissiveTexture&&base->cookedMipTail(TextureSemantic::Color).size()==1,"Embedded cooked texture identity or mips lost");
    mesh.lods[0].maxPixels=-1;
    rejects([&]{saveCookedMesh(mesh);},"Invalid LOD threshold accepted");
}

void terrain() {
    TerrainData data;
    data.samplesX=data.samplesZ=17;
    data.chunkCells=16;
    data.heights.resize(17*17,3);
    data.holes.resize(16*16);
    data.holes[2*16+1]=1;
    auto source=TerrainAsset::createPatch(data,{0,0,16,16,20,30,7});
    auto layers=data.material->layers;
    layers.layers[0].roughness=.57f;
    source=source->withLayers(layers).after;
    auto restored=loadCookedTerrain(saveCookedTerrain(*source));
    check(restored->patch()==source->patch()&&restored->eager(),"Patch identity lost");
    auto mesh=restored->buildChunk(0);
    check(mesh==restored->chunks()[0]&&!mesh->lods.empty(),"Cooked patch lacks prepared buffers");
    check(mesh->materials[0]==restored->data().material,"Patch material identity lost");
    check(mesh->materials[0]->layers.layers[0].roughness==.57f,"Edited terrain appearance was discarded");
    check(mesh->lods.back().mesh->indices==source->chunks()[0]->lods.back().mesh->indices,"Terrain LOD changed");
    check(!restored->ground(21.5f,32.5f)&&restored->ground(25,35).has_value(),"Cooked ground queries changed");
    check(restored->chunkCollision(0)->indices()==mesh->indices,"Cooked collision differs from base geometry");
    auto full=TerrainAsset::create(data,false);
    rejects([&]{saveCookedTerrain(*full);},"Full-world package accepted");
}
}
int main() try {
    textures();meshes();terrain();
    std::cout<<"Cooked mesh, texture and terrain round trips passed\n";
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';return 1;
}
