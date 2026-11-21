#include "level.hpp"
#include "engine/collider_component.hpp"
#include "engine/mesh_component.hpp"
#include "engine/platform2d/contact.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace platform2d_example {
namespace {
using namespace engine;
using namespace engine::platform2d;

constexpr Vec3 start{-6.f, .08f, 0.f};
constexpr Bounds cellBounds{{1.95f, 1.15f}, {3.15f, 2.45f}};
constexpr Bounds exitBounds{{6.9f, .30f}, {8.2f, 1.45f}};

using Color = std::array<std::uint8_t, 4>;

std::shared_ptr<const Texture> runnerAtlas() {
    constexpr unsigned width = 24, height = 32, frames = 6;
    auto texture = std::make_shared<Texture>();
    texture->name = "Signal Run sample sprite";
    texture->width = frames * width;
    texture->height = height;
    texture->wrapU = texture->wrapV = TextureWrap::Clamp;
    texture->pixels.resize(texture->width * height * 4);
    for(unsigned frame = 0; frame < frames; ++frame) {
        const auto rect = [&](unsigned left, unsigned top, unsigned right, unsigned bottom, Color color) {
            for(unsigned y = top; y < bottom; ++y)
                for(unsigned x = left; x < right; ++x) {
                    const auto pixel = (y * texture->width + frame * width + x) * 4;
                    std::copy(color.begin(), color.end(), texture->pixels.begin() + pixel);
                }
        };
        const unsigned crouch = frame == 5 ? 3 : 0;
        const Color coat{25, 173, 155, 255}, edge{17, 91, 103, 255}, visor{255, 222, 113, 255};
        const Color boots{16, 51, 79, 255}, pale{159, 255, 223, 255};
        rect(5, 5 + crouch, 18, 19 + crouch, edge);
        rect(7, 3 + crouch, 16, 6 + crouch, edge);
        rect(6, 6 + crouch, 18, 16 + crouch, coat);
        rect(11, 8 + crouch, 20, 13 + crouch, visor);
        rect(11, 8 + crouch, 18, 9 + crouch, pale);
        rect(7, 16 + crouch, 17, 25 + crouch, coat);
        rect(4, 17 + crouch, 8, 24 + crouch, edge);
        rect(6, 24 + crouch, 18, 26 + crouch, edge);
        if(frame == 1 || frame == 2) {
            rect(6, 25, 10, 30, boots);
            rect(frame == 1 ? 14 : 16, 25, frame == 1 ? 19 : 21, 28, boots);
        } else if(frame == 3 || frame == 4) {
            rect(8, 25, 12, 29, boots);
            rect(14, 24, 19, 27, boots);
        } else {
            rect(7, 26 + crouch, 11, 31, boots);
            rect(13, 26 + crouch, 18, 31, boots);
        }
    }
    return texture;
}

std::shared_ptr<const Mesh> quad() {
    auto mesh = std::make_shared<Mesh>();
    mesh->vertices = {{{-.5f, -.5f, 0}, {0, 0, 1}, {0, 1}},
                      {{ .5f, -.5f, 0}, {0, 0, 1}, {1, 1}},
                      {{ .5f,  .5f, 0}, {0, 0, 1}, {1, 0}},
                      {{-.5f,  .5f, 0}, {0, 0, 1}, {0, 0}}};
    mesh->indices = {0, 1, 2, 0, 2, 3};
    return mesh;
}

MeshComponent& rectangle(Node& parent, const std::shared_ptr<const Mesh>& mesh,
                         const char* name, Vec3 position, Vec2 size, Vec3 color) {
    auto& object = parent.addChild<MeshComponent>(name, mesh);
    object.transform.position = position;
    object.transform.scale = {size.x, size.y, 1};
    object.color = color;
    object.castsShadow = false;
    MaterialInstance material;
    material.shader = MaterialShader::Unlit;
    object.setMaterial(0, material);
    return object;
}

void deck(Scene& scene, const std::shared_ptr<const Mesh>& mesh, float from, float to, float y) {
    const float width = to - from;
    auto& actor = scene.spawn("Platform");
    actor.transform.position = {(from + to) / 2, y - .35f, 0};
    actor.addComponent<ColliderComponent>("Solid deck", CollisionShape::box({width / 2, .35f, .9f}));
    RigidBodySettings body;
    body.motion = BodyMotion::Static;
    actor.addComponent<RigidBodyComponent>("Ground body", body);
    rectangle(actor, mesh, "Steel deck", {0, 0, -.2f}, {width, .7f}, {.035f, .080f, .135f});
    rectangle(actor, mesh, "Lit edge", {0, .28f, -.1f}, {width, .14f}, {.13f, .42f, .53f});
    for(float x = 1; x + 1 < width; x += 1.35f)
        rectangle(actor, mesh, "Deck joint", {x - width / 2, -.12f, -.09f}, {.06f, .4f},
                  {.06f, .15f, .21f});
}

std::size_t spriteFrame(const Movement& movement) {
    switch(movement.motion()) {
    case Motion::Idle: return 0;
    case Motion::Run: return 1 + movement.runFrame();
    case Motion::Rise: return 3;
    case Motion::Fall: return 4;
    case Motion::Land: return 5;
    }
    return 0;
}
} // namespace

