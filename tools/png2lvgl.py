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


BTN_ICON = 24       # иконки кнопок (art/ui/ui_btn_*.png): до 24×24 пикселей арта — как есть, больше — уменьшаем
BTN_ICON_SCALE = 2  # и увеличиваем ×2 (а не ×3), чтобы иконка помещалась внутри кружка с запасом


def fit_icon(im: Image.Image) -> Image.Image:
    """Большую картинку уменьшаем до BTN_ICON по большей стороне; прозрачность — либо есть, либо нет."""
    bb = im.getbbox()
    if bb:
        im = im.crop(bb)
    side = max(im.size)
    if side <= BTN_ICON:
        return im
    k = BTN_ICON / side
    small = im.resize((max(1, round(im.width * k)), max(1, round(im.height * k))), Image.LANCZOS)
    a = small.getchannel("A").point(lambda v: 255 if v >= 110 else 0)
    small.putalpha(a)
    return small


def convert(png: pathlib.Path, im: Image.Image = None, name: str = None) -> str:
    if im is None:
        im = Image.open(png).convert("RGBA")
    scale = SCALE
    opaque = png.stem.startswith("bg_")      # фон на весь экран: 1 пиксель арта, без прозрачности, ×3 делает плата
    if opaque:
        scale = 1
    elif png.stem.startswith("kbtn_"):        # кнопки кухни (tools/import_kitchen_btns.py): ×2, как окна
        scale = 2
    elif png.stem.startswith("ui_btn_"):
        im = fit_icon(im)
        scale = BTN_ICON_SCALE
    elif png.stem.startswith("ui_button_"):
        # Кнопка целиком (кружок + рисунок): обрезаем пустые края и берём целое увеличение,
        # при котором кнопка ближе всего к нынешним 72 точкам (36 px -> ×2, 24 px -> ×3)
        bb = im.getbbox()
        if bb:
            im = im.crop(bb)
        side = max(im.size)
        k = 72 / side
        if abs(k - round(k)) < 0.1 and round(k) >= 1:
            scale = int(round(k))                  # близко к целому — чёткое увеличение
        else:                                      # иначе плавно подгоняем ровно под 72 точки
            im = im.resize((round(im.width * k), round(im.height * k)), Image.LANCZOS)
            scale = 1
    im = im.resize((im.width * scale, im.height * scale), Image.NEAREST)
    w, h = im.size
    data = bytearray()
    for r, g, b, a in im.getdata():
        if a < 128:            # пиксель-арт: прозрачность либо есть, либо нет
            r = g = b = 0
            a = 0
        else:
            a = 255
        c = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        data += bytes((c & 0xFF, c >> 8)) if opaque else bytes((c & 0xFF, c >> 8, a))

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
  {{ {"LV_IMG_CF_TRUE_COLOR" if opaque else "LV_IMG_CF_TRUE_COLOR_ALPHA"}, 0, 0, {w}, {h} }},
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

    # 1) пиксели заливки: где "полный" отличается от "пустого"
    diff = set()
    for y in range(y0, y1):
        for x in range(x0, x1):
            pe_, pf_ = E[x, y], F[x, y]
            if (pe_[3] >= 128) != (pf_[3] >= 128) or (pf_[3] >= 128 and pe_[:3] != pf_[:3]):
                diff.add((x, y))

    # 2) островки (4-связность) — каждый островок это ячейка целиком, без деления по углу
    pts = set(diff)
    comps = []
    while pts:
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
    mean_angle = lambda c: sum(angle(*p) for p in c) / len(c)
    need = len(BARS) * BAR_CELLS
    comps.sort(key=lambda c: -len(c))
    cells, crumbs = comps[:need], comps[need:]
    if len(cells) < need:
        raise SystemExit(f"Найдено {len(cells)} ячеек, а нужно {need}: проверь, что ячейки разделены контуром")
    # 3) ячейки по углу (по часовой): первые 5 — сытость, следующие 5 — радость, последние 5 — чистота
    cells.sort(key=mean_angle)
    centers = [mean_angle(c) for c in cells]
    for c in crumbs:                                   # мелкие кусочки — к ближайшей ячейке по углу
        m = mean_angle(c)
        cells[min(range(need), key=lambda i: abs(centers[i] - m))].extend(c)
    labels = {}
    for i, c in enumerate(cells):
        for p in c:
            labels[p] = i                              # i = полоска*5 + ячейка
    for bar in range(len(BARS)):
        part = cells[bar * BAR_CELLS:(bar + 1) * BAR_CELLS]
        print(f"  полоска {bar + 1}: ячейки на углах " + ", ".join(f"{mean_angle(c):.0f}°" for c in part))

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


