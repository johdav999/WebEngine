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

using namespace engine;

namespace {
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

bool near(float a, float b) { return std::abs(a - b) < .001f; }

const MeshComponent& sheet(const Actor& actor) {
    for (const auto* mesh : actor.getComponents<MeshComponent>())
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
