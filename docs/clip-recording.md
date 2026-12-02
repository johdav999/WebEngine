# Gameplay video recording

Record Clip captures the composed game viewport and saves a local video. It fits
the source aspect ratio inside 1280×720 with black bars, targets 30 FPS, and
ends each session after at most 120 seconds. The saved image includes the
engine-rendered HUD. Simulation pause can still show menus and other rendered
changes during a clip. Recording uses the presentation and audio paths without
advancing simulation. For scrubbable vehicle poses and racing ghosts, see
[Replay and ghost recording](replay-recording.md).

## Browser

Load `web/clip-recorder.js` in the game shell. The same adapter works with the
WebGPU and WebGL 2 canvas. Set `createAudioMix` to the engine's browser game
mix, or omit it for video-only capture. Start from a click or other user gesture.

```js
const recorder = new EngineClipRecorder.Recorder(canvas, {
  createAudioMix: () => EngineAudioDevices.captureMix(),
  onChange: status => updateRecordingControls(status),
});

// Wire start() and stop() to buttons. Call frame() only after game rendering.
recordButton.onclick = () => recorder.start();
stopButton.onclick = () => recorder.stop();
function afterViewportRender() { recorder.frame(); }
```

After the status phase is `ready`, `recorder.clip` provides the completed `blob`
and `filename` for a local download. The game shell owns the download link and
its object URL. Call `dispose()` when removing the host. The playground stops
the current clip on page suspension or graphics interruption. Use
`recorder.supported` to gate the start control and handle errors reported by
`snapshot()` or `onChange`. The adapter prefers WebM with VP8/Opus and offers
MP4 with H.264/AAC when WebM is unavailable. Active encoded data is limited to
128 MiB. Canvas-rendered UI is in the video. HTML UI and audio played outside the
game mix sit outside its scope.

### Browser validation

Build with the repository-local [Emscripten SDK](../README.md#run-on-windows), then
run `scripts/clip-recording-smoke.cjs` with Playwright, Chromium, `ffmpeg` and
`ffprobe`. It checks a real downloaded clip on WebGPU and forced WebGL 2. See the
script for browser, staged site and evidence settings.

## Native Windows

Link `WebEngine::Desktop` and include `engine/desktop.hpp`. Start once the
viewport is active and the renderer is ready. The optional `DesktopAudioBackend`
is the application's own game audio device. The clip follows its output gain and
mute. Supply `nullptr` for a video-only MP4.

```cpp
host.startClipRecording(destination, &gameAudioDevice);
// Continue stepping the host normally while the clip records.
host.stopClipRecording();
// Poll on the host thread. Saved means the MP4 is available at destination.
const auto clip = host.clipRecordingStatus();
```

The app supplies a new `.mp4` destination in an existing directory. An existing
file is preserved. Stop requests asynchronous finalization. `cancelClipRecording`
discards an active session. The status reports state, elapsed seconds, dropped
video frames and any encoder error. Minimize, focus loss, suspend, opening a
native file dialog, graphics loss and normal window close finish the active clip.
The vehicle demo writes `clip-<timestamp>.mp4` to its profile's Saves directory.

Dawn and direct D3D12 record the final 8-bit window output with the HUD.
The game thread schedules at most one frame per rendered frame and skips missed
slots. Readback and encoding are bounded. Copies already in flight can be
discarded when the clip stops. A Windows Media Foundation worker writes H.264
video and, when requested, an AAC stereo track. Availability depends on Windows
media components. `captureFrame` remains available alongside recording.

### Windows validation

Configure the Windows build as described in [native Windows](windows-native.md).
Build and run `windows_clip_smoke` in fresh evidence directories. The smoke uses
the rendered vehicle demo, the actual GUI button and an audible tone paired with
a color change. It also exercises screenshot coexistence, collision with an
existing file, and cancellation.

```powershell
cmake --build build/windows --config Release --target windows_clip_smoke
./build/windows/Release/windows_clip_smoke.exe dawn build/evidence/clip-dawn
./build/windows/Release/windows_clip_smoke.exe d3d12 build/evidence/clip-d3d12
python scripts/verify-windows-clips.py build/evidence/clip-dawn build/evidence/clip-d3d12
```

The verifier uses `ffmpeg` and `ffprobe` to check dimensions, cadence, codecs,
black bars, the rendered marker, and the captured tone. For an isolated audio
output during the smoke test, set `SDL_AUDIODRIVER=dummy` before running the two
executables. The test still records from the engine's actual SDL mixer.

## Verified on November 19, 2026

| Target | Evidence |
| --- | --- |
| Chromium WebGPU | Played the downloaded 1280×720 WebM in Chromium. Decoded changing viewport pixels and late-starting game audio. Recording continued during simulation pause and finalized on page freeze and graphics loss. |
| Chromium forced WebGL 2 | Passed the same download, playback, audio and lifecycle checks. |
| Windows Dawn | Decoded a 1280×720 H.264 MP4 at nominal 30 FPS with 48 kHz stereo AAC. HUD color and tone onsets differed by 6.7 ms. |
| Windows direct D3D12 | Passed the same decode and output checks. HUD color and tone onsets differed by 20 ms. |

Both native runs also passed the GUI, concurrent screenshot, cancellation and
existing-file checks. The desktop API regression tests for Dawn and direct
D3D12 and the desktop audio environment test passed. FFmpeg emitted an Opus
packet-header diagnostic when probing the browser WebM files and decoded both
audio and video. The clips played in Chromium. MP4 fallback audio timing,
sustained recording under load, and physical mobile browsers still need coverage.
