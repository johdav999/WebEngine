# Render surfaces

A render surface is a camera or retained GUI output that an opaque unlit material
can display on a mesh. Browser WebGPU, WebGL 2, Windows Dawn and direct D3D12 use
the same configuration. Each renderer owns the surface's GPU storage. Use
ordinary window views for viewport-only split screen or picture in picture.

## Camera feeds

```cpp
auto feed = std::make_shared<engine::RenderSurface>(256, 128);
engine::MaterialInstance monitorMaterial;
monitorMaterial.shader = engine::MaterialShader::Unlit;
monitorMaterial.baseColorTexture = standbyImage;
monitorMaterial.baseColorSurface = feed;
monitorMesh.setMaterial(0, monitorMaterial);

std::array views = {engine::RenderView{&mainCamera}, engine::RenderView{&rearCamera}};
views[1].target = feed;
renderer.setViews(views);
```

On Windows, use `DesktopView` with the same `target` and camera component ID,
then call `DesktopHost::setViews(sceneId, views)`. Register views at an idle
boundary. Browser views borrow their cameras until replaced; remove the view
before destroying its camera. The desktop host resolves registered camera IDs
against the active scene each frame and skips removed cameras.

`RenderSurface` is immutable. Use a new handle to change the extent, then
replace the producer view and material binding at the same idle boundary. The
extent is independent of the window, DPR and main render scale. A plan allows
one producer per handle, at most four surfaces, dimensions from 1 through 2048
and at most 4,194,304 pixels in total. Invalid plans leave the previous plan in
place. The normalized camera viewport resolves against the surface's dimensions.

Surface producers render before window views. Each refresh clears the whole
surface to the default clear color, then applies the view's optional clear color
inside its own viewport. Each capture draws the ordinary opaque and masked mesh
layers using its camera's visibility mask and detail selection. Sky and analytic
fog follow the view flags. Surfaces use single-sample SDR color, private depth and
top-left UVs. Capture omits shadows, water, volumetric fog, transparent draws,
billboard and ribbon effects, post-processing and GUI. Window views keep their
normal features and draw GUI once after composition.

Set the producer's `refreshSurface` to `false` to hold the previous image while
it stays registered. Applications choose the refresh cadence and can skip a
capture when a feed is hidden. Disabled cameras or empty viewports also skip the
capture. The material uses its ordinary base-color texture (white if absent)
until the first complete capture, when no producer is registered, during every
offscreen surface capture, and after recovery until refreshed. A monitor seen by
its own camera therefore displays its static fallback in that feed. GPU images
are scoped to the renderer and scene binding. Archives save camera components,
window views, and the static material fallback. Recreate producer views and
surface bindings when restoring a scene.

## GUI on a mesh

Create a separate `GuiSystem` for each independently controlled panel. Configure
its font, widgets and styles as you would for the window GUI. Set `surfaceGui`
and `target` on the view, and leave the camera empty. The same fields are
available on `DesktopView` when using `DesktopHost::setViews`.

```cpp
auto display = std::make_shared<engine::RenderSurface>(512, 256);
auto panel = std::make_shared<engine::GuiSystem>();
// Set the panel font and add widgets before rendering.
engine::RenderView producer{.target = display, .surfaceGui = panel};
engine::MaterialInstance screenMaterial;
screenMaterial.shader = engine::MaterialShader::Unlit;
screenMaterial.baseColorTexture = standbyImage;
screenMaterial.baseColorSurface = display;
monitorMesh.setMaterial(0, screenMaterial);

std::array views{engine::RenderView{&mainCamera}, producer};
renderer.setViews(views);
```

Refresh lays out the full panel in target pixels, clears the color surface, and
draws the GUI before window views sample it. An omitted `clearColor` uses the
default surface clear. The view plan shares ownership of the GUI source. Update
widgets and replace the plan on the owner thread at idle boundaries. Camera and
GUI surfaces share the same producer and pixel limits, refresh policy, UV
orientation, fallback behavior, and scene/recovery lifetime. GUI producers and
their live bindings are runtime data and are omitted from scene archives.

## Interactive panels

