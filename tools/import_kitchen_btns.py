#!/usr/bin/env python3
"""
Кнопки кухни из нарисованных картинок (1536×1024, по две кнопки на прозрачном фоне):
  art/archive/kitchen_buttons_source.png — EAT / CANCEL
  art/archive/kitchen_arrows_source.png  — стрелки листания еды

    python3 tools/import_kitchen_btns.py

  art/kitchen/kbtn_eat.png, kbtn_cancel.png (44×25), kbtn_prev.png, kbtn_next.png (24×24)
  — пиксели арта, на экране ×2 (см. png2lvgl.py)
"""
import pathlib
import sys

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
ARC = ROOT / "art" / "archive"
OUT = ROOT / "art" / "kitchen"
# (исходник, рамка кнопки в нём, размер в пикселях арта)
BTNS = {
    "kbtn_eat":    ("kitchen_buttons_source.png", (313, 399, 758, 646), (44, 25)),   # на экране 88×50
    "kbtn_cancel": ("kitchen_buttons_source.png", (792, 399, 1223, 646), (44, 25)),
    "kbtn_prev":   ("kitchen_arrows_source.png", (458, 396, 705, 638), (24, 24)),    # на экране 48×48
    "kbtn_next":   ("kitchen_arrows_source.png", (823, 396, 1070, 638), (24, 24)),
}
INK = (68, 41, 62)                 # цвет обводки (как в исходниках)
INK_FRAC = 0.30
COLORS = 16                        # палитра кнопки (берётся из исходника): полутона на краях уходят в ближайший цвет


def main():
    for name, (file, box, (W, H)) in BTNS.items():
        big = Image.open(ARC / file).convert("RGBA").crop(box)
        opaque = Image.new("RGB", big.size, (0, 0, 0))
        opaque.paste(big, (0, 0), big)
        pal = opaque.quantize(COLORS, method=Image.Quantize.FASTOCTREE, kmeans=4)    # цвета исходника (без фона)
        s = big.resize((W, H), Image.BOX)
        a = s.getchannel("A").point(lambda v: 255 if v > 140 else 0)
        q = s.convert("RGB").quantize(palette=pal, dither=Image.Dither.NONE).convert("RGB")
        # тонкая тёмная обводка при уменьшении превращается в серую кашу: если в клетке
        # заметная доля обводки — клетка целиком цвета обводки
        dk = Image.new("L", big.size, 0)
        dk.paste(opaque.convert("L").point(lambda v: 255 if v < 90 else 0), (0, 0), big.getchannel("A"))
        frac = dk.resize((W, H), Image.BOX).load()
        qp = q.load()
        for y in range(H):
            for x in range(W):
                if frac[x, y] > INK_FRAC * 255:
                    qp[x, y] = INK
        q.putalpha(a)
        q.save(OUT / f"{name}.png")
        print(f"{name}: {W}x{H}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
