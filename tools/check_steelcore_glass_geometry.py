"""在 Blender 中独立检查玻璃闭合、覆盖和运动穿插，并渲染真实模型缩略图。"""
import argparse
import collections
import json
from pathlib import Path
import sys
from types import SimpleNamespace

import bpy
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0, str(Path(__file__).parent))
from make_steelcore_crate import read, asset_path
from make_steelcore_glass import GEOMETRY_URI, SCENE_URI, cross


def write(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2), encoding="utf-8")


def geometry_check(root, native, output):
    manifest = read(root / "steelcore-glass-manifest.json")
    document = read(asset_path(root, GEOMETRY_URI))
    geometry = document["geometry_library"][0]
    faces = geometry["polylist"]["values"]
    vertices = np.array(read(native / "visible-maximum-vertices.json"))
    glass_ids = manifest["glass_vertices"]
    first = glass_ids[0]
    glass_faces = [[v-first for v in faces[i][2:]] for i in manifest["glass_polygons"]]
    edges = collections.Counter()
    for face in glass_faces:
        for a, b in zip(face, face[1:]+face[:1]):
            edges[tuple(sorted((a, b)))] += 1
    assert all(count == 2 for count in edges.values()), "玻璃存在开口边或非流形边"
    # 使用正面最小轮廓检查完整空洞投影是否处于玻璃内部，含倒角后的边缘。
    n = len(glass_ids)//4
    polygon = vertices[glass_ids[-n:], :2]
    minimum_margin = float("inf")
    for point in manifest["opening_samples"]:
        for a, b in zip(polygon, np.roll(polygon, -1, axis=0)):
            edge = b-a
            margin = cross(edge, np.array(point)-a)/np.linalg.norm(edge)
            minimum_margin = min(minimum_margin, float(margin))
    assert minimum_margin > .25, "玻璃没有覆盖完整 M09 空洞"
    assert abs(float(np.ptp(vertices[glass_ids, 2]))-.6) < .0001
    # 与玻璃之外的所有实际三角形检查相交，不只比较包围盒。
    other_faces, material_names = [], []
    slots = geometry["polygon_material_groups"]["values"]
    for face in faces:
        if slots[face[1]] == "Glass":
            continue
        ids = face[2:]
        for i in range(1, len(ids)-1):
            triangle = [ids[0], ids[i], ids[i+1]]
            if np.linalg.norm(np.cross(vertices[triangle[1]]-vertices[triangle[0]],
                                       vertices[triangle[2]]-vertices[triangle[0]])) > 1e-8:
                other_faces.append(triangle)
                material_names.append(slots[face[1]])
    skin = next(m["skin"] for m in document["modifier_library"] if "skin" in m)
    door_ids = [v for j in skin["joints"] if j["id"] == "Door" for v, w in j["node_weights"]["values"] if w == 1]
    samples = read(native / "door-poses.json")
    reference = vertices[samples["anchor_ids"]]
    def basis(p):
        x = p[1]-p[0];x /= np.linalg.norm(x)
        y = p[2]-p[0];y -= np.dot(y, x)*x;y /= np.linalg.norm(y)
        return np.stack([x, y, np.cross(x, y)], axis=1)
    original_basis = basis(reference)
    reports = []
    maximum_native_error = 0
    for sample in samples["poses"]:
        anchors = np.array(sample["anchors"])
        rotation = basis(anchors) @ original_basis.T
        posed = vertices.copy()
        posed[door_ids] = (posed[door_ids]-reference[0]) @ rotation.T+anchors[0]
        actual_glass = np.array(sample["glass"])
        correction = manifest["door_clearance"]
        corrected = vertices[glass_ids].copy()
        weight = min(1, max(0, sample["angle"]/correction["fully_active_angle"]))
        scale = 1+(correction["scale_xy"]-1)*weight
        center = np.array(correction["center_xy"])
        corrected[:, :2] = center+(corrected[:, :2]-center)*scale
        expected_glass = (corrected-reference[0]) @ rotation.T+anchors[0]
        maximum_native_error = max(maximum_native_error, float(np.max(np.abs(actual_glass-expected_glass))))
        bvh_glass = BVHTree.FromPolygons(actual_glass.tolist(), glass_faces)
        bvh_other = BVHTree.FromPolygons(posed.tolist(), other_faces, all_triangles=True)
        overlaps = bvh_glass.overlap(bvh_other)
        materials = collections.Counter(material_names[b] for a, b in overlaps)
        reports.append({"angle": sample["angle"], "intersections": len(overlaps), "materials": dict(materials)})
    report = {"closed_manifold": True, "glass_thickness_mm": 6,
              "minimum_opening_coverage_mm": minimum_margin*10, "door_samples": reports,
              "maximum_native_corrective_error_cm": maximum_native_error,
              "status": "PASS" if maximum_native_error < .001 and not any(r["intersections"] for r in reports) else "FAIL"}
    write(output / "geometry-check.json", report)
    print(json.dumps(report, ensure_ascii=False))
    return report


