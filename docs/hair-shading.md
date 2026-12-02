# Portable fiber hair shading

`MaterialShader::Hair` selects a dedicated fiber scattering model on browser WebGPU and WebGL2, Windows Dawn/WebGPU and Windows direct D3D12. The material uses the existing mesh, tangent, material-instance and draw-packet contracts; it owns no simulation or groom data. Generic PBR materials keep their previous shading.

## Material contract

```cpp
auto material = std::make_shared<engine::Material>();
material->shader = engine::MaterialShader::Hair;
material->baseColor = {.055f, .035f, .021f}; // Linear RGB fiber reflectance.
material->roughness = .6f;
material->advanced.specular = .35f;
```

Vertex tangent XYZ must follow the fiber from root to tip. The strand tube builder supplies these tangents. A hair card can use the same shader if its tangents follow its painted fibers. Radial tube normals do not orient the highlights. `baseColor`, vertex color and the color texture multiply in linear space; this color determines absorption, with a bounded [0.0001, 0.9999] transmittance input. `roughness` is scalar longitudinal roughness; the effective minimum is 0.18. `advanced.specular` scales dielectric reflectance: 0.5 gives F0=0.0465, corresponding approximately to fiber IOR 1.55. Specular strength in the existing advanced anisotropy texture alpha multiplies that factor. Anisotropy strength/rotation are unnecessary for this model.

Ordinary alpha coverage, sidedness, emissive, directional/point/spot lights, shadow receiving/casting, fog and tone mapping retain their renderer contracts. Hair uses broad global environment illumination; it does not run the PBR local-probe, diffuse-GI, screen-reflection or glass paths. WebGL2 environment illumination requires its existing compact-PBR capability. WGSL/D3D12 retain their existing occlusion-map support. Metallic, roughness maps, clearcoat, sheen, subsurface and transmission parameters do not tune the fiber lobes. Leave unrelated advanced factors neutral; generic UV animation/vertex wind still follow their existing contracts.

The material-delivery JSON recipe `"shader":"hair"` selects this shader. `MaterialInstance::shader` can select it without mutating the shared material. Scene/assets archives write version 43 and retain versions 1-42 compatibility; an older archive cannot introduce the new enum. The existing uniform layouts are unchanged.

## Scattering and filtering

The three shader implementations use the same direct-light equations:

- R is the outer reflection lobe with a positive cuticle shift.
- TT transmits light through the fiber and favors opposite azimuths; its attenuation follows color-derived absorption.
- TRT transmits, internally reflects and exits, with a wider, shifted longitudinal lobe and two absorption traversals.

Longitudinal Gaussian lobes are combined with approximately normalized von-Mises azimuthal distributions. Schlick Fresnel and the TT/TRT attenuation weights divide the per-channel energy budget. A low-frequency inter-fiber fill consumes only residual attenuation budget. Cylindrical incidence uses the light direction relative to the fiber axis rather than a tube-face Lambert term. Positive floors, finite angular denominators and a final per-light response cap bound extreme glints. This is an approximate real-time scattering model, not an exactly energy-conserving path-traced BSDF.

Screen derivatives of the world-space fiber tangent increase longitudinal roughness where the axis varies inside a pixel. This broadens unresolved highlights and reduces specular shimmer. It does not provide analytic geometric coverage or temporal reconstruction: small opaque tubes can still disappear between samples. Use supersampling/MSAA and adequate source or interpolated coverage for geometric aliasing. Alpha-to-coverage is not enabled because these opaque tubes have no analytic per-pixel coverage alpha.

## Boundaries and validation

This implementation is independently written from the public separation of longitudinal/azimuthal hair scattering described by [Marschner et al.](https://graphics.stanford.edu/papers/hair/) and [PBRT's hair scattering chapter](https://www.pbr-book.org/4ed/Reflection_Models/Scattering_from_Hair). It is not Unreal's renderer or a claim of Unreal visual parity. There is no hair visibility buffer, deep-opacity shadow, density-dependent multiple-scattering solve, full fiber environment integral or analytic subpixel strand rasterizer. The inter-fiber fill is a bounded approximation rather than transport between neighboring strands.

Focused regressions cover material recipe selection, worker decode transport, archive 43 round trips, older-version guards, shared material identity and instance overrides in `material_delivery_tests` and `material_delivery_archive_tests`. DXC compiled the changed direct-D3D12 mesh vertex and pixel shaders with `-O3 -WX`. Browser and Windows visual/runtime acceptance is recorded separately in [hair-strands-validation.md](hair-strands-validation.md); shader compilation alone is not visual acceptance.
