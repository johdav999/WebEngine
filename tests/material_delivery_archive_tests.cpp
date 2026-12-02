#include "engine/scene_archive.hpp"
#include "engine/asset_decode.hpp"
#include "engine/mesh_component.hpp"
#include "engine/actor.hpp"
#include "archive_fixture_helpers.hpp"
#include <iostream>
#include <limits>
using namespace engine;
namespace {
int checks=0;
void check(bool value,const char* message) { ++checks;if(!value)throw std::runtime_error(message); }
template<class F>void rejects(F&& action,const char* message){bool rejected=false;try{action();}catch(const std::exception&){rejected=true;}check(rejected,message);}

void maskedTint() {
    auto base=std::make_shared<Texture>();
    base->width=3;
    base->height=1;
    base->wrapU=TextureWrap::Clamp;
    base->pixels={93,145,191,117,255,200,128,63,255,200,128,101};
    base->cookedMipTails[0].push_back({1,1,{255,255,255,255}});
    auto original=std::make_shared<Material>();
    original->baseColorTexture=base;
    original->normalTexture=Texture::flatNormal();
    original->metallicRoughnessTexture=Texture::white();
    original->emissiveTexture=base;
    original->baseColor={.8f,.7f,.6f};
    original->roughness=.41f;
    original->alphaMode=AlphaMode::Mask;
    Texture mask;
    mask.width=3;
    mask.height=1;
    mask.pixels={0,255,255,255,255,0,0,0,128,0,0,255};
    const Vec3 pigment{1,0,.25f};
    const auto tint=makeMaskedMaterialTint(original,mask,pigment);
    const auto variant=tint.resolve();
    check(variant.baseColorTexture && variant.baseColorTexture!=base,
        "Masked tint creates a separate base-color map");
    const auto& pixels=variant.baseColorTexture->pixels;
    check(std::equal(pixels.begin(),pixels.begin()+4,base->pixels.begin()) &&
        pixels[4]==255 && pixels[5]==0 && pixels[7]==63 && pixels[9]==146 && pixels[11]==101,
        "Mask red controls linear-space tint and preserves unmasked RGBA and tinted alpha");
    check(variant.normalTexture==original->normalTexture &&
        variant.metallicRoughnessTexture==original->metallicRoughnessTexture &&
        variant.emissiveTexture==base && variant.roughness==original->roughness &&
        variant.baseColor.x==original->baseColor.x && variant.alphaMode==AlphaMode::Mask,
        "Masked tint preserves PBR maps, base factor and alpha mode");
    check(base->pixels[5]==200 && base->cookedMipTail(TextureSemantic::Color).size()==1 &&
        variant.baseColorTexture->cookedMipTail(TextureSemantic::Color).empty() &&
        variant.baseColorTexture->wrapU==base->wrapU,
        "Derived color regenerates mips while retaining source pixels, mips and wrapping");
    check(!makeMaskedMaterialTint(original,mask,pigment,0).baseColorTexture &&
        !makeMaskedMaterialTint(original,mask,{1,1,1}).baseColorTexture,
        "Neutral tint retains the shared base-color map");
    rejects([&]{makeMaskedMaterialTint(nullptr,mask,pigment);},"Null source is rejected");
    rejects([&]{makeMaskedMaterialTint(original,mask,pigment,1.5f);},"Invalid strength is rejected");
    auto wrongSize=mask;
    wrongSize.width=1;
    wrongSize.height=3;
    rejects([&]{makeMaskedMaterialTint(original,wrongSize,pigment);},"Misaligned mask is rejected");
    const auto untextured=makeMaskedMaterialTint(Material::standard(),mask,pigment).resolve();
    check(untextured.baseColorTexture->pixels[0]==255 && untextured.baseColorTexture->pixels[5]==0,
        "Untextured materials use white as the texture input");

    auto geometry=std::make_shared<Mesh>(*Mesh::cube());
    geometry->materials={original};
    Scene scene;
    auto& painted=scene.addChild<MeshComponent>("Painted panel",geometry);
    auto& plain=scene.addChild<MeshComponent>("Original panel",geometry);
    painted.setMaterial(0,tint);
    const auto frame=scene.collect();
    check(frame.meshes.size()==2 && frame.meshes[0].material.baseColorTexture==variant.baseColorTexture &&
        frame.meshes[1].material.baseColorTexture==base,"Only the tinted instance submits the new map");
    auto restored=SceneArchive::load(SceneArchive::save(scene));
    const auto* restoredPainted=dynamic_cast<const MeshComponent*>(restored.scene->findSavedNode(painted.savedId()));
    const auto* restoredPlain=dynamic_cast<const MeshComponent*>(restored.scene->findSavedNode(plain.savedId()));
    check(restoredPainted && restoredPlain && restoredPainted->resolvedMaterial(0).baseColorTexture->pixels==pixels &&
        restoredPlain->resolvedMaterial(0).baseColorTexture->pixels==base->pixels,
        "Scene archives retain original and derived base colors independently");
    painted.clearMaterial(0);
    check(painted.resolvedMaterial(0).baseColorTexture==base,"Clearing the slot restores the authored map");
}
}
int main() {try {
    maskedTint();
    MaterialAdvanced values;
    values.clearcoat=.7f;values.clearcoatRoughness=.23f;values.transmission=.65f;values.ior=1.7f;
    values.thickness=.2f;values.attenuationDistance=3;values.attenuationColor={.8f,.9f,1};
    values.subsurface=.4f;values.subsurfaceColor={.9f,.3f,.2f};values.sheen=.6f;
    values.sheenColor={.1f,.2f,.7f};values.sheenRoughness=.3f;values.anisotropy=-.4f;
    values.anisotropyRotation=.8f;values.specular=.35f;values.uvSpeed={.2f,-.1f};
    values.windAmplitude=.8f;values.windDirection={1,0,1};values.windFrequency=2;values.windSpeed=-.7f;
    auto packed=std::make_shared<Texture>();packed->name="Advanced packed masks";
    packed->width=packed->height=2;packed->pixels={255,64,127,200,32,255,64,127,200,128,255,32,64,127,200,255};
    values.surfaceTexture=packed;values.coatNormalTexture=packed;values.colorTexture=packed;values.anisotropyTexture=packed;
    values.clearcoatNormalScale=.7f;values.validate();
    auto material=std::make_shared<Material>();material->advanced=values;material->validate();
    auto geometry=std::make_shared<Mesh>(*Mesh::cube());geometry->materials={material};
    geometry->parts={{0,std::uint32_t(geometry->indices.size()),0}};
    AssetLibrary library;library.materials={material};library.meshes={geometry};
    auto bytes=SceneArchive::saveAssets(library);auto loaded=SceneArchive::loadAssets(bytes);
    check(materialAdvancedParameters(loaded.materials.at(0)->advanced)==materialAdvancedParameters(values),"All advanced factors survive archive round trip");
    check(loaded.meshes.at(0)->materials.at(0)==loaded.materials.at(0),"Material identity survives archive transport");
    const auto& maps=loaded.materials.at(0)->advanced;
    check(maps.surfaceTexture&&maps.surfaceTexture->pixels==packed->pixels&&maps.coatNormalTexture==maps.surfaceTexture&&maps.colorTexture==maps.surfaceTexture&&maps.anisotropyTexture==maps.surfaceTexture,"Packed advanced maps survive archive transport with shared identity");
    Scene scene;auto& object=scene.addChild<Actor>("Surface");
    auto& component=object.addChild<MeshComponent>("Mesh",geometry);
    MaterialInstance still(material);auto noWind=values;noWind.windAmplitude=0;still.advanced=noWind;
    component.setMaterial(0,still);auto base=component.localBounds();component.clearMaterial(0);auto expanded=component.localBounds();
    check(expanded.valid&&expanded.minimum.x<=base.minimum.x-.79f&&expanded.maximum.y>=base.maximum.y+.79f,"Wind expands rendering bounds without altering geometry");
    MaterialInstance instance(material);auto changed=values;changed.clearcoat=.1f;changed.windAmplitude=1.2f;instance.advanced=changed;
    component.setMaterial(0,instance);
    auto& camera=scene.spawn("Lens camera").addComponent<CameraComponent>();
    auto lens=CameraLens::dreamscape();lens.focusDistance=3;lens.focusBlur=6;
    lens.program={{LensOp::Constant,2,0,0,{.2f,.4f,.7f,1}},{LensOp::Multiply,0,0,2,{}}};
    camera.setLens(lens);auto invalidLens=lens;invalidLens.program[0].destination=8;
    rejects([&]{camera.setLens(invalidLens);},"Lens rejects invalid shader register");
    check(camera.lens().program.front().destination==2,"Failed lens edit preserves published program");
    auto saved=SceneArchive::save(scene);auto restored=SceneArchive::load(saved);
    auto* restoredCamera=dynamic_cast<CameraComponent*>(restored.scene->findSavedNode(camera.savedId()));
    check(restoredCamera&&restoredCamera->lens().focusBlur==6&&restoredCamera->lens().diffusion==lens.diffusion&&restoredCamera->lens().program[1].op==LensOp::Multiply,"Camera lens and fragment program survive archive 44");
    const auto* actor=dynamic_cast<const Actor*>(restored.scene->children().at(0).get());
    check(actor!=nullptr,"Actor restored");
    const auto* mesh=dynamic_cast<const MeshComponent*>(actor->children().at(0).get());
    check(mesh&&materialAdvancedParameters(mesh->resolvedMaterial(0).advanced)==materialAdvancedParameters(changed),"Per-slot advanced overrides survive scene save");
    check(materialAdvancedParameters(material->advanced)==materialAdvancedParameters(values),"Instance override preserves shared asset");
    auto neutral=std::make_shared<Material>();check(!sameMaterialBinding(*neutral,*material),"Advanced factors participate in GPU binding identity");
    auto hairMaterial=std::make_shared<Material>();hairMaterial->shader=MaterialShader::Hair;hairMaterial->roughness=.6f;hairMaterial->advanced.specular=.35f;hairMaterial->validate();
    check(!sameMaterialBinding(*neutral,*hairMaterial),"Hair shader distinguishes material binding identity");
    AssetLibrary hairLibrary;hairLibrary.materials={hairMaterial};
    auto hairBytes=SceneArchive::saveAssets(hairLibrary);auto hairLoaded=SceneArchive::loadAssets(hairBytes);
    check(hairLoaded.materials.at(0)->shader==MaterialShader::Hair&&hairLoaded.materials.at(0)->roughness==.6f&&hairLoaded.materials.at(0)->advanced.specular==.35f,"Hair factors survive archive round trip");
    auto relief=std::make_shared<Material>();relief->normalTexture=packed;
    relief->advanced.parallaxDepth=.127123f;relief->planarReflectionStrength=.734567f;
    relief->water.spectralFoamStrength=fixtureSpectralFoamStrength;
    AssetLibrary reliefLibrary;reliefLibrary.materials={relief};
    auto legacyPbr=SceneArchive::saveAssets(reliefLibrary);
    const auto restoredRelief=SceneArchive::loadAssets(legacyPbr).materials.at(0);
    check(restoredRelief->advanced.parallaxDepth==relief->advanced.parallaxDepth&&restoredRelief->planarReflectionStrength==relief->planarReflectionStrength&&restoredRelief->normalTexture->pixels==packed->pixels,"Archive 44 retains normal-height assets, depth and mirror strength");
    const auto extension=std::bit_cast<std::array<std::byte,8>>(std::array{relief->advanced.parallaxDepth,relief->planarReflectionStrength});
    auto stripNewerFields=[&](std::vector<std::byte>& bytes) {
        stripShorelineFoamMode(bytes);
        const auto fields=std::search(bytes.begin()+24,bytes.end(),extension.begin(),extension.end());
        check(fields!=bytes.end(),"Expected v44 material extension in fixture");
        bytes.erase(fields,fields+extension.size());
    };
    stripNewerFields(legacyPbr);
    for(auto version:{42u,43u}) {
        repairFixture(legacyPbr,version);
        const auto previous=SceneArchive::loadAssets(legacyPbr).materials.at(0);
        check(previous->shader==MaterialShader::Pbr&&previous->advanced.parallaxDepth==0&&previous->planarReflectionStrength==0,"Existing PBR archives load with relief and planar capture disabled");
    }
    auto legacyHairMaterial=std::make_shared<Material>(*relief);
    legacyHairMaterial->shader=MaterialShader::Hair;
    hairLibrary.materials={legacyHairMaterial};
    auto legacyHair=SceneArchive::saveAssets(hairLibrary);
    stripNewerFields(legacyHair);
    repairFixture(legacyHair,43);
    check(SceneArchive::loadAssets(legacyHair).materials[0]->shader==MaterialShader::Hair,"Archive 43 can store hair");
    repairFixture(legacyHair,42);
    rejects([&]{SceneArchive::loadAssets(legacyHair);},"Archive 42 cannot introduce a new hair shader enum");
    MaterialInstance hairInstance(material);hairInstance.shader=MaterialShader::Hair;component.setMaterial(0,hairInstance);
    auto hairScene=SceneArchive::load(SceneArchive::save(scene));
    const auto* hairActor=dynamic_cast<const Actor*>(hairScene.scene->children().at(0).get());
    const auto* hairMesh=dynamic_cast<const MeshComponent*>(hairActor->children().at(0).get());
    check(hairMesh->resolvedMaterial(0).shader==MaterialShader::Hair&&material->shader==MaterialShader::Pbr,"Hair instance override survives archive without changing shared asset");
    auto invalidShader=*hairMaterial;invalidShader.shader=static_cast<MaterialShader>(4);
    rejects([&]{invalidShader.validate();},"Shader values beyond Hair are rejected");
    auto invalid=values;invalid.transmission=2;rejects([&]{invalid.validate();},"Invalid transmission rejected");
    invalid=values;invalid.ior=std::numeric_limits<float>::quiet_NaN();rejects([&]{invalid.validate();},"Nonfinite IOR rejected");
    invalid=values;invalid.windDirection={};rejects([&]{invalid.validate();},"Active zero-direction wind rejected");
    std::cout<<checks<<" material delivery archive checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
