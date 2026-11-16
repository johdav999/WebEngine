"""Create a synthetic diagnostic head package, not a MetaHuman likeness asset.

Requires DNA and surface JSON emitted by metahuman_fixture. The JSON describes
the *decoded* head positions/index order, so hair attachments match the runtime.
Usage: python tools/metahuman/create_fixture_package.py fixture.dna fixture.surface.json fixture.wemh
"""
import argparse
import json
import math
from pathlib import Path
import struct
import zlib

from pack import pack


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def mul(a, s):
    return tuple(x * s for x in a)


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def unit(v):
    length = math.sqrt(dot(v, v))
    if length < 1e-9:
        raise ValueError("Degenerate fixture frame")
    return mul(v, 1 / length)


def hair_texture():
    width, height = 64, 128
    scanlines = bytearray()
    for y in range(height):
        scanlines.append(0)
        for x in range(width):
            phase = x + 1.5 * math.sin(y * .025)
            strand = .5 + .5 * math.cos(phase * math.pi / 4)
            tip = min(1, (height - y) / 18)
            alpha = int(255 * strand * tip)
            scanlines.extend((48, 24, 12, alpha))
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(scanlines)) + chunk(b"IEND", b"")


def card_glb(positions, normals, uv, indices):
    binary = bytearray()
    views = []
    def buffer(data):
        while len(binary) % 4:
            binary.append(0)
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data)})
        binary.extend(data)
        return len(views) - 1
    buffer(b"".join(struct.pack("<3f", *p) for p in positions))
    buffer(b"".join(struct.pack("<3f", *p) for p in normals))
    buffer(b"".join(struct.pack("<2f", *p) for p in uv))
    buffer(struct.pack(f"<{len(indices)}I", *indices))
    image = buffer(hair_texture())
    doc = {
        "asset": {"version": "2.0", "generator": "WebEngine synthetic MetaHuman acceptance fixture"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "buffers": [{"byteLength": len(binary)}], "bufferViews": views,
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": len(positions), "type": "VEC3", "min": [min(p[i] for p in positions) for i in range(3)], "max": [max(p[i] for p in positions) for i in range(3)]},
            {"bufferView": 1, "componentType": 5126, "count": len(positions), "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": len(positions), "type": "VEC2"},
            {"bufferView": 3, "componentType": 5125, "count": len(indices), "type": "SCALAR"},
        ],
        "images": [{"bufferView": image, "mimeType": "image/png"}],
        "textures": [{"source": 0}],
        "materials": [{"name": "Synthetic masked hair cards", "alphaMode": "MASK", "alphaCutoff": .4, "doubleSided": True, "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "roughnessFactor": .55, "metallicFactor": 0}}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": 0}]}],
    }
    encoded = json.dumps(doc, separators=(",", ":")).encode()
    encoded += b" " * (-len(encoded) % 4)
    binary.extend(b"\0" * (-len(binary) % 4))
    length = 28 + len(encoded) + len(binary)
    return struct.pack("<III", 0x46546C67, 2, length) + struct.pack("<II", len(encoded), 0x4E4F534A) + encoded + struct.pack("<II", len(binary), 0x004E4942) + binary


