# Gavin strand upgrade acceptance — 2026-11-16

This records the integrated default-head, adaptive groom, fiber shading and
physics change. The earlier [strand acceptance](hair-strands-validation.md)
describes the first implementation, not this run.

## Asset and delivered behavior

Both configured builds stage `GavinStrands.wemh` from
`H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/prepared-strands-v2/`.
The package is 124,187,835 bytes; SHA-256:
`8e8d654e85347ba039fa3f421cb45cc5d3e8f14ca1a25515760d1f3f475175cf`.
The proprietary asset stays outside source control. Reproduce staging with
`WEBENGINE_METAHUMAN_DEFAULT_HEAD`, as documented in [MetaHuman](metahuman.md).

The default has 30,000 scalp curves, 3,001 brow curves and 321 lash curves:
33,322 strands, 197,370 retained source points and 658,754 generated vertices,
with zero cards. Adaptive samples preserve source endpoints, widths and groom
flow while using fewer vertices than uniform dense sampling. Scalp radius scale
is 1.6. The old package remains available for comparison.

Both hosts autoload this package without a file choice or explicit head argument.
Explicit overrides remain available. Both use the same bundled `welcome.wav` as
Audio2Face Studio. Scalp physics is enabled with a fitted capsule, pinned roots,
fixed steps, length constraints, damping and mild wind; brows/lashes remain
surface-bound. Wind and physics controls are exposed in both hosts.

All three parts use the portable Hair shader's reflection/transmission lobes.
The studios request 2x rendering resolution and 4x MSAA, with existing device
limits/fallbacks; tangent-derivative filtering broadens unresolved highlights.

## Executed checks

Evidence is under `build/evidence/hair-v2/` (a junction to H: scratch storage).

| Target | Default head and rendered checks | Real NVIDIA inference |
|---|---|---|
| Browser WebGPU | Passed | Passed |
| Browser WebGL2 | Passed | Passed |
| Windows direct D3D12 | Passed | Passed |
| Windows Dawn | Passed | Passed |

Browser `hair-strands-smoke.cjs` verifies the served package's exact hash,
front/side/back visibility, facial expression attachment, blink/gaze, wind,
pause, continued simulation while hidden/orbiting, bundled playback and failed
replacement preservation. The live inference script sends the bundled WAV to
`http://127.0.0.1:8767/infer`, checks HTTP 200 and positive NVIDIA jaw controls,
then waits for the end event and complete playback returning Ready. Both browser
streams reached 9.666625 seconds of audio and completed without page errors.

Native acceptance uses `--inference-smoke`, no `--head`, `--wav` or `--clip`,
and the same bridge at port 8767. Direct D3D12 passed with 33,322 strands,
zero cards, effective 4x MSAA, 120 physics steps and 0.910 mm wind displacement.
Its visible/hidden difference checks found 83,181 front, 148,327 side and 192,598
back pixels. Expressions, blink, gaze, speech, cancellation and a subsequent
complete inference stream passed. Native raw captures are supersampled, so raw
pixel counts are not comparable directly with the older 1x captures.

Windows Dawn passed the same checks, with 83,178 front, 148,328 side and 192,507
back difference pixels, effective 4x MSAA and the same strand/physics counts.
Its first launch exposed a stale generated shader from a configure-time race.
Explicit regeneration and rebuilding fixed the embedded source; final stderr
was empty and the full inference smoke passed. The final normal executable is
`build/windows-desktop/Release/webengine_metahuman_windows.exe`. D3D12 evidence
used the separately named `webengine_metahuman_v2_windows.exe` built from the
same host and direct-D3D12 sources before the Dawn header regeneration.

Focused native and pinned Emscripten 6.0.11 tests passed for strand geometry,
strand dynamics and MetaHuman package integration. Material-delivery tests passed
44 checks and material archive tests passed 17 checks on each target. Native
scene archive tests passed 90 checks and 300 structural mutations; that suite
was not rerun in Wasm. Adaptive preparation passed five tests and the existing
strand preparation suite passed six tests. Build/test logs are in the evidence
directory. Both installed engine-skill copies and affected references were
updated and their links/content checked.

## Visual result and practical limits

Multi-angle browser, Dawn and D3D12 captures show smoother scalp fibers and brows than
the earlier speckled result. Hair follows its source direction; skin retains the
matte appearance. The cropped sides/back still expose some scalp. Geometric
aliasing is reduced, not eliminated: opaque fine tubes do not provide analytic
subpixel coverage or temporal reconstruction.

Physics response is subtle (about 0.9 mm at the tested wind setting). The current
dense CPU solver and mesh regeneration cost approximately 49–68 ms per active
studio update in browser/D3D12 runs (a Dawn inference sample reached 78 ms), with bounded catch-up time dropping recorded in the
browser. These are diagnostic samples, not an isolated benchmark or a 60 FPS
claim. Guide-driven interpolation/GPU simulation would be further optimization.
Collision uses sampled spheres/capsules, not continuous mesh or inter-strand
collision. No physical mobile or sustained crowd performance acceptance was run.

The implemented fiber shader is a portable approximation, not Unreal's complete
groom renderer. It does not implement Unreal hair visibility buffers, deep
opacity shadows or density-dependent multiple scattering. See
[hair shading](hair-shading.md) and [hair dynamics](hair-dynamics.md) for exact
contracts. These broader capabilities and complete aliasing elimination remain
outside the delivered implementation.
