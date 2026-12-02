# MetaHuman head import

Optional `WebEngine::MetaHuman` (`engine_metahuman`) imports prepared head packages
and evaluates Epic DNA through a pinned standalone OpenRigLogic library. Enable
`WEBENGINE_BUILD_METAHUMAN=ON` in the root build. The engine core never depends on
MetaHuman, Unreal, NVIDIA, Python or CUDA. MetaHuman enables the separate optional
`WebEngine::Hair` library. Both browser and Windows use the same
portable decoder/evaluator and ordinary mesh rendering paths.

## Prepare and load a head

1. Run `tools/metahuman/setup-openriglogic.ps1` to install the pinned dependency.
   See [upstream provenance](../tools/metahuman/UPSTREAM.md). The normal build does
   not download dependencies or require an Unreal installation.
2. Obtain head DNA and textures through Unreal DCC Export or the character's
   `SourceAssets` folder. Existing card meshes are exported separately. The
   optional `export_unreal.py` commandlet script reads source assets and writes
   staging exports; it does not save source packages. Set `MH_ASSET_ROOT` and
   `MH_EXPORT_ROOT` explicitly.
3. Run `metahuman_inspect head.dna [lod]` to inspect actual mesh/control names.
   Prepare an explicit manifest, material textures and hair bindings. There is
   no implicit ARKit-to-DNA name guessing.
4. Run `python tools/metahuman/pack.py character.json character.wemh`.
5. Import `.wemh` in the browser studio, or launch
   `webengine_metahuman_windows --head character.wemh --backend d3d12`.

The packer resolves members within the manifest directory and writes atomically.
It packages existing data; it does not bake Unreal shaders or turn strands into
cards. Keep the source DNA/textures/cards and manifest for repeatable preparation.

### Default studio character

Both studios load `assets/metahuman/GavinStrands.wemh` by default. Supply the
prepared package explicitly when configuring either build:

```powershell
cmake -S . -B build/web-release -DWEBENGINE_METAHUMAN_DEFAULT_HEAD=H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/prepared-strands-v2/GavinStrands.wemh
cmake -S . -B build/windows-desktop -DWEBENGINE_METAHUMAN_DEFAULT_HEAD=H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/prepared-strands-v2/GavinStrands.wemh
```

These commands update existing configured builds; retain their established
toolchain/host options when configuring from scratch. The build stages the file
under each host's assets directory. An invalid nonempty cache path fails
configuration; no model is exported or downloaded implicitly. Without a staged
default, startup reports its missing asset instead of substituting another head.
The browser's `?head=Other.wemh` chooses a validated basename in the same directory,
`?fixture=1` explicitly selects the synthetic diagnostic rig, and `?empty=1`
opens an empty studio for manual imports. Windows `--head path.wemh` overrides
the default. A previously opened URL containing `head=Gavin.wemh` continues to
select that card package; remove the override to use the strand default.

```json
{
  "version": 1,
  "name": "My character",
  "dna": "head.dna",
  "lod": 0,
  "controls": [
    {"source": "JawOpen", "target": "CTRL_expressions.jawOpen"},
    {"source": "MouthSmileLeft", "target": "CTRL_expressions.mouthCornerPullL"}
  ],
  "materials": [
    {"mesh": "head_lod0_mesh", "baseColorTexture": "skin.png",
     "normalTexture": "normal.png", "roughness": 0.6, "subsurface": 0.2}
  ],
  "hair": [
    {"name": "Scalp cards", "surface": "head_lod0_mesh",
     "glb": "hair.glb", "bindings": "hair.bind"}
  ],
  "gaze": {"leftEye": [-0.032, 0, 0], "rightEye": [0.032, 0, 0]}
}
```

Example names and eye origins are illustrative: inspect and calibrate the actual
character. `source` names use initial-capital facial channels. Multiple targets
may use the same source; a target can have only one binding. Optional scale/offset
default to 1/0, bounded -8..8/-1..1, with output clamped 0..1. Unmapped source
channels are ignored; unmapped rig controls are neutral. Imported control limits
are not a promise that an arbitrary ARKit mapping preserves expression fidelity.

### Gavin with an animated body

Use **Camera framing → Full body** in the browser, or open the Studio with
`?body=1`. On Windows, launch `webengine_metahuman_windows --full-body` or use
the Studio's **View** button to cycle through portrait, full body and upper
body. Choose **Upper body** for a closer view of dialogue. **Animate body**
(browser) and **Pause / resume body** (Windows) let you hold a gesture while
speech plays. The Studio's speech pause also holds the current body pose.

