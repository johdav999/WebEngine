# MetaHuman validation — 2026-11-16

## Delivered scope

M1–M5 implement optional standalone DNA/RigLogic import, bounded head packages,
surface-bound hair cards, facial expressions, calibrated gaze/blink composition,
Audio2Face streams/preferred emotions and shared browser/Windows studios. M6
records the checks below and updates the installed engine-skill and CatGame copy.
The checkout already contained facial-studio/Edrin changes; they were preserved.
No commit was made as part of this work.

## Actual character

User-selected blueprint:
`H:/Games/Metahuman/Content/MetaHumans/Gavin/BP_Gavin.uasset`.
Source DNA: `Gavin/SourceAssets/Gavin.dna`, format 2.8, 870 joints, 269 raw controls.
LOD0 imports nine meshes (head, teeth, saliva, two eyes, eye shell, lashes,
eye edge and cartilage). The prepared package has 83 explicit canonical-to-DNA
bindings, two hair-card parts and 89,047 total displayed vertices.

Initial import artifact (superseded by the [portrait material revision](metahuman-materials-validation.md)):
`H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/prepared-before-materials/Gavin.wemh`
(93,110,134 bytes), SHA-256
`56a6ac6c4c2bb8ddb3db5688fc89fc6f986afe4f82a8bb2b6dd2bbc39700aa45`.
Its adjacent manifest, source provenance, textures, GLBs and attachment reports
retain reproducible inputs. `tools/metahuman/prepare_gavin.py` prepares the sample;
`prepare_cards.py` prepares surface attachments. Unreal commandlet extraction
reads assets and writes staging only; no source package saves were performed.

Gavin's scalp has 46,268 card vertices and 5,937 connected islands. Eyebrows have
8,154 vertices and 1,218 islands. Root projection median/p95 distances were
0.92/3.89 mm (scalp) and 0.91/2.62 mm (brows). Unreal Layout2 coverage is the
Attribute atlas red channel; source UVs are retained. Explicit Z reflection
aligns exported cards with right/up/back DNA geometry, with corrected winding.
Gavin faces -Z; calibrated gaze origins and studio camera/light follow that frame.

## Portable/native contracts

Final integrated native MSVC Release and repository Emscripten **6.0.11**/Node
runners pass:

- `metahuman_dna_tests`: real binary synthetic fixture import, skinning, morphs,
  gaze/joint evaluation, instance isolation, snapshot preservation, coordinate,
  version, hierarchy and resource rejection.
- `metahuman_package_tests`: manifest/envelope bounds, duplicates, traversal,
  missing/unreferenced members, materials, hair binding and failed replacement.
- `hair_cards_tests`: attachment deformation, topology/degenerate/nonfinite
  rejection, normals/tangents and immutable output.
- `facial_performance_tests`: expression masks/priority, gaze bounds/convergence,
  silence, interruption weight, source/procedural blink ownership and atomic errors.

Direct runner logs: `build/evidence/metahuman/native-contract-tests.txt` and
`wasm-contract-tests.txt`. The existing native build has BUILD_TESTING off;
executables were run directly rather than reporting an empty CTest run as passing.
Python Audio2Face conversion/bridge/protobuf/emotion suite: **16 tests passed**.
Offline card-preparation geometry suite: **4 tests passed**. The card-binding CLI
was tested on 44 synthetic beard vertices; invalid roots retained the previous
output hash, and the repacked result loaded/evaluated successfully.

Real Gavin LOD0, LOD1 and LOD7 each evaluated neutral plus all 269 raw controls
without nonfinite output or runtime failure. Neutral evaluation agreed with
imported neutral geometry within 3.7e-7 m. The adapter's translation/quaternion/
scale composition was compared with installed UE5.8 RigLogic source. These checks
do not establish that every combined expression reproduces Unreal's rendered face.

## Browser rendering and live audio