def build(dna_path, surface_path, output):
    surface = json.loads(surface_path.read_text(encoding="utf-8"))
    vertices, indices = surface["positions"], surface["indices"]
    if len(indices) % 3 or not vertices or not indices:
        raise ValueError("Expected decoded triangular head surface")
    triangles = []
    for first in range(0, len(indices), 3):
        a, b, c = (vertices[i] for i in indices[first:first + 3])
        normal = cross(sub(b, a), sub(c, a))
        if dot(normal, normal) < 1e-16:
            continue
        center = mul(add(add(a, b), c), 1 / 3)
        triangles.append((first // 3, center, unit(normal)))
    if not triangles:
        raise ValueError("Fixture has no nondegenerate triangles")
    output.parent.mkdir(parents=True, exist_ok=True)
    dna_name = "synthetic.head.dna"
    dna_bytes = dna_path.read_bytes()
    (output.parent / dna_name).write_bytes(dna_bytes)
    regions = {
        "scalp": ([(.085 * math.cos(a), 1.69 + .035 * math.sin(a), .05 * math.sin(a)) for a in [i * math.pi / 14 for i in range(28)]], .012, .055),
        "beard": ([(x * .012, 1.51 + .008 * abs(x), .06) for x in range(-5, 6)], .012, .035),
        "moustache": ([(x * .009, 1.585, .09) for x in range(-4, 5)], .01, .012),
        "eyebrows": ([(side * .035 + x * .009, 1.665, .075) for side in (-1, 1) for x in range(-2, 3)], .01, .008),
    }
    hair = []
    for name, (targets, width, length) in regions.items():
        positions, normals, uv, card_indices, bindings, root_positions = [], [], [], [], [], []
        for target in targets:
            triangle, center, normal = min(triangles, key=lambda t: dot(sub(t[1], target), sub(t[1], target)))
            # Ensure an outward-facing fixture frame even if authoring winding differs.
            if dot(normal, sub(center, (0, 1.6, 0))) < 0:
                normal = mul(normal, -1)
            down = sub((0, -1, 0), mul(normal, dot((0, -1, 0), normal)))
            if dot(down, down) < .01:
                down = sub((0, 0, 1), mul(normal, dot((0, 0, 1), normal)))
            down = unit(down)
            side = unit(cross(down, normal))
            base = add(center, mul(normal, .003))
            tip = add(add(base, mul(down, length)), mul(normal, .004))
            first = len(positions)
            positions.extend((add(base, mul(side, -width / 2)), add(base, mul(side, width / 2)), add(tip, mul(side, width / 2)), add(tip, mul(side, -width / 2))))
            normals.extend([normal] * 4)
            uv.extend(((0, 0), (1, 0), (1, 1), (0, 1)))
            card_indices.extend((first, first + 1, first + 2, first, first + 2, first + 3))
            bindings.extend([(triangle, (1 / 3, 1 / 3, 1 / 3))] * 4)
            root_positions.extend([center] * 4)
        glb_name, bind_name = f"synthetic.{name}.glb", f"synthetic.{name}.bind"
        (output.parent / glb_name).write_bytes(card_glb(positions, normals, uv, card_indices))
        data = b"WEHB0001" + struct.pack("<I", len(bindings))
        data += b"".join(struct.pack("<I3f", triangle, *bary) for triangle, bary in bindings)
        (output.parent / bind_name).write_bytes(data)
        (output.parent / f"synthetic.{name}.roots.json").write_text(json.dumps(root_positions), encoding="utf-8")
        hair.append({"name": name, "surface": surface.get("mesh", "head"), "glb": glb_name, "bindings": bind_name})
    controls = surface.get("rawControls", ["jawOpen", "mouthSmileLeft", "mouthSmileRight", "eyeBlinkLeft", "eyeBlinkRight"])
    mesh_names = surface.get("meshNames", [surface.get("mesh", "head"), "eyeLeft", "eyeRight"])
    materials = []
    for name in mesh_names:
        material = {"mesh": name, "roughness": .5, "baseColor": [.55, .29, .18], "subsurface": .15}
        if "eye" in name.lower():
            material.update(baseColor=[.9, .9, .85], roughness=.15, subsurface=0)
        if "pupil" in name.lower():
            material.update(baseColor=[.01, .015, .02], roughness=.1, subsurface=0)
        materials.append(material)
    manifest = {"version": 1, "name": "Synthetic DNA diagnostic head (not a MetaHuman likeness)", "dna": dna_name, "lod": 0,
                "controls": [{"source": name[0].upper() + name[1:], "target": name} for name in controls],
                "materials": materials, "hair": hair,
                "gaze": {"leftEye": [.035, 1.63, .075], "rightEye": [-.035, 1.63, .075], "forward": [0, 0, 1], "up": [0, 1, 0], "right": [1, 0, 0]}}
    manifest_path = output.with_suffix(".json")
    manifest_path.write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    return pack(manifest_path, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dna", type=Path)
    parser.add_argument("surface", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    print(f"Created synthetic diagnostic package: {build(args.dna, args.surface, args.output)} bytes")
