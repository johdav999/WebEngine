# Mobile asset pipeline

The optional browser decoder moves source parsing and image decoding into isolated
Web Workers. Renderer admission budgets spread new GPU resources over frames.
Offline tooling exports semantic mips and packages pre-encoded KTX2 variants with
their original image fallback. These mechanisms reuse `AssetManager`, shared
textures/meshes, scene preparation and backend caches; simulation is unchanged.

## Background decoding

```cpp
#include "engine/asset_browser.hpp"

const engine::AssetId model{"level/ship@1"};
app.assets().registerAsset<engine::Mesh>(model,
    engine::browserDecodedAssetLoader("assets/ship.glb", engine::AssetDecodeKind::Glb));
app.assets().registerAsset<engine::Texture>(engine::AssetId{"level/wall@1"},
    engine::browserDecodedAssetLoader("assets/wall.wetex", engine::AssetDecodeKind::TextureBundle));
```

Link `engine_assets_browser`. Ship `asset-worker.js`, `asset_decode.js` and
`asset_decode.wasm` together; normal browser builds publish them into `dist`.
`BrowserDecodeOptions::workerUrl` selects the wrapper URL, resolved against the
page. The wrapper resolves its decoder module relative to itself. Worker creation,
script loading and asset HTTP must be permitted by the host's CSP/CORS policy.
No shared memory, pthreads or cross-origin-isolation headers are needed.

`Fbx`, `Glb`, `Image` and `TextureBundle` use the current portable importers and
their default resource limits. Importing embedded textures is supported; this
adapter does not perform implicit companion-file discovery or serialize arbitrary
decoder callbacks. Existing `browserAssetLoader` still accepts custom synchronous
decoders. Windows now supplies an explicitly owned `DesktopAssetExecutor` over
the same `AssetLoader`, request/progress/preparation contracts, portable
`AssetSourceOptions`/`AssetDecodeOptions`, decode transport and hydration validator.
See [Windows background assets](windows-background-assets.md) for native bounds,
noninterruptible importer cancellation and joining teardown. Other native hosts
may supply their own executors.

Each main Wasm module admits at most two active workers, in request order. Queued
operations hold URLs/options, not source bytes. A worker owns HTTP, source parsing,
image decoding and archive serialization in its own Wasm heap. Source reads have
the same default 32 MiB cap; the decoded transport/owner archive allocation limit
defaults to 256 MiB. Importer limits still apply independently. Timeout defaults
to 30 seconds from worker admission and includes module startup, HTTP and decode;
time in the queue is excluded. Oversized responses, HTTP errors, missing scripts,
invalid source data and hydration failure fail the request without publication.

Success transfers a buffer, validates/hydrates existing asset representations on
the owner, terminates the worker and reports through the existing context. Normal
manager updates publish the immutable resource; shared consumer requests use one
operation. Abort terminates an active worker or removes a queued job, releases its
slot and invalidates pending reports. Manager shutdown uses the same cleanup.

Owner hydration still copies and validates resource data, so this is not a promise
of zero main-thread load cost. Isolated heaps, source chunks, archive staging,
transfer buffers and owner resources can coexist temporarily. Worker concurrency
and per-operation caps are not a total application memory budget. No implicit
global native thread pool or automatic LRU is introduced.

## GPU upload admission

```cpp
renderer.setAssetUploadBudget({
    .maxBytes = 2 * 1024 * 1024,
    .maxResources = 4,
    .maxMilliseconds = 2.0
});
```

All limits default to zero (unlimited), preserving existing host policy. Setters
validate before replacing a valid budget. One resource is indivisible: a mesh's
vertex/index/skin buffers, a semantic texture with its initial mip range, a
material binding/uniform, a new bone/morph buffer, or an environment's cubemaps/LUT.
WebGL 2 budgets its mesh and RGBA texture cache creation. WebGPU uses the existing
device-supported compressed variant selection; WebGL 2 retains RGBA fallback.

Each submitted frame starts fresh admission counters shared across ordered views
and shadow passes. Cached resources consume no admission. Byte counts describe
actual asset payload writes; resource counts describe admitted units. Time is
elapsed CPU wall time since the render frame began, checked before a new unit.
One oversized first resource is allowed even if the byte/time target is exceeded,
so a large asset cannot remain permanently blocked. This is a soft admission
budget, not a hard latency cap or a chunked upload scheduler.

