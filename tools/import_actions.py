#!/usr/bin/env python3
"""
Окно действий (еда / игра / мытьё) из нарисованной картинки art/archive/actions_source.png (холст 156×156).

    python3 tools/import_actions.py  -> art/ui/ui_popup_actions.png

Прозрачность только "да/нет", близкие оттенки сливаются (как в tools/import_popup.py), картинка обрезается по краю.
Где кнопки и крестик — см. ACTION_BTNS / ACTION_CLOSE в tools/png2lvgl.py (пиксели обрезанной картинки).
"""
import pathlib
import sys

from PIL import Image

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from import_popup import clean  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "art" / "archive" / "actions_source.png"
DST = ROOT / "art" / "ui" / "ui_popup_actions.png"


def main():
    im = clean(Image.open(SRC).convert("RGBA"))
    bb = im.getbbox()
    im.crop(bb).save(DST)
    print(f"окно {bb[2] - bb[0]}x{bb[3] - bb[1]} -> {DST.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