`scripts/metahuman-smoke.cjs` runs on actual Chrome WebGPU and WebGL2, with
compact PBR enabled for WebGL2. Reports/captures:
`build/evidence/metahuman/{webgpu,webgl2}/` for the diagnostic fixture and
`build/evidence/metahuman/gavin-{webgpu,webgl2}/` for Gavin.

Both paths verify user file import, visible geometry/hair, rendered smile/blink/
gaze changes, idle blinking without speech, malformed import preserving the head,
HTTP replay, audio pause/resume/cancellation, and actual local NVIDIA inference
streaming to the rendered head. Reports contain no JavaScript/runtime errors.
The checks found and fixed browser resume activation. Hair visual review found
WebGL mip0-only sampling and WebGPU minification loss; both studios now opt into
existing anisotropic material filtering and prepared cards retain coverage with
scalp/brow cutoffs 0.08/0.025.

## Windows rendering and live audio

`webengine_metahuman_windows --head ... --backend dawn|d3d12 --smoke ...
--inference-smoke` exercises actual Windows SDL audio, WinHTTP transport and both
renderers. Evidence: `build/evidence/metahuman/gavin-final-{dawn,d3d12}/`.
Checks cover visible expression/blink/gaze/speech deformation, hair motion,
failed-import preservation, audio suspension, cancellation/restart and complete
drain of a second live NVIDIA request. Synthetic native reports separately live
under `windows-{dawn,d3d12}` and inference-specific directories.

## NVIDIA and visual limits

The existing local Audio2Face endpoint ran actual inference on the test WAV.
Preferred-emotion inference with joy 0.6 at 0 s and 0.2 at 2 s returned 68 channels,
291 frames and 9.7 s of audio. Evidence: `joy-timeline.json`,
`joy-live.face.json` and `joy-live.face.wav` in `build/evidence/metahuman/`.
This establishes the emotion request path and resulting animation, not human
acceptance of the emotional performance or speech intelligibility.

Observed single-frame CPU head/card evaluation samples were roughly 5 ms native
and 7–10 ms in desktop browsers before final sampling polish. These are diagnostics,
not sustained FPS, GPU frame cost, crowd scaling or physical-mobile acceptance.
Skin, eye and hair materials approximate Unreal shading. Eye iris pattern comes
from the source texture with portable color/coverage preparation; the Unreal eye
refraction shader is not reproduced. Saliva/eye-occlusion shells are transparent
in this example. Animated wrinkle maps, strand/peach-fuzz rendering, hair physics,
automatic head following and random saccades are not delivered. Gavin has no
selected beard groom; beard attachment is covered by the synthetic card fixture.

## Documentation and environment

Architecture/README, feature contracts and both required installed skill copies
were updated. The new skill reference was hash-verified equal in the installed
engine-skill and CatGame copy, while each existing SKILL.md was preserved and
extended. No consumer engine pin changed. Linked binary output includes the
OpenRigLogic MIT notice.

C: filled during compilation. The Windows build cache was copied to
`H:/Codex-Scratch/WebEngine-MetaHuman/windows-desktop`, every file hash verified,
and its original path replaced with a junction. The downloaded dependency likewise
resides on H: with its original repository path preserved. Existing build work and
evidence were retained. These local relocations are not build-system requirements.

## Default recording follow-up — 2026-11-16

Both studios now preload the Audio2Face studio's `welcome.wav` and matching
curves. The browser shows the recording name and uses its cached WAV for
inference when the picker is empty; playback remains user-triggered. Source,
facial browser, MetaHuman browser and native WAV hashes matched.

Chrome WebGPU and WebGL2 checks passed default playback, pause/resume, and live
NVIDIA inference with an empty WAV picker; the HTTP request body exactly matched
the bundled WAV. Evidence: `build/evidence/metahuman/default-audio-browser.json`
and `default-audio-{webgpu,webgl2}.png`. The browser bridge default was corrected
to the existing MetaHuman bridge on 8767; the managed facial bridge on 8766
accepts only the facial studio origin. Windows D3D12 default playback passed
without `--wav` or `--clip`: `default-audio-windows/report.json`. Native source
was unchanged and no new native rebuild was needed.

