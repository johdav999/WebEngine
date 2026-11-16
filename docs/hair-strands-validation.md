# Strand hair validation

For the subsequent default Gavin, adaptive coverage, physics and fiber shading
upgrade, see [the upgrade acceptance record](hair-strands-upgrade-validation.md).
The results below are retained as the first implementation's evidence.

Status: M1–M5 passed on 2026-11-16 with the functional and visual limits below.
This document does not reuse prior hair-card evidence as strand proof.

## Acceptance inputs

The acceptance asset is Gavin from the user-selected Unreal project
`H:/Games/Metahuman/Metahuman.uproject`. The isolated UE5.8 exporter plugin built
and exported authentic scalp, eyebrow and eyelash render curves. Before/after
SHA-256 checks verified the original groom `.uasset` files were unchanged.
Prepared provenance identifies source assets/hashes, curve/point counts, units,
width interpretation, selection, bounds and root distances. Synthetic fixtures
are used only for core contracts.

| Groom | Source curves / points | Prepared curves | Maximum root distance |
|---|---:|---:|---:|
| Hair_S_Messy | 64,445 / 1,179,580 | 16,000 | 6.476 mm |
| Eyebrows_M_FlatThick | 3,001 / 30,010 | 3,001 | 1.263 mm |
| Eyelashes_S_Sparse | 321 / 3,852 | 321 | 0.389 mm |

Simulation guides are excluded. Coordinates convert with `(x,z,-y)*.01` and
source diameter centimetres convert to radius metres with `*.005`. Gavin uses
zero translation. Reports are in
`H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/strands/prepared/*.strands.json`.

## Required evidence

| Boundary | Check | Current result |
|---|---|---|
| Portable asset | Malformed curve ranges, nonfinite points/radii, allocation budgets, deterministic selection | Passed native and Wasm, including 200k-curve Wasm32 selection regression |
| Geometry | Stable frames, taper, tangent direction, finite normals and triangle topology | Passed native and Wasm |
| Attachment | Root-frame deformation, exact head topology, instance isolation and failed-publication preservation | Passed native and Wasm |
| Offline import | Actual Unreal groom extraction, source widths/coordinates, bounded conversion, reproducibility | Plugin built; all three actual exports; six Python strand tests passed |
| Native / Wasm | Focused contract runners built and executed separately | Fresh hair_strands_tests and metahuman_package_tests passed on both; local Emscripten 6.0.11 |
| Browser WebGPU | Actual Gavin strands, no cards, visible contribution, expression/gaze and default audio | Passed; final package, effective MSAA 4x |
| Browser WebGL2 | Same checks on the requested actual backend | Passed; final package, compact PBR enabled, effective MSAA 4x |
| Windows Dawn | Actual Gavin strands, root motion, rendered appearance and speech | Passed final package; effective MSAA 4x |
| Windows D3D12 | Same checks using direct D3D12 | Passed final package; effective MSAA 4x |

`scripts/hair-strands-smoke.cjs` requires `HEAD_PACKAGE`; it never substitutes a
synthetic fixture. Expected diagnostics are `strandParts`, `strandCount`,
`strandVertices`, `strandChecksum` and `cardParts`. The real-groom acceptance
package must report zero card parts. The presentation-only `hair-visible` checkbox
and `view-angle` orbit control enable direct visible-pixel comparisons from the
front, side and back without changing strand simulation/binding state.

The script also records actual renderer quality and captures neutral, smile,
blink, gaze and speech frames. Failed package replacement must preserve the active
groom. Per-frame diagnostic evaluation time is not sustained FPS or crowd proof.

## Browser run: 2026-11-16

Both backend runs used
`H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/prepared-strands/GavinStrands.wemh`,
125,367,793 bytes, SHA-256
`b7699725691ed32e3b4704bd29e463a312c13ff48e77a93a719ef0fa8b5d748e`.
Both imported three strand parts, 19,322 curves and 641,977 generated strand
vertices, with zero card parts. Total head geometry was 676,602 vertices.
The smoke script records package hash and size so screenshots can be associated
with the tested asset.

Chrome ran each requested backend serially against `http://127.0.0.1:8137`, using
the final Wasm build and a 1280 x 900 viewport (940 x 900 render canvas). Reports
and neutral/front/side/back/expression/speech screenshots are under
`build/evidence/hair-strands/webgpu/` and `build/evidence/hair-strands/webgl2/`.
Both reports have `passed: true` and no page errors.

