# MetaHuman head import and facial performance

Verify the selected engine revision contains `docs/metahuman.md` and enable the
root-build option `WEBENGINE_BUILD_METAHUMAN=ON`. Link optional
`WebEngine::MetaHuman` (which enables optional `WebEngine::Hair`); core remains
independent of Epic and NVIDIA. Install the
pinned OpenRigLogic source using `tools/metahuman/setup-openriglogic.ps1` before
building. No normal build downloads dependencies. Include the upstream MIT notice
when distributing linked binaries.

Use `MetaHumanHeadAsset::load(bytes)` for validated `.wemh` packages, then one
`MetaHumanHeadInstance` per character. `MetaHumanMeshComponent` retains the instance
and renders an ordinary complete dynamic MorphPose stream. CPU evaluation keeps
all DNA skin influences (bounded to64/vertex), avoiding core GPU palette limits.
Do not apply skeletal skinning again. Prepare full candidate assets/frames before
publishing; keep calls on the scene owner thread. Live components have no generic
scene archive codec; games persist content references and authored state. Instance
evaluation validates input before reusing unchanged DNA/card geometry. Call
`evaluate(controls, deltaSeconds)` with explicit time in 0..1 second to advance
optional strand physics even when facial controls are unchanged. Each dynamic
part owns its particles; output revisions are independent from DNA. Zero-force
settled solvers reuse poses. Frame parts are DNA, cards, then strands;
per-character caches and poses remain independent.

Use Unreal DCC/source DNA and explicit material/control mappings. Existing groom
cards export separately. Authentic source groom curves use the isolated Unreal
editor exporter in `tools/metahuman/export_strands_unreal.py`, then
`prepare_strands.py`; see `tools/metahuman/unreal_strands/README.md`. The source
must retain its editor hair description; cooked-only grooms are unsupported.
Unreal is an offline dependency only. Package member
paths are data, with no implicit IO. `pack.py` stages a versioned package;
`metahuman_inspect` validates DNA/package and can export neutral surface metadata.
`metahuman_bind_cards` projects explicit per-card roots. `HairCardBinding` requires
exact selected-LOD topology and final morphed/skinned source vertices. Hair remains
static card geometry with surface-following deformation. Source strands use
`HairStrandAsset`, `HairStrandGeometry` and `HairStrandBinding` from optional
engine_hair; see [portable strand hair](hair-strands.md). Optional
[HairStrandDynamics](hair-dynamics.md) adds per-instance fixed-step inertia,
damping, shape/length constraints and explicit sphere/capsule contacts. Neither
path supplies automatic dynamic rebinding. Card import disables optimization
to retain binding vertex order.

`FacialPerformance` composes explicitly masked expressions, audio-sampled curves,
calibrated head-local gaze and one blink owner. Feed its canonical output into the
package's explicit ARKit-to-DNA mapping before RigLogic. Gaze forward/eye origins
must match the actual DNA; +Z is not universally the character's front. Games own
world-space conversion, attention targets and personality. Speech uses audio
source time; idle presentation uses caller time. Rendering/culling never ticks
state. Null gaze preserves incoming eye controls; procedural blinks replace source
blink channels. Stop removes speech while expressions persist; resume activates
the browser audio backend. No automatic head following or saccades are supplied.

`tools/audio2face/a2f.py infer|serve --emotions timeline.json` sends bounded,
timecoded preferred emotions; see `docs/facial-performance.md`. NVIDIA inference
stays external. Existing browser/Windows bridge adapters support cancellation,
stale-generation rejection, bounded PCM/curve queues and source-clock playback.

Studio emotion presets are application-owned: Neutral, Anger, Sadness, Surprise,
Fear, Disgust, Skepticism and Tension. Both hosts use the same preset definitions
and a 0–100% slider. The browser uses a selector, and Windows uses previous/next
buttons. Use the head package's mapped channels and the existing additive facial
layer. Presets preserve the audio voice and cursor. During speech, lip weights
use 25–35% of their idle value and the preset contributes no jaw opening.
Smile, gaze and blink remain independent. A head import defaults to Neutral
with 100% intensity. Verify every preset over Gavin's welcome line with the
browser dialogue smoke script and Windows `--dialogue-smoke` on both backends.
See `docs/metahuman.md#studio-emotion-presets`.

