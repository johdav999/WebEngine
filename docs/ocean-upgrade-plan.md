# Spectral ocean upgrade

Scope: optional spectral ocean waves based on Wicked Engine, with Dagor-inspired
wavelength cascades, retained foam and local wake propagation. Shared portable
C++ produces the same ocean fields for browser WebGPU/WebGL2 and Windows
Dawn/direct D3D12. Existing Gerstner water remains the default.

| Milestone | Deliverable / ownership | Prerequisites | Acceptance |
| --- | --- | --- | --- |
| M1 | Public contracts, source provenance and licences | None | Source commits and reused algorithms recorded; bounded caller-owned runtime |
| M2 | Portable FFT, disjoint cascades, foam and wake fields | M1 | Native and Wasm numerical, lifetime and rejection tests |
| M3 | Generated surface normals and linear foam rendering | M1 | WGSL, GLSL ES and HLSL; archive defaults and round trips |
| M4 | Browser and native ocean demonstrations | M2, M3 | Controls affect real fields; pause, reset, wakes, foam and cascades visible |
| M5 | Integrated validation and documentation | M4 | Both browser renderers and both Windows renderers; skill copies synchronized |

M2 and M3 run concurrently with disjoint source ownership. M1 provenance work
continues independently while the shared contract is fixed. M4 integrates their
outputs, followed by M5 checks against the integrated checkout.

The first implementation uses a bounded CPU FFT and ordinary immutable mesh and
texture snapshots. This deliberately includes WebGL2 without requiring compute
shaders or float framebuffer extensions. GPU acceleration is not part of this
delivery. Presentation quality does not advance simulation or change its fields.
Applications own update scheduling, contact detection, coordinate transforms and
any physics coupling; rendering consumes prepared snapshots.

The checkout began with unrelated anisotropic material filtering changes in
renderer sources, render quality documentation and architecture.md. Preserve
those edits. Actual outcomes and evidence belong in ocean-validation.md; this
plan is not evidence of completed functionality.

## Outcome

M1–M5 completed on 2026-11-15. Shared CPU FFT, cascades, persistent foam and
propagating local wakes are integrated into all four render paths and the two
host demonstrations. Native and Wasm core suites, ten native regressions, all
four rendered ocean matrices and both ordinary browser-water regressions passed.
Architecture and both required engine-skill copies were updated. See
[executed evidence and limits](ocean-validation.md); native control acceptance
was API-driven, and physical mobile performance remains unqualified.
