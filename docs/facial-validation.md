# Facial animation validation — 2026-11-15

## Milestones delivered

| Milestone | Delivered implementation | Evidence |
|---|---|---|
| M1 | Immutable facial clips, rig mapping, expressions, atomic morph weights, facial bone composition and bounded live frames | Native and Emscripten contract tests |
| M2 | Playback snapshots and incoming PCM on Web Audio and Windows SDL | Portable audio tests, real browser audio and SDL tests |
| M3 | NVIDIA CSV/JSON conversion, optional gRPC inference client, HTTP bridge and portable NDJSON decoder | 10 converter/HTTP tests and 3 protobuf/gRPC tests |
| M4 | Shared speaking-character studio, mapping preview, expressions, recording imports and live interruption controls | Browser WebGPU/WebGL2 and native D3D12/Dawn captures/checks |
| M5 | Regression review, scoped CPU measurements, architecture/API guides and both required engine-skill copies | Results below; copied skill files hash-verified |

All results here are from this task. The checkout started clean. No game-specific
dialogue, microphone capture, LLM/TTS orchestration or production character asset
was added to reusable engine code.

## Portable and Windows tests

MSVC Release built the new core, desktop audio and demo with the installed Windows
SDK. Eleven focused native tests passed: `audio`, `morph`, `animation`, `ik`,
`animation_layers`, `animation_control`, `root_motion`,
`desktop_audio_environment`, `facial_animation`, `facial_stream` and
`facial_stream_receiver`. JUnit: `build/evidence/facial/windows-regressions.xml`.

Repository-local Emscripten **6.0.11** compiled the same portable functionality.
Node/Wasm runners passed: `facial_animation`, `facial_stream`,
`facial_stream_receiver`, `audio`, `animation_control`, `animation_layers`, `ik`.
These verify curve/mapping validation, expression priority, atomic rejection,
skeletal composition/root protection, lifecycle/target replacement, ordered PCM,
bounded queues, generation cancellation and existing animation behavior.

The final lifecycle review added rejection of pre-initialization binding; callers
must synchronize the scene before binding. The demo destructor does not borrow a
scene component after the host has destroyed its scenes. Native smoke explicitly
shuts down the Application before local demo destruction.

## Browser

Chrome **157.0.8103.51**, desktop Windows, ran `scripts/facial-smoke.cjs` on actual
WebGPU and WebGL2 canvases with the C++/Wasm audio runtime and a loopback HTTP
replay service. Both passed with no JavaScript/console errors:

- Pending audio activation leaves the face neutral.
- Speech follows source time through pause/resume and playback-rate changes.
- Facial speech and expression changes alter rendered pixels.
- Clip scrubbing and explicit source-channel remapping work.
- Live HTTP facial/PCM playback supports cancellation, restart and explicit
  completion/drain back to neutral.

Reports/captures: `build/evidence/facial/webgpu/` and `webgl2/`.
The separate `scripts/audio-playback-smoke.cjs` also passed real Web Audio checks
for nonzero analyser output, underrun freeze/refill, queue capacity and malformed
data, URI seek and completion. Report: `build/evidence/audio-playback/report.json`.

## Native rendering and audio

`webengine_facial_windows --backend d3d12|dawn --smoke <directory>` passed on both
native renderers. Each also passed `--live-smoke` with the local HTTP replay
bridge. These checks capture neutral/expression/speaking frames, assert visible
facial pixel changes, verify audio suspension and rate changes, cancel in-flight
speech, restart live streaming, wait for natural completion, restore neutral and
shut down the scene. Native HTTP cancellation uses asynchronous WinHTTP with
callback context retained through handle closure.

Reports/captures: `build/evidence/facial/windows-d3d12/`, `windows-dawn/`,
`windows-d3d12-live/`, `windows-dawn-live/`. The observed adapter was an NVIDIA
GeForce RTX 5060 Ti, hardware D3D12 (Dawn also selected D3D12). Around 2,290 pixels
in the central character region changed for the expression comparison. The
additional `build/evidence/facial/native-pixel-checks.json` records independent
neutral/expression and neutral/speech comparisons.

