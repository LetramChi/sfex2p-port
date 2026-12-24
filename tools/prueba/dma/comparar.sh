#!/bin/bash
# comparar.sh [millones de pasos] : dma.c y timers.c de psxrecomp contra los del port
set -e
cd "$(dirname "$0")/../../.."
T=${TMPDIR:-/tmp}/sfex_dma; mkdir -p "$T"
S=psxrecomp/runtime/src
I="-Ipsxrecomp/runtime/include -I$S -Isrc/port -Itools/prueba/dma $(find psxrecomp -type d -name include -path '*shared*' | sed 's/^/-I/' | tr '\n' ' ')"
D="-DPSX_ENABLE_BLOCK_CYCLES=1 -DPSX_NO_DEBUG_TOOLS=1 -DPSX_NATIVE_FRAME_SUBMISSION=1 -O2 -g -w"
gcc -std=gnu11 $D $I -c $S/dma_media_jobs.c -o "$T/v1.o"
gcc -std=gnu11 $D $I -c $S/dma_gpu_ll.c -o "$T/v2.o"
gcc -std=gnu11 $D $I -c $S/timers.c -o "$T/v3.o"
for f in dma timers; do
    gcc -std=gnu11 $D $I -c src/port/sfex_$f.c -o "$T/$f.o"
    objcopy $(nm "$T/$f.o" | awk '$2 ~ /[TDB]/{print "--redefine-sym " $3 "=new_" $3}') "$T/$f.o"
done
g++ -std=c++20 $D $I tools/prueba/dma/comparar.cpp "$T"/v?.o "$T/dma.o" "$T/timers.o" -o "$T/comparar"
"$T/comparar" "$@"
