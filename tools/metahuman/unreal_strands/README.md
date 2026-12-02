# Authentic MetaHuman strand extraction

This optional Unreal Editor plugin reads `UGroomAsset::GetHairDescription()`.
It exports original render curves, excluding simulation guides. It does not
reconstruct strands from cards. Only the offline extractor requires Unreal;
the prepared binary assets work with WebEngine's browser and Windows runtimes.

The implementation was compiled and exercised against installed Unreal 5.8 on
Windows. Other Unreal versions require rebuilding and checking the editor API.
Install the C++ toolchain required by that Unreal installation. Python preparation
requires NumPy and Pillow (the existing card preparation module owns the shared
surface BVH). The source groom must retain its editor hair description; cooked
runtime-only assets are not supported.

Run from the WebEngine repository:

```powershell
python tools/metahuman/export_strands_unreal.py `
  --engine H:/Unreal/UE_5.8 `
  --project H:/Games/Metahuman/Metahuman.uproject `
  --staging H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/strands `
  --build-plugin `
  --asset scalp=/Game/MetaHumans/Gavin/MaleHair/Hair/Hair_S_Messy `
  --asset eyebrows=/Game/MetaHumans/Gavin/MaleHair/Hair/Eyebrows_M_FlatThick `
  --asset eyelashes=/Game/MetaHumans/Gavin/MaleHair/Hair/Eyelashes_S_Sparse
```

Omit `--build-plugin` after the plugin has been built. Use staging outside the
source project, preferably on a drive with ample build space. The wrapper makes
an isolated host project and builds the plugin under staging. It mounts the
original Content directory for loading and never saves source packages. Each
groom's `.uasset` SHA256 is verified unchanged after export and recorded alongside
the source package path, guide count and width-attribute availability.

Prepare each part against the **same selected head topology** used by the
MetaHuman package. For example:

```powershell
python tools/metahuman/prepare_strands.py `
  H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/strands/scalp.uegroom `
  build/evidence/metahuman/gavin-surfaces/0_head_lod0_mesh.surface.json `
  H:/Codex-Scratch/WebEngine-MetaHuman/Gavin/strands/prepared/scalp `
  --max-curves 16000 --max-points 32
python tests/test_metahuman_prepare_strands.py
```

The positional output is a prefix; files are `.strands`, `.strandbind` and
`.strands.json`. The default transform is `(x,z,-y)*0.01`, from Unreal local
centimetres to DNA right/up/back metres. Gavin needs no translation. Other assets
may need explicit `--matrix` (nine row-major orthonormal values) and `--offset`
(metres). Root-distance validation rejects mismatched frames above 6 cm by
default; do not increase this threshold to hide an incorrect transform.

Unreal groom widths are **diameters in centimetres**. Vertex width overrides
strand width, which overrides groom width; the fallback is 0.01 cm, matching
Unreal's groom builder. Preparation multiplies width by 0.005 to obtain **radius
in metres**, then applies optional `--radius-scale`. It does not normalize the
widths. Source rendering-group HairWidth/RootScale/TipScale or component overrides
are not baked; tune the explicit runtime radiusScale if needed.

Density reduction selects deterministic, evenly spaced source-order strata.
Curves exceeding the point budget use arc-length resampling with endpoint
retention. Consecutive coincident points are removed; degenerate and wholly
zero-width curves are skipped and counted. Source and exported counts, groups,
hashes, coordinate mapping, radii, bounds and root-distance percentiles are
recorded in provenance. This is deterministic source thinning, not interpolation
or synthesis of missing hairs. Binding uses the existing exact triangle BVH once
per root and writes a binding for every exported curve.

Binary formats are little-endian:

| File | Header | Curve/root records | Point records |
| --- | --- | --- | --- |
| `.uegroom` | `WEUG0001`, u32 curve count, u32 point count | u32 first/count, f32 rootUV[2], u32 seed, i32 group | f32 xyz + diameter, centimetres |
| `.strands` | `WEHS0001`, u32 curve count, u32 point count | u32 first/count, f32 rootUV[2], u32 seed | f32 xyz + radius, metres |
| `.strandbind` | `WESB0001`, u32 root count | u32 triangle + f32 barycentric[3] | none |

All curves precede all points. Curve ranges cover the complete point array in
order. Preparation rejects malformed, nonfinite and over-budget input before
publishing output files; each file replacement is atomic. Source limits are
262,144 curves, 8,388,608 points, 4,096 points per curve and 256 MiB. Root bindings
support animation attachment; this importer does not implement strand physics,
groom collision, skin-cache deformation along curves or Unreal groom shading.

Verified Gavin source counts: scalp 64,445 curves / 1,179,580 points, eyebrows
3,001 / 30,010, eyelashes 321 / 3,852. The 16,000-curve scalp preparation has
268,773 points; its root distances are median 0.738 mm, p95 2.346 mm, max 6.476 mm.
Eyebrow maximum is 1.263 mm; eyelash maximum is 0.389 mm. These are importer
checks, not a claim of rendered visual equivalence to Unreal.

## Denser adaptive Gavin preparation

For the later default strand package, use
[`prepare_adaptive_strands.py`](../prepare_adaptive_strands.py) after this same
read-only exporter. It retains source points/endpoints and bounds centerline,
radius-profile and segment-length error, instead of assigning the same sample
count to straight and curved portions. The 30,000-scalp-curve preparation uses
0.5 mm centerline tolerance, 10 micrometre radius tolerance and a 15 mm arc-segment
cap. Full brows/lashes use 0.1 mm / 5 micrometre / 6 mm settings. Final output is
33,322 curves and 658,754 generated triangle-tube vertices, including facial hair.
Use point cap 32 for the scalp (prepared maximum20) so runtime does not resample
the adaptive allocation. Source coordinates, widths and root-binding contracts
above are unchanged. See [commands and measured provenance](../adaptive-strands.md)
and run `python tests/test_metahuman_adaptive_strands.py`.
