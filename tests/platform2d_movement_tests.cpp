#include "engine/platform2d/contact.hpp"
#include "engine/platform2d/movement.hpp"

#include "engine/collider_component.hpp"
#include "engine/physics.hpp"
#include "engine/scene.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace engine;
using namespace engine::platform2d;

constexpr float stepTime = 1.0f / 60.0f;

void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void near(float actual, float expected, float tolerance, const char* message) {
    check(std::isfinite(actual) && std::abs(actual - expected) <= tolerance, message);
}

template<class Error, class Function>
void rejects(Function call, const char* message) {
    try {
        call();
    } catch (const Error&) {
        return;
    }
    throw std::runtime_error(message);
}

Actor& makeFloor(Scene& scene, BodyMotion mode) {
    auto& floor = scene.spawn("floor");
    floor.transform.position = {0, -0.5f, 0};
    RigidBodySettings body;
    body.motion = mode;
    floor.addComponent<RigidBodyComponent>("body", body);
    floor.addComponent<ColliderComponent>("collider", CollisionShape::box({25, 0.5f, 2}));
    return floor;
}

CharacterMotorComponent& makeMotor(Scene& scene, float y) {
    auto& player = scene.spawn("player");
    player.transform.position.y = y;
    CharacterMotorSettings settings;
    settings.radius = 0.28f;
    settings.halfHeight = 0.28f;
    settings.jumpSpeed = 10.0f;
    settings.gravity = 24.0f;
    return player.addComponent<CharacterMotorComponent>("motor", settings);
}

struct Level {
    Scene scene;
    Actor& floor;
    CharacterMotorComponent& motor;
    Movement movement;

    explicit Level(float y = 0, MovementSettings settings = {},
                   BodyMotion floorMotion = BodyMotion::Static)
        : floor(makeFloor(scene, floorMotion)), motor(makeMotor(scene, y)), movement(settings) {}

    void tick(int count = 1) {
        for (int i = 0; i < count; ++i) {
            movement.step(motor, stepTime);
            scene.fixedUpdate(stepTime);
        }
    }

    Vec3 feet() const { return motor.owner()->transform.position; }
};

void runAndReset() {
    Level level;
    auto& movement = level.movement;
    level.tick(12);
    check(movement.motion() == Motion::Idle && level.motor.movementResult().grounded,
          "Standing on the floor reports grounded idle");
    movement.takeCues();

    movement.command(2.0f, false, false);
    level.tick();
    near(level.motor.movementCommand().velocity.x, 55.0f * stepTime, 0.001f,
         "A clamped axis uses the configured ground acceleration");
    bool sawFirst = false;
    bool sawSecond = false;
    unsigned cues = 0;
    for (int i = 0; i < 30; ++i) {
        level.tick();
        sawFirst |= movement.runFrame() == 0;
        sawSecond |= movement.runFrame() == 1;
        cues |= movement.takeCues();
    }
    check(movement.motion() == Motion::Run && movement.facing() == 1 &&
          sawFirst && sawSecond && (cues & cueMask(MovementCue::Step)),
          "Solved running advances both stride frames and emits a footstep");
    near(level.motor.movementCommand().velocity.x, 7.0f, 0.001f, "Run reaches the speed cap");

    movement.command(-1.0f, false, false);
    level.tick();
    check(movement.facing() == -1, "Leftward input faces left");
    near(level.motor.movementCommand().velocity.x, 7.0f - 75.0f * stepTime, 0.001f,
         "Reversing uses the stronger ground braking rate");

    movement.command(-1.0f, true, true);
    movement.cancel(level.motor);
    level.tick();
    check(!level.motor.movementResult().jumped &&
          level.motor.movementCommand().velocity.x == 0, "Cancellation clears held and queued input");
    movement.respawn(level.motor, {4, 1, 0});
    near(level.feet().x, 4, 0.001f, "Respawn accepts a world foot position");
    near(level.feet().y, 1, 0.001f, "Respawn restores the supplied vertical position");
    check(movement.facing() == 1 && movement.motion() == Motion::Idle &&
          movement.takeCues() == cueMask(MovementCue::Respawn) && movement.takeCues() == 0,
          "Respawn resets movement and publishes an independently consumed cue");
}

float jumpApex(bool hold) {
    Level level;
    level.tick(12);
    level.movement.takeCues();
    level.movement.command(0, true, hold);
    level.movement.command(0, false, hold);
    float apex = 0;
    bool rise = false;
    bool fall = false;
    bool land = false;
    int jumps = 0;
    unsigned cues = 0;
    for (int i = 0; i < 100; ++i) {
        level.tick();
        jumps += level.motor.movementResult().jumped;
        rise |= level.movement.motion() == Motion::Rise;
        fall |= level.movement.motion() == Motion::Fall;
        land |= level.movement.motion() == Motion::Land;
        apex = std::max(apex, level.feet().y);
        cues |= level.movement.takeCues();
    }
    check(jumps == 1 && rise && fall && land && level.motor.movementResult().grounded,
          "One press survives host updates and produces one complete jump");
    check((cues & cueMask(MovementCue::Jump)) && (cues & cueMask(MovementCue::Land)),
          "Jump and land cues come from solved motor contacts");
    return apex;
}