## Scoped performance and limitations

The shared demo has **10,032 vertices and four morph targets**. Observed peak CPU
`morphPose()` evaluation was approximately **0.3–0.5 ms** in the final browser and
native samples (per-run values are in the JSON reports). This measures CPU pose
evaluation/cache lookup only, not GPU rendering, total face composition cost,
end-to-end latency or a crowd benchmark. High-resolution faces, many simultaneous
speakers and sustained mobile workloads need separate profiling.

During initial implementation, the optional official protobuf/gRPC bindings were installed and tested
against a synthetic local server, including separate audio/animation messages and
cancellation. The subsequent local deployment and real-model run are recorded
below.

The included voice/curve fixture comes from Windows System.Speech, with viseme
times normalized to its WAV duration; it is not NVIDIA output or a human-reviewed
lip-sync quality reference. Browser PCM uses the documented ScriptProcessor
compatibility implementation. Backend cursors can lead audible output by device
buffering; no sample-accurate speaker latency guarantee is made. No physical
Android/iOS acceptance, microphone flow, human listening acceptance or production
character/crowd acceptance was performed. Mapping preview edits are session-local;
applications own their persistent mapping/voice configuration and scene codecs.

## Local NVIDIA inference

NVIDIA Audio2Face-3D NIM 2.0 (image digest
`sha256:6112996e0cbfd7a09d8555712bf3d03142da7bed6cade8cddcf0a6308312df71`)
compiled Mark v2.3 and Audio2Emotion engines locally with TensorRT on the
RTX 5060 Ti (16 GB, compute capability 12.0). The readiness endpoint reported
ready and the official bidirectional gRPC endpoint returned terminal success.
Direct model inference on the sample produced 291 frames, 68 channels and
9.70 seconds of audio. The captured `JawOpen` curve peaked near 0.875.

Chrome 157 exercised **Run NVIDIA inference** against the local HTTP bridge
on WebGPU and WebGL2, with both a 16 kHz copy and the built-in 24 kHz WAV. The
browser runs asserted speech playback, nonzero jaw weights, visible facial
pixel changes, a complete response and a return to neutral. The native D3D12
studio used the 16 kHz copy. The Dawn studio used the bundled 24 kHz WAV with
the default bridge. Both native tests used the inference button, captured
visible jaw deformation and reached 9.70 seconds with the neutral pose restored.
The evaluated character is the sample rig and has four facial morph targets.

