#!/usr/bin/env python3
"""
Кухня (локация еды) из нарисованной картинки art/archive/kitchen_source.webp (1254×1254, круг на чёрном).

    python3 tools/make_kitchen.py

  art/bg/bg_kitchen.png      — фон 156×156 (без рамки круга, на весь экран)
  art/bg/fx_kgarland/ fx_oven/ — мерцание гирлянды и огня в духовке (кадры поверх фона)
  Tamagotchi/src/sprites/kitchen_fx.h — окно кухни для снега (снег рисует сама плата)
  art/kitchen/kit_table.png  — стол отдельно (столешница со скатертью): рисуется поверх яйца,
                               поэтому яйцо стоит "за столом". Положение — TABLE_X/TABLE_Y ниже
                               (их же надо держать в ui.cpp: KIT_TABLE_X / KIT_TABLE_Y).
"""
import math
import pathlib
import shutil
import sys

from PIL import Image, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "art" / "archive" / "kitchen_source.webp"
CROP = (72, 72, 1182, 1182)      # внутренняя часть круга без розовой рамки
N = 156
# Стол в пикселях арта 156×156: столешница — эллипс, скатерть свисает прямоугольником
TABLE_ELLIPSE = (45, 99, 112, 120)
CLOTH = (64, 98, 93, 128)
WINDOW = (52, 24, 97, 62)        # окно (x0, y0, x1, y1) — внутри падает снег
GARLAND = (18, 4, 132, 30)
OVEN = (124, 95, 147, 105)       # стекло духовки с огнём
HDR = ROOT / "Tamagotchi" / "src" / "sprites" / "kitchen_fx.h"


def is_glass(p):                 # небо, ели и снег за окном (не рама и не шторы)
    r, g, b = p[:3]
    return b > r + 10 or (r > 170 and g > 170 and b > 170)


def brighten(p, k):
    return tuple(max(0, min(255, int(c * k))) for c in p[:3])


def save_frames(folder, frames, base, anchor):
    d = ROOT / "art" / "bg" / folder
    if d.exists():
        shutil.rmtree(d)
    d.mkdir(parents=True)
    bp = base.load()
    for i, fr in enumerate(frames):
        out = Image.new("RGBA", (N, N), (0, 0, 0, 0))
        o, f = out.load(), fr.load()
        any_px = False
        for y in range(N):
            for x in range(N):
                if f[x, y][:3] != bp[x, y][:3]:
                    o[x, y] = f[x, y][:3] + (255,)
                    any_px = True
        if not any_px:                   # кадр "как фон": один пиксель, чтобы кадр не был пустым
            o[anchor] = bp[anchor][:3] + (255,)
        out.save(d / f"{folder} ({i + 1}).png")


def blobs(pts):
    left, out = set(pts), []
    while left:
        st = [left.pop()]; comp = []
        while st:
            q = st.pop(); comp.append(q)
            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    n = (q[0] + dx, q[1] + dy)
                    if n in left:
                        left.remove(n); st.append(n)
        out.append(comp)
    return out


