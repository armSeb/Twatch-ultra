#!/bin/bash
# Captures d'écran de la documentation, rendues sur PC avec le vrai code de
# l'interface (ui.c, apps, cadrans) et des données factices.
#   tools/capture/build.sh            → docs/img/*.png
# Pré-requis : gcc, git, Python 3 + Pillow, zlib. LVGL 9.2.2 est cloné dans $WORK.
# Les fonctions des pilotes que l'interface appelle sont remplacées
# automatiquement par des fonctions qui renvoient 0 (stubs_auto.c, généré) ;
# stubs_extra.c fournit les données factices (MeshCore, carte SD, batterie).
set -e
HERE=$(cd "$(dirname "$0")" && pwd); REPO=$(cd "$HERE/../.." && pwd); M=$REPO/main
WORK=${WORK:-/tmp/twatch-capture}; L=$WORK/lvgl
export SHOTS=$WORK/shots
mkdir -p "$WORK/obj" "$WORK/o" "$WORK/stub" "$SHOTS"
[ -d "$L" ] || git clone -q --depth 1 -b v9.2.2 https://github.com/lvgl/lvgl "$L"
mkdir -p "$WORK/inc" && cp "$HERE/lv_conf.h" "$WORK/inc/"
CFL="-DLV_CONF_INCLUDE_SIMPLE -I$WORK/inc -I$L"
if [ ! -f "$WORK/liblvgl.a" ]; then
    find "$L/src" -name '*.c' | xargs -P"$(nproc)" -I{} sh -c 'gcc -O1 -w -c '"$CFL"' {} -o '"$WORK"'/obj/$(echo {} | md5sum | cut -c1-12).o'
    ar rcs "$WORK/liblvgl.a" "$WORK"/obj/*.o
fi
# en-têtes ESP-IDF : tous ramenés à esp_stub.h
cp "$HERE/esp_stub.h" "$WORK/stub/"
for h in $(grep -ho '#include "[^"]*"' "$M"/*.c "$M"/*.h "$M"/meshcore/*.h | sed 's/#include "//;s/"$//' | sort -u); do
    [ -f "$M/$h" ] || [ -f "$M/meshcore/$h" ] || [ -f "$L/$h" ] || [ "$h" = lvgl.h ] && continue
    mkdir -p "$WORK/stub/$(dirname "$h")"; echo '#include "esp_stub.h"' > "$WORK/stub/$h"
done
CC="gcc -std=gnu17 -O0 -g -c -w -DSIM=1 -DMAX_CONTACTS=500 -DMAX_GROUP_CHANNELS=40 -DOFFLINE_QUEUE_SIZE=256 $CFL -include $WORK/stub/esp_stub.h -I$WORK/stub -I$L/.. -I$M -I$M/meshcore"
SRC="face_bake.c face_classic.c face_pub.c i18n.c pmode.c mc_alert.c apps.c settings.c notif_store.c emoji.c wclock.c
     meshcore/mc_text.c meshcore/mc_region.c app_chrono.c app_timer.c app_lamp.c app_steps.c app_gps.c app_voice.c
     app_rec.c app_mod.c app_map.c puca_model.c puca_sfx.c puca3d.c puca_actor.c puca_pack.c puca_scene.c app_demo.c app_flight.c app_mouse.c app_radio.c app_webrx.c"
for f in $SRC $(cd "$M" && ls fonts/*.c); do echo "$M/$f $WORK/o/$(echo $f | tr / _).o"; done | xargs -P"$(nproc)" -n2 sh -c "$CC \$0 -o \$1"
$CC -I"$HERE" "$HERE/compose_w.c" -o "$WORK/o/compose.o"
$CC -I"$HERE" "$HERE/app_mesh_w.c" -o "$WORK/o/app_mesh.o"
$CC -I"$HERE" "$HERE/app_puca_w.c" -o "$WORK/o/app_puca.o"
$CC -I"$HERE" "$HERE/puca_run_w.c" -o "$WORK/o/puca_run.o"
printf '#include "sim_main.c"\n#include "script.c"\n' > "$WORK/sim_all.c"
$CC -I"$HERE" "$WORK/sim_all.c" -o "$WORK/sim_all.o"
$CC "$HERE/stubs_extra.c" -o "$WORK/stubs_extra.o"
# édition des liens : chaque symbole manquant devient un remplaçant
: > "$WORK/stubs_auto.c"
for i in 1 2 3 4; do
    gcc -c -w "$WORK/stubs_auto.c" -o "$WORK/stubs_auto.o"
    if gcc -o "$WORK/sim" "$WORK/sim_all.o" "$WORK"/o/*.o "$WORK/stubs_extra.o" "$WORK/stubs_auto.o" "$WORK/liblvgl.a" -lm -lz 2> "$WORK/link.txt"; then break; fi
    grep -o "undefined reference to \`[^']*'" "$WORK/link.txt" | sed "s/.*\`//;s/'//" | sort -u | while read -r s; do
        if grep -rqE "\b$s\s*\(" "$M"/*.h "$M"/meshcore/*.h "$WORK/stub/"; then echo "long $s(){return 0;}"
        else echo "char $s[65536] __attribute__((aligned(64)));"; fi
    done >> "$WORK/stubs_auto.c"
done
[ -x "$WORK/sim" ] || { cat "$WORK/link.txt"; exit 1; }
# ONLY=puca : seulement les écrans du Púca
EMOJI_BIN=$REPO/assets/emoji.bin PUCA_PAK=$REPO/assets/puca.pak "$WORK/sim"
cd "$REPO/docs/img"
C="python3 -I $HERE/compose.py"
$C puca.png puca-caresse puca-cheval puca-bouc
$C puca-course.png puca-course0-1 puca-spectre2 puca-chute
$C puca-soins.png puca-oeuf puca-repas puca-malade
$C puca-garderobe.png puca-pelage puca-decor puca-quetes
[ -z "$ONLY" ] || exit 0
$C faces.png pub-watch retro-watch digital-watch
$C themes.png pub-disp retro-disp digital-disp
$C themes-apps.png pub-launcher retro-menu digital-launcher
$C screens.png digital-list digital-detail digital-menu
$C control-fr.png digital-quick digital-quick-mode
$C control-en.png en-quick en-quick-mode
$C update-fr.png digital-ota digital-ota-ap
$C update-en.png en-ota en-ota-ap
$C power-modes.png digital-pmode
$C meshcore-alert.png digital-alert digital-mesh-conv digital-mesh-sheet
$C sd-repair.png digital-sd digital-sdrepair
echo "captures : $REPO/docs/img (écrans bruts : $SHOTS)"
