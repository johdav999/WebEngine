"""Author the Edrin mouth in Blender and export the studio GLB and editable source.

Invoked by rig_edrin_vale.py using Blender's background Python interpreter.
All dimensions below use the source GLB's Y-up coordinates in metres.
"""

import argparse
import json
import math
from pathlib import Path
import sys

import bpy
from mathutils import Vector


def point(x, y, z):
    return Vector((x, -z, y))


def material(name, color, roughness):
    result = bpy.data.materials.new(name)
    result.diffuse_color = (*color, 1)
    result.use_nodes = True
    shader = result.node_tree.nodes.get('Principled BSDF')
    shader.inputs['Base Color'].default_value = (*color, 1)
    shader.inputs['Roughness'].default_value = roughness
    return result


def mesh_object(name, vertices, faces, surface):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(vertices, [], faces)
    mesh.update()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    obj.data.materials.append(surface)
    for polygon in mesh.polygons:
        polygon.use_smooth = True
    return obj


def ellipsoid(vertices, faces, center, scale, rings=8, segments=12, exponent=1.):
    start = len(vertices)
    for ring in range(rings + 1):
        latitude = math.pi * ring / rings
        for segment in range(segments):
            longitude = 2 * math.pi * segment / segments
            values = (math.sin(latitude) * math.cos(longitude),
                      math.cos(latitude), math.sin(latitude) * math.sin(longitude))
            values = tuple(math.copysign(abs(value) ** exponent, value) for value in values)
            vertices.append(point(*(center[i] + scale[i] * values[i] for i in range(3))))
    for ring in range(rings):
        for segment in range(segments):
            a = start + ring * segments + segment
            b = start + ring * segments + (segment + 1) % segments
            faces.append((a, a + segments, b + segments, b))


def shape(obj, name, displacement):
    if not obj.data.shape_keys:
        obj.shape_key_add(name='Basis')
    key = obj.shape_key_add(name=name)
    for vertex in key.data:
        vertex.co += displacement(vertex.co)
    return key


def jaw_motion(p):
    # Lower arch and tongue follow the mandible around a rear hinge.
    pivot = point(.002, .879, .035)
    offset = p - pivot
    angle = math.radians(18)
    rotated = Vector((offset.x,
                      math.cos(angle) * offset.y - math.sin(angle) * offset.z,
                      math.sin(angle) * offset.y + math.cos(angle) * offset.z))
    return rotated - offset


def teeth(name, upper, surface):
    vertices, faces = [], []
    # Eight incisors/canines and four premolars form independently editable arches.
    for side in (-1, 1):
        for index in range(6):
            x = .002 + side * (.0019 + index * .00365)
            z = .0710 - .00058 * index * index
            height = .0027 if index < 2 else .00245
            y = .8689 if upper else .8636
            ellipsoid(vertices, faces, (x, y, z), (.00172, height, .0016), exponent=.48)
    obj = mesh_object(name, vertices, faces, surface)
    if not upper:
        shape(obj, 'jawOpen', jaw_motion)
    return obj


