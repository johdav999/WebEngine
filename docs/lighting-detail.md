# Contact occlusion, rectangular emitters and local-light budgets

| Feature | Browser WebGPU | Browser WebGL2 | Windows Dawn | Windows D3D12 |
| --- | --- | --- | --- | --- |
| Screen-space ambient occlusion | Yes | Yes | Yes | Yes |
| Rectangular area lights | PBR | Basic and compact PBR | PBR | PBR |
| Extended direct local lighting | Optional 32-light tier | Optional 32-light tier | Optional 32-light tier | Optional 64-light clustered tier |
| [Screen-space reflections](dynamic-lighting.md#screen-space-reflections) | HDR | HDR and compact PBR | HDR | HDR |
| [Baked diffuse lightmaps](baked-lightmaps.md) | Imported GLB | Imported GLB | Imported GLB | Imported GLB |

## Screen-space ambient occlusion

Set `RenderQuality::screenSpaceAmbientOcclusion = {true, .65f, 1.f}`. The settings
are enabled, radius in world-scale view units (`.01–25`) and strength (`0–2`).
The effect defaults off. Zero strength also skips the pass.

The renderer reconstructs positions and local normals from opaque World depth
within each window view. Twelve fixed directions with three staggered sample
distances estimate contact darkening. The pass runs in perspective and orthographic views after opaque
and masked geometry, before transparency, overlay and GUI. HDR, SDR and supported
multisampling use their active scene attachments. Offscreen render surfaces and
planar captures use their ordinary shading. Read `screenSpaceAmbientOcclusionPasses`
in the frame performance counters to check that the pass ran.

The composite multiplies opaque scene color. Emissive and directly lit opaque
surfaces can also be affected. Hidden and off-screen occluders have no depth
sample, so corners can change as a camera moves. Keep radius near the contact
distances the scene needs. This is a fixed-sample effect with a full-resolution
pass per participating window view.

## Rectangular area lights

```cpp
auto& fixture = actor.addComponent<engine::LightComponent>("Ceiling fixture", engine::LightType::Rectangle);
fixture.direction = {0, -1, 0};
fixture.areaRight = {1, 0, 0};
fixture.areaSize = {1.8f, .22f};
fixture.range = 5;
fixture.intensity = 4;
fixture.validate();
```

The hierarchy transforms the center, emitted direction and width axis. The
collector orthogonalizes the right axis against the direction. Full width, height
and range use world units. The dimensions are finite values from `.001` to `10000`,
and the local width axis must be finite and independent of the emitted direction.
The fixture emits through its front face. Sixteen equal-area cells integrate the
extended source using the renderer's BRDF or WebGL2 basic lighting. Elongated
fixtures place eight cells along the long axis. Range applies from each sample.
Intensity is an engine radiance scale per unit area. Very close receivers can show
the limits of the fixed sampling density.

Rectangles occupy one shared light slot each and participate in dynamic diffuse
and off-screen reflection tracing through proxy visibility rays. Real-time rectangle
shadow maps and volumetric scattering are unsupported. Use ordinary fixture mesh
materials to author the fixture's visible housing and luminous surface. Set size
and width axis through `LightComponent` or `PrefabLightSettings`. Scene archive
v47 persists rectangular fixtures and supplies defaults when loading earlier records.
Publish matching browser host and archive worker artifacts.

## Extended local lighting on WebGPU, WebGL2 and Dawn

Set `RenderQuality::extendedLocalLights = true` and check
`RenderCapabilities::maxExtendedLocalLights` after renderer initialization.
The eight primary slots retain the normal light selection and shadow planning.
Each camera view adds up to 24 positive-intensity point, spot and rectangular
lights in scene order. The collector applies the camera visibility mask. The
extended selection intersects the influence radius with the view frustum, so
an emitter just outside the image can still illuminate a visible surface.
Rectangle bounds include the furthest possible emitter sample.

The mesh shaders evaluate the additional lights for direct material, hair and
water shading. Additional lights are unshadowed and the existing primary list
feeds volumetric lighting, planar reflections and offscreen render surfaces.
Each covered fragment can evaluate all of the view's active lights. The option
defaults off, so applications can enable it for scenes that need the extra budget.
The frame performance `lights` counter includes submitted extra lights.

## Clustered local lighting on direct D3D12

Set `RenderQuality::d3d12ClusteredLighting = true` on the desktop host and
check `RenderCapabilities::maxClusteredLights` for availability. The regular
eight-light selection supplies the first slots and still owns the shadow and
volumetric budgets. The grid admits up to 56 additional visible point, spot and
rectangular lights in scene order, retaining the camera's visibility mask.
Additional spot contributions use unshadowed direct lighting. Directional lights
use the primary selection.

The CPU builds a conservative 12×8×16 view grid with logarithmic depth for
perspective cameras and linear depth for orthographic cameras. The pixel shader
looks up its cell and evaluates the light slots in its mask. Material, hair and
water highlights use it for the direct view, including camera render surfaces.
Mirrored planar captures and volumetric fog keep the primary light list.
`clusteredLightingViews` and `clusteredAdditionalLights` are per-frame totals.

## Compare the effects

Open `?scene=lighting-detail` on the browser demo. The scene selector compares
the contact fixture, rectangle, point and back face. Toggle contact occlusion
while the camera is fixed. Open `?scene=lighting-detail&view=many-lights&extendedLights=1`
to inspect the larger light budget. On Windows use the lighting gallery.

```powershell
build/windows-desktop/Release/webengine_lighting_windows.exe --backend dawn --lighting-detail contact --ambient-occlusion
build/windows-desktop/Release/webengine_lighting_windows.exe --backend dawn --lighting-detail many-lights --extended-local-lights
build/windows-desktop/Release/webengine_lighting_windows.exe --backend d3d12 --lighting-detail rectangle
build/windows-desktop/Release/webengine_lighting_windows.exe --backend d3d12 --lighting-detail many-lights --clustered-lighting
```

Run `node scripts/lighting-detail-smoke.cjs` against the local demo and
`python scripts/lighting-detail-windows-smoke.py <lighting-executable>` for
framebuffer comparisons. The `spotlight` and `dynamic_gi` tests cover rectangle
settings, archives and proxy transport.

Set `EXTENDED_LIGHTS_ONLY=1` for the focused browser comparison, or pass
`--extended-only` for the focused Windows Dawn comparison.

## Extended local-light validation

The many-lights fixture puts eight zero-intensity lights in the primary slots.
Desktop Chrome submitted 32 lights with the extended tier on, and returned to
eight with it off. The rendered wall gained 289,053 brighter pixels on WebGPU,
263,028 on WebGL2 compact PBR and 302,298 on WebGL2 basic. Turning the tier off
restored the baseline within the smoke's pixel threshold. The contact and
rectangular emitter comparisons passed on all three browser paths.

Windows Release on Dawn over hardware D3D12 submitted 32 lights and produced
188,171 brighter pixels than the eight-light baseline. The Windows and Wasm
spotlight tests also checked the cap, scene order, mask and influence bounds,
and preserved the primary shadow slot.

## Validation on 2026-12-13

The Emscripten 6.0.11 build passed the rectangle archive and editor tests in
Wasm. Desktop Chrome pixel comparisons passed on WebGPU and WebGL2 in its basic
and compact PBR tiers. Both camera projections showed darkening at contacts
with the effect enabled and restored the baseline after disabling it. The long
fixture's center red channel measured within one display-space value of its
brightest sample across the center row on all three browser paths. The browser
indirect-lighting suite also rechecked screen-space reflection and recovery.

Windows Release captures on Dawn and direct D3D12 passed both camera
projections, rectangle spread and sidedness. The 64-slot D3D12 fixture
admitted 56 additional lights, lit the final slot in the second mask word and
rejected the extra light over budget. The Dawn comparison retained the same
framebuffer when the D3D12 setting was toggled. The five focused Windows CTests
and both Windows screen-space reflection comparisons also passed.

The Blender Cycles regression reproduced red diffuse bounce on a white floor
and zero baked radiance after removing the bounce wall. The test also exercises
per-instance UVs and preservation of an existing output after a failed bake.
