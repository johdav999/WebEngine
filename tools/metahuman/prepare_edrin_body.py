"""Prepare the skinned body and baked gesture clip for the Gavin Studio demo.

Run from the repository root with Blender in background mode:
blender --background --factory-startup --python tools/metahuman/prepare_edrin_body.py
"""
from math import radians
from pathlib import Path

import bmesh
import bpy
from mathutils import Quaternion, Vector


SOURCE = Path("assets/facial-demo/EdrinVale.glb").resolve()
OUTPUT = Path("assets/metahuman-body/EdrinBody.fbx").resolve()
SCALE = 1.8
SOCKET_HEIGHT = 1.495


def smooth(low, high, value):
    t = max(0.0, min(1.0, (value - low) / (high - low)))
    return t * t * (3.0 - 2.0 * t)


def body_weights(x, _depth, height):
    side = ".L" if x > 0 else ".R"
    x = abs(x)
    # Blend sleeves into the torso across the shoulder and armpit.
    sleeve_line = 0.213 + (1.40 - height) * 0.23
    sleeve = smooth(sleeve_line - 0.035, sleeve_line + 0.040, x)
    sleeve *= smooth(0.70, 0.76, height) * (1.0 - smooth(1.41, 1.50, height))
    forearm = 1.0 - smooth(1.12, 1.22, height)
    hand = 1.0 - smooth(0.91, 0.99, height)
    socket = smooth(1.496, 1.57, height) * (1.0 - smooth(0.075, 0.15, x))
    torso = smooth(1.00, 1.21, height)
    chest = smooth(1.22, 1.39, height)
    leg = 1.0 - smooth(0.56, 0.75, height)
    shin = 1.0 - smooth(0.43, 0.52, height)
    foot = 1.0 - smooth(0.10, 0.19, height)
    trunk = (1.0 - sleeve) * (1.0 - socket) * (1.0 - leg)
    return {
        "Pelvis": trunk * (1.0 - torso),
        "Spine": trunk * torso * (1.0 - chest),
        "Chest": trunk * torso * chest,
        "HeadSocket": (1.0 - sleeve) * socket,
        "UpperArm" + side: sleeve * (1.0 - forearm),
        "Forearm" + side: sleeve * forearm * (1.0 - hand),
        "Hand" + side: sleeve * forearm * hand,
        "Thigh" + side: leg * (1.0 - shin),
        "Shin" + side: leg * shin * (1.0 - foot),
        "Foot" + side: leg * shin * foot,
    }


def neckline_height(x, depth):
    """Cut around the lapels across the front and below the old neck at the back."""
    side = smooth(0.017, 0.093, abs(x))
    back = smooth(-0.020, 0.095, -depth)
    return min(1.529, 1.388 + 0.151 * side + 0.085 * back)


def opening_loop(edges):
    neighbors = {}
    for edge in edges:
        start, end = edge.verts
        neighbors.setdefault(start, []).append(end)
        neighbors.setdefault(end, []).append(start)
    if not neighbors or any(len(values) != 2 for values in neighbors.values()):
        raise ValueError(f"The neckline cut must be closed ({len(neighbors)} vertices)")
    start = next(iter(neighbors))
    loop = [start]
    previous, current = start, neighbors[start][0]
    while current != start and len(loop) <= len(neighbors):
        loop.append(current)
        previous, current = current, next(v for v in neighbors[current] if v != previous)
    if len(loop) != len(neighbors):
        raise ValueError("The neckline cut must have one contour")
    winding = sum(a.co.x * b.co.y - a.co.y * b.co.x
                  for a, b in zip(loop, loop[1:] + loop[:1]))
    return loop if winding > 0 else loop[::-1]


def add_collar(editable, rim, material):
    """Turn the jacket edge into a continuous lined opening with a rolled lip."""
    from math import atan2, cos, sin, tau

    # Preserve boundary order. Distribute the inner oval by perimeter distance
    # so irregular pieces of the lapel never fold back over one another.
    distances = [0.0]
    for a, b in zip(rim, rim[1:] + rim[:1]):
        distances.append(distances[-1] + (a.co - b.co).length)
    start = atan2(rim[0].co.y + 0.013, rim[0].co.x)
    rings = [rim]
    lip_profile = [
        # radius multiplier, height offset, amount of the original jacket edge
        (1.045, -0.003, 0.77),
        (1.045, -0.002, 0.30),
        (1.055, -0.001, 0.0),
        (1.010, 0.000, 0.0),
        (0.978, -0.001, 0.0),
        (0.958, -0.005, 0.0),
        (0.943, -0.017, 0.0),
    ]
    for scale, offset, edge in lip_profile:
        row = []
        for i, vertex in enumerate(rim):
            angle = start + tau * distances[i] / distances[-1]
            crest = 1.484 - 0.004 * sin(angle)
            oval = Vector((0.070 * scale * cos(angle),
                           -0.013 + 0.059 * scale * sin(angle), crest + offset))
            row.append(editable.verts.new(oval.lerp(vertex.co, edge)))
        rings.append(row)

    uv = editable.loops.layers.uv.verify()
    for band, (outer, inner) in enumerate(zip(rings, rings[1:])):
        for i in range(len(rim)):
            n = (i + 1) % len(rim)
            face = editable.faces.new((outer[i], outer[n], inner[n], inner[i]))
            face.material_index = material
            face.smooth = True
            u0, u1 = distances[i] / distances[-1], distances[i+1] / distances[-1]
            for loop, coordinate in zip(face.loops,
                    ((u0, band/len(lip_profile)), (u1, band/7), (u1, (band+1)/len(lip_profile)), (u0, (band+1)/7))):
                loop[uv].uv = coordinate


