#!/usr/bin/env bash
# Usage: tools/re/banco/gpu/build.sh <build>  -> /tmp/sfex_gpu/gpu.so
# Compiles gpu.c and the software drawing with that build's options; what is
# missing from the runtime is left as empty functions.
set -e
B="$(cd "$1" && pwd)"; A="$(cd "$(dirname "$0")" && pwd)"; O=/tmp/sfex_gpu; mkdir -p $O
S=CMakeFiles/psx-runtime.dir/psxrecomp/runtime/src
for f in gpu gpu_render gpu_sw_renderer; do
    (cd "$B"; eval "$(ninja -t commands $S/$f.c.o | tail -1 | sed "s# -o [^ ]*# -fPIC -o $O/$f.o#; s#-MF [^ ]*#-MF $O/$f.d#")") 2>/dev/null
done
gcc -w -O1 -fPIC -c "$A/banco.c" -o $O/banco.o
python3 - $O <<'P'
import subprocess, sys, ctypes
O = sys.argv[1]; o = [O + '/' + x + '.o' for x in ('gpu', 'gpu_render', 'gpu_sw_renderer', 'banco')]
nm = [l.split() for l in subprocess.check_output(['nm'] + o, text=True).splitlines()]
defs = {l[2] for l in nm if len(l) == 3}; und = {l[1] for l in nm if len(l) == 2 and l[0] == 'U'} - defs
libc = ctypes.CDLL('libm.so.6'); vals = {'debug_cpu_ptr', 's_frame_count', 'psx_compiled_irq_resume_pc', 'psx_last_irq_check_pc'}
out = ''
for s in sorted(und):
    if s.startswith('_') or hasattr(libc, s) or hasattr(ctypes.CDLL(None), s): continue
    init = {'g_psx_ram_mask': '={0x1fffff}', 'g_psx_ram_size': '={0x200000}'}.get(s, '')
    out += 'unsigned long long %s[4]%s;\n' % (s, init) if s.startswith('g_') or s in vals else 'long %s(){return 0;}\n' % s
open(O + '/vacias.c', 'w').write(out)
P
gcc -w -fPIC -c $O/vacias.c -o $O/vacias.o
gcc -shared -Wl,-Bsymbolic -o $O/gpu.so $O/*.o -lm
