#pragma once
#include "engine/metahuman_dna.hpp"
#include "engine/hair_cards.hpp"
#include "engine/hair_strands.hpp"
#include "engine/hair_dynamics.hpp"
#include "engine/facial_performance.hpp"
#include "engine/mesh_component.hpp"

namespace engine {
struct MetaHumanControlBinding {
    std::string source,target;
    float scale=1,offset=0;
};
struct MetaHumanHairPart {
    std::string name;
    std::size_t surface=0;
    std::shared_ptr<const HairCardBinding> binding;
};
struct MetaHumanStrandPart {
    std::string name;
    std::size_t surface=0;
    std::shared_ptr<const HairStrandBinding> binding;
    std::optional<HairStrandDynamicsOptions> dynamics;
    std::vector<HairStrandCollider> colliders;
};
// Prepared WEMH0001 package. No implicit file/network IO or Unreal dependency.
class MetaHumanHeadAsset final {
public:
    static std::shared_ptr<const MetaHumanHeadAsset> load(std::span<const std::byte>);
    std::shared_ptr<const MetaHumanDnaAsset> dna;
    std::vector<MetaHumanDnaMesh> meshes;
    std::vector<MetaHumanHairPart> hair;
    std::vector<MetaHumanStrandPart> strands;
    std::vector<MetaHumanControlBinding> controls;
    FacialPerformanceSettings performance;
    std::string name;
    std::vector<std::string> warnings;
};
struct MetaHumanHeadFrame {
    std::vector<std::shared_ptr<const MorphPose>> meshes; // DNA, cards, then strands.
    std::uint64_t revision=0;
};
// Owner-thread runtime; complete candidate frames publish with one pointer swap.
class MetaHumanHeadInstance final {
public:
    explicit MetaHumanHeadInstance(std::shared_ptr<const MetaHumanHeadAsset>);
    void evaluate(std::span<const FacialChannelValue> canonicalControls,double deltaSeconds=0);
    void setHairPhysicsEnabled(bool);
    void setHairWind(Vec3 acceleration);
    HairStrandDynamicsDiagnostics hairDiagnostics() const;
    const auto& asset() const {return asset_;}
    const auto& frame() const {return frame_;}
private:
    std::shared_ptr<const MetaHumanHeadAsset> asset_;
    MetaHumanDnaInstance dna_;
    std::shared_ptr<const MetaHumanHeadFrame> frame_;
    std::vector<FacialChannelValue> evaluatedControls_;
    std::vector<std::unique_ptr<HairStrandDynamics>> dynamics_;
    bool hairPhysicsEnabled_=true,hairDirty_=true;
};
// Ordinary mesh rendering with already-deformed geometry; never GPU-skinned again.
// Retains its runtime, so scene lifetime is independent of the host/controller.
class MetaHumanMeshComponent final : public MeshComponent {
public:
    MetaHumanMeshComponent(std::string,std::shared_ptr<MetaHumanHeadInstance>,std::size_t part);
    std::shared_ptr<const MorphPose> morphPose() const override;
    std::string_view typeName() const noexcept override {return "MetaHumanMeshComponent";}
private:
    std::shared_ptr<MetaHumanHeadInstance> instance_;
    std::size_t part_;
};
} // namespace engine
