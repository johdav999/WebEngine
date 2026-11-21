#pragma once

#include "engine/application.hpp"
#include "engine/camera_component.hpp"
#include "engine/platform2d/movement.hpp"
#include "engine/platform2d/sprite_atlas.hpp"

namespace platform2d_example {

inline constexpr engine::InputActionId moveAction = 200, jumpAction = 201, retryAction = 202;
inline constexpr std::array<float, 4> clearColor{.022f, .039f, .070f, 1};

struct LevelState {
    float x = 0, y = 0, z = 0;
    unsigned jumps = 0, lands = 0, respawns = 0;
    bool grounded = false, pickedUp = false, complete = false;
};

class Level final : public engine::Scene {
public:
    Level();
    const engine::CameraComponent& camera() const { return *camera_; }
    engine::CameraComponent& camera() { return *camera_; }
    void readInput(const engine::InputSystem& input);
    void cancelInput();
    void present();
    LevelState state() const;

private:
    class TickActor;
    void fixedStep(float seconds);
    void restart();

    engine::platform2d::SpriteAtlas atlas_;
    engine::platform2d::Movement movement_;
    engine::Actor* player_ = nullptr;
    engine::CharacterMotorComponent* motor_ = nullptr;
    engine::MeshComponent* sprite_ = nullptr;
    engine::MeshComponent* cell_ = nullptr;
    engine::MeshComponent* signal_ = nullptr;
    engine::CameraComponent* camera_ = nullptr;
    std::size_t shownFrame_ = 0;
    bool shownLeft_ = false;
    engine::Vec2 previous_{};
    float axis_ = 0;
    bool jumpPressed_ = false, jumpHeld_ = false, retry_ = false;
    bool pickedUp_ = false, complete_ = false;
    unsigned jumps_ = 0, lands_ = 0, respawns_ = 0;
};

engine::ApplicationFrameCallbacks callbacks(Level& level);
engine::InputPacket action(engine::InputActionId id, unsigned source, float value);

} // namespace platform2d_example
