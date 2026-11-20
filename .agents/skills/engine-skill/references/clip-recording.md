# Gameplay video recording

Check the consumer's selected WebEngine revision for `docs/clip-recording.md`
and the actual browser JS or native host APIs before using them. The installed
guide and a consumer's pinned engine can describe different revisions.

The opt-in host service records the composed game viewport and engine-rendered
HUD. It fits the viewport inside 1280×720, targets 30 FPS and caps each clip at
120 seconds. Use presentation time. Leave `Application` as the sole simulation
and frame scheduler. Keep start/stop controls and destinations in the game.

- Browser WebGPU and WebGL 2 use `web/clip-recorder.js`. Instantiate
  `EngineClipRecorder.Recorder(canvas, {createAudioMix, onChange})` and call
  `frame()` after rendering. Start from a user gesture. For game audio, supply
  `createAudioMix: () => EngineAudioDevices.captureMix()`. Probe `supported`,
  handle status, and use `clip.blob` and `clip.filename` after `ready`. The
  browser prefers WebM/VP8/Opus and falls back to MP4/H.264/AAC. It bounds
  encoded data to 128 MiB. Release the
  shell's object URL and call `dispose()` when removing its host. HTML overlays
  and audio sources outside the game mix sit outside the capture.
- Windows Dawn and direct D3D12 use `DesktopHost::startClipRecording(path, audio)`
  from `engine/desktop.hpp` and `WebEngine::Desktop`. Pass the game's own
  `DesktopAudioBackend` pointer for stereo game PCM or omit it for video-only.
  Use `stopClipRecording` to finalize, `cancelClipRecording` to discard, and
  `clipRecordingStatus` on the owner thread. A new `.mp4` in an existing directory
  is published after the H.264/AAC Media Foundation writer finalizes. Bounded
  pre-present readback and the encoder can drop source frames under load.

Browser build uses the repository's pinned Emscripten SDK (`scripts/build.ps1` on
Windows). Run `scripts/clip-recording-smoke.cjs` on WebGPU and forced WebGL 2.
Build `windows_clip_smoke` in the documented Windows build and run it explicitly
with each native backend. Decode the saved clip to verify actual video, HUD and
game audio. See `docs/clip-recording.md` for commands and build requirements.
Check the consuming game separately when it uses its own shell or output route.
