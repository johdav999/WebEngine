# Platform2D plugin

`WebEngine::Platform2D` is an optional C++20 gameplay plugin for side-view
platformers. It adapts the movement-room controller, swept contact test, and
sprite-atlas presentation from the Magni game in the Platformer repository.
The plugin has the same source on browser and Windows. It composes
`engine_core` and uses the existing scene, motor and rendering resources.
The source mechanisms came from Platformer's `src/movement.cpp`,
`src/movement.hpp` and `src/contact.hpp`.

## What goes where

| Platform2D provides | Each game supplies |
| --- | --- |
| Horizontal acceleration and braking, air control, jump buffering, and tap/hold jump height over `CharacterMotorComponent`. | Its player actor, capsule and motor tuning, gameplay depth, level geometry and collision layers. |
| Shared commands for movement axis, jump press and jump hold, plus movement state, facing and cues. | Input bindings, fixed-step scheduling through `Application` or `Scene`, and what each cue does, such as a landing sound or footstep. |
| A swept XY segment-versus-bounds contact test. | Contact bounds, which objects to test, how broad to make the player contact volume, and consequences such as collecting, taking damage or reaching an exit. |
| A configurable, shared sprite-atlas mesh and frame/flip material update. | Atlas artwork, state-to-frame mapping, animation timing beyond the movement signals, draw order, camera, audio, HUD and effects. |
| A movement reset or a respawn at a caller-supplied foot position. | Spawn/checkpoint selection, safe clearance, what level state to reset or restore, lives, completion, travel and save format. |

Magnetism, combat, NPCs, campaign state and authored rooms remain in the
game. Model a moving platform with the existing kinematic body and collider
components. The motor supplies grounded support behavior. The game controls
its route, speed and rider clearance.

## Link the plugin

Set `WEBENGINE_BUILD_PLATFORM2D=ON` before configuring the engine and link
`WebEngine::Platform2D` from your game target. Include
`engine/platform2d.hpp` or the individual headers. The plugin is a
source-linked static target created through the WebEngine module helper.
The module-composition registry and desktop or browser host are separate
dependencies. Keep browser event handling and native window policy in the
respective game hosts.

```cmake
set(WEBENGINE_BUILD_PLATFORM2D ON)
add_subdirectory("${WEBENGINE_SOURCE_DIR}" webengine)
target_link_libraries(my_game PRIVATE WebEngine::Platform2D)
```

Define `my_game` in your project before calling `target_link_libraries`.

## Drive an actor

Use one `engine::platform2d::Movement` per actor. Attach one active
collision-aware `CharacterMotorComponent` directly to a scene-root actor.
Create the game geometry with the ordinary physics components. The command
controls X speed, the motor solves Y motion and collision, and the level's
collision setup should support the intended Z play plane.

```cpp
#include "engine/platform2d.hpp"

engine::platform2d::Movement movement;
// In the game input callback. Forward the press edge once and the held state.
movement.command(moveAxis, jumpPressed, jumpHeld);

// Before each engine physics step, or from the controlling actor's fixed tick.
movement.step(motor, fixedSeconds);
```

The controller reads the previous solved `MovementResult` and submits a
command for the upcoming motor step. Update it once per fixed step, never
from a render callback. The first fixed step after a landing is when the
controller can observe that landing. A buffered request uses grounded
takeoff, subject to the motor's current contact checks. Holding Jump preserves
ascent. Releasing it after the minimum ascent interval clears vertical speed
by resetting the motor at the last solved foot position. There is no airborne
coyote jump.

Defaults from the donor movement controller are 7 m/s top speed, 55 m/s²
ground acceleration, 75 m/s² braking, 25 m/s² air control, a 0.12 s jump
buffer and 0.15 s minimum ascent. A zero jump buffer still accepts an immediate
grounded press. The game configures the motor separately.
Magni's movement room used 10 m/s launch speed and 24 m/s² gravity. Test
run-up, takeoff and landing margins on the game's own geometry.

Use `motion()`, `facing()` and `runFrame()` to choose visual frames.
`takeCues()` consumes a bitmask of Jump, Land, Step and Respawn cues. A bit
represents at least one occurrence since the last read. `cancel(motor)`
clears queued input and stops the horizontal command, so the game can call it
when input ownership is lost. `reset(motor)` also resets movement presentation
and cues. `respawn(motor, foot)` resets movement and emits the respawn cue
at a position chosen and checked by the game.

## Contact checks and sprite atlas

