#!/usr/bin/env python3
"""
Конвертер спрайтов: art/**/*.png -> Tamagotchi/src/sprites/*.c (формат LVGL 8).

- Увеличивает каждый PNG в SCALE раз "по пикселям" (без размытия).
- Формат LV_IMG_CF_TRUE_COLOR_ALPHA для LV_COLOR_DEPTH 16, LV_COLOR_16_SWAP 0:
  на пиксель 3 байта: цвет RGB565 (младший, старший байт) + альфа.
- Генерирует sprites.h со списком всех картинок.

Запуск из корня репозитория:  python3 tools/png2lvgl.py
Нужен Pillow:                  pip install pillow
"""
import pathlib
import re
import sys

from PIL import Image

SCALE = 3

# Спрайты, для которых генерируется кадр "вдох" (<имя>_inhale): чуть шире и ниже.
# Делается на уровне пикселей арта, поэтому пиксели остаются ровными.
BREATHE = set()   # дыхание яйца теперь считается на плате "на лету" (ui.cpp)
BREATH_W = 2   # на сколько пикселей арта шире с каждой стороны
BREATH_H = 1   # на сколько пикселей арта ниже (низ остаётся на месте)
ROOT = pathlib.Path(__file__).resolve().parent.parent
ART = ROOT / "art"
OUT = ROOT / "Tamagotchi" / "src" / "sprites"


def c_name(path: pathlib.Path) -> str:
    name = re.sub(r"[^0-9a-zA-Z_]", "_", path.stem).lower()
    return "spr_" + name


def make_inhale(im: Image.Image) -> Image.Image:
    """Кадр "вдох": каждая строка расширяется внутри своей ширины.

    В строке находим крайние непрозрачные пиксели и вставляем повторы пикселей на 1/4 и 3/4
    ширины строки. Обводка по краям при этом целиком сдвигается наружу и остаётся гладкой.
    Узкие строки (крышечка) расширяются меньше. Плюс убираем BREATH_H строк внизу
    (низ на месте), чтобы яйцо чуть "присело".
    """
    w, h = im.size
    src = im.load()
    spans = []
    for y in range(h):
        xs = [x for x in range(w) if src[x, y][3] >= 128]
        spans.append((xs[0], xs[-1]) if xs else None)
    maxspan = max((r - l + 1) for l, r in (s for s in spans if s))
    ow = w + 2 * BREATH_W

    q = h * 78 // 100
    rows = [None] * BREATH_H + list(range(q)) + list(range(q + BREATH_H, h))
    out = Image.new("RGBA", (ow, h), (0, 0, 0, 0))
    dst = out.load()
    for oy, sy in enumerate(rows):
        if sy is None or spans[sy] is None:
            continue
        l, r = spans[sy]
        span = r - l + 1
        e = round(BREATH_W * span / maxspan)          # насколько расширить каждую сторону
        p1 = l + span // 4
        p2 = l + span * 3 // 4
        line = [src[x, sy] for x in range(w)]
        line = line[:p1] + [line[p1]] * e + line[p1:p2] + [line[p2]] * e + line[p2:]
        off = BREATH_W - e                            # центрируем строку в новом холсте
        for x, px in enumerate(line):
            if 0 <= x + off < ow:
                dst[x + off, oy] = px
    return out


def convert(png: pathlib.Path, im: Image.Image = None, name: str = None) -> str:
    if im is None:
        im = Image.open(png).convert("RGBA")
    im = im.resize((im.width * SCALE, im.height * SCALE), Image.NEAREST)
    w, h = im.size
    data = bytearray()
    for r, g, b, a in im.getdata():
        if a < 128:            # пиксель-арт: прозрачность либо есть, либо нет
            r = g = b = 0
            a = 0
        else:
            a = 255
        c = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        data += bytes((c & 0xFF, c >> 8, a))

    name = name or c_name(png)
    rows = []
    for i in range(0, len(data), 24):
        rows.append("  " + ",".join(f"0x{x:02x}" for x in data[i:i + 24]) + ",")
    body = "\n".join(rows)
    src = f"""// Сгенерировано tools/png2lvgl.py из {png.relative_to(ROOT).as_posix()} — не редактировать вручную
#include <lvgl.h>

static const uint8_t {name}_map[] = {{
{body}
}};

const lv_img_dsc_t {name} = {{
  {{ LV_IMG_CF_TRUE_COLOR_ALPHA, 0, 0, {w}, {h} }},
  sizeof({name}_map),
  {name}_map,
}};
"""
    (OUT / f"{name}.c").write_text(src, encoding="utf-8")
    return name


