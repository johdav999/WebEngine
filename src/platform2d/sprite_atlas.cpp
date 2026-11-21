#include "engine/platform2d/sprite_atlas.hpp"
#include "engine/mesh_component.hpp"

#include <cmath>
#include <stdexcept>

namespace engine::platform2d {
namespace {
std::shared_ptr<const Mesh> makeQuad(float left, float right, float bottom, float top,
                                     const std::shared_ptr<const Material>& material) {
    auto quad=std::make_shared<Mesh>();
    quad->vertices={
        {{left,bottom,0},{0,0,1},{0,1}},
        {{right,bottom,0},{0,0,1},{1,1}},
        {{right,top,0},{0,0,1},{1,0}},
        {{left,top,0},{0,0,1},{0,0}},
    };
    quad->indices={0,1,2,0,2,3};
    quad->materials={material};
    return quad;
}
} // namespace

SpriteAtlas::SpriteAtlas(std::shared_ptr<const Texture> texture, AtlasLayout layout) : layout_(layout) {
    const auto width=std::uint64_t(layout.columns)*layout.cellWidth;
    const auto height=std::uint64_t(layout.rows)*layout.cellHeight;
    if(!texture || !width || !height || width>4096 || height>4096 ||
       texture->width!=width || texture->height!=height || texture->pixels.size()!=width*height*4) {
        throw std::invalid_argument("Sprite atlas needs complete RGBA8 pixels for the declared grid");
    }

    const auto pivot=layout.pivotPixels;
    const auto pixelsPerUnit=layout.pixelsPerUnit;
    if(!std::isfinite(pivot.x) || !std::isfinite(pivot.y) ||
       pivot.x<0 || pivot.x>layout.cellWidth || pivot.y<0 || pivot.y>layout.cellHeight ||
       !std::isfinite(pixelsPerUnit) || pixelsPerUnit<=0) {
        throw std::invalid_argument("Invalid sprite atlas pivot or pixels per unit");
    }

    const float left=-pivot.x/pixelsPerUnit;
    const float right=(layout.cellWidth-pivot.x)/pixelsPerUnit;
    const float bottom=(pivot.y-layout.cellHeight)/pixelsPerUnit;
    const float top=pivot.y/pixelsPerUnit;
    if(!std::isfinite(left) || !std::isfinite(right) || !std::isfinite(bottom) ||
       !std::isfinite(top) || left>=right || bottom>=top) {
        throw std::invalid_argument("Invalid sprite atlas geometry");
    }

    auto material=std::make_shared<Material>();
    material->baseColorTexture=std::move(texture);
    material->shader=MaterialShader::Unlit;
    material->alphaMode=AlphaMode::Mask;
    material->uvScale={1.f/layout.columns,1.f/layout.rows};
    rightMesh_=makeQuad(left,right,bottom,top,material);
    leftMesh_=left==-right ? rightMesh_ : makeQuad(-right,-left,bottom,top,material);
}

void SpriteAtlas::apply(MeshComponent& component, std::size_t frame, bool faceLeft) const {
    if(!component.mesh || (component.mesh!=rightMesh_ && component.mesh!=leftMesh_)) {
        throw std::invalid_argument("Mesh component does not belong to this sprite atlas");
    }
    if(frame>=frameCount()) {
        throw std::out_of_range("Sprite atlas frame is outside the grid");
    }

    MaterialInstance appearance(rightMesh_->materials.front());
    appearance.uvScale.x=faceLeft ? -1.f : 1.f;
    appearance.uvOffset={float(frame%layout_.columns)+(faceLeft ? 1.f : 0.f),
                         float(frame/layout_.columns)};
    component.setMaterial(0,std::move(appearance));
    component.mesh=faceLeft ? leftMesh_ : rightMesh_;
}
} // namespace engine::platform2d