## Inference startup/error recovery — 2026-11-16

See [inference recovery validation](metahuman-inference-validation.md) for the
reported Failed to fetch fix: managed Docker/NVIDIA startup on MetaHuman ports,
exact-origin error responses, exclusive Windows listeners, 21 protocol/startup
tests and new actual browser WebGPU / Windows D3D12 inference runs.

## Gavin + Edrin full-character demo — 2026-11-16

Built the browser Studio with the repository-local Emscripten 6.0.11 SDK and the
Windows Studio in Release. Both builds staged the same 4,693,148-byte
`EdrinBody.fbx` and the existing Gavin strand package. Verified the Chrome
`?body=1` launch and the browser's camera-framing control. Windows smoke mode
started with the same full-body view as `--full-body`.

| Host | Renderer | Changed pixels during body-only playback | Audio cursor at simultaneous body/face sample |
| --- | --- | ---: | ---: |
| Desktop Chrome | WebGPU | 10,592 | 0.659 s |
| Desktop Chrome | WebGL2 | 14,429 | 0.700 s |
| Windows | D3D12 | 47,737 | 0.650 s |
| Windows | Dawn | 47,776 | 0.660 s |

Every run verified a change in the body palette and head direction, jaw and
lip controls matching the baked clip at the reported audio cursor, and actual
facial deformation while the body continued animating. The sampled head
attachment position agreed with the palette-transformed socket within 0.6
micrometres. Pause held the body and face and the welcome recording completed
at 9.700 seconds on all four renderers. Strand simulation was disabled during
the automated pose comparisons to isolate body motion and DNA deformation.

Reports and rendered captures are under `build/evidence/gavin-body/` in
`webgpu/`, `webgl2/`, `windows-d3d12/` and `windows-dawn/`. The baked line
exercised the runtime audio and lip-sync path. Live NVIDIA inference and
physical mobile devices were outside this test. The outfit and collar fit were
authored for this pairing.

## Refined Gavin neck and collar — 2026-11-16

Rebuilt and staged the same Edrin FBX on both hosts. Reimporting the export in
Blender confirmed distinct embedded coat and collar textures. Built the browser
Studio with Emscripten 6.0.11 and the Windows Studio in Release.

| Host | Renderer | Two turns and two nods | Baked dialogue during body motion |
| --- | --- | --- | --- |
| Desktop Chrome | WebGPU | Pass | Pass |
| Desktop Chrome | WebGL2 | Pass | Pass |
| Windows | D3D12 | Pass | Pass |
| Windows | Dawn | Pass | Pass |

The test seeks the authored clip to 0.667 and 2.133 seconds for the turns and
1.267 and 4.567 seconds for the nods. It checks motion on the expected axis,
rendered pixel changes, and the fitted neck vertex displacement from a rigid
head pose. The maximum displacement for each sampled pose ranged from
6.3 to 17.3 mm in Chrome. Each run checked the jaw and lip shapes against the
audio cursor and completed the baked take at 9.700 seconds. Strand dynamics
were paused for stable pose comparison.

Reviewed the neutral, turned and nodded close-ups from front and three-quarter
cameras. The lower neck stayed seated inside the lining and the jaw cleared
the lowered collar in the reviewed poses. Evidence is in
`build/evidence/gavin-neck/{webgpu,webgl2,windows-d3d12,windows-dawn}/`.
The fit is specific to Gavin LOD 0, Edrin's outfit and the supplied
conversation clip.

## Ada + Edrin full-character demo — 2026-11-16