# ---------------- Полоски состояния (art/ui/ui_bars_empty.png + ui_bars_full.png) ----------------
# Храним в исходном размере (1 пиксель арта), увеличивает ×3 сама плата.
# Ячейки находим автоматически: пиксели, где "полный" отличается от "пустого", — это заливка.
# Полоска определяется по углу пикселя от центра экрана, ячейки — связные "островки" внутри полоски,
# упорядоченные по углу (по часовой стрелке).
BARS = [(200, 244), (248, 292), (296, 340)]   # углы полосок: сытость, радость, чистота
BAR_CELLS = 5
CENTER = 78.0                                  # центр экрана в пикселях арта (холст 156)


def make_bars():
    import math
    pe, pf = ART / "ui" / "ui_bars_empty.png", ART / "ui" / "ui_bars_full.png"
    if not (pe.exists() and pf.exists()):
        return False
    e = Image.open(pe).convert("RGBA")
    f = Image.open(pf).convert("RGBA")
    assert e.size == f.size, "ui_bars_empty и ui_bars_full должны быть одного размера"
    bb = [min(a, b) if i < 2 else max(a, b) for i, (a, b) in enumerate(zip(e.getbbox(), f.getbbox()))]
    x0, y0, x1, y1 = bb
    w, h = x1 - x0, y1 - y0
    E, F = e.load(), f.load()

    def angle(x, y):
        a = math.degrees(math.atan2(y + 0.5 - CENTER, x + 0.5 - CENTER))
        return a + 360 if a < 0 else a

    diff = {}
    for y in range(y0, y1):
        for x in range(x0, x1):
            pe_, pf_ = E[x, y], F[x, y]
            if (pe_[3] >= 128) != (pf_[3] >= 128) or (pf_[3] >= 128 and pe_[:3] != pf_[:3]):
                a = angle(x, y)
                bar = next((i for i, (s, t) in enumerate(BARS) if s - 6 <= a <= t + 6), None)
                if bar is not None:
                    diff[(x, y)] = bar

    labels = {}
    for bar in range(len(BARS)):
        pts = {p for p, b in diff.items() if b == bar}
        comps = []
        while pts:                                     # связные островки (4-связность)
            stack = [pts.pop()]
            comp = []
            while stack:
                p = stack.pop()
                comp.append(p)
                for q in ((p[0] + 1, p[1]), (p[0] - 1, p[1]), (p[0], p[1] + 1), (p[0], p[1] - 1)):
                    if q in pts:
                        pts.remove(q)
                        stack.append(q)
            comps.append(comp)
        comps.sort(key=lambda c: -len(c))
        if len(comps) >= BAR_CELLS:
            big, small = comps[:BAR_CELLS], comps[BAR_CELLS:]
            big.sort(key=lambda c: sum(angle(*p) for p in c) / len(c))
            centers = [sum(angle(*p) for p in c) / len(c) for c in big]
            for c in small:                            # мелкие кусочки — к ближайшей ячейке по углу
                m = sum(angle(*p) for p in c) / len(c)
                big[min(range(BAR_CELLS), key=lambda i: abs(centers[i] - m))].extend(c)
            for i, c in enumerate(big):
                for p in c:
                    labels[p] = bar * BAR_CELLS + i
            print(f"  полоска {bar + 1}: найдено {BAR_CELLS} ячеек")
        else:                                          # не нашли островки — делим дугу поровну
            allp = [p for c in comps for p in c]
            if not allp:
                continue
            a0 = min(angle(*p) for p in allp)
            a1 = max(angle(*p) for p in allp)
            for p in allp:
                i = min(BAR_CELLS - 1, int((angle(*p) - a0) / (a1 - a0 + 1e-6) * BAR_CELLS))
                labels[p] = bar * BAR_CELLS + i
            print(f"  полоска {bar + 1}: островков {len(comps)} — делю дугу на {BAR_CELLS} равных частей")

    def px565(p):
        if p[3] < 128:
            return (0, 0, 0)
        c = ((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3)
        return (c & 0xFF, c >> 8, 255)

    empty, full, lab = bytearray(), bytearray(), bytearray()
    for y in range(y0, y1):
        for x in range(x0, x1):
            empty += bytes(px565(E[x, y]))
            full += bytes(px565(F[x, y]))
            lab.append(labels.get((x, y), 0xFF))

    def arr(name, data, typ="uint8_t"):
        rows = ["  " + ",".join(f"0x{v:02x}" for v in data[i:i + 32]) + "," for i in range(0, len(data), 32)]
        return f"const {typ} {name}[] = {{\n" + "\n".join(rows) + "\n};\n"

    src = f"""// Сгенерировано tools/png2lvgl.py из art/ui/ui_bars_*.png — не редактировать вручную
// Полоски состояния в исходном размере (1 пиксель арта), RGB565 + альфа, 3 байта на пиксель.
#include <stdint.h>

const int ui_bars_x = {x0}, ui_bars_y = {y0}, ui_bars_w = {w}, ui_bars_h = {h};
const int ui_bars_cells = {BAR_CELLS};
{arr("ui_bars_empty", empty)}
{arr("ui_bars_full", full)}
// Номер ячейки для каждого пикселя: полоска*{BAR_CELLS} + ячейка, 0xFF — не ячейка
{arr("ui_bars_label", lab)}"""
    (OUT / "ui_bars.c").write_text(src, encoding="utf-8")
    hdr = """// Сгенерировано tools/png2lvgl.py — не редактировать вручную
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
extern const int ui_bars_x, ui_bars_y, ui_bars_w, ui_bars_h, ui_bars_cells;
extern const uint8_t ui_bars_empty[], ui_bars_full[], ui_bars_label[];
#ifdef __cplusplus
}
#endif
"""
    (OUT / "ui_bars.h").write_text(hdr, encoding="utf-8")
    print(f"  art/ui/ui_bars_* -> ui_bars.c ({w}x{h}, {len(empty) * 2 // 1024} КБ)")
    return True


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    for old in list(OUT.glob("spr_*.c")) + list(OUT.glob("ui_bars.*")):
        old.unlink()
    pngs = sorted(p for p in ART.rglob("*.png")
                  if "templates" not in p.parts            # шаблоны не конвертируем
                  and not p.stem.startswith("ui_bars_"))   # полоски — отдельным форматом (make_bars)
    if not pngs:
        print("В art/ нет PNG")
        return 1
    names = []
    for p in pngs:
        names.append(convert(p))
        print(f"  {p.relative_to(ROOT).as_posix()} -> {names[-1]}")
        if p.stem in BREATHE:
            inh = make_inhale(Image.open(p).convert("RGBA"))
            names.append(convert(p, inh, c_name(p) + "_inhale"))
            print(f"      + {names[-1]}")
    header = ["// Сгенерировано tools/png2lvgl.py — не редактировать вручную",
              "#pragma once", "#include <lvgl.h>", "",
              "#ifdef __cplusplus", 'extern "C" {', "#endif", ""]
    header += [f"extern const lv_img_dsc_t {n};" for n in names]
    header += ["", "#ifdef __cplusplus", "}", "#endif", ""]
    (OUT / "sprites.h").write_text("\n".join(header), encoding="utf-8")
    make_bars()
    print(f"Готово: {len(names)} спрайт(ов) в {OUT.relative_to(ROOT).as_posix()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
