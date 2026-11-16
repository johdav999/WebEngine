# Facial animation

`engine_core` provides immutable facial clips, explicit rig mappings and a
scene-owned `FacialAnimationComponent`. These portable mechanisms have no NVIDIA,
CUDA, audio-device, transport or browser dependency. The host owns speech playback
and samples the face using **audio source seconds**, after its normal scene update
and before rendering. Facial playback does not advance simulation or introduce a
second animation clock.

```cpp
#include "engine/facial_animation.hpp"

auto mapping = FacialRigMapping::create({
    {"JawOpen", "jawOpen"},
    {"MouthSmileLeft", "smileLeft", 0.8f, 0, 0, 1}
});
auto& face = actor.addComponent<FacialAnimationComponent>("Face");
scene.synchronize(); // Establish lifecycle cleanup before binding the new component.
face.bind(character.id(), mapping); // Both components must be in the same scene.
auto curves = FacialAnimationClip::fromJson(jsonBytes);
face.play(curves);
// Each presentation frame, when the audio voice has a usable playback position:
face.sample(sourceSeconds);
// Interruption / audio completion:
face.stop();
```

No inference is performed by these APIs. NVIDIA output must be converted to the
clip/channel contract, and the character must already contain suitable facial
morph targets or authored facial bone poses. A body-only skeleton is insufficient.
See [Audio2Face tooling](audio2face.md) for provider-specific integration when
available in this checkout.

## Clips and JSON

`FacialAnimationClip::create(channels, frames, duration)` copies/moves validated
input into an immutable shared resource. Channels are unique UTF-8 names of
1..128 bytes without control characters. Limits are 128 channels, 65,536 frames,
2,097,152 total frame weights and 86,400 source seconds. Every frame contains the
complete channel vector, finite weights in `[-8,8]`, and strictly increasing
nonnegative time no greater than the duration. Negative/extrapolated source
weights are accepted, then restricted by the character mapping.

The version-one JSON representation is:

```json
{"version":1,"channels":["JawOpen"],"duration":1,
 "frames":[{"time":0,"weights":[0]},
           {"time":0.5,"weights":[1]},
           {"time":1,"weights":[0]}]}
```

`fromJson()` and `toJson()` perform no IO. The decoder limits input to 32 MiB,
rejects unknown/duplicate/missing fields, malformed numbers/Unicode and trailing
content, and validates the complete candidate before returning it. Parsing streams
frame values directly instead of creating a large general JSON object tree.
Applications own file/network loading and publish only successful assets.

Sampling is linear between adjacent frames, zero before the first key and holds
the last key after the final key. The host must explicitly stop on audio completion;
there is no implicit mouth neutralization based on clip duration. Invalid sampling
times throw without publishing a new face. Missing input channels are neutral
zero; additional channels with no mapping are ignored.

## Character mapping and composition

`FacialRigMapping::create(morphs, bones)` allows up to 128 morph and 128 bone
bindings. Each morph binding names the source channel and exact target morph,
with scale/offset and minimum/maximum (defaults `1,0,0,1`). A mapping cannot write
the same destination twice. Missing or ambiguous morph/joint names fail binding.
The component resolves indices once; immutable mesh replacement cancels playback
and invalidates the binding rather than silently reusing old indices.

`setExpressions()` accepts up to 16 `FacialExpression` layers. Each has an explicit
list of named channel values, a `[0,1]` weight, integer priority and Additive or
Override blend mode. Layers apply in ascending priority with stable input order
for ties. The channel list is the mask: a blink need not change mouth channels.
The mapped output is clamped to character-specific limits after composition.
Expression changes take effect on the next `sample()` or `apply()` call.

`apply(channels, weights)` uses live or preview channel values directly through
the same composition/mapping path. It validates the entire input first. Morph
weights are submitted through `MeshComponent::setMorphWeights()`, a full-vector
setter that rejects wrong counts and nonfinite weights before changing any weight.
Unmapped targets retain their existing values. Morph deformation, cached pose
buffers, bounds, skinning and renderer behavior continue to use existing paths.
Vertex overflow retains the previous rendered morph pose under the existing morph
contract; finite weight publication does not promise valid arbitrary mesh offsets.

`FacialBoneBinding` contains a named joint, source channel and authored additive
`JointPose` delta. Bone weights are limited to `[0,1]`; delta scales are positive.
The component submits these to `AnimationComponent::setPoseContributions()`.
The animation player composes translation/rotation/scale deltas after body layers
and before IK. With no body clip, deltas apply over bind pose. Root joints and the
selected root-motion chain cannot receive contributions. Enabling root extraction
over an existing contribution is rejected. Each contribution targets one joint;
ordinary skeleton hierarchy propagation still applies to its descendants.

One active mapping owner is allowed per mesh. External code must not concurrently
write its mapped morphs or replace the animation player's contribution table.
Body animation may continue normally. Animation stop clears transient bone
contributions; the next facial sample can publish them again. Contributions are
not animation clips, controller layers or root-motion sources.

## Ownership and cancellation

The component retains immutable assets and a generation-checked `ComponentId`,
never a raw scene/audio pointer or asynchronous callback. Binding is performed on
an attached, initialized component on the scene owner thread; call
`Scene::synchronize()` or update the scene after creating the component and before
binding. This establishes disable/detach cleanup before any facial output can be
published. Binding before initialization is rejected without acquiring the target.
`stop()` clears its active clip,
restores the captured prebinding values of only its mapped morphs, and removes its
bone contributions. Expressions remain configured. Rebind-to-the-same-mesh keeps
the original neutral values, rather than capturing the previous speech pose.

Disable/detach calls stop; target removal/disable and mesh replacement are checked
on every sample/application. Stop is noexcept during teardown. A stopped component
retains its target/mapping reservation; detach releases it. Another component
cannot silently take over the same target. Runtime playback, mappings and face
components are not automatically added to scene archive codecs: applications
recreate the binding when instantiating a speaking character.

## Live frame buffer

`FacialFrameBuffer` is a portable owner-thread queue, separate from the component
and audio backend. `begin(id, channels)` accepts strictly increasing, nonzero
utterance IDs. `push(id, frames)` ignores stale IDs and atomically rejects malformed,
unordered or oversized batches. Default capacity is 256 frames (configurable
2..4096). It never grows beyond that capacity or drops new frames silently.

`sample(sourceSeconds)` linearly interpolates and removes obsolete frames while
retaining the interpolation pair. Times cannot go backwards within an utterance.
It returns an empty vector before the first available frame and holds the latest
pose on underrun. The host owns coordinated audio/animation prebuffering, back
pressure, stale-pose timeout/neutralization and late-packet policy.
`finish(id)` closes input while allowing remaining samples; `cancel()` clears input
and retains the ID watermark so delayed results cannot restart a canceled line.

## Verification

`tests/facial_animation_tests.cpp` covers large clip decoding, interpolation,
malformed/duplicate/nonfinite data, atomic morph publication, mapping failure
preservation, expression masks/priority, lifecycle and mesh replacement, body/bone
composition, locomotion protection, and bounded live generations/cancellation.
Run the native `facial_animation_tests` and corresponding Emscripten/Node target,
then the integration demo on browser and native Windows. Platform audio timing
and visual rendering need separate integration evidence; portable tests alone do
not establish lip-sync quality, mobile performance or NVIDIA inference acceptance.
