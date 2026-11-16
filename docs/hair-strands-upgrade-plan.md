# Gavin strand upgrade milestones

Scope: make Gavin's strand head the studio default, improve sparse coverage and
fine-strand aliasing, add genuine strand dynamics and fiber-specific shading,
then verify real Audio2Face inference in browser and Windows. Preserve matte skin
and independent facial expression/gaze controls.

| ID | Deliverable | Dependencies | Owner | Acceptance |
|---|---|---|---|---|
| H1 | Default strand asset staging and automatic loading on both hosts | Existing prepared importer | Integration owner | No file/query selection needed; explicit overrides retained |
| H2 | Bounded fixed-step strand dynamics, pinned roots, constraints and collision | Existing geometry/bindings | Dynamics agent | Native/Wasm force, root, collision, pause, rejection and isolation tests |
| H3 | Fiber reflection/transmission shading and stable roughness filtering on all renderers | Existing material ABI | Shading agent | Material/serialization tests; actual four-backend shader compilation and visual review |
| H4 | Denser source curves with curvature-aware samples and tuned coverage | Authentic groom exports | Groom agent | Source/provenance checks, bounded final vertices; multi-angle visual comparison |
| H5 | Combined physics/shading/default head and live Audio2Face acceptance | H1–H4 | Integration owner | Browser WebGPU/WebGL2, Windows Dawn/D3D12; default-head live inference; docs and both skills |

H2–H4 run concurrently with disjoint ownership; H1 is integration-owner work.
H5 follows all handoffs. Simulation uses caller time, not renderer/culling/LOD.
Shader work implements a portable fiber model; Unreal's complete visibility,
deep-shadow and temporal groom architecture is not implied by that model.

Status: H1–H5 implemented and acceptance passed on all four backends. Real NVIDIA
inference completed with the default strand package on browser WebGPU/WebGL2 and
Windows Dawn/D3D12. Native/Wasm contract tests and both installed skill updates
are complete. See [the validation record](hair-strands-upgrade-validation.md)
for exact assets, evidence and remaining fidelity/performance limits; this is
not a claim of full Unreal groom rendering parity or elimination of all aliasing.
