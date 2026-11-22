"""核对玻璃门的原资产、UV、独立材质以及隐藏铁网的 ERC 组合。"""
import argparse
import hashlib
import json
import math
from pathlib import Path

from make_steelcore_crate import read, write, asset_path
from make_steelcore_glass import GEOMETRY_URI, MORPH_URI, UV_URI, SCENE_URI
from check_steelcore_crate import Asset


def check(root, native):
    manifest = read(root / "steelcore-glass-manifest.json")
    for path, sha in manifest["source_sha256"].items():
        assert hashlib.sha256(Path(path).read_bytes()).hexdigest() == sha, path
    for path, sha in manifest["files"].items():
        assert hashlib.sha256((root/path).read_bytes()).hexdigest() == sha, path
    document = read(asset_path(root, GEOMETRY_URI))
    geometry = document["geometry_library"][0]
    source_root = Path(manifest["source_root"])
    source = read(Path(manifest["source"]))
    original_document = read(asset_path(source_root, source["scene"]["nodes"][0]["geometries"][0]["url"]))
    original = original_document["geometry_library"][0]
    n, f = original["vertices"]["count"], original["polylist"]["count"]
    assert geometry["vertices"]["values"][:n] == original["vertices"]["values"]
    assert geometry["polylist"]["values"][:f] == original["polylist"]["values"]
    old_uv = read(asset_path(source_root, original["default_uv_set"]))["uv_set_library"][0]
    new_uv = read(asset_path(root, UV_URI))["uv_set_library"][0]
    overrides = [{(p, v): u for p, v, u in uv["polygon_vertex_indices"]} for uv in (old_uv, new_uv)]
    for p, face in enumerate(original["polylist"]["values"]):
        for v in face[2:]:
            assert old_uv["uvs"]["values"][overrides[0].get((p, v), v)] == new_uv["uvs"]["values"][overrides[1].get((p, v), v)]
    skins = [next(m["skin"] for m in d["modifier_library"] if "skin" in m) for d in (original_document, document)]
    for before, after in zip(skins[0]["joints"], skins[1]["joints"]):
        weights = after["node_weights"]["values"]
        assert [w for w in weights if w[0] < n] == before["node_weights"]["values"]
        assert all(after["id"] == "Door" and w == 1 for v, w in weights if v >= n)
    scene = read(asset_path(root, SCENE_URI))
    assert geometry["polygon_material_groups"]["values"] == original["polygon_material_groups"]["values"]+["Glass"]
    assert scene["material_library"][:-1] == source["material_library"]
    assert scene["material_library"][-1]["id"] == "Glass"
    modifiers = read(asset_path(root, MORPH_URI))["modifier_library"]
    grid = {v for rods in manifest["rods"].values() for rod in rods for v in rod["vertices"]}
    glass = set(manifest["glass_vertices"])
    for m in modifiers:
        if "morph" not in m:
            continue
        assert m["morph"]["vertex_count"] == manifest["vertices"]
        allowed = glass if m["id"] == "SCG_GlassDoorClearance" else grid
        assert all(d[0] in allowed for d in m["morph"]["deltas"]["values"])
    # 复用已独立验证的铁杆几何约束，覆盖隐藏与恢复，而不是只核对生成脚本输出。
    asset = Asset.__new__(Asset)
    asset.geometry = geometry
    asset.manifest = {**manifest["base_manifest"], "controls": manifest["controls"]}
    asset.modifiers = [m for m in modifiers if m["id"] != "SCG_GlassDoorClearance"]
    asset.grid, asset.rods = grid, manifest["rods"]
    baseline = asset.evaluate([20, 20, 1, 1, 0])
    for h in range(21):
        for v in range(21):
            values = [h, v, (.05, .5, 1, 2, 3)[h % 5], (3, 2, 1, .5, .05)[v % 5], 0]
            asset.check_shape(asset.evaluate(values), values, baseline)
            hidden = asset.evaluate([*values[:4], 1])
            for rods in asset.rods.values():
                for rod in rods:
                    assert max(math.dist(hidden[rod["vertices"][0]], hidden[i]) for i in rod["vertices"]) < .001
    native_report = read(native/"daz-check.json")
    assert native_report["status"] == "PASS"
    errors = {}
    for case in native_report["cases"]:
        path = native/(case["name"]+"-vertices.json")
        if path.exists():
            actual, expected = read(path), asset.evaluate(case["values"])
            error = max(math.dist(actual[i], expected[i]) for i in grid)
            assert error < .002, (case["name"], error)
            errors[case["name"]] = error
    return {"status": "PASS", "original_unchanged": True, "original_mesh_uv_weights_preserved": True,
            "materials_preserved": 15, "glass_surface": "Glass", "count_thickness_hide_cases": 882,
            "daz_max_vertex_error_cm": errors, "daz_roundtrip": native_report["roundtrip"],
            "presets": native_report["presets"]}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("content", type=Path)
    parser.add_argument("native", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    report = check(args.content, args.native)
    write(args.output, report)
    print(json.dumps(report, ensure_ascii=False))