void bufferedJumps() {
    const float tap = jumpApex(false);
    const float full = jumpApex(true);
    check(tap > 0.9f && full > tap + 0.4f, "A held jump rises above a released jump");

    Level immediate(0, {.jumpBuffer = 0});
    immediate.tick(3);
    immediate.movement.command(0, true, true);
    immediate.tick();
    check(immediate.motor.movementResult().jumped, "A zero buffer still accepts a grounded edge");

    Level incoming(1.0f);
    for (int i = 0; i < 40 && incoming.feet().y > 0.36f; ++i) incoming.tick();
    check(incoming.feet().y > 0 && !incoming.motor.movementResult().grounded,
          "Buffer test presses before reaching support");
    incoming.movement.command(0, true, true);
    bool landedFirst = false;
    bool jumped = false;
    for (int i = 0; i < 10; ++i) {
        incoming.tick();
        if (incoming.motor.movementResult().jumped) {
            jumped = true;
            break;
        }
        landedFirst |= incoming.motor.movementResult().landed;
    }
    check(landedFirst && jumped, "A buffered press launches only after the motor reaches support");

    Level expired(4.0f);
    expired.movement.command(0, true, true);
    for (int i = 0; i < 90; ++i) {
        expired.tick();
        check(!expired.motor.movementResult().jumped, "An old press cannot launch on a later landing");
    }
    check(expired.motor.movementResult().grounded, "The expired-buffer case reaches the floor");
}

void ridingAndValidation() {
    Level level(0, {}, BodyMotion::Kinematic);
    level.tick(8);
    auto& body = *level.floor.getComponent<RigidBodyComponent>();
    for (int i = 0; i < 20; ++i) {
        auto pose = level.floor.transform;
        pose.position.x += 0.02f;
        body.moveKinematic(pose);
        level.tick();
    }
    check(level.feet().x > 0.3f && level.motor.movementResult().grounded &&
          level.motor.movementCommand().velocity.x == 0,
          "The existing motor carries the player with its kinematic support");
    near(level.feet().z, 0, 0.001f, "X-only movement preserves depth in the planar fixture");
    const float nan = std::numeric_limits<float>::quiet_NaN();
    rejects<std::invalid_argument>([&] { (void)Movement({.strideDuration = 0}); },
                                   "A zero stride period is rejected");
    rejects<std::invalid_argument>([&] { level.movement.step(level.motor, 0.5f); },
                                   "Oversized steps are rejected");
    level.movement.command(-1, false, false);
    rejects<std::invalid_argument>([&] { level.movement.command(nan, true, true); },
                                   "Nonfinite input is rejected");
    rejects<std::invalid_argument>([&] { level.movement.respawn(level.motor, {nan, 0, 0}); },
                                   "Nonfinite respawn poses are rejected");
    level.tick();
    check(level.movement.facing() == -1 && !level.motor.movementResult().jumped,
          "Invalid input and respawn preserve the previous accepted input");

    CharacterMotorComponent detached;
    rejects<std::logic_error>([&] { level.movement.step(detached, stepTime); },
                               "A detached motor cannot be stepped");
}

void contacts() {
    const Bounds target{{-1, -1}, {1, 1}};
    near(firstContact({-3, 0}, {3, 0}, target).value_or(-1), 1.0f / 3.0f, 0.0001f,
         "A fast segment crosses a static target");
    check(firstContact({0, 0}, {0, 0}, target) == 0.0f,
          "A stationary point inside starts in contact");
    check(firstContact({-2, 1}, {-1, 1}, target) == 1.0f,
          "A contact at the right endpoint and on the target edge is inclusive");
    check(!firstContact({-3, 2}, {3, 2}, target), "A parallel segment outside misses");
    check(!firstContact({-3, 0}, {-2, 0}, target), "A segment moving toward a target can end before it");
    // The player stays at x=0 while a target moves from x=-3 to x=+3.
    near(firstContact({3, 0}, {-3, 0}, target).value_or(-1), 1.0f / 3.0f, 0.0001f,
         "Relative endpoints detect a moving target");
    const float limit = std::numeric_limits<float>::max();
    near(firstContact({-limit, 0}, {limit, 0}, target).value_or(-1), 0.5f, 0.0001f,
         "Finite extreme segment coordinates do not overflow the clip");
    rejects<std::invalid_argument>([&] { (void)firstContact({0, 0}, {1, 0}, {{1, -1}, {-1, 1}}); },
                                   "Inverted bounds are rejected");
}
} // namespace

int main() try {
    runAndReset();
    bufferedJumps();
    ridingAndValidation();
    contacts();
    std::cout << "Platform2D movement and swept contact checks passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "Platform2D movement check failed: " << error.what() << '\n';
    return 1;
}