Both builds stage `assets/metahuman-body/EdrinBody.fbx`. It contains the
headless Edrin Vale outfit, embedded color texture, a weighted skeleton and an
in-place conversation loop with upper-body gestures, turns and nods.
`tools/metahuman/prepare_edrin_body.py` rebuilds it from the original project
GLB in Blender 3.5 or compatible:

```powershell
blender --background --factory-startup --python-exit-code 1 --python tools/metahuman/prepare_edrin_body.py
```

This is a Studio fit for Gavin LOD 0. The FBX preparer cuts along Edrin's
lapels and builds a chest-weighted fabric lining with a rolled edge. The Studio
takes the final `HeadSocket` and `Chest` skin palette entries after body
animation. After facial evaluation, it shapes Gavin's lower neck to the opening
and blends neck motion from the chest at the collar to the head at the jaw.
The fitted mesh keeps the original DNA vertex order and updates its tangent
frame with the deformation. Portrait mode draws the original head. Face, eyes,
teeth and groom still share one head instance, and lip sync samples the baked
Audio2Face clip at the audio source cursor. Each different pairing needs its
own neckline and socket calibration.

With the Gavin package staged as described above, build the two Studio targets:

```powershell
cmake --build build/web-release --target webengine_metahuman
cmake --build build/windows-desktop --config Release --target webengine_metahuman_windows
```

Serve `build/web-release/metahuman-site` on localhost and run
`node scripts/metahuman-body-smoke.cjs` with the repository's normal Playwright
environment and `DEMO_URL` set to that server. Set `BACKEND=webgl2` to exercise the
browser fallback. On Windows, run
`webengine_metahuman_windows --backend d3d12 --body-smoke --smoke build/evidence/gavin-body/windows-d3d12`
or select `dawn`. The tests record rendered pose changes, actual jaw and lip
control samples at the audio cursor, head attachment error and pause behavior.
They also seek to both authored head turns and both nod poses, then capture
front and three-quarter views of the collar.

### Ada with Edrin’s body

Ada is the top-left Quixel Bridge preset from the Cinematic Complete download.
The browser and Windows builds can stage her package alongside Gavin by
setting `WEBENGINE_METAHUMAN_ADA_HEAD` to the prepared `AdaStrands.wemh`.
Open the browser Studio with `?head=Ada.wemh&body=1`, or launch
`webengine_metahuman_windows --full-body --head <path-to-Ada.wemh>`.
For a closer view of dialogue and the collar, select **Upper body**.

Ada’s calibration uses her neutral LOD 0 neck and jaw measurements in her own
DNA coordinate space. The same Edrin FBX collar and skinned chest hold the base
of the neck while the calibrated upper neck follows Ada’s rig. The new head’s
source skin and eye textures and the original coil, brow and lash grooms are
packed with the existing 83 explicit facial control bindings.

To regenerate the package, export the Ada asset root with
`MH_IRIS_TEXTURE_FAMILY=iris_007`, inspect the original `Ada.dna` at LOD 0, and
run `tools/metahuman/prepare_gavin.py --name Ada` with the export, DNA and
inspection paths. Use the source groom exporter for `Hair_S_Coil`,
`Eyebrows_M_Thin` and `Eyelashes_L_SlightCurl`. Bind the prepared strands to
Ada’s LOD 0 head, then pass those bindings and `Ada.json` to
`tools/metahuman/prepare_gavin_strands.py --name Ada`. The Ada profile uses
10,200 scalp strands with up to 18 samples each to fit the D3D12 dynamic
upload budget. It keeps all 1,354 brow and 787 lash strands. The grooms bind
to the deformed head surface. The portrait uses the complete DNA head.

Set `HEAD_NAME=Ada.wemh` for the browser body and inference smoke scripts.
Set `FULL_BODY=1` and `EXPECTED_CHARACTER=Ada` for the browser inference check.
On Windows, pass the staged head with `--body-smoke --inference-smoke --smoke`
followed by an evidence directory.

## Portrait material controls

Package material entries also accept `normalScale` (0..16), `occlusionTexture`
(red-channel linear cavity/AO), `occlusionStrength` (0..1), `specular` (0..1),
`subsurfaceColor` (linear RGB 0..1), `clearcoat`/`clearcoatRoughness` (0..1), and
`alphaCutoff` (0..1). Defaults are the existing Material defaults: 1, no map, 1,
.5, white, 0/.1 and .5 respectively. These map to the existing portable PBR
material; no renderer-specific types or new shader model are introduced.
Invalid ranges or missing maps reject the complete package before publication.

