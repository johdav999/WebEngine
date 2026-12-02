# Scene spatial queries

`SceneSpatialIndex` in `engine/scene_spatial_index.hpp` is an optional,
owner-thread broad phase in `engine_core`. It stores two bounding-volume
hierarchies. Actor queries use authoritative world-space origins. Mesh queries
use the current presentation transforms, including physics interpolation and
skeletal bounds. Build either tree independently with
`SceneSpatialIndexOptions`.

```cpp
engine::SceneSpatialIndex index;
std::vector<engine::ComponentId> visible;
std::vector<engine::ActorId> nearby;

index.refresh(scene);
index.queryMeshes(scene, camera.frustum(aspect), visible,
                  camera.visibilityMask());
index.queryActors(scene, worldPoint, 14.0f, nearby);
```

The same `queryActors` and `queryMeshes` names accept a box (minimum and
maximum), a sphere (center and radius), or a frustum. Results replace caller
storage and are sorted by handle slot. Mesh radius and box queries use
conservative world AABBs. A bulk instance component returns one handle for
its combined bounds. Frustum queries account for transformed local mesh bounds
and include unbounded or culling-disabled meshes conservatively. Use the
optional mesh visibility mask to restrict candidates.

Refresh once after the authoritative or presentation changes relevant to the
queries you intend to batch. A refresh traverses the hierarchy, detects
membership changes and rebuilds the affected tree. When membership is stable,
it reuses the tree topology and refits the bounds. Direct transform, mask or
resource edits are reflected at the next refresh. Destroyed, pending-removal
and inactive handles are checked again at query time. The cache owns copied
data and handles and can be refreshed against a replacement scene. It rejects
queries against a different scene until it has a publication for that scene.

Use `engine_ai` and `engine/ai.hpp` to call
`querySightCandidates(scene, index, observer, nearby, sightSettings)` for a
range-filtered list that excludes the observer. Apply game filters and use
`observeActor` to test direction and physics occlusion. Actor indexing follows
simulation transforms even if the engine is also indexing interpolated meshes.

The renderer continues to collect shadow casters and other secondary-pass
geometry through `Scene::collect`. Use the index when the application needs
repeated bounded queries within a shared refresh. Measure refresh plus queries
for the application's movement and content distribution.

## Verification

Configure with `BUILD_TESTING=ON`, build `scene_spatial_index_tests` and run
`ctest --test-dir <build> -R "^scene_spatial_index$" --output-on-failure`.
Add `-C Release` for the native Visual Studio build. Pass `--benchmark`
to the executable or its Node-compatible Wasm launcher for the dense-scene
comparison.

The 12,544-actor fixture gives each actor a mesh and issues 64 queries per
batch. Windows Release and desktop Edge with Emscripten 6.0.11 returned 2,278
actor-radius and 7,065 mesh-frustum hits each. Timings are medians in
milliseconds across five runs on this machine. Each refresh column measures
one refresh separately from the query batches.

| Target | Actor scan | Actor index | Mesh scan | Mesh index | Rebuild | Moving refit |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Windows Release | 23.17 | 0.05 | 297.65 | 0.72 | 13.17 | 5.83 |
| Desktop Edge Wasm | 25.8 | 0.2 | 232.8 | 0.8 | 9.2 | 5.0 |

The fixture also checks stale handles, disable and mask changes, failed
refresh, nested transforms, animation bounds, physics interpolation and
sight candidate filtering. Query timings include result collection and handle
checks. Full draw collection performs additional work and is measured
separately by the fixture.
