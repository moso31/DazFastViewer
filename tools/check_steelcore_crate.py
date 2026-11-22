"""验证生成的 SteelcoreCrate 资产、ERC 组合以及 DAZ 实际求值结果。"""
from __future__ import annotations

import argparse
from bisect import bisect_right
import hashlib
import json
import math
from pathlib import Path

from make_steelcore_crate import GEOMETRY_URI, MORPH_URI, UV_URI, asset_path, read, write


def formula(operations, inputs):
    stack = []
    for op in operations:
        name = op["op"]
        if name == "push":
            stack.append(inputs[op["url"].split("#")[1].split("?")[0]] if "url" in op else op["val"])
        elif name == "sub":
            right = stack.pop()
            stack.append(stack.pop() - right)
        elif name == "mult":
            stack.append(stack.pop() * stack.pop())
        elif name in ("spline_constant", "spline_linear"):
            count = stack.pop()
            keys = stack[-count:]
            del stack[-count:]
            x = stack.pop()
            index = max(0, bisect_right([k[0] for k in keys], x) - 1)
            result = keys[index][1]
            if name == "spline_linear" and index + 1 < len(keys):
                left, right = keys[index], keys[index + 1]
                fraction = max(0, (x - left[0]) / (right[0] - left[0]))
                result += fraction * (right[1] - left[1])
            stack.append(result)
        else:
            raise AssertionError(f"未知运算 {name}")
    assert len(stack) == 1
    return stack[0]


