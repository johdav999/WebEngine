"""Run with blender --background --factory-startup --python-exit-code 1 --python tests/blender_lightmap_bake.py."""

import json
import math
import struct
import sys
import tempfile
from pathlib import Path

import bpy
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from bake_lightmaps import bake


def make_corner():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.mesh.primitive_plane_add(size=4)
    floor = bpy.context.object
    floor.name = "Floor"
    material = bpy.data.materials.new("White tile")
    material.use_nodes = True
    nodes = material.node_tree.nodes
    tile = bpy.data.images.new("Tile", width=2, height=2)
    tile.pixels = [.8, .8, .8, 1] * 4
    tile.pack()
    texture = nodes.new("ShaderNodeTexImage")
    texture.image = tile
    material.node_tree.links.new(texture.outputs["Color"], nodes["Principled BSDF"].inputs["Base Color"])
    floor.data.materials.append(material)

    other = floor.copy()
    bpy.context.scene.collection.objects.link(other)
    other.name = "Second floor"
    other.location.x = 4
    other.material_slots[0].link = "OBJECT"
    other.material_slots[0].material = material
    other.hide_select = True

    bpy.ops.mesh.primitive_plane_add(size=4, location=(-2, 0, 2), rotation=(0, math.pi / 2, 0))
    wall = bpy.context.object
    red = bpy.data.materials.new("Red plaster")
    red.use_nodes = True
    red.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (.9, .015, .015, 1)
    wall.data.materials.append(red)
    bpy.ops.object.light_add(type="POINT", location=(-.65, 0, 1.2))
    bpy.context.object.data.energy = 140
    return floor, other, wall


def source_state(floor, other):
    scene = bpy.context.scene
    uv = floor.data.uv_layers.active
    return (floor.data, other.data, floor.material_slots[0].material, other.material_slots[0].material,
            other.material_slots[0].link, other.hide_select, len(floor.data.uv_layers),
            tuple(tuple(loop.uv) for loop in uv.data), bpy.context.view_layer.objects.active,
            frozenset(bpy.context.selected_objects), scene.render.engine, scene.cycles.samples,
            scene.render.bake.use_selected_to_active, scene.render.bake.use_clear,
            frozenset(bpy.data.meshes), frozenset(bpy.data.materials), frozenset(bpy.data.images))


def read_lightmaps(output, floor_names):
    raw = output.read_bytes()
    json_length = struct.unpack_from("<I", raw, 12)[0]
    document = json.loads(raw[20:20 + json_length])
    binary_start = 28 + json_length
    maps = {}
    for node in document["nodes"]:
        if node.get("name") not in floor_names:
            continue
        primitive, = document["meshes"][node["mesh"]]["primitives"]
        material = document["materials"][primitive["material"]]
        base = material["pbrMetallicRoughness"]["baseColorTexture"]
        atlas = material["emissiveTexture"]
        assert base.get("texCoord", 0) == 0 and atlas["texCoord"] == 1, "Overwritten paint UVs or wrong lightmap UVs"
        assert {"TEXCOORD_0", "TEXCOORD_1"} <= primitive["attributes"].keys()
        image_id = document["textures"][atlas["index"]]["source"]
        view = document["bufferViews"][document["images"][image_id]["bufferView"]]
        start = binary_start + view.get("byteOffset", 0)
        maps[node["name"]] = (image_id, raw[start:start + view["byteLength"]])
    assert set(maps) == floor_names, "Missing baked receiver"
    assert len({image_id for image_id, _ in maps.values()}) == len(maps), "Objects shared a lightmap texture"
    return maps


def mean_linear_rgb(png, directory):
    path = directory / "sample.png"
    path.write_bytes(png)
    image = bpy.data.images.load(str(path))
    try:
        pixels = np.empty(len(image.pixels), dtype=np.float32)
        image.pixels.foreach_get(pixels)
        return pixels.reshape(-1, 4)[:, :3].mean(axis=0)
    finally:
        bpy.data.images.remove(image)


def test_bake(directory):
    floor, other, wall = make_corner()
    scene = bpy.context.scene
    scene.render.bake.use_selected_to_active = True
    scene.render.bake.use_clear = False
    initial_state = source_state(floor, other)
    names = {floor.name, other.name}
    output = directory / "corner.glb"
    bake(output, size=32, samples=16, bounces=3)
    assert source_state(floor, other) == initial_state, "Baking changed the source scene"
    valid_bytes = output.read_bytes()
    with_wall = mean_linear_rgb(read_lightmaps(output, names)[floor.name][1], directory)

    modifier = other.modifiers.new("Unapplied geometry", "SUBSURF")
    try:
        bake(output, size=32, samples=16, bounces=3)
    except ValueError as error:
        assert "Apply modifiers" in str(error), str(error)
    else:
        raise AssertionError("Unsupported geometry was accepted")
    assert output.read_bytes() == valid_bytes, "Failed bake replaced the previous output"
    assert source_state(floor, other) == initial_state, "Failed bake changed the source scene"
    other.modifiers.remove(modifier)

    wall.hide_render = True
    bake(output, size=32, samples=16, bounces=3)
    control = mean_linear_rgb(read_lightmaps(output, names)[floor.name][1], directory)
    red, green, blue = with_wall - control
    assert red > .025 and red > 3 * max(green, blue), f"Missing diffuse color transfer: {with_wall} vs {control}"
    print(f"Lightmap bake passed. Mean linear floor RGB with red wall {with_wall}, without wall {control}.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        test_bake(Path(directory))
