# Rendering quality and browser resilience

Direct milestone 7 FX uses the selected HDR/MSAA targets and shares water's opaque
depth snapshots for soft fading. Milestone 8 adds general mesh instancing,
semantic BC7 uploads and bounded native device recovery. See [native FX](windows-fx-rendering.md).

`RenderQuality`, `ResolutionBudget`, `RenderCapabilities` and `resolveResolution`
in [render_quality.hpp](../include/engine/render_quality.hpp) are portable value
contracts. They contain no browser or WebGPU types. Applications choose a
profile or supply a validated custom budget. Optional
[adaptive quality](adaptive-quality.md) treats those settings as a ceiling and
adjusts resolution, shadows and available LOD from sustained frame intervals.
Profiles themselves remain explicit settings, without device classification.

On Windows, `RenderQuality::desktopStaticUploadMiB` sets a soft per-frame
budget for new Direct D3D12 draw meshes and material textures. Zero selects
unlimited uploads. The last admitted resource can cross the limit. The budget
uses nominal mesh and RGBA mip sizes. Deferred draws retry on a subsequent
frame, and `DesktopDiagnostics::staticUploadsPending` reports whether a draw
was deferred in the last frame. Mip promotions retain their own budget.

`RenderQuality::anisotropicMaterialFiltering` defaults to `false`. Enable it in
`DesktopSettings::quality` or pass it to `Renderer::setQuality` or
`DesktopHost::setQuality`. The opt-in requests 8× for repeating and clamped
material textures, including masked foliage and layered terrain. Direct D3D12
uses dedicated material samplers. WebGPU and Dawn use filtering samplers with
linear minification, magnification and mip filtering. WebGL 2 uses generated
material mipmaps and caps the setting to the adapter's
`EXT_texture_filter_anisotropic` limit. Its effective level is 1 when the
extension is unavailable. `materialAnisotropy` in renderer diagnostics shows
the configured level with WebGL 2's extension cap applied.

Verification used the three Sprucewood Trail capture cameras on Windows Direct
D3D12 and Dawn. The browser foliage fixture toggled 1× to 8× and back on forced
WebGPU and WebGL 2 in Edge. A separate WebGL 2 run hid the anisotropy extension
and rendered at level 1.

