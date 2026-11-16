# Strand hair

Optional `engine_hair` / `WebEngine::Hair` layers above `engine_core`. It owns
bounded immutable curve assets, deterministic preparation of individual tapered
strand tubes, surface-root attachment and optional caller-owned
[particle dynamics](hair-dynamics.md). It has no Unreal, Epic, NVIDIA,
renderer-specific, filesystem, scene or wall-clock dependency.

Enable `WEBENGINE_BUILD_HAIR=ON` in the root build; enabling
`WEBENGINE_BUILD_METAHUMAN` also includes the optional hair library.

Include `engine/hair_strands.hpp`. Ordinary `Mesh`, `Material` and `MorphPose`
resources render the same strand geometry on browser WebGPU/WebGL2 and Windows
Dawn/D3D12. These are individual curves with physical radii, not alpha hair cards.
PBR remains the generic geometry default. Select `MaterialShader::Hair` for
[fiber reflection/transmission lighting](hair-shading.md). Neither path runs
Unreal's groom visibility, transparency or deep-opacity pipeline.

## Source asset

`HairStrandAsset::load(bytes, limits)` decodes WEHS0001; `create(curves, points,
limits)` accepts the same source in memory. Both validate before returning a
new immutable asset and retain private copies. Their `curves()` and `points()`
accessors are const. Source data uses right-handed Y-up mesh-local **meters**;
radius means radius, not diameter. Coordinate conversion and width conversion
belong to the exporter/importer.

The binary is little-endian with no padding or optional trailing data:

| Field | Encoding |
|---|---|
| Magic | Eight ASCII bytes `WEHS0001` |
| Curve count, point count | Two unsigned 32-bit integers |
| Each curve, 20 bytes | firstPoint u32, pointCount u32, rootUv float32×2, seed u32 |
| Each point, 16 bytes | position float32×3, radius float32 |

All curve records precede all point records. Curves must cover the complete
point array contiguously and in order, with at least two points each. Position
components are finite within ±1000 m; root UV components are finite within
±10000 to permit source UVs outside the first tile. Radius must be finite in
0..0.02 m, with at least one positive radius per curve. Zero-radius tips are
accepted. Consecutive coincident points reject; exporters should remove them
deliberately before writing. Counts, declared length and budgets are checked
before payload allocations. Missing, overlapping or unreferenced points reject.

Default `HairStrandLimits`: 256 MiB source bytes, 262144 curves, 8388608 points,
4096 points/curve. Limits can be tightened. Absolute configurable ceilings are
512 MiB, 1048576 curves, 16777216 points and 16384 points/curve. Runtime geometry
has independent, much smaller budgets.

## Geometry and density

```cpp
auto asset = engine::HairStrandAsset::load(sourceBytes);
engine::HairStrandGeometryOptions options;
options.maxCurves = 8000;
options.maxPointsPerCurve = 20;
options.tubeSides = 3;
auto geometry = engine::HairStrandGeometry::create(asset, options, material);
auto mesh = geometry->mesh();
```

`density` defaults to 1 (range >0..1), `maxCurves` to 12000, and
`maxPointsPerCurve` to 24. The selected curve count is the smaller of maxCurves
and floor(sourceCount × density), with at least one curve. Selection takes the
midpoint of each equal source-index stratum; it is deterministic and covers the
source ordering instead of retaining only its first clump. It is not a spatial
optimization, and subsets at different densities are not necessarily nested.
Changing density is an explicit geometry preparation/rebinding operation; it
does not modify simulation state or run from culling.

MetaHuman offline preparation also provides
[`prepare_adaptive_strands.py`](../tools/metahuman/prepare_adaptive_strands.py),
which keeps original source points/endpoints under explicit centerline, radius
and arc-segment error bounds. Short straight fibers receive fewer points than
curved fibers, allowing more source fibers within the same upload budget. Set
the runtime point cap at least as high as the prepared maximum; otherwise the
uniform runtime resampler discards that adaptive allocation. Gavin's updated
preparation retains 30,000 scalp fibers plus all 3,001 brows and 321 lashes in
658,754 tube vertices. See [adaptive preparation](../tools/metahuman/adaptive-strands.md)
for exact bounds and provenance. This is static asset preparation, independent
of camera motion and runtime simulation.

