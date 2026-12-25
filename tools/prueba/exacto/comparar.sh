#!/bin/bash
# comparar.sh [millones de pasos] : pgxp.cpp + gte.cpp de psxrecomp contra sfex_exact.c + sfex_gte.c
set -e
cd "$(dirname "$0")/../../.."
T=${TMPDIR:-/tmp}/sfex_exacto; mkdir -p "$T"
I="-Ipsxrecomp/runtime/include -Isrc/port"
D="-DPSX_ENABLE_BLOCK_CYCLES=1 -DPSX_NO_DEBUG_TOOLS=1 -O2 -g -w -ffp-contract=off"
g++ -std=c++20 $D $I -c psxrecomp/runtime/src/gte.cpp -o "$T/v1.o"
g++ -std=c++20 $D $I -c psxrecomp/runtime/src/pgxp.cpp -o "$T/v2.o"
gcc -std=gnu11 $D $I -c src/port/sfex_gte.c -o "$T/n1.o"
gcc -std=gnu11 $D $I -c src/port/sfex_exact.c -o "$T/n2.o"
for f in n1 n2; do      # los nombres nuevos que se repiten llevan new_ delante
    objcopy $(nm "$T/$f.o" | awk '$2=="T" && $3~/^gte_/{print "--redefine-sym " $3 "=new_" $3}') "$T/$f.o"
done
g++ -std=c++20 $D $I tools/prueba/exacto/comparar.cpp "$T"/{v1,v2,n1,n2}.o -o "$T/comparar"
"$T/comparar" "$@"
