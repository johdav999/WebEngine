# Platform2D gameplay plugin

Find `WebEngine::Platform2D` in the game's selected engine checkout. Enable
`WEBENGINE_BUILD_PLATFORM2D=ON` before configuring the engine and link the
target from the game. Include `engine/platform2d.hpp` or the individual headers.
Platform2D links `engine_core` and uses the existing character motor and
rendering resources. See engine-root `docs/platform2d.md` for full setup.

## Integrate a platformer

- Keep one `engine::platform2d::Movement` per actor and use a single active
  collision-aware `CharacterMotorComponent` on a scene-root actor. Forward
  normalized horizontal input and one jump press edge through
  `command(axis, pressed, held)`. Call `step(motor, seconds)` once before the
  upcoming physics solve. The motor owns contact, gravity and platform support.
  The controller owns X acceleration, ground jump buffering and release-to-cut
  jump height. Game code supplies capsule settings and collision geometry.
- Consume `motion()`, `runFrame()`, `facing()` and `takeCues()` as presentation
  signals. Clear held and pending inputs when the host loses control ownership.
  Game code chooses and validates the foot position before calling
  `respawn(motor, foot)`. It owns checkpoints, persistent state and outcomes.
- Use `firstContact` for a swept point versus inclusive XY bounds. For moving
  targets, express both segment endpoints relative to their corresponding
  target origins. Games define contact areas, target ordering and consequences.
- Construct a shared `SpriteAtlas` from immutable RGBA8 data and a fixed grid,
  pivot and pixel density. Attach its `mesh()` to an ordinary mesh component.
  Apply row-major frames and facing to that component's material slot zero.
  Art, state-to-frame mapping, camera, audio, level content and abilities live
  in the game. The atlas has no scene or clock ownership.

## Verify the selected host

With `BUILD_TESTING=ON`, build `platform2d_movement_tests` and
`platform2d_sprite_tests` for native Windows and pinned Emscripten. Run CTest
with `-R "^platform2d_(movement|sprite)$"`; Wasm runs through SDK Node.

The original Signal Run sample in `examples/platform2d` shows the game-owned
controller and host adapters. Enable `WEBENGINE_BUILD_PLATFORM2D_DEMO` and
build `platform2d_demo` for browser or `platform2d_demo_windows` for Windows.
Run engine-root `scripts/platform2d-smoke.py` with the staged site and Windows
executable to exercise the route and capture both browser and Windows backends.
Read the recorded scope in `docs/platform2d.md` before making platform claims.