`prepare_gavin.py` uses exported source cavity, a 4K base normal with baked source
micro normals, regional roughness, source specular strength, iris palette and
sclera normal. Skin roughness is artistically remapped for portable PBR; it does
not execute Unreal's skin material graph. Eyes use a clearcoat approximation for
corneal reflection. Hair retains its existing topology/bindings and incorporates
Layout2 coverage, depth relief and per-strand seed variation, with more restrained
highlights. The final revision deliberately avoids a wet/glossy skin appearance.

Gavin's teeth atlas includes the gums, tongue and inner mouth. Preparing Gavin
requires the exported `T_Teeth_mouthOcc.png` mask. The preparer multiplies it
into the teeth atlas in linear light so the studio's direct lights respect the
baked cavity shading. The teeth material uses a softer specular response while
retaining the existing normal map. Regenerate and reimport `Gavin.wemh` to apply
these changes to an existing studio session.

The shared studio uses key/fill/rim portrait lighting, softbox environment
reflections and closer framing. Both hosts request 4x MSAA with the existing
capability fallback, and anisotropic texture filtering. MSAA smooths geometry
edges; it does not eliminate masked-card texture aliasing. Original Unreal source
packages are unchanged. See [material validation](metahuman-materials-validation.md).

## Portable API and ownership

`MetaHumanDnaAsset::load(bytes, options)` creates immutable selected-LOD geometry
and a private shared rig. It normalizes DNA coordinates to right-handed Y-up
meters and top-left UVs. `MetaHumanDnaInstance` owns independent control/evaluation
scratch and evaluates named raw controls. CPU deformation retains all source
skin influences (up to 64 per vertex) and corrective shapes, recomputing normals
and tangents. It does not truncate the rig to the existing GPU skeleton palette.

`MetaHumanHeadAsset::load(bytes)` validates package members, mappings, textures and
hair bindings before returning an immutable shared asset. `MetaHumanHeadInstance`
maps composed canonical controls, evaluates DNA, deforms hair, and publishes one
complete `MetaHumanHeadFrame` pointer. Failed preparation does not replace its
published frame. `evaluate(controls, deltaSeconds=0)` validates controls and reuses
unchanged DNA/card geometry. If a strand part enables physics, a positive caller
delta advances its independent particles even when facial controls are unchanged.
The MetaHuman delta must be finite in 0..1 seconds. Zero-time unchanged input and
settled zero-force solvers reuse poses; rendering never advances simulation.
Instances keep independent caches and dynamics. Frame/component part indices are
DNA meshes, then cards, then strands. All calls are owner-thread only.

`setHairPhysicsEnabled(bool)` switches between dynamic and rigid attached strands
and resets inertia on a change. `setHairWind(Vec3)` supplies head-local acceleration
to all dynamic strand parts while retaining their authored gravity; magnitude
must be at most 100 m/s². `hairDiagnostics()` aggregates simulated steps, maximum
displacement, dropped catch-up time and sleep state. Stop speech does not stop
hair simulation; presentation pause suspends both. The sample exposes physics and
wind controls without coupling them to camera orbit or hair visibility.

`MetaHumanMeshComponent` is an ordinary MeshComponent with a complete dynamic
`MorphPose` stream. Parts share their instance and read one published frame;
rendering never evaluates controls or advances time. Components retain their
runtime, which retains assets; it contains no scene pointers. Replacing the
component's public base mesh disables its specialized stream. Generic scene
archive serialization of these live components is not provided; applications
persist the asset reference and their authored control state.

The head studio owns asset replacement, scene actor handles, audio and transport.
It stages the replacement before retiring the old head. Network workers retain
bytes only; scene mutation and stream decoding happen on the owner thread.

## Hair cards

`HairCardBinding` stores a source triangle and barycentric root per card vertex,
with rest offsets and normal/tangent directions in the triangle's local frame.
Repeat a root across a card strip to preserve its shape; use face-following roots
for brows, lashes and short facial hair. The input surface must be the final
morphed AND skinned face. Do not skin the resulting cards again.

`create(cards, neutralSurface, roots)` validates supplied bindings;
`project(cards, neutralSurface, rootPositions, ...)` performs bounded nearest
triangle projection of explicitly authored roots. `deform()` checks exact source
index topology, finite values and nondegenerate attachment triangles, then returns
a new immutable MorphPose. Bindings are specific to the selected LOD's topology.
Card bindings include neither automatic LOD rebinding nor card physics. Source
strand geometry and optional strand dynamics use the separate path below.