# ---------------- Покадровые анимации (папка с PNG -> один C-файл) ----------------
# Кадры хранятся в исходном размере (1 пиксель арта), обрезанными по содержимому; увеличивает ×3 плата.
# Кадры выравниваются по "точке опоры" — нижней точке яйца, которой оно касается земли, — поэтому
# разный размер холста при экспорте не важен. Цвета приводятся к палитре egg_idle_0 (без сглаживания).
# (папка в art/, имя в коде, проигрывать в обратном порядке номеров)
# (папка в art/, имя в коде, в обратном порядке?, выравнивание)
#   выравнивание "anchor"       — искать точку опоры (низ яйца) на каждом кадре (для нарисованных вручную)
#   выравнивание ("canvas", P)  — все кадры одного холста = спрайт яйца + запас P со всех сторон;
#                                 положение берётся из холста, без поиска (кадры из tools/make_wobble.py)
# Папки с кадрами, которые ещё не подключены: их не конвертируем (иначе каждый кадр стал бы
# отдельным большим спрайтом в прошивке)
WAITING_DIRS = ["egg/wobble_auto"]          # прежнее сгенерированное покачивание (tools/make_wobble.py)
ANIMS = [("egg/rock",        "anim_wobble", False, ("canvas", 12)),  # покачивание с прыжком (tools/make_rock.py)
         ("egg/shy_auto",    "anim_shy",    False, ("canvas", 12)),
         # анимации комнаты (tools/make_room_fx.py): холст 156×156 = весь экран
         ("bg/fx_steam",     "anim_fx_steam",   False, ("canvas", 0)),
         ("bg/fx_garland",   "anim_fx_garland", False, ("canvas", 0)),
         ("bg/fx_lantern",   "anim_fx_lantern", False, ("canvas", 0)),
         ("bg/fx_star",      "anim_fx_star",    False, ("canvas", 0)),
         ("bg/fx_kgarland",  "anim_fx_kgarland", False, ("canvas", 0)),   # кухня (tools/make_kitchen.py)
         ("bg/fx_oven",      "anim_fx_oven",    False, ("canvas", 0))]
# сон на зарядке рисуется кодом (ui.cpp, sleep_draw_cb); прежние кадры — art/archive/sleep_user_v1
ANIM_REF = "egg/egg_idle_0.png"     # кадр "стоит ровно": к нему привязывается точка опоры


def _frame_num(p: pathlib.Path) -> int:
    m = re.findall(r"\d+", p.stem)
    return int(m[-1]) if m else 0


def _anchor(im: Image.Image):
    """Точка опоры: середина самого нижнего ряда видимых пикселей (x, y — под этим рядом)."""
    a = im.getchannel("A")
    w, h = im.size
    px = a.load()
    for y in range(h - 1, -1, -1):
        xs = [x for x in range(w) if px[x, y] >= 128]
        if xs:
            return (min(xs) + max(xs) + 1) / 2.0, y + 1
    return w / 2.0, h


