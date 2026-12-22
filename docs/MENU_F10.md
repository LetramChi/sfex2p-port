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
  (en la raíz de una sección cierra el menú), F10 cerrar.
- Sección: L1 / R1 o L2 / R2 (teclado: Q / E, Re Pág / Av Pág, Tab / Shift+Tab).
- Con la palanca: ▲ desde la primera fila pone el cursor en las pestañas
  (contorno blanco); ◀ ▶ cambian de sección y ▼ o ✕ vuelven a la lista.
- La palanca izquierda tambien mueve (sticks en modo LS).
- La ayuda de abajo muestra teclas (Enter, Esc, Q / E) si lo ultimo que se
  uso fue el teclado, y botones del control si fue el control.

## Secciones (formato comun a los ports, 13 dic 2026)

Las mismas pestanas y el mismo orden que el menu del port de KOF XI PS2
(transversal); lo exclusivo de este port va en su pestana o al final:

| Pestana | Que tiene |
|---|---|
| MAIN | Resume game; bajo una linea Restart game, Return to launcher, Quit game. El menu abre aca |
| VIDEO | Imagen del runtime (Display, preset, PGXP como carpeta); despues Window (16:9 / 4:3), Picture position y arte lateral |
| ON-SCREEN INFO | Input history, Button style, Bottom band, Notifications |
| TRAINING | Frame meter, Frame meter position, Practice: record dummy (+ Max recording), Practice stage |
| GAME | Everything unlocked, Auto save, Secret challengers, Fast loading, Fast CD drive, disco |
| CONTROLS | Player 1 / Player 2 (ver abajo) |
| SYSTEM | Sonido y el resto del System del runtime; Pause in menu, Exit confirmation |
| ADVANCED | Hotkeys, otros mods, General |
| REPLAYS | Exclusiva de este port: Save replays, Stop replay, Page y la lista |

NETPLAY va despues de REPLAYS cuando exista. Si no caben todas las pestanas,
la tira se desliza para mantener la actual a la vista (runtime_ui_imgui.cpp).
El reparto esta en `psx_menu_provider.cpp` (`port_feature_tab`,
`port_option_tab`, `remap_section`, `kOrder`).

## Abrir el menu

F10 o Ctrl+L con teclado; en un control, **SELECT mantenido 1 segundo** (solo,
sin otro boton; aparece una barra "HOLD SELECT: MENU"), en cualquier pantalla y
con cualquier jugador. Sirve en sticks y hitbox sin L3. Select + L3 tambien
abre el menu. Salir del juego: Game > Quit game (pide una segunda pulsacion) o
Esc con teclado.

## Controls (parche recomp-ui 0012)

- Controls > Player 1 / Player 2: **Device** (◀ ▶ o ✕: teclado, cada control
  conectado o ninguno; se guarda como en el launcher), **Quick remap**, **Test
  controller**, una fila por boton (□ ✕ ○ △ L1 L2 R1 R2, direcciones, START,
  SELECT) con la accion del juego (BUTTON CONFIG) y el boton fisico, y **Reset
  to default** (pide una segunda pulsacion).
- Remapear una fila: ✕ y presionar el boton nuevo; 5 s sin nada = queda el
  anterior. Si el boton ya estaba en otra fila, se intercambian.
- Quick remap: panel arcade, los 6 golpes en orden (LP MP HP LK MK HK); verde
  asignado, naranja el siguiente con su cuenta, gris pendiente. Esc para.
- Test controller: panel arcade (palanca, 6 golpes, L1, L2, SELECT, START) que se
  ilumina con lo que recibe el juego segun el mapeo; ultimo boton y direccion
  en notacion numerica. Mantener ○ 1 s para volver.
- Archivos: teclado en keybinds.ini, controles en input.ini [mapping.<guid>]; el
  runtime los recarga al momento.
