# MetaHuman inference recovery — 2026-11-16

Reported page: `http://127.0.0.1:8137/?renderer=webgpu&head=Gavin.wemh`.
The inference button displayed “Failed to fetch.”

## Reproduced cause

The manually started bridge at 8767 answered OPTIONS successfully but returned
HTTP 400 without `Access-Control-Allow-Origin` when the NVIDIA service was down.
The browser therefore hid the response as a fetch failure. Docker Desktop was
stopped and port 52000 had no listener. Unlike the managed facial studio, this
manual MetaHuman bridge had no on-demand service startup callback.

Multiple leftover manual HTTP servers also occupied/reused Windows port 8137.
Only identified MetaHuman server copies were stopped. Facial Studio's existing
8129/8766 helper was preserved.

## Delivered correction

- The existing local helper accepts explicit site/bridge ports and serves
  MetaHuman on 8137/8767 with exact-origin and Host validation.
- A valid authorized WAV request starts the existing Docker Desktop and local
  NVIDIA pipeline when necessary. Models are not installed or downloaded.
- Both managed listeners use exclusive Windows binding to prevent duplicate
  manual servers from taking their connections.
- Allowed-origin HTTP errors carry CORS headers once. Unavailable inference
  returns 503; invalid input returns 400. Unauthorized callers remain rejected.
- The browser names an unreachable bridge and its allowed-origin requirement.

## Verification

`scripts/test-audio2face.py`: 21 tests passed, including allowed-origin error
responses, busy bridge errors, rejected hosts/origins, configurable site-port
Host validation, exclusive Windows binding and Docker startup sequencing.

Actual cold startup was observed in `build/facial-studio-local-8137/studio.log`:
Docker Desktop started, the existing `webengine-audio2face-pipeline` container
started, and gRPC became ready in about 29 seconds. The first browser run reached
real NVIDIA speech but its newly added test waited for the transient Finished
state. Source inspection showed that the studio retires the voice and returns
Ready; the test was corrected to require stream End and Ready after playback.

The corrected `scripts/metahuman-inference-smoke.cjs` passed WebGPU using Gavin
and the bundled welcome WAV with no file selection. HTTP 200 carried NVIDIA
PCM/facial controls, playback reached 9.7 seconds, the stream ended, and the
studio returned Ready with no error. Evidence:
`build/evidence/metahuman/inference-recovery-webgpu/{report.json,nvidia-speaking.png}`.
The user's existing browser tab was also retried successfully without resetting
their expression, camera or automatic-blink settings; its error cleared.

Windows Direct D3D12 passed the existing `--inference-smoke` with Gavin and
`--bridge http://127.0.0.1:8767`, without WAV/clip overrides. The report confirms
`live: true`, `inference: true`, positive speech deformation, cancellation and a
second inference run through completion. Evidence:
`build/evidence/metahuman/inference-recovery-windows/report.json`.
No C++ or Wasm changes were needed; this fix changes the external helper and browser UI.
WebGL2 rendering and physical mobile devices were not rerun for this network fix.
The helper is running locally; the manual launch does not add a sign-in task.

## Full-body Studio default audio and live inference — 2026-11-16

The browser demo at `http://127.0.0.1:8149/?body=1` now runs on the managed
helper with its own loopback bridge at port 8770. The default welcome WAV
response advertises that bridge. The bridge accepts the page's exact origin.
The prior local Studio listeners on 8129/8766 and 8137/8767 were retained.
Windows inference used its existing default bridge on 8766.

| Target | Baked welcome with the body active | Real NVIDIA inference with the body active |
| --- | --- | --- |
| Chrome WebGPU | Passed | Passed |
| Chrome WebGL2 | Passed | Passed |
| Windows D3D12 | Passed | Passed |
| Windows Dawn | Passed | Passed |

The browser test started from the full-body URL, opened the upper-body framing,
played the staged take, and verified that inference uploaded the exact bundled
original WAV with no selected file. Both browser requests returned HTTP 200
and finished playback at 9.700 seconds. The two Windows runs exercised
`--body-smoke --inference-smoke` with the staged default recording, active body
motion, live facial deformation and full playback. The Audio2Face regression
suite passed 21 tests including bridge discovery and rejection of an untrusted
Host. The live tests used the running local NVIDIA service.

Reports are in `build/evidence/gavin-inference/`. The launcher log is in
`build/facial-studio-local-8149/studio.log`.
