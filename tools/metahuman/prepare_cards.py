"""Prepare exported static hair cards against a decoded DNA surface.

Requires NumPy and Pillow. Retains card islands; one root per connected island
preserves strand shape. Roots are inferred from the closer PCA endpoint, then
projected with an exact triangle BVH. This is a preparation heuristic: inspect
the output on expressions before accepting it. No source asset is modified.
"""
import argparse
import heapq
import io
import json
from pathlib import Path
import struct

import numpy as np
from PIL import Image


def load_glb(path):
    data = path.read_bytes()
    if len(data) > 256 * 1024 * 1024 or struct.unpack_from("<III", data) != (0x46546C67, 2, len(data)):
        raise ValueError("Invalid/budget-exceeding GLB")
    offset, doc, binary = 12, None, None
    while offset < len(data):
        size, kind = struct.unpack_from("<II", data, offset)
        chunk = data[offset + 8:offset + 8 + size]
        if len(chunk) != size:
            raise ValueError("Truncated GLB chunk")
        if kind == 0x4E4F534A:
            doc = json.loads(chunk)
        elif kind == 0x004E4942:
            binary = chunk
        offset += 8 + size
    if doc is None or binary is None:
        raise ValueError("Expected JSON and embedded GLB binary")
    def accessor(index):
        a = doc["accessors"][index]
        if "sparse" in a:
            raise ValueError("Sparse card accessors require prior conversion")
        v = doc["bufferViews"][a["bufferView"]]
        if v.get("buffer", 0) != 0:
            raise ValueError("External geometry buffers unsupported")
        dtype = {5120: "i1", 5121: "u1", 5122: "<i2", 5123: "<u2", 5125: "<u4", 5126: "<f4"}[a["componentType"]]
        width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]]
        item = np.dtype(dtype).itemsize
        start = v.get("byteOffset", 0) + a.get("byteOffset", 0)
        stride = v.get("byteStride", item * width)
        result = np.ndarray((a["count"], width), dtype=dtype, buffer=binary, offset=start, strides=(stride, item)).copy()
        if a.get("normalized") and dtype != "<f4":
            limit = np.iinfo(np.dtype(dtype)).max
            result = np.maximum(result.astype(float) / limit, -1)
        return result
    def matrix(node):
        if "matrix" in node:
            return np.array(node["matrix"], dtype=float).reshape(4, 4).T
        x, y, z, w = node.get("rotation", [0, 0, 0, 1])
        r = np.array([[1 - 2*y*y - 2*z*z, 2*x*y - 2*z*w, 2*x*z + 2*y*w], [2*x*y + 2*z*w, 1 - 2*x*x - 2*z*z, 2*y*z - 2*x*w], [2*x*z - 2*y*w, 2*y*z + 2*x*w, 1 - 2*x*x - 2*y*y]])
        m = np.eye(4); m[:3, :3] = r @ np.diag(node.get("scale", [1, 1, 1])); m[:3, 3] = node.get("translation", [0, 0, 0])
        return m
    positions, normals, uv, indices = [], [], [], []
    def visit(index, parent, stack):
        if index in stack or len(stack) > 128:
            raise ValueError("Cyclic/deep GLB hierarchy")
        node = doc["nodes"][index]
        if "skin" in node:
            raise ValueError("Export static cards before preparation")
        world = parent @ matrix(node)
        if "mesh" in node:
            for p in doc["meshes"][node["mesh"]]["primitives"]:
                if p.get("mode", 4) != 4 or "targets" in p:
                    raise ValueError("Static triangle cards required")
                attrs = p["attributes"]
                pos = accessor(attrs["POSITION"]).astype(float)
                pos = pos @ world[:3, :3].T + world[:3, 3]
                n = accessor(attrs["NORMAL"]).astype(float) if "NORMAL" in attrs else np.zeros_like(pos)
                n = n @ np.linalg.inv(world[:3, :3])
                tex = accessor(attrs["TEXCOORD_0"]).astype(float)
                ix = accessor(p["indices"]).reshape(-1).astype(np.int64) if "indices" in p else np.arange(len(pos))
                if len(ix) % 3:
                    raise ValueError("Non-triangular cards")
                ix = ix.reshape(-1, 3)
                if np.linalg.det(world[:3, :3]) < 0:
                    ix = ix[:, [0, 2, 1]]
                base = sum(len(a) for a in positions)
                positions.append(pos); normals.append(n); uv.append(tex); indices.append(ix + base)
        for child in node.get("children", []):
            visit(child, world, stack + [index])
    for node in doc["scenes"][doc.get("scene", 0)]["nodes"]:
        visit(node, np.eye(4), [])
    p, n, tex, ix = np.concatenate(positions), np.concatenate(normals), np.concatenate(uv), np.concatenate(indices)
    if len(p) > 262144 or len(ix) > 1000000 or not np.all(np.isfinite(p)) or not np.all(np.isfinite(tex)):
        raise ValueError("Invalid or oversized card geometry")
    return p, n, tex, ix


