"""分析 --navigation-benchmark 或 --navigation-bursts 的独立相机帧，忽略同一机位的重复交换。"""
import argparse
import csv
import json
import math
from pathlib import Path


def distribution(values):
    if not values:
        return None
    ordered = sorted(values)
    return {
        "count": len(values),
        "p50": round(ordered[math.ceil(len(ordered) * .50) - 1], 3),
        "p95": round(ordered[math.ceil(len(ordered) * .95) - 1], 3),
        "p99": round(ordered[math.ceil(len(ordered) * .99) - 1], 3),
        "max": round(ordered[-1], 3),
        "over_60hz": sum(v > 1000 / 60 for v in values),
    }


def check_handoff(folder, result, rows, realtime):
    epoch = result["epoch"]
    submitted = {int(r["frame_id"]): r for r in rows if r["event"] == "present_submitted"}
    early = result["early_frames"]
    if not early or early[0]["samples"] != result["samples"]:
        raise ValueError("缺少光追接管帧的采样记录")
    for index, frame in enumerate(early, 1):
        suffix = "" if index == 1 else f"-{index}"
        image = folder / f"cycles-{epoch}{suffix}.png"
        if not image.is_file():
            raise ValueError(f"缺少光追对照图 {image}")
        row = submitted.get(frame["id"])
        if not row or int(row["camera_epoch"]) != frame["render_epoch"] or any(
            int(row[key]) != frame[key] for key in ("samples", "width", "height")
        ):
            raise ValueError(f"第 {index} 张光追图与实际提交的画面不匹配")
    if realtime:
        first = next((r for r in rows if r["event"] == "cycles_camera_present"
                      and int(r["camera_epoch"]) == epoch), None)
        if not first or int(first["frame_id"]) != early[0]["id"]:
            raise ValueError("光追对照图错过了实时预览切换到光追的首帧")
        if not (folder / f"realtime-{epoch}.png").is_file():
            raise ValueError("缺少最后一个机位的实时预览")
        result["handoff_ms"] = round(float(first["value_ms"]), 3)


def gaps(groups):
    return [(b - a) * 1000 for times in groups for a, b in zip(times, times[1:])]


def movement_groups(rows, result, inputs, frames):
    if not result.get("bursts"):
        return [list(inputs.values())], [[float(r["seconds"]) for r in frames.values()]]
    # 按输入所属的手势归组。最后一个机位可能在松开后才显示，
    # 但下一轮已开始后才到达的旧帧不能算成新的响应。
    starts = [float(r["seconds"]) for r in rows if r["event"] == "navigation_drag_begin"]
    stops = [float(r["seconds"]) for r in rows if r["event"] == "navigation_drag_end"]
    if not starts or len(starts) != len(stops):
        raise ValueError("缺少拖动开始或结束记录")
    input_groups, times, drags = [], [], []
    for i, (a, b, limit) in enumerate(zip(starts, stops, starts[1:] + [math.inf])):
        epochs = [e for e, t in inputs.items() if a <= t <= b]
        group = [float(frames[e]["seconds"]) for e in epochs if e in frames]
        if not group or group[0] > b or group[-1] >= limit:
            raise ValueError(f"拖动期间没有及时呈现新机位，开始时间 {a}")
        drags.append({
            "pause_ms": round((a - stops[i - 1]) * 1000, 2) if i else None,
            "first_ms": round((group[0] - inputs[epochs[0]]) * 1000, 2),
            "frames": len(group),
        })
        input_groups.append([inputs[e] for e in epochs])
        times.append(group)
    if sum(map(len, times)) != len(frames):
        raise ValueError("存在无法归入拖动区间的画面")
    result["drag_count"] = len(times)
    result["drags"] = drags
    result["scene_snapshots"] = sum(r["event"] == "navigation_snapshot" and float(r["seconds"]) >= starts[0] for r in rows)
    result["crowd_updates"] = sum(r["event"] == "navigation_crowd" and float(r["seconds"]) >= starts[0] for r in rows)
    result["drag_resets"] = sum(
        any(a <= float(r["seconds"]) <= b for a, b in zip(starts, stops))
        for r in rows if r["event"] == "edit_reset"
    )
    result["history_ms"] = distribution([float(r["value_ms"]) for r in rows if r["event"] == "navigation_history_tick"])
    return input_groups, times


