#!/usr/bin/env python3
"""
Кухня (локация еды) из нарисованной картинки art/archive/kitchen_source.webp (1254×1254, круг на чёрном).

    python3 tools/make_kitchen.py

  art/bg/bg_kitchen.png      — фон 156×156 (без рамки круга, на весь экран)
  art/kitchen/kit_table.png  — стол отдельно (столешница со скатертью): рисуется поверх яйца,
                               поэтому яйцо стоит "за столом". Положение — TABLE_X/TABLE_Y ниже
                               (их же надо держать в ui.cpp: KIT_TABLE_X / KIT_TABLE_Y).
"""
import pathlib
import sys

from PIL import Image, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "art" / "archive" / "kitchen_source.webp"
CROP = (72, 72, 1182, 1182)      # внутренняя часть круга без розовой рамки
N = 156
# Стол в пикселях арта 156×156: столешница — эллипс, скатерть свисает прямоугольником
TABLE_ELLIPSE = (45, 99, 112, 120)
CLOTH = (64, 98, 93, 128)


def main():
    src = Image.open(SRC).convert("RGB")
    bg = src.crop(CROP).resize((N, N), Image.BOX)
    (ROOT / "art" / "bg").mkdir(exist_ok=True)
    bg.save(ROOT / "art" / "bg" / "bg_kitchen.png")
    mask = Image.new("L", (N, N), 0)
    d = ImageDraw.Draw(mask)
    d.ellipse(TABLE_ELLIPSE, fill=255)
    d.rectangle((CLOTH[0], CLOTH[1], CLOTH[2] - 1, CLOTH[3] - 1), fill=255)
    table = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    table.paste(bg.convert("RGBA"), (0, 0), mask)
    bb = table.getbbox()
    (ROOT / "art" / "kitchen").mkdir(exist_ok=True)
    table.crop(bb).save(ROOT / "art" / "kitchen" / "kit_table.png")
    print(f"bg_kitchen 156x156; kit_table {bb[2] - bb[0]}x{bb[3] - bb[1]} at ({bb[0]}, {bb[1]})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
