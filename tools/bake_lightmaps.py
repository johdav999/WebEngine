"""Bake static diffuse bounce from the open Blender scene into a WebEngine GLB."""

import argparse
import json
import os
import struct
import sys
import tempfile
from contextlib import contextmanager
from pathlib import Path

import bpy
import numpy as np


def principled(material):
    if not material.use_nodes:
        material.use_nodes = True
        shader = material.node_tree.nodes.get("Principled BSDF")
        if shader:
            shader.inputs["Base Color"].default_value = material.diffuse_color
            shader.inputs["Metallic"].default_value = material.metallic
            shader.inputs["Roughness"].default_value = material.roughness
    tree = material.node_tree
    output = tree.get_output_node("CYCLES")
    if output and output.inputs["Surface"].is_linked:
        shader = output.inputs["Surface"].links[0].from_node
        if shader.type == "BSDF_PRINCIPLED":
            return shader
    raise ValueError(f"{material.name} needs a Principled BSDF connected to Surface")


def select(obj):
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj


@contextmanager
def temporary_bake_state(scene, objects):
    """Keep source meshes, per-object slot overrides and scene settings intact."""
    if bpy.context.mode != "OBJECT":
        raise ValueError("Switch to Object Mode before baking the static scene")
    originals = [
        (obj, obj.data, [(slot.slot_index, slot.material) for slot in obj.material_slots if slot.link == "OBJECT"],
         obj.hide_select)
        for obj in objects
    ]
    selection = list(bpy.context.selected_objects)
    view_layer = bpy.context.view_layer
    active = view_layer.objects.active
    engine = scene.render.engine
    cycles = scene.cycles
    settings = (cycles.samples, cycles.max_bounces, cycles.diffuse_bounces, cycles.use_denoising)
    # The baker and glTF exporter create transient images, meshes and materials.
    # Identify them by identity so pre-existing orphan data blocks survive.
    def resources():
        return set(bpy.data.images) | set(bpy.data.meshes) | set(bpy.data.materials)

    original_resources = resources()
    try:
        for obj in objects:
            obj.hide_select = False
        yield
    finally:
        for obj, mesh, overrides, _ in originals:
            obj.data = mesh
            for index, material in overrides:
                slot = obj.material_slots[index]
                slot.link = "OBJECT"
                slot.material = material
        cycles.samples, cycles.max_bounces, cycles.diffuse_bounces, cycles.use_denoising = settings
        scene.render.engine = engine
        bpy.ops.object.select_all(action="DESELECT")
        for obj in selection:
            obj.select_set(True)
        view_layer.objects.active = active
        for obj, _, _, hide_select in originals:
            obj.hide_select = hide_select
        created = resources() - original_resources
        if created:
            bpy.data.batch_remove(ids=created)


def prepare(obj, size):
    if obj.modifiers or obj.data.shape_keys or obj.animation_data:
        raise ValueError(f"Apply modifiers and freeze animated geometry on {obj.name} before baking")
    obj.data = obj.data.copy()
    if not obj.data.polygons:
        raise ValueError(f"Empty receiver {obj.name}")
    if not obj.data.materials:
        obj.data.materials.append(bpy.data.materials.new(obj.name))
    materials = []
    for slot in obj.material_slots:
        if slot.material is None:
            raise ValueError(f"Empty material slot on {obj.name}")
        material = slot.material.copy()
        # glTF resolves named UVs against meshes that own this material. Object
        # overrides therefore need a data slot on the private receiver mesh.
        slot.link = "DATA"
        slot.material = material
        principled(material)
        materials.append(material)
    mesh = obj.data
    original = next((uv.name for uv in mesh.uv_layers if uv.active_render), None)
    atlas = mesh.uv_layers.new(name="Baked diffuse UV")
    if atlas is None:
        raise ValueError(f"{obj.name} needs a free UV layer for its lightmap")
    atlas_name = atlas.name
    mesh.uv_layers.active = atlas
    select(obj)
    bpy.ops.object.mode_set(mode="EDIT")
    try:
        bpy.ops.mesh.select_all(action="SELECT")
        bpy.ops.uv.smart_project(island_margin=min(.2, 4 / size), scale_to_bounds=True)
    finally:
        bpy.ops.object.mode_set(mode="OBJECT")
    if original:
        mesh.uv_layers[original].active_render = True
    return obj, materials, atlas_name


