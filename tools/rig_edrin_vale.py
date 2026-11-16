"""Build the facial studio's Edrin asset from the supplied closed-mouth GLB.

Run from the repository root with Python, NumPy, Pillow and Blender installed.
"""

import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import struct
import tempfile
import shutil
import subprocess

import numpy as np
from PIL import Image


SOURCE_HASH = "e24f1f83ae83cd35757ae7ca800b9b52c8aacca9e34b95cd96d666b42813a64d"
CHANNELS = (
    "jawOpen", "mouthPucker", "mouthSmileLeft", "mouthSmileRight",
    "eyeBlinkLeft", "eyeBlinkRight", "mouthFunnel",
)


class Glb:
    def __init__(self, source):
        if struct.unpack_from("<4sII", source) != (b"glTF", 2, len(source)):
            raise ValueError("Expected a binary glTF 2.0 source")
        json_size, json_type = struct.unpack_from("<I4s", source, 12)
        bin_size, bin_type = struct.unpack_from("<I4s", source, 20 + json_size)
        if json_type != b"JSON" or bin_type != b"BIN\0" or len(source) != 28 + json_size + bin_size:
            raise ValueError("Invalid GLB chunks")
        self.document = json.loads(source[20:20 + json_size])
        self.buffer = bytearray(source[28 + json_size:])

    def accessor(self, index):
        item = self.document["accessors"][index]
        view = self.document["bufferViews"][item["bufferView"]]
        width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[item["type"]]
        dtype = {5125: "<u4", 5126: "<f4"}[item["componentType"]]
        offset = view.get("byteOffset", 0) + item.get("byteOffset", 0)
        return np.frombuffer(bytes(self.buffer), dtype, item["count"] * width, offset).reshape(-1, width)

    def add_accessor(self, values, dtype, shape, target=None, bounds=False):
        data = np.ascontiguousarray(values, dtype=dtype)
        self.buffer += bytes(-len(self.buffer) % 4)
        view = {"buffer": 0, "byteOffset": len(self.buffer), "byteLength": data.nbytes}
        if target:
            view["target"] = target
        self.buffer.extend(data.tobytes())
        views = self.document["bufferViews"]
        accessor = {
            "bufferView": len(views), "componentType": {"<u4": 5125, "<f4": 5126}[dtype],
            "count": len(data), "type": shape,
        }
        if bounds:
            accessor["min"] = data.min(axis=0).tolist()
            accessor["max"] = data.max(axis=0).tolist()
        views.append(view)
        accessors = self.document["accessors"]
        accessors.append(accessor)
        return len(accessors) - 1

    def resize_images(self, size):
        """Fit the embedded material maps within the studio import budget."""
        replacements = {}
        for item in self.document["images"]:
            i = item["bufferView"]
            view = self.document["bufferViews"][i]
            start = view.get("byteOffset", 0)
            original = self.buffer[start:start + view["byteLength"]]
            with Image.open(io.BytesIO(original)) as image:
                image = image.convert("RGB")
                image.thumbnail((size, size), Image.Resampling.LANCZOS)
                if item["name"].endswith("_normal.png"):
                    normals = unit(np.asarray(image).astype(np.float32) * (2 / 255) - 1)
                    image = Image.fromarray(np.rint(np.clip((normals + 1) * 127.5, 0, 255)).astype(np.uint8))
                output = io.BytesIO()
                if item["mimeType"] == "image/jpeg":
                    image.save(output, format="JPEG", quality=94, subsampling=0)
                else:
                    image.save(output, format="PNG")
                replacements[i] = output.getvalue()
        buffer = bytearray()
        for i, view in enumerate(self.document["bufferViews"]):
            start = view.get("byteOffset", 0)
            data = replacements.get(i, self.buffer[start:start + view["byteLength"]])
            buffer += bytes(-len(buffer) % 4)
            view["byteOffset"] = len(buffer)
            view["byteLength"] = len(data)
            buffer.extend(data)
        self.buffer = buffer

    def encode(self):
        self.buffer += bytes(-len(self.buffer) % 4)
        self.document["buffers"][0]["byteLength"] = len(self.buffer)
        document = json.dumps(self.document, separators=(",", ":"), allow_nan=False).encode("utf-8")
        document += b" " * (-len(document) % 4)
        length = len(document) + len(self.buffer) + 28
        return (struct.pack("<4sIII4s", b"glTF", 2, length, len(document), b"JSON") + document +
                struct.pack("<I4s", len(self.buffer), b"BIN\0") + self.buffer)


