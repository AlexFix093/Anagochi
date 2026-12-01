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
ROOT = pathlib.Path(__file__).resolve().parent.parent
ART = ROOT / "art"
OUT = ROOT / "Tamagotchi" / "src" / "sprites"


def c_name(path: pathlib.Path) -> str:
    name = re.sub(r"[^0-9a-zA-Z_]", "_", path.stem).lower()
    return "spr_" + name


def convert(png: pathlib.Path) -> str:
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

    name = c_name(png)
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
    pngs = sorted(ART.rglob("*.png"))
    if not pngs:
        print("В art/ нет PNG")
        return 1
    names = []
    for p in pngs:
        names.append(convert(p))
        print(f"  {p.relative_to(ROOT).as_posix()} -> {names[-1]}")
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