Initial 24 kHz output exposed a one-sample rounding difference at recurring
NVIDIA packet boundaries. The bridge now reconstructs the PCM timeline at
integer sample offsets. A protocol regression reproduces the observed 799/799/801
samples-per-packet pattern. Actual 24 kHz inference and playback passed after
the change. Captures, browser JSON reports, the returned clips and WAVs, and the
native comparison are under `build/evidence/facial/nvidia-local/`. See the
[local Docker setup](audio2face.md#local-docker-desktop-deployment-on-rtx-5060-ti)
for commands and channel names.

## Automatic live channel mapping — 2026-11-16

Fresh browser sessions clicked **Run NVIDIA inference** with the bundled WAV
and default bridge. Both WebGPU and WebGL2 streamed 291 frames across 68
channels, changed rendered mouth pixels, and returned the jaw to neutral at
9.70 seconds. Native D3D12 and Dawn passed `--inference-smoke` through the same
application action, with visible jaw motion, an interruption, a restart, and
successful completion. Neither test set a manual mapping.

The shared receiver regression passed on native and Wasm. It checks all four
bundled morphs, expression composition, jaw gain, exact-match precedence,
ambiguous names, manual overrides and restoration of the recording mapping
after a stream. The standalone NVIDIA service loaded the cached Mark v2.3
TensorRT engine and completed a real inference request after a container
restart. Reports are in `build/evidence/facial/nvidia-local/` under
`*automatic*`.

## Studio startup after Windows sign-in — 2026-11-16

Installed the **WebEngine Facial Studio** task for the current interactive
Windows user and verified its enabled logon trigger. The task served both
loopback ports and reported its managed studio response on port 8129. Stopping
the NVIDIA container before browser inference caused the helper to start it.
Chrome WebGPU and WebGL2 received 291 real frames and completed the bundled
utterance. The native D3D12 and Dawn checks started with both the helper and
container stopped. The native inference path relaunched the task, waited for
the bridge, and rendered live inference.

The 12 converter/bridge tests and four gRPC tests passed. A simulated
Docker-unavailable test exercised detached Docker Desktop startup and the
subsequent local container start. A physical reboot and a real Docker Desktop
shutdown were not performed while other containers were operating.
See `build/evidence/facial/nvidia-local/*cold-start*` and
`build/facial-studio-local/studio.log`.

## Edrin Vale default character — 2026-11-16

The Edrin Vale studio copy was rebuilt byte-for-byte and the browser and Windows
builds staged the same GLB. Native CTest passed the GLB importer, facial animation,
stream and stream receiver suites. The Wasm receiver suite also passed. The
receiver checks that the qualified jaw target is matched and resets after stop.

- Chrome WebGPU and WebGL2 each ran real NVIDIA inference through the studio
  button using the bundled 24 kHz speech. The local RTX 5060 Ti pipeline returned
  291 frames, 68 channels and 9.70 seconds of audio in each run. The studio mapped
  the jaw automatically, visibly changed mouth pixels and returned to neutral.
- Windows direct D3D12 and Dawn each passed `--inference-smoke` with the Edrin Vale
  asset. The test uses the button's request path and checks jaw motion,
  interruption, restart and completion. Both renderers reported 9,058 vertices.
- The WebGPU studio smoke passed recorded audio controls, expression preview,
  explicit mapping, and streamed HTTP fixture cancellation, restart and drain.

Reports and captures are under `build/evidence/facial/nvidia-local/` in the
`*-edrin-*`, `windows-*-edrin/` and `browser-edrin-fixture/` outputs.

## Blender mouth rebuild — 2026-11-16

The Blender authoring pipeline produced five separate meshes and 35 morph
targets across the character, oral cavity, lower teeth and tongue. Upper teeth
are rigid. The editable source is `assets/facial-demo/EdrinVale.face.blend`.
Blender geometry checks measured zero separation at the paired lip seam
vertices in neutral and with full jaw opening plus full mouth closure.
Front and angled open/closed renders were inspected. The tongue and teeth
are visible in the open-mouth views. Evidence is in `build/edrin-mouth/`.

The native and Wasm receiver regressions passed with channel broadcasting to
separate mouth meshes, common jaw gain, bounded closing weights and neutral
reset. The closure constraint belongs to the Edrin example.

Windows D3D12 and Dawn both passed real local NVIDIA `--inference-smoke` runs.
Each verified rendered expression changes, jaw movement, audio suspension,
interruption, restart, completion and neutral reset of the mouth parts. D3D12
observed lower-teeth jaw weight 0.362231 and tongue-down weight 0.482202.
Dawn observed 0.358716 and 0.481776 respectively. Both imported 11,912 vertices.
Reports and screenshots are under
`build/evidence/facial/nvidia-local/windows-*-edrin-mouth/`.

Browser Chromium 156 passed real inference on WebGPU and WebGL2 using the
studio button and bundled 24 kHz WAV. Each returned 291 frames and 68 channels
over 9.70 seconds. Applied lower-teeth jaw weight peaked at 0.361576 and
tongue-down weight at 0.483770. The tests checked that closing weights stayed
within jaw opening and that mouth parts reset on completion. A separate
authored full-jaw/full-closure clip loaded through the recording UI verified
closed lips in the studio preview. Rendered speaking and closure views were
inspected. Reports and images are in `*-edrin-mouth-inference.*` and
`*-edrin-mouth-closure-preview.png` in the same evidence directory.

The delivered GLB SHA-256 is
`6DBF2B4318853824C2167C2B4F1ACFD90D716EC809B4E574DC47C9B1B5981D9E`.
Both staged studio assets matched this hash.
