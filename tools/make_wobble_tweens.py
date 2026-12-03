#!/usr/bin/env python3
"""
Промежуточные кадры для нарисованного покачивания (art/egg/wobble_new).

    python3 tools/make_wobble_tweens.py   -> art/egg/wobble_tween/wobble_tween (1).png ...

Между каждыми двумя соседними кадрами вставляется ещё один: берётся кадр с меньшими изменениями
и поворачивается на половину разницы наклона вокруг нижней точки (RotSprite: увеличение Scale2x ×8,
поворот по ближайшему пикселю, уменьшение обратно) — цвета только из исходных кадров, пиксели чёткие.
Итог: 10 кадров -> 19 кадров, один холст.
"""
import math
import pathlib
import re
import sys

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "art" / "egg" / "wobble_new"
OUT = ROOT / "art" / "egg" / "wobble_tween"


def num(p):
    m = re.findall(r"(\d+)", p.stem)
    return int(m[-1]) if m else 0


def load(p):
    im = Image.open(p).convert("RGBA")
    px = im.load()
    for y in range(im.height):
        for x in range(im.width):
            if px[x, y][3] < 128:
                px[x, y] = (0, 0, 0, 0)
            else:
                px[x, y] = px[x, y][:3] + (255,)
    return im


def tilt(im):
    px = im.load()
    pts = [(x, y) for y in range(im.height) for x in range(im.width) if px[x, y][3]]
    n = len(pts)
    cx = sum(x for x, _ in pts) / n
    cy = sum(y for _, y in pts) / n
    sxx = sum((x - cx) ** 2 for x, _ in pts) / n
    syy = sum((y - cy) ** 2 for _, y in pts) / n
    sxy = sum((x - cx) * (y - cy) for x, y in pts) / n
    a = 0.5 * math.degrees(math.atan2(2 * sxy, sxx - syy))   # ось яйца относительно горизонтали
    return (90 - a) if a > 0 else (-90 - a), cx


def scale2x(im):
    w, h = im.size
    s = im.load()
    out = Image.new("RGBA", (w * 2, h * 2))
    d = out.load()
    for y in range(h):
        for x in range(w):
            P = s[x, y]
            A = s[x, y - 1] if y > 0 else P
            B = s[x + 1, y] if x < w - 1 else P
            C = s[x - 1, y] if x > 0 else P
            D = s[x, y + 1] if y < h - 1 else P
            e0 = e1 = e2 = e3 = P
            if C == A and C != D and A != B: e0 = A
            if A == B and A != C and B != D: e1 = B
            if D == C and D != B and C != A: e2 = C
            if B == D and B != A and D != C: e3 = D
            d[2 * x, 2 * y], d[2 * x + 1, 2 * y], d[2 * x, 2 * y + 1], d[2 * x + 1, 2 * y + 1] = e0, e1, e2, e3
    return out


def rotsprite(im, deg, pivot):
    big = scale2x(scale2x(scale2x(im)))
    k = 8
    rot = big.rotate(deg, resample=Image.NEAREST, center=(pivot[0] * k, pivot[1] * k))
    w, h = im.size
    out = Image.new("RGBA", (w, h))
    s, d = rot.load(), out.load()
    for y in range(h):
        for x in range(w):
            d[x, y] = s[x * k + k // 2, y * k + k // 2]   # центр каждой клетки 8×8
    return out


def bottom(im):
    px = im.load()
    for y in range(im.height - 1, -1, -1):
        xs = [x for x in range(im.width) if px[x, y][3]]
        if xs:
            return ((xs[0] + xs[-1]) / 2, y + 1)


def main():
    files = sorted(SRC.glob("*.png"), key=num)
    frames = [load(p) for p in files]
    OUT.mkdir(parents=True, exist_ok=True)
    for old in OUT.glob("*.png"):
        old.unlink()
    seq = []
    for i, a in enumerate(frames):
        seq.append(a)
        if i + 1 == len(frames):
            break
        b = frames[i + 1]
        if list(a.getdata()) == list(b.getdata()):
            continue
        ta, _ = tilt(a)
        tb, _ = tilt(b)
        # поворачиваем на полпути кадр, у которого меньше "своих" изменений формы (меньше залитых точек)
        na = sum(1 for p in a.getdata() if p[3]); nb = sum(1 for p in b.getdata() if p[3])
        src, delta = (a, (tb - ta) / 2) if na <= nb else (b, (ta - tb) / 2)
        seq.append(rotsprite(src, -delta, bottom(src)))
    for i, im in enumerate(seq):
        im.save(OUT / f"wobble_tween ({i + 1}).png")
    print(f"{len(frames)} -> {len(seq)} кадров в {OUT.relative_to(ROOT)}")


if __name__ == "__main__":
    sys.exit(main())
