# Scriptable scene pipeline

Resolve the game's actual WebEngine pin before using these tools. See engine-root
`docs/scene-pipeline.md` for setup, patch fields and current validation. Use this
workflow for built-in scene archives and capture from the game itself when its
custom components or gameplay callbacks need to run.

1. Use the applicable asset skill or MCP connector to generate or select a
   reviewed GLB and its local companion files. Record the source and optional
   provider/reference in the game's versioned cook recipe. Keep logical IDs
   stable. Record scale, axes, LOD, selected material slots and collision policy.
2. Build native `asset_cook` and `scene_tool`. Run
   `python tools/scene_asset_recipe.py --recipe FILE --asset ID --cache CACHE --output PACKAGE --cooker EXE`
   to get the immutable mesh path and collision policy. Verify slot compatibility
   after reimporting regenerated assets.
3. Run `python tools/scene_tool.py --tool EXE inspect SCENE --id SAVED_ID`
   to see typed property keys. Use `apply SCENE PATCH` for a dry run.
   Review the operation report and use `--expect-source SHA256 --expect-result SHA256 --output NEW_SCENE`
   to publish to a fresh archive. The input is the undo checkpoint.
   Use rebind_asset for all tagged placements or rebind_mesh for one saved component.
4. Build the `scene_validation` target using the Windows and pinned Emscripten
   setups. Run `scripts/scene-validation-smoke.py` with both outputs, the archive
   and any expected collider IDs. Inspect fixed-view PNGs and the JSON report for
   archive issues, frame timing, upload deferrals and tracked resource bytes.
   Use same-renderer baselines for pixel comparisons.

Run `scripts/scene-pipeline-smoke.py` for the recipe-to-archive-to-capture
regression. Dense opaque draw ordering is a shared renderer preparation behavior
and needs no game setting. Use `instancing_tests --benchmark` and
`instancing_wasm_tests.cjs --benchmark` for the isolated collection workload.
Retain separate browser and Windows evidence for the selected game revision.
