#!/usr/bin/env python3
"""
Покачивание яйца с "баунсом" из одного спрайта egg_idle_0 — 12 кадров/с, покадрово.

    python3 tools/make_rock.py   -> art/egg/rock/rock (1).png ...

Как движется (каждая строка TIMELINE — 1/12 секунды):
  присел -> подпрыгнул -> приземлился со сплющиванием (ровно) -> покачался, как неваляшка, затухая
  -> маленький "плюх" в конце.
- Яйцо перекатывается по полу, как настоящее: поворот вокруг центра скругления низа + сдвиг
  на длину дуги (R·угол), нижняя точка всегда на полу (или на высоте прыжка).
- Поворот пиксельный (RotSprite: Scale2x ×8 -> поворот по ближайшему -> обратно), сплющивание —
  повтором столбиков/удалением рядов (как в make_shy.py): только цвета исходного спрайта.
- Все кадры одного холста; одинаковые кадры прошивка хранит один раз.
"""
import math
import pathlib
import sys

from PIL import Image

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from make_wobble import scale2x, pivot_of   # noqa: E402
from make_shy import squash                 # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "art" / "egg" / "egg_idle_0.png"
OUT = ROOT / "art" / "egg" / "rock"
PAD = 12
ROCK_RADIUS = 20        # радиус скругления низа яйца, пикселей арта

# (наклон °, подъём над полом px, сжатие (шире px с каждой стороны, ниже px)); + наклон — вправо
TIMELINE = [
    (0, 0, (1, 2)),     # присел перед прыжком
    (0, 3, (0, 0)),     # подпрыгнул
    (0, 6, (0, 0)),
    (0, 7, (0, 0)),     # верхняя точка
    (0, 5, (0, 0)),
    (0, 2, (0, 0)),
    (0, 0, (2, 3)),     # приземлился — сплющился
    (0, 0, (1, 1)),
    (-5, 0, (0, 0)),    # от удара качнулся влево
    (-9, 0, (0, 0)),
    (-10, 0, (0, 0)),   # самый большой наклон
    (-7, 0, (0, 0)),
    (-1, 0, (0, 0)),
    (5, 0, (0, 0)),     # покатился вправо
    (8, 0, (0, 0)),
    (7, 0, (0, 0)),
    (3, 0, (0, 0)),
    (-2, 0, (0, 0)),    # снова влево, слабее
    (-5, 0, (0, 0)),
    (-4, 0, (0, 0)),
    (-1, 0, (0, 0)),
    (2, 0, (0, 0)),     # вправо, ещё слабее
    (3, 0, (0, 0)),
    (1, 0, (0, 0)),
    (0, 0, (1, 1)),     # "плюх" — встал ровно
    (0, 0, (0, 0)),
]


def render(big, k, size, pivot, floor_y, ang, lift):
    """Повернуть увеличенный кадр вокруг центра скругления, откатить на дугу и поставить на пол."""
    px, py = pivot
    centre = (px * k, (py - ROCK_RADIUS) * k)
    rot = big.rotate(ang, resample=Image.NEAREST, center=centre)
    W, H = size
    small = Image.new("RGBA", (W, H))
    s, d = rot.load(), small.load()
    for y in range(H):
        for x in range(W):
            p = s[x * k + k // 2, y * k + k // 2]
            d[x, y] = p if p[3] >= 128 else (0, 0, 0, 0)
    bb = small.getbbox()
    roll = -round(ROCK_RADIUS * math.radians(ang))          # катится в сторону наклона
    out = Image.new("RGBA", (W, H))
    out.paste(small, (roll, floor_y - (bb[3] - 1) - lift))
    return out


def main() -> int:
    src = Image.open(SRC).convert("RGBA")
    src.putalpha(src.getchannel("A").point(lambda v: 255 if v >= 128 else 0))
    W, H = src.width + 2 * PAD, src.height + 2 * PAD
    k = 8
    OUT.mkdir(parents=True, exist_ok=True)
    for old in OUT.glob("*.png"):
        old.unlink()
    cache = {}
    for i, (ang, lift, (e, dd)) in enumerate(TIMELINE):
        key = (ang, lift, e, dd)
        if key not in cache:
            sq = squash(src, e, dd)
            canvas = Image.new("RGBA", (W, H), (0, 0, 0, 0))
            canvas.paste(sq, (PAD, PAD))
            pivot = pivot_of(canvas)
            floor_y = PAD + src.getbbox()[3] - 1                # пол — низ исходного спрайта
            cache[key] = render(scale2x(scale2x(scale2x(canvas))), k, (W, H), pivot, floor_y, -ang, lift)
        cache[key].save(OUT / f"rock ({i + 1}).png")
    print(f"{len(TIMELINE)} кадров ({len(cache)} разных) -> {OUT.relative_to(ROOT)}, холст {W}x{H}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
