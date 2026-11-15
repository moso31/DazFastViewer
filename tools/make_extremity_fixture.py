"""从只读 DUFEX 提取 big_01 本体和已保存参数；用于手脚形状的独立验收。"""
import gzip
import hashlib
import json
import sys
from pathlib import Path
from urllib.parse import unquote

source, destination = Path(sys.argv[1]), Path(sys.argv[2])
raw = source.read_bytes()
saved = json.loads(gzip.decompress(raw) if raw[:2] == b"\x1f\x8b" else raw)
archive = saved["archives"][saved["source_archive"]]
document = json.loads(next(iter(archive.values()))["document"])
scene = document["scene"]
figure = next(n for n in scene["nodes"] if n.get("label") == "big_01")
kept = {figure["id"]}
reference = lambda s: unquote(s).removeprefix("#")
while True:
    before = len(kept)
    for node in scene["nodes"]:
        if not node.get("geometries") and reference(node.get("parent", "")) in kept:
            kept.add(node["id"])
    if len(kept) == before:
        break
scene["nodes"] = [n for n in scene["nodes"] if n["id"] in kept]
geometries = {g["id"] for g in figure["geometries"]}
scene["modifiers"] = [m for m in scene["modifiers"] if reference(m.get("parent", "")) in kept | geometries]
scene["materials"] = [m for m in scene["materials"] if reference(m.get("geometry", "")) in geometries]
scene["animations"] = []
scene.pop("extra", None)
target = figure["id"] + "/" + figure["geometries"][0]["id"]
state = saved["state"]
state["objects"] = {target: state["objects"][target]}
state["poses"] = {figure["id"]: state["poses"][figure["id"]]}
for key in ("materials", "groups", "instance_ground", "node_properties", "parameter_settings", "subdivision"):
    state[key] = {}
for key in ("lights", "pins", "waters", "clouds"):
    state[key] = []
state.pop("view", None)
destination.mkdir(parents=True, exist_ok=True)
(destination / "big01.duf").write_text(json.dumps(document, ensure_ascii=False), encoding="utf-8")
(destination / "big01-state.json").write_text(json.dumps(state, ensure_ascii=False), encoding="utf-8")
(destination / "source.json").write_text(json.dumps({"source": str(source), "sha256": hashlib.sha256(raw).hexdigest(), "target": target}, indent=2), encoding="utf-8")
print(target)
