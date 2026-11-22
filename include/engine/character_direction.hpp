#pragma once

#include "engine/math.hpp"
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace engine {

// Clip duration in seconds. A walking clip carries cumulative forward metres;
// a stepped turn carries cumulative yaw radians. Samples are uniformly spaced.
struct DirectionMotion {
    double duration = 0;
    std::vector<float> travel;
};
struct DirectionBindings {
    std::map<std::string, Vec2, std::less<>> marks; // World X,Z stage marks.
    std::map<std::string, DirectionMotion, std::less<>> motions;
};

enum class DirectionMode { Route, Braking, Held, Resuming };
struct DirectionFrame {
    // String views refer to the immutable score held by this player.
    std::string_view clip, focus, framing;
    double time = 0;
    Vec2 position{};
    float yaw = 0; // Forward is local -Z.
    DirectionMode mode = DirectionMode::Route;
    bool loop = false;
};

// An interruptible, repeating stage route and named event performances.
// The game owns event meanings, walkable stage marks, actor and rig, attention
// target bindings, ground projection, presentation clocks and save policy.
class CharacterDirectionPlayer {
public:
    static CharacterDirectionPlayer load(std::string_view score, DirectionBindings bindings);
    bool hasCue(std::string_view event) const;
    void trigger(std::string_view event);
    void dismiss();           // A finish-on-dismiss cue continues to its end.
    void cancel();            // Cancel even a finish-on-dismiss performance.
    bool performing() const;
    void advance(double delta, bool hold, bool speaking=false, double speechSeconds=0);
    const DirectionFrame& frame() const { return frame_; }
private:
    struct Score;
    explicit CharacterDirectionPlayer(std::shared_ptr<const Score>);
    void advanceRoute(double seconds);
    void sampleRoute();
    void sampleHold(double seconds, bool speaking, double speechSeconds);
    std::shared_ptr<const Score> score_;
    DirectionFrame frame_;
    std::size_t step_ = 0, cue_ = 0, gesture_ = 0;
    bool hasEvent_ = false, dismissed_ = false;
    double routeTime_ = 0, cueTime_ = 0, holdTime_ = 0, pace_ = 1;
};
}
