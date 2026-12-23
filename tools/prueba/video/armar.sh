#!/bin/bash
# armar.sh <build> <repo> <salida>: enlaza un ejecutable de prueba con sfex_gpu.c y gpu.c
# de psxrecomp a la vez. <build> es un build de Ninja en Linux ya compilado con el port.
# Al salir imprime "VIDEO comparado: N llamadas, M distintas".
set -e
B=$1; R=$2; OUT=$3; T=$(mktemp -d)
F="-O2 -std=gnu11 -DPSX_MAX_PLAYERS=2 -I$R/src/port -I$R/psxrecomp/runtime/include -I$R/psxrecomp/runtime/src"
CC=${CC:-gcc}
$CC $F -c $R/src/port/sfex_gpu.c -o $T/new.o
$CC $F -w -c $R/psxrecomp/runtime/src/gpu.c -o $T/old.o
$CC $F -c $R/tools/prueba/video/doble.c -o $T/doble.o
GR=$(nm -u $T/new.o $T/old.o | awk '$2 ~ /^gr_/ && $2 !~ /^gr_(wide|backend)/{print $2}' | sort -u)
nm $T/doble.o | awk '$2=="T" && $3 ~ /^gpu_/{print $3" new_"$3}' > $T/new.map
nm $T/old.o | awk '$2 ~ /[TDBRVWC]/{print $3" old_"$3}' > $T/old.map
for g in $GR; do echo "$g new_$g" >> $T/new.map; echo "$g old_$g" >> $T/old.map; done
echo "psx_irq_raise old_sink_irq
mod_runtime_on_vblank old_sink" >> $T/old.map
objcopy --redefine-syms=$T/new.map $T/new.o
objcopy --redefine-syms=$T/old.map $T/old.o
cd $B
L=$(ninja -t commands psx-runtime | tail -1)
N=$(echo "$L" | tr ' ' '\n' | grep 'sfex_gpu\.c\.o$')
L=${L//$N/$T/new.o $T/old.o $T/doble.o}
EXE=$(echo "$L" | grep -o -- '-o [^ ]*' | tail -1 | cut -c4-)
eval "${L//-o $EXE/-o $OUT}"
