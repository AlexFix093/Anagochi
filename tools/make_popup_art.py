#!/usr/bin/env python3
"""
Нарисовать окно состояния (по макету art/archive/popup_source.webp) чистым пиксель-артом.

    python3 tools/make_popup_art.py  -> art/ui/ui_popup_empty.png  (все ячейки пустые)
                                        art/ui/ui_popup_full.png   (все ячейки полные)

Иконки (курица, сердце) берутся из art/archive/popup_icons_src.png (макет, переведённый в пиксели).
Картинки можно дорисовать в Aseprite: прошивка сама найдёт ячейки — это места, где "полная" картинка
отличается от "пустой" (как у прежних полосок).
"""
import pathlib
import sys

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
ICONS = ROOT / "art" / "archive" / "popup_icons_src.png"
OUT = ROOT / "art" / "ui"
W, H = 90, 72

INK = (46, 40, 74)          # обводка
PAPER = (252, 246, 238)     # фон окна
ROW = (246, 230, 216)       # подложка строк
WHITE = (255, 252, 248)
PAW = (244, 140, 156)
GOLD = (252, 196, 92)
FOOD = ((255, 214, 130), (252, 180, 84), (226, 146, 62))     # блик, цвет, тень
FUN = ((255, 196, 210), (244, 140, 160), (208, 112, 136))
EMPTY = ((248, 242, 238), (234, 226, 222), (218, 208, 206))


def rrect(px, x0, y0, x1, y1, r, fill, ink=None, t=1):
    """Скруглённый прямоугольник со ступенчатыми углами (r — сколько срезать)."""
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            dx = min(x - x0, x1 - x)
            dy = min(y - y0, y1 - y)
            if r and dx + dy < r:            # срезанный уголок
                continue
            edge = ink and (dx < t or dy < t or dx + dy < r + t)
            px[x, y] = ink if edge else fill


def ellipse(px, cx, cy, rx, ry, fill, ink, t=2):
    for y in range(cy - ry, cy + ry + 1):
        for x in range(cx - rx, cx + rx + 1):
            v = ((x - cx) / (rx + 0.5)) ** 2 + ((y - cy) / (ry + 0.5)) ** 2
            if v <= 1:
                vi = ((x - cx) / (rx + 0.5 - t)) ** 2 + ((y - cy) / (ry + 0.5 - t)) ** 2
                px[x, y] = fill if vi <= 1 else ink


def bar(px, x0, y0, colors, full):
    """Полоска: обводка, 5 ячеек по 9 пикселей, между ними перегородки. Возвращает её границы."""
    cw, n = 9, 5
    x1 = x0 + 1 + n * cw + (n - 1) + 1
    y1 = y0 + 9
    rrect(px, x0, y0, x1, y1, 2, INK, INK)
    for i in range(n):
        cx0 = x0 + 1 + i * (cw + 1)
        hi, mid, lo = colors if full else EMPTY
        for y in range(y0 + 1, y1):
            for x in range(cx0, cx0 + cw):
                if i == 0 and x == cx0 and y in (y0 + 1, y1 - 1):
                    continue                       # скруглённый левый край
                if i == n - 1 and x == cx0 + cw - 1 and y in (y0 + 1, y1 - 1):
                    continue                       # скруглённый правый край
                c = hi if y == y0 + 1 else lo if y == y1 - 1 else mid
                if y == y0 + 2 and cx0 + 1 <= x <= cx0 + 2:
                    c = hi                         # блик
                px[x, y] = c
    return x1, y1


def draw(full):
    im = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    px = im.load()
    # окно
    rrect(px, 1, 12, 86, 70, 5, PAPER, INK, 2)
    # строки
    rrect(px, 6, 24, 81, 40, 3, ROW)
    rrect(px, 6, 45, 81, 61, 3, ROW)
    # лапка в пузырьке
    ellipse(px, 44, 10, 12, 9, WHITE, INK)
    for x, y in ((38, 6), (42, 4), (47, 4), (51, 6)):
        for dx in range(2):
            for dy in range(2):
                px[x + dx, y + dy] = PAW
    for y in range(9, 14):
        for x in range(40, 50):
            if not ((y == 9 and x in (40, 49)) or (y == 13 and x in (40, 49))):
                px[x, y] = PAW
    # крестик
    rrect(px, 72, 4, 88, 20, 3, PAPER, INK, 2)
    for i in range(7):
        for t in range(2):
            px[77 + i + t, 9 + i] = INK
            px[83 - i + t, 9 + i] = INK
    # искорки
    for cx, cy in ((19, 18), (68, 18)):
        for dx, dy in ((0, 0), (1, 0), (-1, 0), (0, 1), (0, -1), (0, 2), (0, -2), (2, 0), (-2, 0)):
            px[cx + dx, cy + dy] = GOLD
    for cx, cy in ((26, 18), (61, 18)):
        px[cx, cy] = GOLD
    # иконки из макета: всё, что не фон окна
    ic = Image.open(ICONS).convert("RGBA").load()
    light = lambda p: p[0] > 225 and p[1] > 205 and p[2] > 185
    for box in ((7, 24, 27, 42), (8, 45, 27, 63)):
        # фон вокруг иконки — светлые пиксели, достижимые от края рамки; внутри обводки всё берём
        outside = set()
        st = [(x, y) for x in range(box[0], box[2]) for y in (box[1], box[3] - 1)] + \
             [(x, y) for y in range(box[1], box[3]) for x in (box[0], box[2] - 1)]
        while st:
            q = st.pop()
            if q in outside or not (box[0] <= q[0] < box[2] and box[1] <= q[1] < box[3]):
                continue
            if not light(ic[q]):
                continue
            outside.add(q)
            st += [(q[0] + 1, q[1]), (q[0] - 1, q[1]), (q[0], q[1] + 1), (q[0], q[1] - 1)]
        for y in range(box[1], box[3]):
            for x in range(box[0], box[2]):
                if (x, y) not in outside and ic[x, y][3]:
                    px[x, y] = ic[x, y][:3] + (255,)
    bar(px, 29, 28, FOOD, full)
    bar(px, 29, 49, FUN, full)
    return im


def main():
    draw(False).save(OUT / "ui_popup_empty.png")
    draw(True).save(OUT / "ui_popup_full.png")
    print("art/ui/ui_popup_empty.png, ui_popup_full.png")
    return 0


if __name__ == "__main__":
    sys.exit(main())
