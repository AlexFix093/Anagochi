#!/usr/bin/env python3
"""
Сгенерировать кадры реакции на касание: яйцо смущается (щёчки) и немножко подпрыгивает.

    python3 tools/make_shy.py         -> art/egg/shy_auto/shy_auto_00.png ...

- Кадры собираются из двух спрайтов: egg_idle_0 (обычное) и egg_shy (со щёчками).
- Сжатие при толчке и приземлении — пиксельное: повторяем столбики пикселей внутри каждого ряда
  и убираем ряды в нижней части, поэтому цвета только из исходных спрайтов, низ стоит на полу.
- Все кадры одного холста (спрайт + запас PAD со всех сторон), пол на одном и том же ряду.
- 24 кадра в секунду (SHY_FPS в ui.cpp).
"""
import pathlib
import sys

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
IDLE = ROOT / "art" / "egg" / "egg_idle_0.png"
SHY = ROOT / "art" / "egg" / "egg_shy.png"
OUT = ROOT / "art" / "egg" / "shy_auto"
PAD = 12

# (спрайт, подъём над полом в пикселях арта, сжатие: (шире на px с каждой стороны, ниже на px))
#  24 кадра/с: каждая строка — 1/24 секунды (вдвое больше кадров, длительность прежняя)
SEQUENCE = [
    ("shy", 0, (0, 1)),   # приготовился: сжимается, покраснел
    ("shy", 0, (1, 2)),
    ("shy", 1, (0, 1)),   # оттолкнулся
    ("shy", 3, (0, 0)),
    ("shy", 5, (0, 0)),
    ("shy", 7, (0, 0)),
    ("shy", 8, (0, 0)),
    ("shy", 9, (0, 0)),   # верхняя точка
    ("shy", 9, (0, 0)),
    ("shy", 8, (0, 0)),
    ("shy", 7, (0, 0)),
    ("shy", 5, (0, 0)),
    ("shy", 3, (0, 0)),
    ("shy", 1, (0, 0)),
    ("shy", 0, (2, 3)),   # приземлился — сплющился
    ("shy", 0, (2, 2)),
    ("shy", 0, (1, 1)),
    ("shy", 0, (0, 0)),
    ("shy", 1, (0, 0)),   # маленький подскок от смущения
    ("shy", 2, (0, 0)),
    ("shy", 1, (0, 0)),
    ("shy", 0, (1, 1)),
    ("shy", 0, (0, 1)),
    ("shy", 0, (0, 0)),
    ("shy", 0, (0, 0)),   # постоял с щёчками
    ("shy", 0, (0, 0)),
    ("shy", 0, (0, 0)),
    ("shy", 0, (0, 0)),
    ("idle", 0, (0, 0)),  # щёчки прошли
    ("idle", 0, (0, 0)),
]


def load(path):
    im = Image.open(path).convert("RGBA")
    im.putalpha(im.getchannel("A").point(lambda v: 255 if v >= 128 else 0))
    return im


def squash(im: Image.Image, e: int, d: int) -> Image.Image:
    """Шире на e пикселей с каждой стороны (повтор столбиков на 1/4 и 3/4 ширины ряда; узкие ряды —
    меньше) и ниже на d пикселей (убираем ряды на 78% высоты, верх опускается, низ на месте)."""
    if e == 0 and d == 0:
        return im
    w, h = im.size
    src = im.load()
    spans = []
    for y in range(h):
        xs = [x for x in range(w) if src[x, y][3]]
        spans.append((xs[0], xs[-1]) if xs else None)
    maxspan = max((r - l + 1) for l, r in (s for s in spans if s))
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    dst = out.load()
    q = h * 78 // 100
    rows = [None] * d + list(range(q)) + list(range(q + d, h))
    for oy, sy in enumerate(rows):
        if sy is None or spans[sy] is None:
            continue
        l, r = spans[sy]
        span = r - l + 1
        ee = round(e * span / maxspan)
        p1, p2 = l + span // 4, l + span * 3 // 4
        line = [src[x, sy] for x in range(w)]
        line = line[:p1] + [line[p1]] * ee + line[p1:p2] + [line[p2]] * ee + line[p2:]
        for x, px in enumerate(line):
            tx = x - ee
            if 0 <= tx < w and px[3]:
                dst[tx, oy] = px
    return out


def main() -> int:
    sprites = {"idle": load(IDLE), "shy": load(SHY)}
    w, h = sprites["idle"].size
    W, H = w + 2 * PAD, h + 2 * PAD
    OUT.mkdir(parents=True, exist_ok=True)
    for old in OUT.glob("*.png"):
        old.unlink()
    for i, (name, lift, (e, d)) in enumerate(SEQUENCE):
        frame = squash(sprites[name], e, d)
        canvas = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        canvas.paste(frame, (PAD, PAD - lift), frame)
        canvas.save(OUT / f"shy_auto_{i:02d}.png")
    print(f"{len(SEQUENCE)} кадров -> {OUT.relative_to(ROOT)} (холст {W}x{H}, запас {PAD})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
