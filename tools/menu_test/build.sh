#!/usr/bin/env bash
# Uso: tools/menu_test/build.sh <build>; deja menu_test en la carpeta actual.
set -e
B="$(cd "$1" && pwd)"; R="$(cd "$(dirname "$0")/../.." && pwd)"
python3 "$R/tools/menu_test/features.py" "$R" > feat.inc
O=$(ninja -C "$B" -t targets all | grep -E "psx-runtime.dir/recomp-ui/.*\.o:" | cut -d: -f1)
ninja -C "$B" $O libSDL3.a >/dev/null || ninja -C "$B" $O _deps/sdl3-build/libSDL3.a >/dev/null
INC=$(ninja -C "$B" -t commands CMakeFiles/psx-runtime.dir/recomp-ui/src/consoles/psx/psx_menu_provider.cpp.o | tail -1 | grep -o "\-I[^ ]*\|-isystem [^ ]*" | sort -u | tr '\n' ' ')
g++ -g -O1 -fsanitize=address -w -DLNG_SDL3=1 -DPSX_SDL3=1 -DRECOMP_UI_ENABLE_MODS=1 $INC -I"$R/recomp-ui/src" -I. \
    "$R/tools/menu_test/menu_test.cpp" $(for o in $O; do echo "$B/$o"; done) "$B/_deps/sdl3-build/libSDL3.a" \
    -o menu_test -lfreetype -lGL -ldl -lpthread -lm
