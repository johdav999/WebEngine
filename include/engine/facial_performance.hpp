#pragma once
#include "engine/facial_animation.hpp"
#include <optional>

namespace engine {
enum class FacialBlinkOwner { Source, Procedural, Disabled };
struct FacialGazeSettings {
    // Head-local meters. +right is the character's right, +forward looks ahead.
    Vec3 leftEye{-.032f,0,0},rightEye{.032f,0,0};
    Vec3 right{1,0,0},up{0,1,0},forward{0,0,1};
    float horizontalLimit=.6f,verticalLimit=.45f,convergenceLimit=.35f;
    float minimumForwardDistance=.2f,responseSeconds=.06f;
};
struct FacialPerformanceSettings {
    FacialGazeSettings gaze;
    FacialBlinkOwner blinkOwner=FacialBlinkOwner::Source;
    double blinkInterval=3.8,blinkDuration=.18,blinkPhase=0;
};
// Caller-owned presentation composer. Owns no scene, audio, IO or ticking clock.
// Speech values must already be sampled using the audio source cursor. The
// presentation clock continues through silence; reset before seeking backwards.
// Outputs use initial-capital channel names (jawOpen -> JawOpen), clamped [0,1].
// One caller publishes the combined output, never independent mesh writers.
class FacialPerformance final {
public:
    explicit FacialPerformance(const FacialPerformanceSettings& settings={});
    void configure(const FacialPerformanceSettings&); // Validates before replacing; resets time/gaze.
    const FacialPerformanceSettings& settings() const { return settings_; }
    void setExpressions(std::vector<FacialExpression>); // Stable priority, explicit masks.
    const auto& expressions() const { return expressions_; }
    std::vector<FacialChannelValue> sample(double presentationSeconds,
        std::span<const FacialChannelValue> speech={},float speechWeight=1,
        std::optional<Vec3> headLocalGazeTarget={},std::optional<float> blinkOverride={});
    // Retains settings and expressions. No target means source look controls pass through.
    void reset() noexcept;
private:
    FacialPerformanceSettings settings_;
    std::vector<FacialExpression> expressions_;
    double previousSeconds_=-1;
    std::array<float,4> gazeAngles_{}; // left yaw/pitch, right yaw/pitch
};
} // namespace engine
