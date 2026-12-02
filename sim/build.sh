#!/usr/bin/env bash
# Сборка Anagochi Preview (.exe для Windows) на Linux через MinGW.
#   LVGL_DIR=путь/к/lvgl-8.4.0  sim/build.sh
# Результат: build/AnagochiPreview.exe
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LVGL_DIR="${LVGL_DIR:?укажите LVGL_DIR — папку с исходниками LVGL 8.4.0}"
CC=x86_64-w64-mingw32-gcc
CXX=x86_64-w64-mingw32-g++
OUT="$ROOT/build"
OBJ="$OUT/obj"
mkdir -p "$OBJ"

# lvgl.h ищем как <lvgl.h> — нужна папка, внутри которой лежит lvgl/
LVGL_PARENT="$(cd "$LVGL_DIR/.." && pwd)"
INC=(-DLV_CONF_INCLUDE_SIMPLE -D_POSIX_THREAD_SAFE_FUNCTIONS=200112L -I"$ROOT/Tamagotchi/src/sprites" -I"$ROOT/sim" -I"$ROOT/sim/stubs" -I"$ROOT/Tamagotchi" -I"$LVGL_DIR" -I"$LVGL_PARENT")

echo "LVGL…"
find "$LVGL_DIR/src" -name '*.c' | while read -r f; do
  o="$OBJ/lvgl_$(echo "$f" | md5sum | cut -c1-12).o"
  [ -f "$o" ] || echo "$CC -c -O2 -w ${INC[*]} $f -o $o"
done | xargs -P"$(nproc)" -I{} sh -c '{}'

echo "Спрайты…"
for f in "$ROOT"/Tamagotchi/src/sprites/*.c; do
  $CC -c -O2 -w "${INC[@]}" "$f" -o "$OBJ/sprite_$(basename "$f" .c).o"
done

echo "Приложение…"
$CXX -std=gnu++17 -O2 -Wall -Wno-unused-parameter -Wno-unused-variable -Wno-missing-field-initializers \
  "${INC[@]}" "$ROOT/sim/sim_main.cpp" "$ROOT/Tamagotchi/pet.cpp" "$ROOT/Tamagotchi/ui.cpp" "$ROOT/Tamagotchi/game_steps.cpp" \
  "$OBJ"/lvgl_*.o "$OBJ"/sprite_*.o \
  -static -mwindows -lgdi32 -luser32 -o "$OUT/AnagochiPreview.exe"
echo "Готово: $OUT/AnagochiPreview.exe"