def write_anim_header(built):
    """anim.h есть всегда; HAVE_ANIM_<ИМЯ> — только для анимаций, у которых есть кадры."""
    (OUT / "anim.h").write_text("""// Сгенерировано tools/png2lvgl.py — не редактировать вручную
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Кадр в исходном размере (RGB565 + альфа, 3 байта на пиксель; у одноцветных — маска). ox/oy — левый верхний угол кадра
// в точках экрана относительно левого верхнего угла обычного яйца.
typedef struct { const uint8_t *data; int w, h, ox, oy; } AnimFrame;
// mono = 1: все видимые пиксели одного цвета (color, 0xRRGGBB). Тогда data — маска 1 бит на пиксель
// (ряды по (w+7)/8 байт, старший бит слева); на плате рисуется этим цветом (в 3 раза меньше памяти).
typedef struct { const AnimFrame *frames; int count; int mono; uint32_t color; } Anim;
""" + "".join(f"extern const Anim {n};\n#define HAVE_{n.upper()} 1\n" for n in built) + """#ifdef __cplusplus
}
#endif
""", encoding="utf-8")


def make_anim(folder: pathlib.Path, name: str, reverse: bool, align="anchor"):
    import math
    files = sorted(folder.glob("*.png"), key=_frame_num, reverse=reverse)
    if not files:
        return False
    ref = Image.open(ART / ANIM_REF).convert("RGBA")
    palette = sorted({p[:3] for p in ref.getdata() if p[3] >= 128})

    def snap(c, cache={}):
        if c not in cache:
            cache[c] = min(palette, key=lambda q: (q[0] - c[0]) ** 2 + (q[1] - c[1]) ** 2 + (q[2] - c[2]) ** 2)
        return cache[c]

    rax, ray = _anchor(ref)
    # Одноцветная анимация? (все видимые пиксели всех кадров одного цвета)
    seen = set()
    for f in files:
        for r, g, b, a in Image.open(f).convert("RGBA").getdata():
            if a >= 128:
                seen.add((r, g, b))
    mono = len(seen) == 1
    mono_color = next(iter(seen)) if mono else (255, 255, 255)
    frames = []
    for f in files:
        im = Image.open(f).convert("RGBA")
        bb = im.getbbox()
        # ox/oy — левый верхний угол кадра (в точках экрана) относительно левого верхнего угла обычного яйца
        if isinstance(align, tuple) and align[0] == "canvas":
            pad = align[1]
            ox, oy = (bb[0] - pad) * SCALE, (bb[1] - pad) * SCALE
            keep_colors = True                     # цвета уже из спрайта яйца — не трогаем
        else:
            ax, ay = _anchor(im)                   # точки опоры кадра и обычного яйца совпадают
            ox = round((rax - ax + bb[0]) * SCALE)
            oy = round((ray - ay + bb[1]) * SCALE)
            keep_colors = False
        im = im.crop(bb)
        w, h = im.size
        data = bytearray()
        if mono:                                   # маска: 1 бит на пиксель
            a = im.getchannel("A").load()
            for y in range(h):
                for x0 in range(0, w, 8):
                    byte = 0
                    for k in range(8):
                        if x0 + k < w and a[x0 + k, y] >= 128:
                            byte |= 0x80 >> k
                    data.append(byte)
            frames.append((f.name, w, h, ox, oy, data))
            continue
        for r, g, b, a in im.getdata():
            if a < 128:
                data += b"\x00\x00\x00"
            else:
                if not keep_colors:
                    r, g, b = snap((r, g, b))
                c = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
                data += bytes((c & 0xFF, c >> 8, 255))
        frames.append((f.name, w, h, ox, oy, data))

    def arr(n, data):
        rows = ["  " + ",".join(f"0x{v:02x}" for v in data[i:i + 32]) + "," for i in range(0, len(data), 32)]
        return f"static const uint8_t {n}[] = {{\n" + "\n".join(rows) + "\n};\n"

    parts = [f"// Сгенерировано tools/png2lvgl.py из art/{folder.relative_to(ART).as_posix()}/ — не редактировать вручную",
             "#include \"anim.h\"", ""]
    # Одинаковые кадры храним один раз (на плате они тоже увеличиваются один раз)
    uniq = {}
    for i, (_, w, h, ox, oy, data) in enumerate(frames):
        key = (w, h, bytes(data))
        if key not in uniq:
            uniq[key] = f"{name}_{len(uniq)}"
            parts.append(arr(uniq[key], data))
    parts.append(f"static const AnimFrame {name}_frames[] = {{")
    for fname, w, h, ox, oy, data in frames:
        parts.append(f"  {{ {uniq[(w, h, bytes(data))]}, {w}, {h}, {ox}, {oy} }},   // {fname}")
    parts.append("};")
    color = "0x%02X%02X%02X" % mono_color
    parts.append(f"const Anim {name} = {{ {name}_frames, {len(frames)}, {1 if mono else 0}, {color} }};")
    (OUT / f"{name}.c").write_text("\n".join(parts) + "\n", encoding="utf-8")
    total = sum(len(k[2]) for k in uniq)
    kind = "одноцветная, маска" if mono else "цветная"
    print(f"  art/{folder.relative_to(ART).as_posix()}/ -> {name}.c ({len(frames)} кадров, разных {len(uniq)}, {total // 1024} КБ, {kind})")
    return True


