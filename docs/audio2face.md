# Audio2Face conversion and live bridge

Audio2Face is an optional producer of facial animation data. Engine clients use
the portable [facial clip/mapping system](facial-animation.md),
`FacialStreamMessage`, and the shared audio system. CUDA, TensorRT, gRPC and Python
are not dependencies of `engine_core`, the browser bundle, or Windows rendering.

`tools/audio2face/a2f.py` provides three commands: `convert`, `infer`, and `serve`.
Conversion and recorded-stream replay require only Python 3.10 or newer. The
live NVIDIA client uses the **Audio2Face-3D NIM 2.0 bidirectional endpoint** and
the officially distributed **nvidia_ace 1.2.0** Python protobuf bindings. This
is a service integration; it does not embed NVIDIA's separate C++/CUDA SDK.
The service can run on the same computer or on another configured machine.

## Convert existing NVIDIA output

From the repository root:

```powershell
python tools/audio2face/a2f.py convert animation_frames.csv dialogue.face.json --duration 4.2
python tools/audio2face/a2f.py convert legacy-export.json dialogue.face.json --fps 30
```

Supported input layouts:

- NVIDIA sample CSV: optional pandas index column, `timeCode` and
  `blendShapes.JawOpen`-style columns. Prefix removal preserves channel spelling.
- Authoring CSV: `time`, `time_code`, or `Timecode` in seconds and named weight
  columns. Frame numbers and SMPTE time strings are not guessed.
- Legacy Audio2Face JSON: `facsNames`, `weightMat`, and `exportFps`, or an explicit
  `--fps`. Matrix rows are equally spaced frames starting at zero.
- Existing version-1 engine facial JSON, validated before rewriting.

The result is `{version:1,channels:[...],duration:seconds,frames:[{time,weights}]}`.
Times are relative to audio source time, never wall time. Prefer the paired WAV
duration for `--duration`; without it, conversion ends at the last facial key.
Names must be unique and nonempty, at most 128 UTF-8 bytes. The tool accepts
1..128 channels, 1..65536 strictly increasing frames, weights in [-8,8], at most
300 seconds, 2097152 total weight values, and 32 MiB input/output. It does not clamp unknown rig semantics or
rename ARKit channels automatically. Character-specific mapping handles those
differences, including NVIDIA's model-dependent `MouthClose` semantics.

Malformed input does not replace a valid output. Output JSON is fully validated
and atomically replaced through a temporary file in its destination directory.
Neither imported morph-weight clips nor a skeleton alone author the required
face shapes; the character must have matching facial morph targets or bone poses.

## Configure the optional NVIDIA client

Install into a repository-local environment:

```powershell
python -m venv .tools/a2f-client
.tools/a2f-client/Scripts/python.exe -m pip install -r tools/audio2face/requirements-inference.txt https://raw.githubusercontent.com/NVIDIA/Audio2Face-3D-Samples/v2.0/proto/sample_wheel/nvidia_ace-1.2.0-py3-none-any.whl
```

The pinned transport dependencies are grpcio 1.64.0, protobuf 4.24.1 and
grpcio-tools 1.62.3 (the latter constrains a transitive dependency of the NVIDIA
wheel). Model weights, CUDA/TensorRT and a NIM deployment are **not downloaded or
started** by this command. Obtain/deploy the service under NVIDIA's applicable
model/container terms. This repository does not redistribute those models or
vendor NVIDIA's sample implementation. Its client was implemented against the
documented protobuf contract; the external wheel retains its own license.

For an already-running local service:

```powershell
.tools/a2f-client/Scripts/python.exe tools/audio2face/a2f.py infer dialogue.wav build/dialogue.face.json --endpoint 127.0.0.1:52000
```

### Local Docker Desktop deployment on RTX 5060 Ti

Docker Desktop with WSL 2 GPU access ran NVIDIA's official 2.0 image on the
16 GB RTX 5060 Ti. NVIDIA's documented local build mode compiled the Mark v2.3
and Audio2Emotion TensorRT engines for this GPU. The named volume caches both
engines, and the service publishes its ports only on loopback.

```powershell
docker run -d --name webengine-audio2face --gpus 'device=0' --publish 127.0.0.1:52000:52000 --publish 127.0.0.1:18082:8000 --env NIM_DISABLE_MODEL_DOWNLOAD=true --env PERF_A2F_MODEL=mark_v2.3 --volume webengine-audio2face-mark-cache:/tmp/a2x nvcr.io/nim/nvidia/audio2face-3d:2.0
curl.exe --fail http://127.0.0.1:18082/v1/health/ready
```

