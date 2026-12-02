# Facial performance composition

`FacialPerformance` in `engine/facial_performance.hpp` is a caller-owned,
portable presentation composer. It performs no inference, audio playback, scene
mutation, IO or autonomous ticking. Browser and Windows use the same evaluator.
The caller samples speech using its audio source cursor, then supplies those
values and an independent presentation time to this composer. Presentation time
continues during silence; pausing that supplied time also freezes gaze/blinks.

```cpp
engine::FacialPerformanceSettings settings;
settings.blinkOwner = engine::FacialBlinkOwner::Procedural;
engine::FacialPerformance performance(settings);
performance.setExpressions({{{{"MouthSmileLeft", .3f},
                              {"MouthSmileRight", .3f}},
                             1, 10, engine::FacialBlendMode::Additive}});
// speech contains values already sampled from audio source time.
// Gaze target is in the calibrated head-local frame, in meters.
auto controls = performance.sample(presentationSeconds, speech, speechWeight,
                                  engine::Vec3{0, 0, 2});
// Publish controls through one character-specific mapping/evaluator owner.
```

## Composition and bounds

Speech values are multiplied by `speechWeight` (0..1), allowing the host to fade
an interrupted line without fading persistent expressions. Missing speech is
neutral. Up to 32 `FacialExpression` layers compose in stable ascending priority,
using their explicit channel lists as masks and Additive or Override blending.
Expression weights are 0..1. Inputs accept finite values in -8..8 and final
controls clamp to 0..1. The entire union is limited to 1024 channels.

Names are 1..128 printable ASCII bytes. An initial lowercase letter becomes
uppercase (`jawOpen` becomes `JawOpen`); otherwise spelling is preserved.
Duplicate aliases in one input/layer reject. This normalization is not a
MetaHuman control mapping: applications must supply the character's explicit
ARKit-to-rig mapping. Output is sorted by channel name for deterministic ordering.

Sampling requires finite, nondecreasing presentation seconds in 0..1e9. `reset()`
allows a new timeline and resets gaze smoothing while retaining settings and
expressions. `configure()` validates a complete replacement and resets temporal
state; invalid configuration, layers or samples leave existing state intact.

## Gaze

`FacialGazeSettings` contains separate left/right eye origins and orthonormal
right/up/forward axes in head-local meters. Defaults use X-right/Y-up/Z-forward,
eye origins at +/-0.032 m, horizontal limit .6 radians, vertical limit .45,
inward convergence limit .35, minimum forward target distance .2 m, and response
time .06 seconds. Supply eye origins and axes from the imported character.

A target emits eight `EyeLookIn/Out/Up/DownLeft/Right` controls. Each eye aims
independently, near targets are limited, and targets behind the eye plane return
to neutral. Exponential smoothing uses differences in explicitly supplied time;
the initial sample snaps to the target. A null target preserves source/expression
look controls and clears stored procedural angles. Applications convert world
targets to this calibrated head frame and select attention targets themselves.
There is no automatic head following or random saccade generator. MetaHuman
adapters should feed look controls before RigLogic so authored eye/eyelid
relationships remain available; do not also rotate the same eye bones via IK.

## Blink ownership

`Source` (default) preserves incoming/expression blink channels. `Procedural`
owns both channels for a deterministic periodic close/reopen cycle, including
during silence. `Disabled` forces both to zero. Defaults are a 3.8-second interval,
.18-second duration and zero phase; phase allows characters to avoid blinking in
unison. A final optional `blinkOverride` argument in 0..1 overrides both eyes for
manual inspection under any policy. These policies replace channels instead of
adding a second blink to speech output. Authored unilateral blinks can use Source
ownership and explicit expression masks.

## Audio2Face preferred-emotion timelines

`tools/audio2face/a2f.py infer` and `serve` accept `--emotions timeline.json`:

```json
[
  {"time": 0, "emotions": {"joy": 0.5}},
  {"time": 1.5, "emotions": {"sadness": 0.3}}
]
```

Keys use source-audio seconds and must be strictly increasing, within the WAV's
duration, and limited to 4096. Weights are finite 0..1. Accepted NVIDIA names are
`amazement`, `anger`, `cheekiness`, `disgust`, `fear`, `grief`, `joy`, `outofbreath`,
`pain` and `sadness`. Nonempty timelines enable preferred-emotion blending in the
NVIDIA header. Header smoothing/strength remains configurable with `--config`.
Keys are sent exactly once with their corresponding audio chunk; WAV PCM and
sample timing are retained. The bridge uses its configured timeline for each
request and validates duration before optional local service startup. The WAV
HTTP request and engine NDJSON response formats are unchanged. Empty maps are
passed to NVIDIA unchanged; the engine does not invent interpolation semantics.

## Verification

`tests/facial_performance_tests.cpp` covers masked composition, interruption,
silence, malformed-input preservation, independent eye convergence, angular
limits, explicit-time smoothing, blink ownership and bounds. It has been run as
a standalone native Windows executable and with repository Emscripten 6.0.11 and
Node. `scripts/test-audio2face.py` includes timeline boundaries, no-duplication PCM
chunking, installed NVIDIA protobuf round trips and loopback validation before
service startup. These tests do not establish live NVIDIA emotion quality or
rendered MetaHuman acceptance.
