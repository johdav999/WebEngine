# Cooked assets

For source transforms, per-slot material factors and reimport into an existing scene, see the [scriptable scene pipeline](scene-pipeline.md).

Verify the consumer's selected WebEngine revision has `engine/cooked_manifest.hpp`, `engine/cooked_asset.hpp` and `webengine_cook_assets`. The game owns its recipe, world partition, placement, collision policy and readiness roots. Consult the engine's `docs/asset-cooking.md` for the recipe fields and host examples.

Build the native `asset_cook` target. Run `python tools/cook_assets.py --recipe FILE --cooker EXE --cache DIR --output PACKAGE`. The local build cache includes tool, format, source, consumed GLB companion, recipe and transitive dependency hashes. The cooker validates finished typed objects and atomically publishes the manifest after them. For a clean distribution use `python tools/stage_cooked_package.py PACKAGE NEW_DIRECTORY`.

Attach a recipe using `webengine_cook_assets(game RECIPE path OUTPUT_DIR directory)`. For a Wasm cross-build set `WEBENGINE_HOST_ASSET_COOKER` to the native executable. Ship `manifest.wecook` and its content-addressed objects. The v1 recipe supports GLB meshes, image textures, and individual heightmap or binary TerrainPage patches in the shared `portable-v1` target.

Register the manifest through `browserCookedManifestLoader` or the desktop executor's manifest file loader. On the owner call `manifest->mount` with `browserCookedAssetLoader` or `DesktopAssetExecutor::cookedAssetLoader`, then pass `manifest->closure(roots)` to `AssetPreparation` and `Application::prepareScene`. Retain the executor through outstanding and future loads. Browser workers fetch and hash objects, and the Wasm owner hydrates finished buffers. Windows workers verify and hydrate. Games choose when to enable input. CPU readiness can precede GPU upload.

Static meshes can generate conventional LODs. Skinned and morph meshes keep their imported geometry by default. RGBA textures include separate color, data and normal mip tails. Terrain retains source samples and finished patch meshes. To edit texture pixels, discard existing derived mip tails and compressed variants before republishing. Set both source and result limits for the cooked size. A 2K RGBA texture with all semantic mips can exceed the default 32 MiB source limit.

For acceptance enable `WEBENGINE_BUILD_COOKING_TESTS`. Exercise cold, warm, edited, concurrent, corrupt and interrupted builds with `tools/test_cook_assets.py --cooker EXE`. Run Windows `cooked_asset` and `cooked_loading` via CTest, the Node/Wasm codec test, and `scripts/cooked-loading-smoke.cjs` against a matched browser build and a staged release. Check renderer admission using the game's actual assets and selected backends.
