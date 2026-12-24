#!/bin/bash
# comparar.sh [millones de pasos] : gte.cpp de psxrecomp contra sfex_gte.c
set -e
cd "$(dirname "$0")/../../.."
T=${TMPDIR:-/tmp}/sfex_gte; mkdir -p "$T"
I="-Ipsxrecomp/runtime/include -Isrc/port $(ls -d psxrecomp/shared-cores/*/include psxrecomp/lib/*/include 2>/dev/null | sed 's/^/-I/' | tr '\n' ' ')"
D="-DPSX_ENABLE_BLOCK_CYCLES=1 -DPSX_NO_DEBUG_TOOLS=1 -O2 -g"
g++ -std=c++20 $D $I -c psxrecomp/runtime/src/gte.cpp -o "$T/viejo.o"
gcc -std=c11 $D $I -c src/port/sfex_gte.c -o "$T/nuevo.o"
# los nombres nuevos llevan new_ delante
objcopy $(nm "$T/nuevo.o" | awk '$2=="T"{print "--redefine-sym " $3 "=new_" $3}') "$T/nuevo.o"
g++ -std=c++20 $D $I tools/prueba/gte/comparar.cpp "$T/viejo.o" "$T/nuevo.o" -o "$T/comparar"
"$T/comparar" "$@"
