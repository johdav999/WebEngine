#pragma once
#include "engine/texture.hpp"

namespace engine {
struct TextureUploadLevel {
    std::uint32_t width,height;
    std::span<const std::uint8_t> pixels;
};
// Returned spans borrow the immutable source or the caller's temporary chain.
inline std::vector<TextureUploadLevel> textureUploadLevels(const Texture& source,TextureSemantic semantic,
    const CompressedTexture* compressed,std::vector<TextureMip>& generated) {
    std::vector<TextureUploadLevel> result;
    std::span<const TextureMip> levels;
    if(compressed) levels=compressed->levels;
    else {
        levels=source.cookedMipTail(semantic);
        if(!levels.empty()||(source.width==1&&source.height==1)) {
            result.push_back({source.width,source.height,source.pixels});
        } else {
            if(generated.empty()) generated=source.mipChain(semantic);
            levels=generated;
        }
    }
    result.reserve(result.size()+levels.size());
    for(const auto& mip:levels) result.push_back({mip.width,mip.height,mip.pixels});
    return result;
}
} // namespace engine