| Measured check | WebGPU | WebGL2 |
|---|---:|---:|
| Front visible-minus-hidden hair pixels | 16,919 | 17,056 |
| Side visible-minus-hidden hair pixels | 36,643 | 36,681 |
| Back visible-minus-hidden hair pixels | 47,445 | 47,278 |
| Smile strand checksum change | 0.150268 | 0.150268 |
| Smile changed pixels | 10,012 | 9,383 |
| Blink changed pixels | 4,340 | 4,260 |
| Gaze changed pixels | 3,856 | 3,734 |
| Active speech CPU pose evaluation sample | 11.7 ms | 10.6 ms |

Camera movement and hair visibility preserved strand checksums. Bundled speech
played with no WAV selection, paused without advancing source time, resumed and
stopped. A malformed replacement preserved the imported head and strand counts.
The speech evaluation samples were captured around 0.40 and 0.43 seconds of
playback on a shared machine while native validation was also underway. They are
single CPU pose samples, excluding full GPU frame cost; they do not establish
sustained performance. Idle samples use the unchanged-control pose cache.

All six final front/side/back images were visually inspected. The imported
hairstyle silhouette and authored fiber direction are visible, and the roots
remain on the head. Sparse selected fibers leave visible scalp on the sides and
back; eyebrows and fine edges remain grainy at this portrait distance. This is
functional strand acceptance, not a claim of matching Unreal groom quality.

An earlier 854,164-strand-vertex package passed both browsers but exceeded the
unchanged Windows D3D12 per-frame upload budget. The final package limits scalp
sampling to 12 points per curve while retaining the selected curve count. Both
browser runs above were repeated after that package change; they supersede the
earlier browser evidence.

## Windows and build runs: 2026-11-16

Both Windows backends used the same final package hash above and reported
19,322 strands, 641,977 strand vertices, three strand parts and zero card parts.
Both passed front/side/back visible-hidden comparisons, unchanged pose during
visibility changes, positive strand-only expression motion, blink/gaze, bundled
speech playback/pause/cancellation and failed-import preservation. Reports and
PPM/PNG captures are in `build/evidence/hair-strands/{dawn,d3d12}/`.
Native front/side/back captures were visually reviewed with the same sparse
coverage and subpixel aliasing caveats as the browser.

| Check | Dawn | Direct D3D12 |
|---|---:|---:|
| Front visible-minus-hidden hair pixels | 15,043 | 15,043 |
| Side visible-minus-hidden hair pixels | 27,007 | 27,007 |
| Back visible-minus-hidden hair pixels | 42,548 | 42,548 |
| Expression strand displacement sum (squared metres) | 0.0121811 | 0.0121811 |
| Expression changed pixels | 9,585 | 9,643 |

The normal Windows executable was held open by another existing validation
process. It was left running; the same target was linked with the temporary
`TargetName=webengine_metahuman_strands_windows` and `BuildProjectReferences=false`
after its dependencies were built. This is the tested binary under
`build/windows-desktop/Release/`. No product target rename is required.

Build logs: `build/evidence/metahuman/strands-native-final-build.log` and
`strands-wasm-final-build.log`. Both fresh native test executables and Node/Wasm
test runners exited successfully. Four existing card preparation tests also
passed. Installed and CatGame engine-skill references match the repository
guidance; link/content checks and `git diff --check` passed.

No new live NVIDIA inference run was performed for this strand change; the
existing Audio2Face transport is unchanged and matching bundled audio/curves were
tested with the imported strands. Physical mobile devices, sustained FPS,
multiple animated characters, hair dynamics and full Unreal lighting fidelity
remain unverified or outside this implementation.

## Renderer audit

The existing portable PBR paths support tangent-oriented anisotropic direct
highlights. Strand geometry must supply tangents along the curve; the card
material's previous quarter-turn anisotropy rotation is not automatically
appropriate for tube strands. Both browser backends and Windows D3D12 support
capability-gated MSAA4x. Direct D3D12 renderer diagnostics expose the effective
sample count; the previous MetaHuman native smoke did not record it.

MSAA can improve geometry edge coverage, but it does not establish strand-specific
antialiasing, temporal stability, physically accurate fiber scattering, deep
opacity shadows, or pixel equivalence to Unreal's groom renderer. Desktop browser
acceptance does not establish physical mobile performance. These limits must stay
explicit in the final implementation handoff.
