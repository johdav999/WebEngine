#pragma once
#include "engine/audio.hpp"
#include "engine/facial_animation.hpp"
#include "engine/skeletal_mesh_component.hpp"
#include "engine/camera_component.hpp"
#include "engine/scene.hpp"
#include <optional>

namespace facial_demo {
using namespace engine;
// Application-owned orchestration. Components belong to the supplied scene.
class Demo {
public:
    Demo(Scene&,std::unique_ptr<AudioBackend>);
    ~Demo();
    CameraComponent* camera;
    SkeletalMeshComponent* character;
    FacialAnimationComponent* face;
    AudioSystem audio;
    AudioVoiceId voice;
    std::shared_ptr<const SoundAsset> sound;
    std::shared_ptr<const FacialAnimationClip> clip;
    FacialFrameBuffer incoming{4096};
    std::uint64_t utterance=0;
    double sourceTime=0,peakMorphMs=0;
    bool live=false,suspended=false,preview=false;
    float jawGain=1,smile=0,blink=0,rate=1;
    std::string error;
    void load(std::shared_ptr<const SoundAsset>,std::shared_ptr<const FacialAnimationClip>);
    void replaceModel(std::shared_ptr<const Mesh>, bool portrait = false);
    float morphWeight(std::string_view target) const;
    void mapping(float gain);
    void mapChannel(std::string target,std::string source,float scale=1);
    void expressions(float smile,float blink);
    void play(double offset=0,bool activate=true);
    void stop();
    void suspend(bool);
    void previewAt(double);
    void update(double delta);
    void startLive(std::uint64_t,std::vector<std::string>,std::uint32_t sampleRate);
    bool appendAudio(std::uint64_t id,std::uint64_t firstFrame,std::span<const float>);
    void endLive(std::uint64_t);
    AudioPlaybackSnapshot snapshot() const {return audio.playbackSnapshot(voice);}
private:
    void clearSpeech();
    void constrainMouthClosure();
    std::span<const std::string> sourceChannels() const;
    Scene& scene_;
    std::map<std::string,std::pair<std::string,float>,std::less<>> channelOverrides_;
    std::optional<std::pair<std::size_t,std::vector<std::size_t>>> mouthClosureTargets_;
};
std::shared_ptr<const Mesh> makeCharacter();
std::shared_ptr<const SoundAsset> pcm16(std::span<const std::byte>,std::uint32_t rate=24000);
}
