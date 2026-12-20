#pragma once
#include "engine/orbit_controller.hpp"
#include "engine/waterfall.hpp"
#include "water_gallery.hpp"

namespace engine::waterfall_example {

inline constexpr float shortDrop=1.5f, standardDrop=4.f, tallDrop=8.f;

inline OrbitState cameraView(float height,bool side) {
    const Vec3 focus{0,height*.48f,.4f};
    return {focus,focus,side?1.18f:.16f,side?.25f:.36f,std::max(5.6f,2*height+.7f)};
}

inline std::shared_ptr<const Texture> rockSurface() {
    auto texture=std::make_shared<Texture>();
    texture->name="Stratified river stone";
    texture->width=texture->height=256;
    auto noise=[](float u,float v,int nx,int ny) {
        const auto sample=[nx,ny](int x,int y) {
            std::uint32_t h=std::uint32_t(x&(nx-1))*0x9e3779b9u+std::uint32_t(y&(ny-1))*0x85ebca6bu;
            h^=h>>16;h*=0x85ebca6bu;h^=h>>13;
            return float(h>>8)*(1.f/16777216);
        };
        const int x=static_cast<int>(std::floor(u*nx)),y=static_cast<int>(std::floor(v*ny));
        float s=u*nx-x,t=v*ny-y;
        s=s*s*(3-2*s);t=t*t*(3-2*t);
        return std::lerp(std::lerp(sample(x,y),sample(x+1,y),s),std::lerp(sample(x,y+1),sample(x+1,y+1),s),t);
    };
    for(unsigned y=0;y<texture->height;++y) for(unsigned x=0;x<texture->width;++x) {
        const float u=float(x)/texture->width,v=float(y)/texture->height;
        const float height=v+.11f*noise(u,v,4,4)+.035f*noise(u,v,16,8);
        const float layers=noise(u,height,8,32);
        const float grit=noise(u,height,64,128);
        const float crack=std::clamp((layers-.64f)*4.f,0.f,1.f);
        const auto value=static_cast<std::uint8_t>(135+52*layers+49*grit-62*crack);
        texture->pixels.insert(texture->pixels.end(),{value,value,value,255});
    }
    return texture;
}

// Exposed strata turn back on either side of the stream. The crest stays below
// the water at the lip, and the face recedes behind the falling sheet.
inline std::shared_ptr<const Mesh> ledge(float height) {
    auto mesh=std::make_shared<Mesh>();
    auto point=[height](int column,int level) {
        const float x=column*.65f;
        const float bank=std::clamp((std::abs(x)-1.4f)*.65f,0.f,1.f);
        const float crest=height-.065f+bank*(.49f+.27f*std::sin(x*1.6f)+.18f*std::cos(x*.72f));
        if(level==6)return Vec3{x,crest+.3f*bank,-9};
        const float fraction=level*.2f;
        const float seam=std::sin(x*1.7f+.39f*level)+.5f*std::cos(x*4.2f+.18f*level);
        return Vec3{x,-1.3f+(crest+1.3f)*fraction+.11f*seam*std::sin(pi*fraction),
            -.23f+.09f*seam+bank*(.27f*std::sin(x*1.9f)+.15f*level)};
    };
    const auto stone=rockSurface();
    const auto normal=Texture::normalHeightFromBump(*stone,.042f);
    const std::array<Vec3,6> colors{{{.27f,.30f,.29f},{.31f,.32f,.29f},{.28f,.31f,.30f},
        {.32f,.33f,.30f},{.30f,.31f,.27f},{.23f,.30f,.18f}}};
    for(unsigned band=0;band<colors.size();++band) {
        const auto first=static_cast<std::uint32_t>(mesh->indices.size());
        auto material=std::make_shared<Material>();
        material->baseColor=colors[band];material->roughness=.84f;
        material->baseColorTexture=stone;material->normalTexture=normal;
        material->uvScale={.39f,.39f};
        mesh->materials.push_back(material);
        for(int x=-22;x<22;++x) {
            const auto a=point(x,band),b=point(x+1,band),c=point(x+1,band+1),d=point(x,band+1);
            for(const auto& tri:std::array<std::array<Vec3,3>,2>{{{a,b,c},{a,c,d}}}) {
                const auto normal=normalized(cross(tri[1]-tri[0],tri[2]-tri[0]));
                for(const auto p:tri) {
                    mesh->indices.push_back(static_cast<std::uint32_t>(mesh->vertices.size()));
                    mesh->vertices.push_back({p,normal,{p.x,band==5?p.z:p.y}});
                }
            }
        }
        mesh->parts.push_back({first,static_cast<std::uint32_t>(mesh->indices.size())-first,band});
    }
    mesh->generateTangents();
    return mesh;
}

inline std::shared_ptr<const Mesh> upperStream(const PrefabAsset& waterfall,float width,float speed) {
    // Both meshes meet at z=0 with identical U, V=0 and the same animated
    // material. The sheet's UV scroll gives the upstream UV units per metre.
    const auto* sheet=dynamic_cast<const MeshComponent*>(waterfall.definition().findSavedNode("waterfall.sheet"));
    if(!sheet) throw std::logic_error("Waterfall is missing its sheet");
    const auto& material=sheet->mesh->materials.at(0);
    auto mesh=std::make_shared<Mesh>();
    constexpr float length=9;
    const float upstreamV=length*material->advanced.uvSpeed.y/speed;
    mesh->vertices={{{-width*.5f,0,0},{0,1,0},{0,0}},{{width*.5f,0,0},{0,1,0},{1,0}},
                    {{width*.5f,0,-length},{0,1,0},{1,upstreamV}},{{-width*.5f,0,-length},{0,1,0},{0,upstreamV}}};
    mesh->indices={0,1,2,0,2,3};
    mesh->materials={material};
    mesh->parts={{0,6,0}};
    mesh->generateTangents();
    return mesh;
}

// The example owns the animation clock. Pausing the scene also pins the
// optional deformation, while the prefab remains an ordinary archivable actor.
class SpillwayMotion final : public Component {
public:
    explicit SpillwayMotion(WaterfallSettings settings) : Component("Spillway movement"), settings_(settings) {
        setTickEnabled(true);
    }
private:
    void tick(double elapsed) override {
        time_ += elapsed;
        if (auto* sheet = getComponent<MeshComponent>())
            sheet->setMorphWeights(spillwayMorphWeights(settings_, time_));
    }
    WaterfallSettings settings_;
    double time_=0;
};

inline std::unique_ptr<Actor> makeGallery(float dropHeight, WaterfallProfile profile=WaterfallProfile::Curtain) {
    auto gallery=std::make_unique<Actor>("Waterfall pool");
    WaterfallSettings settings;
    settings.dropHeight=dropHeight;
    settings.profile=profile;
    if (profile==WaterfallProfile::ClearSpillway) {
        settings.width=1.12f;
        settings.lipWidth=.46f;
        settings.impactOffset=.63f;
    }
    auto pool=std::make_shared<Material>();
    pool->shader=MaterialShader::Water;
    pool->baseColor={.014f,.085f,.087f};
    pool->roughness=.21f;
    if (profile==WaterfallProfile::ClearSpillway) pool->advanced.specular=.92f;
    pool->normalTexture=water_example::ripples();
    pool->water.amplitude=.022f;
    pool->water.wavelength=1.6f;
    pool->water.rippleStrength=.095f;
    pool->water.planarReflectionStrength=.6f;
    auto& surface=gallery->addComponent<MeshComponent>("Receiving pool",water_example::grid());
    surface.transform.scale={2,1,2};
    surface.color={1,1,1};
    surface.castsShadow=false;
    surface.setMaterial(0,MaterialInstance(pool));

    const auto cliff=ledge(settings.dropHeight);
    gallery->addComponent<MeshComponent>("Stream ledge",cliff).color={1,1,1};
    const auto stone=Mesh::sphere(7,4);
    struct ShelfStone {Vec3 center,scale;float angle;};
    for(const auto& block:std::array<ShelfStone,6>{{
        {{-2.95f,.27f,.92f},{2.45f,1.30f,1.15f},.41f},
        {{-1.99f,.09f,1.20f},{.88f,.63f,.94f},-.22f},
        {{2.55f,.13f,.72f},{1.35f,.86f,1.18f},-.52f},
        {{3.65f,.24f,.86f},{1.95f,1.13f,1.54f},.21f},
        {{-2.25f,dropHeight+.27f,-.79f},{1.66f,.77f,1.43f},.62f},
        {{2.31f,dropHeight+.22f,-.94f},{1.88f,.79f,1.51f},-.47f}
    }}) {
        auto& rock=gallery->addComponent<MeshComponent>("Weathered bank stone",stone);
        rock.transform={block.center,{.11f,block.angle,-.09f},block.scale};
        rock.color={1,1,1};
        rock.setMaterial(0,MaterialInstance(cliff->materials[2]));
    }
    const auto waterfall=makeWaterfallPrefab(settings);
    const float lip=settings.lipWidth>0 ? settings.lipWidth : settings.width;
    auto& stream=gallery->addComponent<MeshComponent>("Upper stream",upperStream(*waterfall,lip,settings.flowSpeed));
    stream.transform.position.y=settings.dropHeight;
    stream.color={1,1,1};
    stream.castsShadow=false;

    auto falls=waterfall->instantiate();
    if (profile==WaterfallProfile::ClearSpillway) falls->addComponent<SpillwayMotion>(settings);
    falls->transform.position={0,settings.dropHeight,0};
    gallery->adoptChild(std::move(falls));
    auto& sun=gallery->addComponent<LightComponent>("Afternoon sun",LightType::Directional);
    sun.direction={-.48f,-.67f,-.55f};
    sun.color={1,.92f,.8f};
    sun.intensity=2.3f;
    return gallery;
}

} // namespace engine::waterfall_example
