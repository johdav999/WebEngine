# Ocean boat buoyancy validation — 2026-11-16

This records local execution, not a mobile-device qualification. The implementation
uses pinned Jolt 5.3.0 `BodyInterface::ApplyBuoyancyImpulse` through a portable
rigid-body command. [Physics contracts](physics.md#fluid-buoyancy-and-drag) and
[ocean boat behavior](ocean.md#floating-boat) describe ownership and limitations.

## Verified

| Target | Evidence | Result |
| --- | --- | --- |
| Native core | Release CTest buoyancy, ocean, physics | 3/3 passed |
| Browser Wasm core | Same buoyancy suite under Node, repository Emscripten 6.0.11 | Passed |
| Browser WebGPU | Rendered hull, heave/pitch/roll diagnostics, drift, actual Application fixed ticks, pause, reset, exit/restart | Passed |
| Browser WebGL2 | Same rendered and lifecycle checks | Passed |
| Windows Dawn | Rendered spectral/foam/wake regression plus floating/drifting captures and actual DesktopHost fixed ticks | Passed |
| Windows direct D3D12 | Same capture/physics matrix | Passed |
| Browser ocean regression | Both backends: existing spectra, cascades, foam, wakes, pause, recovery, MSAA, ordered views, underwater, resize and ordinary-water restart | Passed |

Core checks cover dry rejection, half-submerged floating equilibrium, restoring
roll torque, linear/angular drag, malformed input without velocity mutation,
static/sensor/inactive rejection, horizontal-displacement inversion, wave-driven
flotation, passive drift, reset/teardown and identical authoritative results with
30 Hz versus 120 Hz presentation partitioning at fixed 60 Hz physics.

The 12-second core wave fixture reported roughly 2.11 m vertical range, 0.439 rad
maximum pitch, 0.384 rad maximum roll and 0.230 m maximum difference between body
origin and fitted fluid plane. All 720 steps applied buoyancy and no surface
queries missed. The following passive-drift phase retained stable flotation.
This is a deterministic behavior check, not a performance benchmark.

Browser checks use the 64-resolution gallery and actual DOM preset/propulsion/reset
controls. Diagnostic positions and angles come from the authoritative Jolt actor,
not interpolated meshes or a simulated UI. The exact-time inspection path advances
Scene fixed ticks; a separate unpaused phase verifies normal Application scheduling.
Native capture fixtures likewise include a real unpaused DesktopHost phase.

## Artifacts and reproduction

Evidence is in `build/evidence/buoyancy/`:

- `browser-buoyancy.json`, `webgpu-floating.png`, `webgl2-floating.png`, and drift images.
- `native/dawn/` and `native/d3d12/`: PPM captures and `diagnostics.json` including boat height, pitch, roll, wet steps, query misses and renderer state.
- `native/windows-results.json`: image-change checks and backend confirmation.
- `ocean-regression/`: existing browser ocean smoke captures and results.

```powershell
cmake --build build/windows-desktop --config Release --target buoyancy_tests ocean_tests physics_tests webengine_water_windows --parallel 6
ctest --test-dir build/windows-desktop -C Release -R '^(buoyancy|ocean|physics)$' --output-on-failure
$env:EMSDK_QUIET='1'
. ./.tools/emsdk/emsdk_env.ps1
cmake --build build/web-release --target web_assets buoyancy_wasm --parallel 6
node build/web-release/buoyancy_wasm.js
# Serve the published dist folder on an isolated loopback port first.
$env:NODE_PATH=(Resolve-Path build/detail-browser-tools/node_modules).Path
$env:DEMO_URL='http://localhost:8200'
node scripts/buoyancy-smoke.cjs
node scripts/ocean-smoke.cjs browser
node scripts/ocean-smoke.cjs windows build/windows-desktop/Release/webengine_water_windows.exe
```

Set `BROWSER_EXECUTABLE` to installed Chromium if Playwright's default browser is
absent; the run used Chromium 156.0.8078.4. Windows SDK access and Chromium/server
process launches required execution outside the managed sandbox. Native renderer
diagnostics identify the NVIDIA RTX 5060 Ti hardware adapter. Browser screenshots
and native captures were inspected visually.

The demo uses a five-sample fitted plane beneath one convex hull. It does not
claim curved-surface hull-volume integration, flooding, slamming, a collidable
lakebed/pier, large-world water, physical mobile acceptance or sustained mobile
performance. Ordinary water presets retain their prior scripted interaction
markers; the dynamic boat belongs to spectral presets. No scene-archive format
change was required. Both installed and CatGame engine-skill copies were updated;
the CatGame engine revision itself was not changed.
