#pragma once

#include "engine/audio.hpp"
#include "engine/facial_animation.hpp"

namespace engine {

enum class MetaHumanEmotion : std::size_t {
    Neutral, Anger, Sadness, Surprise, Fear, Disgust, Skepticism, Tension, Count
};
std::string_view metaHumanEmotionName(MetaHumanEmotion emotion);
using MetaHumanEmotionWeights = std::array<float, static_cast<std::size_t>(MetaHumanEmotion::Count)>;

struct MetaHumanEmotionKey {
    double time = 0; // Audio source seconds.
    MetaHumanEmotion emotion = MetaHumanEmotion::Neutral;
    float intensity = 0;
};

class MetaHumanEmotionTimeline {
public:
    static constexpr std::size_t maxKeys = 128;
    static constexpr std::size_t maxFileBytes = 64u * 1024;
    explicit MetaHumanEmotionTimeline(std::vector<MetaHumanEmotionKey> keys = {});
    const std::vector<MetaHumanEmotionKey>& keys() const { return keys_; }
    void validateDuration(double duration) const;
    // Insert or replace a marker at the same source time.
    void tag(MetaHumanEmotionKey key, double duration);
    bool remove(double time);
    MetaHumanEmotionWeights sample(double audioSeconds) const;
private:
    std::vector<MetaHumanEmotionKey> keys_;
};

struct MetaHumanDialogueLine {
    std::string id;
    std::string locale;
    unsigned take = 1;
    std::string text;
    std::string audioSha256;
    std::string clipSha256;
    MetaHumanEmotionTimeline emotionTimeline;

    // The parsed identity determines both asset basenames.
    std::string assetStem() const;
};

struct MetaHumanDialoguePerformance {
    static constexpr std::size_t maxAssetBytes = 32u * 1024 * 1024;
    std::shared_ptr<const SoundAsset> audio;
    std::shared_ptr<const FacialAnimationClip> clip;

    // Accepts the PCM16 mono WAV and facial JSON produced by the dialogue baker.
    // Both assets must match the selected catalog entry before either is returned.
    static MetaHumanDialoguePerformance load(const MetaHumanDialogueLine& line,
        std::span<const std::byte> wav, std::span<const std::byte> curves);
};

// The caller owns file I/O, line selection, subtitles and audio voice lifetime.
std::vector<MetaHumanDialogueLine> parseMetaHumanDialogueCatalog(std::string_view json);
// Standalone editable timeline files are bound to one take and its audio digest.
std::string encodeMetaHumanEmotionTimeline(const MetaHumanDialogueLine& line);
MetaHumanEmotionTimeline parseMetaHumanEmotionTimeline(std::string_view json,
    const MetaHumanDialogueLine& line, double duration);

}
