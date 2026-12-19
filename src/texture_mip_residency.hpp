#pragma once
#include "engine/material.hpp"
#include "engine/mesh_detail.hpp"
#include "engine/render_quality.hpp"
#include "engine/scene.hpp"
#include <bit>
#include <unordered_map>

namespace engine {
inline std::uint32_t textureMipCount(const Texture& texture) {
    return std::bit_width(std::max(texture.width,texture.height));
}

inline std::uint32_t textureMipForDimension(const Texture& texture,float edge) {
    auto extent=std::max(texture.width,texture.height);
    std::uint32_t level=0;
    while(extent>1&&extent>edge) {extent/=2;++level;}
    return level;
}

inline std::uint64_t textureMipBytes(const Texture& texture,std::uint32_t level,bool compressed) {
    const auto width=std::max(1u,texture.width>>level);
    const auto height=std::max(1u,texture.height>>level);
    return compressed?std::uint64_t((width+3)/4)*((height+3)/4)*16:std::uint64_t(width)*height*4;
}

inline bool streamsMaterialTexture(const Texture& texture,const TextureMipResidencySettings& settings) {
    return settings.enabled&&(settings.maxResidentBytes||std::max(texture.width,texture.height)>settings.initialMaxDimension);
}

inline bool textureMipAllocationChanged(const TextureMipResidencySettings& old,
                                        const TextureMipResidencySettings& next) {
    return old.enabled!=next.enabled||
        (next.enabled&&(old.initialMaxDimension!=next.initialMaxDimension||old.maxResidentBytes!=next.maxResidentBytes));
}

struct TextureMipRange {
    std::uint32_t first=0,count=0;
    std::uint64_t uploadedBytes=0;
    std::uint32_t allocationFirst=0;
    std::uint64_t allocationBytes=0,fullBytes=0;
    void sizeTail(const Texture& texture,bool compressed,std::uint32_t level,bool trim) {
        first=level;
        count=textureMipCount(texture);
        allocationFirst=trim?first:0;
        // A rebased compressed image must have block-aligned base dimensions.
        // Keep any inaccessible padding levels above the visible tail.
        while(compressed&&allocationFirst&&
              ((std::max(1u,texture.width>>allocationFirst)%4)||
               (std::max(1u,texture.height>>allocationFirst)%4))) --allocationFirst;
        uploadedBytes=allocationBytes=fullBytes=0;
        for(std::uint32_t mip=0;mip<count;++mip) {
            const auto bytes=textureMipBytes(texture,mip,compressed);
            fullBytes+=bytes;
            if(mip>=allocationFirst)allocationBytes+=bytes;
            if(mip>=first)uploadedBytes+=bytes;
        }
    }
    void initialize(const Texture& texture,bool streamed,bool compressed,const TextureMipResidencySettings& settings) {
        sizeTail(texture,compressed,streamed?textureMipForDimension(texture,float(settings.initialMaxDimension)):0,
                 streamed&&settings.maxResidentBytes);
    }
    void promote(std::uint64_t bytes) {--first;uploadedBytes+=bytes;}
};

class TextureMipRequests {
    std::unordered_map<const Texture*,float> demand_;
public:
    void observe(const SceneFrame& frame,const Mat4& projection,float width,float height,
                 const TextureMipResidencySettings& settings) {
        if(!settings.enabled) return;
        for(const auto& draw:frame.meshes) {
            if(!draw.cameraVisible) continue;
            auto sources=materialTextures(draw.material);
            if(!draw.material.layers.enabled&&!draw.material.baseColorTexture&&draw.texture&&
               !(draw.material.shader==MaterialShader::Water&&draw.material.water.spectralSurface)) sources[0]=draw.texture;
            float pixels=0;
            for(const auto& source:sources) {
                if(!source||!streamsMaterialTexture(*source,settings)) continue;
                if(pixels==0) {
                    // Use the unjittered camera, conservative bounds and two texels per pixel.
                    // Missing/near-plane bounds request full detail.
                    pixels=std::max(1.f,2*projectedMeshPixels(draw.sourceBounds,draw.model,projection,width,height));
                }
                auto& previous=demand_[source.get()];
                previous=std::max(previous,pixels);
            }
        }
    }
    bool requestsFiner(const Texture& texture,std::uint32_t first) const {
        const auto demand=demand_.find(&texture);
        return first&&demand!=demand_.end()&&textureMipForDimension(texture,demand->second)<first;
    }
    bool contains(const Texture* texture) const {return demand_.contains(texture);}
    void clear() {demand_.clear();}
};

// GPU objects remain backend-owned. Track committed cache payload separately
// from staging buffers, in-flight references, and unbudgeted render targets.
struct MaterialTextureBudget {
    std::uint64_t bytes=0;
    bool pressure=false;
    bool fits(std::uint64_t total,std::uint64_t ceiling) {
        if(total<=ceiling)return true;
        pressure=true;
        return false;
    }
    void admit(TextureMipRange& range,const Texture& texture,bool compressed,std::uint64_t ceiling) {
        while(!fits(bytes+range.allocationBytes,ceiling)&&range.first+1<range.count)
            range.sizeTail(texture,compressed,range.first+1,true);
    }
    void replace(std::uint64_t removed,std::uint64_t added){bytes=bytes-removed+added;}
};

struct TextureMipPromotionBudget {
    std::uint32_t count=0;
    std::uint64_t bytes=0;
    bool allows(std::uint64_t cost,const TextureMipResidencySettings& settings) const {
        // One indivisible level can exceed the nominal budget; otherwise it
        // could never make progress on a high-resolution texture.
        return count<settings.promotionsPerFrame&&
            (!count||(bytes<settings.promotionBytesPerFrame&&cost<=settings.promotionBytesPerFrame-bytes));
    }
    void admit(std::uint64_t cost) {++count;bytes+=cost;}
};
} // namespace engine
