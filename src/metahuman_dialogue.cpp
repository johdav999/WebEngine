#include "engine/metahuman_dialogue.hpp"
#include "material_delivery.hpp"

#include <iomanip>
#include <locale>
#include <set>
#include <sstream>

namespace engine {
namespace {
using material_delivery::Json;

void require(bool valid, const char* message) {
    if (!valid) throw std::invalid_argument(std::string("MetaHuman dialogue: ") + message);
}

bool alphanumeric(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

bool validLocale(std::string_view locale) {
    if (locale.empty() || locale.size() > 32) return false;
    while (true) {
        const auto separator = locale.find('-');
        const auto part = locale.substr(0, separator);
        if (part.empty() || part.size() > 8 || !std::all_of(part.begin(), part.end(), alphanumeric))
            return false;
        if (separator == std::string_view::npos) return true;
        locale.remove_prefix(separator + 1);
    }
}

std::string digest(const Json& value) {
    const auto hash = value.text();
    require(hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string_view::npos,
            "invalid SHA-256");
    return std::string(hash);
}

void keys(const Json& object, std::initializer_list<std::string_view> allowed) {
    require(object.type == Json::Type::Object, "expected a catalog object");
    for (const auto& field : object.object)
        require(std::find(allowed.begin(), allowed.end(), field.first) != allowed.end(),
                "unknown catalog field");
}

constexpr std::array<std::string_view, 8> emotionNames{
    "Neutral", "Anger", "Sadness", "Surprise", "Fear", "Disgust", "Skepticism", "Tension"
};
static_assert(emotionNames.size() == static_cast<std::size_t>(MetaHumanEmotion::Count));

void validateKey(const MetaHumanEmotionKey& key) {
    require(std::isfinite(key.time) && key.time >= 0 && key.time <= 300, "invalid emotion key time");
    require(static_cast<std::size_t>(key.emotion) < emotionNames.size(), "unknown emotion preset");
    require(std::isfinite(key.intensity) && key.intensity >= 0 && key.intensity <= 1,
            "emotion intensity must be in [0,1]");
}

MetaHumanEmotionTimeline readTimeline(const Json& array) {
    require(array.type == Json::Type::Array && array.array.size() <= MetaHumanEmotionTimeline::maxKeys,
            "invalid emotion timeline size");
    std::vector<MetaHumanEmotionKey> result;
    for (const auto& item : array.array) {
        keys(item, {"time", "preset", "intensity"});
        const auto name = item.at("preset").text();
        const auto preset = std::find(emotionNames.begin(), emotionNames.end(), name);
        require(preset != emotionNames.end(), "unknown emotion preset");
        const double intensity = item.at("intensity").value();
        require(intensity >= 0 && intensity <= 1, "emotion intensity must be in [0,1]");
        result.push_back({item.at("time").value(), MetaHumanEmotion(preset - emotionNames.begin()), float(intensity)});
    }
    return MetaHumanEmotionTimeline(std::move(result));
}

std::string displayText(const Json& value, std::size_t limit) {
    const auto content = value.text();
    require(!content.empty() && content.size() <= limit &&
            std::none_of(content.begin(), content.end(), [](unsigned char c) { return c < 32 || c == 127; }),
            "invalid display text");
    return std::string(content);
}

std::uint32_t littleEndian(std::span<const std::byte> bytes) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i)
        value |= std::to_integer<std::uint32_t>(bytes[i]) << (8 * i);
    return value;
}

std::shared_ptr<const SoundAsset> decodeBakedWav(std::span<const std::byte> wav, double clipDuration) {
    // The baker emits the canonical 44-byte RIFF PCM header on both platforms.
    require(wav.size() > 44, "truncated WAV");
    const auto tag = [&](std::size_t offset) { return material_delivery::bytesText(wav.subspan(offset, 4)); };
    const auto field = [&](std::size_t offset, std::size_t width = 4) {
        return littleEndian(wav.subspan(offset, width));
    };
    require(tag(0) == "RIFF" && field(4) == wav.size() - 8 && tag(8) == "WAVE" &&
            tag(12) == "fmt " && field(16) == 16 && field(20, 2) == 1 &&
            field(22, 2) == 1 && field(32, 2) == 2 && field(34, 2) == 16 &&
            tag(36) == "data" && field(40) == wav.size() - 44 && field(40) % 2 == 0,
            "expected baked mono PCM16 WAV");
    const auto rate = field(24);
    require(rate >= 8000 && rate <= 48000 && field(28) == rate * 2, "invalid WAV sample rate");
    const auto frameCount = field(40) / 2;
    const double duration = double(frameCount) / rate;
    require(duration <= 300 && clipDuration >= duration - 1.0 / rate &&
            clipDuration <= duration + 1.0 / 30 + 1.0 / rate,
            "facial and audio durations do not match");
    std::vector<float> samples(frameCount);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto bits = field(44 + 2 * i, 2);
        const int sample = int(bits) - (bits >= 32768 ? 65536 : 0);
        samples[i] = float(sample) / 32768.f;
    }
    return SoundAsset::create(rate, 1, samples);
}
}

