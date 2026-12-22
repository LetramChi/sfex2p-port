"""Dibuja savestates con la GPU del port: python3 ver.py <salida.png> <pst>...
A la izquierda como en el original (12 lineas negras arriba), a la derecha con
Full picture."""
import ctypes as C, os, struct, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../..'))
from pst import sections
from PIL import Image
import numpy as np
L = C.CDLL('/tmp/sfex_gpu/gpu.so')
def draw(path, rows):
    s = sections(path)[1]; r = s[2]; b = struct.unpack_from('<I', r, 0x1EB0EC)[0]
    out = np.zeros((240, 512), '<u2')
    L.t_run(r, s[8][:1024 * 1024], C.c_uint32(0x1fac50 + b * 0x1750 + 0x5b8 * 4 - 4), b, rows,
            out.ctypes.data_as(C.c_void_p))
    return Image.fromarray(np.stack([(out >> k & 31) << 3 for k in (0, 5, 10)], -1).astype('u1')[:228])
im = Image.new('RGB', (1290, 460 * (len(sys.argv) - 2)))
for i, f in enumerate(sys.argv[2:]):
    for j, rows in enumerate((0, 12)): im.paste(draw(f, rows).resize((640, 456)), (j * 650, i * 460))
im.save(sys.argv[1])
