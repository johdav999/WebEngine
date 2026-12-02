#include "engine/platform2d/movement.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace engine::platform2d {

void MovementSettings::validate() const {
    for (const float value : {maxSpeed, acceleration, braking, airControl, jumpBuffer,
                              minimumAscent, landingDuration, strideDuration, runThreshold}) {
        if (!std::isfinite(value) || value < 0)
            throw std::invalid_argument("Platform2D movement settings must be finite and nonnegative");
    }
    if (strideDuration == 0)
        throw std::invalid_argument("Platform2D stride duration must be positive");
}

Movement::Movement(MovementSettings settings) : settings_(settings) {
    settings_.validate();
}

void Movement::command(float axis, bool pressed, bool held) {
    if (!std::isfinite(axis)) throw std::invalid_argument("Nonfinite Platform2D move axis");
    axis_ = std::clamp(axis, -1.0f, 1.0f);
    held_ = held;
    if (pressed) {
        buffered_ = true;
        buffer_ = settings_.jumpBuffer;
    }
}

void Movement::cancel(CharacterMotorComponent& motor) {
    axis_ = speed_ = buffer_ = 0;
    buffered_ = held_ = false;
    motor.stop();
}

void Movement::reset(CharacterMotorComponent& motor) {
    cancel(motor);
    ascent_ = landing_ = 0;
    stride_ = 0;
    facing_ = 1;
    motion_ = Motion::Idle;
    cues_ = 0;
}

void Movement::respawn(CharacterMotorComponent& motor, Vec3 worldFoot) {
    motor.teleport(worldFoot);
    reset(motor);
    emit(MovementCue::Respawn);
}

void Movement::step(CharacterMotorComponent& motor, float seconds) {
    if (!std::isfinite(seconds) || seconds <= 0 || seconds > 0.25f)
        throw std::invalid_argument("Platform2D step must be in (0, 0.25] seconds");
    if (!motor.settings().collisionAware || !motor.owner() || !motor.scene() ||
        !motor.isActiveInHierarchy())
        throw std::logic_error("Platform2D movement requires an active collision-aware motor");

    // Teleport during a jump cut clears the motor's result. Keep the observed
    // solve to drive this tick's presentation and ground/air acceleration.
    const auto result = motor.movementResult();
    float nextAscent = ascent_;
    if (result.jumped) {
        nextAscent = seconds;
    } else if (nextAscent > 0 && nextAscent < settings_.minimumAscent) {
        nextAscent += seconds;
    }
    if (result.grounded || result.hitCeiling || result.velocity.y <= 0) nextAscent = 0;
    if (nextAscent > 0 && nextAscent >= settings_.minimumAscent && !held_) {
        motor.teleport(transformPoint(motor.owner()->worldMatrix(), {}));
        nextAscent = 0;
    }

    const bool jump = result.grounded && buffered_;
    buffer_ = jump ? 0 : std::max(0.0f, buffer_ - seconds);
    buffered_ = buffer_ > 0;
    const float rate = result.grounded
        ? (axis_ == 0 || speed_ * axis_ < 0 ? settings_.braking : settings_.acceleration)
        : settings_.airControl;
    const double target = double(axis_) * settings_.maxSpeed;
    const double maxChange = double(rate) * seconds;
    speed_ = static_cast<float>(speed_ + std::clamp(target - speed_, -maxChange, maxChange));
    if (axis_ != 0) facing_ = axis_ > 0 ? 1 : -1;

    ascent_ = nextAscent;
    if (result.jumped) emit(MovementCue::Jump);
    landing_ = std::max(0.0f, landing_ - seconds);
    if (result.landed) {
        landing_ = settings_.landingDuration;
        emit(MovementCue::Land);
    }
    if (!result.grounded) {
        motion_ = result.velocity.y > 0 ? Motion::Rise : Motion::Fall;
    } else if (landing_ > 0) {
        motion_ = Motion::Land;
    } else {
        motion_ = std::abs(result.velocity.x) > settings_.runThreshold ? Motion::Run : Motion::Idle;
    }
    if (motion_ == Motion::Run) {
        const double elapsed = stride_ + seconds;
        const double period = 2.0 * settings_.strideDuration;
        if ((stride_ < settings_.strideDuration && elapsed >= settings_.strideDuration) ||
            elapsed >= period)
            emit(MovementCue::Step);
        stride_ = std::fmod(elapsed, period);
    } else {
        stride_ = 0;
    }
    motor.submitMovement({{speed_, 0, 0}, jump});
}

} // namespace engine::platform2d