std::string_view metaHumanEmotionName(MetaHumanEmotion emotion) {
    const auto index = static_cast<std::size_t>(emotion);
    require(index < emotionNames.size(), "unknown emotion preset");
    return emotionNames[index];
}

MetaHumanEmotionTimeline::MetaHumanEmotionTimeline(std::vector<MetaHumanEmotionKey> keys)
    : keys_(std::move(keys)) {
    require(keys_.size() <= maxKeys, "too many emotion keys");
    double previous = -1;
    for (const auto& key : keys_) {
        validateKey(key);
        require(key.time > previous, "emotion keys must be ordered and unique");
        previous = key.time;
    }
}

void MetaHumanEmotionTimeline::validateDuration(double duration) const {
    require(std::isfinite(duration) && duration >= 0 && duration <= 300, "invalid audio duration");
    require(keys_.empty() || keys_.back().time <= duration, "emotion key falls after the audio endpoint");
}

void MetaHumanEmotionTimeline::tag(MetaHumanEmotionKey key, double duration) {
    validateKey(key);
    validateDuration(duration);
    require(key.time <= duration, "emotion key falls after the audio endpoint");
    auto next = std::lower_bound(keys_.begin(), keys_.end(), key.time,
        [](const auto& entry, double time) { return entry.time < time; });
    if (next != keys_.end() && next->time == key.time) {
        *next = key;
    } else {
        require(keys_.size() < maxKeys, "too many emotion keys");
        keys_.insert(next, key);
    }
}

bool MetaHumanEmotionTimeline::remove(double time) {
    auto key = std::find_if(keys_.begin(), keys_.end(), [time](const auto& entry) { return entry.time == time; });
    if (key == keys_.end()) return false;
    keys_.erase(key);
    return true;
}

MetaHumanEmotionWeights MetaHumanEmotionTimeline::sample(double audioSeconds) const {
    require(std::isfinite(audioSeconds) && audioSeconds >= 0, "invalid emotion sample time");
    MetaHumanEmotionWeights result{};
    if (keys_.empty()) return result;
    const auto next = std::upper_bound(keys_.begin(), keys_.end(), audioSeconds,
        [](double time, const auto& key) { return time < key.time; });
    const MetaHumanEmotionKey neutral{};
    const auto& from = next == keys_.begin() ? neutral : *(next - 1);
    const auto add = [&](const MetaHumanEmotionKey& key, double weight) {
        if (key.emotion != MetaHumanEmotion::Neutral)
            result[static_cast<std::size_t>(key.emotion)] += float(weight * key.intensity);
    };
    if (next == keys_.end()) {
        add(from, 1);
    } else {
        const double t = (audioSeconds - from.time) / (next->time - from.time);
        const double eased = t * t * (3 - 2 * t);
        add(from, 1 - eased);
        add(*next, eased);
    }
    return result;
}

std::string MetaHumanDialogueLine::assetStem() const {
    require(!id.empty() && id.size() <= 64 && alphanumeric(id.front()) &&
            std::all_of(id.begin(), id.end(), [](char c) { return alphanumeric(c) || c == '_' || c == '-'; }) &&
            validLocale(locale) && take >= 1 && take <= 9999, "invalid line identity");
    return "line-" + id + "." + locale + "." + std::to_string(take);
}

