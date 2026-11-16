# Baked MetaHuman dialogue

MetaHuman Studio defaults to Gavin and the baked welcome take (en-us, take 1). In the browser,
choose a line under **Baked dialogue**, then press **Play**. On Windows use
**Next dialogue line** and **Play recording**. Both hosts stage the same catalog
and assets from [assets/metahuman-dialogue](../assets/metahuman-dialogue/).
The two English sample lines use Microsoft Zira Desktop speech as input and
were baked with the local NVIDIA Audio2Face service. Playback works offline.
Custom recording and live inference controls remain available.

## Emotion timelines

Both Gavin lines have a timeline enabled by default. In **Emotion timeline**,
choose an emotion preset and intensity, enter **Tag time** in audio seconds
or select **Use playhead**, then press **Tag emotion**. Tagging the same time
replaces that marker. To remove a marker, select it in the browser or enter
its exact time on Windows. Turn off **Use emotion timeline** to preview the
manual emotion controls during playback.

A marker stores the emotion and its target intensity at that time. Before
the first marker the face eases from neutral, unless there is already a
marker at 0. Between markers the Studio blends both preset weights with a
smoothstep curve. The last marker holds through the end of the line. Add a
Neutral marker to ease out before the line ends. Pause freezes the sampling
clock. The existing speech mask leaves jaw opening to the baked facial clip
and reduces preset lip shaping while speech plays.

Edits stay with the selected line while Studio is open. Use **Save timeline**
to keep a JSON copy and **Open timeline** to restore it on either host. The
file must match both the selected take and its audio SHA-256. A malformed or
mismatched file leaves the current timeline intact. To ship an edited
timeline, copy its `emotionTimeline` array into that take's catalog row. The
baked WAV and facial clip remain usable with their existing hashes.

The optional array is accepted in both the baker source JSON and the finished
catalog. Time is measured from the start of the returned WAV and must fall
within its duration. Each take accepts up to 128 ordered, unique keys.
Intensity is a fraction from 0 to 1. Preset names match the Studio selector.
Old catalog rows without an array continue to load.

```json
"emotionTimeline": [
  {"time": 0.8, "preset": "Skepticism", "intensity": 0.6},
  {"time": 2.1, "preset": "Surprise", "intensity": 0.75},
  {"time": 3.9, "preset": "Neutral", "intensity": 0}
]
```

## Bake a catalog

Create a source JSON file with one row for each line, locale and take. WAV paths
are relative to that file and follow the [Audio2Face input contract](audio2face.md).

```json
[
  {"id":"welcome","locale":"en-us","take":1,"text":"Welcome to Web Engine.","wav":"welcome.wav"},
  {"id":"follow-up","locale":"en-us","take":1,"text":"Here is another line.","wav":"follow-up.wav"}
]
```

```powershell
.tools/a2f-client/Scripts/python.exe tools/audio2face/bake_dialogue.py source.json build/baked-dialogue --endpoint 127.0.0.1:52000 --model "Mark v2.3"
```

Supply the identifier of the deployed model. The tool accepts the same
`--config`, `--emotions` and `--tls` options as offline inference. It publishes
a new directory only after all lines bake successfully. `catalog.json` records
the model and the SHA-256 of each input WAV, returned WAV and facial clip,
plus hashes of any supplied configuration and emotion files. Keep the
catalog alongside the files from the same bake. Replace the studio sample
catalog at build time or point a game's content loader at its own catalog.

### Silent intervals in Studio

Both Studio hosts sample a PCM activity envelope from the voice's source cursor.
During sustained near-silence the envelope returns the speech-driven jaw, lips
and tongue to rest. A 30 ms lead and a 60 ms release preserve smooth boundaries.
The fade applies to baked playback and live PCM before authored expressions are
composed. The audio and its duration stay intact.

Use the staged welcome recording to check the pause after its first sentence and
the silence after its final word. Set `CHECK_WELCOME_SILENCE=1` and `FULL_BODY=1`
for `scripts/metahuman-inference-smoke.cjs`. Add `--silence-smoke` to the Windows
`--body-smoke --inference-smoke` run with the default recording. Both checks
sample the speech jaw and tongue during playback and require a full inferred take.

## Runtime contract