`firstContact(previous, current, bounds)` returns the earliest contact fraction
in `[0, 1]` for a point segment and inclusive XY bounds, or an empty result.
For a moving target, subtract its corresponding position from each endpoint
and test against bounds relative to that target. For a wider player contact
area, expand the target bounds before calling. Use the authoritative positions
sampled at the simulation boundaries. Decide in game code how to order
multiple contacts and whether to accept them.

`SpriteAtlas` takes an immutable `Texture` and an `AtlasLayout` with
columns, rows, cell dimensions, pivot in pixels and pixels per world unit.
The pivot uses cell-local pixels measured from the top left. Use the shared
`mesh()` to create a mesh component, then call `apply(component, frame, faceLeft)`
with a zero-based row-major frame. Atlas texture and unlit masked-alpha
material use existing renderer paths. The atlas owns its resources and
keeps no scene or component pointer. A game can reuse one atlas for many
sprites and choose a different frame for each of them. Render from local +Z.
The texture must be a complete RGBA8 grid of up to 4096 pixels per side. The
atlas owns material override slot zero, and facing mirrors the geometry and
artwork around the pivot. Use white component tint for the source colors.

A Magni migration can retain the original 3×2 grid of 160×192 px cells, pivot
`{80, 176}`, and 134 pixels per unit. The game maps Idle to frame 0, Run to
frames 1–2, Rise to 3, Fall to 4, and Land to 5. The same API accepts different
atlases and frame maps for other games.

## Build and verify

Follow the [repository setup](../README.md#run-on-windows) and the Emscripten
pin in [`.emscripten-version`](../.emscripten-version). Configure
`WEBENGINE_BUILD_PLATFORM2D=ON` and `BUILD_TESTING=ON` for the focused
checks. Also set `WEBENGINE_BUILD_PLATFORM2D_DEMO=ON` for the rendered sample.

```powershell
cmake -S . -B build/windows -G 'Visual Studio 18 2026' -A x64 -DWEBENGINE_BUILD_WINDOWS=ON -DWEBENGINE_BUILD_PLATFORM2D=ON -DWEBENGINE_BUILD_PLATFORM2D_DEMO=ON -DBUILD_TESTING=ON
cmake --build build/windows --config Release --target platform2d_movement_tests platform2d_sprite_tests platform2d_demo_windows
ctest --test-dir build/windows -C Release -R '^platform2d_(movement|sprite)$' --output-on-failure
& ./.tools/emsdk/upstream/emscripten/emcmake.exe cmake -S . -B build/web-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DWEBENGINE_BUILD_PLATFORM2D=ON -DWEBENGINE_BUILD_PLATFORM2D_DEMO=ON -DBUILD_TESTING=ON
cmake --build build/web-release --target platform2d_movement_tests platform2d_sprite_tests platform2d_demo
ctest --test-dir build/web-release -R '^platform2d_(movement|sprite)$' --output-on-failure
python scripts/platform2d-smoke.py --exe build/windows/Release/platform2d_demo_windows.exe --site build/web-release/platform2d-site --evidence build/evidence/platform2d
```

The sample is under `examples/platform2d`. Start the Windows executable
directly or serve the browser build with
`python scripts/serve.py --directory build/web-release/platform2d-site`.
In Signal Run, use A/D or the arrows to move, Space to jump, and R to retry.
Collect the cell over the gap, then reach the beacon. The browser also has
on-screen controls. The smoke runner uses Python Playwright, Chromium and
Pillow for state and framebuffer checks.

## Validation on 2026-11-21

- **Windows Release** passed the movement and sprite CTests. The Dawn and
  direct D3D12 demos each completed the level using action packets submitted
  through `DesktopHost`. Each 960×540 before-and-after capture changed 3,519
  pixels above the test threshold.
- **Browser and Wasm** passed both focused tests in SDK Node with Emscripten
  6.0.11. Desktop Chrome completed the same route with keyboard input on forced
  WebGPU and WebGL2. The before-and-after captures changed 3,558 and 3,447 pixels,
  respectively, at 960×540. The default URL also started with automatic WebGPU
  selection on this machine.
- **Consumer configuration** omitted the plugin target with its option disabled.
  A separate headless consumer configured successfully with Platform2D enabled
  and the module registry and renderer hosts disabled.

All four rendered runs verified one jump, three landings, one respawn, a swept
pickup and beacon completion. Evidence is under
`build/evidence/platform2d-browser` and `build/evidence/platform2d-windows`.
The browser result covers desktop Chrome. Physical touch devices were outside
the test.
