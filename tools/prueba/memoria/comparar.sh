#!/bin/bash
# comparar.sh [millones de pasos] : memory.c de psxrecomp contra sfex_memory.c
set -e
cd "$(dirname "$0")/../../.."
T=${TMPDIR:-/tmp}/sfex_memoria; mkdir -p "$T"
S=psxrecomp/runtime/src
I="-Ipsxrecomp/runtime/include -I$S -Isrc/port $(find psxrecomp -type d -name include -path '*shared*' | sed 's/^/-I/' | tr '\n' ' ')"
D="-DPSX_ENABLE_BLOCK_CYCLES=1 -DPSX_NO_DEBUG_TOOLS=1 -DPSX_HAS_DIAGNOSTIC_RINGS=0 -O2 -g -w"
gcc -std=gnu11 $D $I -c $S/memory.c -o "$T/v1.o"
for f in psx_ram_geometry text_source_guard kernel_patch_ranges; do gcc -std=gnu11 $D $I -c $S/$f.c -o "$T/$f.o"; done
gcc -std=gnu11 $D $I -c src/port/sfex_memory.c -o "$T/n.o"
objcopy $(nm "$T/n.o" | awk '$2 ~ /[TDB]/{print "--redefine-sym " $3 "=new_" $3}') "$T/n.o"
g++ -std=c++20 $D $I tools/prueba/memoria/comparar.cpp "$T"/{v1,n,psx_ram_geometry,text_source_guard,kernel_patch_ranges}.o -o "$T/comparar"
"$T/comparar" "$@"