[WebGPU sampler contract](https://www.w3.org/TR/webgpu/#samplers) ·
[WebGL extension contract](https://registry.khronos.org/webgl/extensions/EXT_texture_filter_anisotropic/)

Optional native Windows startup selection also exposes `RenderBackend::Direct3D12`.
Its conventional mesh rendering uses the same resolution budget, camera/caster
LOD and shadow planner, with PBR/IBL, point/spot lighting, cascaded/spot shadows
and hardware-checked 4x MSAA, sky/fog and format-checked HDR bloom/color grading.
HDR 4x MSAA is checked independently and falls back to one effective sample when
unavailable. Direct mesh instancing is enabled; BC7 support is queried per device. The retained vehicle GUI disables unsupported controls; quality never enables an
unimplemented effect. Browser backend preferences remain unchanged. See
[native backend scope](windows-d3d12.md) and [recovery/performance](windows-d3d12-recovery-performance.md).

Direct milestone 4 adds skinning/morphing before the existing material, shadow,
fog and post passes. Animated bounds remain independent of quality. Skin/morph
draws retain full source geometry rather than applying static mesh LODs, matching
the shared RenderFrame policy. See [animated rendering](windows-animation-rendering.md).

Direct milestone 5 adds layered terrain materials with normal/height blending and
triplanar projection. Terrain chunks use shared automatic or explicit camera/shadow
LOD independently. Presentation detail never changes terrain queries or collision.
See [terrain](terrain.md) and [milestone 5 evidence](windows-d3d12-milestone5-validation.md).

Direct milestone 6 water snapshots/reflections/underwater passes follow the selected
render extent and effective 1x/4x MSAA. HDR scene inputs remain linear FP16;
non-HDR snapshots use display color without a second tone map. Disabling all scene
effects shrinks scratch targets and removes their passes. Water clocks and contact
ages use simulation time independently of quality. See [water](water.md).

| Profile | Scale / maximum DPR | Maximum dimension / pixels | Shadow resolution / samples / maps |
| --- | --- | --- | --- |
| Low | 0.75 / 1 | 2048 / 2,073,600 | 512 / 1 / 1 |
| Balanced (default) | 1 / 2 | 4096 / 16,777,216 | 1024 / 9 / 4 |
| High | 1 / 2 | 8192 / 33,554,432 | 2048 / 9 / 4 |

`Renderer::setQuality` validates the complete candidate before changing settings.
Resolution scale is 0.25–2, maximum pixel ratio 0.5–4, maximum dimension 1–16384,
and maximum pixels 1–268435456. Both axes shrink by the same factor to meet the
pixel and dimension budgets and the actual device texture limit. Integer rounding
can introduce a subpixel aspect difference. CSS layout, pointer coordinates and
simulation state retain their own contracts. DPR changes, resize and restoration
are evaluated against the same policy. Shadow resolution remains 256/512/1024/2048,
filtering 1/9 comparison samples, and map count 0–4 per view. Maps use the first
eligible lights in scene order. Zero maps skips shadow rendering/receiving; one
small depth-array layer remains bound because material pipelines require a valid
shadow binding. Other counts allocate only the configured number of layers.

```cpp
auto quality = engine::RenderQuality::profile(engine::QualityProfile::Low);
quality.resolution.maxPixels = 1280 * 720;
quality.maxShadowMaps = 0;
renderer.setQuality(quality);
```

The playground's **Rendering quality** panel selects profiles and custom budgets;
`?quality=low|balanced|high` selects the initial profile. Existing mesh-detail and
shadow controls remain available. LOD uses the existing immutable asset chains,
per-camera/per-light selection and hysteresis; enabling it does not generate
geometry or change collision/simulation. See [mesh detail](mesh-detail-validation.md).
Settings are runtime presentation policy, not scene archive data or saved preferences.

## Optional MSAA

### Screen anti-aliasing and temporal upscaling

`RenderQuality::temporalReactiveMeshes` is an opt-in history rejection
policy for opaque morphs and spectral water meshes. In the eligible
single-view motion pass, it uses the visible vertex streams and shared depth
attachment to mark their pixels reactive. The temporal resolve uses the
current sample there. Ordinary rigid and skinned vectors retain the existing
history logic. Masked edges, wind-deformed geometry, regular displacement
water and translucent effects retain image correspondence. The same opt-in
works on WebGPU, WebGL2, Dawn, and direct D3D12.

`RenderQuality::screenAntiAliasing` selects `ScreenAntiAliasing::Off` (default),
`Fxaa`, `Taa` or `Taau`. Set quality on the browser renderer or Windows desktop
host. The browser playground exposes these modes under **Screen anti-aliasing**.
The Windows lighting gallery accepts `--screen-aa off|fxaa|taa|taau`.

```cpp
auto q = renderer.quality();
q.screenAntiAliasing = engine::ScreenAntiAliasing::Taau;
q.temporalRenderScale = .67f;
renderer.setQuality(q);
```

The resolution budget determines the output extent. TAAU renders scene color,
depth and intermediate post processing at `ceil(output * temporalRenderScale)`
per axis, then reconstructs an output-resolution image. The scale accepts .5
through 1 and defaults to .67. FXAA and TAA use the full budgeted extent. The
quality report identifies the mode, scene `width` and `height`, and presentation
`outputWidth` and `outputHeight`. GUI rendering uses the presentation extent.

FXAA follows luminance edges with directional samples. TAA and TAAU apply an
eight-phase subpixel jitter to window geometry and accumulate a separate
output-resolution color history. For an eligible single-view window at 1×
MSAA, WebGPU, WebGL2, Dawn and direct D3D12 write motion vectors for depth-matched
World meshes. The renderer uses each object's previous model transform and, for
skinned meshes, its previous bone palette. The resolve reprojects the history
using the vectors, clips it to the current neighborhood and reduces its weight
when color correspondence is poor.

Pixels without an eligible draw use local image correspondence. That includes
water, transparent effects, bent or wind-animated meshes, CPU morphs and
clustered LOD geometry. Multiple window views, 4× MSAA, an active camera lens,
underwater composition and views that exceed motion-pass budgets use the
image-based resolve. Rapid movement, thin geometry and specular highlights
can still lose detail or trail. Inspect `temporalMotionRigidDraws` and
`temporalMotionSkinnedDraws` in the renderer's quality report to see motion-pass
submissions.

Viewport or camera identity changes, camera cuts, AA mode changes, resize and
device recovery restart accumulation. Geometry with a missing compatible
previous draw starts a new history sample. The simulation and picking camera
use their ordinary matrices. Offscreen render surfaces retain their original
sampling policy.

Screen AA runs on the composited window after tone mapping and before GUI. It
works with SDR and HDR scene rendering and can follow hardware MSAA. Filtering
can cross adjacent view boundaries. Temporal modes use history bandwidth and
the eligible motion path draws depth-tested geometry again. TAAU
reduces scene shading resolution but its overall cost depends on the scene,
backend and GPU. Physical mobile performance has not been measured.

Run `node scripts/screen-aa-smoke.cjs` against the built browser playground and
`python scripts/screen-aa-windows-smoke.py <webengine_lighting_windows.exe>`
against a Release Windows gallery. Browser coverage checks the drawn diagonal,
mode switches, real input/output extents, a moving object's exposed background,
rigid and skeletal motion, camera replacement and device recovery.
Pass `--motion-only` to compare the first shifted frame from a moving rigid
object and skinned object with a control that recreates both draws at the same
new positions. The native gallery also covers the fixed SDR lighting doorway and
HDR dynamic-GI scene. The focused native CTest is `render_quality`.

On November 19, 2026, desktop Edge passed all three modes on WebGPU and WebGL2.
The diagonal fixture had zero partially covered edge pixels with screen AA off
and over 670 with each mode enabled. TAAU reconstructed 480×320 from 322×215.
After rotating the foreground object, fewer than 3.1% of the newly exposed
background pixels exceeded the test's brightness threshold. Both backends
recovered their graphics resources and restored the selected mode.

Windows Dawn and direct D3D12 passed 16 fixed captures in total, including
controls, FXAA, TAA and TAAU with each of the SDR and HDR scenes. TAAU
reconstructed 800×450 from 536×302. The Dawn matrix used
`WEBENGINE_GPU_TIMING=0`; a separate TAAU capture also passed with default
timestamp policy. Some initial hidden-window Dawn launches timed out before
presenting their first frame. The focused Windows `render_quality` CTest passed.

The November 20 motion fixture compared stable draw identity with recreated
draws at the same settled simulation pose. It captured the first shifted frame.
Both image halves changed when the resolve was able to reuse the previous
transform or skin palette. The table counts pixels with a difference of at
least two 8-bit levels in an RGB channel.

| Target and mode | Rigid half | Skinned half |
| --- | ---: | ---: |
| Edge WebGPU TAAU | 5,371 | 5,250 |
| Edge WebGL2 TAAU | 5,659 | 5,543 |
| Windows Dawn TAA | 4,720 | 4,327 |
| Windows Dawn TAAU | 5,580 | 5,421 |
| Windows D3D12 TAA | 4,720 | 4,327 |
| Windows D3D12 TAAU | 5,580 | 5,421 |

These measurements verify local rendered behavior. The depth-matched pass
depends on repeatable position calculations across the two pipelines on the
selected GPU and driver. Physical mobile devices were outside this run.

#### Experimental direct D3D12 temporal resolve

This opt-in experiment reuses the ordinary TAAU resolve and history. It also
estimates the current color over an output pixel's footprint using four source
samples. A learned weight blends the two RGB estimates. A 16-unit
ReLU network uses 288 bytes of FP16 coefficients. The scalar shader evaluates
the same coefficients with FP32 arithmetic. The SM 6.10 pixel shader evaluates
the hidden layer with a thread-scope FP16 LinAlg matrix-vector multiply.
`tools/train_temporal_resolve.py` reproduces the weights with NumPy from seeded
procedural stripes and edges. Training uses jittered prior-frame samples,
history rejection and an absolute-error objective. Training and evaluation use separate seeds.

After normal Windows dependency setup, build and run the comparison from the
repository root. The benchmark requires Python, NumPy and Pillow.

```powershell
python tools/setup_windows.py --neural-only
cmake -S . -B build/windows -DWEBENGINE_BUILD_WINDOWS=ON -DWEBENGINE_D3D12_NEURAL_TAAU=ON
cmake --build build/windows --config Release --target webengine_lighting_windows
python scripts/temporal-pan-benchmark.py build/windows/Release/webengine_lighting_windows.exe --check-quality
```

In an experimental build, set `WEBENGINE_D3D12_TAAU=auto` before starting
the application and select ordinary TAAU. The gallery stages Agility 1.621 in
`D3D12/D3D12Core.dll` beside the executable. Other consumers using this build
can stage the same directory. The renderer tries a private SDK device factory,
checks SM 6.10 and FP16 vector-matrix support, then creates the PSO. Automatic
selection uses the scalar GPU implementation if LinAlg is unavailable. An
explicit `linalg` request retains ordinary TAAU as its compatibility fallback.
Inspect `neuralTaau` in the direct
renderer state for the effective mode or fallback reason. The diagnostic
`neuralAgilityDevice` identifies a device created by the private factory.
Select `scalar` for the diagnostic reference implementation or unset the
environment variable for ordinary TAAU. Browser WebGPU/WebGL2 and Windows
Dawn use ordinary TAAU.

The benchmark pans a camera past thin fence slats and wind-deformed masked
leaves. It records whole-frame GPU timestamps before readback, followed by
eight matched captures. A 960×640 unjittered render box-filtered to 480×320
provides the reference. The candidate and baseline each render at 322×215.
Pass `--diagonal --output build/evidence/neural-taau-diagonal` to validate a
second trajectory with wider angled slats, faster camera motion and stronger
wind. With `--check-quality`, the benchmark requires every active learned mode
to beat ordinary TAAU on all three error metrics.
The output directory `build/evidence/neural-taau` contains the frames, timing
reports, comparison image and metrics. Errors below use 8-bit RGB levels.

| RTX 5060 Ti, driver 610.88 | Mean absolute error | Error on newly exposed background | Change error between captures | Mean GPU frame |
|---|---:|---:|---:|---:|
| Original pan, ordinary TAAU | 11.16 | 12.14 | 19.66 | 0.0455 ms |
| Original pan, automatic learned resolve | 10.53 | 10.52 | 18.82 | 0.0513 ms |
| Diagonal pan, ordinary TAAU | 9.85 | 9.08 | 16.37 | 0.0503 ms |
| Diagonal pan, automatic learned resolve | 8.56 | 8.31 | 15.13 | 0.0547 ms |

On both pans automatic selection used the scalar GPU shader and its eight
captures matched explicit scalar mode pixel for pixel. The previous network's
additive luminance correction had increased exposed-background error on the
original pan to 12.87. The RGB blend lowered that error to 10.52. The explicit
LinAlg probe used ordinary TAAU on this driver. Hardware LinAlg timing remains
unmeasured. [Microsoft's SDK and driver support](https://devblogs.microsoft.com/directx/agility-sdk-1-621-retail-and-shader-model-6-10/)

On December 3, 2026, the native `render_quality` test passed. The Windows
gallery passed the existing SDR/HDR and rigid/skinned motion checks on both
Dawn and direct D3D12. Desktop Edge passed the screen-AA, disocclusion,
motion and recovery checks on WebGPU and WebGL2 using the playground rebuilt
with Emscripten 6.0.11.

### Hardware multisampling

`RenderQuality::msaaSamples` accepts 1 (off) or 4. All profiles default to 1;
applications opt into 4x independently of resolution or shadow filtering:

```cpp
auto quality = renderer.quality();
quality.msaaSamples = 4;
renderer.setQuality(quality);
auto samples = renderer.effectiveMsaaSamples();
```

Invalid counts reject the entire quality candidate. `RenderCapabilities::msaa4x`
reports attachment-format support after acquisition; `resolveMsaaSamples` selects
4 only when requested and supported. Unsupported devices retain the requested
policy and render at 1. Before attachments exist, `effectiveMsaaSamples()` returns
1; WebGPU applies sample changes at the next render boundary.

WebGPU owns multisampled color and matching `Depth24Plus` at the resolved canvas
extent. Scene material, skinning, particle, sky and viewport-clear pipelines match
the sample count. Background/World/Overlay and all camera views store/load the same
color, preserving ordered composition and independent per-layer depth. A final
resolve pass loads that color and resolves into the single-sample canvas before
the GUI. Empty view lists also initialize and resolve color. Shadow maps remain
single-sampled and material textures retain ordinary sampling. Binding layouts
remain compatible when scene pipelines change.

WebGL 2 queries RGB8 and DEPTH_COMPONENT24 renderbuffer sample counts. RGB8 matches
the opaque default canvas framebuffer required by its resolve. If both
support 4, it renders views/layers into a staged, completeness-checked multisampled
framebuffer, disables the view scissor, and resolves color with `glBlitFramebuffer`
before GUI. Unsupported 4x uses the default framebuffer. Allocation failure does
not publish an incomplete replacement framebuffer or invalid quality candidate.

Resize, sample changes and device/context restoration recreate attachments;
recovery retains requested quality and reevaluates support. `EngineQuality.snapshot()`
reports `msaaSamples`, `effectiveMsaaSamples` and `msaa4x`. The playground's
**Anti-aliasing** control selects Off/4x and marks custom quality. Selecting a profile
restores its one-sample default.

Performance data counts multisampled color in `gpuTextureBytes` and sample-scaled
depth in `gpuDepthBytes`; WebGL also estimates its default framebuffer depth.
MSAA adds one counted resolve pass. WebGPU timestamp totals cover scene/shadow
passes and exclude resolve and GUI. Storage estimates omit driver padding and
browser-owned color/swapchain allocations. Four samples increase memory/bandwidth
without implying a measured fourfold shading cost. Backing-resolution loss,
texture aliasing and specular shimmer remain separate quality concerns.

`scripts/msaa-smoke.cjs` checks real diagonal partial-coverage pixels at 1:1 backing
size, 1x/4x switching, invalid settings, public controls, split/loaded/empty views,
resize, storage estimates, paused recovery, GUI after resolve, skeletal/morph
deformation, rejected framebuffer publication and controlled unsupported WebGL
format support. `MSAA_SAMPLES=4` enables MSAA during existing
`compositing-smoke.cjs`, `sky-smoke.cjs` and `shadow-smoke.cjs` fixture suites.
Use the README's browser environment setup. Native `render_quality` checks validated counts and capability
selection. Physical mobile performance and browser/device coverage require
separate evidence.

### Verified MSAA evidence — 2026-10-14

- Pinned Emscripten 6.0.11 Release build: `build/web-msaa-release`; isolated
  site `build/msaa-browser-site` served on localhost port 8134 during validation.
- Native Debug CTest `render_quality` passed in `build/native`.
- Chrome 155.0.8059.79: `msaa-smoke.cjs` passed both real backends, including
  skeletal/morph deformation, profile reset, framebuffer rejection and recovery.
  At 640x480 backing pixels the diagonal fixture had 0 partial-coverage pixels at
  1x, 564 at WebGPU 4x and 440 at WebGL 2 4x. Backend sample patterns differ.
- Existing compositing and sky suites passed with `MSAA_SAMPLES=4`; shadow suite
  passed at both 1x and 4x. The shadow receiver crop now excludes the caster on
  both sides, and its known map-budget warning accepts the private renderer name.
- Results/screenshots: `build/evidence/msaa`, `msaa-compositing`, `msaa-sky`,
  `msaa-shadows-1x` and `msaa-shadows-4x` under `build/evidence/`.
- Tested Wasm SHA256:
  `7B2FDF2FC1F74EA6C3036C9AD64CD88D8F2163D356A925CE0A65E3098B4408AA`.

This establishes desktop Chrome correctness, not physical Android/iOS performance
or acceptance on other browsers. Concurrent checkout work was retained.

## Capabilities and recovery ownership

`Renderer::capabilities()` reports the active device's maximum 2D texture dimension,
array layers and buffer size, plus adapter timestamp support and enabled BC, ETC2
and ASTC compression features. Optional features are requested only when supported.
The host exposes `window.EngineQuality.snapshot()` and includes that snapshot in
`EnginePerformance.snapshot().rendering`: budgets, effective shadow settings,
canvas extent, compressed cache count, GPU generation, recovery attempts, secure
context and API availability. `capabilitiesAvailable` is false before acquisition;
initial placeholder limits are not a capability probe. Timestamp availability is
distinct from the timing sampler's enabled/disabled/readback status in performance
data. Backend identity and shadow/PBR/instancing support are also reported. Missing WebGPU or a secure context selects the WebGL 2 fallback in automatic mode; requiring WebGPU explicitly reports acquisition failure.

The renderer borrows the scene, views and GUI for its entire lifetime. Device loss
stops submission and queues recovery; `serviceRecovery()` must run at host frame
boundaries even while `ready()` is false. Recovery invalidates the callback owner
before releasing the old device, surface, pipelines, GUI renderer, view buffers,
timing readbacks and upload caches. It requests a fresh adapter/device, reconfigures
the canvas, and lazily uploads retained CPU assets again. Scene handles, camera,
pause state, quality policy and authoritative simulation data survive. Pending
callbacks from old GPU generations cannot write into the new caches or measurements.
Destroying the renderer cancels all callbacks through the same owner invalidation.

Automatic recovery allows three acquisition attempts, with bounded delays between
attempts. After 120 submitted frames the attempt budget resets. Exhaustion exposes
**Retry GPU connection**; `retryRecovery()` explicitly starts a new bounded cycle.
Initial acquisition/validation failures also expose retry. Shutdown is terminal
and destroys the renderer before its borrowed scenes. Recovery does not reload the
page, re-import the default model or reconstruct gameplay.

Transient surface timeouts skip a frame; outdated surfaces reconfigure next frame,
lost surfaces rebuild the backend, and surface errors enter the reported failure
path. Initial WebGPU API/adapter/device unavailability can select WebGL 2 before the canvas acquires a context. Once WebGPU has acquired the canvas, loss/exhausted recovery retains explicit WebGPU retry. WebGL 2 handles its own context loss/restoration. See [fallback selection and capabilities](rendering-fallback.md).

## Browser lifecycle

[quality.js](../web/quality.js) composes hidden-page, frozen-page and page-away
reasons. Visibility, freeze/resume and pagehide/pageshow (including persisted
back/forward restoration) clear browser input and call the existing host suspension
export. A pageshow cannot override an outstanding freeze or hidden-page reason.
GPU unavailability is combined with host suspension in the C++ frame callback.
Application suspension resets timestamp baselines and held input; all clocks
freeze and resume without hidden-time catch-up, while explicit pause is retained.
GPU service still runs independently of application advancement. Quality lifecycle
and DPR subscriptions are removed at terminal shutdown. Browser recovery from an
OS-discarded page requires normal page startup; in-memory scenes cannot survive a
process termination. See [application lifecycle](application-lifecycle.md).

## Optional compressed textures

`Texture::compressed` accepts pre-encoded BC7 RGBA, ETC2 RGBA8 and ASTC 4x4 variants
over the existing shared `Texture` representation. Every variant declares its
`TextureSemantic`: color uses an sRGB GPU format, data/normal use linear formats.
Author semantic mip chains offline, including normal renormalization where needed.
`CompressedTexture::validate(width,height)` requires a 4-aligned base size up to
4096, a complete mip chain through 1x1, exact halved logical dimensions and exactly
16 bytes per 4x4 block at each level. Unsupported enums, incomplete chains, extra
levels and wrong payload sizes are rejected before GPU publication. Validation
does not inspect the encoder's block contents or establish artistic quality.

The scene/particle renderer chooses the first matching supported variant when compression is
enabled; otherwise it generates/uploads the existing RGBA semantic mip chain.
RGBA fallback pixels are required and retained for unsupported devices, compression
disable, archives and GPU recovery. Upload extents use physical block-rounded mip
sizes as specified by [WebGPU texture copies](https://gpuweb.github.io/gpuweb/#texture-copies).
Encoded CPU payload and actual GPU mip bytes are counted in scoped performance data.
Changing the compression setting invalidates texture/material GPU bindings. GUI
textures retain their existing RGBA upload path.

The [mobile asset pipeline](mobile-assets.md) adds a restricted pre-encoded KTX2
reader, semantic mip export and fallback delivery bundles. There is no Basis
transcoder, runtime block encoder, compressed GLB extension or compressed archive
codec. Ordinary PNG/JPEG/FBX/GLB loading remains RGBA; applications
attach authored variants before publishing immutable textures. Current archives
save the RGBA fallback and omit these optional derived payloads, as they do LOD
chains. BC7/ETC2/ASTC require actual device support; none is assumed universal.

## Validation

The native `render_quality` test covers profiles, DPR, aspect-preserving pixel/device
limits, invalid/nonfinite candidates, complete block mip layout and unchanged RGBA
fallback. Existing lifecycle, LOD, shadows, views, frame caching, GUI, materials,
FBX/GLB and archive tests cover the reused contracts.

`scripts/render-quality-smoke.cjs` uses Playwright/pngjs with `DEMO_URL`, `NODE_PATH`
and `BROWSER_EXECUTABLE` configured as in the README. It tests actual WebGPU canvas
budgets, unchanged paused pixels after `GPUDevice.destroy()`, retained scene/clock
state, bounded adapter-failure retries, explicit reconnection, synthetic composed
platform lifecycle events, an authored BC7 upload versus RGBA fallback, GUI
resource/text-service recovery and shutdown during pending adapter acquisition.
Evidence goes to `build/evidence/render-quality/`.

These checks do not establish physical Android/iOS acceptance, Safari/Firefox
compatibility, real OS GPU crashes, OS page discard, guaranteed BFCache eligibility,
ETC2/ASTC execution on supporting hardware or sustained mobile performance.

## Verified evidence — 2026-10-10

- Emscripten 6.0.11 Release renderer: `build/web-quality-release`; staged site:
  `build/quality-browser-site`, served locally at port 8110 during validation.
- Native Debug: 12/12 targeted suites passed in `build/quality-native`: quality,
  application, mesh detail, scene archives, shadows, GUI, materials, views, camera,
  frame caching and FBX/GLB importers. This is scoped evidence, not a full-suite claim.
- Chrome 154.0.8037.99: rendering-quality/recovery suite passed all eight flows with
  no page/console errors. BC7 was supported and exercised on this adapter;
  unsupported compression/API fallback was also exercised through controlled probes.
- Final recovery-suite Wasm SHA256:
  `B54888AA8CDE249A7EACDDD861CDC69F43E560EFE63AFCB065AECBEDB90C1982`.
- Existing browser application, shadow, input and GUI suites passed. Input includes
  Chromium touch/DPR emulation. The GUI test's pass count now includes its shadow
  passes, fixing an obsolete four-pass expectation.
- Evidence: `build/evidence/render-quality/results.json` with paired scene/BC7
  PNGs; regression results in `build/evidence/quality-application/results.json`,
  `build/evidence/quality-shadows/results.json`,
  `build/evidence/quality-input/result.json`, and
  `build/evidence/quality-gui/results.json`.

The shared checkout contained concurrent application/assets/audio/GUI/persistence
work. It was retained; browser output was staged separately from `dist`. Build
configuration initially encountered not-yet-created sources, and a broad native
build encountered an unfinished prefab test. Validation used the explicit targets
above once their sources were ready.

## Planar water and PBR reflection captures

Opt-in `planarReflectionStrength` adds one single-sample World capture per view,
independent of main 1x/4x MSAA. The first visible requesting plane wins; coplanar
surfaces share it. Reflection color/depth storage is reported and shrinks to 1x1
fallbacks when camera-mask preflight finds no requesting water or PBR receiver. WebGPU World
GPU timing includes the reflection pass. Reflection targets rebuild on resize and
recovery; each ordered view captures and consumes its pixels before the next.
See [water contracts](water.md) and `scripts/water-planar-smoke.cjs`.

## Water scene-input captures

Opt-in water refraction/foam adds current-view opaque color/depth captures without
changing requested/effective MSAA counts. WebGPU averages color and selects minimum
depth for its intermediate single-sample snapshots; WebGL 2 uses matching
RGB8/DEPTH_COMPONENT24 blits and driver-selected resolved depth. These intermediate
captures are separate from the one final canvas resolve after ordered views and
before GUI. At 1x, water uses a private accumulation target and final presentation
pass. Disabling both effects releases canvas-sized scratch targets and preserves
the original non-water pass count. Scratch memory is reported; capture/continuation
are included in WebGPU World timing, while final presentation/resolve and GUI remain
excluded. See [water contracts](water.md) and `scripts/water-depth-smoke.cjs`.

## Underwater scene composition

`underwaterStrength` opts into per-camera underwater fog/absorption. A containing
World water footprint is selected before target allocation, independently of
surface frustum visibility. Submerged views add a completed-World color/depth
snapshot and a fog composite before Overlay/GUI. Dry views skip both. The existing
1x/4x capture resolves are reused; fog writes the scene attachment at its current
sample count and final canvas resolve remains after all views. Pure underwater
materials also request optional scratch targets, even with refraction/foam off;
at 1x they need the single final presentation pass. Targets rebuild on resize and
recovery and shrink when unused. Memory counters include retained scratch storage;
WebGPU World timing includes both underwater passes. Transparent fog reuses opaque
depth rather than a separate transparent-depth buffer. See [water contracts](water.md)
and `scripts/water-underwater-smoke.cjs`.

Animated underwater caustics reuse the same composite and snapshots with no extra
passes or textures. The private underwater view uniform is 256 bytes; enabled
animation updates its time, while disabled or paused caustics retain cached values.
See `scripts/water-caustics-smoke.cjs` for both-backend pixel and cost acceptance.


## WebGPU material pipeline specialization

The WebGPU backend specializes its cached vertex/color pipelines for the effective
material family, alpha mode, layered-material flag, optional map presence and
reflection pass. Pipeline constants match the same effective material used to
upload uniforms. Opaque ordinary materials compile without alpha discard or
reflection clipping; unused water, terrain-layer and absent-map work is removed.
The cache identity includes every specialization flag, so changing a material
map or material family chooses the matching variant. Shared textures/materials,
light/shadow settings, animation and draw order retain their existing owners.
Shadow vertices use the same material-family constant; masked shadow fragments
specialize alpha/layer handling. WebGL 2 retains its existing shader path.

This is backend implementation policy and adds no application setting, resource
format or archive field. Validate PBR, unlit, water, masks, layers, map edits,
skinned/mirrored draws and device recovery when changing these constants.

Interaction ripples/wakes add no passes or textures. The private WebGPU frame
payload is 2400 bytes including up to 16 interaction records and per-view active
count; unchanged paused staging retains the existing upload cache. WebGL 2 uses
bounded fragment uniforms, without a float-target requirement. See water contracts
and `scripts/water-interactions-smoke.cjs`; fragment work scales with active sources.

## Shadow cascades and HDR post-processing

RenderQuality now composes PostProcessing and directionalCascades/shadowDistance/
cascadeLambda. Defaults keep post off and one authored fixed shadow volume. Both
backends support shadowed spots; optional HDR uses backend-owned float targets and
post resolves before GUI. Read [current contracts](lighting-post-processing.md)
for validation, shared map budgets, capability fallback and measured scope.
