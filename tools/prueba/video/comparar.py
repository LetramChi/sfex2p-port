#!/usr/bin/env python3
"""comparar.py <carpeta vieja> <carpeta nueva> <nombre> [carpeta de imagenes]
Compara las imagenes que dejo cinta.c. Por cuadro: memoria de video (16 bits) y ventana."""
import struct, sys
import numpy as np

def frames(path):
    with open(path, "rb") as f:
        while True:
            h = f.read(8)
            if len(h) < 8: return
            w, hh = struct.unpack("<2i", h)
            img = np.frombuffer(f.read(w * hh * 3), np.uint8).reshape(hh, w, 3)
            yield img, np.frombuffer(f.read(1 << 20), np.uint16).reshape(512, 1024)

old, new, name = sys.argv[1:4]
out = sys.argv[4] if len(sys.argv) > 4 else None
n = same = 0; worst = (0, -1); mem = 0; px = big = total = 0; mx = 0
for i, ((a, ma), (b, mb)) in enumerate(zip(frames(f"{old}/{name}.rgb"), frames(f"{new}/{name}.rgb"))):
    n += 1
    if a.shape != b.shape: print(name, "tamano", a.shape, b.shape); break
    d = np.abs(a.astype(np.int16) - b).max(axis=2); c = int((d > 0).sum())
    mem += int((ma != mb).sum()); px += c; big += int((d > 8).sum()); total += d.size; mx = max(mx, int(d.max()))
    same += c == 0
    if c > worst[0]: worst = (c, i); keep = (a, b, d)
print(f"{name:10s} {n} cuadros, {same} iguales; puntos distintos {100*px/max(total,1):.4f}% (>8: {100*big/max(total,1):.4f}%), maximo {mx}; memoria distinta {mem}; peor cuadro {worst[1]}")
if out and worst[1] >= 0:
    from PIL import Image
    a, b, d = keep
    Image.fromarray(np.hstack([a, b, np.repeat(np.clip(d * 8, 0, 255).astype(np.uint8)[:, :, None], 3, 2)])).save(f"{out}/{name}.png")
