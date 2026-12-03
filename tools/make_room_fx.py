#!/usr/bin/env python3
"""
Анимации комнаты поверх фона (12 кадров/с и медленнее), всё в пикселях арта 156×156.

    python3 tools/make_room_fx.py

Берёт art/archive/bg_room_base.png (исходный фон) и делает:
  art/bg/bg_room.png            — фон без нарисованного пара и без неподвижных снежинок за окном
  art/bg/fx_vine/  fx_plant/    — листья качаются (вьюн слева, цветок справа)
  art/bg/fx_steam/              — пар над кружкой
  art/bg/fx_garland/ fx_lantern/ fx_star/ — мерцание огоньков, фонаря и звезды
  Tamagotchi/src/sprites/room_fx.h — окно для снега (снег рисует сама плата)
Каждый кадр — холст 156×156, непрозрачны только пиксели, которые отличаются от фона.
"""
import math
import pathlib
import random
import shutil
import sys

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
BASE = ROOT / "art" / "archive" / "bg_room_base.png"
BG = ROOT / "art" / "bg"
HDR = ROOT / "Tamagotchi" / "src" / "sprites" / "room_fx.h"
N = 156

WINDOW = (57, 13, 101, 55)      # окно (x0, y0, x1, y1) — внутри падает снег
STEAM = (118, 45, 131, 59)      # пар над кружкой
VINE = (5, 26, 29, 74)          # вьюн слева (крепится сверху)
PLANT = (129, 34, 156, 54)      # цветок справа (растёт из горшка снизу)
GARLAND = (20, 2, 135, 25)
LANTERN = (27, 26, 44, 45)
STAR = (133, 55, 153, 72)
SWAY_LEAVES = False             # качание листьев (вьюн, цветок); если включить — добавить fx_vine/fx_plant в ANIMS png2lvgl


def is_green(p):
    r, g, b = p[:3]
    return g > r + 12 and g > b + 12


def is_glass(p):                # небо, ели и снег за окном (не коричневая рама)
    r, g, b = p[:3]
    return b > r + 10 or (r > 170 and g > 170 and b > 170)


def save_frames(folder, frames, base):
    d = BG / folder
    if d.exists():
        shutil.rmtree(d)
    d.mkdir(parents=True)
    bp = base.load()
    for i, fr in enumerate(frames):
        out = Image.new("RGBA", (N, N), (0, 0, 0, 0))
        o, f = out.load(), fr.load()
        any_px = None
        for y in range(N):
            for x in range(N):
                if f[x, y][:3] != bp[x, y][:3]:
                    o[x, y] = f[x, y][:3] + (255,)
                    any_px = any_px or (x, y)
        if not any_px:                       # кадр "как фон": один невидимый пиксель, чтобы кадр не был пустым
            x, y = ANCHOR[folder]
            o[x, y] = bp[x, y][:3] + (255,)
        out.save(d / f"{folder} ({i + 1}).png")


ANCHOR = {}


def sway(base, box, amp, top_anchor, steps):
    """Листья качаются: зелёные пиксели сдвигаются по рядам, тем сильнее, чем дальше от точки крепления."""
    x0, y0, x1, y1 = box
    bp = base.load()
    frames = []
    for t in steps:
        fr = base.copy()
        fp = fr.load()
        for y in range(y0, y1):
            k = (y - y0) / (y1 - y0) if top_anchor else (y1 - y) / (y1 - y0)
            off = round(amp * t * k)
            if off == 0:
                continue
            row = [bp[x, y] for x in range(x0, x1)]
            green = [is_green(p) for p in row]
            # что "за листьями": ближайший не зелёный пиксель в ряду
            behind = []
            for i in range(len(row)):
                if not green[i]:
                    behind.append(row[i]); continue
                j = 1
                while True:
                    for c in (i - j * (1 if off > 0 else -1), i + j * (1 if off > 0 else -1)):
                        if 0 <= c < len(row) and not green[c]:
                            behind.append(row[c]); break
                    else:
                        j += 1
                        if j > 30:
                            behind.append(row[i]); break
                        continue
                    break
            new = list(behind)
            for i in range(len(row)):
                if green[i] and 0 <= i + off < len(row):
                    new[i + off] = row[i]
            for i, p in enumerate(new):
                fp[x0 + i, y] = p
        frames.append(fr)
    return frames


