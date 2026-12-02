#!/usr/bin/env python3
"""
Сгенерировать кадры покачивания из одного спрайта (как "неваляшка").

    python3 tools/make_wobble.py              -> art/egg/wobble_auto/wobble_auto_00.png ...

- Яйцо перекатывается, как настоящее: поворот вокруг центра скругления низа (ROCK_RADIUS над полом),
  после поворота кадр ставится так, что нижняя точка ровно касается пола — яйцо не "плывёт"
  и не проваливается под пол.
- Поворот "пиксельный" (RotSprite: 3× Scale2x -> поворот по ближайшему -> обратно), поэтому
  пиксели остаются ровными, а в кадрах только цвета исходного спрайта — палитра не меняется.
- Движение: затухающие колебания, как у прежнего покачивания кодом.
- Все кадры одного размера холста, точка опоры в одном и том же пикселе.
"""
import math
import pathlib
import sys

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "art" / "egg" / "egg_idle_0.png"
OUT = ROOT / "art" / "egg" / "wobble_auto"

AMPLITUDE_DEG = 7.0     # наибольший наклон
SWINGS = 2.5            # сколько полных качаний (туда-обратно)
FPS = 15
DURATION_S = 1.4
PAD = 8                 # запас холста вокруг (наклон выходит за исходный холст)
ROCK_RADIUS = 22        # радиус скругления низа яйца, пикселей арта (≈ половина ширины низа)


def scale2x(im: Image.Image) -> Image.Image:
    """Scale2x (EPX): удвоение без новых цветов, сглаживает "лесенку" на диагоналях."""
    w, h = im.size
    src = im.load()
    out = Image.new("RGBA", (w * 2, h * 2))
    dst = out.load()
    for y in range(h):
        for x in range(w):
            P = src[x, y]
            A = src[x, y - 1] if y > 0 else P
            B = src[x + 1, y] if x < w - 1 else P
            C = src[x - 1, y] if x > 0 else P
            D = src[x, y + 1] if y < h - 1 else P
            e0 = C if (C == A and C != D and A != B) else P
            e1 = B if (A == B and A != C and B != D) else P
            e2 = C if (D == C and D != B and C != A) else P
            e3 = B if (B == D and B != A and D != C) else P
            dst[2 * x, 2 * y] = e0
            dst[2 * x + 1, 2 * y] = e1
            dst[2 * x, 2 * y + 1] = e2
            dst[2 * x + 1, 2 * y + 1] = e3
    return out


def pivot_of(im: Image.Image):
    """Точка опоры: середина самого нижнего ряда видимых пикселей, на нижней границе этого ряда."""
    a = im.getchannel("A").load()
    w, h = im.size
    for y in range(h - 1, -1, -1):
        xs = [x for x in range(w) if a[x, y] >= 128]
        if xs:
            return (min(xs) + max(xs) + 1) / 2.0, y + 1.0
    return w / 2.0, float(h)


def rotsprite(big: Image.Image, angle: float, pivot_big, k: int, size, floor_y: int) -> Image.Image:
    """Повернуть увеличенный (×k) спрайт, вернуть в исходный масштаб выборкой из центров
    и опустить/поднять так, чтобы самый нижний видимый ряд стоял на полу (floor_y)."""
    rot = big.rotate(angle, resample=Image.NEAREST, center=pivot_big)
    W, H = size
    small = Image.new("RGBA", (W, H))
    s, d = rot.load(), small.load()
    for y in range(H):
        for x in range(W):
            p = s[x * k + k // 2, y * k + k // 2]
            d[x, y] = p if p[3] >= 128 else (0, 0, 0, 0)
    bottom = small.getbbox()[3] - 1
    if bottom != floor_y:
        moved = Image.new("RGBA", (W, H))
        moved.paste(small, (0, floor_y - bottom))
        small = moved
    return small


def main() -> int:
    src = Image.open(SRC).convert("RGBA")
    # Строгая прозрачность и холст с запасом
    a = src.getchannel("A").point(lambda v: 255 if v >= 128 else 0)
    src.putalpha(a)
    W, H = src.width + 2 * PAD, src.height + 2 * PAD
    canvas = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    canvas.paste(src, (PAD, PAD))
    px, py = pivot_of(canvas)

    k = 8
    big = scale2x(scale2x(scale2x(canvas)))
    n = int(round(FPS * DURATION_S))
    cache = {}
    OUT.mkdir(parents=True, exist_ok=True)
    for old in OUT.glob("*.png"):
        old.unlink()
    for i in range(n + 1):
        t = i / n
        ang = AMPLITUDE_DEG * math.sin(t * SWINGS * 2 * math.pi) * (1 - t)
        ang = round(ang * 2) / 2                      # шаг 0.5° — одинаковые углы переиспользуются
        if ang not in cache:
            centre = (px * k, (py - ROCK_RADIUS) * k)          # центр скругления низа
            cache[ang] = rotsprite(big, ang, centre, k, (W, H), int(py) - 1)
        cache[ang].save(OUT / f"wobble_auto_{i:02d}.png")
    print(f"{n + 1} кадров ({len(cache)} разных наклонов) -> {OUT.relative_to(ROOT)}")
    print(f"холст {W}x{H}, запас {PAD}, точка опоры ({px:.1f}, {py:.1f})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
