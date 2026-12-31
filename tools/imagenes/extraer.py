#!/usr/bin/env python3
"""Takes all the images out of Street Fighter EX2 Plus (SLUS-01105), sorted, and
builds a page to see them in the browser.

    python tools/imagenes/extraer.py [disc.cue | disc.bin | data/files folder] [--salida imagenes]

With nothing, it looks for the disc in disc/ and then for the game's data/files folder. It leaves
<output>/index.html and one PNG per image, in folders by category. Nothing has to be
installed, and the output is not uploaded to the repo: it is content from each one's disc.

Formats (Dec 2026):
  TIM          loose, or inside a .PAC. The .PAC starts with its table (position and size, or
               only position) and each part can come compressed (LZSS: a byte of flags, high
               bit first; 1 = byte as is, 0 = two bytes with length and distance).
  KAO_xx.DP    fighter, 4 bits: 256x128 of texture, 256x128 of effects, 128x128 of faces and 5
               rows of palettes (3 colors of the fighter, 2 of effects). Which palette goes in each
               area is told by the triangles of the model, PL/PxxX.PAC.
  STxx.PD      stage: 16 rows of palettes and 1024x256 of 4-bit texture. STG2/SxxD.PAC has
               the background, 64x14 tiles of 16x32, and the frames of the animated tiles.
  MOG16/*.D    scoreboard, letters and common effects, without saying which palette each thing uses: it
               was written down by looking at what the game draws (kBloques).
"""
import argparse, base64, json, re, shutil, struct, sys, zlib
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[2]
NOMBRES = {0x00: "Kairi", 0x01: "Hokuto", 0x02: "Nanase", 0x03: "Doctrine Dark", 0x04: "Pullum", 0x05: "Sharon",
           0x06: "Skullomania", 0x07: "Shadowgeist", 0x08: "Cracker Jack", 0x09: "Guile", 0x0A: "Dhalsim",
           0x0B: "Garuda", 0x0C: "Ryu", 0x0D: "Ken", 0x0E: "Chun-Li", 0x0F: "Zangief", 0x10: "Blanka", 0x11: "Vega",
           0x15: "M. Bison", 0x16: "Sagat", 0x17: "Darun", 0x18: "Vulcano Rosso", 0x19: "Area",
           0x1A: "M. Bison II", 0x1D: "Cycloid", 0x1E: "Hayate"}
CARAS = [i for i in NOMBRES if i not in (0x1A, 0x1D)]
LUGARES = {0x00: "sunset", 0x01: "stranded ship", 0x02: "church at Christmas", 0x03: "forest", 0x04: "city",
           0x05: "train station", 0x06: "dinosaur park", 0x07: "clouds at sunset", 0x08: "red temple",
           0x09: "mountain village", 0x0A: "amusement park", 0x0B: "dojo at night", 0x0C: "snowy forest",
           0x0D: "space", 0x0E: "factory", 0x0F: "launch pad", 0x10: "jungle",
           0x11: "statue warehouse", 0x12: "fire gate", 0x14: "nebula", 0x15: "galaxy", 0x16: "airport"}
# Sheets of 512x256 at 4 bits: rectangle -> palette of GAME.PAL (row * 16 + column).
kBloques = {
    "GEF_1.D": [((0, 0, 256, 176), 96), ((0, 176, 256, 256), 0), ((256, 0, 512, 148), 16), ((256, 148, 512, 256), 33)],
    "GEF_2.D": [((0, 0, 256, 48), 49), ((0, 48, 256, 196), 97), ((0, 196, 128, 256), 64), ((128, 176, 256, 256), 42),
                ((256, 0, 512, 184), 96), ((256, 184, 424, 256), 104), ((424, 176, 512, 256), 42)],
    "GEF2.D": [((0, 0, 128, 32), 112), ((0, 32, 128, 64), 128), ((0, 64, 128, 96), 114), ((0, 96, 128, 256), 128),
               ((128, 0, 256, 256), 144), ((256, 0, 384, 64), 144), ((256, 64, 384, 256), 146),
               ((384, 0, 512, 160), 144), ((384, 160, 512, 256), 146)],
}
kBloques["EGEF_1.D"], kBloques["EGEF_2.D"] = kBloques["GEF_1.D"], kBloques["GEF_2.D"]


