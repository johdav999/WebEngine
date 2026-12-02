# Facial studio

The shared sample in `examples/facial_demo.*` connects the portable facial APIs to
real audio source time. Both hosts open **Edrin Vale** as a portrait. They use
`assets/facial-demo/EdrinVale.face.glb`, a studio copy of the supplied textured
`EdrinVale.glb` with facial morph targets for speech and expressions. The original
GLB remains the source asset. The studio copy moves the face through morphs.

To rebuild the studio copy, install NumPy and Pillow in the Python environment
and Blender, then run `python tools/rig_edrin_vale.py` from the repository root.
Use `--blender <path-to-blender.exe>` to select another Blender installation.
The script validates the supplied source file, prepares the lip seam and invokes
`tools/edrin_mouth_blender.py` in Blender. It saves an editable `.blend` beside
the GLB and renders mouth inspection views into `build/edrin-mouth/`.

The asset contains separate upper teeth, lower teeth, tongue and mouth cavity
meshes. The upper teeth stay fixed and the lower teeth and tongue follow
`jawOpen`. Tongue morphs use NVIDIA channel names. The skin's `mouthClose`
corrective brings the lips into contact while the jaw remains lowered. The
shared studio limits the closing corrective to the evaluated jaw opening.
At rest, the upper and lower lip seam vertices meet. The three texture maps
use 2K resolution to fit the GLB loader's decoded texture budget. Blink remains
an approximate eyelid squeeze on the textured face mesh.

The bundled sentence uses locally generated Windows System.Speech audio and
viseme timings. It is deliberately labeled **not NVIDIA Audio2Face output**.
The selected voice reported its internal synthesis timeline; this fixture's
viseme times were normalized to the actual WAV duration. It is not a measured
lip-sync quality reference.
`assets/facial-demo/provenance.txt` records the selected voice and authored text.
`tools/audio2face_demo_fixture.ps1` recreates the WAV, raw mono PCM and engine clip.
Audio2Face conversion and real inference are separate options in
[the provider guide](audio2face.md).

## Build and run

Use the repository-local SDK pinned by `.emscripten-version` (6.0.11):

```powershell
.tools/emsdk/upstream/emscripten/emcmake.exe cmake -S . -B build/web-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/web-release --target webengine_facial facial_animation_wasm_tests facial_stream_wasm_tests audio_wasm_tests -j 6
python -m http.server 8080 --bind 127.0.0.1 --directory build/web-release/facial-site
```

Open `http://localhost:8080/?renderer=webgpu`, or `?renderer=webgl2`. The dedicated
target stages `index.html`, the host adapters and the fixture into `facial-site`;
it does not replace the general playground in `dist`.

```powershell
cmake -S . -B build/windows -DWEBENGINE_BUILD_WINDOWS=ON -DBUILD_TESTING=ON
cmake --build build/windows --config Release --target webengine_facial_windows facial_animation_tests facial_stream_tests audio_tests desktop_audio_environment_tests --parallel 6
./build/windows/Release/webengine_facial_windows.exe --backend d3d12
./build/windows/Release/webengine_facial_windows.exe --backend dawn
```

Windows dependencies/setup remain those in the main README. The native target
stages its assets beside the executable. Both platforms offer play, pause/resume,
stop, rate, jaw-strength, smile, blink and clip-position preview. Channel mapping
controls assign a source channel to an existing character morph; changes are
session-local. For reusable authored mappings construct `FacialRigMapping` in
application code. There is no general mapping asset editor/save UI in this sample.

The browser accepts a GLB character and paired clip JSON/mono WAV through file
inputs. Native custom assets are selected with `--model character.glb --clip
dialogue.face.json --wav dialogue.wav`. The studio uses mesh bounds to frame
custom imports and validates morph data before replacement.

## Live bridge

On Windows, install the local studio helper once after building the sample and
setting up the repository Python environment and existing NVIDIA container.

```powershell
./scripts/install-facial-studio-local.ps1
```

After sign-in, open [the local browser studio](http://127.0.0.1:8129/) or launch
the Windows studio. **Run NVIDIA inference** waits for Docker Desktop and the
existing Audio2Face container to start as needed. The browser uses the helper's
file server and bridge. The Windows studio can also start the helper when its
default bridge is missing. The first request after sign-in can take longer.
See the [local setup and recovery commands](audio2face.md#automatic-startup-after-sign-in).

For a standalone replay bridge instead, start the following in a second terminal
with ports free:

```powershell
python tools/audio2face/a2f.py serve --replay-clip assets/facial-demo/welcome.face.json --replay-wav assets/facial-demo/welcome.wav --origin http://localhost:8080
```

Use **Stream fixture** to exercise real HTTP streaming, bounded audio queues and
facial frames, without running inference. The default bridge is
`http://127.0.0.1:8766`; the browser field or native `--bridge` option changes it.
**Run NVIDIA inference** posts the selected WAV to a bridge configured with
`--endpoint`; see the provider guide for setup. This sample streams a submitted
recording, not microphone capture or an LLM/TTS conversation UI. Applications can
feed generated speech through the same APIs.

The studio uses the channel names in the stream header to map them to the rig.
It prefers explicit mappings, then exact names, then unique matches ignoring
ASCII letter case. It also recognizes a unique leaf name in a node-qualified
GLB morph name, such as `EdrinVale/jawOpen`. The bundled rig is ready for
NVIDIA inference on both hosts.
Use the mapping controls when a custom model uses different morph names.

To verify the native studio with a running inference service and bridge, start
the sample with `--smoke <directory> --inference-smoke`. It uses the same request
path as the inference button and checks jaw motion, interruption and completion.

The worker/fetch reader owns bytes only. The owner thread decodes bounded NDJSON,
checks generation IDs, headers, frame dimensions and contiguous PCM source-frame
offsets, and publishes into the shared runtimes. Queue saturation applies
backpressure; suspension and underrun freeze source time. End-of-stream must be
explicit; truncated input cancels playback. Stop cancels the transport and rejects
late utterances. Credentials remain on the bridge, never in the browser.

## Verification

```powershell
ctest --test-dir build/windows -C Release -R '^(facial_animation|facial_stream|facial_stream_receiver|audio|desktop_audio_environment)$' --output-on-failure
node build/web-release/facial_animation_wasm_tests.js
node build/web-release/facial_stream_wasm_tests.js
node build/web-release/facial_stream_receiver_wasm_tests.js
node build/web-release/audio_wasm_tests.js
python scripts/test-audio2face.py
.tools/a2f-client/Scripts/python.exe scripts/test-audio2face-grpc.py
```

Rendered/audio evidence and the exact checks run in this task are recorded in
[facial validation](facial-validation.md). Source cursors exclude uncertain output
device latency. CPU morphing is measured in the sample; it is not a guarantee for
high-resolution production heads or crowds. No physical Android/iOS acceptance is
implied by desktop browser checks.