def closest(p, a, b, c):
    ab, ac, ap = b-a, c-a, p-a
    d1, d2 = np.dot(ab, ap), np.dot(ac, ap)
    if d1 <= 0 and d2 <= 0: return a, (1., 0., 0.)
    bp = p-b; d3, d4 = np.dot(ab, bp), np.dot(ac, bp)
    if d3 >= 0 and d4 <= d3: return b, (0., 1., 0.)
    vc = d1*d4-d3*d2
    if vc <= 0 and d1 >= 0 and d3 <= 0:
        v = d1/(d1-d3); return a+v*ab, (1-v, v, 0.)
    cp = p-c; d5, d6 = np.dot(ab, cp), np.dot(ac, cp)
    if d6 >= 0 and d5 <= d6: return c, (0., 0., 1.)
    vb = d5*d2-d1*d6
    if vb <= 0 and d2 >= 0 and d6 <= 0:
        w = d2/(d2-d6); return a+w*ac, (1-w, 0., w)
    va = d3*d6-d5*d4
    if va <= 0 and d4-d3 >= 0 and d5-d6 >= 0:
        w = (d4-d3)/((d4-d3)+(d5-d6)); return b+w*(c-b), (0., 1-w, w)
    denominator = 1/(va+vb+vc); v, w = vb*denominator, vc*denominator
    return a+v*ab+w*ac, (1-v-w, v, w)


class Surface:
    def __init__(self, path):
        if path.stat().st_size > 256*1024*1024: raise ValueError("Surface JSON exceeds budget")
        self.document = json.loads(path.read_text())
        self.vertices = np.asarray(self.document["positions"], dtype=float)
        self.indices = np.asarray(self.document["indices"], dtype=np.int64).reshape(-1, 3)
        if self.vertices.ndim != 2 or self.vertices.shape[1] != 3 or not len(self.vertices) or len(self.vertices)>1048576 or len(self.indices)>1048576 or not np.all(np.isfinite(self.vertices)) or not len(self.indices) or self.indices.min()<0 or self.indices.max()>=len(self.vertices):
            raise ValueError("Invalid/budget-exceeding surface geometry")
        self.triangles = self.vertices[self.indices]
        cross = np.cross(self.triangles[:, 1]-self.triangles[:, 0], self.triangles[:, 2]-self.triangles[:, 0])
        valid = np.flatnonzero(np.sum(cross*cross, axis=1) > 1e-20)
        self.nodes = []
        def build(ids):
            geometry = self.triangles[ids]
            low, high = geometry.min(axis=(0, 1)), geometry.max(axis=(0, 1))
            index = len(self.nodes); self.nodes.append(None)
            if len(ids) <= 12:
                self.nodes[index] = (low, high, ids, None)
            else:
                centers = geometry.mean(axis=1); axis = np.argmax(high-low)
                order = ids[np.argsort(centers[:, axis], kind="stable")]; mid = len(order)//2
                children = build(order[:mid]), build(order[mid:])
                self.nodes[index] = (low, high, None, children)
            return index
        if not len(valid): raise ValueError("Empty/degenerate DNA surface")
        build(valid)

    def nearest(self, point):
        def distance(node):
            low, high = self.nodes[node][:2]
            delta = np.maximum(np.maximum(low-point, point-high), 0)
            return float(np.dot(delta, delta))
        queue = [(distance(0), 0)]; best = float("inf"); result = None
        while queue:
            lower, node = heapq.heappop(queue)
            if lower > best: break
            ids, children = self.nodes[node][2:]
            if ids is None:
                for child in children:
                    d = distance(child)
                    if d <= best: heapq.heappush(queue, (d, child))
            else:
                for triangle in ids:
                    p, bary = closest(point, *self.triangles[triangle]); delta = p-point; d = float(np.dot(delta, delta))
                    if d < best:
                        best = d; result = int(triangle), tuple(float(v) for v in bary), p
        return best, result


