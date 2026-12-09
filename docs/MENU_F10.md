# Menu F10 (en el juego)

Diseño elegido el 8 dic 2026: **A, panel lateral** (lienzo de propuestas:
https://claude.ai/artifact/4a8Xrx7iG8fV7P4UfpGJrT). Implementado en
`patches/recomp-ui/0009-menu-side-panel.patch`.

## Medidas (a 720 líneas; se escalan por alto/720, entre 1 y 3)

| Elemento | Tamaño |
|---|---|
| Filas (Lato regular) | 21 px, alto de fila 50 px |
| Valores (Lato negrita) | 19 px |
| Descripción, ruta, avisos | 17 px |
| Encabezado y pestañas (negrita) | 16 px |
| Ayuda de botones | 15 px |
| Panel | 47 % del ancho, mínimo 600 px |

## Colores

| Uso | Color |
|---|---|
| Fondo del panel | #0B0E16 al 94 % |
| Texto / secundario | #F2F4F8 / #9AA6BF |
| Foco (pestaña, fila, valor) | #FF8A1F (naranja de P1) |
| Requiere reiniciar | #F5B23C |

## Navegación

- ▲ ▼ filas, ◀ ▶ valor, ✕ / Enter entrar o ejecutar, ○ / Esc volver
  (en la raíz de una sección cierra el menú), L1 / R1 (Q / E) sección, F10 cerrar.

## Secciones

Game (System, Disc) · Picture (Display, PGXP como carpeta) · Sound · Controls ·
EX2 Plus (mod del port) · More (General, Hotkeys, otros mods).