Deferred dependencies keep their existing CPU resources and are retried in scene
order on later frames. Mesh/particle draws wait for their required GPU resources;
no partial texture/material binding is submitted. Draw readiness can differ across
frames during loading. Authoritative poses, collision and animation clocks do not
depend on readiness. Existing weak-cache cleanup drops unused assets. Recovery
rebuilds caches through the same budget. Only selected mesh LODs are uploaded;
unused LODs are no longer eagerly allocated with the base mesh.

Dynamic instance/camera/light/bone/morph/particle writes, GUI, framebuffer/shadow
allocation and pipeline creation are outside admission. They remain necessary
presentation work. RGBA semantic mip generation runs inside an admitted texture
unit on the owner for ordinary source textures. Cooked textures supply finished
RGBA levels, and compressed variants supply pre-encoded blocks when supported.
See [asset cooking](asset-cooking.md). Asset scene
preparation gates CPU readiness. A scene can be ready while the renderer is
still preparing its resources.

## Material texture mip residency

Set `RenderQuality::textureMipResidency.maxResidentBytes` with mip residency
enabled to target the total committed material image payload across the active
renderer. It applies to material maps in WebGPU, WebGL2, Dawn and direct D3D12.
The cap is optional. With a target set, the backend can allocate a physically
smaller mip chain and expose the uploaded tail. Promotions that would exceed the
target wait. Pressure can reclaim cache entries unused by the previous views,
with submitted draws keeping their GPU lifetimes. New maps bias toward coarser
mips as headroom shrinks. The smallest drawable tails and compressed block
padding can exceed the target when the visible working set is too large.

Performance reports expose `materialTextureBudgetBytes` and
`managedMaterialTextureBytes`. The estimate covers committed material image
payload. Driver allocation overhead, in-flight references, upload staging,
non-material textures and render targets have separate lifetimes and budgets.

The 2026-12-17 smoke with a 90,000-byte target drew the 128-pixel mip at
87,388 bytes on WebGL2 and 87,392 bytes on WebGPU, Dawn and direct D3D12,
including the material fallback maps. It withheld the 256-pixel promotion
and restored the initial tail after graphics recovery.

```cpp
auto quality = renderer.quality();
quality.textureMipResidency.enabled = true;
quality.textureMipResidency.initialMaxDimension = 128;
quality.textureMipResidency.promotionsPerFrame = 4;
quality.textureMipResidency.promotionBytesPerFrame = 8 * 1024 * 1024;
renderer.setQuality(quality);
```

The policy defaults to disabled. When enabled, WebGPU, WebGL2, Dawn and direct
D3D12 can upload a coarse tail of a material texture on first use and draw with
that tail immediately once the material's other dependencies are ready. The
texture view or base level exposes the contiguous range of uploaded levels.
Visible mesh demand uses conservative projected bounds and the largest demand
across views. Promotion exposes one finer level at a time under the frame's
promotion limits. The first promotion may exceed the byte target if one whole
level is larger than the target.

The renderer retains finer mips for the life of the corresponding GPU cache
entry. Resource recovery reloads its initial range. The policy changes how many
bytes are uploaded up front. The CPU asset still retains its data, and GPU
allocation reserves the full mip chain. Existing texture formats and the
upload path for ordinary, non-streaming textures retain their existing defaults.

The performance report includes `partialMipTextures`,
`textureMipResidentBytes`, `textureMipFullBytes`, `textureMipPromotions` and
`textureMipPromotionBytes`. Compare filled mip payload and transfer counts
separately from the renderer's GPU allocation estimate.

Build the `texture_mip_render_tests` target. Run
`scripts/texture-mip-residency-smoke.py` with `--site <build>/texture-mip-render`
for desktop Edge and `--exe <build>/texture-mip-render/Release/texture_mip_render_tests.exe`
for Windows. The fixture checks the GPU output of a deliberately color-coded
RGBA mip chain. WebGPU, WebGL2, Dawn and direct D3D12 drew the coarse red
texture, promoted to its fine green texture and returned to coarse red after
simulated device or context loss. Each backend reported 21,844 initially
uploaded bytes of 349,524 full bytes. Browser WebGPU, WebGL2 and direct
D3D12 recorded separate 65,536-byte and 262,144-byte promotions. Dawn's
performance sampling captured the starting and final ranges.

