#pragma once
#include "engine/metahuman.hpp"
#include "engine/metahuman_dialogue.hpp"
#include "engine/audio.hpp"
#include "engine/facial_stream.hpp"
#include "engine/camera_component.hpp"
#include "engine/scene.hpp"

namespace metahuman_studio {
using namespace engine;
std::size_t emotionPresetCount();
std::string_view emotionPresetName(std::size_t index);

enum class CharacterView { Portrait, FullBody, UpperBody };

struct BodyStatus {
    double time=0;
    std::uint64_t poseRevision=0;
    Vec3 headPosition{},headForward{};
    float attachmentError=0,neckFlex=0;
};

class Studio {
public:
    Studio(Scene&,std::unique_ptr<AudioBackend>);
    void loadHead(std::span<const std::byte>);
    void loadBody(std::span<const std::byte>);
    bool supportsBody() const;
    bool hasBody() const { return bool(bodyMesh_); }
    CharacterView characterView() const { return view_; }
    void setCharacterView(CharacterView);
    void setBodyMotion(bool);
    void seekBody(double seconds);
    bool bodyMotion() const { return bodyMotion_; }
    BodyStatus bodyStatus() const;
    void loadSpeech(std::shared_ptr<const SoundAsset>,std::shared_ptr<const FacialAnimationClip>,
                    MetaHumanEmotionTimeline timeline=MetaHumanEmotionTimeline{});
    void play();void stop();void suspend(bool);
    void update(double dt);
    void expect(std::uint64_t);bool receive(std::string_view);
    bool ended() const{return ended_;}
    void expressions(float smile,float blink);
    void setEmotion(std::size_t preset, float intensity);
    void useEmotionTimeline(bool enabled) { timelineEnabled_=enabled; }
    void editEmotionKey(MetaHumanDialogueLine& line, double time, bool remove);
    void importEmotionTimeline(MetaHumanDialogueLine& line, std::string_view json);
    double recordingDuration() const { return sound_?sound_->duration():0; }
    float speechArticulation() const { return speechArticulation_; }
    const MetaHumanEmotionWeights& emotionMix() const { return appliedEmotionMix_; }
    std::size_t emotionPreset() const { return emotionPreset_; }
    float emotionIntensity() const { return emotionIntensity_; }
    void gaze(float horizontal,float vertical,bool enabled);
    void automaticBlink(bool enabled);
    void setHairVisible(bool visible);
    void orbit(float degrees);
    void setHairPhysics(bool enabled);
    void setHairWind(float acceleration);
    CameraComponent* camera;
    AudioSystem audio;
    AudioVoiceId voice;
    std::shared_ptr<const MetaHumanHeadAsset> asset;
    std::shared_ptr<MetaHumanHeadInstance> head;
    double sourceSeconds=0,presentationSeconds=0,evaluationMs=0;
    float smile=0,blink=0,gazeX=0,gazeY=0;
    bool gazeEnabled=false;
    bool hairVisible=true;
    bool hairPhysics=true;
    float hairWind=.2f;
    std::vector<FacialChannelValue> output;
    AudioPlaybackSnapshot snapshot() const{return audio.playbackSnapshot(voice);}
private:
    void replaceEmotionTimeline(MetaHumanDialogueLine& line, MetaHumanEmotionTimeline timeline);
    void updateBodyAttachment();
    void updateBodyPlayback();
    void applyExpressions(const MetaHumanEmotionWeights& weights, bool speaking);
    Scene& scene_;ActorId actor_{};ComponentId keyLight_{},fillLight_{},rimLight_{};
    std::vector<ComponentId> hairComponents_;
    Vec3 portraitCenter_{};float portraitDistance_=1,viewAngle_=0;
    ActorId bodyActor_{};
    ComponentId bodyMesh_{},fittedSkin_{};
    std::size_t headBinding_=0,chestBinding_=0;
    Mat4 headBindingToJoint_=Mat4::identity();
    Mat4 bindHeadJointInverse_=Mat4::identity(),chestBindInverse_=Mat4::identity();
    CharacterView view_=CharacterView::Portrait;
    bool bodyMotion_=true;
    FacialPerformance performance_;
    std::size_t emotionPreset_=0;
    float emotionIntensity_=1;
    MetaHumanEmotionTimeline timeline_;
    MetaHumanEmotionWeights appliedEmotionMix_{};
    float appliedSmile_=0;
    bool timelineEnabled_=true;
    bool speakingExpression_=false;
    class SpeechActivity {
    public:
        void reset(std::uint32_t rate,std::size_t maxFrames);
        void append(std::span<const float> samples,std::uint32_t channels);
        float weightAt(double seconds) const;
    private:
        std::vector<bool> bins_;
        std::uint32_t rate_=1,binFrames_=1,framesInBin_=0;
        double energy_=0;
    };
    static constexpr std::uint32_t maxLiveSeconds_=300;
    SpeechActivity bakedActivity_,liveActivity_;
    float speechArticulation_=0;
    std::shared_ptr<const SoundAsset> sound_;
    std::shared_ptr<const FacialAnimationClip> clip_;
    FacialFrameBuffer incoming_{4096};
    std::uint64_t expected_=0,watermark_=0,audioFrames_=0;
    std::uint32_t sampleRate_=0;
    bool begun_=false,ended_=false,hasFrames_=false,live_=false,suspended_=false;
};
}