`metahuman_bind_cards` exposes projection as an offline CLI. Hair GLBs must use
the same head-local coordinate system and contain static geometry with embedded
textures. Card import disables mesh optimization to preserve binding vertex order.
Use masked, double-sided materials and authored directional highlights; Unreal
groom shading and transparency are not reproduced exactly.

## Source groom strands

The optional [Unreal exporter](../tools/metahuman/unreal_strands/README.md) reads
the groom's original render curves through an isolated editor plugin, excluding
simulation guides. It does not infer strands from cards. The wrapper builds and
runs a staging project outside the source project, checks source groom hashes,
and records provenance. Editor hair descriptions are required; cooked-only grooms
are unsupported. The exporter has an Unreal-version-specific build; no Unreal
dependency enters the browser or Windows runtime.

Run `export_strands_unreal.py`, then `prepare_strands.py source.uegroom
surface.surface.json output-prefix` against the neutral surface exported by
`metahuman_inspect` for the package's selected LOD. Preparation writes `.strands`,
`.strandbind` and provenance `.strands.json` files. It converts Unreal local
centimetres to head-local right/up/back metres (default `(x,z,-y)*.01`), converts
diameter to radius, validates root distance, and can reduce curves/points before
packaging. Calibrate explicit transform/offset for other assets. Component and
rendering-group width overrides are not automatically baked.

Add an optional `strands` array alongside or instead of `hair`:

```json
"strands": [
  {"name": "Scalp", "surface": "head_lod0_mesh",
   "curves": "scalp.strands", "bindings": "scalp.strandbind",
   "density": 1, "maxStrands": 12000, "maxPointsPerStrand": 24,
   "tubeSides": 3, "radiusScale": 1,
   "baseColor": [0.025, 0.014, 0.008], "roughness": 0.65,
   "specular": 0.3, "anisotropy": 0.65}
]
```

These shown values are defaults. Runtime selection uses deterministic midpoint
strata of source curve order; points exceeding the cap use arc-length resampling.
Density is .000001..1, maxStrands 1..262144, maxPointsPerStrand 2..256, tubeSides
3..6 and radiusScale .01..16. Material baseColor is linear RGB 0..1,
roughness/specular 0..1 and anisotropy -1..1. Optional `shading` accepts `"pbr"`
(default) or `"hair"`. The Hair option selects the dedicated
[fiber-lighting model](hair-shading.md); PBR uses the supplied anisotropy factor.
Both use the curve tangent, zero anisotropy rotation and opaque tube geometry.
These are view-independent individual tapered tubes with transported radial
frames, not alpha cards.

WEHS0001 stores source curves/points; see [portable strand contracts](hair-strands.md).
WESB0001 stores eight ASCII magic bytes, little-endian u32 curve count, then one
u32 triangle index and three f32 barycentric coordinates per source curve.
Bindings cover every source curve in order; the loader validates all records and
subsets using `selectedCurveIndices()`. There is no trailing data. Attachment
requires the exact selected DNA surface topology and final morphed/skinned
vertices. Each root's rigid frame transports its authored curve without topology
rebuild or a second skinning pass. Scalp, brows, lashes and facial-hair grooms use
the same attachment mechanism. Add a `physics` object to a strand entry to enable
per-instance dynamics above this attachment:

```json
"physics": {
  "fixedStep": 0.0083333333, "maxSubsteps": 4, "iterations": 4,
  "damping": 8, "shapeStiffness": 40, "maxDisplacement": 0.012,
  "gravity": [0, 0, 0], "wind": [0.2, 0, 0.08],
  "colliders": [{"a": [0, 1.62, 0], "b": [0, 1.65, 0], "radius": 0.072}]
}
```

The shown collider is Gavin-specific, not an automatic anatomical fit. Omit
`physics` for rigid attachment, including the prepared brows/lashes. An empty
object enables library defaults: fixedStep 1/120, maxSubsteps 4, iterations 4,
damping 8/s, shapeStiffness 40/s, maxDisplacement .025 m, zero gravity/wind and no
colliders. Package ranges are fixedStep 1/1000..1/30 s, maxSubsteps/iterations
1..16, damping 0..100/s, shapeStiffness 0..120/s and maxDisplacement 0.0001..0.25 m.
Gravity/wind components must be finite within ±100 m/s². Up to 16 colliders accept
finite local endpoints within ±1000 m and radius .0001..2 m; omitted `b` equals
`a` and creates a sphere. The solver's collision friction .2 and particle budget
1,048,576 are not package-overridable. Bad configuration rejects the package.

