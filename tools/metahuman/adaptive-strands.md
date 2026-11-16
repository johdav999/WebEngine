# Adaptive source-groom preparation

`prepare_adaptive_strands.py` keeps more original source fibers by spending fewer
points on nearly straight portions. It accepts the existing read-only Unreal
export (`WEUG0001`) and neutral DNA surface JSON, and writes the same portable
`.strands`, `.strandbind` and provenance `.strands.json` files. It never generates
fibers from cards or changes the source groom.

The deterministic Ramer-Douglas-Peucker simplifier keeps original source points,
including both endpoints. A segment is split when an intermediate source point
exceeds the centerline or interpolated-radius error bound, or when its original
arc length exceeds the segment cap. Coincident consecutive points are removed
first. An original source edge longer than the requested cap rejects, rather
than silently claiming a bound that cannot be met while retaining source points.

Preparation checks the complete triangle-tube vertex count before root projection
and output publication. `max-vertices` is an offline part budget; the assembled
head still has to fit the renderer's aggregate upload budget. Use a runtime
`maxPointsPerStrand` at least as large as the prepared maximum to avoid a second
uniform resampling step which would discard the curvature-based allocation.

```powershell
python tools/metahuman/prepare_adaptive_strands.py `
  H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/strands/scalp.uegroom `
  build/evidence/metahuman/gavin-surfaces/0_head_lod0_mesh.surface.json `
  H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/strands/adaptive/scalp `
  --max-curves 30000 --position-error .0005 --radius-error .00001 `
  --max-segment .015 --max-vertices 615000
```

Use `--position-error .0001 --radius-error .000005 --max-segment .006` and the
complete source counts for eyebrows and eyelashes. Convert positions with
`(x,z,-y)*.01` and diameter centimetres to radius metres with `*.005`, matching
Gavin's existing source convention. This specialized preparer has no transform
override; use the general `prepare_strands.py` when another character needs a
different frame.

`prepare_gavin_strands.py` detects adaptive provenance and uses 30,000 scalp
fibers, radius scale 1.6 and runtime point cap 32. Brows/lashes use their complete
counts and radius scale 1. Brows use a softer brown to reduce high-contrast fine
coverage. Hair entries select `shading: "hair"`; the scalp enables bounded runtime
dynamics with an authored collision capsule while brows/lashes remain attached
without dynamics. The capsule is a coarse head proxy and requires visual review.
Legacy non-adaptive scalp input retains the prior 16,000/12-point
budget and radius scale 2.5. Existing card and earlier strand packages can stay
in separate folders for comparison.

Measured Gavin adaptive output (2026-11-16):

| Part | Curves | Points | Triangle-tube vertices | Largest centerline error |
|---|---:|---:|---:|---:|
| Scalp | 30,000 | 178,415 | 595,245 | 0.500 mm |
| Eyebrows | 3,001 | 17,573 | 58,721 | 0.100 mm |
| Eyelashes | 321 | 1,382 | 4,788 | 0.100 mm |
| Total | 33,322 | 197,370 | 658,754 | — |

The maximum scalp root projection distance is 6.459 mm; brow/lash maxima remain
1.263/0.389 mm. These are preparation measurements, not proof of rendered visual
equivalence or elimination of aliasing. `tests/test_metahuman_adaptive_strands.py`
covers endpoint/width preservation, bend/radius extrema, segment caps,
determinism, invalid inputs and preserving prior output on a budget failure.
