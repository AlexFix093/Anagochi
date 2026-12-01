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


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    for old in OUT.glob("spr_*.c"):
        old.unlink()
    pngs = sorted(p for p in ART.rglob("*.png") if "templates" not in p.parts)   # шаблоны не конвертируем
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
    print(f"Готово: {len(names)} спрайт(ов) в {OUT.relative_to(ROOT).as_posix()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
