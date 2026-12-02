# Gavin portrait material validation — 2026-11-16

Delivered improved hair-card shading, source-derived skin detail and iris colors,
and a shared portrait lighting setup. The first material trial was too glossy;
the final revision increases skin/hair roughness and reduces reflection/rim
intensity. This is portable PBR approximation, not Unreal shader parity.

## Portrait revision asset

`H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/prepared/Gavin.wemh`
133,046,873 bytes; SHA256
`58bbf8d66490d1fbfd6fd51e79ded5248e652b2765dffe5307bb8dce74605148`.
The same package is staged in the browser site's assets/metahuman directory.
The previous package and inputs remain in `prepared-before-materials`.
Source Unreal packages were only read; the commandlet exported the skin micro
normal and iris palette into staging. Scalp and eyebrow positions, normals,
indices and UV arrays compare exactly equal before/after; bindings are retained.

Skin uses a 4K source normal plus the source tiled micro normal, source cavity,
regional roughness with a calibrated portable remap, and source specular strength.
Eyes use source-palette iris colors, sclera normal and a clearcoat corneal lobe.
Hair uses source Layout2 coverage/depth/seed for coverage, relief and color
variation. Final scalp/brow cutoffs are .12/.055; roughness .53/.612. The 256 MiB
decoded package texture limit remains unchanged. Teeth and lashes use smaller
maps to retain the portrait detail within that budget.

## Checks actually run

- MSVC Release and repository Emscripten 6.0.11 builds passed.
- Updated `metahuman_package_tests` passed native and Node/Wasm: new factors,
  out-of-range rejection, missing cavity texture, existing head/hair contracts.
- Four offline card-preparation tests passed.
- Browser WebGPU and WebGL2 rendered smoke passed import, visible smile/blink/gaze,
  idle blink, failed-import preservation and safe package autoload. Both report
  effective MSAA4x and anisotropy8. Evidence:
  `build/evidence/metahuman/materials-final-{webgpu,webgl2}/`.
- Windows Dawn and D3D12 rendered smoke passed expression, gaze, hair deformation,
  malformed import preservation, bundled speech playback, pause and cancellation.
  Evidence: `build/evidence/metahuman/materials-final-{dawn,d3d12}/`.
- `materials-before-matched/` renders the original package with the same updated
  camera and lights. `materials-v2-d3d12/` records the rejected glossy trial;
  `materials-v3-d3d12/` is the final D3D12 capture copied to the final directory.
- Inspected final neutral captures from all four backends. Skin no longer has
  the glossy trial's broad white highlights; eyes retain small catchlights.
  Browser WebGL2's compact PBR path shows smoother skin detail than the other
  three backends. Masked cards still show edge/coverage aliasing at close range.

Live NVIDIA inference was validated in the preceding import/default-audio work,
not rerun for this material-only rendering update. Physical mobile, sustained FPS,
crowd scaling and side-by-side Unreal-render parity are not established. No
strand renderer, screen-space skin scattering, refractive iris shader, animated
wrinkle maps or hair physics were added. The eye-occlusion/saliva shells remain
disabled. Native requests MSAA4x through the existing quality policy; these native
reports do not independently record the effective sample count.

Architecture, feature documentation and both required engine-skill copies were
updated; the supporting references are hash-identical. Existing unrelated work
was preserved and no commit was made.

## Reference contracts

Source material parameters and installed UE5.8 `GroomAssetCards.cpp` supplied the
asset-specific values and Layout2 channel definitions. Epic's
[MetaHuman material documentation](https://dev.epicgames.com/documentation/metahuman/materials-and-textures)
and [human skin guide](https://dev.epicgames.com/documentation/unreal-engine/creating-human-skin-in-unreal-engine)
provide context for separate skin detail, regional roughness and eye materials;
the implementation above remains explicitly approximate.

## Mouth highlight fix — 2026-11-16

The teeth mesh also carries the gums, tongue and inner-mouth surfaces. Its
previous material omitted the exported mouth-occlusion mask and applied a glossy
PBR lobe across the atlas. Hiding just that mesh removed the bright patch in a
matched D3D12 capture. Gavin preparation now bakes `T_Teeth_mouthOcc.png` into
the teeth atlas in linear light and uses roughness 0.47 and specular 0.18. The
bake shades direct illumination because the PBR AO slot affects indirect light.

The Windows package at `H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/prepared/Gavin.wemh`
and the browser site's `assets/metahuman/Gavin.wemh` now contain the same
133,020,344-byte package. SHA256 is
`bc01ef53e27e0b67d7377e47c2d9236614bf865a28959a355e9d459096392afe`.
Package comparison found changes only to the teeth color atlas and its two
material factors. The previous package is retained in `mouth-fix-validation`
on H:. The studio uses the existing renderer builds and package format.

- Chrome WebGPU and WebGL2 rendered neutral, front and angled held-jaw captures.
  The held-jaw check covered playback, paused capture and neutral reset.
  `scripts/metahuman-smoke.cjs` also passed both backends using the staged
  package, including import, autoload and malformed-package handling.
- Windows D3D12 and Dawn passed the studio smoke with the same held-jaw clip.
  Both rendered at 4x MSAA and passed facial deformation, failed import
  preservation, playback and pause checks.
- The 95th-percentile display luminance of the bright patch fell 31–35% across
  the four backends in the matched `JawOpen=0.72` captures. Evidence is under
  `build/evidence/metahuman/mouth-fix/`, including `mouth-comparison.png`,
  `mouth-d3d12-isolation.png` and `highlight-luma.json`.
- Ten offline MetaHuman preparation tests and the native and Node/Wasm
  package tests passed. The installed engine-skill and its CatGame copy include
  the package rebuild and visual check procedure.
