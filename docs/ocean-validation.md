# Spectral ocean validation — 2026-11-15

This report covers the local integrated checkout, including preserved unrelated
anisotropic-filtering work. No commit, push or consumer engine-pin update was
performed. [Implementation contracts](ocean.md), [plan](ocean-upgrade-plan.md) and
[donor provenance](ocean-donor-provenance.md) describe the scope.
The checkout's base commit is `90370ef27e6ab19f933cb87b76b4a77ddf6fa22c`; the tested
ocean additions are uncommitted. Exact local artifact hashes are recorded in
`build/evidence/ocean/artifact-hashes.json`.

## Executed checks

| Target | Evidence | Result |
| --- | --- | --- |
| Native Windows CPU | Release ocean tests; FFT symmetry, tiling/loop, seeds, disjoint bands, unit normals, wakes, foam, atomic failure, input masks/timing, budgets and immutable lifetime | Passed |
| Browser Wasm CPU | Same ocean tests under Node, built with repository Emscripten 6.0.11 | Passed |
| Windows contracts | ocean, water, material, scene_archive, persistence, camera_follow, physical_surface, spline_route, terrain_paging, terrain | 10/10 passed |
| HLSL compilation | 14 water-relevant vertex/pixel/shadow/skin/instance/wind entries, pinned DXC, `-O3 -WX`; full Windows renderer subsequently built | Passed |
| Browser WebGPU | Ocean pixels, actual preset/reset controls, pause/resource stability, cascades, foam, hidden-emitter wakes, retained wake propagation, recovery, ordered views, underwater capture, MSAA and resize | Passed |
| Browser WebGL2 | Same ocean checks, forced WebGL2 rather than automatic fallback | Passed |
| Windows Dawn | 11 deterministic captures plus runtime diagnostics; motion, pause, cascades, foam, hidden-emitter geometric wakes, underwater, MSAA and resize | Passed |
| Windows direct D3D12 | Same deterministic capture matrix | Passed |
| Ordinary browser water | Existing water-smoke.cjs on both backends: waves/ripples/reflections, pause, alpha/winding, MSAA, ordered views, resize/recovery, return/restart, orbit and archives | Passed |

Both native renderers and both browser renderers reported effective 4x MSAA for
the requested four-sample case. Native Dawn identified an NVIDIA GeForce RTX 5060
Ti on D3D12. The browser regression ran Chromium 156.0.8078.4. Browser tests used
an isolated `build/ocean-browser-site` served on loopback, not a shared stale port.

Representative changed-pixel counts in the bounded test regions:

| Renderer | Spectral time 0 versus 1 | Foam visible versus hidden |
| --- | ---: | ---: |
| Browser WebGPU | 188516 | 144544 |
| Browser WebGL2 | 204737 | 131842 |
| Windows Dawn | 86436 | 67906 |
| Windows direct D3D12 | 86441 | 67930 |

The three-cascade deterministic frame reported maximum foam coverage about .360
on every target. Paused ocean revisions and pixels remained unchanged. These
counts establish visible changes in these fixtures, not a performance benchmark
or equivalence between different browser/native scene layouts.

## Evidence and commands

Local generated evidence is under `build/evidence/ocean/`:

- `native-tests.log`, `wasm-tests.log`, `browser-build.log`.
- `browser-results.json`, `windows-results.json` and browser PNG captures.
- `dawn/` and `d3d12/`: PPM captures and per-case `diagnostics.json`.
- `gerstner-regression/result.json`: existing ordinary-water regression.
- `build/evidence/ocean-shader-compile/`: independently compiled shader entries.

Build and run:

```powershell
cmake --build build/windows-desktop --config Release --target webengine_water_windows ocean_tests water_tests material_tests scene_archive_tests persistence_tests --parallel 6
ctest --test-dir build/windows-desktop -C Release -R '^(ocean|water|material|scene_archive|persistence)$' --output-on-failure
$env:EMSDK_QUIET='1'
. .\.tools\emsdk\emsdk_env.ps1
cmake --build build/web-release --target web_assets ocean_wasm --parallel 6
node build/web-release/ocean_wasm.js
$env:NODE_PATH=(Resolve-Path build/detail-browser-tools/node_modules).Path
$env:BROWSER_EXECUTABLE='C:\Users\Johan\AppData\Local\ms-playwright\chromium-1248\chrome-win64\chrome.exe'
$env:DEMO_URL='http://localhost:8198'
node scripts/ocean-smoke.cjs browser
node scripts/ocean-smoke.cjs windows build/windows-desktop/Release/webengine_water_windows.exe
```

The server must serve the fresh build specified by `DEMO_URL`. Managed execution
required the installed Windows SDK registry and browser/server process access
outside the filesystem sandbox; those approved local operations are not deployment.

## Corrections and acceptance limits

Validation corrected native initial publication before scene activation and
aligned foam UVs with texture sample centres. Numerical tests assert the latter.
The spectral-to-ordinary demo restart now restores the undeformed source grid;
both browser backends passed a dedicated pixel comparison after return/reopen.
Wake fixtures hide the source model so its motion cannot satisfy water-pixel
checks. Shared resource caches retain bounded fence/frame history; paused frames
do not rebuild ocean assets.

The installed engine skill and CatGame copy were both updated and checked,
preserving their existing guidance. API reference, architecture, provenance and
source/binary licence packaging were updated in the same task.

Native captures drive public APIs and demo policy, not automated pointer/keyboard
acceptance of every native checkbox. Browser preset/reset controls are exercised
through the actual DOM controls. Underwater, MSAA and resized ocean captures
establish rendered integration; the existing water numerical/persistence tests
cover material contracts, and the ordinary browser suite covers prior behaviour.

No physical Android/iOS device, non-Chromium browser, sustained mobile budget,
large-world ocean streaming, GPU FFT or native device-loss recovery was qualified.
The delivered implementation uses bounded CPU FFT and replacement immutable
render resources. Infinite geometry/LOD, shallow-water breaking, obstacle-aware
fluid dynamics and automatic vessel physics remain outside this implementation.
