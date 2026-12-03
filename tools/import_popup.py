#!/usr/bin/env python3
"""
Окно состояния из нарисованной картинки (art/archive/popup_v2_source.png, холст 156×156).

    python3 tools/import_popup.py  -> art/ui/ui_popup_empty.png, art/ui/ui_popup_full.png

- Прозрачность только "да/нет", близкие оттенки сливаются в один (картинка становится чистым пиксель-артом).
- Ячейки полосок находятся сами: светлые островки внутри тёмной обводки полоски.
  "Пустая" версия: все ячейки цвета пустой ячейки. "Полная": все цвета соседней полной ячейки.
"""
import pathlib
import sys
from collections import Counter

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "art" / "archive" / "popup_v2_source.png"
OUT = ROOT / "art" / "ui"
BARS = [(50, 55, 132, 76), (50, 84, 132, 104)]    # где искать полоски (x0, y0, x1, y1) на холсте 156


def clean(im):
    p = im.load()
    for y in range(im.height):
        for x in range(im.width):
            r, g, b, a = p[x, y]
            p[x, y] = (r, g, b, 255) if a >= 128 else (0, 0, 0, 0)
    cnt = Counter(p[x, y][:3] for y in range(im.height) for x in range(im.width) if p[x, y][3])
    pal = []
    for c, _ in cnt.most_common():
        if all(sum((c[i] - q[i]) ** 2 for i in range(3)) > 22 ** 2 for q in pal):
            pal.append(c)
    for y in range(im.height):
        for x in range(im.width):
            r, g, b, a = p[x, y]
            if a:
                p[x, y] = min(pal, key=lambda q: sum(((r, g, b)[i] - q[i]) ** 2 for i in range(3))) + (255,)
    return im


def cells_in(im, box):
    p = im.load()
    x0, y0, x1, y1 = box
    dark = lambda q: q[3] == 0 or sum(q[:3]) < 260
    seen, cells = set(), []
    for y in range(y0, y1):
        for x in range(x0, x1):
            if (x, y) in seen or dark(p[x, y]):
                continue
            st, comp, edge = [(x, y)], [], False
            seen.add((x, y))
            while st:
                q = st.pop(); comp.append(q)
                for d in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    n = (q[0] + d[0], q[1] + d[1])
                    if not (x0 <= n[0] < x1 and y0 <= n[1] < y1):
                        edge = True; continue
                    if n not in seen and not dark(p[n]):
                        seen.add(n); st.append(n)
            if not edge and len(comp) > 15:
                cells.append(comp)
    cells.sort(key=lambda c: min(q[0] for q in c))
    return cells


def recolor(p, dst, src):
    """Перекрасить ячейку dst узором ячейки src (по месту внутри ячейки, с краёв — ближайший пиксель)."""
    sx0, sy0 = min(q[0] for q in src), min(q[1] for q in src)
    sw = max(q[0] for q in src) - sx0
    sset = {(q[0] - sx0, q[1] - sy0): p[q] for q in src}
    dx0, dy0 = min(q[0] for q in dst), min(q[1] for q in dst)
    out = {}
    for q in dst:
        rx, ry = q[0] - dx0, q[1] - dy0
        rx = min(rx, sw)
        c = sset.get((rx, ry))
        k = 1
        while c is None and k < 6:
            c = sset.get((rx - k, ry)) or sset.get((rx + k, ry)) or sset.get((rx, ry - k)) or sset.get((rx, ry + k))
            k += 1
        out[q] = c or p[q]
    for q, c in out.items():
        p[q] = c


def main():
    im = clean(Image.open(SRC).convert("RGBA"))
    empty, full = im.copy(), im.copy()
    pe, pf = empty.load(), full.load()
    for box in BARS:
        cells = cells_in(im, box)
        assert len(cells) == 5, f"в {box} найдено ячеек: {len(cells)}"
        # пустая — самая светлая и наименее цветная
        sat = lambda c: sum(max(im.getpixel(q)[:3]) - min(im.getpixel(q)[:3]) for q in c) / len(c)
        e = min(range(5), key=lambda i: sat(cells[i]))
        f = max(range(5), key=lambda i: sat(cells[i]))
        for i, c in enumerate(cells):
            if i != e:
                recolor(pe, c, cells[e])
            if i != f:
                recolor(pf, c, cells[f])
    bb = im.getbbox()
    empty.crop(bb).save(OUT / "ui_popup_empty.png")
    full.crop(bb).save(OUT / "ui_popup_full.png")
    print(f"окно {bb[2] - bb[0]}x{bb[3] - bb[1]}, на холсте 156 с ({bb[0]}, {bb[1]})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
