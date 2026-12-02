# Rendering validation, 2026-11-19

The browser tests used the repository-pinned Emscripten 6.0.11 Release build. The Windows tests used the Release native host on an NVIDIA GeForce RTX 5060 Ti. Results describe desktop validation.

| Check | Browser WebGPU and WebGL2 | Windows Dawn and direct D3D12 |
| --- | --- | --- |
| FXAA, TAA and TAAU | Both passed diagonal-edge, moving-object, camera-change and recovery checks. TAAU reconstructed 480×320 from 322×215. | Each passed eight SDR/HDR comparisons including controls. TAAU reconstructed 800×450 from 536×302. |
| Normal, bump and parallax occlusion mapping | Bump changed 35,442 pixels on WebGPU and 39,294 on WebGL2. Adding POM changed a further 24,355 and 28,067 pixels. | Each renderer recorded a mean absolute difference of 5.71 for bump and 6.64 for POM in the measured tile region, in 8-bit RGB units. |
| Camera effects | Camcorder, dreamscape and a custom inversion program passed framebuffer comparisons. Focus blur changed over 22,000 distant pixels on each backend while preserving the focused panel and a neutral inset. | On both renderers, focus blur changed the distant panel by a mean of 9.98 in 8-bit RGB units. The focused panel remained pixel-identical. |
| Planar PBR and water | 60 framebuffer cases per backend across perspective, orthographic and MSAA modes. | The same 60 cases passed on each renderer. Off-screen objects appeared in vertical mirrors and wet floors, and the clipping control stayed black. |
| Static diffuse GI | The ordinary GLB file picker imported the two-plane corner and a copy with zero emission. In a fixed white-floor region, the lightmap increased mean red by 5.04 on WebGPU and 2.15 on WebGL2, with green changes below 0.22 in 8-bit screenshot units. | The lightmap gallery isolated emission from runtime lights. Both renderers gave mean RGB (18.06, 2.09, 2.09) over the full frame and (0, 0, 0) for the zero-emission control. |
| Automatic exposure | On each renderer, linear-gray cards at 0.02 and 0.8 measured 38 and 178 with manual exposure, then 109 and 109 with automatic exposure in 8-bit output. Disabling metering restored the dark card. The HDR, shadow, resize, MSAA and recovery checks passed. | On the fixed baked scene, enabling metering changed red by a mean of 28.97 and green and blue by 29.34 in 8-bit output on each renderer. |
| Combined effects | Camcorder lens, HDR bloom, metering and TAAU presented readable images from a 451×455 scene at 672×678 on both renderers, without browser GPU errors. | Camcorder lens, metering and TAAU produced 1024×640 framebuffers on both renderers. |

The Blender 3.5.1 regression reopened the lightmaps and measured mean linear RGB (0.328, 0.051, 0.051) on a white receiver with its red bounce wall present, then (0, 0, 0) with the wall removed. It also verified mesh and material sharing, distinct lightmap UV assignments, and preservation of an existing output after an invalid bake.

For focused tests and limits, see [screen AA](rendering-quality.md#screen-anti-aliasing-and-temporal-upscaling), [mirror and water pixels](water-validation.md#pbr-planar-reflections-2026-11-19), [camera effects](camera-lens.md), [bump and POM](material-relief.md), and [the lightmap regression](baked-lightmaps.md#regression-test). Local captures for the lightmap and combined cases are in `build/render-gap-validation/`.

Some early Windows Dawn capture processes timed out before presenting their first frame. The completed native lightmap and combined checks used `WEBENGINE_GPU_TIMING=0`. A separate Dawn TAAU capture passed with default timing. These image comparisons do not establish frame-time savings or physical Android/iOS acceptance.