Quixel Bridge identified the top-left preset as Ada, asset version 4.0.0.
The first Cinematic Complete extraction ran out of space. Recovered the
authorized Ada transfer on H:, verified the complete archive and installed
the Ada assets and missing shared dependencies into the Metahuman Unreal
project. The WebEngine package uses the original 75,589,280-byte Ada DNA at
LOD 0, the original face and iris_007 textures, and 83 facial control bindings.

The original coil, eyebrow and eyelash groom exports contained 65,980,
1,354 and 787 curves. The staged package renders 10,200 coil strands and
all brow and lash strands. The same 131,250,103-byte package was staged on
both hosts and had matching SHA-256 hashes. Reducing the scalp sampling
fit the existing D3D12 dynamic upload budget.

The torso and collar use the existing Edrin FBX. Ada’s neck anchor in her
DNA coordinates is (0, 1.358, −0.004) metres. The fitted lower neck follows
the chest inside the collar. The upper neck and jaw move with the animated
head. The pose checks seek two turns and two nods and verify the direction,
neck flex and changed rendered pixels. Across the four sampled poses, the
maximum flex per pose was 6.3–17.2 mm in the browser. The sampled attachment
position agreed with the transformed head socket within 0.5 micrometres
in the final browser and Windows runs.

Built the browser Studio with Emscripten 6.0.11 and the Windows Studio in
Release. Existing MetaHuman package, strand and facial performance tests
passed in Windows and Wasm. The rendered checks exercised the baked welcome
line and actual local NVIDIA Audio2Face inference with the original bundled
WAV while the FBX body animated. The Chrome checks also confirmed HTTP 200
and that the bytes submitted to the bridge matched the bundled WAV.

| Host | Renderer | Body motion and collar poses | Live inferred playback |
| --- | --- | --- | ---: |
| Desktop Chrome | WebGPU | Pass | 9.700 s |
| Desktop Chrome | WebGL2 | Pass | 9.700 s |
| Windows | D3D12 | Pass | 9.700 s |
| Windows | Dawn | Pass | 9.700 s |

Reviewed neutral, turned and nodded poses and the speaking capture. The lower
neck stayed seated in the collar and the jaw cleared the lining across the
reviewed poses. One overlapping Dawn run reported 5.967 seconds of inferred
playback. The isolated Dawn rerun completed the entire 9.700-second take.
The checks establish single-demo playback on the tested machine.

Evidence is under `build/evidence/ada-edrin/`. Browser body reports and pose
captures are in `verified-body-webgpu/` and `verified-body-webgl2/`. Browser
inference reports and speaking captures are in `live-webgpu/` and
`live-webgl2/`. Native results are in `verified-windows-d3d12.json` and
`isolated-windows-dawn.json`. Corresponding visual captures are in the
directories with those names. The final package identity and LOD are recorded
in `package-final-inspect.log`.

## Welcome recording pauses — 2026-11-16

The baked welcome pair and a fresh local NVIDIA inference both had all-zero
PCM in the 1.60–1.65 and 9.05–9.10 second windows. The matching raw curves
still reached 0.10 in JawOpen and about 0.35 in TongueDown. This reproduced
the silent articulation with the same source cursor used during playback.

Studio now blends out the speech contribution to jaw, lips and tongue when
PCM activity falls. The bake, input WAV and playback duration stay intact.
Authored emotion, gaze, blink and body motion continue through the pause.

The Ada and Edrin full-body tests sampled the first pause and the trailing
silence in both baked playback and live inference on Chrome WebGPU, Chrome
WebGL2, Windows D3D12 and Windows Dawn. JawOpen and TongueDown were zero in
the checked windows, the face deformed during audible speech, and all four
live runs played to 9.700 seconds. Evidence is in
`build/evidence/metahuman-silent-mouth/`, including the fresh raw output
analysis in `raw-inference-silence.txt` and the reports for each backend.

The final Windows build also passed with automatic renderer selection. The
Windows D3D12 and Chrome WebGPU dialogue suites passed the two baked takes,
all seven emotion presets and the timeline tag round-trip.
