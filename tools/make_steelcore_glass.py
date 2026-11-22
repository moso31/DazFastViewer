"""制作带独立 Glass 表面和铁网隐藏 Morph 的 SteelcoreCrate 玻璃门版本。"""
from __future__ import annotations

import argparse
import copy
import hashlib
import math
from pathlib import Path

import make_steelcore_crate as grid


ASSET_DIR = "/data/DazFastViewer/SteelcoreCrateGlass"
GEOMETRY_URI = ASSET_DIR + "/SteelcoreCrateGlass.dsf"
UV_URI = ASSET_DIR + "/UV Sets/default.dsf"
MORPH_URI = ASSET_DIR + "/Morphs/DazFastViewer/DoorControls.dsf"
SCENE_URI = "/Props/SteelcoreCrate/SteelcoreCrate Glass.duf"
HIDE = "SCG_HideGrid"
GAIN = "SCG_GridVisible"


def without_images(value):
    if isinstance(value, dict):
        return {k: without_images(v) for k, v in value.items()
                if k not in ("image_file", "image", "image_modification")}
    if isinstance(value, list):
        return [without_images(v) for v in value]
    return value


def glass_material(template):
    material = without_images(copy.deepcopy(template))
    material["id"] = "Glass"
    diffuse = material["diffuse"]["channel"]
    diffuse["value"] = diffuse["current_value"] = [.98, .995, 1]
    overrides = {"Base Mixing": 0, "Metallic Weight": 0, "Diffuse Weight": 0,
                 "Glossy Layered Weight": 1, "Glossy Weight": 1, "Glossy Reflectivity": .5,
                 "Glossy Color": [1, 1, 1], "Glossy Roughness": .045,
                 "Refraction Weight": 1, "Refraction Index": 1.52, "Refraction Color": [1, 1, 1],
                 "Thin Walled": False, "Cutout Opacity": 1, "Normal Map": 0,
                 "Bump Strength": 0, "Displacement Strength": 0, "Top Coat Weight": 0,
                 "Translucency Weight": 0, "SSS Amount": 0, "SSS Reflectance Tint": [1, 1, 1],
                 "Transmitted Color": [.9, .98, 1], "Transmitted Measurement Distance": 80,
                 "Emission Color": [0, 0, 0], "Luminance": 0}
    channels = next(e["channels"] for e in material["extra"] if e["type"] == "studio_material_channels")
    found = set()
    for entry in channels:
        channel = entry["channel"]
        if channel["id"] in overrides:
            channel["value"] = channel["current_value"] = overrides[channel["id"]]
            found.add(channel["id"])
    for name in overrides.keys() - found:
        value = overrides[name]
        kind = "float_color" if isinstance(value, list) else "bool" if isinstance(value, bool) else "float"
        channels.append({"channel": {"id": name, "type": kind, "label": name,
                                      "value": value, "current_value": value}})
    return material


def rounded_rectangle(left, bottom, right, top, radius, steps=8):
    result = []
    for cx, cy, start in ((right-radius, bottom+radius, -90), (right-radius, top-radius, 0),
                          (left+radius, top-radius, 90), (left+radius, bottom+radius, 180)):
        for i in range(steps + 1):
            angle = math.radians(start + 90 * i / steps)
            result.append([cx + radius * math.cos(angle), cy + radius * math.sin(angle)])
    return result


def cross(a, b):
    return a[0]*b[1] - a[1]*b[0]


