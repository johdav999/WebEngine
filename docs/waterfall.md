# Waterfall prefab

Import [waterfall.weprefab](../assets/prefabs/waterfall.weprefab) through **Scene
editor → Prefab assets → Open .weprefab → Place instance**. Position the actor
at the centre of the cliff lip. Local X spans the width, local Y points up and
local +Z points downstream. For the supplied 4 m drop, place the lip 4 m above
the receiving water. Rotate the root around Y to aim the falls.

The curtain speeds up with descent and separates into strands near its edges.
Aerated water and foam gather at the foot and drift downstream. Droplet emitters
throw low arcs across the pool while softer mist rises and drifts downstream.
Ripple sources have staggered starts and different periods, strengths, and
wavelengths. The level supplies
the cliff, upstream stream and receiving `MaterialShader::Water` surface.
The ripples appear on World-layer water near the impact elevation in views
that include the source's visibility mask. The sheet, foam and particles can
also be used alone.

## Generate a definition

The native `waterfall_prefab` tool writes a self-contained file the editor can
open. Build the `waterfall_prefab` target, then run, for example,
`waterfall_prefab Cascade.weprefab --width 5 --drop-height 7 --flow-speed 2 --spray-intensity 0.6`.
Omit the four options to generate the default. Games can also prepare a
definition in C++ and instantiate it directly.

```cpp
#include "engine/scene.hpp"
#include "engine/waterfall.hpp"

void placeFalls(engine::Scene& scene) {
    engine::WaterfallSettings settings;
    settings.width = 5;
    settings.dropHeight = 7;
    auto asset = engine::makeWaterfallPrefab(settings);

    for (float x : {0.f, 18.f}) {
        auto instance = asset->instantiate();
        instance->transform.position = {x, settings.dropHeight, 0};
        scene.adoptChild(std::move(instance));
    }
}
```

| Setting | Default | Range | Effect |
| --- | --- | --- | --- |
| `width` | 3 m | 0.25–64 m | Curtain width and spread of impact effects |
| `dropHeight` | 4 m | 0.25–64 m | Lip-to-pool height |
| `flowSpeed` | 1.5 m/s | 0–10 m/s | Downstream texture travel, emission rates and ripple cadence. Zero holds the sheet and foam still and silences impact effects. |
| `sprayIntensity` | 1 | 0–2 | Droplet and mist density. Zero preserves the foam and ripples. |

`waterfallImpactOffset(settings)` gives the downstream distance from the lip
to the impact centre. Each instance has its own transform and particle pools.
Instances of one definition share immutable mesh, texture and material resources.
Use `PrefabAssetArchive::save(asset)` to export a configured definition. Invalid
settings throw before publishing an asset. The prefab is a visual effect.
Collision, buoyancy and water transport belong to the level's simulation.

## Clocks and water contacts

Advance the scene through its normal host update to emit particles. In a custom
browser host, supply simulation seconds to `Renderer::setWaterTime` each
presentation. The Windows desktop host supplies this clock automatically. Hold
the clock and pause the simulation together to freeze the complete effect.

`WaterRippleSourceComponent` places an expanding ring at its transformed local
origin. The first ring begins at `phase` seconds, then repeats every `interval`
seconds. Only the latest ring from each source is staged. It expires at its
configured lifetime. Sampling the same time yields the same ripple age, including
after a seek. Unrelated game contacts supplied through `setWaterInteractions`
take priority. Remaining slots in the 16-contact per-view budget go to active
sources in scene traversal order. Disabling a source or its parent removes its
contribution on the next collection. Scene archive v46 persists the sources.

## Preview

Open `?scene=waterfall&renderer=webgpu` or `?scene=waterfall&renderer=webgl2`
in the browser playground. Add `&drop=short` or `&drop=tall` for the 1.5 m and
8 m examples, and `&view=side` to see the join from upstream to the lip.
The gallery stream matches the direction, speed and texture phase at the lip.
On Windows run
`webengine_water_windows --backend d3d12 --waterfall` or select `--backend dawn`.
Use `--drop short|standard|tall` and `--view front|side` to choose the starting view.
The Windows gallery uses the arrow keys to orbit and Space to pause.

Run the `waterfall` CTest to exercise the generated definition and the shipped
asset, including multiple placements, particle independence, archive reopening
and ripple priority. With the playground served at `DEMO_URL`, run
`node scripts/waterfall-smoke.cjs` for motion, pause and preset transitions
and `node scripts/waterfall-prefab-editor-smoke.cjs` for file import and linked
placement. Both scripts run WebGPU and WebGL 2. Add `--capture image.ppm` to
the Windows gallery command to capture the view after a one-second warm-up.
