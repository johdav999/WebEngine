"""Convert authentic Unreal groom source curves into portable strands/root bindings.

Requires NumPy and Pillow (the existing surface BVH lives in prepare_cards.py).
WEUG0001 contains local Unreal centimetre positions and centimetre DIAMETERS.
The default matrix maps (X,Y,Z)cm -> (X,Z,-Y)m, matching Gavin's DNA convention.
Density and arc-length resampling are deterministic, with source counts retained.
No curves are synthesized from cards and no source asset is modified.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import tempfile
import numpy as np
from prepare_cards import Surface

CURVE = np.dtype([("first", "<u4"), ("count", "<u4"), ("uv", "<f4", (2,)), ("seed", "<u4"), ("group", "<i4")])
MAX_CURVES = 262144
MAX_POINTS = 8388608
MAX_BYTES = 256 * 1024 * 1024


def read_source(path):
    size = path.stat().st_size
    if not 16 <= size <= MAX_BYTES:
        raise ValueError("Source groom exceeds file budget")
    data = path.read_bytes()
    if data[:8] != b"WEUG0001":
        raise ValueError("Expected authentic Unreal groom export WEUG0001")
    count, points = struct.unpack_from("<II", data, 8)
    if not 1 <= count <= MAX_CURVES or not 2 <= points <= MAX_POINTS or size != 16 + count * 24 + points * 16:
        raise ValueError("Invalid source counts or payload length")
    curves = np.frombuffer(data, dtype=CURVE, count=count, offset=16)
    vertices = np.frombuffer(data, dtype="<f4", count=points * 4, offset=16 + count * 24).reshape(-1, 4)
    expected = np.cumsum(np.r_[0, curves["count"][:-1]], dtype=np.uint64)
    if (np.any(curves["first"] != expected) or int(curves["count"].sum(dtype=np.uint64)) != points
            or np.any(curves["count"] < 2) or np.any(curves["count"] > 4096)
            or not np.all(np.isfinite(vertices)) or not np.all(np.isfinite(curves["uv"]))
            or np.any(np.abs(vertices[:, :3]) > 100000) or np.any(np.abs(curves["uv"]) > 10000)
            or np.any(vertices[:, 3] < 0) or np.any(vertices[:, 3] > 4)):
        raise ValueError("Invalid source curve range, coordinates or widths")
    return curves, vertices


def selected_indices(count, maximum):
    if not 1 <= maximum <= MAX_CURVES:
        raise ValueError("Invalid curve budget")
    # Stratified source-index selection gives even coverage without changing the
    # stable curve order or using process-random hash seeds.
    return np.minimum(np.floor((np.arange(min(count, maximum)) + .5) * count / min(count, maximum)).astype(np.int64), count - 1)


def resample(points, maximum):
    if not 2 <= maximum <= 4096:
        raise ValueError("Invalid point budget")
    # Remove only consecutive coincident vertices; arbitrary coincident roots on
    # distinct curves remain distinct strands.
    keep = np.r_[True, np.linalg.norm(np.diff(points[:, :3], axis=0), axis=1) > 1e-9]
    points = points[keep]
    if len(points) < 2 or not np.any(points[:, 3] > 0):
        raise ValueError("Degenerate or zero-width curve")
    if len(points) <= maximum:
        return points
    arc = np.r_[0, np.cumsum(np.linalg.norm(np.diff(points[:, :3], axis=0), axis=1))]
    samples = np.linspace(0, arc[-1], maximum)
    return np.column_stack([np.interp(samples, arc, points[:, i]) for i in range(4)])


def atomic_outputs(outputs):
    staged = []
    try:
        for path, data in outputs:
            path.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as f:
                f.write(data)
                staged.append((Path(f.name), path))
        for temporary, path in staged:
            os.replace(temporary, path)
    finally:
        for temporary, _ in staged:
            if temporary.exists(): temporary.unlink()


def prepare(source, surface_path, output, *, max_curves=MAX_CURVES, max_points=64,
            matrix=(1,0,0, 0,0,1, 0,-1,0), offset=(0,0,0), radius_scale=1, max_distance=.06):
    source, surface_path, output = Path(source), Path(surface_path), Path(output)
    destinations = [Path(str(output) + suffix) for suffix in (".strands", ".strandbind", ".strands.json")]
    inputs = {source.resolve(), surface_path.resolve()}
    if any(p.resolve() in inputs for p in destinations): raise ValueError("Output cannot replace input")
    transform = np.asarray(matrix, dtype=float).reshape(3, 3)
    translation = np.asarray(offset, dtype=float)
    if (not np.all(np.isfinite(transform)) or not np.all(np.isfinite(translation)) or translation.shape != (3,)
            or not np.allclose(transform.T @ transform, np.eye(3), atol=1e-6)
            or not np.isfinite(radius_scale) or not .1 <= radius_scale <= 16 or not 0 < max_distance <= 1):
        raise ValueError("Require an orthonormal coordinate matrix and bounded scale/distance")
    source_curves, source_points = read_source(source)
    selection = selected_indices(len(source_curves), max_curves)
    surface = Surface(surface_path)
    curves, points, bindings, distances = [], [], [], []
    dropped, total = 0, 0
    root_cache = {}
    for index in selection:
        curve = source_curves[index]
        p = source_points[int(curve["first"]):int(curve["first"] + curve["count"])].astype(float)
        p[:, :3] = p[:, :3] @ transform.T * .01 + translation
        p[:, 3] *= .005 * radius_scale # diameter cm -> radius m
        try:
            p = resample(p, max_points)
        except ValueError as error:
            if str(error) != "Degenerate or zero-width curve": raise
            dropped += 1
            continue
        if np.any(np.abs(p[:, :3]) > 1000) or np.any(p[:, 3] > .02): raise ValueError("Converted strand exceeds runtime bounds")
        root_key = tuple(p[0, :3])
        if root_key not in root_cache: root_cache[root_key] = surface.nearest(p[0, :3])
        distance, (triangle, bary, _) = root_cache[root_key]
        if distance > max_distance ** 2:
            raise ValueError(f"Source root {index} is {distance**.5:.4f}m from the surface; verify the explicit coordinate transform")
        curves.append((total, len(p), *map(float, curve["uv"]), int(curve["seed"])))
        points.append(p.astype("<f4"));total += len(p)
        bindings.append((triangle, *bary)); distances.append(distance**.5)
    if not curves or total > MAX_POINTS:
        raise ValueError("No usable strands or point budget exceeded")
    data = b"WEHS0001" + struct.pack("<II", len(curves), total)
    data += b"".join(struct.pack("<IIffI", *curve) for curve in curves) + np.concatenate(points).tobytes()
    bound = b"WESB0001" + struct.pack("<I", len(bindings)) + b"".join(struct.pack("<I3f", *b) for b in bindings)
    if len(data) > MAX_BYTES: raise ValueError("Prepared strand file exceeds budget")
    all_points = np.concatenate(points)
    report = {"version":1, "source":str(source.resolve()), "sourceSha256":hashlib.sha256(source.read_bytes()).hexdigest(),
              "sourceCurves":len(source_curves), "sourcePoints":len(source_points), "selectedCurves":len(selection),
              "exportedCurves":len(curves), "exportedPoints":total, "droppedDegenerateOrZeroWidth":dropped,
              "surface":surface.document["mesh"], "surfaceSha256":hashlib.sha256(surface_path.read_bytes()).hexdigest(),
              "coordinateMatrix":list(matrix), "offsetMeters":list(offset), "positionScale":.01,
              "sourceWidth":"diameter centimetres", "outputWidth":"radius metres", "radiusScale":radius_scale,
              "selection":"deterministic midpoint stratification of source curve order", "maxPointsPerCurve":max_points,
              "radiusMeters":{"minimum":float(all_points[:,3].min()), "maximum":float(all_points[:,3].max()), "median":float(np.median(all_points[:,3]))},
              "bounds":{"minimum":all_points[:,:3].min(axis=0).tolist(),"maximum":all_points[:,:3].max(axis=0).tolist()},
              "rootDistanceMeters":{"median":float(np.median(distances)),"p95":float(np.percentile(distances,95)),"maximum":max(distances)},
              "strandSha256":hashlib.sha256(data).hexdigest(), "bindingSha256":hashlib.sha256(bound).hexdigest(),
              "note":"Authentic source curves, no card reconstruction. Surface root frame attachment; no strand simulation."}
    provenance = Path(str(source) + ".json")
    if provenance.is_file():
        report["unrealExport"] = json.loads(provenance.read_text(encoding="utf-8-sig"))
    groups, counts = np.unique(source_curves["group"], return_counts=True)
    report["sourceGroups"] = {str(int(group)):int(count) for group,count in zip(groups,counts)}
    atomic_outputs([(destinations[0],data), (destinations[1],bound), (destinations[2],json.dumps(report,indent=2).encode())])
    return report


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path);p.add_argument("surface", type=Path);p.add_argument("output", type=Path)
    p.add_argument("--max-curves", type=int, default=MAX_CURVES);p.add_argument("--max-points", type=int, default=64)
    p.add_argument("--matrix", type=float, nargs=9, default=[1,0,0,0,0,1,0,-1,0]);p.add_argument("--offset", type=float, nargs=3, default=[0,0,0])
    p.add_argument("--radius-scale", type=float, default=1);p.add_argument("--max-distance", type=float, default=.06)
    a=p.parse_args()
    print(json.dumps(prepare(a.source,a.surface,a.output,max_curves=a.max_curves,max_points=a.max_points,matrix=a.matrix,offset=a.offset,radius_scale=a.radius_scale,max_distance=a.max_distance),indent=2))
