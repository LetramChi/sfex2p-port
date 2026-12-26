"""Marca el .exe para que Windows lo copie entero a memoria si corre desde un pendrive o la red.

Es lo que hace `editbin /SWAPRUN:CD,NET`; el enlazador de MinGW no tiene esa opcion. Sin esto
Windows trae el codigo del medio a medida que se usa, y lo puede soltar y traer de nuevo.
Uso: run_from_memory.py programa.exe
"""
import struct
import sys

REMOVABLE, NETWORK = 0x0400, 0x0800

with open(sys.argv[1], "r+b") as f:
    f.seek(0x3C)
    pe = struct.unpack("<I", f.read(4))[0]
    f.seek(pe)
    if f.read(4) != b"PE\0\0":
        sys.exit("run_from_memory: no es un .exe")
    f.seek(pe + 22)
    flags = struct.unpack("<H", f.read(2))[0]
    f.seek(pe + 22)
    f.write(struct.pack("<H", flags | REMOVABLE | NETWORK))
