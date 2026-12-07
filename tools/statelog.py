#!/usr/bin/env python3
"""Lee sfex_state_log.bin (src/port/sfex_statelog.c) y muestra, cuadro a
cuadro, bytes elegidos del estado de cada jugador.

Uso:
  statelog.py LOG                       resumen: accion/vida/contador por cuadro
  statelog.py LOG --off 0x1798+0x17     columnas extra (offset dentro de la
                                        estructura de cada jugador)
  statelog.py LOG --changed A-B         offsets que cambian entre los cuadros A y B
"""
import argparse
import struct
import sys

STRUCT = 0x187C
STATE = 0x1798          # bloque de estado dentro de la estructura


def frames(path):
    d = open(path, 'rb').read()
    assert d[:4] == b'SFXL', 'no es un registro de sfex'
    ver, n = struct.unpack_from('<II', d, 4)
    regions = [struct.unpack_from('<II', d, 12 + i * 8) for i in range(n)]
    total = sum(l for _, l in regions)
    off = 12 + n * 8
    mem = bytearray(total)
    while off + 10 <= len(d):
        fr, p1, p2, cnt = struct.unpack_from('<IHHH', d, off)
        off += 10
        if off + cnt * 3 > len(d):
            break
        for i in range(cnt):
            o, v = struct.unpack_from('<HB', d, off + i * 3)
            mem[o] = v
        off += cnt * 3
        yield fr, p1, p2, bytes(mem)


def pad_str(p):
    names = [(0x10, 'U'), (0x40, 'D'), (0x80, 'L'), (0x20, 'R'), (0x8000, '[]'), (0x1000, '/\\'),
             (0x2000, 'O'), (0x4000, 'X'), (0x0400, 'L1'), (0x0800, 'R1'), (0x0100, 'L2'),
             (0x0200, 'R2')]
    return ''.join(n for b, n in names if p & b) or '.'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('log')
    ap.add_argument('--off', action='append', default=[],
                    help='offset en la estructura del jugador (ej. 0x1798+0x19)')
    ap.add_argument('--changed')
    a = ap.parse_args()
    offs = [eval(x) for x in a.off]
    fs = list(frames(a.log))
    if a.changed:
        lo, hi = (int(x) for x in a.changed.split('-'))
        sel = [m for fr, _, _, m in fs if lo <= fr <= hi]
        for o in range(STRUCT * 2):
            vals = [m[o] for m in sel]
            if len(set(vals)) > 1:
                p, so = divmod(o, STRUCT)
                print(f'P{p + 1} +0x{so:04x}: {" ".join(f"{v:02x}" for v in vals)}')
        return
    for fr, p1, p2, m in fs:
        row = [f'{fr:7d}']
        for p, pad in ((0, p1), (1, p2)):
            b = p * STRUCT + STATE
            row.append(f'P{p + 1} {pad_str(pad):8s} act {m[b + 0x12]:02x} pos {m[b + 0x13]:02x} '
                       f'fr {m[b + 0x17]:02x} hp {m[b + 0x14]:3d} cnt {m[b + 0x20]:2d}')
            row += [f'{m[p * STRUCT + o]:02x}' for o in offs]
        print(' | '.join(row))


if __name__ == '__main__':
    sys.exit(main())
