#!/usr/bin/env bash
# Rajdhani (SIL OFL, from vault project 2.062 hud-wallpaper) -> LVGL 9 fonts.
# Usage: tools/gen_fonts.sh   (needs node + network for npx lv_font_conv on first run)
set -euo pipefail
cd "$(dirname "$0")/.."
SRC=/run/media/bartek/Blue/elektronika/hud-wallpaper/app/src/main/res/font
OUT=components/ui_theme/fonts
CONV="npx --yes lv_font_conv@1.5.3"
# ASCII + Polish letters + degree sign + middle dot (arrows/symbols come from the LVGL fallback font)
TEXT_RANGE="0x20-0x7E,0xB0,0xB7,0x104,0x105,0x106,0x107,0x118,0x119,0x141,0x142,0x143,0x144,0xD3,0xF3,0x15A,0x15B,0x179,0x17A,0x17B,0x17C"
mkdir -p "$OUT"
# fallback = Montserrat enabled in sdkconfig (16/24) - it carries the LV_SYMBOL_* glyphs
for pair in 18:16 24:24 32:24; do
  size=${pair%%:*}; fb=${pair##*:}
  $CONV --font "$SRC/rajdhani_semibold.ttf" -r "$TEXT_RANGE" --size $size --bpp 4 --format lvgl \
        --no-compress --lv-include lvgl.h --lv-font-name font_hud_$size --lv-fallback lv_font_montserrat_$fb \
        -o "$OUT/font_hud_$size.c"
done
# Big clock: digits, colon, minus only
$CONV --font "$SRC/rajdhani_bold.ttf" -r "0x30-0x3A,0x2D" --size 72 --bpp 4 --format lvgl \
      --no-compress --lv-include lvgl.h --lv-font-name font_hud_clock_72 -o "$OUT/font_hud_clock_72.c"
cp /run/media/bartek/Blue/elektronika/hud-wallpaper/OFL-Rajdhani.txt "$OUT/"
ls -la "$OUT"
