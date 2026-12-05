#!/usr/bin/env python3
"""
Кнопки кухни EAT / CANCEL из нарисованной картинки art/archive/kitchen_buttons_source.png
(1536×1024, две кнопки на прозрачном фоне, "пиксель" ≈ 8 точек).

    python3 tools/import_kitchen_btns.py

  art/kitchen/kbtn_eat.png, kbtn_cancel.png — по W×H пикселей арта (на экране ×2, см. png2lvgl.py)
"""
import pathlib
import sys

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "art" / "archive" / "kitchen_buttons_source.png"
OUT = ROOT / "art" / "kitchen"
BOXES = {"kbtn_eat": (313, 399, 758, 646), "kbtn_cancel": (792, 399, 1223, 646)}
W, H = 44, 25                      # одинаковый размер обеих кнопок (на экране 88×50)
COLORS = 16                        # палитра кнопки (берётся из исходника): полутона на краях уходят в ближайший цвет


def main():
    src = Image.open(SRC).convert("RGBA")
    for name, box in BOXES.items():
        big = src.crop(box)
        opaque = Image.new("RGB", big.size, (0, 0, 0))
        opaque.paste(big, (0, 0), big)
        pal = opaque.quantize(COLORS, method=Image.Quantize.FASTOCTREE, kmeans=4)    # цвета исходника (без фона)
        s = big.resize((W, H), Image.BOX)
        a = s.getchannel("A").point(lambda v: 255 if v > 140 else 0)
        q = s.convert("RGB").quantize(palette=pal, dither=Image.Dither.NONE).convert("RGB")
        q.putalpha(a)
        q.save(OUT / f"{name}.png")
        print(f"{name}: {W}x{H}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
