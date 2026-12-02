#include "scene_audit.hpp"
#include "engine/mesh_component.hpp"
#include "engine/region_stream.hpp"
#include "engine/rigid_body_component.hpp"
#include <algorithm>
#include <set>
#include <sstream>

namespace scene_validation {
namespace {
constexpr std::size_t maxViews=32;
constexpr std::array<float,4> defaultClear{.018f,.026f,.042f,1};

void strings(std::ostream& output,const std::vector<std::string>& values) {
    output<<'[';
    for(std::size_t index=0;index<values.size();++index) {
        if(index) output<<',';
        quoteJson(output,values[index]);
    }
    output<<']';
}

void auditCamera(const engine::Scene& scene,const engine::CameraComponent& camera,
                 std::vector<std::string>& missingTargets) {
    const auto& follow=camera.follow();
    if(!follow.enabled || follow.target.empty()) return;
    const auto* target=scene.findSavedNode(follow.target);
    if(!dynamic_cast<const engine::Actor*>(target) && !dynamic_cast<const engine::Component*>(target))
        missingTargets.push_back(camera.savedId()+" -> "+follow.target);
}
}

SceneAudit::SceneAudit(const engine::SceneDocument& document) {
    const auto& scene=*document.scene;
    for(const auto& view:document.views) {
        if(view.target) surfaces_.push_back(view);
        else if(view.camera->active()) cameras_.push_back(view);
    }
    authoredViews_=!cameras_.empty();
    std::set<std::string> solidBodies,colliderOwners,externalRegionAssets;
    scene.visit([&](const engine::Node& node,const engine::Mat4&) {
        actors_+=dynamic_cast<const engine::Actor*>(&node)!=nullptr;
        if(const auto* mesh=dynamic_cast<const engine::MeshComponent*>(&node)) {
            ++meshComponents_;
            emptyMeshes_+=!mesh->mesh || mesh->mesh->indices.empty();
        }
        if(const auto* collider=dynamic_cast<const engine::ColliderComponent*>(&node)) {
            ++colliders_;
            if(collider->shape() && collider->owner()) colliderOwners.insert(collider->owner()->savedId());
        }
        if(const auto* body=dynamic_cast<const engine::RigidBodyComponent*>(&node);
           body && body->owner() && body->hasBody() && !body->settings().isSensor)
            solidBodies.insert(body->owner()->savedId());
        if(const auto* camera=dynamic_cast<const engine::CameraComponent*>(&node)) {
            auditCamera(scene,*camera,missingCameraFollowTargets_);
            const auto drivesSurface=[camera](const auto& view) { return view.camera==camera; };
            if(!authoredViews_ && !std::any_of(surfaces_.begin(),surfaces_.end(),drivesSurface))
                cameras_.emplace_back(const_cast<engine::CameraComponent*>(camera));
        }
        if(const auto* component=dynamic_cast<const engine::RegionManifestComponent*>(&node))
            for(const auto& region:component->manifest()->data().regions) {
                if(!region.visualAsset.empty()) externalRegionAssets.insert(region.visualAsset);
                if(!region.collisionAsset.empty()) externalRegionAssets.insert(region.collisionAsset);
            }
    });
    std::set_intersection(solidBodies.begin(),solidBodies.end(),colliderOwners.begin(),colliderOwners.end(),
                          std::back_inserter(solidActorIds_));
    externalRegionAssets_.assign(externalRegionAssets.begin(),externalRegionAssets.end());
    if(cameras_.empty()) throw std::invalid_argument("Scene validation needs an enabled canvas camera");
    if(cameras_.size()>maxViews) throw std::invalid_argument("Scene validation supports at most 32 canvas views");
}

std::vector<engine::RenderView> SceneAudit::selectView(std::size_t index) const {
    auto result=surfaces_;
    result.push_back(cameras_.at(index));
    if(!result.back().clearColor) result.back().clearColor=defaultClear;
    return result;
}

const std::string& SceneAudit::cameraId(std::size_t index) const { return cameras_.at(index).camera->savedId(); }

std::string SceneAudit::json() const {
    std::vector<std::string> ids;
    ids.reserve(cameras_.size());
    for(const auto& view:cameras_) ids.push_back(view.camera->savedId());
    std::ostringstream output;
    output<<"{\"actorCount\":"<<actors_<<",\"meshComponentCount\":"<<meshComponents_
          <<",\"emptyMeshComponentCount\":"<<emptyMeshes_<<",\"colliderCount\":"<<colliders_
          <<",\"surfaceViewCount\":"<<surfaces_.size()<<",\"authoredViews\":"<<(authoredViews_?"true":"false")
          <<",\"viewIds\":";
    strings(output,ids);
    output<<",\"actorsWithSolidCollision\":";
    strings(output,solidActorIds_);
    output<<",\"missingCameraFollowTargets\":";
    strings(output,missingCameraFollowTargets_);
    output<<",\"externalRegionAssetIds\":";
    strings(output,externalRegionAssets_);
    output<<'}';
    return output.str();
}

void quoteJson(std::ostream& output,std::string_view value) {
    static constexpr char hex[]="0123456789abcdef";
    output<<'"';
    for(const unsigned char c:value) {
        if(c=='"' || c=='\\') output<<'\\'<<c;
        else if(c<32) output<<"\\u00"<<hex[c>>4]<<hex[c&15];
        else output<<c;
    }
    output<<'"';
}

} // namespace scene_validation