# ---------------- Окно состояния (art/ui/ui_popup_empty.png + ui_popup_full.png) ----------------
# Основа — "пустая" картинка. Ячейки — связные островки пикселей, где "полная" отличается от "пустой";
# островки делятся на полоски по высоте (сверху вниз), внутри полоски — слева направо.
POPUP_CLOSE = (104, 6, 128, 31)    # где крестик (пиксели арта): x0, y0, x1, y1
POPUP_SCALE = 2                    # окно увеличивается ×2 (на экране ~260×200)


def _c_rgba(im, scale):
    im = im.resize((im.width * scale, im.height * scale), Image.NEAREST)
    data = bytearray()
    for r, g, b, a in im.getdata():
        if a < 128:
            r = g = b = a = 0
        else:
            a = 255
        c = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        data += bytes((c & 0xFF, c >> 8, a))
    return im.width, im.height, data


def make_popup():
    pe, pf = ART / "ui" / "ui_popup_empty.png", ART / "ui" / "ui_popup_full.png"
    if not (pe.exists() and pf.exists()):
        return
    e, f = Image.open(pe).convert("RGBA"), Image.open(pf).convert("RGBA")
    ep, fp = e.load(), f.load()
    diff = {(x, y) for y in range(e.height) for x in range(e.width) if ep[x, y] != fp[x, y] and fp[x, y][3] >= 128}
    cells = []
    while diff:
        st, comp = [diff.pop()], []
        while st:
            q = st.pop(); comp.append(q)
            for d in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                n = (q[0] + d[0], q[1] + d[1])
                if n in diff:
                    diff.remove(n); st.append(n)
        if len(comp) >= 4:
            cells.append(comp)
    # полоски: группируем по верхнему ряду
    cells.sort(key=lambda c: (min(p[1] for p in c), min(p[0] for p in c)))
    bars = []
    for c in cells:
        top = min(p[1] for p in c)
        if bars and abs(min(p[1] for p in bars[-1][0]) - top) <= 2:
            bars[-1].append(c)
        else:
            bars.append([c])
    for b in bars:
        b.sort(key=lambda c: min(p[0] for p in c))
    per = max(len(b) for b in bars)
    parts = ["// Сгенерировано tools/png2lvgl.py из art/ui/ui_popup_*.png — не редактировать вручную",
             '#include "ui_popup.h"', ""]
    w, h, data = _c_rgba(e, POPUP_SCALE)
    parts.append("static const uint8_t base_map[] = {" + ",".join(str(x) for x in data) + "};")
    parts.append(f"const lv_img_dsc_t ui_popup_base = {{ {{ LV_IMG_CF_TRUE_COLOR_ALPHA, 0, 0, {w}, {h} }}, sizeof(base_map), base_map }};")
    entries = []
    for bi, b in enumerate(bars):
        for ci, c in enumerate(b):
            xs = [p[0] for p in c]; ys = [p[1] for p in c]
            x0, y0, x1, y1 = min(xs), min(ys), max(xs) + 1, max(ys) + 1
            cell = Image.new("RGBA", (x1 - x0, y1 - y0), (0, 0, 0, 0))
            cp = cell.load()
            for x, y in c:
                cp[x - x0, y - y0] = fp[x, y]
            cw, chh, cd = _c_rgba(cell, POPUP_SCALE)
            parts.append(f"static const uint8_t cell_{bi}_{ci}_map[] = {{" + ",".join(str(x) for x in cd) + "};")
            entries.append(f"  {{ {{ {{ LV_IMG_CF_TRUE_COLOR_ALPHA, 0, 0, {cw}, {chh} }}, sizeof(cell_{bi}_{ci}_map), cell_{bi}_{ci}_map }}, {x0 * POPUP_SCALE}, {y0 * POPUP_SCALE} }},")
    parts.append("const PopupCell ui_popup_cells[] = {")
    parts += entries
    parts.append("};")
    (OUT / "ui_popup.c").write_text("\n".join(parts) + "\n", encoding="utf-8")
    cx0, cy0, cx1, cy1 = POPUP_CLOSE
    (OUT / "ui_popup.h").write_text(f"""// Сгенерировано tools/png2lvgl.py — не редактировать вручную
#pragma once
#include <lvgl.h>
#ifdef __cplusplus
extern "C" {{
#endif
typedef struct {{ lv_img_dsc_t img; int16_t x, y; }} PopupCell;   // ячейка и её место в окне (точки экрана)
extern const lv_img_dsc_t ui_popup_base;
extern const PopupCell ui_popup_cells[];
#define HAVE_UI_POPUP 1
#define POPUP_BARS {len(bars)}
#define POPUP_CELLS {per}
#define POPUP_CLOSE_X {cx0 * POPUP_SCALE}
#define POPUP_CLOSE_Y {cy0 * POPUP_SCALE}
#define POPUP_CLOSE_W {(cx1 - cx0) * POPUP_SCALE}
#define POPUP_CLOSE_H {(cy1 - cy0) * POPUP_SCALE}
#ifdef __cplusplus
}}
#endif
""", encoding="utf-8")
    print(f"  art/ui/ui_popup_* -> ui_popup.c ({w}x{h}, полосок {len(bars)}, ячеек {[len(b) for b in bars]}, {len(data) // 1024} КБ)")


