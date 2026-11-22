"""从本地 SteelcoreCrate 生成兼容 DAZ / DazFastViewer 的可调 M13 铁网副本。"""
from __future__ import annotations

import argparse
import copy
from dataclasses import dataclass
import gzip
import hashlib
import json
import math
from pathlib import Path
from urllib.parse import unquote


ASSET_DIR = "/data/DazFastViewer/SteelcoreCrateGrid"
GEOMETRY_URI = ASSET_DIR + "/SteelcoreCrateGrid.dsf"
UV_URI = ASSET_DIR + "/UV Sets/default.dsf"
MORPH_URI = ASSET_DIR + "/Morphs/DazFastViewer/M13Grid.dsf"
SCENE_URI = "/Props/SteelcoreCrate/SteelcoreCrate Adjustable.duf"
CONTROLS = ("SCG_HorizontalCount", "SCG_VerticalCount",
            "SCG_HorizontalThickness", "SCG_VerticalThickness")


def read(path: Path):
    data = path.read_bytes()
    return json.loads(gzip.decompress(data) if data[:2] == b"\x1f\x8b" else data)


def write(path: Path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")


def asset_path(root: Path, uri: str) -> Path:
    path = (root / unquote(uri.split("#")[0]).lstrip("/")).resolve()
    if not path.is_relative_to(root.resolve()):
        raise ValueError("资产引用超出内容库")
    return path


def replace_refs(value, replacements):
    if isinstance(value, str):
        for before, after in replacements.items():
            value = value.replace(before, after)
        return value
    if isinstance(value, list):
        return [replace_refs(v, replacements) for v in value]
    if isinstance(value, dict):
        return {k: replace_refs(v, replacements) for k, v in value.items()}
    return value


@dataclass
class Rod:
    vertices: list[int]
    polygons: list[int]
    points: list[list[float]]
    radial: list[list[float]]
    center: list[float]
    anchor: list[float]
    axis: int
    ring_size: int


def find_rods(geometry) -> dict[str, list[Rod]]:
    """按连通分量识别铁杆；拒绝未知版本，避免把其他零件误当成杆。"""
    vertices, faces = geometry["vertices"]["values"], geometry["polylist"]["values"]
    material = geometry["polygon_material_groups"]["values"].index("M13")
    selected = [i for i, face in enumerate(faces) if face[1] == material]
    ids = {v for i in selected for v in faces[i][2:]}
    other = {v for face in faces if face[1] != material for v in face[2:]}
    if ids & other:
        raise ValueError("M13 与其他材质共用顶点，不适用此特化")
    parents = {v: v for v in ids}

    def find(v):
        while parents[v] != v:
            parents[v] = parents[parents[v]]
            v = parents[v]
        return v

    for i in selected:
        for v in faces[i][3:]:
            parents[find(v)] = find(faces[i][2])
    components = {}
    for v in sorted(ids):
        components.setdefault(find(v), []).append(v)
    polygons = {}
    for i in selected:
        polygons.setdefault(find(faces[i][2]), []).append(i)
    result = {"Horizontal": [], "Vertical": []}
    for root, component in components.items():
        points = [vertices[v][:] for v in component]
        low = [min(p[a] for p in points) for a in range(3)]
        high = [max(p[a] for p in points) for a in range(3)]
        axis = max(range(3), key=lambda a: high[a] - low[a])
        if axis not in (0, 1):
            raise ValueError("M13 含未知方向的网格")
        ring_size, expected = (12, 276) if axis == 0 else (24, 48)
        if len(component) != expected or component != list(range(component[0], component[0] + expected)):
            raise ValueError("铁杆顶点布局与已验证的 SteelcoreCrate 版本不一致")
        radial, centers = [], []
        for offset in range(0, len(points), ring_size):
            ring = points[offset:offset + ring_size]
            center = [sum(p[a] for p in ring) / ring_size for a in range(3)]
            radii = [math.dist(p, center) for p in ring]
            if min(radii) <= 0 or max(radii) - min(radii) > .002:
                raise ValueError("铁杆截面不是预期的圆环，无法可靠调整粗细")
            radial.extend([[p[a] - center[a] for a in range(3)] for p in ring])
            centers.append(center)
        rod = Rod(component, polygons[root], points, radial,
                  [(low[a] + high[a]) / 2 for a in range(3)], centers[0], axis, ring_size)
        result["Horizontal" if axis == 0 else "Vertical"].append(rod)
    for direction, rods in result.items():
        axis = 1 if direction == "Horizontal" else 0
        rods.sort(key=lambda r: r.center[axis])
    if [len(result[k]) for k in result] != [2, 9]:
        raise ValueError("M13 不是预期的 2 根横杆和 9 根竖杆")
    return result


def push(value):
    return {"op": "push", "val": value}


def control_ref(identifier):
    return {"op": "push", "url": "SteelcoreCrate:" + MORPH_URI + "#" + identifier + "?value"}


def spline(identifier, values):
    return [control_ref(identifier), *[push([i, value]) for i, value in enumerate(values)],
            push(len(values)), {"op": "spline_constant"}]


def modifier(identifier, label, initial=0, maximum=1, integer=False, hidden=False):
    return {
        "id": identifier, "name": identifier,
        "parent": GEOMETRY_URI + "#SteelcoreCrate",
        "presentation": {"type": "Modifier/Shape", "label": label, "description": ""},
        "group": "/Morphs/SteelcoreCrate/M13 铁网" + ("/内部联动" if hidden else ""),
        "channel": {"id": "value", "type": "int" if integer else "float", "name": identifier,
                    "label": label, "visible": not hidden, "locked": hidden, "auto_follow": False,
                    "value": initial, "min": 0 if integer or hidden else .05,
                    "max": maximum, "clamped": not hidden, "display_as_percent": False,
                    "step_size": 1 if integer else .05},
    }


def add_morph(modifiers, identifier, offsets, operations, vertex_count):
    item = modifier(identifier, identifier, hidden=True)
    item["parent"] = GEOMETRY_URI + "#SteelcoreCrate-1"
    item["morph"] = {"vertex_count": vertex_count,
                     "deltas": {"count": len(offsets), "values": offsets}}
    item["formulas"] = [{"output": "SteelcoreCrate:" + MORPH_URI + "#" + identifier + "?value",
                         "operations": operations}]
    modifiers.append(item)
    return item


def add_driver(modifiers, identifier, operations):
    item = modifier(identifier, identifier, hidden=True)
    item["formulas"] = [{"output": "SteelcoreCrate:" + MORPH_URI + "#" + identifier + "?value",
                         "operations": operations}]
    modifiers.append(item)


def build(source: Path, source_root: Path, output_root: Path, maximum=20):
    if maximum < 9 or maximum > 100:
        raise ValueError("预留上限须在 9～100 之间")
    source, source_root, output_root = source.resolve(), source_root.resolve(), output_root.resolve()
    scene = read(source)
    node = next(n for n in scene["scene"]["nodes"] if n["id"] == "SteelcoreCrate")
    geometry_uri = node["geometries"][0]["url"].split("#")[0]
    geometry_path = asset_path(source_root, geometry_uri)
    document = read(geometry_path)
    geometry = next(g for g in document["geometry_library"] if g["id"] == "SteelcoreCrate-1")
    rods = find_rods(geometry)
    uv_uri = geometry["default_uv_set"].split("#")[0]
    uv_path = asset_path(source_root, uv_uri)
    uv_document = read(uv_path)
    uv = uv_document["uv_set_library"][0]
    vertices, faces = geometry["vertices"]["values"], geometry["polylist"]["values"]
    original_count, original_faces = len(vertices), len(faces)
    skin = next(m["skin"] for m in document["modifier_library"] if "skin" in m)
    weights = {j["id"]: dict(j["node_weights"]["values"]) for j in skin["joints"]}
    all_m13 = {v for group in rods.values() for rod in group for v in rod.vertices}
    if any(weights.get("Door", {}).get(v) != 1 or
           any(w.get(v, 0) != 0 for name, w in weights.items() if name != "Door") for v in all_m13):
        raise ValueError("M13 骨骼权重与已验证版本不同")
    uv_overrides = {(p, v): u for p, v, u in uv.get("polygon_vertex_indices", [])}
    cloned_vertices, cloned_faces = [], []
    originals = {direction: len(group) for direction, group in rods.items()}
    extents = {}
    for direction, group in rods.items():
        axis = 1 if direction == "Horizontal" else 0
        step = (group[-1].center[axis] - group[0].center[axis]) / (len(group) - 1)
        extents[direction] = [group[0].center[axis] - step, group[-1].center[axis] + step]
        template = group[0]
        while len(group) < maximum:
            clone = copy.deepcopy(template)
            remap = {v: len(vertices) + i for i, v in enumerate(template.vertices)}
            clone.vertices = [remap[v] for v in template.vertices]
            # 预留杆在基础形状中收拢为零面积，默认外观保留原来的 2 / 9 根。
            vertices.extend([template.anchor[:] for _ in template.vertices])
            cloned_vertices.extend(template.vertices)
            clone.polygons = []
            poly_map = {}
            for old in template.polygons:
                face = faces[old]
                new = len(faces)
                poly_map[old] = new
                faces.append(face[:2] + [remap[v] for v in face[2:]])
                clone.polygons.append(new)
                cloned_faces.extend((new, remap[v], uv_overrides.get((old, v), v)) for v in face[2:])
            ngons = geometry.get("n-gonlist", {}).get("values", [])
            for ngon in ngons[:]:
                if any(p in poly_map for p in ngon):
                    if not all(p in poly_map for p in ngon):
                        raise ValueError("跨铁杆的 n-gon 无法单独复制")
                    ngons.append([poly_map[p] for p in ngon])
            for joint in skin["joints"]:
                mapping = weights[joint["id"]]
                joint["node_weights"]["values"].extend([remap[v], mapping[v]]
                                                       for v in template.vertices if v in mapping)
            group.append(clone)
    count = len(vertices)
    for key in ("vertices", "polylist", "n-gonlist"):
        if key in geometry:
            geometry[key]["count"] = len(geometry[key]["values"])
    skin["vertex_count"] = count
    for joint in skin["joints"]:
        joint["node_weights"]["count"] = len(joint["node_weights"]["values"])
    added = count - original_count
    old_uvs = uv["uvs"]["values"]
    uv["vertex_count"] = count
    uv["uvs"]["values"] = old_uvs[:original_count] + [old_uvs[v] for v in cloned_vertices] + old_uvs[original_count:]
    uv["uvs"]["count"] = len(uv["uvs"]["values"])
    uv["polygon_vertex_indices"] = [[p, v, u + added if u >= original_count else u]
                                     for p, v, u in [*uv.get("polygon_vertex_indices", []), *cloned_faces]]
    modifiers = []
    for direction, label in (("Horizontal", "横杆"), ("Vertical", "竖杆")):
        modifiers.append(modifier(f"SCG_{direction}Count", label + "数量", originals[direction], maximum, integer=True))
        modifiers.append(modifier(f"SCG_{direction}Thickness", label + "粗细（倍）", 1, 3))
        axis = 1 if direction == "Horizontal" else 0
        low, high = extents[direction]
        for number in range(maximum + 1):
            if number == originals[direction]:
                continue
            offsets = []
            for index, rod in enumerate(rods[direction]):
                center = low + (high - low) * (index + 1) / (number + 1)
                shift = center - rod.center[axis]
                for v, point in zip(rod.vertices, rod.points):
                    desired = point[:] if index < number else rod.anchor[:]
                    if index < number:
                        desired[axis] += shift
                    delta = [round(desired[a] - vertices[v][a], 8) for a in range(3)]
                    if any(delta):
                        offsets.append([v, *delta])
            add_morph(modifiers, f"SCG_{direction}Layout{number:02}", offsets,
                      spline(f"SCG_{direction}Count", [int(i == number) for i in range(maximum + 1)]), count)
        # DAZ 的导入器不接受任意多输入表达式；使用原生 ERC 加法及乘法阶段。
        delta_id = f"SCG_{direction}ThicknessDelta"
        add_driver(modifiers, delta_id, [control_ref(f"SCG_{direction}Thickness"),
                                         push([0, -1]), push([3, 2]), push(2), {"op": "spline_linear"}])
        for index, rod in enumerate(rods[direction]):
            active_id = f"SCG_{direction}Active{index:02}"
            add_driver(modifiers, active_id,
                       spline(f"SCG_{direction}Count", [int(i > index) for i in range(maximum + 1)]))
            offsets = [[v, *[round(x, 8) for x in radial]] for v, radial in zip(rod.vertices, rod.radial)]
            item = add_morph(modifiers, f"SCG_{direction}Radius{index:02}", offsets, [control_ref(delta_id)], count)
            item["formulas"].append({"output": item["formulas"][0]["output"], "stage": "mult",
                                      "operations": [control_ref(active_id)]})
    replacements = {geometry_uri: GEOMETRY_URI, uv_uri: UV_URI.replace(" ", "%20")}
    document, scene, uv_document = (replace_refs(d, replacements) for d in (document, scene, uv_document))
    document["asset_info"]["id"] = GEOMETRY_URI
    uv_document["asset_info"]["id"] = UV_URI.replace(" ", "%20")
    # UV 支持资产无需携带旧模型的场景实例。
    uv_document.pop("scene", None)
    scene["asset_info"]["id"] = SCENE_URI.replace(" ", "%20")
    scene["scene"]["nodes"][0]["label"] = "SteelcoreCrate Adjustable"
    document["node_library"][0]["label"] = "SteelcoreCrate Adjustable"
    for m in modifiers:
        scene["scene"]["modifiers"].append({"id": m["id"], "url": MORPH_URI + "#" + m["id"],
                                            "parent": "#SteelcoreCrate-1" if "morph" in m else "#SteelcoreCrate",
                                            "channel": {"id": "value", "current_value": m["channel"]["value"]}})
    morph_document = {"file_version": "0.6.0.0", "asset_info": {"id": MORPH_URI, "type": "modifier"},
                      "modifier_library": modifiers,
                      # 保存的 DUF 只记录用户输入；DSF 的实例表负责重载全部内部联动。
                      "scene": {"modifiers": [{"id": m["id"] + "-1", "url": "#" + m["id"]}
                                               for m in modifiers]}}
    files = {GEOMETRY_URI: document, UV_URI: uv_document, MORPH_URI: morph_document, SCENE_URI: scene}
    destinations = [asset_path(output_root, uri) for uri in files]
    protected = {source, geometry_path, uv_path}
    if any(p in protected for p in destinations):
        raise ValueError("拒绝覆盖原始资产")
    # 只允许刷新本生成器已经创建的版本。
    manifest_path = output_root / "steelcore-grid-manifest.json"
    previous = read(manifest_path) if manifest_path.exists() else {}
    for p in destinations:
        if p.exists():
            expected = previous.get("files", {}).get(str(p.relative_to(output_root)))
            if previous.get("generator") != "make_steelcore_crate/v1" or not expected:
                raise ValueError(f"输出位置已有未知文件：{p}")
            if hashlib.sha256(p.read_bytes()).hexdigest() != expected:
                raise ValueError(f"输出文件已被另行修改，拒绝覆盖：{p}")
    for uri, data in files.items():
        write(asset_path(output_root, uri), data)
    manifest = {
        "generator": "make_steelcore_crate/v1", "source": str(source), "source_root": str(source_root),
        "source_sha256": {str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in protected},
        "maximum": maximum, "defaults": [2, 9, 1, 1], "controls": list(CONTROLS),
        "scene": SCENE_URI.lstrip("/"), "original_vertices": original_count, "vertices": count,
        "original_polygons": original_faces, "polygons": len(faces), "extents": extents,
        "files": {str(p.relative_to(output_root)): hashlib.sha256(p.read_bytes()).hexdigest() for p in destinations},
        "rods": {direction: [{"vertices": r.vertices, "polygons": r.polygons, "center": r.center,
                               "ring_size": r.ring_size, "anchor": r.anchor}
                              for r in group] for direction, group in rods.items()},
    }
    write(manifest_path, manifest)
    write(output_root / "DazFastViewer.project.json", {"version": 1, "content_roots": [str(output_root), str(source_root)]})
    (output_root / "使用说明.txt").write_text(
        "SteelcoreCrate 可调铁网\n\n"
        "将本目录的 data、Props 合并到原 SteelcoreCrate 所在的 DAZ 内容库，或将本目录另加为内容库。\n"
        "打开 Props/SteelcoreCrate/SteelcoreCrate Adjustable.duf，选中模型根节点。\n"
        f"参数位置：Morphs > SteelcoreCrate > M13 铁网。横杆、竖杆数量分别为 0～{maximum}。\n"
        "横杆粗细（倍）、竖杆粗细（倍）：1 为原尺寸，0.5 为一半，2 为两倍。默认范围 0.05～3。\n"
        "默认 2 根横杆、9 根竖杆；材质仍为 M13，开门仍使用 Door 骨骼。\n"
        "数量是离散切换；未使用杆收拢为零面积。高密度加粗会相交，请按实际间隙调节。\n"
        "依赖原产品贴图，需要保留原内容库。\n",
        encoding="utf-8")
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--content-root", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--maximum", type=int, default=20)
    args = parser.parse_args()
    manifest = build(args.source, args.content_root, args.output, args.maximum)
    print(json.dumps({k: manifest[k] for k in ("scene", "vertices", "polygons", "maximum")}, ensure_ascii=False))


if __name__ == "__main__":
    main()