def analyze(folder, require_optix=False):
    result = json.loads((folder / "navigation.json").read_text(encoding="utf-8"))
    with (folder / "events.csv").open(encoding="utf-8", newline="") as stream:
        rows = list(csv.DictReader(stream))
    # 相机定时器驱动 2.5 秒，预热、停稳后的光追替换和初始取景不计入移动帧。
    inputs = {int(r["camera_epoch"]): float(r["seconds"]) for r in rows if r["event"] == "camera_input"}
    end = inputs[result["epoch"]]
    if "start_epoch" in result:
        inputs = {e: t for e, t in inputs.items() if result["start_epoch"] < e <= result["epoch"]}
    else:
        inputs = {e: t for e, t in inputs.items() if end - 2.5 <= t <= end}
    frames = {}
    gpu = []
    for row in rows:
        epoch = int(row["camera_epoch"])
        if epoch not in inputs:
            continue
        event = row["event"]
        if event == "navigation_gpu":
            gpu.append(float(row["value_ms"]))
        if event in ("navigation_present", "cycles_camera_present") and epoch not in frames:
            if event == "navigation_present" and (
                int(row["width"]) != result["width"] or int(row["height"]) != result["height"]
            ):
                raise ValueError(f"实时预览尺寸不匹配，机位 {epoch}")
            frames[epoch] = row
    if len(frames) < 2:
        raise ValueError("有效移动帧不足")
    if "early_frames" in result:
        check_handoff(folder, result, rows, frames.get(result["epoch"], {}).get("event") == "navigation_present")
    input_groups, times = movement_groups(rows, result, inputs, frames)
    result["realtime"] = sum(r["event"] == "navigation_present" for r in frames.values())
    result["cycles"] = len(frames) - result["realtime"]
    # 按相机序号核对实际显示的快照。静止时 Cycles 网格数不能证明移动帧使用了微观几何。
    rays = {int(r["camera_epoch"]): int(r["frame_id"]) for r in rows if r["event"] == "optix_present"}
    detail = [rays[e] for e, r in frames.items() if e in rays and r["event"] == "navigation_present"]
    result["optix_frames"] = len(detail)
    if detail:
        result["optix_micro_min"] = min(detail)
        result["optix_micro_max"] = max(detail)
        for key in ("optix_shared_gas_bytes", "optix_preview_bytes"):
            result[key] = max((int(r["frame_id"]) for r in rows if r["event"] == key), default=0)
    if require_optix:
        if not detail or len(detail) != result["realtime"] or not result["optix_shared_gas_bytes"]:
            raise ValueError("移动帧未全部使用共享 OptiX 加速结构")
        if result.get("micro_triangles") and not max(detail):
            raise ValueError("移动帧没有使用微观网格")
    duration = result.get("duration", 2.5)
    if result.get("bursts"):
        # 排除刻意停顿，按各轮从首次输入到最后一张移动画面的时间合计。
        duration = sum(f[-1] - i[0] for i, f in zip(input_groups, times))
        result["moving_seconds"] = round(duration, 3)
    result["fps"] = round(len(frames) / duration, 1)
    # 首次交换可能已合并多个输入，单看最后一次输入的延迟会漏掉这段等待。
    first = [(f[0] - i[0]) * 1000 for i, f in zip(input_groups, times)]
    result["first_present_ms"] = round(first[0], 3)
    result["starts_ms"] = distribution(first)
    result["input_interval_ms"] = distribution(gaps(input_groups))
    result["interval_ms"] = distribution(gaps(times))
    result["latency_ms"] = distribution([float(row["value_ms"]) for row in frames.values()])
    result["gpu_ms"] = distribution(gpu)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--require-optix", action="store_true", help="校验预览确实使用共享加速结构")
    parser.add_argument("folders", nargs="+", type=Path)
    args = parser.parse_args()
    for directory in args.folders:
        print(directory.name, json.dumps(analyze(directory, args.require_optix), ensure_ascii=False))