def cavity(head, surface):
    basis = head.data.shape_keys.key_blocks['Basis']
    # Retrieve the inserted pairs from the imported mesh by matching the seam.
    rim = []
    for i, v in enumerate(basis.data):
        x, y, z = v.co.x, v.co.z, -v.co.y
        if abs(y - (.86705 - .017 * x)) < 2e-6 and z > .055 and abs(x - .002) < .027:
            rim.append(i)
    groups = {}
    for index in rim:
        key = tuple(round(v, 6) for v in basis.data[index].co)
        groups.setdefault(key, []).append(index)
    pairs = []
    jaw = head.data.shape_keys.key_blocks['jawOpen']
    for indices in groups.values():
        if len(indices) >= 2:
            upper = max(indices, key=lambda i: jaw.data[i].co.z)
            lower = min(indices, key=lambda i: jaw.data[i].co.z)
            pairs.append((upper, lower))
    pairs.sort(key=lambda pair: basis.data[pair[0]].co.x)
    assert len(pairs) >= 6, 'Expected paired lip rim vertices'
    vertices, faces, sources = [], [], []
    for upper, lower in pairs:
        for source in (upper, lower):
            p = basis.data[source].co.copy()
            # Recess the oral rim behind skin to avoid coplanar edge artifacts
            # when the lips meet and the importer triangulates the cavity walls.
            p.y += .0018
            vertices.append(p)
            # Upper and lower inner lip surfaces curve back to the oral cavity.
            y = .875 if source == upper else .853
            vertices.append(point(p.x, y, .048))
            sources.extend((source, source))
    for i in range(len(pairs) - 1):
        a, b = i * 4, (i + 1) * 4
        faces.extend(((a, b, b + 1, a + 1), (a + 2, a + 3, b + 3, b + 2),
                      (a + 1, b + 1, b + 3, a + 3)))
    faces.extend(((0, 1, 3, 2), (len(vertices)-4, len(vertices)-2, len(vertices)-1, len(vertices)-3)))
    obj = mesh_object('MouthCavity', vertices, faces, surface)
    obj.shape_key_add(name='Basis')
    for source_key in head.data.shape_keys.key_blocks[1:]:
        key = obj.shape_key_add(name=source_key.name)
        for i, source in enumerate(sources):
            delta = source_key.data[source].co - basis.data[source].co
            key.data[i].co += delta * (1 if i % 2 == 0 else .45)
    return obj, pairs


def tongue(surface):
    vertices, faces = [], []
    ellipsoid(vertices, faces, (.002, .859, .059), (.0115, .0025, .012), 12, 20)
    obj = mesh_object('Tongue', vertices, faces, surface)
    shape(obj, 'jawOpen', jaw_motion)
    for name, axis, distance, tip_only in (
        ('tongueOut', 1, -.006, False), ('tongueTipUp', 2, .005, True),
        ('tongueTipDown', 2, -.003, True), ('tongueTipLeft', 0, .004, True),
        ('tongueTipRight', 0, -.004, True), ('tongueRollUp', 2, .004, True),
        ('tongueRollDown', 2, -.003, True), ('tongueRollLeft', 0, .003, True),
        ('tongueRollRight', 0, -.003, True), ('tongueUp', 2, .003, False),
        ('tongueDown', 2, -.002, False), ('tongueLeft', 0, .003, False),
        ('tongueRight', 0, -.003, False), ('tongueIn', 1, .004, False),
        ('tongueStretch', 1, -.004, True)):
        def move(p, axis=axis, distance=distance, tip_only=tip_only):
            weight = max(0., min(1., (-p.y - .054) / .017)) if tip_only else 1.
            delta = Vector((0, 0, 0))
            delta[axis] = distance * weight
            return delta
        shape(obj, name, move)
    shape(obj, 'tongueWide', lambda p: Vector(((p.x - .002) * .20, 0, 0)))
    shape(obj, 'tongueNarrow', lambda p: Vector((-(p.x - .002) * .25, 0, 0)))
    return obj


