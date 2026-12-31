#!/usr/bin/env python3
"""Converts a .gme memory card (DexDrive) to a raw .mcd (128 KB) for the port.

Usage: python tools/gme_to_mcd.py game.gme card1.mcd
The port reads memory cards as saves/.../card1.mcd (raw format).
"""
import struct, sys

def main():
    if len(sys.argv) != 3:
        print(__doc__); return 2
    d = open(sys.argv[1], 'rb').read()
    card = d[3904:3904 + 131072] if d[:11] == b'123-456-STD' else d
    if len(card) != 131072 or card[:2] != b'MC':
        print('error: it does not look like a PS1 memory card (.gme or .mcd)'); return 1
    for i in range(1, 16):
        fr = card[i * 128:(i + 1) * 128]
        if struct.unpack('<I', fr[0:4])[0] == 0x51:
            print(f'  block {i}: {fr[10:30].split(bytes(1))[0].decode("ascii", "replace")}')
    open(sys.argv[2], 'wb').write(card)
    print(f'{sys.argv[2]} written ({len(card)} bytes)')
    return 0

if __name__ == '__main__':
    sys.exit(main())