See [dynamics](hair-dynamics.md) for fixed-step caps, sleeping, reset, particle
constraints and contact limitations. Scalp collision uses sampled sphere/capsule
proxies, not exact animated scalp triangles, inter-strand collision or continuous
collision detection. Applications own proxy fitting and frame conversion.

`prepare_adaptive_strands.py` assigns fewer source points to straighter curves,
keeping endpoints under explicit geometric/radius error bounds. With adaptive
input, `prepare_gavin_strands.py` uses 30,000 scalp curves selected from 64,445,
all 3,001 brow curves and 321 lash curves: 33,322 fibers and 658,754 tube vertices.
Scalp radiusScale is 1.6, with a runtime cap of 32 points preserving the prepared
adaptive samples; brow/lash scales are 1 with cap 16. All three parts use Hair
shading; only the scalp enables dynamics. Legacy non-adaptive preparation retains
16,000 scalp fibers, cap 12 and radiusScale 2.5. The matte head/card package is
retained separately. See [adaptive preparation](../tools/metahuman/adaptive-strands.md).

Both studios request 2x resolution scale plus 4x MSAA; effective device limits
apply. This improves thin geometry coverage alongside the fiber shader's lobe
filtering, but does not guarantee elimination of fine-strand aliasing. The Hair
shader supplies R/TT/TRT reflection/transmission and bounded low-frequency fill;
it is not Unreal's complete groom renderer. Deep-opacity shadows, dedicated
visibility buffers, temporal hair filtering and GPU curve tessellation remain
outside this implementation. See the [upgrade plan](hair-strands-upgrade-plan.md)
and [strand validation](hair-strands-validation.md) for actual acceptance evidence.

## Facial performance, Audio2Face and eyes

See [facial performance](facial-performance.md) for masked expressions, independent
presentation time, gaze calibration, blink ownership and preferred-emotion
timelines. The head studio samples recorded/live curves using the existing audio
source cursor, composes expressions and gaze once, then maps the result into
RigLogic. Silence continues expression/gaze/idle presentation; stopping speech
removes speech without clearing authored expressions. Pause suspends presentation
and audio. Procedural blinks replace source blink channels rather than doubling
them. Targets are head-local; games own attention selection and world conversion.

The browser and Windows studios accept the existing Audio2Face bridge's PCM and
facial NDJSON stream. Increasing utterance IDs, bounded queues and cancellation
reject stale work. `--emotions` on the bridge/inference tool adds timecoded
preferred emotions without changing the engine protocol. NVIDIA inference remains
outside the runtime. No microphone capture, TTS, automatic head following or
random saccades are introduced.

Both MetaHuman Studio hosts preload the baked `welcome` line (`en-us`, take 1)
and fall back to the first catalog entry when that take is absent. **Play recording**
uses the baked WAV and facial clip. **Run NVIDIA inference** uploads the original
`assets/facial-demo/welcome.wav` unless another WAV is selected. Both actions
are beside the character controls in portrait and body views. Custom recording
playback requires its matching facial curves. Windows retains `--wav` and
`--clip` overrides and its local bridge at port 8766.
The managed browser host advertises its paired loopback bridge on the welcome
WAV response. A static build retains port 8767 as its default bridge URL.
The bridge authorizes the page's exact origin.

### Studio emotion presets

Choose **Emotion preset** in the browser, or use **Previous emotion** and
**Next emotion** on Windows. **Emotion intensity** scales the selected preset
from 0 to 100%. Neutral and zero intensity clear the preset contribution.
The available presets are Anger, Sadness, Surprise, Fear, Disgust, Skepticism
and Tension. Skepticism raises one brow. The existing Smile slider, blink
controls and gaze remain independent.