# ---------------- Окно действий (art/ui/ui_popup_actions.png, tools/import_actions.py) ----------------
# Основа — картинка без кнопок (на их месте фон окна), кнопки — отдельными картинками: они сжимаются при нажатии.
ACTION_BTNS = [(10, 37, 53, 83), (56, 37, 98, 83), (101, 37, 144, 83)]   # еда, игра, мытьё: x0, y0, x1, y1 (пиксели арта)
ACTION_CLOSE = (127, 9, 150, 31)                                          # крестик
ACTION_BG = (254, 246, 237, 255)                                          # фон окна под кнопками


def make_actions():
    src = ART / "ui" / "ui_popup_actions.png"
    if not src.exists():
        return
    im = Image.open(src).convert("RGBA")
    base = im.copy()
    bp = base.load()
    for x0, y0, x1, y1 in ACTION_BTNS:
        for y in range(y0, y1):
            for x in range(x0, x1):
                bp[x, y] = ACTION_BG
    parts = ["// Сгенерировано tools/png2lvgl.py из art/ui/ui_popup_actions.png — не редактировать вручную",
             '#include "ui_actions.h"', ""]
    w, h, data = _c_rgba(base, POPUP_SCALE)
    total = len(data)
    parts.append("static const uint8_t base_map[] = {" + ",".join(str(x) for x in data) + "};")
    parts.append(f"const lv_img_dsc_t ui_actions_base = {{ {{ LV_IMG_CF_TRUE_COLOR_ALPHA, 0, 0, {w}, {h} }}, sizeof(base_map), base_map }};")
    entries = []
    for i, (x0, y0, x1, y1) in enumerate(ACTION_BTNS):
        bw, bh, bd = _c_rgba(im.crop((x0, y0, x1, y1)), POPUP_SCALE)
        total += len(bd)
        parts.append(f"static const uint8_t btn_{i}_map[] = {{" + ",".join(str(x) for x in bd) + "};")
        entries.append(f"  {{ {{ {{ LV_IMG_CF_TRUE_COLOR_ALPHA, 0, 0, {bw}, {bh} }}, sizeof(btn_{i}_map), btn_{i}_map }}, {x0 * POPUP_SCALE}, {y0 * POPUP_SCALE} }},")
    parts.append("const PopupCell ui_actions_btns[] = {")
    parts += entries
    parts.append("};")
    (OUT / "ui_actions.c").write_text("\n".join(parts) + "\n", encoding="utf-8")
    cx0, cy0, cx1, cy1 = ACTION_CLOSE
    (OUT / "ui_actions.h").write_text(f"""// Сгенерировано tools/png2lvgl.py — не редактировать вручную
#pragma once
#include <lvgl.h>
#include "ui_popup.h"
#ifdef __cplusplus
extern "C" {{
#endif
extern const lv_img_dsc_t ui_actions_base;
extern const PopupCell ui_actions_btns[];       // еда, игра, мытьё (место — точки экрана внутри окна)
#define HAVE_UI_ACTIONS 1
#define ACTIONS_CLOSE_X {cx0 * POPUP_SCALE}
#define ACTIONS_CLOSE_Y {cy0 * POPUP_SCALE}
#define ACTIONS_CLOSE_W {(cx1 - cx0) * POPUP_SCALE}
#define ACTIONS_CLOSE_H {(cy1 - cy0) * POPUP_SCALE}
#ifdef __cplusplus
}}
#endif
""", encoding="utf-8")
    print(f"  art/ui/ui_popup_actions.png -> ui_actions.c ({w}x{h}, кнопок {len(ACTION_BTNS)}, {total // 1024} КБ)")


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    for old in list(OUT.glob("spr_*.c")) + list(OUT.glob("ui_bars.*")) + list(OUT.glob("anim_*.*")) + list(OUT.glob("ui_popup.*")) + list(OUT.glob("ui_actions.*")):
        old.unlink()
    anim_dirs = {(ART / a[0]).resolve() for a in ANIMS} | {(ART / d).resolve() for d in WAITING_DIRS}
    pngs = sorted(p for p in ART.rglob("*.png")
                  if "templates" not in p.parts            # шаблоны не конвертируем
                  and "archive" not in p.parts             # архив не конвертируем
                  and p.parent.resolve() not in anim_dirs  # кадры анимаций — отдельным форматом (make_anim)
                  and not p.stem.startswith("ui_bars_")    # полоски — отдельным форматом (make_bars)
                  and not p.stem.startswith("ui_popup_"))  # окно состояния — отдельным форматом (make_popup)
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
    header += [""] + [f"#define HAVE_{n.upper()} 1" for n in names]   # код может проверить, есть ли картинка
    header += ["", "#ifdef __cplusplus", "}", "#endif", ""]
    (OUT / "sprites.h").write_text("\n".join(header), encoding="utf-8")
    make_bars()
    make_popup()
    make_actions()
    built = [name for d, name, reverse, align in ANIMS if make_anim(ART / d, name, reverse, align)]
    write_anim_header(built)
    print(f"Готово: {len(names)} спрайт(ов) в {OUT.relative_to(ROOT).as_posix()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