def islands(count, indices):
    parents = list(range(count))
    def find(i):
        while parents[i] != i:
            parents[i] = parents[parents[i]]; i = parents[i]
        return i
    for a, b, c in indices:
        a, b, c = find(int(a)), find(int(b)), find(int(c)); parents[b] = a; parents[c] = a
    result = {}
    for i in range(count): result.setdefault(find(i), []).append(i)
    return list(result.values())


def encode_glb(p, n, uv, indices, texture, color, alpha_cutoff=.08, *, normal_texture=None, roughness=.55, anisotropy=.5):
    binary = bytearray(); views = []
    def append(data):
        binary.extend(b"\0" * (-len(binary) % 4)); views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data)}); binary.extend(data)
        return len(views)-1
    append(p.astype("<f4").tobytes()); append(n.astype("<f4").tobytes()); append(uv.astype("<f4").tobytes()); append(indices.astype("<u4").tobytes())
    image = append(texture)
    normal_image = append(normal_texture) if normal_texture is not None else None
    document = {"asset": {"version": "2.0", "generator": "WebEngine prepared surface-bound cards"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "buffers": [{"byteLength": len(binary)}], "bufferViews": views,
        "accessors": [{"bufferView": 0, "componentType": 5126, "count": len(p), "type": "VEC3", "min": p.min(axis=0).tolist(), "max": p.max(axis=0).tolist()},
                      {"bufferView": 1, "componentType": 5126, "count": len(n), "type": "VEC3"},
                      {"bufferView": 2, "componentType": 5126, "count": len(uv), "type": "VEC2"},
                      {"bufferView": 3, "componentType": 5125, "count": indices.size, "type": "SCALAR"}],
        "images": [{"bufferView": image, "mimeType": "image/png"}], "textures": [{"source": 0}],
        "materials": [{"name": "Prepared hair cards", "alphaMode": "MASK", "alphaCutoff": alpha_cutoff, "doubleSided": True,
                       "extensions": {"KHR_materials_anisotropy": {"anisotropyStrength": anisotropy, "anisotropyRotation": 1.5707963267948966}},
                       "pbrMetallicRoughness": {"baseColorFactor": list(color)+[1], "baseColorTexture": {"index": 0}, "roughnessFactor": roughness, "metallicFactor": 0}}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": 0}]}]}
    document["extensionsUsed"] = ["KHR_materials_anisotropy"]
    if normal_image is not None:
        document["images"].append({"bufferView": normal_image, "mimeType": "image/png"})
        document["textures"].append({"source": 1})
        document["materials"][0]["normalTexture"] = {"index": 1, "scale": .25}
    data = json.dumps(document, separators=(",", ":")).encode(); data += b" "*(-len(data)%4); binary.extend(b"\0"*(-len(binary)%4))
    return struct.pack("<III", 0x46546C67, 2, 28+len(data)+len(binary))+struct.pack("<II", len(data), 0x4E4F534A)+data+struct.pack("<II", len(binary), 0x004E4942)+binary


def prepare(args):
    outputs = [Path(str(args.output)+suffix) for suffix in (".glb", ".bind", ".report.json")]
    sources = {p.resolve() for p in (args.glb,args.surface,args.opacity)}
    if any(p.resolve() in sources for p in outputs): raise ValueError("Prepared output cannot replace an input")
    if not np.all(np.isfinite(args.color)) or min(args.color)<0 or max(args.color)>1 or not 0<args.max_distance<=1 or not 0<args.opacity_gain<=8 or not .1<=args.opacity_power<=8 or not 0<args.alpha_cutoff<=1:
        raise ValueError("Invalid color or root-distance limit")
    surface = Surface(args.surface)
    p, n, uv, indices = load_glb(args.glb)
    transform = np.array(args.matrix, dtype=float).reshape(3, 3)
    if not np.all(np.isfinite(transform)) or abs(np.linalg.det(transform))<1e-9: raise ValueError("Invalid coordinate transform")
    p = p @ transform.T; n = n @ np.linalg.inv(transform)
    if np.linalg.det(transform) < 0: indices = indices[:, [0, 2, 1]]
    lengths = np.linalg.norm(n, axis=1)
    if np.any(lengths < 1e-8):
        n = np.zeros_like(p); areas = np.cross(p[indices[:, 1]]-p[indices[:, 0]], p[indices[:, 2]]-p[indices[:, 0]])
        for k in range(3): np.add.at(n, indices[:, k], areas)
        lengths = np.linalg.norm(n, axis=1)
    if np.any(lengths < 1e-8): raise ValueError("Degenerate card normals")
    n /= lengths[:, None]
    groups = islands(len(p), indices); bindings = [None]*len(p); distances = []; roots = []
    for ids in groups:
        points = p[ids]; center = points.mean(axis=0)
        if len(ids) < 3: raise ValueError("Unreferenced card vertices")
        _, _, axes = np.linalg.svd(points-center, full_matrices=False); axis = axes[0]; projection = (points-center)@axis
        # Select the closer end of the strip. Use only the outer 15% to avoid
        # treating a curved tip's middle as a scalp root.
        extent = projection.max()-projection.min()
        ends = [points[projection <= projection.min()+extent*.15].mean(axis=0), points[projection >= projection.max()-extent*.15].mean(axis=0)]
        candidates = [surface.nearest(end) for end in ends]; best = min(range(2), key=lambda i:candidates[i][0]); distance, (triangle, bary, root) = candidates[best]
        if distance > args.max_distance**2:
            raise ValueError(f"Card root {len(distances)} is {distance**.5:.4f}m from surface; verify coordinate transform")
        distances.append(distance**.5); roots.append(root.tolist())
        for i in ids: bindings[i] = (triangle, bary)
    atlas = Image.open(args.opacity).convert("RGBA")
    channel = atlas.getchannel(args.channel)
    if args.opacity_gain != 1 or args.opacity_power != 1:
        coverage=np.asarray(channel,dtype=float)/255
        channel=Image.fromarray(np.rint(np.clip(args.opacity_gain*coverage**args.opacity_power,0,1)*255).astype(np.uint8))
    rgba = Image.new("RGBA", atlas.size, (255,255,255,255)); rgba.putalpha(channel)
    image = io.BytesIO(); rgba.save(image, format="PNG")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    outputs[0].write_bytes(encode_glb(p,n,uv,indices,image.getvalue(),args.color,args.alpha_cutoff))
    data = b"WEHB0001"+struct.pack("<I",len(bindings))+b"".join(struct.pack("<I3f",triangle,*bary) for triangle,bary in bindings)
    outputs[1].write_bytes(data)
    report = {"source":str(args.glb.resolve()),"surface":surface.document["mesh"],"opacity":str(args.opacity.resolve()),"opacityChannel":args.channel,"opacityGain":args.opacity_gain,"opacityPower":args.opacity_power,"alphaCutoff":args.alpha_cutoff,"coordinateMatrix":args.matrix,
        "vertices":len(p),"triangles":len(indices),"cardIslands":len(groups),"rootDistanceMeters":{"median":float(np.median(distances)),"p95":float(np.percentile(distances,95)),"maximum":max(distances)},
        "bounds":{"minimum":p.min(axis=0).tolist(),"maximum":p.max(axis=0).tolist()},"roots":roots,"note":"PCA-endpoint root inference requires visual expression acceptance; no hair simulation."}
    outputs[2].write_text(json.dumps(report,indent=2));print(json.dumps({k:v for k,v in report.items() if k!="roots"},indent=2))


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("glb",type=Path);parser.add_argument("surface",type=Path);parser.add_argument("opacity",type=Path);parser.add_argument("output",type=Path)
    parser.add_argument("--channel",choices=list("RGBA"),default="R")
    parser.add_argument("--opacity-gain",type=float,default=1,help="Explicit source-material coverage multiplier")
    parser.add_argument("--opacity-power",type=float,default=1,help="Explicit source-material coverage exponent")
    parser.add_argument("--alpha-cutoff",type=float,default=.08,help="Mask threshold; lower values preserve fine strands after mip averaging")
    parser.add_argument("--matrix",type=float,nargs=9,default=[1,0,0,0,1,0,0,0,1],help="Explicit row-major coordinate conversion after GLB node transforms")
    parser.add_argument("--color",type=float,nargs=3,default=[.04,.025,.015],help="Linear RGB hair tint")
    parser.add_argument("--max-distance",type=float,default=.06)
    prepare(parser.parse_args())
