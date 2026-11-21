#pragma once

#include "engine/character_motor_component.hpp"
#include <utility>

namespace engine::platform2d {

enum class Motion { Idle, Run, Rise, Fall, Land };
enum class MovementCue : unsigned { Jump, Land, Step, Respawn };

constexpr unsigned cueMask(MovementCue cue) {
    return 1u << static_cast<unsigned>(cue);
}

struct MovementSettings {
    float maxSpeed = 7.0f;
    float acceleration = 55.0f;
    float braking = 75.0f;
    float airControl = 25.0f;
    float jumpBuffer = 0.12f;
    float minimumAscent = 0.15f;
    float landingDuration = 0.10f;
    float strideDuration = 0.14f;
    float runThreshold = 0.4f;
    void validate() const;
};

// Keep one instance per character. The caller routes input and invokes step()
// once before each motor solve. Movement owns no actor, motor, clock or camera.
class Movement {
public:
    explicit Movement(MovementSettings settings = {});

    // Replace the held input and latch any new press until consumed or expired.
    void command(float axis, bool pressed, bool held);
    // Stop input without changing the last motion, stride or observed cues.
    void cancel(CharacterMotorComponent& motor);
    void reset(CharacterMotorComponent& motor);
    // Teleport to a game-chosen world foot position and clear movement state.
    void respawn(CharacterMotorComponent& motor, Vec3 worldFoot);
    // Read the previous solve and submit horizontal intent for the next one.
    void step(CharacterMotorComponent& motor, float seconds);

    Motion motion() const { return motion_; }
    int facing() const { return facing_; } // -1 left, +1 right
    unsigned runFrame() const { return stride_ >= settings_.strideDuration ? 1u : 0u; }
    unsigned takeCues() { return std::exchange(cues_, 0u); }

private:
    void emit(MovementCue cue) { cues_ |= cueMask(cue); }

    MovementSettings settings_;
    float axis_ = 0;
    float speed_ = 0;
    float buffer_ = 0;
    float ascent_ = 0;
    float landing_ = 0;
    double stride_ = 0;
    bool buffered_ = false;
    bool held_ = false;
    int facing_ = 1;
    Motion motion_ = Motion::Idle;
    unsigned cues_ = 0;
};

} // namespace engine::platform2d