class Asset:
    def __init__(self, root):
        self.root = root
        self.manifest = read(root / "steelcore-grid-manifest.json")
        self.geometry_document = read(asset_path(root, GEOMETRY_URI))
        self.geometry = self.geometry_document["geometry_library"][0]
        self.modifiers = read(asset_path(root, MORPH_URI))["modifier_library"]
        self.rods = self.manifest["rods"]
        self.grid = {v for rods in self.rods.values() for rod in rods for v in rod["vertices"]}

    def evaluate(self, values):
        inputs = dict(zip(self.manifest["controls"], values))
        result = {i: self.geometry["vertices"]["values"][i][:] for i in self.grid}
        for modifier in self.modifiers:
            if "formulas" not in modifier:
                continue
            weight = modifier["channel"]["value"]
            for f in modifier["formulas"]:
                value = formula(f["operations"], inputs)
                if f.get("stage") == "mult":
                    weight *= value
                else:
                    weight += value
            inputs[modifier["id"]] = weight
            if "morph" not in modifier:
                continue
            if weight:
                for v, dx, dy, dz in modifier["morph"]["deltas"]["values"]:
                    p = result[v]
                    p[0] += dx * weight
                    p[1] += dy * weight
                    p[2] += dz * weight
        return result

    def check_shape(self, points, values, baseline):
        for d, direction in enumerate(("Horizontal", "Vertical")):
            axis = 1 - d
            centers = []
            for index, rod in enumerate(self.rods[direction]):
                ids = rod["vertices"]
                origin = points[ids[0]]
                span = max(math.dist(origin, points[v]) for v in ids)
                if index >= values[d]:
                    assert span < .001, (values, direction, index, "隐藏杆仍有面积")
                    continue
                assert span > 50, (values, direction, index, "杆长度改变")
                ring = ids[:rod["ring_size"]]
                center = [sum(points[v][a] for v in ring) / len(ring) for a in range(3)]
                centers.append(center[axis])
                for offset in range(0, len(ids), rod["ring_size"]):
                    ring = ids[offset:offset + rod["ring_size"]]
                    actual = math.dist(points[ring[0]], points[ring[len(ring) // 2]])
                    expected = math.dist(baseline[ring[0]], baseline[ring[len(ring) // 2]]) * values[d + 2]
                    assert abs(actual - expected) < .001, (values, direction, index, "粗细错误")
            low, high = self.manifest["extents"][direction]
            for index, center in enumerate(centers):
                expected = low + (high - low) * (index + 1) / (values[d] + 1)
                assert abs(center - expected) < .001, (values, direction, index, "间距不均匀")

    def check_assets(self):
        manifest = self.manifest
        for path, sha in manifest["source_sha256"].items():
            assert hashlib.sha256(Path(path).read_bytes()).hexdigest() == sha, "原文件发生变化"
        for path, sha in manifest["files"].items():
            assert hashlib.sha256((self.root / path).read_bytes()).hexdigest() == sha, "生成文件校验失败"
        original_scene = read(Path(manifest["source"]))
        original_uri = original_scene["scene"]["nodes"][0]["geometries"][0]["url"]
        source_root = Path(manifest["source_root"])
        original_document = read(asset_path(source_root, original_uri))
        original = original_document["geometry_library"][0]
        n, f = manifest["original_vertices"], manifest["original_polygons"]
        assert self.geometry["vertices"]["values"][:n] == original["vertices"]["values"]
        assert self.geometry["polylist"]["values"][:f] == original["polylist"]["values"]
        before = next(m["skin"] for m in original_document["modifier_library"] if "skin" in m)
        after = next(m["skin"] for m in self.geometry_document["modifier_library"] if "skin" in m)
        for old, new in zip(before["joints"], after["joints"]):
            weights = new["node_weights"]["values"]
            assert [item for item in weights if item[0] < n] == old["node_weights"]["values"]
            assert all(old["id"] == "Door" and weight == 1 for vertex, weight in weights if vertex >= n)
        assert len(dict(next(j for j in after["joints"] if j["id"] == "Door")["node_weights"]["values"])) == 14178 + manifest["vertices"] - n
        old_uv = read(asset_path(source_root, original["default_uv_set"]))["uv_set_library"][0]
        new_uv = read(asset_path(self.root, UV_URI))["uv_set_library"][0]
        old_overrides = {(p, v): u for p, v, u in old_uv["polygon_vertex_indices"]}
        new_overrides = {(p, v): u for p, v, u in new_uv["polygon_vertex_indices"]}

        def check_face(old_index, new_index):
            old_face = original["polylist"]["values"][old_index]
            new_face = self.geometry["polylist"]["values"][new_index]
            assert old_face[:2] == new_face[:2] and len(old_face) == len(new_face)
            for ov, nv in zip(old_face[2:], new_face[2:]):
                assert old_uv["uvs"]["values"][old_overrides.get((old_index, ov), ov)] == new_uv["uvs"]["values"][new_overrides.get((new_index, nv), nv)], "UV 接缝改变"

        for index in range(f):
            check_face(index, index)
        for direction, default in (("Horizontal", 2), ("Vertical", 9)):
            rods = self.rods[direction]
            for rod in rods[default:]:
                for op, np in zip(rods[0]["polygons"], rod["polygons"]):
                    check_face(op, np)
        for m in self.modifiers:
            if "morph" in m:
                assert m["morph"]["vertex_count"] == manifest["vertices"]
                assert all(v in self.grid for v, *_ in m["morph"]["deltas"]["values"]), "Morph 触及 M13 以外的顶点"
        morph_document = read(asset_path(self.root, MORPH_URI))
        assert {m["url"] for m in morph_document["scene"]["modifiers"]} == {"#" + m["id"] for m in self.modifiers}, "缺少 DAZ 重载时自动实例化的联动"
        return {"original_unchanged": True, "uv_corners_preserved": True, "door_weights_preserved": True}


def check(root, native_output=None):
    asset = Asset(root)
    report = asset.check_assets()
    maximum = asset.manifest["maximum"]
    baseline = asset.evaluate([maximum, maximum, 1, 1])
    cases = 0
    for horizontal in range(maximum + 1):
        for vertical in range(maximum + 1):
            # 每对数量同时覆盖不同粗细，保证隐藏与粗细之间的乘法联动正确。
            values = [horizontal, vertical, (.05, .5, 1, 2, 3)[horizontal % 5],
                      (3, 2, 1, .5, .05)[vertical % 5]]
            asset.check_shape(asset.evaluate(values), values, baseline)
            cases += 1
    default = asset.evaluate([2, 9, 1, 1])
    original_count = asset.manifest["original_vertices"]
    assert all(default[v] == asset.geometry["vertices"]["values"][v] for v in asset.grid if v < original_count)
    report["count_thickness_combinations"] = cases
    if native_output:
        native = read(native_output / "daz-check.json")
        assert native["status"] == "PASS", native
        errors = {}
        for case in native["cases"]:
            path = native_output / (case["name"] + "-vertices.json")
            if path.exists():
                actual = dict(read(path))
                expected = asset.evaluate(case["values"])
                error = max(math.dist(actual[v], expected[v]) for v in asset.grid)
                assert error < .002, (case["name"], "DAZ / ERC 结果不一致", error)
                asset.check_shape(actual, case["values"], baseline)
                errors[case["name"]] = error
        report["daz_max_vertex_error_cm"] = errors
        report["daz_cases"] = len(native["cases"])
        report["daz_roundtrip"] = native["roundtrip"]
        report["daz_door"] = native["door"]
        report["daz_original_independent"] = native["independent"]
    report["status"] = "PASS"
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("content", type=Path)
    parser.add_argument("--native-output", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    report = check(args.content, args.native_output)
    write(args.output, report)
    print(json.dumps(report, ensure_ascii=False))


if __name__ == "__main__":
    main()
