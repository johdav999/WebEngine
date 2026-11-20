# Baked diffuse lightmaps

Use Blender Cycles to bake indirect diffuse light from a static scene into per-object textures. The exported GLB keeps the mesh's PBR surface, normal map and direct-light response. Each lightmap carries the diffuse bounce multiplied by the receiving material color, plus its original emission, in the glTF emissive texture. Dynamic lights can still cast shadows and produce specular highlights.

From the WebEngine repository, run Blender in background mode on the source scene.

```powershell
& 'C:/Program Files/Blender Foundation/Blender 3.5/blender.exe' -b room.blend --python-exit-code 1 -P tools/bake_lightmaps.py -- build/room-baked.glb --size 512 --samples 64 --bounces 3
```

The tool creates a lightmap UV atlas for each receiver and traces the visible static scene, including its lights and other surfaces. Give it applied, static meshes with Principled BSDF surfaces. The source blend file is never saved. Increasing the sample count reduces noise and increasing map size improves spatial detail. A completed export replaces the output file only after its material bindings pass verification. Bake again after moving static geometry or changing the lights that supplied the bounce.

Load the result through the normal GLB importer or the browser's **Import model** picker. The browser WebGPU, WebGL2, Windows Dawn and D3D12 renderers consume the embedded maps. When source textures and lightmaps use different UV channels, the GLB importer uses its existing bounded per-primitive texture atlas, which can reduce effective detail. The usual GLB import byte and texture budgets apply. The exporter scales HDR radiance into an sRGB PNG and retains its multiplier in the material. All meshes retain their ordinary PBR material behavior.

To inspect the indirect term in isolation on Windows, use the lighting gallery. Its lightmap view disables scene ambient and direct lighting.

```powershell
build/windows-desktop/Release/webengine_lighting_windows.exe --backend dawn --lightmap build/room-baked.glb
build/windows-desktop/Release/webengine_lighting_windows.exe --backend d3d12 --lightmap build/room-baked.glb
```

Direct diffuse lighting is excluded from the lightmap. Supply the matching real-time lights in the game when the scene also needs that direct illumination. The baked diffuse contribution is static in material space. Additional environment irradiance and live GI can add more diffuse light, so choose their intensities with the bake visible.

## Regression test

Run `blender --background --factory-startup --python-exit-code 1 --python tests/blender_lightmap_bake.py` from the engine repository. It reopens the emitted textures and checks color transfer with the bounce source present and removed, per-instance lightmap UVs, shared source preservation and atomic failure. The integration run and framebuffer comparisons are recorded in [rendering validation](rendering-extensions-validation.md).