def render(root, native, output):
    sys.path.insert(0, str(Path(__file__).parent / "reference"))
    from blender_reference import imported_reference
    manifest = read(root / "steelcore-glass-manifest.json")
    objects, _ = imported_reference(SimpleNamespace(file=asset_path(root, SCENE_URI),
                                                      content_root=[root, Path(manifest["source_root"])], output=output))
    obj = next(o for o in objects if len(o.data.vertices) == manifest["vertices"])
    positions = np.array(read(native / "default-vertices.json"), dtype=np.float32)
    converted = np.stack([positions[:, 0], -positions[:, 2], positions[:, 1]], axis=1)*.01
    obj.shape_key_clear()
    for modifier in list(obj.modifiers):
        obj.modifiers.remove(modifier)
    obj.parent = None
    obj.matrix_world.identity()
    obj.data.vertices.foreach_set("co", converted.ravel())
    obj.data.update()
    # 端盖保持平面法线，倒角使用几何本身形成边缘高光，避免玻璃被平滑成透镜。
    for polygon in obj.data.polygons:
        if obj.data.materials[polygon.material_index].name.split(".")[0] == "Glass":
            polygon.use_smooth = False
    for o in list(bpy.context.scene.objects):
        if o != obj:
            bpy.data.objects.remove(o, do_unlink=True)
    scene = bpy.context.scene
    bpy.ops.mesh.primitive_plane_add(size=200, location=(0, 0, -.005))
    floor = bpy.context.object
    material = bpy.data.materials.new("Thumbnail Floor")
    material.use_nodes = True
    shader = material.node_tree.nodes.get("Principled BSDF")
    shader.inputs["Base Color"].default_value = (.14, .14, .14, 1)
    shader.inputs["Roughness"].default_value = .75
    floor.data.materials.append(material)
    target = Vector((0, 0, .52))
    bpy.ops.object.camera_add(location=(2.4, -3.4, 2.5))
    camera = bpy.context.object
    camera.rotation_euler = (target-camera.location).to_track_quat('-Z', 'Y').to_euler()
    camera.data.type = 'ORTHO';camera.data.ortho_scale = 2.05
    scene.camera = camera
    for name, location, power, size in (("Key", (-2.5, -3, 4), 500, 3),
                                         ("Fill", (3, -1, 2.8), 250, 2),
                                         ("Rim", (0, 3, 4), 400, 2)):
        light = bpy.data.lights.new(name, 'AREA');light.energy = power;light.shape = 'DISK';light.size = size
        item = bpy.data.objects.new(name, light);scene.collection.objects.link(item);item.location = location
        item.rotation_euler = (target-item.location).to_track_quat('-Z', 'Y').to_euler()
    scene.world.use_nodes = True
    scene.world.node_tree.nodes.get("Background").inputs[0].default_value = (.18, .18, .18, 1)
    scene.world.node_tree.nodes.get("Background").inputs[1].default_value = .4
    scene.render.engine = 'CYCLES';scene.cycles.samples = 128;scene.cycles.use_denoising = True
    preferences = bpy.context.preferences.addons['cycles'].preferences
    preferences.compute_device_type = 'OPTIX';preferences.get_devices()
    for device in preferences.devices:
        device.use = device.type == 'OPTIX'
    scene.cycles.device = 'GPU'
    scene.view_settings.view_transform = 'AgX'
    scene.render.resolution_x = scene.render.resolution_y = 512
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = 'PNG';scene.render.image_settings.color_mode = 'RGBA'
    scene.render.filepath = str(output / "glass-preview.png")
    bpy.ops.render.render(write_still=True)
    scene.render.resolution_x = scene.render.resolution_y = 256
    scene.render.filepath = str(output / "SteelcoreCrate Glass.duf.png")
    bpy.ops.render.render(write_still=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--content", type=Path, required=True)
    parser.add_argument("--native", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--render", action="store_true")
    args = parser.parse_args(sys.argv[sys.argv.index("--")+1:])
    args.output.mkdir(parents=True, exist_ok=True)
    if args.render:
        render(args.content.resolve(), args.native.resolve(), args.output.resolve())
    else:
        geometry_check(args.content.resolve(), args.native.resolve(), args.output.resolve())