def m09_opening(geometry):
    """在 M09 厚度中面取实际空洞截面，再求包住空洞的凸轮廓。"""
    vertices = geometry["vertices"]["values"]
    material = geometry["polygon_material_groups"]["values"].index("M09")
    faces = [f[2:] for f in geometry["polylist"]["values"] if f[1] == material]
    selected = {i for f in faces for i in f}
    low = [min(vertices[i][a] for i in selected) for a in range(3)]
    high = [max(vertices[i][a] for i in selected) for a in range(3)]
    center = [(a+b)/2 for a, b in zip(low, high)]
    segments = []
    for face in faces:
        for i in range(1, len(face)-1):
            triangle = [vertices[face[j]] for j in (0, i, i+1)]
            points = []
            for a, b in zip(triangle, triangle[1:]+triangle[:1]):
                if (a[2] < center[2]) != (b[2] < center[2]):
                    t = (center[2]-a[2])/(b[2]-a[2])
                    points.append([a[j]+t*(b[j]-a[j]) for j in range(2)])
            if len(points) == 2:
                segments.append(points)
    samples = []
    for i in range(720):
        ray = [math.cos(i*math.pi/360), math.sin(i*math.pi/360)]
        hits = []
        for a, b in segments:
            edge, delta = [b[j]-a[j] for j in range(2)], [a[j]-center[j] for j in range(2)]
            determinant = cross(ray, edge)
            if abs(determinant) < 1e-12:
                continue
            t, u = cross(delta, edge)/determinant, cross(delta, ray)/determinant
            if t > 0 and 0 <= u <= 1:
                hits.append(t)
        if not hits:
            raise ValueError("M09 的空洞截面不闭合")
        samples.append([center[j]+ray[j]*min(hits) for j in range(2)])
    points = sorted(samples)
    def half(sequence):
        result = []
        for p in sequence:
            while len(result) >= 2 and cross([result[-1][j]-result[-2][j] for j in range(2)],
                                             [p[j]-result[-1][j] for j in range(2)]) <= 1e-7:
                result.pop()
            result.append(p)
        return result
    return half(points)[:-1]+half(reversed(points))[:-1], samples


def offset_polygon(polygon, distance):
    result = []
    for i, p in enumerate(polygon):
        previous, following = polygon[i-1], polygon[(i+1) % len(polygon)]
        edge_a, edge_b = [p[j]-previous[j] for j in range(2)], [following[j]-p[j] for j in range(2)]
        la, lb = math.hypot(*edge_a), math.hypot(*edge_b)
        a, b = [edge_a[1]/la, -edge_a[0]/la], [edge_b[1]/lb, -edge_b[0]/lb]
        determinant = cross(a, b)
        result.append([p[0]+distance*(b[1]-a[1])/determinant,
                       p[1]+distance*(a[0]-b[0])/determinant])
    return result