std::vector<MetaHumanDialogueLine> parseMetaHumanDialogueCatalog(std::string_view json) {
    require(json.size() <= 512u * 1024, "catalog exceeds 512 KiB");
    const auto root = material_delivery::Parser(json).parse();
    keys(root, {"version", "model", "configSha256", "emotionsSha256", "lines"});
    require(root.at("version").value() == 1, "unsupported catalog version");
    displayText(root.at("model"), 128);
    if (const auto* config = root.find("configSha256")) digest(*config);
    if (const auto* emotions = root.find("emotionsSha256")) digest(*emotions);

    const auto& items = root.at("lines");
    require(items.type == Json::Type::Array && !items.array.empty() && items.array.size() <= 256,
            "catalog must contain 1 to 256 lines");
    std::set<std::string> identities;
    std::vector<MetaHumanDialogueLine> lines;
    lines.reserve(items.array.size());
    for (const auto& item : items.array) {
        keys(item, {"id", "locale", "take", "text", "sourceSha256", "audioSha256", "clipSha256", "emotionTimeline"});
        const double take = item.at("take").value();
        require(take >= 1 && take <= 9999 && std::floor(take) == take, "invalid take number");
        digest(item.at("sourceSha256"));
        MetaHumanDialogueLine line{std::string(item.at("id").text()), std::string(item.at("locale").text()),
                                   unsigned(take), displayText(item.at("text"), 512),
                                   digest(item.at("audioSha256")), digest(item.at("clipSha256")),
                                   MetaHumanEmotionTimeline{}};
        if (const auto* timeline = item.find("emotionTimeline")) line.emotionTimeline = readTimeline(*timeline);
        require(identities.insert(line.assetStem()).second, "duplicate line, locale and take");
        lines.push_back(std::move(line));
    }
    return lines;
}

MetaHumanDialoguePerformance MetaHumanDialoguePerformance::load(const MetaHumanDialogueLine& line,
    std::span<const std::byte> wav, std::span<const std::byte> curves) {
    require(!wav.empty() && wav.size() <= maxAssetBytes && !curves.empty() && curves.size() <= maxAssetBytes,
            "invalid WAV or facial clip size");
    require(material_delivery::sha256(wav) == line.audioSha256 &&
            material_delivery::sha256(curves) == line.clipSha256, "dialogue pair does not match catalog");
    auto clip = FacialAnimationClip::fromJson(material_delivery::bytesText(curves));
    auto audio = decodeBakedWav(wav, clip->duration());
    line.emotionTimeline.validateDuration(audio->duration());
    return {std::move(audio), std::move(clip)};
}

std::string encodeMetaHumanEmotionTimeline(const MetaHumanDialogueLine& line) {
    require(line.audioSha256.size() == 64 && line.audioSha256.find_first_not_of("0123456789abcdef") ==
            std::string::npos, "invalid audio SHA-256");
    std::ostringstream result;
    result.imbue(std::locale::classic());
    result << "{\n  \"version\": 1,\n  \"line\": \"" << line.assetStem()
           << "\",\n  \"audioSha256\": \"" << line.audioSha256 << "\",\n  \"emotionTimeline\": [";
    bool first = true;
    for (const auto& key : line.emotionTimeline.keys()) {
        if (!first) result << ',';
        first = false;
        result << "\n    {\"time\": " << std::setprecision(17) << key.time << ", \"preset\": \""
               << metaHumanEmotionName(key.emotion) << "\", \"intensity\": " << std::setprecision(9)
               << key.intensity << '}';
    }
    result << "\n  ]\n}\n";
    return result.str();
}

MetaHumanEmotionTimeline parseMetaHumanEmotionTimeline(std::string_view json,
    const MetaHumanDialogueLine& line, double duration) {
    require(json.size() <= MetaHumanEmotionTimeline::maxFileBytes, "emotion timeline file exceeds 64 KiB");
    const auto root = material_delivery::Parser(json).parse();
    keys(root, {"version", "line", "audioSha256", "emotionTimeline"});
    require(root.at("version").value() == 1, "unsupported emotion timeline version");
    require(root.at("line").text() == line.assetStem() && digest(root.at("audioSha256")) == line.audioSha256,
            "emotion timeline belongs to a different dialogue take");
    auto timeline = readTimeline(root.at("emotionTimeline"));
    timeline.validateDuration(duration);
    return timeline;
}
}
