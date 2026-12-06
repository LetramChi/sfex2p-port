#!/usr/bin/env python3
"""Convierte una memory card .gme (DexDrive) a .mcd cruda (128 KB) para el port.

Uso: python tools/gme_to_mcd.py partida.gme card1.mcd
El port lee las memory cards como saves/.../card1.mcd (formato crudo).
"""
import struct, sys

def main():
    if len(sys.argv) != 3:
        print(__doc__); return 2
    d = open(sys.argv[1], 'rb').read()
    card = d[3904:3904 + 131072] if d[:11] == b'123-456-STD' else d
    if len(card) != 131072 or card[:2] != b'MC':
        print('error: no parece una memory card PS1 (.gme o .mcd)'); return 1
    for i in range(1, 16):
        fr = card[i * 128:(i + 1) * 128]
        if struct.unpack('<I', fr[0:4])[0] == 0x51:
            print(f'  bloque {i}: {fr[10:30].split(bytes(1))[0].decode("ascii", "replace")}')
    open(sys.argv[2], 'wb').write(card)
    print(f'escrito {sys.argv[2]} ({len(card)} bytes)')
    return 0

if __name__ == '__main__':
    sys.exit(main())
