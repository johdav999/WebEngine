# Bump and parallax occlusion mapping

Assign a tangent-space normal map to `Material::normalTexture` for ordinary PBR meshes on browser WebGPU, WebGL2 (basic or compact), Windows Dawn and direct D3D12. Supply valid mesh UVs and tangents. A flat tangent normal is RGB (128,128,255). Linear normal strengths use `normalScale`.

For a grayscale bump source, convert its linear red channel once during asset preparation.

```cpp
auto bump = engine::Texture::loadMemory(imageBytes, "Brick height");
auto brick = std::make_shared<engine::Material>();
brick->normalTexture = engine::Texture::normalHeightFromBump(*bump, .035f);
brick->advanced.parallaxDepth = .04f;
brick->validate();
mesh.setMaterial(0, engine::MaterialInstance{brick});
```

The conversion samples neighboring heights using the source repeat or clamp mode and builds a normal from the gradient in texture coordinates. Its strength is a height in UV-tile units between 0 and 1. The resulting immutable texture keeps the original height in alpha. You can also author packed RGB normals and height alpha externally. White alpha is the outermost surface and black is the deepest recess.

`parallaxDepth` ranges from 0 to 0.2 UV tiles and defaults to zero. A nonzero depth on an opaque, non-layered PBR surface enables an 8–32 layer view-ray intersection with linear refinement. The shader samples color, normal, roughness and other surface details at the intersection. Positive depth with no bound normal map leaves the surface flat. Mesh silhouettes, depth buffers, shadows, collision and terrain geometry retain their original shapes. Very oblique rays have a bounded offset, and UV seams retain the source texture's repeat or clamp policy. The fragment work scales with the number of shaded relief pixels.

Material delivery manifests accept `parameters.parallaxDepth` alongside a conventional packed normal-height texture. Set a slot's `MaterialInstance::advanced` to replace its advanced properties. Scene and asset archive v44 persist the packed pixels and depth. Materials loaded from earlier archives use depth zero.

The lighting gallery includes three fixed-camera modes. Use `--material-delivery flat`, `bump` or `parallax` with `--backend dawn` or `d3d12`. The browser material delivery pixel runner compares these same views on forced WebGPU and WebGL2. Build `web_assets` and `webengine_lighting_windows`, then run `tools/verify_browser_material_delivery.py --url <local-playground>` and `tools/verify_windows_material_delivery.py <lighting-exe> <evidence-dir>`. Run native CTests `material` and `material_delivery_archive` for packing, validation and compatibility.

In the November 19 desktop runs, enabling bump changed 35,442 pixels on browser WebGPU and 39,294 on WebGL2. Enabling parallax changed a further 24,355 and 28,067 pixels in the corresponding comparisons. On Windows Dawn and D3D12, the fixed tile region had a mean absolute RGB difference of 5.71 for bump and 6.64 for the additional parallax step, measured on the 8-bit output. [Rendering validation](rendering-extensions-validation.md)
