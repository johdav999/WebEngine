#include "waterfall_impacts.hpp"
#include "engine/mesh_component.hpp"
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

// The crown tears into beads within each ballistic packet. The sheet of
// small droplets expands over one lifetime, with a transparent texel border
// on every tile. This avoids a separate particle instance for each pinprick.
std::shared_ptr<const Texture> crownAtlas() {
    constexpr unsigned tile = 64;
    auto texture = std::make_shared<Texture>();
    texture->name = "Spillway crown breakup";
    texture->width = texture->height = 4 * tile;
    texture->wrapU = texture->wrapV = TextureWrap::Clamp;
    texture->pixels.reserve(texture->width * texture->height * 4);
    for (unsigned j = 0; j < texture->height; ++j) {
        for (unsigned i = 0; i < texture->width; ++i) {
            const float age = (4 * (j / tile) + (i / tile)) / 15.f;
            const float x = 2.f * (i % tile + .5f) / tile - 1.f;
            const float y = 2.f * (j % tile + .5f) / tile - 1.f;
            // Frame zero is also the standalone spray droplet. Both
            // emitters then share one texture when depth-sorted together.
            float alpha = age == 0 ? std::clamp((.69f - std::hypot(x,y)) * 4.f, 0.f, 1.f) : 0;
            for (int k = 0; age > 0 && k < 9; ++k) {
                const float angle = 2.4f * k + .31f * age;
                const float spread = (.16f + .62f * age) * std::sqrt(k / 8.f);
                const float radius = (.136f - .009f * k) * (1.f - .22f * age);
                const float cx = std::sin(angle) * spread;
                const float cy = std::cos(angle) * spread + .065f * age;
                const float height = radius * (1.85f - .74f * age);
                alpha += softLobe(x, y, cx, cy, radius, height);
            }
            texture->pixels.insert(texture->pixels.end(), {255, 254, 250,
                static_cast<std::uint8_t>(255.f * std::min(alpha * 1.28f, 1.f) + .5f)});
        }
    }
    return texture;
}

// Hashes are wrapped angularly so the moving foam has no seam at U=0/1.
float foamJitter(int x, int y, std::uint32_t salt) {
    constexpr int columns = 64;
    const auto wrappedX = static_cast<std::uint32_t>((x % columns + columns) % columns);
    auto h = wrappedX * 0x9e3779b9u + static_cast<std::uint32_t>(y) * 0x85ebca6bu + salt;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    return static_cast<float>(h >> 8) / 16777215.f;
}

