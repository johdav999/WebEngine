# Strand hair implementation milestones

Scope: real source groom curves, portable strand rendering, surface attachment,
MetaHuman packaging and browser/Windows studio acceptance. Existing matte skin,
eyes and facial animation remain the baseline. No source Unreal package saves.

| ID | Deliverable | Prerequisites | Owner | Verification |
|---|---|---|---|---|
| M1 | Immutable bounded curve/radius format, deterministic density, tapered strand mesh and root attachment | Existing mesh/material contracts | Strand runtime agent | Native/Wasm malformed data, geometry, attachment and isolation tests |
| M2 | Actual MetaHuman groom extraction and offline curve/binding preparation | Source UE5.8 project and M1 format agreement | Groom import agent | Actual Gavin source counts, units, widths, provenance and offline tests |
| M3 | Optional Hair library, MetaHuman package entries and atomic complete-frame integration | M1 + M2 contracts | Integration owner | Package failure preservation and old-card compatibility |
| M4 | Both studios display Gavin strands, density diagnostics and visibility inspection | M3 + actual source exports | Integration owner | Source strands visible and attached while speaking/expressing/gazing |
| M5 | Cross-platform acceptance and current documentation/skills | M4 | Validation agent + integration owner | WebGPU, WebGL2, Windows Dawn/D3D12 separately |

Execution: M1 and M2 run concurrently after agreeing WEHS0001/WESB0001. M5 can
prepare independent acceptance scripts during those milestones. M3 integrates
their handoffs; M4 prepares the actual character; M5 records final results.

Architecture: optional generic `engine_hair` / `WebEngine::Hair` above engine_core,
with no Epic/NVIDIA dependency. Individual curves become tapered, tangent-aligned
strand geometry through ordinary Mesh/MorphPose resources. View-independent
geometry avoids camera-specific simulation state. The MetaHuman adapter owns
curve-to-DNA surface bindings and publishes the full head/hair frame atomically.
Density is a deterministic asset preparation policy, not a simulation clock.
Hair physics and Unreal's complete strand lighting model are separate extensions.

Status: M1–M5 completed on 2026-11-16. Native and Wasm contract tests pass;
actual Gavin source extraction and all four renderer checks pass. See
[validation](hair-strands-validation.md) for the final package hash, evidence,
sampling adjustment for the D3D12 upload budget, and remaining visual limits.

Delivered Gavin package: 16,000 scalp, 3,001 eyebrow and 321 eyelash curves,
641,977 generated strand vertices, zero card parts. Scalp curves use at most
12 samples; brows/lashes use at most 16. Original Unreal groom assets remain
unchanged. Both installed and CatGame engine-skill copies include the new API,
importer, limits and usage guidance. No hair physics, dedicated strand shading,
Unreal visual parity or sustained mobile/crowd performance is claimed.
