# MetaHuman head implementation plan

Status: M1–M6 complete, 2026-11-16. Gavin passed rendered and live Audio2Face
acceptance on browser WebGPU/WebGL2 and Windows Dawn/D3D12.
See [actual validation and remaining fidelity limits](metahuman-validation.md).

| ID | Deliverable | Dependencies | Ownership | Verification |
|---|---|---|---|---|
| M1 | Versioned package contract, pinned standalone DNA/RigLogic, native/Wasm build proof | None | Import/dependency agent and integration owner | Compile the actual dependency on both targets; reject unsupported source data |
| M2 | Immutable DNA head assets and per-instance evaluation through ordinary dynamic mesh resources | M1 | Import/dependency agent | DNA fixtures, controls, coordinate conversion, skinning, malformed input |
| M3 | Hair-card surface bindings and deformation | M1 shared geometry contract | Hair agent | Topology/degenerate/nonfinite rejection; animated roots and normals |
| M4 | Expressions, Audio2Face control adapter, gaze and blink composition | Existing facial stream contract | Performance agent | Mask/priority ownership, silence, interruption, gaze limits and blink tests |
| M5 | Shared head studio with browser and Windows hosts | M2, M3, M4 | Integration owner | Import, speech, expression, gaze and hair behavior on four rendering backends |
| M6 | Regression evidence, feature/architecture contracts and both installed skill copies | M5 | Integration owner | Native and Wasm tests; rendered acceptance; documentation/link checks |

Execution: M1 dependency proof starts first. M3 and M4 can implement independently
against existing immutable Mesh/Vertex and facial channel representations. M2
follows the dependency/API proof; M5 integrates all three; M6 records actual
results and outstanding acceptance separately.

## Boundaries

- Optional MetaHuman library depends on engine_core and private Epic libraries;
  engine_core must not depend on MetaHuman or NVIDIA.
- Preserve existing shared-checkout facial studio and Edrin changes. New studio
  files isolate the integration from concurrent character preparation.
- CPU evaluation can publish complete ordinary MorphPose vertex streams, retaining
  all source skin influences without silently truncating the face to current GPU
  skeleton limits. This needs measured performance, not assumed crowd suitability.
- A package contains DNA, explicit materials/control mappings and optional prepared
  hair-card meshes/bindings. Unreal groom conversion is offline. No strand renderer
  is implied by hair-card support.
- One owner composes facial controls. Speech uses audio source time; idle/gaze use
  caller-supplied presentation time. No renderer or culling path advances state.
- Candidate assets and complete pose batches validate before publication. Scene
  objects use existing handles and destruction/lifetime contracts.

## Acceptance inputs

The user supplied `H:/Games/Metahuman/Content/MetaHumans/Gavin/BP_Gavin.uasset`.
Its source DNA, textures, scalp cards and eyebrow cards were exported/prepared for
actual acceptance. Source Unreal packages were not saved or modified. Synthetic
DNA/geometry fixtures separately verify malformed-input and runtime contracts.
Physical mobile acceptance is separate.
