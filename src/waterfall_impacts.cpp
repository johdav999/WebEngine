#include "waterfall_impacts.hpp"
#include "engine/particle_emitter_component.hpp"
#include "engine/water_ripple_source.hpp"
#include "engine/waterfall.hpp"
#include <algorithm>
#include <cmath>
#include <string>

namespace engine::detail {
namespace {
// A compact droplet stays legible when stretched along its velocity. Mist has
// several overlapping lobes, with a transparent edge that can cross the rocks.
float softLobe(float x, float y, float cx, float cy, float rx, float ry) {
    x = (x-cx)/rx;
    y = (y-cy)/ry;
    const float edge = std::max(0.f, 1.f-x*x-y*y);
    return edge*edge;
}

std::shared_ptr<const Texture> impactSprite(bool mist) {
    auto texture = std::make_shared<Texture>();
    texture->name = mist ? "Waterfall drifting vapour" : "Waterfall splash droplet";
    texture->width = texture->height = mist ? 64 : 32;
    texture->wrapU = texture->wrapV = TextureWrap::Clamp;
    for (unsigned row=0; row<texture->height; ++row) {
        for (unsigned col=0; col<texture->width; ++col) {
            const float x = 2.f*(col+.5f)/texture->width-1;
            const float y = 2.f*(row+.5f)/texture->height-1;
            float opacity;
            if (mist) {
                const float warp = .046f*std::sin(9*y+3*x) + .022f*std::sin(17*x-5*y);
                opacity = .68f*softLobe(x+warp,y, -.24f,.07f,.65f,.53f)
                        + .59f*softLobe(x,y+warp, .23f,-.2f,.55f,.52f)
                        + .39f*softLobe(x+warp,y, .36f,.25f,.46f,.40f)
                        + .30f*softLobe(x,y+warp, -.17f,-.43f,.42f,.34f);
            } else {
                const float distance = std::sqrt(x*x+y*y);
                opacity = std::clamp((.69f-distance)*5.f, 0.f, 1.f);
            }
            texture->pixels.insert(texture->pixels.end(), {255,255,255,
                static_cast<std::uint8_t>(255.f*std::min(opacity,1.f)+.5f)});
        }
    }
    return texture;
}

void attachEmitter(Actor& actor, const char* key, Vec3 origin,
                   std::shared_ptr<ParticleEmitterDefinition> definition) {
    // At a constant rate this many slots cover the longest possible lifetime.
    definition->maxParticles = 1u + static_cast<std::uint32_t>(
        std::ceil(definition->spawnRate * definition->lifetimeMax));
    auto& emitter = actor.addComponent<ParticleEmitterComponent>(definition->name, definition);
    emitter.setSavedId(key);
    emitter.transform.position = origin;
    emitter.enabled = definition->spawnRate > 0;
}
}

void addWaterfallImpacts(Actor& root, const WaterfallSettings& settings) {
    const Vec3 origin{0, -settings.dropHeight, waterfallImpactOffset(settings)};
    const float plumeScale = std::pow(settings.dropHeight * .25f, .4f);
    // Ballistic apex is proportional to launch speed squared. Scale the launch
    // speed by sqrt(plumeScale) so the contact spray grows with the mist.
    const float launchScale = std::sqrt(plumeScale);
    const float discharge = std::sqrt(settings.flowSpeed / 1.5f);
    const float density = settings.width * discharge * settings.sprayIntensity;
    static const auto dropletTexture = impactSprite(false);
    static const auto mistTexture = impactSprite(true);

    // Low, fast fans spread forward from the foot of the curtain.
    auto spray = std::make_shared<ParticleEmitterDefinition>();
    spray->name = "Impact spray";
    spray->texture = dropletTexture;
    spray->space = ParticleSpace::World;
    spray->alignment = ParticleAlignment::Velocity;
    spray->positionMin = {-.48f * settings.width, .02f * plumeScale, -.03f * plumeScale};
    spray->positionMax = {.48f * settings.width, .08f * plumeScale, .10f * plumeScale};
    spray->velocityMin = {-2.15f * launchScale, 1.15f * launchScale, .65f * launchScale};
    spray->velocityMax = {2.15f * launchScale, 2.85f * launchScale, 3.15f * launchScale};
    spray->gravity = {0, -9.8f, 0};
    spray->drag = .2f;
    spray->spawnRate = std::min(210.f, 30.f * density * launchScale);
    spray->lifetimeMin = .20f * launchScale;
    spray->lifetimeMax = .53f * launchScale;
    spray->size = {{0, .066f * plumeScale}, {.55f, .051f * plumeScale}, {1, .025f * plumeScale}};
    spray->color = {{0, {.84f, .96f, 1.f, .85f}}, {.65f, {.73f, .88f, .97f, .62f}},
                    {1, {.73f, .88f, .97f, 0}}};
    spray->stretch = .032f * launchScale;
    spray->softDistance = .05f * plumeScale;
    attachEmitter(root, "waterfall.spray", origin, std::move(spray));

    auto mist = std::make_shared<ParticleEmitterDefinition>();
    mist->name = "Drifting impact mist";
    mist->texture = mistTexture;
    mist->seed = 31;
    mist->space = ParticleSpace::World;
    mist->positionMin = {-.48f * settings.width, .12f * plumeScale, .08f * plumeScale};
    mist->positionMax = {.48f * settings.width, .33f * plumeScale, .33f * plumeScale};
    mist->velocityMin = {-.65f * launchScale, .44f * launchScale, .6f * launchScale};
    mist->velocityMax = {.72f * launchScale, 1.12f * launchScale, 1.25f * launchScale};
    mist->rotationMin = -pi;
    mist->rotationMax = pi;
    mist->angularVelocity = .24f;
    mist->drag = .23f;
    mist->turbulence = {.21f * launchScale, .12f * launchScale, .20f * launchScale};
    mist->spawnRate = std::min(42.f, 4.5f * density * launchScale);
    mist->lifetimeMin = 1.3f * launchScale;
    mist->lifetimeMax = 2.1f * launchScale;
    mist->size = {{0, .46f * plumeScale}, {.4f, 1.08f * plumeScale}, {1, 2.08f * plumeScale}};
    mist->color = {{0, {.78f, .87f, .91f, 0}}, {.17f, {.84f, .92f, .96f, .40f}},
                   {.62f, {.88f, .93f, .96f, .23f}}, {1, {.89f, .94f, .97f, 0}}};
    mist->softDistance = .45f * plumeScale;
    attachEmitter(root, "waterfall.mist", origin, std::move(mist));

    const int sourceCount = std::clamp(static_cast<int>(std::ceil(settings.width)), 1, 3);
    const float interval = 1.2f / std::clamp(discharge, .45f, 1.8f);
    // Each pocket of white water sends out a different packet. Short lifetimes
    // keep the high-contrast portion of each crest close to the impact zone.
    constexpr float periods[]{.91f, 1.27f, 1.07f};
    constexpr float phases[]{0, .28f, .73f};
    constexpr float weights[]{.61f, 1.f, .79f};
    for (int i = 0; i < sourceCount; ++i) {
        auto& source = root.addComponent<WaterRippleSourceComponent>("Pool ripple " + std::to_string(i + 1));
        source.setSavedId("waterfall.ripple." + std::to_string(i + 1));
        source.transform.position = origin;
        source.transform.position.x += settings.width * ((i + .5f) / sourceCount - .5f);
        source.interval = interval * periods[i];
        source.phase = source.interval * phases[i];
        source.ripple.radius = std::clamp(settings.width / (2.8f * sourceCount), .12f, 1.1f);
        source.ripple.wavelength = std::clamp(.34f * launchScale * periods[i], .13f, .72f);
        source.ripple.speed = 1.38f * launchScale * periods[i];
        source.ripple.strength = std::clamp(.54f * discharge, 0.f, .78f) * weights[i];
        source.ripple.lifetime = source.interval * .83f;
        source.enabled = settings.flowSpeed > 0;
    }
}
}