The first image download is about 9.7 GiB compressed. The engine build takes
place before the readiness endpoint responds. This deployment used the models
bundled in the image and required no registry credentials. See
[NVIDIA's local engine generation guide](https://docs.nvidia.com/ace/audio2face-3d-microservice/latest/text/getting-started/getting-started.html).

With cached engines, the NIM launcher on this RTX 5060 Ti failed to match a GPU
profile on restart. Use NVIDIA's standalone pipeline with the existing volume
and keep port 52000 free by stopping the original container first if it is
running. The pipeline exposes the same gRPC inference endpoint.

```powershell
docker run -d --name webengine-audio2face-pipeline --gpus 'device=0' --publish 127.0.0.1:52000:52000 --volume webengine-audio2face-mark-cache:/tmp/a2x:ro --workdir /opt/nvidia/a2f_pipeline --entrypoint /bin/bash nvcr.io/nim/nvidia/audio2face-3d:2.0 -lc 'exec a2f_pipeline.run --stylization-config /opt/sample_configs/mark_stylization_config.yaml'
docker logs --tail 30 webengine-audio2face-pipeline
```

For subsequent starts, run `docker start webengine-audio2face-pipeline`. Look for
the gRPC server's `Running...` line in its log.

### Automatic startup after sign-in

After building the browser studio, setting up the repository Python environment,
and creating the cached `webengine-audio2face-pipeline` container above, run:

```powershell
./scripts/install-facial-studio-local.ps1
```

The installer registers the **WebEngine Facial Studio** task for the current
interactive Windows user. At sign-in it serves the browser studio on
`127.0.0.1:8129` and the bridge on `127.0.0.1:8766`. Stop any old manual
servers on those ports before installing. Use the exact browser URL
`http://127.0.0.1:8129/`. **Run NVIDIA inference** starts Docker Desktop and
the existing local pipeline when needed. The Windows studio can start the
task if the default bridge is down. A custom bridge remains user managed.

If startup fails, check `build/facial-studio-local/studio.log`. To start or
remove the sign-in helper manually:

```powershell
Start-ScheduledTask -TaskName 'WebEngine Facial Studio'
Stop-ScheduledTask -TaskName 'WebEngine Facial Studio'
Unregister-ScheduledTask -TaskName 'WebEngine Facial Studio' -Confirm:$false
```

The helper uses Docker's [detached startup command](https://docs.docker.com/reference/cli/docker/desktop/start/).

The same helper also supports `--site-port` and `--bridge-port` (defaults remain
8129/8766). MetaHuman Studio uses 8137/8767 with its own built site; see
[managed MetaHuman inference](metahuman.md#managed-local-inference). Windows
listeners reserve their ports exclusively. Allowed-origin HTTP errors retain
CORS headers, so a stopped service is reported as 503 rather than being hidden
by the browser as “Failed to fetch.”

### Manual bridge

For the studio served from `http://127.0.0.1:8129/`, use both routes on its
default bridge port when the sign-in helper is stopped:

```powershell
.tools/a2f-client/Scripts/python.exe tools/audio2face/a2f.py serve --endpoint 127.0.0.1:52000 --origin http://127.0.0.1:8129 --replay-clip assets/facial-demo/welcome.face.json --replay-wav assets/facial-demo/welcome.wav
```

Open the browser or Windows studio and select **Run NVIDIA inference**. The
bundled WAV is ready to use. On receipt of the stream header, both studios use
explicit mappings first, then exact names, then a unique match ignoring ASCII
letter case. This maps NVIDIA's `JawOpen`, `MouthPucker`, `MouthSmileLeft`, and
`EyeBlinkLeft` to the bundled character automatically. Use **Channel mapping**
for custom rigs whose names differ by more than case or have ambiguous matches.
Explicit mappings last for the current studio session.

The input must be uncompressed PCM16 mono WAV, 8..48 kHz, at most 300 seconds.
The selected model may impose a narrower rate; use its documented format, commonly
16 kHz. Resampling is explicit and outside this tool. The returned service audio
is saved beside the clip as `dialogue.face.wav`; use that returned audio with the
clip because it defines the output timeline. Audio bytes, timestamp continuity,
headers, frame order, dimensions and the terminal success status are validated.
When NVIDIA rounds the timestamp and PCM length of a resampled packet
differently, the bridge repairs a single-sample gap or overlap at the boundary.
It duplicates the previous sample for a gap or trims the overlapping sample.
The first packet must begin at zero and larger discontinuities fail validation.
Inference refuses to replace existing output files; select a new output path.
For multiple MetaHuman lines, use [the dialogue baker](metahuman-dialogue.md)
to publish a versioned catalog of validated audio and facial pairs.

`--config settings.json` accepts protobuf JSON fields of `AudioStreamHeader`
except `audio_header`, which is derived from the WAV. For example:

```json
{"face_params":{"float_params":{"lower_face_smoothing":0.0023}}}
```

Unknown protobuf fields fail. Parameter names/meaning depend on the deployed
model. `--timeout` bounds the RPC (1..600 seconds, default 120).

Use `--tls` for a remote TLS endpoint. If the deployment requires authentication,
the client reads `NVIDIA_API_KEY` and optional `A2F_FUNCTION_ID` from its process
environment and sends the corresponding metadata; it refuses to send a key over
an insecure channel. Keys stay in the Python service process and are not sent to
the browser or written to artifacts. There is no hardcoded hosted function ID,
implicit cloud deployment, account setup, or model-selection UI.

## Live bridge and transport contract

The bridge binds **127.0.0.1 only** and allows at most two concurrent requests.
Specify the exact browser origin; origins not explicitly allowed are rejected.
For NVIDIA inference:

```powershell
.tools/a2f-client/Scripts/python.exe tools/audio2face/a2f.py serve --endpoint 127.0.0.1:52000 --origin http://localhost:8080
```

POST a raw WAV body with `Content-Length` to
`http://127.0.0.1:8766/infer?utterance=1`. The response is streamed UTF-8 NDJSON,
one complete object per line. A browser uses `fetch` and `ReadableStream`; a
Windows host uses its platform HTTP adapter. Decode each line through
`decodeFacialStreamMessage`; only the owning scene thread may apply the result.
An upload is a complete utterance, while inference results arrive incrementally.
Continuous microphone upload, hosted relay/authentication and public deployment
are application integration work, not capabilities of this loopback tool.

For the demo's deterministic transport replay (no inference):

```powershell
python tools/audio2face/a2f.py serve --replay-clip assets/facial-demo/welcome.face.json --replay-wav assets/facial-demo/welcome.wav --origin http://localhost:8080
```

Read `http://127.0.0.1:8766/replay?utterance=1`. Replay paces 100 ms PCM chunks
and interleaves matching facial frames. It does not synthesize speech or predict
lip motion. A service may be configured alongside replay in the same bridge.

Wire messages:

```json
{"type":"begin","utterance":1,"channels":["JawOpen"],"sampleRate":16000,"channelsAudio":1}
{"type":"frames","utterance":1,"frames":[{"time":0,"weights":[0]}]}
{"type":"audio","utterance":1,"time":0,"pcm16":"AAA="}
{"type":"end","utterance":1}
```

An error replaces successful termination:
`{"type":"error","utterance":1,"message":"Audio2Face stream failed"}`.
PCM is base64-encoded signed 16-bit little-endian mono. Audio time is the source
time of the first sample. Frame batches contain at most 128 entries. The native
decoder rejects lines over 1 MiB, invalid UTF-8/JSON, duplicate/unknown fields,
noncanonical base64, incomplete PCM samples, and audio messages over 24576
samples. It returns normalized float PCM. All wire timestamps are in [0,300].
The bridge joins separate NVIDIA audio/frame packets using a bounded buffer
(eight seconds of PCM and 4096 frames), then emits small interleaved messages.
Oversized upstream bursts fail explicitly instead of growing without bounds.

Caller responsibilities:

1. Assign an increasing utterance ID in [1,2^53-1]; reject every message from an
   inactive/canceled generation before changing audio or scene state.
2. Process one `begin`, then accept frames/audio only for its channel/rate layout.
   Frame widths must match the header; frame time must increase across batches.
3. Convert audio time to an integer frame offset with `round(time * sampleRate)`
   and require contiguous sample offsets. Apply bounded backpressure when the
   audio/facial queue is full; never drop audio while advancing the facial clock.
4. Finish the PCM queue and facial buffer on `end`. On error, interruption, scene
   unload, or target loss, cancel both and reset the owned face contribution.
5. Sample the facial buffer using actual audio source position. Pending audio,
   suspension and underrun must not advance the face independently.

Transport disconnect closes the producer generator and cancels the upstream
gRPC call. The HTTP connection has a 15-second socket timeout; an upstream RPC
can remain pending until its configured deadline if a disconnected peer is not
detected until the next write. The parser retains no network connection, scene
pointer, callback or credentials. Live utterances are transient, not archived.

## Verification and limits

```powershell
python scripts/test-audio2face.py
.tools/a2f-client/Scripts/python.exe scripts/test-audio2face-grpc.py
```

The first suite covers conversion, malformed data, previous-output preservation,
WAV validation, HTTP replay and origin rejection. The second runs the actual
NVIDIA protobuf/gRPC bindings against a synthetic local servicer: header/audio/
end-of-audio request order, separate response audio/frame packets, output PCM,
error/missing-success/gap rejection and client cancellation. These are transport
tests, **not NVIDIA model inference or visual lip-sync acceptance**.

On 2026-11-15, the converter/HTTP suite passed 10 tests and the protobuf suite
passed four tests, including the observed 24 kHz rounding pattern. The same day,
real Mark v2.3 inference ran on the locally compiled RTX 5060 Ti engine and
played through browser WebGPU and WebGL2 and native D3D12 and Dawn. See
[local NVIDIA inference validation](facial-validation.md#local-nvidia-inference).

Official protocol sources inspected for this implementation:

- [NVIDIA bidirectional gRPC contract](https://docs.nvidia.com/ace/audio2face-3d-microservice/2.0/text/interacting/a2f-rpc.html)
- [NVIDIA sample setup and pinned bindings](https://docs.nvidia.com/ace/audio2face-3d-microservice/2.0/text/interacting/sample-app.html)
- [NVIDIA v2.0 sample repository](https://github.com/NVIDIA/Audio2Face-3D-Samples/tree/v2.0)

The optional converter/service integration has been verified against these
versioned interfaces, not an assumed future API.
