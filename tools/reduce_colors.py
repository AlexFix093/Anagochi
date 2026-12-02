#!/usr/bin/env python3
"""
Уменьшить число цветов в пиксель-арте.

    python reduce_colors.py картинка.png 16            -> reduced_colors/картинка.png (папка рядом с исходной)
    python reduce_colors.py a.png b.png 12             -> несколько файлов сразу, все в reduced_colors/
    python reduce_colors.py картинка.png 16 --replace  -> заменить исходный (копия .bak.png)
    python reduce_colors.py *.png 16 --shared          -> одна общая палитра на все файлы (для кадров анимации)

Что делает:
- считает цвета только по непрозрачным пикселям (прозрачный фон не "съедает" палитру);
- подбирает N самых важных цветов: почти одинаковые оттенки сливаются, а маленькие, но
  заметные детали (блики, тени) не теряются; без дизеринга — никакой "ряби";
- в результате только цвета, которые уже были в рисунке (новых не придумывает);
- прозрачность делает строгой: пиксель либо виден, либо нет;
- печатает, сколько было цветов и какая палитра получилась.

Нужен Python 3 и Pillow:  pip install pillow
"""
import argparse
import pathlib
import shutil
import sys

from PIL import Image


def _dist2(a, b):
    # "redmean" — простая близость цветов на глаз
    rm = (a[0] + b[0]) / 2
    dr, dg, db = a[0] - b[0], a[1] - b[1], a[2] - b[2]
    return (2 + rm / 256) * dr * dr + 4 * dg * dg + (2 + (255 - rm) / 256) * db * db


def pick_palette(hist: dict, n: int) -> list:
    """Подбор n цветов: k-means по уникальным цветам с весом sqrt(кол-ва пикселей).
    Корень не даёт большим заливкам (например, белому) забрать всю палитру, поэтому
    маленькие, но заметные цвета (блики, лапка, тени) сохраняются."""
    colors = list(hist)
    if len(colors) <= n:
        return colors
    w = {c: hist[c] ** 0.5 for c in colors}
    # старт: самый частый цвет, дальше — самые "непохожие" на уже выбранные
    centers = [max(colors, key=lambda c: hist[c])]
    while len(centers) < n:
        centers.append(max(colors, key=lambda c: w[c] * min(_dist2(c, k) for k in centers)))
    for _ in range(12):
        groups = [[] for _ in centers]
        for c in colors:
            i = min(range(len(centers)), key=lambda j: _dist2(c, centers[j]))
            groups[i].append(c)
        new = []
        for g, old in zip(groups, centers):
            if not g:
                new.append(old)
                continue
            tw = sum(w[c] for c in g)
            avg = tuple(sum(c[i] * w[c] for c in g) / tw for i in range(3))
            # центр — реальный цвет из рисунка, ближайший к среднему (не выдумываем новых)
            new.append(min(g, key=lambda c: _dist2(c, avg)))
        if new == centers:
            break
        centers = new
    return centers


def histogram(path: pathlib.Path, hist: dict = None) -> dict:
    """Сколько пикселей каждого цвета (только видимые пиксели)."""
    hist = {} if hist is None else hist
    raw = Image.open(path).convert("RGBA").tobytes()
    for i in range(0, len(raw), 4):
        if raw[i + 3] >= 128:
            c = (raw[i], raw[i + 1], raw[i + 2])
            hist[c] = hist.get(c, 0) + 1
    return hist


def reduce(path: pathlib.Path, n: int, replace: bool, palette: list = None) -> None:
    im = Image.open(path).convert("RGBA")
    W, H = im.size
    raw = im.tobytes()
    px = [tuple(raw[i:i + 4]) for i in range(0, len(raw), 4)]
    hist = histogram(path)
    if not hist:
        print(f"{path.name}: картинка полностью прозрачная — пропускаю")
        return
    before = len(hist)
    if palette is None:
        palette = pick_palette(hist, n)
    nearest = {c: min(palette, key=lambda p: _dist2(c, p)) for c in hist}

    out_px = bytearray()
    for r, g, b, a in px:
        if a >= 128:
            out_px += bytes(nearest[(r, g, b)]) + b"\xff"
        else:
            out_px += b"\x00\x00\x00\x00"
    out = Image.frombytes("RGBA", (W, H), bytes(out_px))

    used = sorted(set(nearest.values()))
    if replace:
        backup = path.with_name(path.stem + ".bak.png")
        shutil.copyfile(path, backup)
        dest = path
    else:
        # Результат — в папку reduced_colors рядом с исходником, с тем же именем файла
        outdir = path.parent / "reduced_colors"
        outdir.mkdir(exist_ok=True)
        dest = outdir / path.name
    out.save(dest)

    print(f"{path.name}: {before} цветов -> {len(used)}  =>  {dest.parent.name}/{dest.name}")
    print("  палитра: " + " ".join("#%02X%02X%02X" % c for c in used))
    if replace:
        print(f"  исходник сохранён как {backup.name}")


def main() -> int:
    ap = argparse.ArgumentParser(description="Уменьшить число цветов в PNG (пиксель-арт)")
    ap.add_argument("files", nargs="+", help="PNG-файлы и последним — число цветов")
    ap.add_argument("--replace", action="store_true", help="перезаписать исходные файлы (с копией .bak.png)")
    ap.add_argument("--shared", action="store_true", help="одна общая палитра на все файлы (кадры анимации)")
    args = ap.parse_args()

    *files, count = args.files
    try:
        n = int(count)
    except ValueError:
        print("Последним укажи число цветов, например: reduce_colors.py egg.png 16")
        return 1
    if not files or n < 1:
        print("Нужно: хотя бы один PNG и число цветов >= 1")
        return 1
    paths = [pathlib.Path(f) for f in files]
    for p in paths:
        if not p.exists():
            print(f"Нет файла: {p}")
    paths = [p for p in paths if p.exists()]
    shared = None
    if args.shared and len(paths) > 1:
        total = {}
        for p in paths:
            histogram(p, total)
        shared = pick_palette(total, n)
        print(f"Общая палитра на {len(paths)} файлов: {len(shared)} цветов")
    for p in paths:
        reduce(p, n, args.replace, shared)
    return 0


if __name__ == "__main__":
    sys.exit(main())