Link `WebEngine::MetaHuman` and include `engine/metahuman_dialogue.hpp`.
`parseMetaHumanDialogueCatalog(json)` validates the version-one catalog.
Choose a row by `id`, `locale` and `take`. Its `assetStem()` gives the
safe basename `line-<id>.<locale>.<take>`. Load that basename with the
`.face.wav` and `.face.json` suffixes and pass both byte spans to
`MetaHumanDialoguePerformance::load(line, wav, curves)`. That returns a shared
immutable `SoundAsset` and `FacialAnimationClip` after validating both hashes,
PCM format and duration. Stage the result before replacing an active line.

`MetaHumanEmotionTimeline::sample(audioSeconds)` returns the eased weights
for the shared preset names. `tag(key, duration)` inserts or replaces one
marker after bounds validation. `encodeMetaHumanEmotionTimeline` and
`parseMetaHumanEmotionTimeline` serialize and validate an editable timeline
file for one line. Import/export files are limited to 64 KiB. The application
chooses how to map preset weights to facial controls.

Limits are 512 KiB per catalog, 1–256 takes, 1–64 ASCII ID characters
(lowercase letters, digits, underscores and hyphens, beginning with a letter
or digit), 1–32 characters in a lowercase locale tag (1–8 alphanumeric
characters per hyphen-separated subtag), takes 1–9999 and up to 512 UTF-8 bytes
per transcript. Both files are limited to 32 MiB. The WAV uses the baker's
canonical 44-byte header and PCM16 mono at 8–48 kHz, up to 300 seconds.
The clip uses the existing [facial animation format](facial-animation.md#clips-and-json).
Its duration may exceed the WAV by one 30 Hz frame plus one sample to account
for the final service timestamp.

Play the returned sound through `AudioSystem`. While active, sample its clip
with `audio.playbackSnapshot(voice).sourceSeconds`. Feed the named channels
through `FacialPerformance`, then let the character's package map them to
RigLogic. The application chooses the speaker, line, subtitles and interruption
policy. Stop or finish removes the old speech contribution while leaving other
authored expressions available. Synchronization uses the backend source cursor,
which can lead audible output by the device buffer.

Dynamic conversations can use the existing live bridge. Games that want to cache
dynamic results own that policy and can use the audio hash, deployed model and
configuration as a key.

## Verification commands

With the built site served on port 8137, run
`node scripts/metahuman-dialogue-smoke.cjs` with `BACKEND=webgpu`, then
`BACKEND=webgl2`. On Windows run `webengine_metahuman_windows.exe
--backend d3d12 --dialogue-smoke --smoke <directory>`, then repeat with
`--backend dawn`. These checks use the staged Gavin strand package. They
compare jaw weights against the clip at the audio cursor, exercise pause/resume
and line replacement, and check at completion that speech relinquishes the face.
The checks also exercise every [Studio emotion preset](metahuman.md#studio-emotion-presets)
at 50% and 100% on the playing welcome line, verify that zero intensity clears
the contribution and compare jaw and mouth funnel values with the baked curve.
Timeline checks cover the initial ease-in, a new preset and intensity tag
between existing markers, pause/resume, save and reopen, and a separate
timeline on the second line.

The Gavin run on 2026-11-16 passed on browser WebGPU and WebGL2 and Windows
D3D12 and Dawn. The baked welcome WAV runs 9.700 seconds and the follow-up
finishes at 4.900 seconds. Both browser checks rejected a mismatched pair while
the welcome line continued, accepted the corrected pair and made zero live
inference requests. Separate live Audio2Face regressions passed on browser
WebGPU and Windows D3D12. Local reports and speaking captures are under
`build/evidence/hair-v2/dialogue-*/`.

The emotion preset run passed on all four renderers with Gavin's staged strand
head. In each run, all seven presets matched the expected facial weights at 50%
and 100% while the baked welcome line was playing. Setting intensity to zero
restored the baked control values. Each follow-up reached its 4.900-second
endpoint. Reports and Surprise speaking captures are under
`build/evidence/hair-v2/emotions/`.

The timeline run passed on browser WebGPU and WebGL2 and Windows D3D12 and
Dawn. Each host tagged Surprise at 88% at 1.9 seconds, saved and reopened it,
then sampled the crossfade while Gavin spoke. The tests checked baked jaw
values, pause behavior and the follow-up line's independent timeline. Native
and Wasm timeline contract tests passed. A new local NVIDIA bake also carried
the authored markers into its output catalog. Reports and captures are under
`build/evidence/hair-v2/timeline/`.
