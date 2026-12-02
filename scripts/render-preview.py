"""Rasterize the C++ renderer's JSONL commands; a simulated layout, not a game capture.

Optional development tool: Python 3 + Pillow. The native DLL build does not use Python.
Run after build: python scripts/render-preview.py
"""
import json
import subprocess
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

root = Path(__file__).resolve().parents[1]
factor = 3
canvas = Image.new("RGBA", (800 * factor, 560 * factor), (43, 45, 50, 255))
fonts = {}
for index, theme in enumerate(("bloodline", "ghost")):
    output = subprocess.check_output([str(root / "bin/Release/s3_preview.exe"), theme], text=True, encoding="utf-8")
    (root / "docs" / f"preview-{theme}.jsonl").write_text(output, encoding="utf-8")
    for line in output.splitlines():
        item = json.loads(line)
        color = item["color"]
        rgba = tuple((color >> shift) & 255 for shift in (24, 16, 8, 0))
        x, y = (item["x"] + index * 400) * factor, (item["y"] + 32) * factor
        layer = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
        draw = ImageDraw.Draw(layer)
        if item["kind"] == "rect":
            draw.rectangle((x, y, x + item["width"] * factor, y + item["height"] * factor), fill=rgba)
        else:
            size = max(1, round(item["size"] * factor))
            weight = "SemiBold" if item["size"] >= 18 else "Regular"
            key = (size, weight)
            if key not in fonts:
                fonts[key] = ImageFont.truetype(str(root / "assets" / f"Inter-{weight}.ttf"), size)
            draw.text((x, y), item["text"], font=fonts[key], fill=rgba, anchor="lt")
        canvas = Image.alpha_composite(canvas, layer)
draw = ImageDraw.Draw(canvas)
label_font = ImageFont.truetype(str(root / "assets/Inter-Regular.ttf"), 13 * factor)
draw.text((24 * factor, 18 * factor), "BLOODLINE — identité officielle", font=label_font, fill="white", anchor="lt")
draw.text((424 * factor, 18 * factor), "GHOST — défaut provisoire", font=label_font, fill="white", anchor="lt")
draw.text((24 * factor, 530 * factor), "Aperçu simulé du renderer C++ · aucune capture en jeu", font=label_font, fill=(200, 200, 205), anchor="lt")
canvas.resize((800, 560), Image.Resampling.LANCZOS).convert("RGB").save(root / "docs/preview.png")
print(root / "docs/preview.png")