# ---- where the files are read from ----------------------------------------------------------------
class Disco:
    def __init__(self, ruta):
        if ruta.suffix.lower() == ".cue":
            m = re.search(r'FILE\s+"?(.+?)"?\s+BINARY', ruta.read_text(errors="replace"), re.I)
            if not m: sys.exit(f"The .cue does not say which its .bin is: {ruta}")
            ruta = ruta.with_name(m.group(1))
        self.f = open(ruta, "rb")
        self.crudo = self.f.read(12) == b"\0" + b"\xff" * 10 + b"\0"
        self.lista = {}
        pvd = self.sector(16)
        if pvd[1:6] != b"CD001": sys.exit(f"It does not look like a PS1 disc: {ruta}")
        self.carpeta(*struct.unpack_from("<I4xI", pvd, 158), "")
    def sector(self, n):
        self.f.seek(n * 2352 + 24 if self.crudo else n * 2048)
        return self.f.read(2048)
    def datos(self, n, largo): return b"".join(self.sector(n + i) for i in range((largo + 2047) // 2048))[:largo]
    def carpeta(self, n, largo, antes):
        d = self.datos(n, largo)
        for base in range(0, len(d), 2048):
            p = base
            while p < base + 2048 and d[p]:
                nombre = d[p + 33:p + 33 + d[p + 32]]
                donde, cuanto = struct.unpack_from("<I4xI", d, p + 2)
                if nombre not in (b"\0", b"\1"):
                    nombre = antes + nombre.split(b";")[0].decode("ascii", "replace")
                    if d[p + 25] & 2: self.carpeta(donde, cuanto, nombre + "/")
                    else: self.lista[nombre] = (donde, cuanto)
                p += d[p]
    def nombres(self): return sorted(self.lista)
    def leer(self, nombre): return self.datos(*self.lista[nombre])


class Carpeta:
    def __init__(self, ruta): self.lista = {p.relative_to(ruta).as_posix().upper(): p for p in ruta.rglob("*") if p.is_file()}
    def nombres(self): return sorted(self.lista)
    def leer(self, nombre): return self.lista[nombre].read_bytes()


def buscar(dado):
    if dado:
        p = Path(dado)
        if p.suffix.lower() == ".chd": sys.exit("A .chd does not work here: use the .cue/.bin, or the game's data/files folder.")
        if not p.exists(): sys.exit(f"It does not exist: {p}")
        return p
    for p in sorted((RAIZ / "disc").glob("*.cue")) + [RAIZ / "build-release/data/files", RAIZ / "data/files"]:
        if p.exists(): return p
    sys.exit("Game not found. Give the .cue: python tools/imagenes/extraer.py path/to/disc.cue")


# ---- formats -----------------------------------------------------------------------------------
def descomprimir(d):
    """The data, or None if it is not a complete compressed part."""
    o, p, n = bytearray(), 0, len(d)
    while p < n:
        avisos = d[p]; p += 1
        for b in range(7, -1, -1):
            if p >= n: break
            if avisos >> b & 1: o.append(d[p]); p += 1; continue
            if p + 1 >= n: return None
            largo, atras = (d[p] & 15) + 3, (d[p] >> 4) << 8 | d[p + 1]; p += 2
            if not atras or atras > len(o): return None
            for _ in range(largo): o.append(o[-atras])
    return bytes(o)


def partes(d):
    """The parts of a .PAC; empty if it has no table."""
    if len(d) < 8: return []
    n = struct.unpack_from("<I", d)[0]
    if not 4 <= n <= 0x400 or n % 4 or n >= len(d): return []
    w = struct.unpack_from(f"<{n // 4}I", d)
    if n % 8 == 0 and all(a + b <= len(d) for a, b in zip(w[::2], w[1::2])) and \
       all(w[i] + w[i + 1] <= w[i + 2] for i in range(0, len(w) - 2, 2)):
        return [d[a:a + b] for a, b in zip(w[::2], w[1::2])]
    if all(a < b for a, b in zip(w, w[1:])) and w[-1] <= len(d):
        return [d[a:b] for a, b in zip(w, w[1:] + (len(d),)) if a < b]
    return []


class Tim:
    """bits, width in pixels, height, pixels and palettes."""
    def __init__(self, d):
        try:
            marca, modo = struct.unpack_from("<II", d); p = 8; self.paletas = []
            if marca != 16 or modo & ~15 or (modo & 7) > 2: raise ValueError
            self.bits = 4 << (modo & 7)
            if modo & 8:
                n, x, y, w, h = struct.unpack_from("<I4H", d, p)
                if n != 12 + w * h * 2 or x + w > 1024 or y + h > 512: raise ValueError
                paso = 2 << self.bits
                todo = d[p + 12:p + n]; p += n
                self.paletas = [todo[i:i + paso] for i in range(0, len(todo), paso)]
            elif self.bits < 16: raise ValueError
            n, x, y, w, h = struct.unpack_from("<I4H", d, p)
            if not w * h or n != 12 + w * h * 2 or p + n > len(d) or x + w > 1024 or y + h > 512: raise ValueError
            self.w, self.h, self.pix, self.largo = w * 16 // self.bits, h, d[p + 12:p + n], p + n
        except struct.error: raise ValueError


def tims(d):
    """All the TIMs of a file."""
    out = []
    for parte in partes(d) or [d]:
        for datos in (parte, descomprimir(parte)):
            if not datos: continue
            p, antes = datos.find(b"\x10\0\0\0"), len(out)
            while p >= 0:
                try: t = Tim(datos[p:]) if p % 4 == 0 else None
                except ValueError: t = None
                if t: out.append(t)
                p = datos.find(b"\x10\0\0\0", p + (t.largo if t else 1))
            if len(out) > antes: break
    return out


def color(v): return bytes(((v & 31) * 255 // 31, (v >> 5 & 31) * 255 // 31, (v >> 10 & 31) * 255 // 31, 255 if v else 0))
def rgba(paleta): return [color(v) for v in struct.unpack(f"<{len(paleta) // 2}H", paleta)]
def indices(pix, bits): return pix if bits == 8 else bytes(v for b in pix for v in (b & 15, b >> 4))


def png(ruta, w, h, filas):
    def bloque(tipo, d): return struct.pack(">I", len(d)) + tipo + d + struct.pack(">I", zlib.crc32(tipo + d))
    ruta.parent.mkdir(parents=True, exist_ok=True)
    ruta.write_bytes(b"\x89PNG\r\n\x1a\n" + bloque(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
                     bloque(b"IDAT", zlib.compress(b"".join(b"\0" + f for f in filas), 6)) + bloque(b"IEND", b""))


class Hoja:
    """A 4 or 8-bit texture that uses several palettes by area."""
    def __init__(self, pix, bits, w):
        self.pix, self.bits, self.w, self.ix = pix, bits, w, indices(pix, bits)
        self.h = len(self.ix) // w
    def trozo(self, x, y, w, h):
        b = self.bits // 4
        o = Hoja.__new__(Hoja)
        o.bits, o.w, o.h = self.bits, w, h
        o.ix = b"".join(self.ix[(y + i) * self.w + x:(y + i) * self.w + x + w] for i in range(h))
        o.pix = o.ix if b == 2 else bytes(a | c << 4 for a, c in zip(o.ix[::2], o.ix[1::2]))
        return o
    def filas(self, paletas, cual=None):
        """cual: per row, list of (from, to, palette)."""
        for y in range(self.h):
            f = self.ix[y * self.w:(y + 1) * self.w]
            yield b"".join(paletas[p][v] for a, b, p in (cual(y) if cual else [(0, self.w, 0)]) for v in f[a:b])


class Salida:
    def __init__(self, carpeta): self.dir, self.items, self.vistos = carpeta, [], set()
    def poner(self, categoria, nombre, origen, w, h, filas, nota="", hoja=None, paletas=()):
        limpio = lambda s: re.sub(r"[^\w .()-]", "", s).strip()
        base = f"{limpio(categoria)}/{limpio(nombre)}"; archivo = base + ".png"; n = 2
        while archivo.lower() in self.vistos: archivo = f"{base} {n}.png"; n += 1
        self.vistos.add(archivo.lower())
        png(self.dir / archivo, w, h, filas)
        item = dict(c=categoria, n=nombre, o=origen, a=archivo, w=w, h=h, t=nota)
        b64 = lambda d: base64.b64encode(d).decode()
        if hoja and paletas: item["p"] = dict(b=hoja.bits, i=b64(hoja.pix), l=[[a, b64(p)] for a, p in paletas])
        self.items.append(item)
    def hoja(self, categoria, nombre, origen, hoja, paleta, nota="", otras=()):
        self.poner(categoria, nombre, origen, hoja.w, hoja.h, hoja.filas([rgba(paleta)]), nota, hoja, otras)
    def tim(self, categoria, nombre, origen, t, nota=""):
        if t.bits == 16:
            v = struct.unpack(f"<{t.w * t.h}H", t.pix[:t.w * t.h * 2])
            filas = (b"".join(map(color, v[y * t.w:(y + 1) * t.w])) for y in range(t.h))
            return self.poner(categoria, nombre, origen, t.w, t.h, filas, nota)
        otras = [(f"Palette {i + 1}", p) for i, p in enumerate(t.paletas)] if len(t.paletas) > 1 else ()
        self.hoja(categoria, nombre, origen, Hoja(t.pix[:t.w * t.h * t.bits // 8], t.bits, t.w), t.paletas[0], nota, otras)


# ---- fighters ------------------------------------------------------------------------------------
def zonas(modelo):
    """Which palette each pixel of the 256x128 texture uses, by the triangles of the model."""
    votos = [{} for _ in range(128 * 256)]
    w = struct.unpack(f"<{len(modelo) // 2}H", modelo[:len(modelo) // 2 * 2])
    for i in range(1, len(w) - 4):
        if not (0x7800 <= w[i] < 0x7810 and w[i + 2] & 0x19F == 8): continue
        puntas = (w[i - 1], w[i + 1], w[i + 3])
        us, vs = [q & 255 for q in puntas], [q >> 8 for q in puntas]
        if max(vs) > 127: continue
        for y in range(min(vs), max(vs) + 1):
            for x in range(min(us), max(us) + 1):
                c = votos[y * 256 + x]; c[w[i] & 15] = c.get(w[i] & 15, 0) + 1
    usa = [max(c, key=c.get) if c else None for c in votos]
    # What no triangle touches takes the palette next to it.
    while None in usa and any(v is not None for v in usa):
        nuevo = usa[:]
        for i, v in enumerate(usa):
            if v is None:
                x = i & 255
                for j in ((i - 1) if x else -1, (i + 1) if x < 255 else -1, i - 256, i + 256):
                    if 0 <= j < len(usa) and usa[j] is not None: nuevo[i] = usa[j]; break
        usa = nuevo
    return [v or 0 for v in usa]


def tramos(usa, w):
    def fila(y):
        out, a = [], 0
        for x in range(1, w + 1):
            if x == w or usa[y * w + x] != usa[y * w + a]: out.append((a, x, usa[y * w + a])); a = x
        return out
    return fila


def luchadores(d, s):
    for f in [n for n in d.nombres() if n.startswith("PLTEX/KAO_")]:
        k, i = d.leer(f), int(f[-5:-3], 16); quien = NOMBRES.get(i, f"{i:02X}")
        modelo = "PL2/P1DX.PAC" if i == 0x1D else f"PL/P{i:02X}X.PAC"
        fila = lambda n: k[40960 + 512 * n:41472 + 512 * n]
        usa = zonas(d.leer(modelo)); cuerpo = Hoja(k[:16384], 4, 256)
        for c in range(3):
            pal = [rgba(fila(c)[j * 32:j * 32 + 32]) for j in range(16)]
            s.poner("Fighters - textures", f"{quien} - color {c + 1}", f, 256, 128, cuerpo.filas(pal, tramos(usa, 256)))
        # The 4 faces replace the 64x64 corner of the texture: they use its same areas.
        cara = [usa[y % 64 * 256 + x % 64] for y in range(128) for x in range(128)]
        pal = [rgba(fila(0)[j * 32:j * 32 + 32]) for j in range(16)]
        s.poner("Fighters - expressions", quien, f, 128, 128, Hoja(k[32768:40960], 4, 128).filas(pal, tramos(cara, 128)))
        ef = [(f"Palette {n + 1}", k[42496 + 32 * n:42528 + 32 * n]) for n in range(32)]
        ef = [e for e in ef if any(e[1])]
        if ef: s.hoja("Fighters - effects", quien, f, Hoja(k[16384:32768], 4, 256), ef[0][1],
                      "The game changes the palette while it animates the effect: choose another one above.", ef)
    for i, t in zip(CARAS, tims(d.leer("TIM/FACE.PAC"))): s.tim("Fighters - portraits", NOMBRES[i], "TIM/FACE.PAC", t)


# ---- stages -------------------------------------------------------------------------------------
RAM = 0x8003A900        # where the third part of SxxD.PAC ends up, minus 16
def animadas(z):
    """First frame of each animated tile."""
    a, hasta, desde, _ = struct.unpack_from("<4I", z)
    if hasta == desde: return []
    return [struct.unpack_from("<H", z, p - RAM)[0] for p in struct.unpack_from(f"<{(hasta - desde) // 4}I", z, desde - RAM)
            if 16 <= p - RAM < desde - RAM]


def escenarios(d, s):
    for f in [n for n in d.nombres() if re.fullmatch(r"STTEX/ST..\.PD", n)]:
        n = int(f[-5:-3], 16); pd, m = d.leer(f), d.leer("STG2/ENDD.PAC" if n == 0x13 else f"STG2/S{n:02X}D.PAC")
        nombre = f"Stage {n:02X} - {LUGARES.get(n, '')}".rstrip(" -")
        z = m[struct.unpack_from("<I", m, 8)[0]:]; anim = animadas(z); textura = Hoja(pd[0x4000:], 4, 1024)
        paletas = {}
        def donde(clut):
            """Palette in video memory -> its place in the file."""
            y = clut >> 6 & 511; return (y - 472 if y >= 472 else y - 224) * 1024 + (clut & 63) * 32
        def pal(p):
            if p not in paletas: paletas[p] = rgba(pd[p:p + 32])
            return paletas[p]
        def casilla(desde, b):
            pag, clut, u, v = struct.unpack_from("<HHBB", b, desde)
            x, p = ((pag & 15) - 10) * 256 + u, donde(clut)
            return (x, v, p) if 0 <= x <= 1008 and v <= 224 and 0 <= p < 0x4000 and pag & 255 != 255 else None
        mapa = []
        for i in range(896):
            pag, cual = struct.unpack_from("<HH", m, 12 + 8 * i)
            if pag & 255 == 255: mapa.append(casilla(16 + 8 * anim[cual], z) if cual < len(anim) else None)
            else: mapa.append(casilla(12 + 8 * i, m))
        filas = []
        for y in range(448):
            fila = []
            for x in range(64):
                c = mapa[x * 14 + y // 32]
                if not c: fila.append(b"\0" * 64); continue
                a = (c[1] + y % 32) * 1024 + c[0]; p = pal(c[2]); fila += [p[q] for q in textura.ix[a:a + 16]]
            filas.append(b"".join(fila))
        while len(filas) > 32 and not any(filas[0]): filas.pop(0)       # the empty sky at the top
        s.poner("Stages - backgrounds", nombre, f, 1024, len(filas), filas, "The background goes all the way around.")
        # The sheet as it comes, with each tile's palette (also those of the other frames).
        celda = [None] * (64 * 8)
        largo = (struct.unpack_from("<I", z, 8)[0] - RAM - 16) // 8 if anim else 0
        for c in mapa + [casilla(16 + 8 * i, z) for i in range(largo)]:
            if c and c[1] % 32 == 0 and c[0] % 16 == 0: celda[c[1] // 32 * 64 + c[0] // 16] = c[2]
        ultima = next((c for c in celda if c is not None), 0)
        for i, c in enumerate(celda): ultima = celda[i] = ultima if c is None else c
        for c in celda: pal(c)
        s.poner("Stages - textures", nombre, f, 1024, 256, textura.filas(paletas,
                lambda y: [(x * 16, x * 16 + 16, celda[y // 32 * 64 + x]) for x in range(64)]),
                "3D objects may come out in the color of the neighboring tile.")
    for f in [n for n in d.nombres() if n.startswith("STTEX/") and n.endswith(".TIM")]:
        s.tim("Stages - textures", "Extra " + f[6:-4], f, tims(d.leer(f))[0])
    f = "MOG16/ST_DATA.D"; b = d.leer(f); todo = Hoja(b[:98304], 8, 512)
    for col in range(7):
        for fila in range(3):
            t = todo.trozo(col * 64, fila * 64, 64, 64); p = b[98304 + 512 * (col * 3 + fila):][:512]
            if len(p) == 512 and any(t.ix): s.hoja("Stages - thumbnails", f"Thumbnail {col * 3 + fila + 1:02d}", f, t, p)


# ---- scoreboard, common effects and bonus --------------------------------------------------------------
def comunes(d, s):
    titulos = {"GEF_1.D": ("Scoreboard and letters", "Messages and names"), "GEF_2.D": ("Scoreboard and letters", "Letters and numbers"),
               "EGEF_1.D": ("Scoreboard and letters", "Messages and names (English)"), "EGEF_2.D": ("Scoreboard and letters", "Letters and numbers (English)"),
               "GEF2.D": ("Common effects", "Sparks, fire and smoke")}
    for f, (cat, nombre) in titulos.items():
        g = d.leer("MOG16/EGAME.PAL" if f[0] == "E" else "MOG16/GAME.PAL")
        todas = [g[i:i + 32] for i in range(0, len(g), 32)]
        usa = [0] * (512 * 256)
        for (x0, y0, x1, y1), p in kBloques[f]:
            for y in range(y0, y1): usa[y * 512 + x0:y * 512 + x1] = [p] * (x1 - x0)
        h = Hoja(d.leer("MOG16/" + f), 4, 512)
        s.poner(cat, nombre, "MOG16/" + f, 512, 256, h.filas([rgba(p) for p in todas], tramos(usa, 512)),
                "The game uses the same picture with several palettes: choose another one above.", h,
                [(f"Palette {i}", p) for i, p in enumerate(todas) if any(p)])
    g = d.leer("MOG16/GAME.PAL"); filas = [(f"Row {i}", g[i * 512:i * 512 + 512]) for i in range(len(g) // 512)]
    s.hoja("Common effects", "Water, lightning and textures", "MOG16/SPCT.D", Hoja(d.leer("MOG16/SPCT.D"), 8, 512), filas[12][1],
           "Some areas use another palette.", filas)
    b = d.leer("MOG16/FIRE.D"); gris = b"".join(struct.pack("<H", (v >> 3) * 0x421 or 1) for v in range(256))
    s.hoja("Common effects", "Background fire", "MOG16/FIRE.D", Hoja(b[512:], 8, 512), b[:512])
    b = d.leer("MOG16/SHU7.PD"); s.hoja("Title, logos and demo", "Tiger and dragon", "MOG16/SHU7.PD", Hoja(b[512:], 8, 256), b[:512])
    p = d.leer("MOG16/BONUS.P"); pal = [(f"Palette {i // 32}", p[i:i + 32]) for i in range(0, len(p), 32) if any(p[i:i + 32])]
    for f, q, nombre in (("D1", 0, "Instructions"), ("D2", 16, "Instructions - satellite"), ("D3", 32, "Result")):
        s.hoja("Bonus", nombre, "MOG16/BONUS." + f, Hoja(d.leer("MOG16/BONUS." + f), 4, 256), p[q * 32:q * 32 + 32], "", pal)
    for f, q, nombre in (("D4", "P1", "Background - explosion"), ("D5", "P2", "Background - space")):
        s.hoja("Bonus", nombre, "MOG16/BONUS." + f, Hoja(d.leer("MOG16/BONUS." + f), 8, 256), d.leer("MOG16/BONUS." + q)[:512])
    s.hoja("Bonus", "Satellite", "MOG16/BO2.D1", Hoja(d.leer("MOG16/BO2.D1"), 4, 256), dict(pal)["Palette 54"], "Approximate palette.", pal)
    s.hoja("Bonus", "Water", "MOG16/BO2.D2", Hoja(d.leer("MOG16/BO2.D2"), 8, 128), gris, "In gray: its palette does not come with it.", filas)


# ---- everything that already comes as TIM ----------------------------------------------------------------
def sueltos(d, s):
    hechos = {i["o"] for i in s.items} | {"MOG16/ST_DATA.D"}
    cats = {"ADVER": "Title, logos and demo", "SEL2": "Select and versus", "MOG16": "Select and versus",
            "TIM": "Select and versus", "ENDP": "Endings", "STTEX": "Stages - textures"}
    unicos = set()
    for f in d.nombres():
        carpeta = f.split("/")[0]
        if f in hechos or f.endswith((".XA", ".DA")) or carpeta in ("STR", "OVL2"): continue
        b = d.leer(f); lista = tims(b)
        if f == "ADVER/ADVER.PAC":                                    # has compressed copies of two others
            lista = [t for t in lista if t.w * t.h > 16]
        m = re.fullmatch(r"ENDP/END(..)P\.PAC", f)
        for i, t in enumerate(lista):
            clave = (t.w, t.h, t.pix, b"".join(t.paletas))
            if clave in unicos: continue
            unicos.add(clave)
            nombre = f.split("/")[-1].rsplit(".", 1)[0] + (f" - {i + 1:02d}" if len(lista) > 1 else "")
            if m: nombre = f"Ending - {NOMBRES.get(int(m[1], 16), m[1])}" if i == 0 else f"Ending - text {i}"
            s.tim(cats.get(carpeta, "Others"), nombre, f, t)


def main():
    a = argparse.ArgumentParser(description="Takes the images out of SF EX2 Plus and builds a page to see them.")
    a.add_argument("juego", nargs="?", help=".cue, .bin or data/files folder (if not given, it is looked for)")
    a.add_argument("--salida", default=str(RAIZ / "imagenes"))
    a = a.parse_args()
    origen, salida = buscar(a.juego), Path(a.salida)
    print("Reading", origen)
    d = Carpeta(origen) if origen.is_dir() else Disco(origen)
    if "PLTEX/KAO_00.DP" not in d.nombres(): sys.exit("It is not Street Fighter EX2 Plus (PLTEX/KAO_00.DP is missing).")
    s = Salida(salida)
    for texto, paso in (("fighters", luchadores), ("stages", escenarios), ("scoreboard and effects", comunes), ("screens", sueltos)):
        print(f"  {texto}..."); paso(d, s)
    orden = ["Fighters - portraits", "Fighters - textures", "Fighters - expressions", "Fighters - effects",
             "Stages - backgrounds", "Stages - thumbnails", "Stages - textures", "Scoreboard and letters", "Common effects",
             "Select and versus", "Title, logos and demo", "Endings", "Bonus"]
    s.items.sort(key=lambda i: orden.index(i["c"]) if i["c"] in orden else 99)
    (salida / "datos.js").write_text("const DATOS=" + json.dumps(s.items, ensure_ascii=False, separators=(",", ":")) + ";", encoding="utf-8")
    shutil.copyfile(Path(__file__).with_name("visor.html"), salida / "index.html")
    print(f"Done: {len(s.items)} images. Open {salida / 'index.html'}")


if __name__ == "__main__":
    main()
