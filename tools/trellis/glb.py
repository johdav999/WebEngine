"""Inspect the textured static GLB profile emitted by trellis.cpp."""

from __future__ import annotations

import json
import math
import struct
from pathlib import Path


PNG = b"\x89PNG\r\n\x1a\n"
JPEG = b"\xff\xd8\xff"
# Keep the generated profile within the default GlbImportOptions limits.
MAX_GLB_BYTES = 32 * 1024 * 1024
# Standalone masters can retain larger embedded PNG maps.
MAX_STANDALONE_GLB_BYTES = 128 * 1024 * 1024
MAX_VERTICES = 1_000_000
MAX_TEXTURE_BYTES = 128 * 1024 * 1024
MAX_JSON_BYTES = 1024 * 1024


def require(condition: bool, message: str) -> None:
    if not condition:
        raise ValueError(message)


def integer(value: object, minimum: int, maximum: int, field: str) -> int:
    require(type(value) is int and minimum <= value <= maximum, f"invalid {field}")
    return value


def image_size(data: bytes, mime: str) -> tuple[int, int]:
    if mime == "image/png" and data.startswith(PNG):
        require(len(data) >= 24 and data[8:16] == b"\x00\x00\x00\x0dIHDR", "invalid PNG header")
        return struct.unpack_from(">II", data, 16)
    if mime == "image/jpeg" and data.startswith(JPEG):
        # SOF carries the dimensions. A valid JPEG has this before scan data.
        cursor = 2
        while cursor + 4 < len(data) and data[cursor] == 0xff:
            while cursor + 1 < len(data) and data[cursor + 1] == 0xff:
                cursor += 1
            marker = data[cursor + 1]
            cursor += 2
            if marker in (0xd9, 0xda) or cursor + 2 > len(data):
                break
            size, = struct.unpack_from(">H", data, cursor)
            if size < 2 or cursor + size > len(data):
                break
            if marker in (0xc0, 0xc1, 0xc2) and size >= 8:
                height, width = struct.unpack_from(">HH", data, cursor + 3)
                return width, height
            cursor += size
        raise ValueError("invalid or unsupported JPEG header")
    raise ValueError("expected PNG or JPEG image data")


def _item(records: list, index: object, field: str) -> dict:
    value = records[integer(index, 0, len(records) - 1, field)]
    require(isinstance(value, dict), f"invalid {field} record")
    return value


def _records(doc: dict, field: str) -> list:
    records = doc.get(field)
    require(isinstance(records, list) and bool(records), f"expected nonempty {field}")
    return records


def _geometry(stream, base: int, doc: dict, spans: list, textures: list, face_limit: int) -> dict:
    accessors = _records(doc, "accessors")
    materials = _records(doc, "materials")
    meshes = _records(doc, "meshes")
    nodes = _records(doc, "nodes")
    scenes = _records(doc, "scenes")
    require(len(meshes) == len(nodes) == len(scenes) == 1 and doc.get("scene", 0) == 0,
            "expected one standalone static mesh")
    require(_item(nodes, 0, "node") == {"mesh": 0} and _item(scenes, 0, "scene").get("nodes") == [0],
            "expected one untransformed mesh node")
    primitives = _records(_item(meshes, 0, "mesh"), "primitives")
    require(len(primitives) == 1, "expected one mesh primitive")
    primitive = _item(primitives, 0, "primitive")
    require(primitive.get("mode", 4) == 4 and not primitive.get("targets"),
            "expected a static triangle primitive")
    attributes = primitive.get("attributes")
    require(isinstance(attributes, dict), "missing primitive attributes")

    def read_accessor(index: object, kind: str, components: dict, limit: int) -> tuple[int, str, bytes]:
        accessor = _item(accessors, index, "accessor")
        component = accessor.get("componentType")
        require(accessor.get("type") == kind and type(component) is int and component in components
                and not accessor.get("sparse") and not accessor.get("normalized"),
                f"unsupported {kind} accessor")
        fmt = components[component]
        step = struct.calcsize(fmt)
        count = integer(accessor.get("count"), 1, limit, "accessor count")
        offset, length, stride = spans[integer(accessor.get("bufferView"), 0, len(spans) - 1, "accessor buffer view")]
        start = integer(accessor.get("byteOffset", 0), 0, length, "accessor offset")
        require(stride in (0, step) and start + count * step <= length, "accessor exceeds its packed buffer view")
        stream.seek(base + offset + start)
        return count, fmt, stream.read(count * step)

    index_count, fmt, indices = read_accessor(primitive.get("indices"), "SCALAR",
                                              {5121: "<B", 5123: "<H", 5125: "<I"}, 3_000_000)
    require(index_count % 3 == 0, "incomplete triangle index data")
    triangles = index_count // 3
    require(triangles <= face_limit, f"GLB has {triangles} triangles and exceeds the {face_limit}-triangle budget")
    vertices, fmt_pos, positions = read_accessor(attributes.get("POSITION"), "VEC3", {5126: "<3f"},
                                                 min(index_count, MAX_VERTICES))
    uv_count, fmt_uv, uvs = read_accessor(attributes.get("TEXCOORD_0"), "VEC2", {5126: "<2f"}, vertices)
    require(uv_count == vertices, "UV count differs from position count")
    require(all(index < vertices for (index,) in struct.iter_unpack(fmt, indices)), "triangle index outside mesh")
    minimum, maximum = [math.inf] * 3, [-math.inf] * 3
    for values in struct.iter_unpack(fmt_pos, positions):
        require(all(math.isfinite(value) for value in values), "non-finite position")
        for axis, value in enumerate(values):
            minimum[axis] = min(minimum[axis], value)
            maximum[axis] = max(maximum[axis], value)
    require(vertices >= 3 and sum(a < b for a, b in zip(minimum, maximum)) >= 2, "degenerate mesh bounds")
    require(all(math.isfinite(u) and math.isfinite(v) for u, v in struct.iter_unpack(fmt_uv, uvs)),
            "non-finite UV")
    if "NORMAL" in attributes:
        count, fmt_normal, normals = read_accessor(attributes["NORMAL"], "VEC3", {5126: "<3f"}, vertices)
        require(count == vertices and all(all(map(math.isfinite, n)) for n in struct.iter_unpack(fmt_normal, normals)),
                "invalid normals")

    pbr = _item(materials, primitive.get("material"), "primitive material").get("pbrMetallicRoughness")
    require(isinstance(pbr, dict), "missing metallic-roughness material")
    for slot in ("baseColorTexture", "metallicRoughnessTexture"):
        material_texture = pbr.get(slot)
        require(isinstance(material_texture, dict) and material_texture.get("texCoord", 0) == 0,
                f"missing or unsupported {slot}")
        _item(textures, material_texture.get("index"), slot)

    return {"triangles": triangles, "vertices": vertices, "bounds": {"min": minimum, "max": maximum}}