def set_pose(objects, values):
    for obj in objects:
        if obj.data.shape_keys:
            for key in obj.data.shape_keys.key_blocks[1:]:
                key.value = values.get(key.name, 0)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--skin', required=True)
    parser.add_argument('--output', required=True)
    parser.add_argument('--blend', required=True)
    parser.add_argument('--evidence', required=True)
    args = parser.parse_args(sys.argv[sys.argv.index('--') + 1:])
    bpy.ops.object.select_all(action='SELECT')
    bpy.ops.object.delete(use_global=False)
    bpy.ops.import_scene.gltf(filepath=str(Path(args.skin).resolve()))
    head = next(obj for obj in bpy.context.scene.objects if obj.type == 'MESH')
    head.name = 'EdrinVale'
    # Import converts Y-up coordinates through object transforms. Bake these once.
    bpy.context.view_layer.objects.active = head
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    keys = head.data.shape_keys.key_blocks
    basis, jaw = keys['Basis'], keys['jawOpen']
    close = head.shape_key_add(name='mouthClose')
    for i, vertex in enumerate(close.data):
        p = basis.data[i].co
        crease = p.z - (.86705 - .017 * p.x)
        # Lip-only inverse, blended into surrounding skin. Chin keeps jaw pose.
        weight = max(0., min(1., (0.016 - abs(crease)) / .009))
        vertex.co -= (jaw.data[i].co - p) * weight
    enamel = material('Ivory enamel', (.72, .67, .55), .28)
    oral = material('Oral mucosa', (.009, .0015, .002), .82)
    tongue_surface = material('Tongue', (.29, .065, .075), .54)
    interior, pairs = cavity(head, oral)
    upper = teeth('UpperTeeth', True, enamel)
    lower = teeth('LowerTeeth', False, enamel)
    lingual = tongue(tongue_surface)
    objects = [head, interior, upper, lower, lingual]
    neutral_gap = max((basis.data[a].co - basis.data[b].co).length for a, b in pairs)
    closed_gap = max(((jaw.data[a].co + close.data[a].co - basis.data[a].co) -
                      (jaw.data[b].co + close.data[b].co - basis.data[b].co)).length for a, b in pairs)
    assert neutral_gap < 2e-6 and closed_gap < 2e-6, (neutral_gap, closed_gap)
    set_pose(objects, {})
    bpy.ops.object.select_all(action='DESELECT')
    for obj in objects:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = head
    bpy.ops.export_scene.gltf(filepath=str(Path(args.output).resolve()), export_format='GLB',
                              use_selection=True, export_morph=True, export_morph_normal=True,
                              export_animations=False, export_cameras=False, export_lights=False)
    evidence = Path(args.evidence)
    evidence.mkdir(parents=True, exist_ok=True)
    scene = bpy.context.scene
    scene.render.engine = 'BLENDER_EEVEE'
    scene.eevee.use_gtao = True
    scene.eevee.gtao_distance = .025
    scene.eevee.gtao_factor = 1.25
    scene.eevee.taa_render_samples = 64
    scene.world.color = (.18, .18, .18)
    scene.view_settings.view_transform = 'Standard'
    scene.view_settings.look = 'Medium High Contrast'
    scene.render.resolution_x = 800
    scene.render.resolution_y = 800
    scene.render.resolution_percentage = 100
    bpy.ops.object.camera_add(location=point(.002, .878, .25))
    camera = bpy.context.object
    camera.rotation_euler = (point(.002, .866, .065) - camera.location).to_track_quat('-Z', 'Y').to_euler()
    camera.data.type = 'ORTHO'
    camera.data.ortho_scale = .095
    camera.data.clip_start = .001
    scene.camera = camera
    for location, power, size in (((-.10,.96,.20), .18, .15), ((.12,.90,.18), .075, .12)):
        bpy.ops.object.light_add(type='AREA', location=point(*location))
        light = bpy.context.object
        light.data.energy = power
        light.data.size = size
        light.rotation_euler = (point(.002,.867,.06)-light.location).to_track_quat('-Z','Y').to_euler()
    poses = {'neutral': {}, 'jaw-open': {'jawOpen': 1},
             'lip-closure': {'jawOpen': 1, 'mouthClose': 1},
             'speech': {'jawOpen': .55, 'mouthPucker': .12, 'tongueTipUp': .3},
             'tongue': {'jawOpen': 1, 'tongueTipUp': .7, 'tongueOut': .4}}
    for name, pose in poses.items():
        set_pose(objects, pose)
        scene.render.filepath = str((evidence / (name + '.png')).resolve())
        bpy.ops.render.render(write_still=True)
    camera.location = point(.075, .878, .23)
    camera.rotation_euler = (point(.002, .866, .065) - camera.location).to_track_quat('-Z', 'Y').to_euler()
    for name in ('neutral', 'jaw-open', 'lip-closure'):
        set_pose(objects, poses[name])
        scene.render.filepath = str((evidence / (name + '-angled.png')).resolve())
        bpy.ops.render.render(write_still=True)
    set_pose(objects, {})
    bpy.ops.wm.save_as_mainfile(filepath=str(Path(args.blend).resolve()))
    report = {'neutralLipGap': neutral_gap, 'closedLipGapAtFullJaw': closed_gap,
              'objects': {obj.name: {'vertices': len(obj.data.vertices),
                                    'shapes': [k.name for k in obj.data.shape_keys.key_blocks][1:] if obj.data.shape_keys else []}
                          for obj in objects}}
    (evidence / 'geometry.json').write_text(json.dumps(report, indent=2))
    print(json.dumps(report))


if __name__ == '__main__':
    main()