A baked dialogue take accepts an optional `emotionTimeline` array in source
and finished catalogs. Each entry has audio-source `time`, a named `preset` and
`intensity` in [0,1]. Up to 128 sorted, unique markers fit the returned WAV
duration. `MetaHumanEmotionTimeline::sample` eases from neutral and crossfades
the adjacent presets, holding the last key. Apply the Studio speech mask before
composing with the baked clip. The timeline takes precedence over the manual
preset while the baked voice plays and the timeline switch is on.
Both Studio hosts can tag/replace or remove a marker and save or reopen a JSON
timeline. Authoring edits are per take in the session. Files bind to the take's
asset stem and audio SHA-256. Use `encodeMetaHumanEmotionTimeline` and
`parseMetaHumanEmotionTimeline` for the 64 KiB interchange file.
Ship the edited array in the catalog without re-inference. Run
`metahuman_dialogue_tests` on native and Wasm and the Gavin dialogue smoke on
browser WebGPU/WebGL2 and Windows D3D12/Dawn. See
`docs/metahuman-dialogue.md#emotion-timelines`.

Build `webengine_metahuman` on repository-local Emscripten6.0.11 and
`webengine_metahuman_windows` in an MSVC Windows host build. Run the six native
and Node/Wasm runners: metahuman_dna, metahuman_package, hair_cards, hair_strands,
hair_dynamics and facial_performance. Check rendered WebGPU/WebGL2 and Dawn/direct D3D12 separately
using `scripts/metahuman-smoke.cjs` and native `--smoke`, optionally
`--inference-smoke`. The browser synthetic diagnostic rig requires `?fixture=1`;
both studios default to the explicitly staged GavinStrands package, with the
package picker or native `--head` available as overrides. Verify the selected
revision's `docs/metahuman-validation.md` rather than treating prior tests as new.

Skin, eye and card materials approximate Unreal shading. Animated wrinkle-map
values are evaluated but not applied. Strands render as individual opaque tapered
tubes. Optional `MaterialShader::Hair` supplies portable R/TT/TRT lobes and a
bounded low-frequency multiple-scattering approximation; see
[fiber shading](hair-shading.md). This is not Unreal parity or an exactly
energy-conserving BSDF. Deep-opacity shadows, temporal strand filtering and GPU
tessellation remain absent. Subpixel strands may alias despite supersampling/MSAA. Peach-fuzz appearance is not established.
Measure actual head geometry and instance count; no physical-mobile or crowd
performance acceptance is implied. This skill update does not advance any game pin.

Both MetaHuman studios preload the baked welcome take (en-us, take 1) from
`assets/metahuman-dialogue/catalog.json`. Use `tools/audio2face/bake_dialogue.py`
with a source catalog, existing gRPC endpoint and deployed model identifier.
A take is keyed by line ID, locale and take number. The baker publishes the
returned WAV and clip together, with source/output and optional settings hashes.
Use `engine/metahuman_dialogue.hpp` with `WebEngine::MetaHuman`: parse the catalog,
load filenames from `MetaHumanDialogueLine::assetStem()` with `.face.wav` and
`.face.json` suffixes, then call `MetaHumanDialoguePerformance::load(line, wav, curves)`.
It validates both hashes, the canonical mono PCM16 WAV and clip duration before
returning the immutable sound and curves. Catalogs allow 256 takes and 512 KiB;
each asset is limited to 32 MiB; audio is 8–48 kHz and up to 300 seconds.
The application owns selection, reads, voice lifetime and composition. Play through
`AudioSystem` and sample the clip at the same voice's source cursor. Apply the
character's calibrated control mapping through `FacialPerformance` and RigLogic.
Verify browser WebGPU and WebGL2 with `scripts/metahuman-dialogue-smoke.cjs`
and Windows D3D12/Dawn with `--dialogue-smoke --smoke <directory>`; see
`docs/metahuman-dialogue.md` for the commands and bounds.
Live inference still defaults to the original Audio2Face studio welcome WAV.
Browser custom playback loads matching WAV/curve files; Windows supports
`--wav`/`--clip`.
Managed MetaHuman pages discover their paired loopback bridge from the default
WAV response. Static browser builds default to 8767, and Windows uses 8766.
The bridge allows the exact page origin. The Studio keeps explicit URL overrides.

Portrait material extension: prepared package material entries accept normalScale
(0..16), occlusionTexture (linear red cavity/AO), occlusionStrength (0..1), specular
(0..1), subsurfaceColor (linear RGB 0..1), clearcoat/clearcoatRoughness (0..1), and
alphaCutoff (0..1), using existing Material defaults and validation. The packer
includes the optional cavity texture. Source Gavin preparation bakes micro normals,
regional roughness, source iris palette, sclera normals and hair depth/seed detail;
these remain PBR approximations. The example owns portrait lights/softbox IBL and
requests 2x resolution scale and MSAA4x with capability/resolution fallback;
alpha-card texture aliasing is separate.
Validate the package runner on native/Wasm, then inspect hair/skin/eyes on WebGPU,
WebGL2, Dawn and D3D12. See docs/metahuman-materials-validation.md for actual evidence.