def smooth(low, high, value):
    t = np.clip((value - low) / (high - low), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def seam_height(x):
    return 0.86705 - 0.017 * x


def lip_width(x, z):
    return (1.0 - smooth(.013, .026, np.abs(x - .002))) * smooth(.055, .065, z)


def unit(vectors):
    length = np.linalg.norm(vectors, axis=-1, keepdims=True)
    return vectors / np.maximum(length, 1e-12)


def split_lips(vertices, indices):
    """Insert coincident upper/lower lip edges along the existing textured crease."""
    side = vertices[:, 1] - seam_height(vertices[:, 0])
    points = list(vertices)
    lower = list(side < 0)
    triangles = []
    seam_segments = []
    edge_lookup = {}

    def intersect(a, b):
        edge = tuple(sorted((int(a), int(b))))
        if edge not in edge_lookup:
            t = side[a] / (side[a] - side[b])
            result = vertices[a] + t * (vertices[b] - vertices[a])
            result[3:6] = unit(result[3:6])
            edge_lookup[edge] = len(points)
            points.extend((result, result.copy()))
            lower.extend((False, True))
        return edge_lookup[edge]

    for tri in indices:
        is_lower = side[tri] < 0
        if (np.all(is_lower) or not np.any(is_lower) or
                vertices[tri, 2].max() <= .055 or np.abs(vertices[tri, 0] - .002).min() >= .045):
            triangles.append(tuple(tri))
            continue
        split = []
        for side_is_lower in (False, True):
            polygon = []
            for q, a in enumerate(tri):
                b = tri[(q + 1) % 3]
                if is_lower[q] == side_is_lower:
                    polygon.append(a)
                if is_lower[q] != is_lower[(q + 1) % 3]:
                    edge = intersect(a, b)
                    polygon.append(edge + int(side_is_lower))
                    if not side_is_lower:
                        split.append(edge)
            triangles.extend((polygon[0], polygon[i], polygon[i + 1]) for i in range(1, len(polygon) - 1))
        a, b = sorted(split, key=lambda i: points[i][0])
        if max(lip_width(*points[a][[0, 2]]), lip_width(*points[b][[0, 2]])) > 1e-6:
            seam_segments.append((a, b))

    if not seam_segments:
        raise ValueError("The lip crease did not intersect the expected mesh")
    points = np.asarray(points)
    lower = np.asarray(lower)
    # Coincident lip rims establish exact contact in the neutral pose.
    return points, np.asarray(triangles), lower, seam_segments


def morphs(positions, lower):
    x, y, z = positions.T
    center = x - .002
    crease = y - seam_height(x)
    mouth = lip_width(x, z)
    lower_lip = mouth * smooth(-.032, -.010, crease)
    upper_lip = mouth * (1 - smooth(.001, .012, crease))
    chin = (1 - smooth(.015, .038, abs(center))) * smooth(.022, .054, z)
    chin *= smooth(.818, .841, y) * (1 - smooth(.854, .866, y))
    jaw = np.zeros_like(positions)
    jaw[:, 1] = np.where(lower, -.015 * lower_lip - .007 * chin, .0024 * upper_lip)
    jaw[:, 2] = np.where(lower, -.004 * lower_lip - .002 * chin, .0007 * upper_lip)

    lips = (1 - smooth(.017, .034, abs(center))) * smooth(.049, .062, z)
    lips *= (1 - smooth(.003, .018, abs(crease)))
    pucker = np.zeros_like(positions)
    pucker[:, 0] = -.3 * center * lips
    pucker[:, 2] = .005 * lips

    result = {"jawOpen": jaw, "mouthPucker": pucker}
    for name, direction in (("Left", 1), ("Right", -1)):
        corner = np.exp(-((center - direction * .018) / .011)**2) * lips
        smile = np.zeros_like(positions)
        smile[:, 0] = direction * .004 * corner
        smile[:, 1] = .0055 * corner
        result["mouthSmile" + name] = smile

    # The original has textured eyes rather than independent eyeballs or lids.
    # A small localized eyelid squeeze avoids collapsing the baked eye texture.
    for name, eye_x in (("Left", .022), ("Right", -.017)):
        eye = (1 - smooth(.006, .017, abs(x - eye_x))) * smooth(.042, .06, z)
        lid = y - .906
        eye *= 1 - smooth(.004, .014, abs(lid))
        blink = np.zeros_like(positions)
        blink[:, 1] = -np.clip(lid, -.006, .007) * .72 * eye
        result["eyeBlink" + name] = blink

    funnel = pucker * .75
    funnel[:, 1] += np.where(lower, -.003 * lower_lip, .0018 * upper_lip)
    result["mouthFunnel"] = funnel
    return result


def geometric_normals(points, triangles, low, groups):
    p = points[triangles]
    normals = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
    sums = np.zeros((int(groups.max()) + 1, 3))
    for column in triangles.T:
        np.add.at(sums, groups[column], normals)
    fitted = unit(sums[groups])
    return np.where(np.linalg.norm(fitted, axis=1)[:, None] > 0, fitted, low)


def lining(points, seams, shapes):
    vertices = []
    triangles = []
    sources = []
    for a, b in seams:
        if points[b, 0] - points[a, 0] <= 1e-7:
            continue
        offset = len(vertices)
        for top, low, u in ((a, a + 1, 0), (b, b + 1, 1)):
            for index, v in ((top, 0), (low, 1)):
                x, y, z = points[index, :3]
                # Use the matching lip's deformation for each boundary.
                vertices.append([x, y, z - .0018, 0, 0, 1, u, v])
                sources.append(index)
        triangles.extend(((offset + 1, offset + 3, offset + 2),
                          (offset + 1, offset + 2, offset)))
    return np.asarray(vertices), np.asarray(triangles), {name: delta[sources] for name, delta in shapes.items()}


def add_primitive(glb, vertices, triangles, shapes, normals, material):
    result = {
        "mode": 4, "material": material,
        "indices": glb.add_accessor(triangles.ravel(), "<u4", "SCALAR", 34963),
        "attributes": {
            "POSITION": glb.add_accessor(vertices[:, :3], "<f4", "VEC3", 34962, bounds=True),
            "NORMAL": glb.add_accessor(vertices[:, 3:6], "<f4", "VEC3", 34962),
            "TEXCOORD_0": glb.add_accessor(vertices[:, 6:], "<f4", "VEC2", 34962),
        },
        "targets": [],
    }
    for channel in CHANNELS:
        delta = glb.add_accessor(shapes[channel], "<f4", "VEC3", 34962, bounds=True)
        target = {"POSITION": delta}
        if normals is not None:
            target["NORMAL"] = glb.add_accessor(normals[channel], "<f4", "VEC3", 34962)
        result["targets"].append(target)
    return result


def rig(source, include_lining=True):
    digest = hashlib.sha256(source).hexdigest()
    if digest != SOURCE_HASH:
        raise ValueError("This source differs from the Edrin Vale GLB used to calibrate the lip and face landmarks")
    glb = Glb(source)
    glb.resize_images(2048)
    document = glb.document
    mesh = document["meshes"][0]
    primitive = mesh["primitives"][0]
    vertices = np.concatenate([glb.accessor(primitive["attributes"][name]) for name in
                               ("POSITION", "NORMAL", "TEXCOORD_0")], axis=1).astype(np.float64)
    triangles = glb.accessor(primitive["indices"]).reshape(-1, 3)
    vertices, triangles, lower, seams = split_lips(vertices, triangles)
    points = vertices[:, :3]
    original_normals = unit(vertices[:, 3:6])
    shapes = morphs(points, lower)
    _, groups = np.unique(np.column_stack((np.round(points, 7), lower)), axis=0, return_inverse=True)
    surface = geometric_normals(points, triangles, original_normals, groups)
    normals = {}
    for name, delta in shapes.items():
        posed = geometric_normals(points + delta, triangles, original_normals, groups)
        normals[name] = unit(original_normals + posed - surface) - original_normals

    inside_vertices, inside_triangles, inside_shapes = lining(vertices, seams, shapes)
    inside_material = len(document["materials"])
    document["materials"].append({
        "name": "Mouth interior", "doubleSided": True,
        "pbrMetallicRoughness": {"baseColorFactor": [.024, .007, .009, 1],
                                 "metallicFactor": 0, "roughnessFactor": .94},
    })
    mesh["name"] = "Edrin Vale"
    mesh["primitives"] = [
        add_primitive(glb, vertices, triangles, shapes, normals, primitive["material"]),
    ]
    if include_lining:
        mesh["primitives"].append(add_primitive(glb, inside_vertices, inside_triangles, inside_shapes, None, inside_material))
    mesh["extras"] = {"targetNames": list(CHANNELS), "sourceSha256": digest}
    mesh["weights"] = [0.0] * len(CHANNELS)
    document["nodes"][0]["name"] = "EdrinVale"
    document["asset"]["generator"] = "WebEngine Edrin Vale facial preparation"
    return glb.encode()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=Path("assets/facial-demo/EdrinVale.glb"))
    parser.add_argument("--output", type=Path, default=Path("assets/facial-demo/EdrinVale.face.glb"))
    parser.add_argument("--blender", default=shutil.which("blender") or "C:/Program Files/Blender Foundation/Blender 3.5/blender.exe")
    parser.add_argument("--evidence", type=Path, default=Path("build/edrin-mouth"))
    args = parser.parse_args()
    if args.source.resolve() == args.output.resolve():
        parser.error("the output must be a separate derived file")
    if not Path(args.blender).is_file():
        parser.error("Blender was not found. Pass --blender with the executable path.")
    args.evidence.mkdir(parents=True, exist_ok=True)
    skin = args.evidence / "skin.glb"
    skin.write_bytes(rig(args.source.read_bytes(), include_lining=False))
    # Stage authoring outputs before publishing a successfully rendered rig.
    with tempfile.TemporaryDirectory(dir=args.evidence) as temporary:
        staged = Path(temporary) / args.output.name
        subprocess.run([args.blender, "--background", "--python-exit-code", "1", "--python",
                        str(Path(__file__).with_name("edrin_mouth_blender.py")), "--",
                        "--skin", str(skin.resolve()), "--output", str(staged.resolve()),
                        "--blend", str(staged.with_suffix(".blend").resolve()),
                        "--evidence", str(args.evidence.resolve())], check=True)
        os.replace(staged, args.output)
        os.replace(staged.with_suffix(".blend"), args.output.with_suffix(".blend"))
    print(f"Wrote {args.output} and {args.output.with_suffix('.blend')}")


if __name__ == "__main__":
    main()
