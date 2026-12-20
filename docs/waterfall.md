# Waterfall prefab

Import [waterfall.weprefab](../assets/prefabs/waterfall.weprefab) through **Scene
editor → Prefab assets → Open .weprefab → Place instance**. Position the actor
at the centre of the cliff lip. Local X spans the width, local Y points up and
local +Z points downstream. For the supplied 4 m drop, place the lip 4 m above
the receiving water. Rotate the root around Y to aim the falls.

The default `Curtain` profile speeds up with descent and separates at the edges.
Aerated water and foam drift downstream, with low droplet arcs and separate mist.

Choose `ClearSpillway` for a narrow outlet. Its transmissive sheet can flare from
the lip into a wider impact and breaks into aerated strands toward the pool.
A 16-frame breakup atlas separates the rising splash into clusters of droplets.
Faster churn and slower outer foam move independently around the impact.
The level supplies the outlet, upstream channel and receiving
[`MaterialShader::Water` surface](water.md). The ripples appear on World-layer water near the impact elevation in views
that include the source's visibility mask. The sheet, foam and particles can
also be used alone.

## Generate a definition

The native `waterfall_prefab` tool writes a self-contained file the editor can
open. Build the `waterfall_prefab` target, then run, for example,
`waterfall_prefab Cascade.weprefab --width 5 --drop-height 7 --flow-speed 2 --spray-intensity 0.6`.
Omit the four options to generate the default curtain. Set `profile`, `lipWidth`
and `impactOffset` in C++ to build a clear spillway. Instantiate it directly or
save it as a prefab for editor placement.

```cpp
#include "engine/scene.hpp"
#include "engine/waterfall.hpp"

void placeFalls(engine::Scene& scene) {
    engine::WaterfallSettings settings;
    settings.profile = engine::WaterfallProfile::ClearSpillway;
    settings.width = .8f;
    settings.lipWidth = .30f;
    settings.dropHeight = 3.f;
    settings.impactOffset = .55f;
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
| `width` | 3 m | 0.25–64 m | Curtain width, or impact width for a clear spillway |
| `dropHeight` | 4 m | 0.25–64 m | Lip-to-pool height |
| `flowSpeed` | 1.5 m/s | 0–10 m/s | Texture travel, optional contour motion, emission rates and ripple cadence. Zero holds the sheet and foam still and disables particles and ripples. |
| `sprayIntensity` | 1 | 0–2 | Impact particle density. Zero preserves the foam and ripples. |
| `profile` | `Curtain` | `Curtain`, `ClearSpillway` | Selects the falling sheet and impact presentation. |
| `lipWidth` | 0 | 0 or 0.05 m to `width` | Clear-spillway outlet width. Zero uses `width`. The curtain requires zero. |
| `impactOffset` | 0 | 0 or 0.05–64 m | Downstream reach for either profile. Zero uses `min(dropHeight × 0.32, 1.2 m)`. |

The local impact centre is `(0, -dropHeight, waterfallImpactOffset(settings))`.
The sheet, foam and impact sources use that reach. In a clear spillway, both
mesh pivots lie at the contact so foam sorts over the film. Scale the sheet
about that pivot to drain it. The actor origin stays at the lip. Each instance has its own
transform and particle pools. Instances share immutable mesh, texture and material
resources, including the two optional spillway deformation targets.

To move the contour, bind the clear sheet once using the `waterfall.sheet`
key in `PrefabInstanceComponent::bindings()`. Resolve that binding's node on
the instance as a `MeshComponent`. On each simulation update, call
`sheet.setMorphWeights(engine::spillwayMorphWeights(settings, seconds))`.
Give each placement a different time offset to avoid synchronous motion.
The two weights move a travelling fold while keeping the lip, pool and fall
height fixed. Zero flow returns two zero weights. Without an animation driver,
the sheet retains its original shape while the material scrolls. The gallery
uses an example component to advance the weights. Archives retain the targets
and current mesh weights. The host owns the clock and animation driver.

Use `PrefabAssetArchive::save(asset)` to export the generated resources and
components in the existing archive format. Invalid settings throw before any
asset is published. The level owns water transport, collision, buoyancy and
such gameplay behavior as valves and pump shutoff.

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
in the browser playground. Add `&profile=clear` to select the clear spillway,
or use `&drop=short` or `&drop=tall` for the 1.5 m and 8 m curtains. Add
`&view=side` to see the join from upstream to the lip.
The gallery stream matches the direction, speed and texture phase at the lip.
On Windows run `webengine_water_windows --backend d3d12 --waterfall` for the
curtain or `webengine_water_windows --backend d3d12 --spillway --view side` for
the clear spillway. Select `--backend dawn` for a build with that backend. Use
`--drop short|standard|tall` and `--view front|side` to frame the fall.
The Windows gallery uses the arrow keys to orbit and Space to pause.

Run the `waterfall` CTest for settings validation, outlet and impact geometry,
pinned moving folds, independent placements, archive reopening and ripple priority.
With the playground served at `DEMO_URL`, run `node scripts/waterfall-smoke.cjs`
for motion, pause and preset transitions, including front and side spillway views,
and `node scripts/waterfall-prefab-editor-smoke.cjs` for file import and linked
placement. Both scripts run WebGPU and WebGL 2. Add `--capture image.ppm` to
the Windows gallery command to capture the view after a one-second warm-up.
