# Runtime procedural cells

`engine/procedural.hpp` provides deterministic placement and a portable
decorative scene projection. It uses the same global jittered lattice as
the foliage generator. An immutable catalogue defines one or more rules
with a seed, minimum spacing, density, slope/height limits, surface mask,
scale range and weighted static mesh variants.

```cpp
engine::ProceduralRule rocks;
rocks.id = 10;
rocks.minimumSpacing = 3;
rocks.variants = {{1, 4, roundRock}, {2, 1, angularRock}};
engine::ProceduralDefinition definition;
definition.seed = worldSeed;
definition.rules = {rocks};
auto catalog = engine::ProceduralCatalog::create(std::move(definition));

engine::ProceduralStream stream(scene, catalog, sampleGround);
stream.setFocus({playerPosition.x, playerPosition.z});
stream.update();
```

The sampler returns height, normal and surface mask for an X/Z position
or an empty value for absent terrain. Samples must use source-space
terrain or equivalent application data. They are called synchronously and
must preserve scene and stream state. Stable placement IDs contain the
rule and signed global lattice coordinates. Cells own half-open X/Z bounds,
so points on borders belong to one cell. Minimum spacing holds within a
rule across cell boundaries. Variant IDs and weights select assets
independently of catalogue insertion order. Distinct rules have independent
lattices and can overlap.

### Placement along splines

Set `ProceduralRule::splinePlacement` to replace a rule's lattice with
stations on a world-space `SplineAsset`. For example, place roadside posts
every four metres, starting one metre along the route and offset two metres
to the right of travel.

```cpp
posts.splinePlacement = engine::ProceduralSplinePlacement{
    .spline = road, .spacing = 4, .phase = 1, .lateralOffset = 2,
    .alignToTangent = true
};
```

Arc length controls spacing. The surface sampler controls height, slope
and masks at the offset X/Z position. Alignment points local +Z along the
horizontal tangent. Disabling it uses seeded yaw. Tight bends and crossing
routes can place different stations close in X/Z. Closed routes omit the
repeated endpoint and preserve spacing across closure.

The catalogue indexes at most 262,144 stations, grouped by the same
half-open cells as scatter. The per-cell candidate budget covers both
placement modes. Changing the spline requires a new catalogue. Placement
IDs contain the rule ID, station ordinal and zero. Source edits and local
exclusions reuse the same stream invalidation and identity contracts.

`generateProceduralCell` returns the placement data without a scene and
can feed a game's own simulation or prefab projection. `ProceduralStream`
uses the same function and publishes ordinary `MeshInstancesComponent`
groups by rule and variant. Generated root actors are archive-transient.
No physics bodies or persistent game IDs are installed. Persist the
catalogue identity, seed and application edits in the game and reconstruct
the projection when loading.

Set focus from gameplay or a camera. `update` prepares a bounded number
of requested or dirty cells on the owner thread. Nearest cells in the
generation radius take priority, with an optional outer retention band.
All candidates for the current update are staged before replacing resident
actors, so an invalid sample or failed preparation keeps the previous
geometry. Consumers can inspect `stats`, `cellActor` and `placements`.
Keep generated actor mutation in the stream. Placement spans borrow resident
storage until the next publication.

Call `invalidate(area)` after a localized source change or
`setExclusions(areas)` to change the runtime spatial masks. Exclusion edits
invalidate cells intersecting added or removed rectangles. Cells outside
that area keep their actor handles and cached geometry. Call
`cancelPending()` to pause requests while retaining published cells, then
`setFocus` to resume. The projection is synchronous between calls, so
no worker callbacks can publish retired cells. Destroy or explicitly clear
the stream before destroying its Scene.

The runtime consumes the existing mesh instancing path on browser and
Windows. Run `procedural_tests` natively or `procedural_wasm_tests.cjs` with
Node to check cross-cell determinism, weighted selection, invalidation,
budgets, cancellation and transient scene publication.