class Level::TickActor final : public Actor {
public:
    explicit TickActor(Level& level) : Actor("Runner"), level_(level) { setTickEnabled(true); }
protected:
    void fixedTick(double seconds) override { level_.fixedStep(float(seconds)); }
private:
    Level& level_;
};

Level::Level()
    : Scene("Signal Run"), atlas_(runnerAtlas(), {6, 1, 24, 32, {12, 31}, 28}),
      previous_{start.x, start.y} {
    const auto shape = quad();
    rectangle(*this, shape, "Sky band", {0, 1.7f, -6}, {40, 4.2f}, {.027f, .073f, .132f});
    rectangle(*this, shape, "Horizon", {0, .16f, -5}, {40, .12f}, {.10f, .24f, .34f});
    for(int i = 0; i < 10; ++i) {
        const auto x = float(i) * 2.3f - 10.1f;
        const float height = .7f + .28f * float((i * 3) % 5);
        rectangle(*this, shape, "Distant station", {x, height / 2, -4}, {1.6f, height},
                  {.056f, .14f, .23f});
        rectangle(*this, shape, "Station light", {x, height - .2f, -3.9f}, {.16f, .08f},
                  {.30f, .38f, .22f});
    }
    deck(*this, shape, -8.7f, 1.2f, 0);
    deck(*this, shape, 3.75f, 9.0f, .35f);
    rectangle(*this, shape, "Drop zone", {2.48f, -1.3f, -1.1f}, {2.5f, .23f}, {.74f, .16f, .10f});
    cell_ = &rectangle(*this, shape, "Signal cell", {2.57f, 1.91f, .1f}, {.4f, .4f},
                       {1.f, .76f, .16f});
    cell_->transform.rotation.z = pi / 4;
    rectangle(*this, shape, "Mast", {7.4f, 1.32f, -.25f}, {.23f, 1.95f}, {.13f, .32f, .44f});
    auto& frame = rectangle(*this, shape, "Beacon frame", {7.4f, 2.30f, -.2f}, {.78f, .78f},
                            {.10f, .26f, .34f});
    frame.transform.rotation.z = pi / 4;
    signal_ = &rectangle(*this, shape, "Beacon light", {7.4f, 2.30f, -.1f}, {.44f, .44f},
                         {.36f, .17f, .10f});
    signal_->transform.rotation.z = pi / 4;

    player_ = &spawn<TickActor>(*this);
    player_->transform.position = start;
    CharacterMotorSettings motorSettings;
    motorSettings.radius = .28f;
    motorSettings.halfHeight = .28f;
    motorSettings.jumpSpeed = 10;
    motorSettings.gravity = 24;
    motorSettings.stepHeight = .12f;
    motorSettings.groundSnapDistance = .14f;
    motor_ = &player_->addComponent<CharacterMotorComponent>("Runner motor", motorSettings);
    sprite_ = &player_->addComponent<MeshComponent>("Runner sprite", atlas_.mesh());
    sprite_->transform.position.z = .28f;
    sprite_->castsShadow = false;
    sprite_->color = {1, 1, 1};
    present();

    camera_ = &spawn("Camera mount").addComponent<CameraComponent>("Side view");
    camera_->transform.position = {.13f, 1.5f, 16.f};
    camera_->lookAt({.13f, 1.5f, 0});
    camera_->setOrthographic(10.f, .1f, 40.f);
}

