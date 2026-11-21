#pragma once

#include "engine/math.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>

namespace engine {
class MeshComponent;
struct Mesh;
struct Texture;

namespace platform2d {
struct AtlasLayout {
    std::uint32_t columns=1, rows=1;
    std::uint32_t cellWidth=1, cellHeight=1;
    Vec2 pivotPixels{}; // Measured from the upper-left of one cell.
    float pixelsPerUnit=1;
};

// Immutable visual assets. Games choose frames, clocks, and scene placement.
class SpriteAtlas {
public:
    SpriteAtlas(std::shared_ptr<const Texture> texture, AtlasLayout layout);

    // Frame-zero geometry and material, viewed from local +Z.
    const std::shared_ptr<const Mesh>& mesh() const { return rightMesh_; }
    std::size_t frameCount() const { return std::size_t(layout_.columns)*layout_.rows; }

    // Row-major frames. The atlas owns material override slot zero. Facing
    // mirrors both artwork and bounds about the pivot without editing the transform.
    void apply(MeshComponent& component, std::size_t frame, bool faceLeft=false) const;

private:
    AtlasLayout layout_;
    std::shared_ptr<const Mesh> rightMesh_, leftMesh_;
};
} // namespace platform2d
} // namespace engine
