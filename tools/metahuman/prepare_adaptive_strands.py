"""Preserve more authentic groom curves with bounded geometric simplification.

Each retained point is an original source point. Ramer-Douglas-Peucker splitting
preserves centerline shape, radius profile, endpoints and maximum segment length.
This is offline preparation, not camera-driven runtime LOD or invented fibers.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import numpy as np
from prepare_strands import read_source, selected_indices, resample, atomic_outputs, MAX_POINTS, MAX_BYTES
from prepare_cards import Surface


def simplify(points, position_error=.0005, radius_error=.00001, max_segment=.015):
    if not (np.isfinite(position_error) and 1e-6 <= position_error <= .002
            and np.isfinite(radius_error) and 1e-8 <= radius_error <= .0001
            and np.isfinite(max_segment) and .001 <= max_segment <= .1):
        raise ValueError('Invalid simplification error/segment limits')
    points = np.asarray(points, dtype=float)
    if (points.ndim != 2 or points.shape[1] != 4 or not np.all(np.isfinite(points))
            or np.any(points[:, 3] < 0) or np.any(points[:, 3] > .02)
            or np.any(np.abs(points[:, :3]) > 1000)):
        raise ValueError('Expected finite xyz/radius points')
    points = resample(points, 4096)
    lengths = np.linalg.norm(np.diff(points[:, :3], axis=0), axis=1)
    if np.max(lengths) > max_segment*(1+1e-6):
        raise ValueError('Source segment exceeds the chosen segment limit; increase it explicitly')
    arc = np.r_[0, np.cumsum(lengths)]
    retained = {0, len(points)-1}
    pending = [(0, len(points)-1)]
    maximum_error = 0.
    while pending:
        first, last = pending.pop()
        if last-first <= 1:
            continue
        original = points[first+1:last]
        segment = points[last, :3]-points[first, :3]
        squared = np.dot(segment, segment)
        t = np.clip((original[:, :3]-points[first, :3]) @ segment / max(squared, 1e-30), 0, 1)
        distance = np.linalg.norm(original[:, :3]-(points[first, :3]+t[:, None]*segment), axis=1)
        radius = np.abs(original[:, 3]-(points[first, 3]+t*(points[last, 3]-points[first, 3])))
        score = np.maximum(distance/position_error, radius/radius_error)
        at = int(np.argmax(score))+first+1
        needs_split = score[at-first-1] > 1
        if not needs_split and arc[last]-arc[first] > max_segment:
            at = int(np.argmin(np.abs(arc[first+1:last]-(arc[first]+arc[last])*.5)))+first+1
            needs_split = True
        if needs_split:
            retained.add(at)
            pending.extend(((first, at), (at, last)))
        else:
            maximum_error = max(maximum_error, float(distance.max()))
    return points[sorted(retained)], maximum_error


def prepare(source, surface_path, output, *, max_curves=32000, position_error=.0005,
            radius_error=.00001, max_segment=.015, max_vertices=680000):
    source, surface_path, output = Path(source), Path(surface_path), Path(output)
    if not isinstance(max_vertices, int) or not 1 <= max_vertices <= 2000000:
        raise ValueError('Invalid geometry budget')
    destinations = [Path(str(output)+suffix) for suffix in ('.strands', '.strandbind', '.strands.json')]
    if any(p.resolve() in {source.resolve(), surface_path.resolve()} for p in destinations):
        raise ValueError('Output cannot replace an input')
    curves, points = read_source(source)
    chosen = selected_indices(len(curves), max_curves)
    prepared = []
    records = []
    errors = []
    dropped = 0
    total = 0
    for index in chosen:
        curve = curves[index]
        p = points[int(curve['first']):int(curve['first']+curve['count'])].astype(float)
        p = p[:, [0, 2, 1, 3]]
        p[:, :3] *= [.01, .01, -.01]
        p[:, 3] *= .005
        try:
            p, error = simplify(p, position_error, radius_error, max_segment)
        except ValueError as failure:
            if str(failure) != 'Degenerate or zero-width curve': raise
            dropped += 1
            continue
        prepared.append(p.astype('<f4'))
        records.append((total, len(p), *map(float, curve['uv']), int(curve['seed'])))
        errors.append(error)
        total += len(p)
    vertices = total*3+len(records)*2
    if not records or total > MAX_POINTS or vertices > max_vertices:
        raise ValueError(f'Generated strand geometry exceeds budget: {vertices} > {max_vertices}')
    surface = Surface(surface_path)
    bindings, distances = [], []
    root_cache = {}
    for p in prepared:
        key = tuple(p[0, :3])
        if key not in root_cache: root_cache[key] = surface.nearest(p[0, :3])
        distance, (triangle, bary, _) = root_cache[key]
        if distance > .06**2: raise ValueError('Root exceeds 6cm; check coordinate frame')
        bindings.append((triangle, *bary)); distances.append(distance**.5)
    combined = np.concatenate(prepared)
    data = b'WEHS0001'+struct.pack('<II',len(records), total)
    data += b''.join(struct.pack('<IIffI',*record) for record in records)+combined.tobytes()
    bound = b'WESB0001'+struct.pack('<I',len(bindings))+b''.join(struct.pack('<I3f',*binding) for binding in bindings)
    if len(data) > MAX_BYTES: raise ValueError('Strand byte budget exceeded')
    report = dict(version=2, source=str(source.resolve()), sourceSha256=hashlib.sha256(source.read_bytes()).hexdigest(),
        sourceCurves=len(curves), sourcePoints=len(points), selectedCurves=len(chosen), exportedCurves=len(records),
        exportedPoints=total, generatedTriangleTubeVertices=vertices, droppedDegenerateOrZeroWidth=dropped,
        surface=surface.document['mesh'], surfaceSha256=hashlib.sha256(surface_path.read_bytes()).hexdigest(),
        coordinateMatrix=[1,0,0,0,0,1,0,-1,0], offsetMeters=[0,0,0], positionScale=.01,
        sourceWidth='diameter centimetres', outputWidth='radius metres', radiusScale=1,
        selection='deterministic midpoint stratification of source curve order',
        simplification=dict(method='source-point RDP with radius and arc-segment limits',
            positionErrorMeters=position_error, radiusErrorMeters=radius_error, maxSegmentArcMeters=max_segment,
            measuredMaxCenterlineErrorMeters=max(errors), maxPointsPerCurve=max(map(len,prepared))),
        bounds=dict(minimum=combined[:,:3].min(axis=0).tolist(), maximum=combined[:,:3].max(axis=0).tolist()),
        radiusMeters=dict(minimum=float(combined[:,3].min()),median=float(np.median(combined[:,3])),maximum=float(combined[:,3].max())),
        rootDistanceMeters=dict(median=float(np.median(distances)),p95=float(np.percentile(distances,95)),maximum=max(distances)),
        strandSha256=hashlib.sha256(data).hexdigest(), bindingSha256=hashlib.sha256(bound).hexdigest(),
        note='Original source fibers and endpoints, no synthesized/card fibers. Runtime may apply separately configured dynamics.')
    provenance = Path(str(source)+'.json')
    if provenance.is_file(): report['unrealExport'] = json.loads(provenance.read_text(encoding='utf-8-sig'))
    atomic_outputs([(destinations[0],data),(destinations[1],bound),(destinations[2],json.dumps(report,indent=2).encode())])
    return report


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=Path);parser.add_argument('surface',type=Path);parser.add_argument('output',type=Path)
    parser.add_argument('--max-curves',type=int,default=32000)
    parser.add_argument('--position-error',type=float,default=.0005)
    parser.add_argument('--radius-error',type=float,default=.00001)
    parser.add_argument('--max-segment',type=float,default=.015)
    parser.add_argument('--max-vertices',type=int,default=680000)
    args=parser.parse_args()
    print(json.dumps(prepare(args.source,args.surface,args.output,max_curves=args.max_curves,
        position_error=args.position_error,radius_error=args.radius_error,max_segment=args.max_segment,
        max_vertices=args.max_vertices),indent=2))