Gavin preparation uses the exported `T_Teeth_mouthOcc.png` mask in linear teeth
color to shade the gums, tongue and oral cavity under direct portrait lighting.
It softens the teeth specular lobe and retains the normal map. Repack and reload
the character, then inspect a held open-jaw pose and a neutral pose on both hosts.

Prepared `.wemh` manifests accept up to 16 `strands` entries with required name,
surface (selected DNA mesh name), curves (WEHS0001) and bindings (WESB0001).
Optional defaults are density=1, maxStrands=12000, maxPointsPerStrand=24,
tubeSides=3, radiusScale=1, baseColor=[.025,.014,.008], roughness=.65,
specular=.3, anisotropy=.65 and shading="pbr". Set shading="hair" for the
dedicated fiber model; scene archive version 43 stores the new shader enum
while retaining version 1-42 readers. Density is .000001..1, maxStrands 1..262144,
maxPointsPerStrand 2..256, tubeSides 3..6, radiusScale .01..16, linear baseColor
0..1, roughness/specular 0..1 and anisotropy -1..1. The loader enforces aggregate
8,388,608 source points, 2,000,000 tube vertices and 12,000,000 indices.

WESB0001 contains magic8, little-endian u32 source-curve count, then u32 triangle
and f32 barycentric xyz per source curve; all records validate before selecting
roots with geometry.selectedCurveIndices(). Preparation converts centimetre
diameters to metre radii and exports provenance. Bind against the exact selected
head topology; final morphed/skinned surfaces drive rigid per-root strand frames.
Never skin the result again. Density is deterministic source-order stratification,
not time-varying simulation or automatic distance LOD.

Gavin's updated adaptive strand package retains 30,000 of 64,445 scalp curves,
3,001 brows and 321 lashes: 33,322 fibers and 658,754 tube vertices. Scalp
radiusScale=1.6 is portrait tuning; brow/lash scales are 1. Scalp point cap 32
retains the offline adaptive source allocation, with brow/lash cap 16. The legacy
non-adaptive preparation still uses 16,000 scalp fibers and point cap 12. Only
scalp fibers enable physics in the new package; authored zero gravity, mild wind
and a fitted capsule preserve the groom's shape.
Package geometry ceilings do not guarantee backend upload admission; include
head and hair pose uploads in the selected renderer's budget. Preserve the matte
head and original card package. Run the Python groom
preparation tests and inspect real strand packages on WebGPU/WebGL2/Dawn/D3D12;
consult docs/hair-strands-validation.md for recorded evidence. Mobile/crowd
performance remains separate acceptance work.

MetaHuman local inference: run `tools/audio2face/local_studio.py --site
build/web-release/metahuman-site --site-port 8137 --bridge-port 8767 --docker
"C:/Program Files/Docker/Docker/resources/bin/docker.exe"` using the prepared
`.tools/a2f-client/Scripts/python.exe`. The external helper hosts the existing
studio URLs and starts the already configured Docker/NVIDIA pipeline on a valid
authorized WAV inference request. Engine code does not start Docker. The helper's
default facial-studio ports remain 8129/8766. Run the MetaHuman full-body page at
8149 using a paired bridge on 8770 and open `?body=1`. Windows users can select an
explicit bridge with `--bridge`. Managed listeners bind their ports exclusively.
Logs for the MetaHuman configuration are in `build/facial-studio-local-8137/`.
Custom site ports require their exact loopback origin. This command does not
install a model or create a sign-in task. Bridge errors retain exact-origin CORS;
invalid requests return 400 and unavailable service/startup returns 503. Run
`scripts/test-audio2face.py` and actual `scripts/metahuman-inference-smoke.cjs`
acceptance; playback/replay alone does not prove NVIDIA inference.


Default head staging is explicit: configure both studio builds with
`-DWEBENGINE_METAHUMAN_DEFAULT_HEAD=<absolute-path-to-GavinStrands.wemh>`.
CMake copies it to each studio's `assets/metahuman/GavinStrands.wemh`; it never
exports or downloads a character implicitly. A missing configured file fails
configuration, and a missing staged default reports a load error. Browser
`?head=<safe-basename.wemh>` overrides it; `?fixture=1` selects the synthetic
fixture unless head is explicit, and `?empty=1` leaves import empty. Remove an old
`?head=Gavin.wemh` query to see the new default. Windows `--head` remains an
explicit path override. Both hosts prefer the baked welcome take and fall back to the first catalog entry.