Curves over the point cap are sampled at uniform arc length. Others retain their
source points. The point cap is 2..256. `tubeSides` accepts 3..6 (default 3).
`radiusScale` is >0..16 (default 1) and never depends on the camera. Radial frames
are transported between point tangents to avoid arbitrary axis flips. Tube
normals are radial, and tangent direction follows the strand. Both ends are
capped. Zero-radius points use 0.001 times that source curve's largest radius to
keep numerical triangles finite; this is submicron for ordinary hair.

Geometry has `sides × sampledPoints + 2` vertices and
`6 × sides × sampledPoints` indices per curve. Defaults reject output above
2000000 vertices or 12000000 indices; configurable hard ceilings are 4000000 and
24000000. Counts are checked before mesh allocation. Very tight sampling can
collapse a looping curve's sampled points; such degenerate geometry rejects
rather than publishing NaNs. Raise the sample cap or repair the source curve.

`selectedCurveIndices()`, `vertexRanges()`, `curveCount()`, `pointCount()` and
`vertexCount()` expose the prepared representation. Root UV and seed remain in
the source asset. Generated vertex UV.x is arc length 0..1 and UV.y is the seed
normalized to 0..1, useful for an application-authored strand color ramp. The
material factors are privately copied; referenced immutable textures are shared.
Default material is opaque brown PBR, roughness .6, specular .3, anisotropy .7.
Use anisotropyRotation=0 with the strand-aligned tangents; hair-card rotation
settings do not automatically apply to strand geometry.

## Surface-root attachment

`HairStrandBinding::create(geometry, neutralSurface, roots, limits)` receives one
`HairStrandRootBinding` per **selected** curve, in selectedCurveIndices order.
Each root supplies a source triangle number (indices/3) and finite nonnegative
barycentric coordinates summing to one. A package may keep bindings for every
source curve; its adapter must subset them with selectedCurveIndices.

`deform(finalSurfaceVertices, surfaceIndices, revision)` validates exact source
topology and every root triangle, then returns a new immutable complete MorphPose.
It rigidly transports each authored curve with its surface-root frame. Supply
the final morphed and skinned head surface; do not skin the returned hair again.
Binding alone follows scalp/facial deformation. Wrap a binding in
`HairStrandDynamics` to add explicitly clocked inertia, forces, constraints and
sphere/capsule contact; see [dynamics ownership and limits](hair-dynamics.md).

Default binding limits are 1048576 surface vertices, 3145728 indices, 0.1 m root
projection distance and 2 m maximum strand offset from its attachment frame.
Every selected root validates before pose publication. Degenerate source
triangles, topology changes, invalid revisions and nonfinite surface positions
reject. The prior pose remains untouched. Binding retains geometry/assets and
source index topology, plus one neutral frame per curve; it does not duplicate a
position/normal/tangent array for every strand vertex. Per update it computes one
composed transform per root and transforms the retained rest mesh.

Owners call preparation/deformation and publish the returned pose on the scene
owner thread. Shared assets/bindings contain no mutable instance pose. Integrate
through the existing MeshComponent/MorphPose path; scene destruction and traversal
remain normal engine contracts. No generic scene archive codec or automatic
serialization of live strand bindings is supplied. Persist source and preparation
references at the application layer.

## Validation and practical limits

Build/run `hair_strands_tests` natively and with the repository-pinned Emscripten
SDK/Node. Tests cover source binary/ranges/budgets, deterministic selection,
geometry winding and tangent frames, zero tips, immutable inputs, root translation
and rotation, exact topology, rejected poses and instance independence. Rendered
acceptance must separately check WebGPU, WebGL2, Dawn and D3D12 with the actual
imported character; test fixtures do not establish its appearance or performance.

The MetaHuman sample requests 2x resolution scale plus 4x MSAA to improve
geometric fiber coverage, while the Hair shader filters its longitudinal lobes.
Effective device/resolution limits apply and subpixel fibers can still alias.
The dedicated fiber model includes R/TT/TRT lobes and a bounded multiple-scattering
approximation; it does not establish Unreal groom parity. A dedicated visibility
buffer, deep-opacity shadows, temporal strand filtering and GPU curve tessellation
remain outside this path. Tessellation is CPU preparation; dynamic strands use
complete CPU MorphPose streams. Density/radius tuning, collision fitting and
actual memory/frame measurements remain necessary for each character and device.
Physical-mobile and crowd performance are separate acceptance work.
Geometry validation ceilings do not guarantee renderer upload admission. Count
all head and hair pose streams against the backend's per-frame upload budget and
reduce sampling/density as necessary; the generated mesh stays fixed until the
application explicitly prepares a replacement.
