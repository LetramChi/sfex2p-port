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

## Secciones

Game (System, Disc) · Picture (Display, PGXP como carpeta) · Sound · Controls ·
Extra (lo exclusivo de este juego) · More (General, Hotkeys, otros mods).

Las opciones del mod del port se reparten por lo que son:
- **Game**: Resume game; despues los ajustes del programa, primero las cargas
  y luego el comportamiento del menu: Fast loading (Off / x4 / x8 / x16 / As
  fast as possible), Fast CD drive (Off / x2 ... x8), Pause in menu, Exit
  confirmation; y al final, bajo una linea, lo que termina la sesion: Restart
  game, Return to launcher, Quit game (lejos de donde parte el cursor). El
  aviso de reinicio dice "(end of Game tab)". Fast loading y Fast CD drive son
  una sola fila: Off apaga la funcion y un valor la enciende con esa velocidad.
- **Extra** (carpeta Replays al final: repeticiones de peleas, ver src/port/sfex_replay.h): Window, Vertical position, Input history, Button
  style, Frame meter, Frame meter position (Bottom: sobre el COMMAND DISPLAY;
  Top: bajo las barras de vida), Bottom band, Practice: record dummy (Off / Play once /
  Loop; encendida suma debajo Max recording 15 / 30 / 60 s), Everything
  unlocked y Secret challengers.
  Si el overlay 16:9 o Picture position se apagaron en el launcher, vuelven a
  aparecer como carpeta con su interruptor para poder encenderlos.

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
