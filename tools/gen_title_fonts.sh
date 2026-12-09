#!/bin/sh
# Polices de titre des thèmes (main/fonts/font_title_serif.c, font_title_tech.c).
# Latin-1 + Œœ Ÿ, tirets, guillemets, … et € ; le reste (icônes, autres
# alphabets) retombe sur font_title (--lv-fallback).
#   Pub, Rétro : DejaVu Serif Bold (licence Bitstream Vera / domaine public)
#   Digital    : JetBrains Mono ExtraBold (SIL OFL 1.1)
# Besoins : lv_font_conv (npm i -g lv_font_conv), paquets fonts-dejavu et fonts-jetbrains-mono.
set -e
OUT="$(dirname "$0")/../main/fonts"
R="0x20-0x7E,0xA0-0xFF,0x152-0x153,0x178,0x2013-0x2014,0x2018-0x201E,0x2026,0x20AC"
SERIF=${SERIF:-/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf}
TECH=${TECH:-/usr/share/fonts/truetype/jetbrains-mono/JetBrainsMono-ExtraBold.ttf}
for p in "font_title_serif:$SERIF" "font_title_tech:$TECH"; do
    n=${p%%:*}; f=${p#*:}
    lv_font_conv --no-compress --no-prefilter --bpp 4 --size 30 --font "$f" -r "$R" \
        --lv-fallback font_title --format lvgl --lv-include lvgl.h --lv-font-name "$n" -o "$OUT/$n.c"
done