def build(source: Path, content_root: Path, output: Path):
    output = output.resolve()
    intermediate = output.parent / "grid-source"
    base = grid.build(source, content_root, intermediate, 20)
    scene = grid.read(grid.asset_path(intermediate, grid.SCENE_URI))
    document = grid.read(grid.asset_path(intermediate, grid.GEOMETRY_URI))
    uv_document = grid.read(grid.asset_path(intermediate, grid.UV_URI))
    morphs = grid.read(grid.asset_path(intermediate, grid.MORPH_URI))
    geometry = document["geometry_library"][0]
    vertices = geometry["vertices"]["values"]
    faces = geometry["polylist"]["values"]
    materials = geometry["polygon_material_groups"]["values"]
    opening, opening_samples = m09_opening(geometry)
    # 覆盖完整 M09 空洞，四周在门框投影内压入 3.5 mm，避免漏空。
    outline = offset_polygon(opening, .35)
    bounds = [min(p[0] for p in outline), min(p[1] for p in outline),
              max(p[0] for p in outline), max(p[1] for p in outline)]
    old_count, first_face = len(vertices), len(faces)
    bevel, back, front = .05, 74.2, 74.8
    # 四圈构成 6 mm 厚封闭板，边缘带 0.5 mm 倒角。
    rings = [(back, bevel), (back + bevel, 0), (front - bevel, 0), (front, bevel)]
    for z, inset in rings:
        ring = offset_polygon(outline, -inset)
        vertices.extend([[round(x, 7), round(y, 7), z] for x, y in ring])
    ring_count = len(outline)
    glass_material_index = len(materials)
    materials.append("Glass")
    geometry["polygon_material_groups"]["count"] = len(materials)
    door_group = geometry["polygon_groups"]["values"].index("Door")
    # DSON 的 polylist 仅接受三角形/四边形，端盖必须显式三角化。
    for i in range(1, ring_count-1):
        faces.append([door_group, glass_material_index, old_count, old_count+i+1, old_count+i])
    for row in range(3):
        for i in range(ring_count):
            j = (i + 1) % ring_count
            a, b = old_count+row*ring_count, old_count+(row+1)*ring_count
            faces.append([door_group, glass_material_index, a+i, a+j, b+j, b+i])
    cap = old_count+3*ring_count
    for i in range(1, ring_count-1):
        faces.append([door_group, glass_material_index, cap, cap+i, cap+i+1])
    count = len(vertices)
    for key in ("vertices", "polylist"):
        geometry[key]["count"] = len(geometry[key]["values"])
    skin = next(m["skin"] for m in document["modifier_library"] if "skin" in m)
    skin["vertex_count"] = count
    weights = next(j["node_weights"] for j in skin["joints"] if j["id"] == "Door")
    weights["values"].extend([[v, 1] for v in range(old_count, count)])
    weights["count"] = len(weights["values"])
    uv = uv_document["uv_set_library"][0]
    old_uvs = uv["uvs"]["values"]
    coordinates = [[(p[0]-bounds[0])/(bounds[2]-bounds[0]),
                    (p[1]-bounds[1])/(bounds[3]-bounds[1])] for p in vertices[old_count:]]
    uv["uvs"]["values"] = old_uvs[:old_count] + coordinates + old_uvs[old_count:]
    uv["uvs"]["count"] = len(uv["uvs"]["values"])
    uv["vertex_count"] = count
    for entry in uv["polygon_vertex_indices"]:
        if entry[2] >= old_count:
            entry[2] += count-old_count

    modifiers = morphs["modifier_library"]
    hide = grid.modifier(HIDE, "隐藏铁网", initial=1)
    hide["channel"]["min"] = 0
    hide["channel"]["step_size"] = .1
    hide["presentation"]["description"] = "0 显示铁网，1 完全隐藏；保留横杆、竖杆数量和粗细设置。"
    drivers = [hide]
    grid.add_driver(drivers, GAIN, [grid.control_ref(HIDE), grid.push([0, 1]), grid.push([1, 0]),
                                    grid.push(2), {"op": "spline_linear"}])
    for modifier in modifiers:
        if "morph" in modifier:
            modifier["morph"]["vertex_count"] = count
            modifier["formulas"].append({"output": modifier["formulas"][0]["output"], "stage": "mult",
                                         "operations": [grid.control_ref(GAIN)]})
    offsets = []
    for group in base["rods"].values():
        for rod in group:
            for v in rod["vertices"]:
                delta = [round(rod["anchor"][a] - vertices[v][a], 8) for a in range(3)]
                if any(delta):
                    offsets.append([v, *delta])
    grid.add_morph(modifiers, "SCG_HideGridBase", offsets, [grid.control_ref(HIDE)], count)
    # 大于门框空洞的玻璃在向外开启前收进活动门的遮挡范围，避免扫过固定 M09。
    # 只在最初 2 度内修正平面边缘；厚度不变，整块玻璃仍由 Door 刚性绑定。
    clearance_scale, clearance_angle = .975, -2
    center = [(bounds[0]+bounds[2])/2, (bounds[1]+bounds[3])/2]
    clearance = [[i, round((center[0]-vertices[i][0])*(1-clearance_scale), 8),
                  round((center[1]-vertices[i][1])*(1-clearance_scale), 8), 0]
                 for i in range(old_count, count)]
    grid.add_morph(modifiers, "SCG_GlassDoorClearance", clearance,
                   [{"op": "push", "url": "Door:"+grid.GEOMETRY_URI+"#Door?rotation/y"},
                    grid.push([-140, 1]), grid.push([clearance_angle, 1]), grid.push([0, 0]),
                    grid.push(3), {"op": "spline_linear"}], count)
    modifiers[:0] = drivers
    morphs["scene"]["modifiers"] = [{"id": m["id"]+"-1", "url": "#"+m["id"]} for m in modifiers]
    scene["scene"]["modifiers"] = [m for m in scene["scene"]["modifiers"] if m["id"] == "SkinBinding"]
    for modifier in modifiers:
        scene["scene"]["modifiers"].append({"id": modifier["id"], "url": grid.MORPH_URI+"#"+modifier["id"],
                                            "parent": "#SteelcoreCrate-1" if "morph" in modifier else "#SteelcoreCrate",
                                            "channel": {"id": "value", "current_value": modifier["channel"]["value"]}})
    glass = glass_material(next(m for m in scene["material_library"] if m["id"] == "M13"))
    scene["material_library"].append(glass)
    scene["scene"]["materials"].append({"id": "Glass-1", "url": "#Glass", "geometry": "#SteelcoreCrate-1",
                                        "groups": ["Glass"], "uv_set": geometry["default_uv_set"]})
    replacements = {grid.GEOMETRY_URI: GEOMETRY_URI, grid.MORPH_URI: MORPH_URI,
                    grid.UV_URI.replace(" ", "%20"): UV_URI.replace(" ", "%20")}
    document, scene, uv_document, morphs = [grid.replace_refs(d, replacements)
                                          for d in (document, scene, uv_document, morphs)]
    scene["asset_info"]["id"] = SCENE_URI.replace(" ", "%20")
    scene["scene"]["nodes"][0]["label"] = "SteelcoreCrate Glass"
    document["node_library"][0]["label"] = "SteelcoreCrate Glass"
    files = {GEOMETRY_URI: document, UV_URI: uv_document, MORPH_URI: morphs, SCENE_URI: scene}
    manifest_path = output / "steelcore-glass-manifest.json"
    old_manifest = grid.read(manifest_path) if manifest_path.exists() else {}
    for uri in files:
        path = grid.asset_path(output, uri)
        if path.exists():
            previous = old_manifest.get("files", {}).get(path.relative_to(output).as_posix())
            if previous != hashlib.sha256(path.read_bytes()).hexdigest():
                raise ValueError(f"输出文件已有其他修改，拒绝覆盖：{path}")
    for uri, data in files.items():
        grid.write(grid.asset_path(output, uri), data)
    manifest = {"generator": "make_steelcore_glass/v1", "source_root": str(content_root.resolve()),
                "source": str(source.resolve()), "scene": SCENE_URI.lstrip("/"),
                "source_sha256": base["source_sha256"], "vertices": count, "grid_vertices": old_count,
                "polygons": len(faces), "glass_vertices": list(range(old_count, count)),
                "glass_polygons": list(range(first_face, len(faces))), "glass_bounds_xy": bounds,
                "glass_outline": outline, "opening_samples": opening_samples,
                "glass_z": [back, front], "glass_thickness_cm": front-back,
                "door_clearance": {"scale_xy": clearance_scale, "fully_active_angle": clearance_angle,
                                   "center_xy": center},
                "glass_bevel_cm": bevel, "controls": [*grid.CONTROLS, HIDE],
                "defaults": [2, 9, 1, 1, 1], "rods": base["rods"], "base_manifest": base,
                "files": {grid.asset_path(output, uri).relative_to(output).as_posix():
                          hashlib.sha256(grid.asset_path(output, uri).read_bytes()).hexdigest() for uri in files}}
    grid.write(manifest_path, manifest)
    grid.write(output / "DazFastViewer.project.json", {"version": 1, "content_roots": [str(output), str(content_root.resolve())]})
    (output / "使用说明.txt").write_text(
        "SteelcoreCrate Glass\n\n"
        "打开 Props/SteelcoreCrate/SteelcoreCrate Glass.duf。\n"
        "选中根节点，在 Morphs > SteelcoreCrate > M13 铁网 调节隐藏铁网：1 隐藏，0 显示。\n"
        "横杆、竖杆数量和粗细保持独立，隐藏后再次显示会恢复已有设置。\n"
        "Glass 是独立的第 16 个材质表面，玻璃板厚 6 mm，边缘倒角 0.5 mm，随 Door 骨骼开关。\n"
        "关门时完整覆盖 M09 的空洞，周边约压住 3 mm。开门最初 2 度自动将平面尺寸收小 2.5%，\n"
        "使玻璃边缘退入门框遮挡区域，避免扫过固定门框；关闭后自动恢复，玻璃厚度不变。\n"
        "默认使用透明折射玻璃：IOR 1.52、粗糙度 0.045，有实体厚度。\n"
        "选中模型即可应用原 Material/M01.duf～M05.duf；它们只匹配 M01～M15，Glass 可另行手动调整。\n"
        "保留原产品内容库以使用原贴图。\n", encoding="utf-8")
    return manifest


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--content-root", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    result = build(args.source, args.content_root, args.output)
    print(result["scene"], result["vertices"], result["polygons"])