def collar_material():
    """A muted, warm woven lining made from a small tile baked into the FBX."""
    from math import cos, tau

    material = bpy.data.materials.new("Woven collar lining")
    material.use_nodes = True
    nodes = material.node_tree.nodes
    shader = nodes.get("Principled BSDF")
    shader.inputs["Base Color"].default_value = (1, 1, 1, 1)
    shader.inputs["Roughness"].default_value = 0.91
    image = bpy.data.images.new("Edrin woven collar", width=256, height=64, alpha=False)
    pixels = []
    for y in range(64):
        for x in range(256):
            ridge = cos(tau * x / 4) * cos(tau * y / 2) * 0.09
            twill = cos(tau * (x + 2*y) / 16) * 0.07
            grain = ((x*73 + y*173 + x*y*19) % 37 - 18) * 0.003
            tint = 1.0 + ridge + twill + grain
            pixels.extend((0.26 * tint, 0.207 * tint, 0.166 * tint, 1.0))
    image.pixels.foreach_set(pixels)
    image.filepath_raw = "//EdrinCollarFabric.png"
    image.file_format = "PNG"
    image.pack()
    fabric = nodes.new("ShaderNodeTexImage")
    fabric.image = image
    material.node_tree.links.new(fabric.outputs["Color"], shader.inputs["Base Color"])
    return material


def prepare_mesh():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(SOURCE), merge_vertices=True)
    mesh, = (obj for obj in bpy.context.scene.objects if obj.type == "MESH")
    mesh.name = "Edrin body"
    for material in mesh.data.materials:
        shader = next(node for node in material.node_tree.nodes if node.type == "BSDF_PRINCIPLED")
        # FBX cannot describe the glTF B/G channel split for this packed map.
        for name in ("Metallic", "Roughness", "Normal"):
            socket = shader.inputs[name]
            for link in list(socket.links):
                material.node_tree.links.remove(link)
        shader.inputs["Metallic"].default_value = 0
        shader.inputs["Roughness"].default_value = 0.88
    lining = len(mesh.data.materials)
    mesh.data.materials.append(collar_material())
    editable = bmesh.new()
    editable.from_mesh(mesh.data)
    # The source looks down Blender -Y. Turn it to match Gavin's engine -Z.
    for vertex in editable.verts:
        x, depth, height = mesh.matrix_world @ vertex.co
        vertex.co = (-x * SCALE, -depth * SCALE, height * SCALE)
    bmesh.ops.remove_doubles(editable, verts=list(editable.verts), dist=0.00015)
    for vertex in editable.verts:
        vertex.co.z -= neckline_height(vertex.co.x, vertex.co.y)
    section = bmesh.ops.bisect_plane(
        editable, geom=list(editable.verts) + list(editable.edges) + list(editable.faces),
        dist=0.00001, plane_co=(0, 0, 0), plane_no=(0, 0, 1), clear_outer=True,
    )
    cut_edges = [edge for edge in section["geom_cut"]
                 if isinstance(edge, bmesh.types.BMEdge) and edge.is_boundary]
    for vertex in editable.verts:
        vertex.co.z += neckline_height(vertex.co.x, vertex.co.y)
    rim = opening_loop(cut_edges)
    print(f"Fitting collar to {len(rim)} cut vertices")
    add_collar(editable, rim, lining)
    bmesh.ops.recalc_face_normals(editable, faces=list(editable.faces))
    for face in editable.faces:
        face.smooth = True
    editable.to_mesh(mesh.data)
    editable.free()
    mesh.matrix_world.identity()
    return mesh


