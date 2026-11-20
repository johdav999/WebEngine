# Scriptable scene pipeline

Use the native host tools to prepare a self-contained scene archive for WebEngine
on browser and Windows. Codex can call the tools directly from a skill. The
scene, recipe, patch, and evidence each have file-based inputs and outputs.

## Build the tools

Configure Windows and Emscripten Release builds using the
[repository setup](../README.md#run-on-windows). Use the Emscripten version
in [.emscripten-version](../.emscripten-version).

```powershell
cmake --build build/windows --config Release --target scene_tool asset_cook scene_validation
cmake --build build/web-release --target scene_validation
$sceneTool = 'build/windows/Release/scene_tool.exe'
$cooker = 'build/windows/Release/asset_cook.exe'
```

The Windows validation target requires the desktop host. Authoring uses native
`scene_tool` and Python 3.9 or newer. Browser capture uses Python Playwright and
Chromium. Pillow is used for screenshot checks.

## Prepare a generated or selected asset

Use the relevant generation skill or an asset connector to obtain a reviewed,
local GLB and its companion files. For example, a local TRELLIS job can produce
a GLB, or AssetManager MCP can help locate an existing asset for export. Keep
the source and companion paths together and record the provider and selected
reference in the versioned recipe. The cooker works from those files.

```json
{
  "version": 1,
  "assets": [{
    "id": "town/market-stall",
    "kind": "mesh",
    "source": "market-stall.glb",
    "provenance": {"provider": "local", "reference": "reviewed export"},
    "settings": {
      "scale": 1,
      "axes": "gltf",
      "collision": "static-mesh",
      "lods": true,
      "materials": [{"slot": 0, "baseColor": [0.7, 0.6, 0.5], "roughness": 0.8}]
    }
  }]
}
```

```powershell
$binding = python tools/scene_asset_recipe.py --recipe content/recipe.json --asset town/market-stall --cache build/cook-cache --output build/cooked --cooker $cooker | ConvertFrom-Json
$binding.mesh
```

The returned JSON includes the immutable cooked object path in `mesh`, its
`sha256`, `collision`, source provenance, and cache counts. The recipe uses
logical IDs across source revisions. Geometry scale and optional Z-up conversion
are baked before LOD generation. Z-up maps +Z to +Y and +Y to −Z. Material
settings patch selected imported slots with linear RGB, roughness and metallic
factors from 0 through 1. Review slot ordering when the source changes.
Nonidentity geometry conversion, static collision and explicit LOD generation
require static geometry. The binding passes collision policy to scene editing.
The cooked mesh itself uses the existing shared format and contains no body.
[Cooking and cache behavior](asset-cooking.md)

## Inspect, edit and reimport

```powershell
python tools/scene_tool.py --tool $sceneTool new build/town.wescene
python tools/scene_tool.py --tool $sceneTool inspect build/town.wescene --id camera
$preview = python tools/scene_tool.py --tool $sceneTool apply build/town.wescene content/patch.json | ConvertFrom-Json
python tools/scene_tool.py --tool $sceneTool apply build/town.wescene content/patch.json --expect-source $preview.sourceSha256 --expect-result $preview.resultSha256 --output build/town-next.wescene
python tools/scene_tool.py --tool $sceneTool validate build/town-next.wescene
```

Patch format v1 uses an ordered `operations` array. Use saved string IDs from
`inspect`, independent of display names and runtime handles. Focused inspection
adds registered property keys, types, current values and constraints. Relative
asset paths in operations resolve against the patch directory.

```json
{
  "version": 1,
  "operations": [{
    "op": "place_mesh",
    "id": "market-stall",
    "asset": "town/market-stall",
    "mesh": "../build/cooked/objects/example.wecook",
    "collision": "static-mesh",
    "position": [4, 0, -2]
  }]
}
```

Use the actual `mesh` path from the binding command in place of the example.

| Operation | Fields in addition to `op` and `id` |
| --- | --- |
| `add_actor` | Optional `parent`, `name`, `position`, `rotation`, `scale`. |
| `place_mesh` | `mesh` from the asset binding and optional `asset` logical ID, `collision`, and actor placement fields. Creates `<id>.mesh` and, when requested, `<id>.body` and `<id>.collider`. |
| `place_prefab` | A `.weprefab` path under `prefab`, plus actor placement fields. Capture a reusable actor using `capture-prefab INPUT ID OUTPUT`. |
| `set_transform` | One or more of `position`, `rotation`, and `scale`. These are local XYZ triples with Euler rotations in radians. |
| `set_property` | A registered property `key` and typed JSON `value`. |
| `reparent` | Saved `parent` ID and optional `keep` (`world` by default or `local`). |
| `rebind_mesh` | New `mesh` path and optional `collision`. Target the saved mesh component ID. Omit `collision` to preserve the managed collision policy. |
| `rebind_asset` | Logical `asset` ID, new `mesh` path, and optional `collision`. Updates managed placements of that asset in one operation. Supply `asset` in place of an individual `id`. |

Up to 4,096 operations apply to a detached candidate. A dry run returns a JSON
change report and both archive hashes. Use `--expect-source` and `--expect-result`
during publication to guard against a changed input or candidate. The output
must be a fresh path. To undo, resume from the unchanged input archive. CLI
transactions use the built-in archive and property types.

For reimport, recook the original logical ID and use its new object path in
`rebind_asset` to update tagged placements or `rebind_mesh` for specific
component IDs. Placements retain their transforms and authored instance
overrides. An incompatible material
slot change or unsafe managed collision replacement fails the patch. Keep the
recipe under version control. The archive retains a placement's logical ID and
embeds its mesh resource.

## Capture and audit

```powershell
python scripts/scene-validation-smoke.py --scene build/town-next.wescene `
  --exe build/windows/scene-validation/Release/scene_validation.exe `
  --site build/web-release/scene-validation --evidence build/evidence/town `
  --require-collider market-stall --samples 48
```

The runner snapshots one archive for both hosts and reports its hash. It
captures each authored canvas view with simulation paused. If the archive has
no canvas view, it uses enabled cameras. It collects screenshots, observed
upload deferrals, tracked CPU/GPU resource bytes, and frame mean/p95/p99/max.
The JSON audit includes empty mesh bindings and missing camera follow targets.
Use `--require-collider` with the saved actor IDs whose solid bodies must be
present. Archive decode errors fail the run. Application-owned external region
asset IDs are listed for review. Runtime game callbacks and private custom
component codecs require validation through the game host.

Use `--baseline DIRECTORY --max-image-mae VALUE` to compare each capture against
the same renderer's earlier output. Use `--max-frame-p95-ms VALUE` to gate
performance on controlled test hardware. Measured intervals include host
scheduling and presentation. Byte counters track engine-owned resource payloads.
Available counters depend on the backend. Direct D3D12 exposes its texture bytes
and upload bytes through native diagnostics. Chromium can be selected with
`--browser CHROME_PATH` and launch options such as
`--browser-arg=--enable-unsafe-webgpu`.

## Integrated regression and dense benchmark

```powershell
python scripts/scene-pipeline-smoke.py --tool $sceneTool --cooker $cooker `
  --exe build/windows/scene-validation/Release/scene_validation.exe `
  --site build/web-release/scene-validation --evidence build/evidence/scene-pipeline
cmake --build build/windows --config Release --target instancing_tests
cmake --build build/web-release --target instancing_wasm_tests
build/windows/Release/instancing_tests.exe --benchmark
node build/web-release/instancing_wasm_tests.cjs --benchmark
```

The pipeline regression places two objects and round-trips a prefab, reimports one
logical mesh without rebuilding an independent item, and checks transaction rollback,
saved IDs, placements, typed properties and an observable render change.

### Pipeline validation observed on 2026-11-20

The integrated run produced before-and-after 640×360 captures on Windows Dawn
and D3D12 and desktop Chromium WebGPU and WebGL2, with 24 frame samples per
capture. Each host loaded the same archive for each revision and found both
required solid colliders. All four rendered the larger bound mesh, changing
17,424 to 18,190 pixels by more than 16 RGB levels in at least one channel.
The reports and images are under `build/evidence/scene-pipeline-verified`.
The focused scene CLI smoke passed with mesh and collider rebind, including a
captured prefab. The recipe and cooker suites passed all eight tests.
Browser validation also checked same-archive pixel comparison and the
missing-collider error. Both hosts rejected a truncated archive.

### Dense benchmark observed on 2026-11-20

The dense benchmark measures shared CPU draw collection for 10,000 instances
using one material range or alternating mesh ranges. It checks batch
membership and stable instance order independently of the game loop.
Each case took 100 samples after 12 warmup collections. The benchmark selected
already-ordered opaque draw runs as the first CPU optimization. It skips the
sort when the run is already in the intended order.

| Target | Single range p95, before → after | Alternating range p95, before → after |
| --- | ---: | ---: |
| Windows Release | 12.78 → 7.75 ms | 29.32 → 29.49 ms |
| Pinned Wasm Release in SDK Node | 6.91 → 8.38 ms | 26.87 → 27.62 ms |

Windows showed a reduction for the single-range workload. The Wasm timings did
not establish a speedup. Both targets passed the instancing regression; Windows
also passed the frustum culling regression.