Presets use the canonical control mapping already in the head package.
They apply as an additive Studio layer. Brows and eyes keep their preset
strength during speech. Preset lip shaping is reduced to 25–35% of its idle
weight. Surprise opens the jaw only outside speech, leaving jaw opening to
the active dialogue. Changing the preset or intensity keeps the current voice
at its playback position. Stopping speech restores the preset's idle weights.
A successful head import selects Neutral and resets intensity to 100%.
When [Use emotion timeline](metahuman-dialogue.md#emotion-timelines) is
enabled on a baked line, the timeline drives the active speech expression.
The preset and intensity controls choose the values for the next tag.

These controls change facial pose. Audio2Face preferred-emotion timelines
remain available when a line needs an authored expression baked into it.
Use the [dialogue smoke checks](metahuman-dialogue.md#verification-commands)
to verify the presets with real speech on both hosts.

### Managed local inference

The MetaHuman site needs the same managed startup as Audio2Face Studio when
Docker or the NVIDIA service is stopped. From the repository root, run:

```powershell
.tools/a2f-client/Scripts/python.exe tools/audio2face/local_studio.py `
  --site build/web-release/metahuman-site --site-port 8137 --bridge-port 8767 `
  --docker "C:/Program Files/Docker/Docker/resources/bin/docker.exe"
```

This hosts the built site on 8137 and the bridge on 8767. For the full-body
demo at [port 8149](http://127.0.0.1:8149/?body=1), use the same command with
`--site-port 8149 --bridge-port 8770`. The browser selects the bridge
automatically. Use **Audio2Face bridge** to enter a different endpoint.
**Run NVIDIA inference** uses the bundled original WAV unless another is
selected, then starts the previously configured Docker Desktop and NVIDIA
pipeline as needed. The helper requires the previously installed model.
Windows hosts can use an explicit `--bridge` URL, with managed port 8766 as the
default. Each helper binds exclusive loopback ports and authorizes its site's
exact origin. Logs for the full-body demo are in
`build/facial-studio-local-8149/`.

Bridge failures now retain CORS headers for the allowed origin, including 400,
429 and 503 responses. Service failures before streaming return 503; malformed
input returns 400. Untrusted origins/hosts remain rejected. A stopped/unreachable
bridge is reported with its URL instead of only the browser's “Failed to fetch.”
Run `scripts/test-audio2face.py` for HTTP/startup regressions and
`scripts/metahuman-inference-smoke.cjs` with the configured local service for
actual default-WAV inference and complete playback acceptance.

## Budgets and fidelity

- Package: 512 MiB total, 4 MiB manifest, 128 members; all referenced explicitly.
- DNA defaults: 256 MiB input, 768 MiB Epic allocation budget, 500k expanded
  vertices, 1M triangles; 4096 joints/raw controls and at most 64 influences/vertex.
- Package: one explicitly selected LOD 0..7, up to 2048 control bindings,
  64 DNA material assignments, 16 card parts and 16 strand parts. Card totals are
  bounded to 262144 vertices and decoded material/card textures to 256 MiB.
- Strand totals: 8,388,608 source points, 2,000,000 generated vertices and
  12,000,000 indices. These are validation ceilings, not guaranteed renderer
  upload admission or frame-time budgets. Account for head and hair pose uploads
  together; reduce sampling/density for the selected backend/device. Each source
  file defaults to at most 256 MiB, 262144 curves
  and 4096 points/curve. RadiusScale and density do not relax aggregate budgets.
- PNG/JPEG textures use existing texture limits (4096 maximum dimension by
  default); prepare lower-resolution textures offline when needed.
- Existing wrapped/backlit subsurface and card shading are approximations.
  Animated wrinkle-map values are evaluated but not applied to materials; the
  package reports this warning. No Unreal material graph execution is provided.
- CPU cost scales with geometry, influences and active shapes. Measure the chosen
  character; diagnostic fixture timing does not predict production/crowd/mobile
  performance. Assets plus per-instance scratch/output add to allocation budgets.

## Validation

Build/run `metahuman_dna_tests`, `metahuman_package_tests`, `hair_cards_tests`,
`hair_strands_tests`, `hair_dynamics_tests` and
`facial_performance_tests` in native and Emscripten builds. Node runners have `.js`
suffixes. Build `webengine_metahuman` or `webengine_metahuman_windows` for rendered
acceptance. `scripts/metahuman-smoke.cjs` checks both browser backends; native
`--smoke directory` checks imports, expressions, gaze, speech and cancellation.
Use `--live-smoke` or `--inference-smoke` for the actual configured bridge.
Run `python tests/test_metahuman_prepare_strands.py` for offline groom preparation.
Repeat real strand-package acceptance on each backend; card-only captures do not
establish strand coverage or performance.

`metahuman_fixture` plus `create_fixture_package.py` generate clearly labeled
synthetic DNA/cards for deterministic contract and rendering tests. The browser
only loads this diagnostic rig with `?fixture=1`. It is not a likeness asset.
Actual results and remaining acceptance belong in `metahuman-validation.md`.
