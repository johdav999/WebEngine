# Asset cooking and release packages

WebEngine can cook a GLB, an image, or one terrain patch into a typed binary object. Games own the recipe, logical IDs, region boundaries, collision and foliage rules, and the set of assets required before handing control to a player. The same package works with Windows and browser builds.

## Build a package

Build the native host tool once, then run the recipe driver with Python 3.9 or newer. Paths to source assets in a recipe resolve relative to the recipe file. The fixture exercises all three asset kinds and an external GLB texture. [Example recipe](../tests/fixtures/cooking.json)

```powershell
cmake --build build/windows --config Release --target asset_cook
python tools/cook_assets.py --recipe tests/fixtures/cooking.json --cooker build/windows/Release/asset_cook.exe --cache build/cook-cache --output build/cooked
python tools/stage_cooked_package.py build/cooked build/first-release/assets/cooked
```

The last command creates a fresh distribution directory containing one manifest and exactly its referenced objects. It verifies sizes and SHA-256 hashes while copying. It can run while another cook publishes a newer manifest. The build cache and source files stay on the build machine.

| Recipe field | Behaviour |
|---|---|
| `version`, `assets` | Use version 1 and 1–4,096 entries. |
| `id` | Case-sensitive logical path up to 1,024 ASCII characters. Use letters, digits, dots, underscores, hyphens and slash-separated segments. Empty, `.` and `..` segments are invalid. |
| `kind`, `source` | `mesh` takes GLB, `texture` takes an image supported by `Texture::loadMemory`, and `terrain` takes a heightmap or encoded `TerrainPage`. The source file limit is 32 MiB. |
| `dependencies` | Optional list of up to 64 other IDs in the recipe. Edges participate in build invalidation and scene preparation. Dependency chains can be up to 64 entries deep. |
| `settings` for meshes | The default generates conventional LODs for static geometry and preserves skinned and morph meshes. Explicit `lods: true` requires static geometry. Use `lods: false` to retain the imported base geometry. |
| Mesh import settings | Optional `scale` (uniform, 0.000001–1,000,000), `axes` (`gltf` or `z-up`), indexed `materials` factors, and collision policy (`none` or `static-mesh`). See the [scripted recipe workflow](scene-pipeline.md#prepare-a-generated-or-selected-asset). |
| `provenance` | Optional authoring object containing string `provider` and `reference` values. Provenance is returned by the binding tool and stays outside the cooked bytes. |
| `settings` for terrain | Heightmap defaults are `page=0`, `chunkCells=32`, `spacing=[1,1]`, `minHeight=0`, `maxHeight=1`, `textureMeters=4`, and `lodLevels=3`. Red-channel values map linearly to height. Each ID selects one row-major page with a sampling halo. Use `{"format":"page"}` for a game-authored binary `encodeTerrainPage` input with its own layout, weights and physical surfaces. |

An edit to a shared heightmap invalidates recipe entries sourced from that file. Games that need independent terrain rebuilds can supply one source page per chunk. A declared texture dependency makes the texture available in the preparation set. A game can bind it as a material override. GLB material bindings and referenced image data are embedded in the cooked mesh.

## Cache and publication

The driver snapshots the input passed to the compiler. For GLBs it also records the images the importer actually resolves. A key includes the input bytes, the normalized cook settings, transitive dependency keys, consumed companion hashes, cooker version, host executable hash, recipe-driver hash and target format. The current target is `portable-v1`. Moving the build or changing a timestamp can reuse identical inputs.

The native compiler reads back every new result with its typed runtime decoder. Cache hits verify the stored record and payload size/hash. Build records, objects and manifests are written through private sibling files and atomically replaced. Publishing the manifest last keeps its entire referenced generation readable through failed or overlapping cooks. Concurrent builders can duplicate work on a miss. Old objects remain available to readers of earlier manifests. Stage into a fresh directory to exclude them from a release.

## Attach cooking to a game build

After adding WebEngine and defining the game's executable, attach its recipe to that target. This runs the cache check when the target is built, including when only an imported image has changed.

```cmake
webengine_cook_assets(my_game
  RECIPE "${CMAKE_CURRENT_SOURCE_DIR}/content/world.json"
  OUTPUT_DIR "$<TARGET_FILE_DIR:my_game>/assets/cooked"
  CACHE_DIR "${CMAKE_BINARY_DIR}/asset-cook-cache")
```

For a browser cross-build, set `WEBENGINE_HOST_ASSET_COOKER` to the absolute path to the native compiler. Use the browser site's served assets directory for `OUTPUT_DIR`. Ship `asset-worker.js`, `asset_decode.js` and `asset_decode.wasm` together. A consumer can pass `HOST_COOKER` directly to the function.

The stock browser and Windows application targets accept an optional CMake `WEBENGINE_ASSET_RECIPE` path. Building the selected target stages `assets/cooked` under `dist` or beside the Windows executable. The stock Windows ZIP packager includes the referenced generation when the build has this option configured. Its launcher accepts a maximum of 4,096 files across the complete distribution, including executables and support files. Mounting the package and selecting startup assets remain application code.

## Mount and activate

Load the manifest through `AssetManager` and retain the request until publication. The browser adapter is `browserCookedManifestLoader("assets/cooked/manifest.wecook")`. With the default Windows asset directory, use `executor.assetLoader<CookedManifest>(files, "cooked/manifest.wecook", CookedManifest::parse, {CookedManifest::maxBytes, 30000})`. Service the manager using normal application frames.

Once the request yields a manifest, mount its typed registrations on the owner thread. Mount checks all IDs and stages every loader and dependency edge before publishing. An ID collision or factory failure preserves existing registrations. Mounting performs no object reads.

```cpp
// On the application owner, once for this manifest.
auto manifest = manifestRequest.get<engine::CookedManifest>();
manifest->mount(app.assets(), [&](const engine::CookedAssetEntry& entry) {
#ifdef __EMSCRIPTEN__
    return engine::browserCookedAssetLoader("assets/cooked", entry);
#else
    return executor.cookedAssetLoader(files, "cooked", entry);
#endif
});
const std::array roots{engine::AssetId{"level/model"}};
auto preparation = std::make_shared<engine::AssetPreparation>(
    app.assets(), manifest->closure(roots));
app.prepareScene(nextScene, preparation, [](engine::Scene& scene, const engine::AssetPreparation& ready) {
    auto mesh = ready.get<engine::Mesh>(engine::AssetId{"level/model"});
    scene.spawn("Level model").addComponent<engine::MeshComponent>("Mesh", mesh);
});
app.requestTransition(nextScene);
```

The closure deduplicates shared prerequisites. Only requested roots and their prerequisites are loaded. A failed dependency keeps the current scene active. Release the individual request or preparation to drop its interest. The Windows executor owns worker lifetimes and must remain available for subsequent loads. Its default queue admits 64 pending jobs plus two active workers. Keep readiness sets within configured capacity or preload them in groups. [Asset loading](assets.md) · [Windows executor](windows-background-assets.md)

Windows verifies and hydrates each object on its worker. Browser workers fetch and SHA-256-check the bytes, then transfer them to the Wasm owner for bounded validation and hydration. Both adapters default to a 32 MiB source cap and a 256 MiB result budget. RGBA mip chains can make a cooked texture substantially larger than the original PNG. For example, a 2,048-square RGBA image with three semantic mip tails takes just over 32 MiB. Set `options.source.maxBytes = 64 * 1024 * 1024` in `BrowserDecodeOptions` or `AssetDecodeOptions` for an object of that size. Split packages or size both budgets for your content. The manifest cap is 4 MiB and each object is limited to 256 MiB.

## Finished data and GPU readiness

The cooked envelope uses a distinct magic and version, a typed root, a length and a CRC. Its fields reuse the archive resource table for shared materials, textures and skeletons. Conventional meshes store finished LOD buffers and thresholds. Texture objects share level zero across their color, data and normal chains and store each lower level. Cooked terrain includes one patch, its source samples and its finished chunk mesh with LODs. Hydration validates the buffers, including hole topology where applicable. Applications can still query the terrain and opt into collision. Existing clustered geometry has its own page format. [Scene archives](scene-archives.md) · [Terrain](terrain.md)

CPU publication uses the existing scene boundary. On-demand drawing creates graphics resources under the active backend's upload rules. Games can also prepare an inactive scene's render resources before committing a transition.

On the owner thread, call `Renderer::prepareSceneRendering(candidate)` in a
browser host or `DesktopHost::prepareSceneRendering(sceneId)` on Windows after
building the candidate from its validated CPU assets. Poll the returned
`RenderPreparation` while the current scene continues rendering. The ticket
moves through `CpuReady`, `Preparing`, `WaitingForGpu`, and `GpuReady`. Request
the normal scene transition at `GpuReady`. During the transition, the first
complete target window frame submitted for presentation moves the ticket to
`FirstFrame`. The app can use that milestone to release an input gate. It marks
engine submission, without a display-hardware timestamp.

The request snapshots conventional mesh draws and material parameters. The
snapshot retains asset data and uses the scene's runtime identity. It borrows
neither scene nor camera. Rendering services the request after drawing the
foreground, and completes it after a WebGPU/Dawn queue callback, WebGL2 fence,
or direct D3D12 fence. The snapshot warms mesh and material resources and
ordinary mesh/shadow pipeline variants. View-dependent LOD and terrain pages,
render targets, environment, FX, GUI, and specialized pass variants still use
their normal lazy paths. The browser only reports `FirstFrame` after a target
window frame completes without deferred asset draws.

Set `RenderPreparationOptions::budget` for soft per-frame time, bytes and
draw-work limits. A draw can need several resources, so one draw can exceed the
target. Unsupported input or backend errors can end the request in `Failed`;
`progress().error` describes the failure. Cancelling or replacing a request
leaves the active scene bound. Restart preparation after changing candidate
assets. Cache invalidation and graphics recovery restart unfinished tickets
against the new cache. [GPU upload admission](mobile-assets.md#gpu-upload-admission) ·
[Material texture mip residency](mobile-assets.md#material-texture-mip-residency)

## Verification

The `texture_mip_render_tests` fixture keeps a loading scene bound while
preparing a candidate, commits at `GpuReady`, and checks the first submitted
candidate frame. `scripts/texture-mip-residency-smoke.py` exercises the fixture
in Chrome WebGPU and WebGL2 and on Windows Dawn and direct D3D12. On
2026-12-17 the four backends passed both the default and capped mip variants
and restored the initial tail after injected device loss.

Enable `WEBENGINE_BUILD_COOKING_TESTS=ON` in the native and Wasm configurations. For Wasm also set `WEBENGINE_HOST_ASSET_COOKER` and use the repository-local Emscripten SDK pinned in `.emscripten-version`. Build `cooked_asset_tests`, `cooked_loading_tests` and `cooked_render_tests`. The loader target cooks the fixture package into its output directory.

```powershell
ctest --test-dir build/windows -C Release -R "^cooked_" --output-on-failure
node build/web-release/cooked_asset_tests.js
node scripts/cooked-loading-smoke.cjs build/web-release/cooked-tests
python scripts/cooked-render-smoke.py --exe build/windows/cooked-render/Release/cooked_render_tests.exe --package build/windows/cooked-tests/Release/cooked --evidence build/evidence/cooked-render
python scripts/cooked-render-smoke.py --site build/web-release/cooked-render --package build/web-release/cooked-tests/cooked --evidence build/evidence/cooked-render
```

The JavaScript browser check uses Playwright. The rendered checks use Pillow and, on the browser path, Python Playwright. See the [loader fixture](../tests/cooked_loading_tests.cpp) for a complete two-host example and the [cache tests](../tools/test_cook_assets.py) for failure injection.

| Exercised on 2026-11-19 | Observed result |
|---|---|
| Cache and release staging | Editing one companion PNG rebuilt its standalone texture, the GLB that uses it, and one declared dependent. The independent terrain entry hit the cache. Restoring the original bytes produced four hits. Concurrent builds, interrupted manifest replacement, same-size corruption and staging only the referenced generation passed. |
| Windows Release | Codec round trips, archive and desktop loader regressions, the prepared scene transition, and retaining the active scene after a digest mismatch passed. The stock ZIP contained the manifest and exactly its three referenced objects. Each object's bytes matched its published hash and size. The packaged Windows launcher's integrity check verified all 36 distribution files. |
| Browser Release | The Wasm codec round trips and Chrome HTTP loader checks passed. The browser fetched each of the three objects once. A damaged object failed the pending transition. |
| Rendered output | Native D3D12, native Dawn, browser WebGPU and WebGL2 each drew the four-color cooked grid. With browser admission limited to one resource per frame, WebGPU deferred the first draw for six frames and WebGL2 for three. Both reached a draw with zero deferred uploads. At 8× anisotropy both browser backends charged 20 bytes for the 2×2 texture and its 1×1 cooked mip. |

These fixtures exercise first-launch package loading and rendering. Greywake startup time, sustained frame rate, and physical mobile devices require separate game-level measurements.