void Level::readInput(const InputSystem& input) {
    axis_ = input.action(moveAction).value.x;
    const auto& jump = input.action(jumpAction);
    jumpPressed_ |= jump.pressed;
    jumpHeld_ = jump.held;
    retry_ |= input.action(retryAction).pressed;
}

void Level::cancelInput() {
    axis_ = 0;
    jumpPressed_ = jumpHeld_ = retry_ = false;
    movement_.cancel(*motor_);
}

void Level::restart() {
    movement_.respawn(*motor_, start);
    previous_ = {start.x, start.y};
    pickedUp_ = complete_ = false;
}

void Level::fixedStep(float seconds) {
    const auto foot = player_->transform.position;
    const Vec2 current{foot.x, foot.y};
    if(std::exchange(retry_, false) || foot.y < -2.25f || std::abs(foot.x) > 9.5f) {
        restart();
        jumpPressed_ = false;
    } else {
        const Vec2 previousTorso{previous_.x, previous_.y + .50f};
        const Vec2 currentTorso{current.x, current.y + .50f};
        if(firstContact(previousTorso, currentTorso, cellBounds))
            pickedUp_ = true;
        if(pickedUp_ && motor_->movementResult().grounded &&
           firstContact(previousTorso, currentTorso, exitBounds))
            complete_ = true;
        previous_ = current;
    }

    const bool jump = std::exchange(jumpPressed_, false);
    movement_.command(complete_ ? 0.f : axis_, !complete_ && jump, !complete_ && jumpHeld_);
    movement_.step(*motor_, seconds);

    const auto cues = movement_.takeCues();
    jumps_ += (cues & cueMask(MovementCue::Jump)) != 0;
    lands_ += (cues & cueMask(MovementCue::Land)) != 0;
    respawns_ += (cues & cueMask(MovementCue::Respawn)) != 0;
}

void Level::present() {
    const auto frame = spriteFrame(movement_);
    const bool left = movement_.facing() < 0;
    if(frame != shownFrame_ || left != shownLeft_) {
        atlas_.apply(*sprite_, frame, left);
        shownFrame_ = frame;
        shownLeft_ = left;
    }
    cell_->enabled = !pickedUp_;
    signal_->color = complete_ ? Vec3{.17f, .95f, .61f} : Vec3{.36f, .17f, .10f};
}

LevelState Level::state() const {
    const auto foot = player_->transform.position;
    return {foot.x, foot.y, foot.z, jumps_, lands_, respawns_, motor_->movementResult().grounded,
            pickedUp_, complete_};
}

ApplicationFrameCallbacks callbacks(Level& level) {
    ApplicationFrameCallbacks value;
    value.input = [&level](Scene&, const InputSystem& input, const ApplicationFrame&) { level.readInput(input); };
    value.present = [&level](Scene&, const ApplicationFrame&) { level.present(); };
    return value;
}

InputPacket action(InputActionId id, unsigned source, float value) {
    return {double(InputEventType::ActionValue), double(id), double(source), value};
}

} // namespace platform2d_example