def inspect(path: Path, *, face_limit: int, atlas_limit: int, standalone: bool = False) -> dict:
    size = path.stat().st_size
    size_limit = MAX_STANDALONE_GLB_BYTES if standalone else MAX_GLB_BYTES
    require(28 <= size <= size_limit, f"GLB outside the allowed file size ({size_limit // (1024 * 1024)} MiB)")
    with path.open("rb") as stream:
        magic, version, total, json_size, json_chunk = struct.unpack("<4sIII4s", stream.read(20))
        require(magic == b"glTF" and version == 2 and total == size, "invalid GLB 2 header")
        require(json_chunk == b"JSON" and 0 < json_size <= min(MAX_JSON_BYTES, size - 28) and json_size % 4 == 0,
                "invalid GLB JSON chunk")
        doc = json.loads(stream.read(json_size).decode("utf-8"))
        require(isinstance(doc, dict), "invalid GLB document")
        asset = doc.get("asset")
        require(isinstance(asset, dict) and asset.get("version") == "2.0"
                and asset.get("minVersion", "2.0") == "2.0", "expected glTF asset version 2.0")
        generator = asset.get("generator")
        require(generator is None or isinstance(generator, str), "invalid GLB generator metadata")
        # The PNG TRELLIS export uses core glTF only. Reject vendor extensions rather
        # than letting an unsupported extension silently drop textures at import.
        require(not doc.get("extensionsRequired") and not doc.get("extensionsUsed"),
                "GLB extensions are outside the static TRELLIS profile (require --webp off)")
        require(not doc.get("animations") and not doc.get("skins"), "expected a static asset")
        bin_size, bin_chunk = struct.unpack("<I4s", stream.read(8))
        require(bin_chunk == b"BIN\0" and bin_size % 4 == 0 and bin_size == size - (28 + json_size),
                "invalid GLB BIN chunk")
        base = stream.tell()
        buffers = _records(doc, "buffers")
        buffer = _item(buffers, 0, "buffer")
        require(len(buffers) == 1 and "uri" not in buffer, "GLB requires one embedded buffer")
        length = integer(buffer.get("byteLength"), max(1, bin_size - 3), bin_size, "embedded buffer length")
        spans = []
        for view in _records(doc, "bufferViews"):
            require(isinstance(view, dict) and view.get("buffer") == 0, "invalid embedded buffer view")
            offset = integer(view.get("byteOffset", 0), 0, length, "buffer view offset")
            count = integer(view.get("byteLength"), 1, length - offset, "buffer view length")
            stride = integer(view.get("byteStride", 0), 0, 252, "buffer view stride")
            spans.append((offset, count, stride))

        images = _records(doc, "images")
        dimensions = []
        decoded_bytes = 0
        for image in images:
            require(isinstance(image, dict) and "uri" not in image, "GLB textures must be embedded")
            offset, count, stride = spans[integer(image.get("bufferView"), 0, len(spans) - 1, "image buffer view")]
            require(stride == 0, "invalid texture buffer stride")
            mime = image.get("mimeType")
            stream.seek(base + offset)
            width, height = image_size(stream.read(count), mime)
            require(0 < width <= atlas_limit and 0 < height <= atlas_limit, "texture exceeds atlas budget")
            decoded_bytes += width * height * 4
            require(decoded_bytes <= MAX_TEXTURE_BYTES, "GLB exceeds decoded texture budget")
            dimensions.append({"width": width, "height": height, "mime": mime})
        textures = _records(doc, "textures")
        for texture in textures:
            require(isinstance(texture, dict), "invalid texture")
            _item(images, texture.get("source"), "texture image")

        geometry = _geometry(stream, base, doc, spans, textures, face_limit)
        return {"bytes": size, **geometry, "textures": dimensions, "generator": generator}