def capture(receiver, size, kind, contributions=None):
    obj, materials, atlas = receiver
    select(obj)
    target = bpy.data.images.new(f"{obj.name} {kind}", width=size, height=size, float_buffer=True)
    targets = []
    try:
        for material in materials:
            nodes = material.node_tree.nodes
            node = nodes.new("ShaderNodeTexImage")
            node.image = target
            nodes.active = node
            targets.append((nodes, node))
        options = {"pass_filter": contributions} if contributions else {}
        result = bpy.ops.object.bake(type=kind, uv_layer=atlas, margin=min(4, size // 8),
                                     use_selected_to_active=False, use_clear=True, target="IMAGE_TEXTURES", **options)
        if "FINISHED" not in result:
            raise RuntimeError(f"{kind} bake failed for {obj.name}")
        pixels = np.empty(size * size * 4, dtype=np.float32)
        target.pixels.foreach_get(pixels)
        return pixels.reshape(-1, 4)[:, :3].copy()
    finally:
        for nodes, node in targets:
            nodes.remove(node)
        bpy.data.images.remove(target)


def attach(receiver, rgb, size, directory, index):
    obj, materials, atlas = receiver
    if not np.isfinite(rgb).all():
        raise ValueError(f"Nonfinite bake on {obj.name}")
    strength = max(1.0, float(rgb.max()))
    pixels = np.ones((size * size, 4), dtype=np.float32)
    pixels[:, :3] = np.maximum(rgb, 0) / strength
    # Write scene-linear samples as an sRGB PNG, bypassing the scene view transform.
    from zlib import compress, crc32
    def chunk(tag, payload):
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc32(tag + payload))
    linear = pixels[:, :3]
    srgb = np.where(linear <= .0031308, linear * 12.92, 1.055 * linear ** (1 / 2.4) - .055)
    rows = np.rint(srgb * 255).astype(np.uint8).reshape(size, size * 3)[::-1]
    path = directory / f"lightmap-{index}.png"
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", compress(b"".join(b"\0" + row.tobytes() for row in rows))) + chunk(b"IEND", b""))
    image = bpy.data.images.load(str(path))
    for material in materials:
        shader = principled(material)
        tree = material.node_tree
        texture = tree.nodes.new("ShaderNodeTexImage")
        texture.image = image
        texture.extension = "EXTEND"
        uv = tree.nodes.new("ShaderNodeUVMap")
        uv.uv_map = atlas
        tree.links.new(uv.outputs["UV"], texture.inputs["Vector"])
        socket = shader.inputs.get("Emission Color") or shader.inputs["Emission"]
        tree.links.new(texture.outputs["Color"], socket)
        amount = shader.inputs["Emission Strength"]
        for link in list(amount.links):
            tree.links.remove(link)
        amount.default_value = strength


def validate_export(candidate, receivers):
    with candidate.open("rb") as stream:
        magic, version, total = struct.unpack("<4sII", stream.read(12))
        length, tag = struct.unpack("<I4s", stream.read(8))
        if magic != b"glTF" or version != 2 or total != candidate.stat().st_size or tag != b"JSON":
            raise ValueError("Invalid GLB output")
        document = json.loads(stream.read(length))
    nodes = {node.get("name"): node for node in document["nodes"] if "mesh" in node}
    for obj, _, atlas in receivers:
        if obj.name not in nodes:
            raise ValueError(f"Exporter dropped receiver {obj.name}")
        mesh = document["meshes"][nodes[obj.name]["mesh"]]
        uv_index = obj.data.uv_layers.find(atlas)
        for primitive in mesh["primitives"]:
            material = document["materials"][primitive["material"]]
            lightmap = material.get("emissiveTexture")
            if (not lightmap or lightmap.get("texCoord", 0) != uv_index
                    or f"TEXCOORD_{uv_index}" not in primitive["attributes"]):
                raise ValueError(f"Exporter dropped the lightmap or its UV set on {obj.name}")


def export_bake(scene, objects, size, samples, bounces, directory):
    scene.render.engine = "CYCLES"
    scene.cycles.samples = samples
    scene.cycles.max_bounces = scene.cycles.diffuse_bounces = bounces
    scene.cycles.use_denoising = False
    receivers = [prepare(obj, size) for obj in objects]
    # Keep all original emitters intact until every receiver has been traced.
    for index, receiver in enumerate(receivers):
        # Cycles 3.5 can return black for its indirect-only diffuse pass.
        # Identical seed, UV, margins and samples keep both estimates aligned.
        total = capture(receiver, size, "DIFFUSE", {"DIRECT", "INDIRECT", "COLOR"})
        direct = capture(receiver, size, "DIFFUSE", {"DIRECT", "COLOR"})
        light = np.maximum(total - direct, 0) + capture(receiver, size, "EMIT")
        np.save(directory / f"{index}.npy", light)
    for index, receiver in enumerate(receivers):
        attach(receiver, np.load(directory / f"{index}.npy"), size, directory, index)
    bpy.ops.object.select_all(action="DESELECT")
    for obj in objects:
        obj.select_set(True)
    candidate = directory / "scene.glb"
    bpy.ops.export_scene.gltf(filepath=str(candidate), export_format="GLB", use_selection=True,
                              export_animations=False, export_current_frame=True,
                              export_cameras=False, export_lights=False)
    validate_export(candidate, receivers)
    return candidate


def bake(output, size, samples, bounces):
    if output.suffix.lower() != ".glb" or size < 16 or size > 4096 or size & (size - 1):
        raise ValueError("Use a .glb output and a power-of-two map size from 16 to 4096")
    if not 1 <= samples <= 4096 or not 1 <= bounces <= 16:
        raise ValueError("Samples must be 1–4096 and bounces 1–16")
    scene = bpy.context.scene
    objects = [obj for obj in bpy.context.view_layer.objects if obj.type == "MESH" and obj.visible_get() and not obj.hide_render]
    if not objects:
        raise ValueError("Scene has no visible static meshes")
    if any(obj.library for obj in objects):
        raise ValueError("Make externally linked receiver objects local before baking")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temporary:
        with temporary_bake_state(scene, objects):
            candidate = export_bake(scene, objects, size, samples, bounces, Path(temporary))
        os.replace(candidate, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--size", type=int, default=256)
    parser.add_argument("--samples", type=int, default=32)
    parser.add_argument("--bounces", type=int, default=3)
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    bake(args.output.resolve(), args.size, args.samples, args.bounces)