def bind(mesh):
    rig_data = bpy.data.armatures.new("Edrin skeleton")
    rig = bpy.data.objects.new("Edrin rig", rig_data)
    bpy.context.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="EDIT")

    def bone(name, start, end, parent=None):
        value = rig_data.edit_bones.new(name)
        value.head, value.tail = start, end
        if parent:
            value.parent = rig_data.edit_bones[parent]
        return value

    bone("Pelvis", (0, 0, 0.90), (0, 0, 1.04))
    bone("Spine", (0, 0, 1.04), (0, 0, 1.24), "Pelvis")
    bone("Chest", (0, 0, 1.24), (0, 0, 1.43), "Spine")
    bone("HeadSocket", (0, 0, SOCKET_HEIGHT), (0, 0, 1.61), "Chest")
    # A small skinned collar region gives HeadSocket a real FBX skin binding.
    for sign, side in ((1, ".L"), (-1, ".R")):
        shoulder = (sign * 0.23, -0.01, 1.40)
        elbow = (sign * 0.337, -0.008, 1.17)
        wrist = (sign * 0.397, 0.012, 0.95)
        bone("UpperArm" + side, shoulder, elbow, "Chest")
        bone("Forearm" + side, elbow, wrist, "UpperArm" + side)
        bone("Hand" + side, wrist, (sign * 0.419, 0.027, 0.845), "Forearm" + side)
        hip = (sign * 0.115, 0, 0.90)
        knee = (sign * 0.136, 0.025, 0.47)
        ankle = (sign * 0.155, 0, 0.15)
        bone("Thigh" + side, hip, knee, "Pelvis")
        bone("Shin" + side, knee, ankle, "Thigh" + side)
        bone("Foot" + side, ankle, (sign * 0.163, 0.118, 0.055), "Shin" + side)
    bpy.ops.object.mode_set(mode="OBJECT")
    mesh.parent = rig
    modifier = mesh.modifiers.new("Edrin skin", "ARMATURE")
    modifier.object = rig
    groups = {bone.name: mesh.vertex_groups.new(name=bone.name) for bone in rig_data.bones}
    for vertex in mesh.data.vertices:
        weights = sorted(body_weights(*vertex.co).items(), key=lambda value: -value[1])[:4]
        total = sum(weight for _, weight in weights)
        for name, weight in weights:
            if weight > 0.0:
                groups[name].add([vertex.index], weight / total, "REPLACE")
    return rig


def animate(rig):
    bpy.context.scene.render.fps = 30
    bpy.context.scene.frame_start = 1
    bpy.context.scene.frame_end = 181
    rig.animation_data_create()
    rig.animation_data.action = bpy.data.actions.new("Conversation")
    # Angles are authored in the neutral character's axes and stored as local bone rotations.
    gestures = {
        "Spine": [(1, 0, 0, 0), (33, 1, -1, -2), (61, -2, 1, 1),
                  (96, 1, 0, 0), (137, 1, 0, 2), (181, 0, 0, 0)],
        "Chest": [(1, 0, 0, 0), (29, -2, 1, -4), (58, -3, -1, 3),
                  (94, 0, 0, 0), (130, -3, -1, 5), (181, 0, 0, 0)],
        "HeadSocket": [(1, 0, 0, 0), (21, 3, -2, -10), (39, -4, 1, 0),
                       (65, 1, 2, 13), (101, 0, 0, 2), (138, 5, -2, -8), (181, 0, 0, 0)],
        "UpperArm.R": [(1, 0, 0, 0), (29, 11, -4, 3), (52, 17, -6, 9),
                       (78, 7, -3, 5), (106, 0, 0, 0), (181, 0, 0, 0)],
        "Forearm.R": [(1, 0, 0, 0), (29, 36, -7, 6), (52, 59, -10, 11),
                      (78, 23, 0, 2), (106, 0, 0, 0), (181, 0, 0, 0)],
        "UpperArm.L": [(1, 0, 0, 0), (97, 0, 0, 0), (129, 16, 3, -6),
                       (147, 10, 3, -4), (181, 0, 0, 0)],
        "Forearm.L": [(1, 0, 0, 0), (97, 0, 0, 0), (129, 52, 7, -10),
                      (147, 31, 4, -7), (181, 0, 0, 0)],
    }
    for name, keys in gestures.items():
        bone = rig.pose.bones[name]
        base = bone.bone.matrix_local.to_quaternion()
        bone.rotation_mode = "QUATERNION"
        for frame, x, y, z in keys:
            rotation = (Quaternion((0, 0, 1), radians(z)) @ Quaternion((0, 1, 0), radians(y))
                        @ Quaternion((1, 0, 0), radians(x)))
            bone.rotation_quaternion = base.inverted() @ rotation @ base
            bone.keyframe_insert("rotation_quaternion", frame=frame, group=name)
    bpy.context.scene.frame_set(1)


def main():
    mesh = prepare_mesh()
    rig = bind(mesh)
    animate(rig)
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    bpy.ops.export_scene.fbx(
        filepath=str(OUTPUT), object_types={"ARMATURE", "MESH"}, add_leaf_bones=False,
        path_mode="COPY", embed_textures=True, axis_forward="-Z", axis_up="Y",
        bake_anim_use_nla_strips=False, bake_anim_use_all_actions=False,
        bake_anim_simplify_factor=0.0, apply_unit_scale=True,
    )


if __name__ == "__main__":
    main()