Performance JSON `current` includes `assetUploadBytes`, `assetUploadResources`,
`deferredAssetUploads` and `deferredAssetDraws`. Deferral counts are attempts/draw
batches in this frame, not unique outstanding assets. The playground exposes
`Module._engine_asset_upload_budget(bytes, resources, milliseconds)` for measurement.

## Compressed-texture tooling

Build the native `texture_tool` target with the README's CMake setup:

```powershell
cmake --build build/native --target texture_tool
./build/native/texture_tool.exe mips wall.png build/wall-mips color
# Encode the exported TGA mip chain using an offline encoder/converter.
# Its output must be a complete, pre-encoded BC7/ETC2-RGBA/ASTC-4x4 KTX2.
./build/native/texture_tool.exe pack wall.png wall.wetex color wall-astc.ktx2 color wall-bc7.ktx2
```

`mips` writes top-down RGBA TGA levels into a new directory. `color` filters in
linear light and re-encodes sRGB; `data` filters raw channels; `normal` renormalizes
filtered normals. `pack` validates every chain and matching fallback dimensions
before staging a new output file. Existing output paths are rejected. Runtime
applications can also call `loadKtx2`, `packTextureBundle` and `loadTextureBundle`
from [texture_bundle.hpp](../include/engine/texture_bundle.hpp).

KTX2 support is a restricted container reader based on the
[Khronos specification](https://registry.khronos.org/KTX/specs/2.0/ktxspec.v2.html):
single 2D image, no arrays/cubes/depth, base dimensions divisible by four and at
most 4096, complete mip chain through 1x1, exact non-overlapping block payloads,
standard basic DFD with matching model/block layout/transfer, top-left orientation,
identity swizzle and straight alpha. Color uses Vulkan sRGB formats 146/152/158;
data/normal uses linear 145/151/157. File and retained-byte limits apply before
publication; retained bytes include RGBA fallback and compressed variants.

The delivery bundle `WETEX001` stores the encoded fallback, variant count and
semantic-tagged KTX2 files. Worker transport explicitly retains those variants
alongside the existing asset archive. Ordinary scene/application archives continue
to save RGBA fallback and omit these derived payloads. GPU feature selection and
compression disable always have a valid fallback.

Block encoding is an external authoring dependency. For example,
[Khronos KTX tools](https://github.khronos.org/KTX-Software/ktxtools/ktx_create.html)
can encode ASTC KTX2 from PNG input/mips (convert exported TGAs when using that
tool). There is no bundled encoder, Basis/UASTC transcoder, supercompression
inflater or compressed GLB extension. Container validation does not assess artistic
quality or equivalence between fallback and compressed images.

## Validation on 2026-10-10

- Emscripten 6.0.11 Release worker and browser executable built in
  `build/web-mobile-assets-release`.
- Native Debug `mobile_assets`, `assets`, `render_quality` and `application`
  passed in `build/assets-native`. They cover malformed container sizes/ranges,
  metadata, semantic mismatch, mip layouts, retained limits, fallback, worker
  transport, resource publication and upload admission/progress.
- `scripts/texture-tool-smoke.cjs` passed semantic mip export, validated packing,
  overwrite rejection and invalid-semantic rejection using the native tool.
- `scripts/assets-smoke.cjs` passed real isolated FBX/GLB/image/texture-bundle
  decoding, sharing, owner-frame progress, active HTTP cancellation, timeout,
  byte limits and startup/decode failure cleanup;
  `ASSET_TEST_SITE=build/web-mobile-assets-release/asset-tests`. Evidence is
  `build/evidence/mobile-assets/results.json`.
- `scripts/mobile-assets-render-smoke.cjs` runs its own local server and checks
  static, skeletal and morph scenes on both backends: one admitted resource per
  frame, oversize progress, deferred draws, device recovery and identical final
  paused pixels. Evidence is
  `build/evidence/mobile-assets-render/results.json` and paired PNGs.

Browser evidence is desktop Chrome plus scoped emulation where explicitly stated.
Physical Android/iOS, sustained mobile performance, external encoder execution,
artistic compression quality and ETC2/ASTC execution on supporting hardware remain
separate acceptance work.
