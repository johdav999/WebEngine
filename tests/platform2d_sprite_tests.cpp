#include "engine/platform2d/sprite_atlas.hpp"
#include "engine/mesh_component.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace engine;
using namespace engine::platform2d;

void check(bool condition, const char* message) {
    if(!condition) throw std::runtime_error(message);
}

bool near(float a, float b) {
    return std::abs(a-b)<0.00001f;
}

template<class Error, class Action>
void rejects(Action action, const char* message) {
    try {
        action();
    } catch(const Error&) {
        return;
    }
    throw std::runtime_error(message);
}

std::shared_ptr<Texture> makeTexture() {
    auto texture=std::make_shared<Texture>();
    texture->width=8;
    texture->height=9;
    texture->pixels.resize(8*9*4,255);
    return texture;
}

constexpr AtlasLayout layout{2,3,4,3,{1,2},2};

void checkPresentation() {
    const auto texture=makeTexture();
    const SpriteAtlas atlas(texture,layout);
    MeshComponent sprite("Sprite",atlas.mesh());
    sprite.transform.position={2,3,4};
    sprite.layer=RenderLayer::Overlay;
    sprite.castsShadow=false;
    sprite.color={0.25f,0.5f,0.75f};
    sprite.opacity=0.8f;
    check(atlas.frameCount()==6,"Unexpected frame count");
    check(sprite.mesh->vertices.size()==4 && sprite.mesh->indices.size()==6,
          "Expected an ordinary quad mesh");

    const auto defaultAppearance=sprite.resolvedMaterial(0);
    check(defaultAppearance.alphaMode==AlphaMode::Mask &&
          defaultAppearance.shader==MaterialShader::Unlit &&
          defaultAppearance.baseColorTexture==texture &&
          near(defaultAppearance.uvScale.x,0.5f) &&
          near(defaultAppearance.uvScale.y,1.f/3) &&
          near(defaultAppearance.uvOffset.x,0) && near(defaultAppearance.uvOffset.y,0),
          "A fresh sprite must display frame zero");

    sprite.texture=Texture::white();
    atlas.apply(sprite,3);
    const auto right=sprite.resolvedMaterial(0);
    check(right.baseColorTexture==texture && near(right.uvScale.x,0.5f) &&
          near(right.uvOffset.x,0.5f) && near(right.uvOffset.y,1.f/3),
          "Wrong row-major atlas frame or texture");
    auto bounds=sprite.mesh->localBounds();
    check(bounds.valid && near(bounds.minimum.x,-0.5f) && near(bounds.maximum.x,1.5f) &&
          near(bounds.minimum.y,-0.5f) && near(bounds.maximum.y,1),
          "Sprite bounds do not respect the pixel pivot and density");

    atlas.apply(sprite,3,true);
    const auto left=sprite.resolvedMaterial(0);
    bounds=sprite.mesh->localBounds();
    check(near(left.uvScale.x,-0.5f) && near(left.uvOffset.x,1) &&
          near(left.uvScale.y,1.f/3) && near(left.uvOffset.y,1.f/3),
          "Wrong reflected atlas frame");
    check(near(bounds.minimum.x,-1.5f) && near(bounds.maximum.x,0.5f) &&
          near(bounds.minimum.y,-0.5f) && near(bounds.maximum.y,1),
          "Off-center pivot moved when the sprite was reflected");
    check(sprite.transform.position.x==2 && sprite.transform.position.y==3 &&
          sprite.transform.position.z==4 && sprite.color.x==0.25f &&
          sprite.opacity==0.8f && sprite.layer==RenderLayer::Overlay &&
          !sprite.castsShadow && sprite.texture==Texture::white(),
          "Atlas apply changed application-owned component state");

    const auto current=sprite.mesh;
    rejects<std::out_of_range>([&] { atlas.apply(sprite,atlas.frameCount()); },
                               "Accepted an out-of-range frame");
    check(sprite.mesh==current && sameMaterialBinding(sprite.resolvedMaterial(0),left),
          "Rejected frame changed the bound sprite");
    atlas.apply(sprite,3);
    check(sprite.mesh==atlas.mesh() && sameMaterialBinding(sprite.resolvedMaterial(0),right),
          "Failed to return to the original orientation");
}

void checkValidation() {
    rejects<std::invalid_argument>([] { SpriteAtlas({},layout); },
                                   "Accepted an empty texture");
    auto texture=makeTexture();
    auto wrong=layout;
    wrong.columns=0;
    rejects<std::invalid_argument>([&] { SpriteAtlas(texture,wrong); },
                                   "Accepted a zero-sized grid");
    wrong=layout;
    wrong.cellHeight=2;
    rejects<std::invalid_argument>([&] { SpriteAtlas(texture,wrong); },
                                   "Accepted mismatched sheet dimensions");
    wrong=layout;
    wrong.pivotPixels.x=5;
    rejects<std::invalid_argument>([&] { SpriteAtlas(texture,wrong); },
                                   "Accepted a pivot outside its frame");
    wrong=layout;
    wrong.pixelsPerUnit=std::numeric_limits<float>::infinity();
    rejects<std::invalid_argument>([&] { SpriteAtlas(texture,wrong); },
                                   "Accepted a non-finite pixel density");

    const SpriteAtlas atlas(texture,layout);
    const SpriteAtlas other(texture,layout);
    MeshComponent sprite("Unrelated",other.mesh());
    rejects<std::invalid_argument>([&] { atlas.apply(sprite,1); },
                                   "Accepted another atlas's geometry");
    check(sprite.mesh==other.mesh() && sprite.materialOverrides.empty(),
          "Rejected atlas changed another component");

    auto incomplete=makeTexture();
    incomplete->pixels.pop_back();
    rejects<std::invalid_argument>([&] { SpriteAtlas(incomplete,layout); },
                                   "Accepted incomplete RGBA8 pixels");
}
} // namespace

int main() {
    try {
        checkPresentation();
        checkValidation();
        std::cout<<"Platform2D sprite tests passed\n";
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
