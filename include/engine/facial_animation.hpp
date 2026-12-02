#pragma once
#include "engine/component.hpp"
#include "engine/animation.hpp"
#include <deque>

namespace engine {
struct Mesh;
class MeshComponent;
struct FacialFrame { double time=0;std::vector<float> weights; };
// Immutable source-second curves. No audio device, inference, IO or scheduler.
class FacialAnimationClip final {
public:
    static std::shared_ptr<const FacialAnimationClip> create(std::vector<std::string> channels,
        std::vector<FacialFrame> frames,double duration);
    static std::shared_ptr<const FacialAnimationClip> fromJson(std::string_view);
    std::string toJson() const;
    const auto& channels() const { return channels_; }
    const auto& frames() const { return frames_; }
    double duration() const { return duration_; }
    std::vector<float> sample(double sourceSeconds) const;
private:
    std::vector<std::string> channels_;
    std::vector<FacialFrame> frames_;
    double duration_=0;
};
struct FacialMorphBinding {
    std::string channel,target;
    float scale=1,offset=0,minimum=0,maximum=1;
};
struct FacialBoneBinding {
    std::string channel,joint;
    JointPose delta; // Translation/rotation/scale delta, applied to composed body pose.
    float scale=1,offset=0,minimum=0,maximum=1;
};
class FacialRigMapping final {
public:
    static std::shared_ptr<const FacialRigMapping> create(std::vector<FacialMorphBinding>,
        std::vector<FacialBoneBinding> bones={});
    const auto& morphs() const { return morphs_; }
    const auto& bones() const { return bones_; }
private:
    std::vector<FacialMorphBinding> morphs_;
    std::vector<FacialBoneBinding> bones_;
};
struct FacialChannelValue { std::string channel;float value=0; };
enum class FacialBlendMode { Additive,Override };
struct FacialExpression {
    std::vector<FacialChannelValue> channels; // Explicit channel mask.
    float weight=1;
    int priority=0; // Ascending, stable for ties.
    FacialBlendMode mode=FacialBlendMode::Override;
};
// Scene-owned, externally sampled using audio source time. No autonomous clock.
// One active facial writer per mesh. Call sample/apply on the scene owner thread.
class FacialAnimationComponent final : public Component {
public:
    explicit FacialAnimationComponent(std::string name="Face");
    ~FacialAnimationComponent() override;
    void bind(ComponentId,std::shared_ptr<const FacialRigMapping>);
    ComponentId target() const { return target_; }
    const auto& mapping() const { return mapping_; }
    const auto& clip() const { return clip_; }
    bool playing() const { return playing_; }
    void play(std::shared_ptr<const FacialAnimationClip>);
    bool sample(double sourceSeconds);
    bool apply(std::span<const std::string> channels,std::span<const float> weights);
    void setExpressions(std::vector<FacialExpression>);
    void stop() noexcept; // Restore owned morphs and remove bone contribution.
    std::string_view typeName() const noexcept override { return "FacialAnimationComponent"; }
protected:
    void onDisable() noexcept override { stop(); }
    void onDetach() noexcept override;
private:
    ComponentId target_{};
    std::shared_ptr<const FacialRigMapping> mapping_;
    std::shared_ptr<const FacialAnimationClip> clip_;
    std::weak_ptr<const Mesh> boundMesh_;
    std::vector<std::size_t> morphIndices_,boneIndices_;
    std::vector<float> originalWeights_;
    std::vector<FacialExpression> expressions_;
    bool playing_=false;
    MeshComponent* resolve() const;
};
// Bounded, owner-thread live stream. Caller owns transport and audio scheduling.
// IDs strictly increase across begin; cancellation retains the last ID watermark.
class FacialFrameBuffer final {
public:
    explicit FacialFrameBuffer(std::size_t capacity=256);
    void begin(std::uint64_t utterance,std::vector<std::string> channels);
    bool push(std::uint64_t utterance,std::span<const FacialFrame> frames);
    bool finish(std::uint64_t utterance);
    void cancel() noexcept;
    std::vector<float> sample(double sourceSeconds); // Empty before first frame.
    const auto& channels() const { return channels_; }
    std::uint64_t utterance() const { return utterance_; }
    std::size_t size() const { return frames_.size(); }
    bool finished() const { return finished_; }
private:
    std::size_t capacity_;
    std::uint64_t watermark_=0,utterance_=0;
    std::vector<std::string> channels_;
    std::deque<FacialFrame> frames_;
    double lastTime_=-1,sampledTime_=-1;
    bool finished_=false;
};
} // namespace engine
