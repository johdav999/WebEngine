# Temporal motion, material mip residency and spatial queries

Checked against WebEngine `fb39a5c` on 2026-11-20. Resolve the consuming game's
engine pin before using these APIs. The paths under `docs/`, `scripts/` and
`include/` below are relative to that checkout.

## Temporal reprojection

Set `RenderQuality::screenAntiAliasing` to `ScreenAntiAliasing::Taa` or `Taau`.
Screen AA defaults to `Off`. TAAU's `temporalRenderScale` defaults to 0.67.
WebGPU, WebGL2, Windows Dawn and direct D3D12 support depth-matched object
motion for eligible rigid and skinned World draws in a single-view,
single-sample window. The renderer retains the previous presented model
matrices and skin palettes. Image correspondence covers ineligible pixels and
configurations, including water, CPU morphs, wind or bending, clustered LOD,
multiple window views, 4× MSAA, active camera lenses and underwater composition.
Inspect `temporalMotionRigidDraws` and `temporalMotionSkinnedDraws` in the quality
report. Camera cuts, viewport or camera changes, AA mode changes, resize and
graphics recovery restart accumulation. Simulation and offscreen views keep
their own transforms; motion history is transient.

See `docs/rendering-quality.md#screen-anti-aliasing-and-temporal-upscaling` for
eligibility and the 2026-11-20 rendered checks. Run `scripts/screen-aa-smoke.cjs`
against the built playground with each browser backend. Run
`python scripts/screen-aa-windows-smoke.py <lighting-exe> --motion-only` for
native Dawn and direct D3D12.

## Material texture uploads

Enable `RenderQuality::textureMipResidency.enabled` for coarse-first material
uploads. Defaults are disabled, 128 pixels for `initialMaxDimension`, four
levels for `promotionsPerFrame` and 8 MiB for `promotionBytesPerFrame`.
Projected mesh bounds drive promotion, with the largest demand across views.
GPU views or base levels expose the contiguous initialized range. The first
oversized level can exceed the byte target. The GPU cache retains promoted
levels until release or recovery. CPU assets retain their data and the GPU
allocation reserves the full chain. Compare uploaded payload and allocation
separately. Look for `partialMipTextures`, `textureMipResidentBytes`,
`textureMipFullBytes`, `textureMipPromotions` and `textureMipPromotionBytes`.

See `docs/mobile-assets.md#material-texture-mip-residency`. Build
`texture_mip_render_tests` on browser and Windows, then run
`scripts/texture-mip-residency-smoke.py` with the staged `--site` and Windows
`--exe`. The recorded RGBA fixture exercised coarse drawing, promotion and
recovery on all four renderers.

## Scene spatial queries

Include `engine/scene_spatial_index.hpp` from `engine_core`. Choose actor and/or
mesh indexing via `SceneSpatialIndexOptions`. Call `index.refresh(scene)`
once before a batch of box, radius or frustum queries, and refresh again after
relevant state changes. Stable membership allows refitting; membership changes
rebuild the affected tree. Reuse caller-owned result vectors.

`queryActors` uses authoritative actor origins. `queryMeshes` uses presentation
bounds, including physics interpolation, and supports a visibility mask. Bulk
instances return one component handle for their combined bounds. The cache owns
copied data and validates handles. With `engine_ai`, use `querySightCandidates`
from `engine/ai.hpp`, apply game filters, then call `observeActor` for direction
and physics occlusion. Render submission continues through `Scene::collect`,
including shadow casters. Benchmark refresh and batch query costs separately.

Build `scene_spatial_index_tests` with `BUILD_TESTING=ON` and run
`ctest --test-dir <build> -R "^scene_spatial_index$" --output-on-failure`
with the appropriate native configuration or pinned Emscripten SDK. Pass
`--benchmark` to the native executable or Node Wasm launcher for local
measurements. See `docs/scene-spatial-index.md` for the recorded Windows and
desktop Edge Wasm evidence.