float smoothFoam(float value) {
    const float t = std::clamp(value, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

std::shared_ptr<const Texture> spillwayFoamTexture(bool fringe) {
    auto texture = std::make_shared<Texture>();
    texture->name = fringe ? "Spillway drifting foam lace" : "Spillway churned air";
    texture->width = 512;
    texture->height = 128;
    texture->wrapU = TextureWrap::Repeat;
    texture->wrapV = TextureWrap::Clamp;
    texture->pixels.reserve(texture->width * texture->height * 4);
    for (unsigned row = 0; row < texture->height; ++row) {
        const float radius = static_cast<float>(row) / (texture->height - 1);
        for (unsigned col = 0; col < texture->width; ++col) {
            const float u = (col + .5f) / texture->width;
            const float angle = 2.f * pi * u;
            const float x = u * 64.f + 1.6f * std::sin(5.f * angle + 12.f * radius)
                          + .61f * std::sin(24.f * angle - 14.f * radius);
            const float y = radius * 19.f + .85f * std::sin(7.f * angle - 11.f * radius)
                          + .46f * std::cos(19.f * angle + 27.f * radius);
            const int cellX = static_cast<int>(std::floor(x)), cellY = static_cast<int>(std::floor(y));
            float nearest = 10.f, second = 10.f, cellFill = 0.f;
            for (int j = cellY - 1; j <= cellY + 1; ++j) {
                for (int i = cellX - 1; i <= cellX + 1; ++i) {
                    const float dx = i + .16f + .68f * foamJitter(i, j, 17) - x;
                    const float dy = j + .16f + .68f * foamJitter(i, j, 83) - y;
                    const float distance = dx * dx + dy * dy;
                    if (distance < nearest) {
                        second = nearest;
                        nearest = distance;
                        cellFill = foamJitter(i, j, 171);
                    } else {
                        second = std::min(distance, second);
                    }
                }
            }
            const float wall = std::sqrt(second) - std::sqrt(nearest);
            const float lace = smoothFoam(1.25f - wall * (fringe ? 6.3f : 4.7f));
            const float patch = .59f + .22f * std::sin(9.f * angle - 12.f * radius)
                                     + .19f * std::cos(17.f * angle + 24.f * radius);
            // Small islands of entrained air run out at different distances.
            const float grit = foamJitter(col, row, 97);
            const float outer = smoothFoam((1.f - radius) * 4.f - .67f * (1.f - patch));
            const float salt = smoothFoam((cellFill + grit - 1.41f) * 3.f);
            const float cover = fringe
                ? smoothFoam((radius - .15f) * 5.f) * outer * patch * patch
                    * (.61f * salt + lace * (.31f + .72f * grit))
                : outer * (.51f * lace + (.069f + .51f * cellFill + .21f * grit)
                    * smoothFoam((.88f - radius) * 2.8f));
            const auto alpha = static_cast<std::uint8_t>(255.f * std::clamp(cover, 0.f, 1.f) + .5f);
            texture->pixels.insert(texture->pixels.end(), {255, 254, 250, alpha});
        }
    }
    return texture;
}

std::shared_ptr<Mesh> spillwayFoam(const WaterfallSettings& settings, float plumeScale) {
    static const auto innerTexture = spillwayFoamTexture(false);
    static const auto fringeTexture = spillwayFoamTexture(true);
    auto mesh = std::make_shared<Mesh>();
    // Two shallow ellipses let churn at the foot and lace farther out move at
    // different speeds. The material travels around each ellipse in polar UVs.
    constexpr unsigned segments = 48, rings = 10;
    const float breadth = settings.width;
    const float stretch = std::clamp(.24f * std::sqrt(breadth * settings.dropHeight), .11f, 3.8f);
    const float repeats = std::clamp(std::round(breadth * 1.15f), 1.f, 24.f);
    for (bool fringe : {true, false}) {
        const float depth = stretch * (fringe ? 1.84f : 1.10f);
        const float halfWidth = breadth * (fringe ? 1.26f : .84f);
        const float lift = fringe ? .024f : .029f;
        const Vec3 center{0, lift, depth * (fringe ? .26f : .04f)};
        const auto firstIndex = static_cast<unsigned>(mesh->indices.size());
        const auto firstVertex = static_cast<unsigned>(mesh->vertices.size());
        for (unsigned r = 1; r <= rings; ++r) {
            const float radius = static_cast<float>(r) / rings;
            for (unsigned i = 0; i <= segments; ++i) {
                const float u = static_cast<float>(i) / segments;
                const float angle = i == segments ? 0.f : 2.f * pi * u;
                const float lobe = 1.f + .13f * std::cos(5.f * angle + .6f)
                                       + .09f * std::sin(8.f * angle + radius * 1.3f);
                const Vec3 offset{std::cos(angle) * radius * lobe * halfWidth,
                                  0, std::sin(angle) * radius * lobe * depth};
                mesh->vertices.push_back({center + offset, {0, 1, 0}, {u * repeats, radius}});
            }
        }
        for (unsigned i = 0; i < segments; ++i) {
            const auto apex = static_cast<unsigned>(mesh->vertices.size());
            mesh->vertices.push_back({center, {0, 1, 0}, {(i + .5f) / segments * repeats, 0}});
            mesh->indices.insert(mesh->indices.end(), {apex, firstVertex + i + 1, firstVertex + i});
        }
        for (unsigned r = 1; r < rings; ++r) {
            const auto inner = firstVertex + (r - 1) * (segments + 1);
            const auto outer = inner + segments + 1;
            for (unsigned i = 0; i < segments; ++i) {
                mesh->indices.insert(mesh->indices.end(),
                    {inner + i, inner + i + 1, outer + i, inner + i + 1, outer + i + 1, outer + i});
            }
        }
        auto material = std::make_shared<Material>();
        material->name = fringe ? "Spillway outer lace" : "Spillway impact froth";
        material->baseColorTexture = fringe ? fringeTexture : innerTexture;
        material->baseColor = {.83f, .79f, .74f};
        material->roughness = fringe ? .52f : .67f;
        material->emissive = fringe ? Vec3{.015f, .014f, .013f} : Vec3{.042f, .040f, .038f};
        material->alphaMode = AlphaMode::Blend;
        material->advanced.uvSpeed.x = settings.flowSpeed * (fringe ? -.038f : .13f) / plumeScale;
        mesh->parts.push_back({firstIndex, static_cast<unsigned>(mesh->indices.size()) - firstIndex,
                               static_cast<unsigned>(mesh->materials.size())});
        material->validate();
        mesh->materials.push_back(std::move(material));
    }
    mesh->generateTangents();
    return mesh;
}

void addSpillwayImpacts(Actor& root, const WaterfallSettings& settings) {
    const Vec3 impact{0, -settings.dropHeight, waterfallImpactOffset(settings)};
    const float plumeScale = std::pow(settings.dropHeight * .25f, .30f);
    const float launchScale = std::sqrt(plumeScale);
    const float discharge = std::sqrt(settings.flowSpeed / 1.5f);
    const float density = settings.width * discharge * settings.sprayIntensity;
    const float halfWidth = settings.width * .5f;
    static const auto dropletTexture = crownAtlas();

    // Transparent parts sort by their origins. Sort the foam at the pool
    // instead of at the lip several metres above the live droplets.
    auto& foam = root.addComponent<MeshComponent>("Impact foam", spillwayFoam(settings, plumeScale));
    foam.transform.position = impact;
    foam.setSavedId("waterfall.foam");
    foam.color = {1, 1, 1};
    foam.castsShadow = false;
    foam.receivesDecals = false;

    // Broad, low trajectories fill the fringe. The shorter emitter makes the
    // brighter splash crown close to the impact with faster upward droplets.
    auto spray = std::make_shared<ParticleEmitterDefinition>();
    spray->name = "Impact spray";
    spray->texture = dropletTexture;
    spray->flipbook = {4, 4, 1, 1};
    spray->space = ParticleSpace::World;
    spray->alignment = ParticleAlignment::Velocity;
    spray->positionMin = {-.87f * halfWidth, .02f * plumeScale, -.07f * plumeScale};
    spray->positionMax = {.87f * halfWidth, .08f * plumeScale, .075f * plumeScale};
    spray->velocityMin = {-2.24f * launchScale, .83f * launchScale, -1.02f * launchScale};
    spray->velocityMax = {2.24f * launchScale, 2.59f * launchScale, 1.89f * launchScale};
    spray->gravity = {0, -9.8f, 0};
    spray->drag = .4f;
    spray->spawnRate = std::min(285.f, 238.f * density * launchScale);
    spray->lifetimeMin = .25f * launchScale;
    spray->lifetimeMax = .51f * launchScale;
    spray->size = {{0, .039f * plumeScale}, {.42f, .029f * plumeScale}, {1, .012f * plumeScale}};
    spray->color = {{0, {1, .98f, .94f, .86f}}, {.60f, {.96f, .96f, .94f, .72f}},
                    {1, {.94f, .94f, .92f, 0}}};
    spray->stretch = .010f;
    spray->softDistance = .03f * plumeScale;

    auto crown = std::make_shared<ParticleEmitterDefinition>(*spray);
    crown->name = "Splash crown";
    crown->flipbook.frames = 16;
    crown->seed = 31;
    crown->rotationMin = -pi;
    crown->rotationMax = pi;
    crown->angularVelocity = 1.65f;
    crown->positionMin = {-.84f * halfWidth, .031f * plumeScale, -.058f * plumeScale};
    crown->positionMax = {.84f * halfWidth, .067f * plumeScale, .066f * plumeScale};
    crown->velocityMin = {-1.58f * launchScale, 2.45f * launchScale, -.64f * launchScale};
    crown->velocityMax = {1.58f * launchScale, 3.55f * launchScale, 1.35f * launchScale};
    crown->spawnRate = std::min(177.f, 137.f * density * launchScale);
    crown->lifetimeMin = .34f * launchScale;
    crown->lifetimeMax = .44f * launchScale;
    crown->size = {{0, .039f * plumeScale}, {.06f, .048f * plumeScale}, {.065f, .13f * plumeScale},
                   {.58f, .194f * plumeScale}, {1, .217f * plumeScale}};
    crown->color = {{0, {1.06f, 1.02f, .98f, .85f}}, {.64f, {1.f, .96f, .90f, .74f}},
                    {1, {.94f, .93f, .90f, 0}}};
    crown->stretch = .014f;
    attachEmitter(root, "waterfall.spray", impact, std::move(spray));
    attachEmitter(root, "waterfall.crown", impact, std::move(crown));

    // Stagger the small packets so the pools show expanding interference,
    // with wave energy falling off well before the next stone ledge.
    const float interval = 1.67f / std::clamp(discharge, .45f, 1.8f);
    constexpr float periods[]{.89f, 1.14f, 1.30f};
    constexpr float phases[]{0, .38f, .71f};
    constexpr float relativeStrength[]{.65f, 1.f, .53f};
    for (int i = 0; i < 3; ++i) {
        const auto index = std::to_string(i + 1);
        auto& source = root.addComponent<WaterRippleSourceComponent>("Pool ripple " + index);
        source.setSavedId("waterfall.ripple." + index);
        source.transform.position = impact + Vec3{(i - 1) * settings.width * .29f, 0, 0};
        source.interval = interval * periods[i];
        source.phase = source.interval * phases[i];
        source.ripple.radius = std::clamp(settings.width * .47f, .17f, 1.25f);
        source.ripple.wavelength = std::clamp(.19f * launchScale * periods[i], .08f, .42f);
        source.ripple.speed = 1.34f * launchScale * periods[i];
        source.ripple.strength = std::min(.41f, .24f * discharge) * relativeStrength[i];
        source.ripple.lifetime = source.interval * .89f;
        source.enabled = settings.flowSpeed > 0;
    }
}
}

void addWaterfallImpacts(Actor& root, const WaterfallSettings& settings) {
    if (settings.profile == WaterfallProfile::ClearSpillway) {
        addSpillwayImpacts(root, settings);
        return;
    }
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
