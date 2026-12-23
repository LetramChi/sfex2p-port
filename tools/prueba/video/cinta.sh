#!/bin/bash
# cinta.sh <objetos de build> <comando de enlace> <repo> <salida> <objeto(s) del dibujo...>
# Enlaza un ejecutable que graba y repite cintas de dibujo (cinta.c).
# El comando de enlace es la ultima linea de: ninja -t commands psx-runtime
set -e
B=$1; LINK=$2; R=$3; OUT=$4; shift 4; T=$(mktemp -d)
gcc -O2 -std=gnu11 -DPSX_MAX_PLAYERS=2 -I$R/psxrecomp/runtime/include -c $(dirname $0)/cinta.c -o $T/cinta.o
cat > $T/map <<M
gl_backend_get real_gl_backend_get
gl_renderer_present_vram real_gl_renderer_present_vram
gl_renderer_restage_vram_after_savestate real_gl_renderer_restage_vram_after_savestate
gl_renderer_pgxp_render_wanted real_gl_renderer_pgxp_render_wanted
psx_capture_wants_readback tape_wants
psx_capture_store_frame tape_store
host_osd_needs_present tape_dirty
psx_host_hud_draw tape_hud
psx_host_overlay_draw tape_overlay
host_osd_image tape_osd
host_osd_status_image tape_status
host_osd_volume_image tape_volume
M
cd $B; L=$(cat $LINK); n=0
for o in "$@"; do
    objcopy --redefine-syms=$T/map $(echo $L | tr ' ' '\n' | grep "/$o\$") $T/$n.o
    L=${L//$(echo $L | tr ' ' '\n' | grep "/$o\$")/$T/$n.o}; n=$((n+1))
done
EXE=$(echo "$L" | grep -o -- '-o [^ ]*' | tail -1 | cut -c4-)
eval "${L//-o $EXE/-o $OUT $T/cinta.o}"