def brighten(p, k):
    return tuple(min(255, int(c * k)) for c in p[:3])


def main() -> int:
    random.seed(7)
    base = Image.open(BASE).convert("RGB")
    bp = base.load()

    # --- фон: убрать неподвижные снежинки за окном и нарисованный пар ---
    clean = base.copy()
    cp = clean.load()
    x0, y0, x1, y1 = WINDOW
    for y in range(y0 + 1, y1 - 1):
        for x in range(x0 + 1, x1 - 1):
            p = bp[x, y]
            if sum(p) > 560 and is_glass(p):
                nb = [bp[x + dx, y + dy] for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1))]
                dark = [q for q in nb if sum(q) < 450 and is_glass(q)]
                if len(dark) >= 3:                     # одиночная светлая точка на небе — снежинка
                    cp[x, y] = tuple(sum(c[i] for c in dark) // len(dark) for i in range(3))
    sx0, sy0, sx1, sy1 = STEAM
    for y in range(sy0, sy1):
        wall = [bp[x, y] for x in list(range(sx0 - 4, sx0)) + list(range(sx1, sx1 + 3))]
        wall.sort(key=sum)
        w = wall[len(wall) // 2]
        for x in range(sx0, sx1):
            if sum(bp[x, y]) > sum(w) + 60:            # светлые завитки пара
                cp[x, y] = w
    clean.save(BG / "bg_room.png")
    base = clean
    bp = base.load()

    # --- листья: туда-сюда, 8 кадров (6 к/с) ---
    pp = [0, 0.5, 1, 0.5, 0, -0.5, -1, -0.5]
    ANCHOR["fx_vine"] = (VINE[0], VINE[1])
    ANCHOR["fx_plant"] = (PLANT[0], PLANT[3] - 1)
    if SWAY_LEAVES:                                    # выключено: цветы стоят спокойно
        save_frames("fx_vine", sway(base, VINE, 1.6, True, pp), base)
        save_frames("fx_plant", sway(base, PLANT, 1.4, False, [x for x in pp[2:] + pp[:2]]), base)

    # --- пар: 2 плавных завитка, волна бежит вверх — пар поднимается; наверху тает. 8 кадров ---
    frames = []
    ANCHOR["fx_steam"] = (sx0, sy1 - 1)
    for t in range(8):
        fr = base.copy()
        fp = fr.load()
        for wisp, (cx, top) in enumerate(((122, 10), (126, 8))):
            prev = None
            for y in range(sy1 - 1, sy0 - 1, -1):
                h = sy1 - y                                   # высота над кружкой
                if h > top:
                    break
                x = cx + round(1.3 * math.sin((y + t * 1.5) * 0.55 + wisp * 2.2))
                if h > top - 3 and (y + t + wisp) % 2:        # верхушка тает (через пиксель)
                    prev = x
                    continue
                a = 0.75 - 0.4 * h / top
                w = bp[x, y]
                fp[x, y] = tuple(int(w[i] * (1 - a) + (250, 242, 236)[i] * a) for i in range(3))
                if prev is not None and abs(prev - x) > 1:    # без разрывов по диагонали
                    mx = (prev + x) // 2
                    w = bp[mx, y]
                    fp[mx, y] = tuple(int(w[i] * (1 - a) + (250, 242, 236)[i] * a) for i in range(3))
                prev = x
        frames.append(fr)
    save_frames("fx_steam", frames, base)

    # --- гирлянда: лампочки по очереди чуть гаснут, 6 кадров (4 к/с) ---
    gx0, gy0, gx1, gy1 = GARLAND
    bright = [(x, y) for y in range(gy0, gy1) for x in range(gx0, gx1)
              if bp[x, y][0] > 215 and bp[x, y][1] > 175]
    bulbs = []                                                # лампочки — связные светлые пятна
    left = set(bright)
    while left:
        st = [left.pop()]; comp = []
        while st:
            q = st.pop(); comp.append(q)
            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    n = (q[0] + dx, q[1] + dy)
                    if n in left:
                        left.remove(n); st.append(n)
        if len(comp) >= 3:
            bulbs.append(comp)
    bulbs.sort(key=lambda c: min(p[0] for p in c))
    ANCHOR["fx_garland"] = (gx0, gy0)
    frames = []
    for t in range(6):
        fr = base.copy()
        fp = fr.load()
        for i, comp in enumerate(bulbs):
            k = 0.78 if (i + t) % 3 == 0 else 1.0
            for x, y in comp:
                fp[x, y] = brighten(bp[x, y], k)
        frames.append(fr)
    save_frames("fx_garland", frames, base)

    # --- фонарь: пламя подрагивает, 6 кадров ---
    lx0, ly0, lx1, ly1 = LANTERN
    flame = [(x, y) for y in range(ly0, ly1) for x in range(lx0, lx1) if bp[x, y][0] > 200 and bp[x, y][1] > 150]
    ANCHOR["fx_lantern"] = (lx0, ly0)
    frames = []
    for k in (1.0, 0.9, 1.0, 1.0, 0.85, 0.95):
        fr = base.copy()
        fp = fr.load()
        for x, y in flame:
            fp[x, y] = brighten(bp[x, y], k)
        frames.append(fr)
    save_frames("fx_lantern", frames, base)

    # --- звезда: мягко мерцает и иногда вспыхивает искоркой, 8 кадров ---
    tx0, ty0, tx1, ty1 = STAR
    star = [(x, y) for y in range(ty0, ty1) for x in range(tx0, tx1)
            if bp[x, y][0] > 200 and bp[x, y][1] > 160 and bp[x, y][2] < 150]
    cx = round(sum(p[0] for p in star) / len(star)); cy = min(p[1] for p in star)
    ANCHOR["fx_star"] = (tx0, ty0)
    frames = []
    for t, k in enumerate((1.0, 0.92, 0.85, 0.92, 1.0, 1.0, 1.0, 1.0)):
        fr = base.copy()
        fp = fr.load()
        for x, y in star:
            fp[x, y] = brighten(bp[x, y], k)
        if t in (5, 6):                                       # искорка над верхним лучом
            r = 1 if t == 5 else 2
            for dx, dy in [(0, -1 - r), (0, -1), (-r, -1 - r // 2 - 1), (r, -1 - r // 2 - 1)][: 2 if t == 5 else 4]:
                fp[cx + dx, cy + dy - 1] = (255, 250, 220)
        frames.append(fr)
    save_frames("fx_star", frames, base)

    # --- окно для снега: прямоугольник и маска "стекла" (1 бит на пиксель) ---
    w, h = x1 - x0, y1 - y0
    stride = (w + 7) // 8
    mask = bytearray(stride * h)
    for y in range(h):
        for x in range(w):
            if is_glass(bp[x0 + x, y0 + y]):
                mask[y * stride + x // 8] |= 0x80 >> (x % 8)
    rows = ",\n".join("  " + ",".join(f"0x{b:02x}" for b in mask[i:i + stride]) for i in range(0, len(mask), stride))
    HDR.write_text(f"""// Сгенерировано tools/make_room_fx.py — не редактировать вручную
#pragma once
#include <stdint.h>
// Окно комнаты в пикселях арта (холст 156×156): там падает снег
#define ROOM_WIN_X {x0}
#define ROOM_WIN_Y {y0}
#define ROOM_WIN_W {w}
#define ROOM_WIN_H {h}
#define ROOM_WIN_STRIDE {stride}
static const uint8_t ROOM_WIN_MASK[] = {{
{rows}
}};
""", encoding="utf-8")
    print(f"лампочек {len(bulbs)}, пламя {len(flame)} px, звезда {len(star)} px; окно {w}x{h}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
