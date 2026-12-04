"""把联合验收生成的 Cycles 帧按同一个物理时刻排在一起。"""
import argparse
import json
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    folder = parser.parse_args().directory
    cases = {"ball": "落地", "cup": "注水", "arm": "挂滴"}
    results = {case: json.loads((folder / f"{case}.json").read_text(encoding="utf-8")) for case in cases}
    batch = json.loads((folder / "batch.json").read_text(encoding="utf-8"))
    step, fps = batch["sample_period_frames"], batch["fps"]
    font_file = Path("C:/Windows/Fonts/msyh.ttc")
    font = ImageFont.truetype(str(font_file), 16) if font_file.exists() else ImageFont.load_default()
    views = []
    last_frame = batch["last_frame"]
    for frame in range(0, last_frame + 1, step):
        tiles = []
        for case, label in cases.items():
            with Image.open(folder / case / "base" / "side" / f"{frame:04}.png") as source:
                w, h = source.size
                tile = Image.new("RGB", (w, h + 30), "#20262c")
                tile.paste(source.convert("RGB"), (0, 30))
            ImageDraw.Draw(tile).text((9, 4), f"{label}   {frame} 帧   {frame / fps:.2f} s", font=font, fill="white")
            tiles.append(tile)
        row = Image.new("RGB", (sum(t.width for t in tiles), tiles[0].height))
        for index, tile in enumerate(tiles):
            row.paste(tile, (index * tile.width, 0))
        views.append(row)
    views[0].save(folder / "liquid-comparison.webp", save_all=True, append_images=views[1:],
                  duration=round(1000 * step / fps), loop=0, quality=90, method=4)
    highlights = {"ball": results["ball"]["contact_frame"], "cup": 180, "arm": results["arm"]["detach_frame"]}
    for case, frame in highlights.items():
        if frame < 0:
            continue
        with Image.open(folder / case / "base" / "side" / f"{frame:04}.png") as image:
            image.save(folder / f"{case}-key.png")


if __name__ == "__main__":
    main()
