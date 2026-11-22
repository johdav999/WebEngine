# Playing glTF shape-key animation

Export the Blender action with its mesh shape-key animation. The GLB importer keeps
the original timestamps and STEP, LINEAR or CUBICSPLINE weight channels alongside
the skeletal clip. A weight-only take is playable on a `SkeletalMeshComponent`,
including imported rigid mesh nodes. Targets use their imported, node-qualified
names. A second node instancing the same GLB geometry has its own targets.

```cpp
auto& player = character.animation();
player.play(talkClipIndex, false);
player.seek(0.6);
// Both the bone pose and the per-instance morph pose now represent 0.6 seconds.
```

Normal playback, pause, seek, base clip blends and crossfades use the skeletal
clock. A transition blends a target back to the value the instance had before
playback acquired it. Releasing the track or calling `stop()` restores that
value. Channels absent from all participating clips remain available for
independent expression or gaze controls. Joint-mask controller layers continue
to operate on bones. For independent speech during a body gesture, a game can
sample the authored facial channel on its dialogue clock:

```cpp
const auto& take = character.mesh->skeleton->clips[talkClipIndex];
if (auto weight = take.sampleMorph("Face/SpeechOpen", speechSeconds))
    character.setMorphWeight("Face/SpeechOpen", *weight);
```

`sampleMorph` holds the first and last key outside the authored key interval.
The caller owns the loop, release and ordering for independently sampled speech.
A missing channel returns an empty optional. Cubic tangents are interpreted per
second. Float weights can extrapolate outside the usual zero-to-one range.
The importer also accepts normalized byte and short weights and charges decoded
keys to the animation memory budget. [glTF animation channels](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#animations)

The live cinematic runtime samples authored shapes on the animation track's
source clock. Track gaps, completion, cancellation and skipping restore the
captured shape values. The editor's isolated preview uses the clip player's
seek path. Both share the instance morph vertex stream with the existing
skinning, bounds and rendering paths on native and browser hosts.

Scene archive version 45 saves the original key data and the instance weights
needed to continue a fade or release its channels after reload. It reads older
archives using their existing layout. To recover curves discarded by an older
import, import the original GLB again. The focused GLB regression lives in
[glb_morph_animation_tests.cpp](../tests/glb_morph_animation_tests.cpp).
