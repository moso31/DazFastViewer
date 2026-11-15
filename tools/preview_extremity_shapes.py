"""把验收工具导出的真实形变网格绘成固定正交视角对照，不修改模型或参考图片。"""
import json
import sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFont

folder = Path(sys.argv[1])
data = json.loads((folder / "geometry.json").read_text())
triangles = np.array(data["triangles"], dtype=int)
variants = {k: np.asarray(v) for k, v in data["variants"].items()}
groups = data["groups"]
font = ImageFont.truetype("C:/Windows/Fonts/msyh.ttc", 24)
small = ImageFont.truetype("C:/Windows/Fonts/msyh.ttc", 18)


def sheet(name, selected, region, axes):
    group_ids = [i for i, g in enumerate(groups) if g.startswith("l") and any(w.lower() in g.lower() for w in region)]
    faces = triangles[np.isin(triangles[:, 3], group_ids), :3]
    assert len(faces), (region, groups)
    ids = np.unique(faces)
    right, up, view = np.asarray(axes, dtype=float)
    right /= np.linalg.norm(right)
    up /= np.linalg.norm(up)
    view /= np.linalg.norm(view)
    points = np.concatenate([variants[key][ids] for key, title in selected])
    xy = np.stack([points @ right, points @ up], axis=1)
    lo, hi = xy.min(axis=0), xy.max(axis=0)
    width, height = 430, 640
    scale = min((width - 50) / (hi[0] - lo[0]), (height - 110) / (hi[1] - lo[1]))
    center = (lo + hi) / 2
    canvas = Image.new("RGB", (width * len(selected), height), (239, 241, 244))
    draw = ImageDraw.Draw(canvas)
    for k, (key, title) in enumerate(selected):
        verts = variants[key]
        p = verts[faces]
        normals = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
        normals /= np.maximum(np.linalg.norm(normals, axis=1)[:, None], 1e-12)
        light = view + up * .4 + right * .35
        light /= np.linalg.norm(light)
        # 双面灰模，深度排序；统一相机与尺度用于比较几何轮廓。
        intensity = np.clip(.47 + .48 * np.abs(normals @ light), .25, 1)
        depth = p.mean(axis=1) @ view
        projected = np.stack([verts @ right, verts @ up], axis=1)
        projected = (projected - center) * scale
        projected[:, 0] += width * (k + .5)
        projected[:, 1] = height * .54 - projected[:, 1]
        for f in np.argsort(depth):
            color = tuple(int(c * intensity[f]) for c in (199, 173, 151))
            draw.polygon([tuple(v) for v in projected[faces[f]]], fill=color)
        draw.text((width * k + 18, 15), title, font=font, fill=(30, 40, 55))
        draw.text((width * k + 18, height - 35), "big_01 · 同视角 / 同尺度", font=small, fill=(75, 85, 100))
    canvas.save(folder / f"{name}.png")


hand = ["Hand", "Carpal", "Thumb", "Index", "Mid", "Ring", "Pinky"]
foot = ["Foot", "Metatarsal", "Toe"]
# 手部以真实静止网格的长轴估计正交视角，排除脚趾同名分组。
hand_ids = [i for i, g in enumerate(groups) if g.startswith("l") and any(w.lower() in g.lower() for w in hand) and "toe" not in g.lower()]
hand = [groups[i][1:] for i in hand_ids]
hand_vertices = variants["original"][np.unique(triangles[np.isin(triangles[:, 3], hand_ids), :3])]
_, _, basis = np.linalg.svd(hand_vertices - hand_vertices.mean(axis=0), full_matrices=False)
up, right, view = basis[0], basis[1], basis[2]
if up[0] < 0:
    up = -up
sheet("hands", [("original", "当前形状"), ("DFV_Extremity_finger_taper", "指尖收细 = 1"), ("DFV_Extremity_knuckles", "骨节突出 = 1"), ("combined", "组合调节")], hand, [right, up, view])
sheet("feet", [("original", "当前形状"), ("DFV_Extremity_toe_2_length", "第二趾长度 = 1"), ("DFV_Extremity_bigtoe_angle", "拇趾偏斜 = 1"), ("bigtoe_out", "拇趾偏斜 = -1"), ("combined", "组合调节")], foot, [[1, 0, 0], [0, -1, 0], [0, 0, 1]])
sheet("heels", [("original", "当前形状"), ("DFV_Extremity_forefoot_width", "前掌宽度 = 1"), ("DFV_Extremity_heel_width", "脚跟宽度 = 1"), ("DFV_Extremity_arch", "足弓高度 = 1")], foot, [[1, 0, 0], [0, -1, 0], [0, 0, 1]])
sheet("feet-side", [("original", "当前形状"), ("DFV_Extremity_instep", "足背高度 = 1"), ("DFV_Extremity_heel_fullness", "脚跟饱满 = 1"), ("DFV_Extremity_arch", "足弓高度 = 1")], foot, [[0, -1, 0], [0, 0, 1], [-1, 0, 0]])
print(folder)
