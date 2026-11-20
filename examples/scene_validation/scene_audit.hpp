#pragma once
#include "engine/scene_archive.hpp"
#include <iosfwd>

namespace scene_validation {

class SceneAudit {
public:
    explicit SceneAudit(const engine::SceneDocument& document);
    std::string json() const;
    std::vector<engine::RenderView> selectView(std::size_t index) const;
    std::size_t viewCount() const { return cameras_.size(); }
    const std::string& cameraId(std::size_t index) const;

private:
    std::size_t actors_=0,meshComponents_=0,emptyMeshes_=0,colliders_=0;
    std::vector<std::string> missingCameraFollowTargets_,externalRegionAssets_,solidActorIds_;
    std::vector<engine::RenderView> cameras_,surfaces_;
    bool authoredViews_=false;
};

void quoteJson(std::ostream& output,std::string_view value);

} // namespace scene_validation
