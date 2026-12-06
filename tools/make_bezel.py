#!/usr/bin/env python3
"""make_bezel.py - genera el arte lateral original del overlay 16:9.

Diseno abstracto propio (degradado, rejilla diagonal y lineas de acento);
sin logos, textos ni personajes. Uso: python3 tools/make_bezel.py [salida.png]
"""
import math
import sys
from PIL import Image, ImageDraw, ImageFilter

W, H = 1920, 1080
GAME_W = H * 4 // 3                 # 1440: el juego 4:3 queda centrado
MARGIN = (W - GAME_W) // 2          # 240 por lado
P1 = (255, 122, 26)                 # acento P1 (naranjo)
P2 = (40, 150, 255)                 # acento P2 (azul)


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def main(out):
    img = Image.new("RGB", (W, H))
    px = img.load()
    top, bot = (16, 20, 34), (6, 8, 14)
    for y in range(H):
        base = lerp(top, bot, y / (H - 1))
        for x in range(W):
            # vineta suave hacia los bordes exteriores
            d = min(x, W - 1 - x) / MARGIN
            k = 0.75 + 0.25 * min(1.0, d)
            px[x, y] = tuple(int(c * k) for c in base)

    glow = Image.new("RGB", (W, H), (0, 0, 0))
    g = ImageDraw.Draw(glow)
    # rejilla diagonal tenue
    for side, col in ((0, P1), (1, P2)):
        x0 = 0 if side == 0 else W - MARGIN
        for i in range(-H, MARGIN + H, 36):
            a = (x0 + i, 0) if side == 0 else (x0 + MARGIN - i, 0)
            b = (x0 + i - H, H) if side == 0 else (x0 + MARGIN - i + H, H)
            g.line([a, b], fill=tuple(c // 14 for c in col), width=1)
        # lineas de acento junto al borde del juego
        ex = MARGIN - 3 if side == 0 else W - MARGIN + 2
        g.line([(ex, 0), (ex, H)], fill=col, width=2)
        ox = MARGIN - 12 if side == 0 else W - MARGIN + 11
        g.line([(ox, int(H * 0.08)), (ox, int(H * 0.92))],
               fill=tuple(c // 2 for c in col), width=1)
        # marcas angulares arriba y abajo
        for yy, dy in ((int(H * 0.08), 1), (int(H * 0.92), -1)):
            s = 1 if side == 0 else -1
            g.line([(ox, yy), (ox - s * 40, yy - dy * 40)],
                   fill=tuple(c // 2 for c in col), width=1)
    blur = glow.filter(ImageFilter.GaussianBlur(6))
    out_img = Image.new("RGB", (W, H))
    a, b, c = img.load(), glow.load(), blur.load()
    o = out_img.load()
    for y in range(H):
        for x in range(W):
            o[x, y] = tuple(min(255, a[x, y][i] + b[x, y][i] + c[x, y][i] // 2)
                            for i in range(3))
    out_img.save(out, optimize=True)


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "assets/overlay/bezel_16x9.png")