A strand entry's optional `physics` object accepts fixedStep (1/1000..1/30 s),
maxSubsteps (1..16), iterations (1..16), damping (0..100/s), shapeStiffness
(0..120/s), maxDisplacement (0.0001..0.25 m), gravity/wind (three finite acceleration
components each within +/-100 m/s^2), and colliders (up to 16 entries). Colliders
have required a, optional b defaulting to a, and radius (.0001..2 m); coordinates
are local metres within +/-1000. Equal endpoints make a sphere, otherwise a
capsule. Empty physics enables library defaults; omission keeps rigid attachment.
Default step is 1/120, substeps/iterations 4, damping 8, shapeStiffness 40,
maxDisplacement 0.025, zero gravity/wind and no colliders. Package configuration
does not expose collision friction or particle budget; library defaults apply.

Use `MetaHumanHeadInstance::setHairPhysicsEnabled(bool)` to enable/reset solver
state and `setHairWind(Vec3)` for local acceleration (finite vector length <=100).
The studio exposes these controls and maps its wind slider to {a,0,.4*a}.
Physics follows caller time even when speech is stopped, but presentation pause
suspends it. Simulation never advances from camera, culling, visibility or LOD.
Capped catch-up drops excess whole steps and retains the fractional remainder.
Contacts are sampled and explicit: no inter-strand collision, triangle-mesh CCD,
automatic scalp fitting or world-to-head conversion. See hair-dynamics.md for
ownership, immutable output, reset, diagnostics and standalone API limits.

## Gavin and the Edrin FBX body

Use the Studio's **Full body** camera on browser (`?body=1`) or Windows
(`webengine_metahuman_windows --full-body`). Upper body brings the face closer.
The body motion control freezes the gesture loop independently of speech.
The shared Studio uses Edrin's final `HeadSocket` and `Chest` skin palette
entries for the head actor and lower neck. The FBX contains a shaped opening
and rolled, chest-weighted lining. After facial evaluation, the body-view
skin stream fits the neck base to the lining and blends from chest to head,
keeping the DNA vertex order and updating the tangent frame. The extreme turn
and nod captures exercise this fit on both hosts. Portrait uses the original
head stream, and both views use the same facial evaluation and groom instance.
Each supported DNA preset has its own measured anchor for Edrin's collar.
Stage Ada via WEBENGINE_METAHUMAN_ADA_HEAD, open ?head=Ada.wemh&body=1 on
the browser or pass --head and --full-body on Windows. Keep Gavin’s default
package independently staged. Use Ada’s original FaceColor, iris_007 and
source curl, brow and lash strands. Her strand profile respects the portable
geometry budget. The existing baked welcome and NVIDIA inference inputs
are shared. See the Ada section in the engine’s docs/metahuman.md and its
validation report for regeneration, sampled poses and test commands.
Play the baked welcome recording to exercise the jaw and lips against the audio
source cursor. The runtime uses standard skin and morph draws on both targets.

Set `WEBENGINE_BUILD_METAHUMAN=ON` and stage the existing
`WEBENGINE_METAHUMAN_DEFAULT_HEAD` package. Both Studio targets stage the same
`assets/metahuman-body/EdrinBody.fbx`, regenerated with
`tools/metahuman/prepare_edrin_body.py` in background Blender.
Build `webengine_metahuman` and `webengine_metahuman_windows`. Use
`scripts/metahuman-body-smoke.cjs` against the served build and the Windows
`--body-smoke --smoke <directory>` options. Read the command and evidence
details in the selected engine's `docs/metahuman.md` and
`docs/metahuman-validation.md`.

## Silence in MetaHuman Studio dialogue

The shared Studio samples PCM activity at its existing voice source cursor.
It fades speech-driven jaw, mouth and tongue during near-silence with a 30 ms
lead and 60 ms release before authoring layers are composed. Both baked audio
and accepted live PCM use this policy. The engine facial APIs and asset format
are unchanged. To verify the bundled welcome take during its first pause and
trailing silence, run the browser inference smoke with
`FULL_BODY=1 CHECK_WELCOME_SILENCE=1` and the Windows body/inference smoke with
`--silence-smoke`. See the selected engine's `docs/metahuman-dialogue.md`.