def make_fx(bg):
    bp = bg.load()
    # --- фон: убрать неподвижные снежинки за окном (их заменит живой снег) ---
    clean = bg.copy()
    cp = clean.load()
    x0, y0, x1, y1 = WINDOW
    for y in range(y0 + 1, y1 - 1):
        for x in range(x0 + 1, x1 - 1):
            p = bp[x, y]
            if not is_glass(p):
                continue
            nb = [bp[x + dx, y + dy] for dx in (-1, 0, 1) for dy in (-1, 0, 1) if dx or dy]
            dark = [q for q in nb if sum(q) < sum(p) - 70 and is_glass(q)]
            if len(dark) >= 6:                         # одиночная светлая точка на небе — снежинка
                cp[x, y] = tuple(sum(c[i] for c in dark) // len(dark) for i in range(3))
    bg = clean
    bp = bg.load()

    # --- гирлянда: лампочки по очереди чуть гаснут, 6 кадров (4 к/с) ---
    gx0, gy0, gx1, gy1 = GARLAND
    core = [(x, y) for y in range(gy0, gy1) for x in range(gx0, gx1)
            if bp[x, y][0] > 235 and bp[x, y][1] > 215 and bp[x, y][2] < 190]
    bulbs = [c for c in blobs(core) if len(c) >= 3]
    bulbs.sort(key=lambda c: min(p[0] for p in c))
    frames = []
    for t in range(6):
        fr = bg.copy()
        fp = fr.load()
        for i, comp in enumerate(bulbs):
            if (i + t) % 3:
                continue
            xs = [p[0] for p in comp]; ys = [p[1] for p in comp]
            for y in range(min(ys) - 2, max(ys) + 3):      # лампочка и её тёплый ореол
                for x in range(min(xs) - 2, max(xs) + 3):
                    if bp[x, y][0] > 200 and bp[x, y][1] > 120:
                        r, g, b = bp[x, y]                 # гаснет в тёплый оранжевый, а не в серый
                        fp[x, y] = (r, int(g * 0.84), int(b * 0.66))
        frames.append(fr)
    save_frames("fx_kgarland", frames, bg, (gx0, gy0))

    # --- духовка: огонь переливается, 6 кадров ---
    ox0, oy0, ox1, oy1 = OVEN
    fire = [(x, y) for y in range(oy0, oy1) for x in range(ox0, ox1)
            if bp[x, y][0] > 200 and bp[x, y][1] > 90]
    frames = []
    for t in range(6):
        fr = bg.copy()
        fp = fr.load()
        for x, y in fire:
            w = math.sin(t * math.pi / 3 + x * 0.9 - y * 0.6) + 0.6 * math.sin(t * math.pi / 3 * 2 - x * 0.5 + y * 1.1)
            k = 1.0 + 0.09 * round(w * 1.5)           # ступеньками — по-пиксельному
            fp[x, y] = brighten(bp[x, y], k)
        frames.append(fr)
    save_frames("fx_oven", frames, bg, (ox0, oy0))

    # --- маска стекла окна для снега (1 бит на пиксель) ---
    w, h = x1 - x0, y1 - y0
    stride = (w + 7) // 8
    mask = bytearray(stride * h)
    glass = [(x, y) for y in range(h) for x in range(w) if is_glass(bp[x0 + x, y0 + y])]
    left, keep = set(glass), []
    while left:                                        # 4-связные куски; тонкие отсветы на шторах отбрасываем
        st = [left.pop()]; comp = []
        while st:
            q = st.pop(); comp.append(q)
            for n in ((q[0] + 1, q[1]), (q[0] - 1, q[1]), (q[0], q[1] + 1), (q[0], q[1] - 1)):
                if n in left:
                    left.remove(n); st.append(n)
        if len(comp) >= 60:
            keep += comp
    for x, y in keep:
        mask[y * stride + x // 8] |= 0x80 >> (x % 8)
    rows = ",\n".join("  " + ",".join(f"0x{b:02x}" for b in mask[i:i + stride]) for i in range(0, len(mask), stride))
    HDR.write_text(f"""// Сгенерировано tools/make_kitchen.py — не редактировать вручную
#pragma once
#include <stdint.h>
// Окно кухни в пикселях арта (холст 156×156): там падает снег
#define KIT_WIN_X {x0}
#define KIT_WIN_Y {y0}
#define KIT_WIN_W {w}
#define KIT_WIN_H {h}
#define KIT_WIN_STRIDE {stride}
static const uint8_t KIT_WIN_MASK[] = {{
{rows}
}};
""", encoding="utf-8")
    print(f"лампочек {len(bulbs)}, огонь {len(fire)} px, окно {w}x{h}")
    return bg


def main():
    src = Image.open(SRC).convert("RGB")
    bg = src.crop(CROP).resize((N, N), Image.BOX)
    (ROOT / "art" / "bg").mkdir(exist_ok=True)
    bg = make_fx(bg)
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