Use the optional `GuiSurfaceInput` in `engine_gui` to route a window pointer to
one or more panels. Each binding names a mesh component, its material slot,
the surface sampled by that slot, and the same GUI system supplied to the
producer. Use separate GUI systems and surfaces for distinct bindings.

```cpp
#include "engine/gui_surface_input.hpp"

engine::GuiSurfaceInput panelInput(scene);
const engine::GuiSurfaceBinding panelBinding{monitorMesh.id(), display, panel};
panelInput.setBindings({&panelBinding, 1});

// From the host pointer handler, after the window GUI has had first refusal.
const bool consumed = panelInput.pointer(action, pointerId, windowPixel,
    mainCamera, mainCamera.pixelViewport(windowWidth, windowHeight));
```

Coordinates and viewport must use the same pixel space. Browser input packets
provide canvas backing pixels. On Windows, use the logical pointer and
logical window extent together, or scale both into the backbuffer coordinate
space. Return the consumption result before handling a scene click. Pass the
primary button and the original pointer ID. Forward pointer cancellation,
call `cancel()` when losing host focus or switching scenes, and keep the
borrowed scene alive until the router has been removed. Wheel routing is
available through `wheel()`. Applications choose which GUI owns keyboard
focus and text entry.

The router uses the selection system's exact mesh triangle test and camera
near/far and visibility masks. It checks geometric occlusion even for sibling
meshes on the same actor. The constructor accepts an optional occluder mask
for effects or transparent geometry which should allow pointer input to pass.
Use one opaque unlit World-layer display slot per mesh. Hit UVs include the
resolved material's scale and offset and must land within the surface domain.
The test uses original mesh geometry rather than render LOD, and geometric
occlusion rather than per-pixel alpha. A captured press remains with its GUI
across other panels. Outside the panel, movement clears hover and release
ends capture without activating the covered or unrelated widget.

Set bindings on the owner thread at idle boundaries as you update the view
plan. Omit held or unregistered producers when they should receive no input.
An invalid replacement leaves the current bindings and capture intact. A
successful replacement cancels old capture and hover. Destroyed, disabled,
or rebound mesh handles are rejected on dispatch or `synchronize()`. If the
application retains a panel GUI beyond router teardown, call `cancel()`
before teardown so it does not retain capture. Input handlers may schedule
changes for the next idle boundary.

## Diagnostics and demo

`renderSurfacePasses` counts refreshed camera and GUI surfaces this frame.
`renderSurfaceBytes` estimates allocated surface color and depth payload. A held
surface keeps its allocation. Render cost scales with the number and size of
refreshed targets and their visible content.

The shared camera and GUI fixture lives in `examples/render_surface_demo.hpp`.
Build the Windows demo with `scripts/build-windows.ps1` or the
`webengine_render_surface_windows` CMake target. Launch it with `--backend dawn`
or `--backend d3d12`. Use L/F/R/S/X for camera live/hold/refresh/resize/remove
and G/H/J/K for GUI live/hold/refresh/remove. In the browser playground, open
`?scene=render-surface` for the camera feed or `?scene=gui-surface` for the speed
and altitude boards. Run `gui`, `render_view`, `scripts/render-surface-smoke.cjs`, and
`scripts/render-surface-windows-smoke.py <path-to-webengine_render_surface_windows.exe>`
with fresh builds.

Click either live GUI board to toggle its readout. The input fixture checks
the occluded crossbar and release outside the captured display. Run
`gui_surface_input` for coordinate mapping, same-actor occlusion, pointer ID
isolation, registration replacement, and mesh removal.

## Validation

- Browser WebGPU and WebGL 2 each passed 16 pixel cases in headless Edge with
  Emscripten 6.0.11. Windows Dawn and direct D3D12 each passed 17 framebuffer
  and counter cases. Coverage includes camera feeds, independent GUI panels,
  text, clipping, depth occlusion, the window GUI, hold and refresh, fallback,
  and graphics recovery.
- Native `gui` and `render_view` passed shared producer validation, extent,
  batching identity, and archive checks. Desktop fallback and recovery unit
  suites passed separately.
- WebGL 2 shader startup and restoration took longer than the smoke runner's
  usual timeout on this machine. The fixture allows a longer shader startup
  window. Physical mobile devices were outside this run.
