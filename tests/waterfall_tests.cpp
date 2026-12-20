#include "engine/editor_prefab.hpp"
#include "engine/mesh_component.hpp"
#include "engine/scene_archive.hpp"
#include "engine/water_ripple_source.hpp"
#include "engine/waterfall.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <span>
#include <tuple>

using namespace engine;

namespace {
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

bool near(float a, float b) { return std::abs(a - b) < .001f; }

template<class Owner>
auto& sheet(Owner& actor) {
    for (auto* mesh : actor.template getComponents<MeshComponent>())
        if (mesh->name == "Falling sheet") return *mesh;
    throw std::runtime_error("Missing falling sheet");
}

void controls() {
    const WaterfallSettings minimum{.25f, .25f, 0, 0}, maximum{64, 64, 10, 2};
    for (auto field : {&WaterfallSettings::width, &WaterfallSettings::dropHeight,
                       &WaterfallSettings::flowSpeed, &WaterfallSettings::sprayIntensity}) {
        for (const float invalid : {minimum.*field - .01f, maximum.*field + .01f,
                                    std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
            WaterfallSettings settings;
            settings.*field = invalid;
            bool rejected = false;
            try { makeWaterfallPrefab(settings); }
            catch (const std::invalid_argument&) { rejected = true; }
            check(rejected, "Invalid waterfall settings accepted");
        }
    }

    for (const auto& settings : {minimum, maximum}) {
        const auto asset = makeWaterfallPrefab(settings);
        const auto& visual = sheet(asset->definition());
        const auto& vertices = visual.mesh->vertices;
        check(!vertices.empty(), "Waterfall sheet has no vertices");
        const auto [left, right] = std::minmax_element(vertices.begin(), vertices.end(),
            [](const auto& a, const auto& b) { return a.position.x < b.position.x; });
        const auto [bottom, lip] = std::minmax_element(vertices.begin(), vertices.end(),
            [](const auto& a, const auto& b) { return a.position.y < b.position.y; });
        check(near(right->position.x - left->position.x, settings.width) &&
              near(lip->position.y, 0) && near(bottom->position.y, -settings.dropHeight), "Sheet dimensions");
        check(near(lip->position.z, 0) && near(bottom->position.z, waterfallImpactOffset(settings)) &&
              bottom->uv.y > lip->uv.y, "Waterfall flow path and UV orientation");
        const auto material = visual.resolvedMaterial(0);
        check((settings.flowSpeed == 0 ? material.advanced.uvSpeed.y == 0 : material.advanced.uvSpeed.y < 0)
              && material.normalTexture && material.baseColorTexture, "Waterfall material flow and maps");
        for (const auto* emitter : asset->definition().getComponents<ParticleEmitterComponent>()) {
            check(emitter->enabled == (settings.sprayIntensity > 0) &&
                  (emitter->definition().spawnRate > 0) == emitter->enabled, "Spray intensity boundaries");
        }
    }

    for (auto settings : {WaterfallSettings{3, 4, 0, 1}, WaterfallSettings{3, 4, 1.5f, 0}}) {
        Scene scene;
        const auto asset = makeWaterfallPrefab(settings);
        check(asset->definition().getComponents<ParticleEmitterComponent>().size() == 2 &&
              asset->definition().getComponents<WaterRippleSourceComponent>().size() == 3,
              "Muted waterfall should retain its editable impact hierarchy");
        scene.adoptChild(asset->instantiate());
        scene.adoptChild(asset->instantiate());
        scene.update(.4);
        auto frame = scene.collect();
        check(frame.particles.empty() && frame.waterRipples.empty() == (settings.flowSpeed == 0),
              "Independent flow and spray switches");
        auto restored = SceneArchive::load(SceneArchive::save(scene));
        check(restored.scene->collect().waterRipples.size() == frame.waterRipples.size(),
              "Two muted waterfall placements must round-trip together");
    }
}

void placement(const std::shared_ptr<const PrefabAsset>& source) {
    auto imported = PrefabAssetArchive::load(PrefabAssetArchive::save(source));
    check(imported->id() == source->id(), "Imported prefab identity");
    Scene scene;
    EditorSession editor(scene);
    check(editor.placePrefab(imported, {2, 8, 1}), "Editor could not place the imported waterfall");
    const auto firstId = editor.selected()->savedId();
    check(editor.placePrefab(imported, {-6, 4, 3}), "Editor could not place a second waterfall");
    auto& first = dynamic_cast<Actor&>(*scene.findSavedNode(firstId));
    auto& second = dynamic_cast<Actor&>(*editor.selected());
    check(first.savedId() != second.savedId() && sheet(first).mesh == sheet(second).mesh,
          "Prefab placements must share immutable meshes and have unique identities");
    auto firstSpray = first.getComponents<ParticleEmitterComponent>();
    auto secondSpray = second.getComponents<ParticleEmitterComponent>();
    check(firstSpray.size() == 2 && secondSpray.size() == 2 &&
          &firstSpray.front()->definition() == &secondSpray.front()->definition(),
          "Independent emitters must share the prefab definitions");
    const auto& spray = firstSpray[0]->definition();
    const auto& mist = firstSpray[1]->definition();
    check(spray.texture != mist.texture && spray.alignment == ParticleAlignment::Velocity &&
          mist.alignment == ParticleAlignment::Camera && spray.lifetimeMax < mist.lifetimeMin &&
          spray.velocityMax.z > mist.velocityMax.z && mist.sizeAt(.5f) > 4 * spray.sizeAt(.5f),
          "Fast contact spray and lingering soft mist must retain distinct silhouettes after import");
    second.enabled = false;
    first.transform.rotation.y = pi * .5f;
    first.transform.scale = {1.5f, 2, .5f};
    scene.update(.4);
    for (auto* emitter : firstSpray) check(!emitter->particles().empty(), "An active emitter did not spawn");
    for (auto* emitter : secondSpray) check(emitter->particles().empty(), "Disabled sibling advanced");
    auto firstFrame = scene.collect();
    check(firstFrame.waterRipples.size() == 3, "Default waterfall ripple source count");
    for (std::size_t i = 1; i < firstFrame.waterRipples.size(); ++i) {
        const auto& source = firstFrame.waterRipples[i];
        const auto& previous = firstFrame.waterRipples[i-1];
        check(source.interval != previous.interval && source.phase != previous.phase &&
              source.ripple.strength != previous.ripple.strength && source.ripple.lifetime < source.interval,
              "Ripple sources must have independent cadence, strength and fading gaps");
    }
    const auto& middle = firstFrame.waterRipples[1].ripple.position;
    check(near(middle.x, 2 + waterfallImpactOffset({}) * .5f) &&
          near(middle.y, 0) && near(middle.z, 1), "Transformed pool contact missed the foot of the falls");
    second.enabled = true;
    firstSpray.front()->pause();
    const auto firstAge = firstSpray.front()->particles().front().age;
    scene.update(.25);
    check(firstSpray.front()->particles().front().age == firstAge &&
          !secondSpray.front()->particles().empty(), "One placement paused another placement");

    auto restored = SceneArchive::load(SceneArchive::save(scene));
    auto& reopened = dynamic_cast<Actor&>(*restored.scene->findSavedNode(firstId));
    const auto restoredSpray = reopened.getComponents<ParticleEmitterComponent>();
    check(reopened.getComponent<PrefabInstanceComponent>()->asset()->id() == imported->id() &&
          restored.scene->collect().waterRipples.size() == 6 && restoredSpray.front()->paused() &&
          restoredSpray.front()->particles().size() == firstSpray.front()->particles().size(),
          "Scene round-trip lost a prefab link, contacts or particle state");
    second.destroy();
    check(scene.collect().waterRipples.size() == 3, "Pending destruction leaked ripple sources");
    first.enabled = false;
    check(scene.collect().waterRipples.empty(), "Disabled waterfall leaked sources");
}

const MeshComponent& foam(const Actor& actor) {
    for (const auto* mesh : actor.getComponents<MeshComponent>())
        if (mesh->name == "Impact foam") return *mesh;
    throw std::runtime_error("Missing spillway impact foam");
}

void checkMesh(const Mesh& mesh, std::span<const Vertex> vertices) {
    check(vertices.size() == mesh.vertices.size() &&
          !mesh.indices.empty() && mesh.indices.size() % 3 == 0, "Invalid spillway topology");
    for (const auto& vertex : vertices) {
        const auto finite = [](Vec3 v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        };
        check(finite(vertex.position) && finite(vertex.normal) && near(dot(vertex.normal, vertex.normal), 1) &&
              std::isfinite(vertex.uv.x) && std::isfinite(vertex.uv.y) &&
              std::ranges::all_of(vertex.tangent, [](float v) { return std::isfinite(v); }),
              "Invalid spillway vertex data or normal");
    }
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
        check(std::max({a, b, c}) < vertices.size(), "Spillway index out of bounds");
        const auto origin = vertices[a].position;
        const auto normal = cross(vertices[b].position - origin, vertices[c].position - origin);
        check(std::isfinite(dot(normal, normal)) && dot(normal, normal) > 0, "Degenerate spillway triangle");
    }
}

void spillwayGeometry(const Actor& actor, const WaterfallSettings& settings) {
    const auto& film = sheet(actor);
    const auto& froth = foam(actor);
    check(film.mesh && froth.mesh && !film.mesh->parts.empty(), "Missing spillway geometry");
    checkMesh(*film.mesh, film.mesh->vertices);
    checkMesh(*froth.mesh, froth.mesh->vertices);
    const auto body = film.mesh->parts.front();
    check(body.indexCount > 0 && body.firstIndex + body.indexCount <= film.mesh->indices.size(),
          "Missing spillway body material range");
    float lipWidth = 0, footWidth = 0;
    for (auto i = body.firstIndex; i < body.firstIndex + body.indexCount; ++i) {
        const auto& vertex = film.mesh->vertices[film.mesh->indices[i]];
        const auto p = vertex.position + film.transform.position;
        check(p.y <= .001f && p.y >= -settings.dropHeight - .001f, "Spillway geometry exceeds the drop height");
        if (std::abs(p.y) < 1e-5f) {
            check(near(p.z, 0) && near(vertex.uv.y, 0), "Spillway starts downstream of the lip");
            lipWidth = std::max(lipWidth, 2 * std::abs(p.x));
        }
        if (std::abs(p.y + settings.dropHeight) < 1e-5f) {
            check(near(p.z, waterfallImpactOffset(settings)) && vertex.uv.y > 0,
                  "Spillway body missed the pool or has reversed flow UVs");
            footWidth = std::max(footWidth, 2 * std::abs(p.x));
        }
    }
    check(near(lipWidth, settings.lipWidth > 0 ? settings.lipWidth : settings.width) &&
          near(footWidth, settings.width), "Spillway changed its authored lip or contact width");
    const auto pivot = froth.transform.position;
    const auto offset = film.transform.position - pivot;
    check(dot(offset, offset) < 1e-10f, "Spillway film and foam must sort at the same contact");
    check(near(pivot.x, 0) && near(pivot.y, -settings.dropHeight) &&
          near(pivot.z, waterfallImpactOffset(settings)), "Spillway foam pivot missed the impact");
    for (const auto& vertex : froth.mesh->vertices) {
        const float lift = vertex.position.y + pivot.y + settings.dropHeight;
        check(lift > .015f && lift < .05f, "Spillway foam is separated from the waterline");
    }

    const auto material = film.resolvedMaterial(body.materialIndex);
    check(material.alphaMode == AlphaMode::Blend && material.doubleSided &&
          material.advanced.transmission > 0 && material.advanced.ior > 1.f &&
          material.advanced.thickness > 0 && material.baseColorTexture && material.normalTexture &&
          (settings.flowSpeed > 0 ? material.advanced.uvSpeed.y < 0 : !material.advanced.animated()),
          "Spillway film lost its transmissive material or flow");
    check(froth.mesh->parts.size() == 2, "Spillway lost the separate contact foam and fringe");
    for (const auto& part : froth.mesh->parts) {
        const auto foamMaterial = froth.resolvedMaterial(part.materialIndex);
        check(foamMaterial.alphaMode == AlphaMode::Blend && foamMaterial.baseColorTexture &&
              foamMaterial.advanced.animated() == (settings.flowSpeed > 0),
              "Spillway foam lost its masked coverage or motion");
    }
}

std::shared_ptr<const MorphPose> spillwayPose(const MeshComponent& film, const WaterfallSettings& settings) {
    const auto pose = film.morphPose();
    check(pose && pose->vertices.size() == film.mesh->vertices.size(), "Missing spillway deformation");
    checkMesh(*film.mesh, pose->vertices);
    bool moved = false, tilted = false;
    for (std::size_t i = 0; i < pose->vertices.size(); ++i) {
        const auto& original = film.mesh->vertices[i];
        const auto& deformed = pose->vertices[i];
        const auto offset = deformed.position - original.position;
        check(offset.y == 0, "Spillway wave moved vertically");
        if (near(original.position.y, settings.dropHeight) || near(original.position.y, 0))
            check(dot(offset, offset) == 0, "Spillway wave moved the lip or the pool contact");
        moved |= dot(offset, offset) > 1e-8f;
        const auto normalShift = deformed.normal - original.normal;
        tilted |= dot(normalShift, normalShift) > 1e-8f;
    }
    check(moved && tilted, "Spillway wave did not deform the sheet and its normals");
    return pose;
}

bool sameSpillwayPose(const MorphPose& a, const MorphPose& b) {
    return std::ranges::equal(a.vertices, b.vertices, [](const auto& left, const auto& right) {
        const auto offset = left.position - right.position;
        const auto normal = left.normal - right.normal;
        return dot(offset, offset) < 1e-12f && dot(normal, normal) < 1e-12f;
    });
}

void clearSpillway() {
    check(WaterfallSettings{}.profile == WaterfallProfile::Curtain &&
          near(waterfallImpactOffset({}), 1.2f) &&
          near(sheet(makeWaterfallPrefab()->definition()).resolvedMaterial(0).advanced.transmission, 0),
          "Legacy waterfall defaults changed");
    const WaterfallSettings settings{.72f, 3.23f, 1.72f, .87f, WaterfallProfile::ClearSpillway, .20f, .45f};
    const auto rejects = [](const WaterfallSettings& invalid) {
        try {
            makeWaterfallPrefab(invalid);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    for (auto [field, values] : {std::pair{&WaterfallSettings::lipWidth, std::array{-.1f, .049f, .721f}},
                                std::pair{&WaterfallSettings::impactOffset, std::array{-.1f, .049f, 64.01f}}}) {
        for (const float invalid : {values[0], values[1], values[2], std::numeric_limits<float>::quiet_NaN(),
                                    std::numeric_limits<float>::infinity()}) {
            auto outOfRange = settings;
            outOfRange.*field = invalid;
            check(rejects(outOfRange), "Invalid spillway placement accepted");
        }
    }
    auto invalidProfile = settings;
    invalidProfile.profile = static_cast<WaterfallProfile>(99);
    check(rejects(invalidProfile), "Invalid waterfall profile accepted");
    invalidProfile.profile = WaterfallProfile::Curtain;
    check(rejects(invalidProfile), "Narrowed spillway lip accepted on a curtain");

    auto defaultLip = settings;
    defaultLip.lipWidth = 0;
    defaultLip.impactOffset = 0;
    check(near(waterfallImpactOffset(defaultLip), defaultLip.dropHeight * .32f), "Default spillway reach changed");
    spillwayGeometry(makeWaterfallPrefab(defaultLip)->definition(), defaultLip);
    for (const auto& limit : {WaterfallSettings{.25f, .25f, 1, 0, WaterfallProfile::ClearSpillway, .05f, .05f},
                              WaterfallSettings{64, 64, 10, 2, WaterfallProfile::ClearSpillway, 64, 64}}) {
        const auto asset = makeWaterfallPrefab(limit);
        auto outlet = asset->instantiate();
        spillwayGeometry(*outlet, limit);
        auto& film = sheet(*outlet);
        film.setMorphWeights(spillwayMorphWeights(limit, .13));
        spillwayPose(film, limit);
    }

    const auto source = makeWaterfallPrefab(settings);
    const auto imported = PrefabAssetArchive::load(PrefabAssetArchive::save(source));
    check(imported->id() == source->id(), "Spillway prefab identity changed on import");
    spillwayGeometry(imported->definition(), settings);
    Scene scene;
    auto first = imported->instantiate();
    auto second = imported->instantiate();
    first->transform.position = {2, settings.dropHeight, 1};
    second->transform.position = {-6, settings.dropHeight, 3};
    second->enabled = false;
    auto& firstFilm = sheet(*first);
    auto& secondFilm = sheet(*second);
    check(firstFilm.mesh == secondFilm.mesh && foam(*first).mesh == foam(*second).mesh,
          "Spillway placements did not share immutable meshes");
    check(firstFilm.mesh->morphTargets.size() == 2 && !firstFilm.morphPose() && !secondFilm.morphPose(),
          "Spillway shape animation must be optional on a fresh instance");
    const auto firstWeights = spillwayMorphWeights(settings, .07);
    const auto secondWeights = spillwayMorphWeights(settings, .29);
    firstFilm.setMorphWeights(firstWeights);
    const auto firstPose = spillwayPose(firstFilm, settings);
    check(!secondFilm.morphPose(), "Animating one spillway moved a sibling");
    secondFilm.setMorphWeights(secondWeights);
    const auto secondPose = spillwayPose(secondFilm, settings);
    check(firstWeights != secondWeights && !sameSpillwayPose(*firstPose, *secondPose),
          "Independent spillway phases produced the same geometry");
    auto original = source->instantiate();
    sheet(*original).setMorphWeights(firstWeights);
    check(sameSpillwayPose(*firstPose, *spillwayPose(sheet(*original), settings)),
          "Spillway prefab archive changed its morph targets");
    const auto firstEmitters = first->getComponents<ParticleEmitterComponent>();
    const auto secondEmitters = second->getComponents<ParticleEmitterComponent>();
    check(firstEmitters.size() == 2 && secondEmitters.size() == 2 &&
          &firstEmitters.front()->definition() == &secondEmitters.front()->definition() &&
          firstEmitters[0]->definition().alignment == ParticleAlignment::Velocity &&
          firstEmitters[1]->definition().alignment == ParticleAlignment::Velocity &&
          firstEmitters[0]->definition().gravity.y < 0 && firstEmitters[1]->definition().gravity.y < 0 &&
          firstEmitters[0]->definition().velocityMax.y < firstEmitters[1]->definition().velocityMax.y,
          "Spillway lost its separate ballistic spray and crown");
    const auto& spray = firstEmitters[0]->definition();
    const auto& crown = firstEmitters[1]->definition();
    check(spray.texture == crown.texture && spray.flipbook.frames == 1 && crown.flipbook.frames > 1 &&
          spray.flipbook.columns == crown.flipbook.columns && spray.flipbook.rows == crown.flipbook.rows,
          "The compact droplet and animated crown should batch using a shared atlas");
    const auto firstId = first->savedId();
    const auto secondId = second->savedId();
    auto* secondOutlet = second.get();
    scene.adoptChild(std::move(first));
    scene.adoptChild(std::move(second));
    scene.update(.41);
    for (const auto* emitter : firstEmitters)
        check(!emitter->particles().empty(), "Active spillway did not emit droplets");
    for (const auto* emitter : secondEmitters)
        check(emitter->particles().empty(), "Disabled spillway emitted droplets");
    auto frame = scene.collect();
    check(frame.waterRipples.size() == 3 && near(frame.waterRipples[1].ripple.position.x, 2) &&
          near(frame.waterRipples[1].ripple.position.y, 0) &&
          near(frame.waterRipples[1].ripple.position.z, 1 + settings.impactOffset),
          "Spillway pool contacts missed the impact");
    secondOutlet->enabled = true;
    scene.update(.23);
    check(scene.collect().waterRipples.size() == 6 && !secondEmitters.front()->particles().empty(),
          "Second spillway did not activate independently");
    auto restored = SceneArchive::load(SceneArchive::save(scene));
    auto* reopened = dynamic_cast<Actor*>(restored.scene->findSavedNode(firstId));
    auto* reopenedSecond = dynamic_cast<Actor*>(restored.scene->findSavedNode(secondId));
    check(reopened && reopenedSecond && restored.scene->collect().waterRipples.size() == 6,
          "Scene archive lost spillway contacts");
    for (const auto& [actor, weights, pose] : {std::tuple{reopened, firstWeights, firstPose},
                                             std::tuple{reopenedSecond, secondWeights, secondPose}}) {
        const auto& film = sheet(*actor);
        check(film.morphWeight(0) == weights[0] && film.morphWeight(1) == weights[1] &&
              sameSpillwayPose(*pose, *spillwayPose(film, settings)),
              "Scene archive lost independent spillway morph state");
    }
    const auto restoredEmitters = reopened->getComponents<ParticleEmitterComponent>();
    check(restoredEmitters.size() == firstEmitters.size() &&
          restoredEmitters.front()->particles().size() == firstEmitters.front()->particles().size(),
          "Scene archive lost active spillway droplets");
    spillwayGeometry(*reopened, settings);

    for (bool stopFlow : {true, false}) {
        auto muted = settings;
        if (stopFlow) muted.flowSpeed = 0;
        else muted.sprayIntensity = 0;
        const auto asset = makeWaterfallPrefab(muted);
        spillwayGeometry(asset->definition(), muted);
        Scene quiet;
        auto outlet = asset->instantiate();
        auto& film = sheet(*outlet);
        film.setMorphWeights(spillwayMorphWeights(muted, .32));
        check(bool(film.morphPose()) == !stopFlow, "Only zero flow should disable the spillway wave");
        quiet.adoptChild(std::move(outlet));
        quiet.update(.4);
        const auto collected = quiet.collect();
        check(collected.particles.empty() && collected.waterRipples.size() == (stopFlow ? 0u : 3u),
              "Spillway flow and spray switches are coupled incorrectly");
    }
}

void rippleBudget() {
    Scene scene;
    auto& source = scene.addChild<WaterRippleSourceComponent>("Timed pool impact");
    source.ripple.position = {2, 0, 1};
    source.ripple.visibilityMask = 2;
    source.ripple.lifetime = .5f;
    source.phase = .25f;
    source.interval = 1;
    const auto frame = scene.collect();
    WaterInteractions manual;
    const auto at = [&](double t, unsigned mask = 2) {
        return waterInteractionParameters(manual, t, mask, frame.waterRipples);
    };
    check(at(0).options[0] == 0 && at(.25).options[0] == 1 && at(.75).options[0] == 0,
          "Periodic ripple phase or expiry");
    const auto sampled = at(1.5);
    check(sampled.options[0] == 1 && near(sampled.data[0][3], .25f) && at(1.5, 1).options[0] == 0,
          "Loop age or visibility mask");
    check(at(3.5).data == sampled.data && at(.5).data == sampled.data, "Seek and repeat must be deterministic");

    std::array<WaterInteraction, maxWaterInteractions> inputs;
    for (std::size_t i = 0; i < inputs.size(); ++i) inputs[i].position.x = 100.f + static_cast<float>(i);
    manual.set(inputs);
    const auto full = at(.5);
    check(full.options[0] == maxWaterInteractions &&
          full.data[(maxWaterInteractions - 1) * 4][0] == inputs.back().position.x, "Manual interactions lost priority");
    inputs.back().visibilityMask = 1;
    manual.set(inputs);
    const auto mixed = at(.5);
    check(mixed.options[0] == maxWaterInteractions && near(mixed.data[0][0], 100) &&
          near(mixed.data[(maxWaterInteractions - 1) * 4][0], 2), "Free visible interaction slot was not filled");
}
}

int main(int argc, char** argv) {
    try {
        check(argc <= 2, "Usage: waterfall_tests [default.weprefab]");
        controls();
        auto prefab = makeWaterfallPrefab();
        placement(prefab);
        clearSpillway();
        rippleBudget();
        if (argc == 2) {
            std::ifstream file(argv[1], std::ios::binary | std::ios::ate);
            const auto size = file.tellg();
            check(size > 0 && size <= 64 * 1024 * 1024, "Missing or invalid shipped waterfall prefab");
            std::vector<std::byte> bytes(static_cast<std::size_t>(size));
            file.seekg(0);
            check(bool(file.read(reinterpret_cast<char*>(bytes.data()), size)), "Could not read shipped waterfall");
            placement(PrefabAssetArchive::load(bytes));
        }
        std::cout << "Waterfall prefab checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
