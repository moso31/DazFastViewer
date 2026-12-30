"""将网页与本地样式、脚本合成一个可离线运行的 HTML 文件。"""

from pathlib import Path
import re


def main():
    source = Path(__file__).resolve().parent
    page = (source / "index.html").read_text(encoding="utf-8")
    css = (source / "style.css").read_text(encoding="utf-8")
    page = page.replace('<link rel="stylesheet" href="style.css">', f"<style>\n{css}</style>")

    def inline(match):
        script = (source / match[1]).read_text(encoding="utf-8")
        return f"<script>\n{script}</script>"

    page = re.sub(r'<script src="([\w.-]+\.js)"></script>', inline, page)
    output = source.parents[1] / "out" / "organic-cavity" / "OrganicCavity.html"
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(page, encoding="utf-8", newline="\n")
    print(output)


if __name__ == "__main__":
    main()
