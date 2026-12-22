# Menu del juego (F1)

Desde el 21 dic 2026 usa el **formato comun de los ports** (zn-fighters, KOF XI
Atomiswave y KOF XI PS2; medidas en `docs/menu.md` del port PS2): panel al
centro, acciones y categorias a la izquierda, opciones a la derecha. Antes era
un panel lateral con pestanas (8 dic 2026).

Codigo, en `patches/recomp-ui/0002-menu-f10.patch`: `psx_menu_panel.cpp`
(dibujo y mouse), `psx_menu_font.h` (letra de 5 x 8 pixeles, propia de los
ports), `psx_menu_provider.cpp` (opciones y navegacion), `psx_menu_controls.cpp`
(controles). Prueba fuera del juego: `tools/menu_test`.

## Medidas

- Panel de 620 x 310 unidades (hasta 560 de ancho en ventanas angostas), a la
  mayor escala entera que cabe en 88 % del alto y 90 % del ancho: 2 a 720p, 3 a
  1080p, 4 a 1440p. Lineas de 16; columna izquierda de 115.
- Alrededor, el juego oscurecido a la mitad.

## Colores (del poster del arcade; en `psx_menu_panel.h`)

| Uso | Color |
|---|---|
| Fondo del panel | #120D1A |
| Borde de arriba y marca de la opcion elegida | #E8452E |
| Barra de la categoria: con el foco / sin el | #A82E20 / #5C1E18 |
| Titulos, valor elegido y mensajes | #FFA046 |
| Barra de la opcion elegida | #322442 |
| Texto / secundario / apagado | #E2E5EC / #9A96AA / #564E68 |
| RESTART | #78C8FF |

## Teclas

| | Teclado | Control | Mouse |
|---|---|---|---|
| Abrir / cerrar | F1 (tambien F10 y Ctrl+L) | PS / Guide, y el de Menu button; START cierra | |
| Mover | Arriba / Abajo | cruz, palanca izquierda | puntero, rueda |
| Abrir categoria, cambiar valor | Derecha, Enter | Derecha, ✕ | boton izquierdo |
| Valor anterior; volver si la linea no tiene valor | Izquierda | Izquierda | |
| Volver / cerrar | Esc, Retroceso | ○ | boton derecho |
| Otra categoria | Q / E, Re Pag / Av Pag, Tab | L1 / R1, L2 / R2 | |

Vuelve a abrirse donde se cerro si el foco estaba en las opciones; si no, en
RESUME.

**Menu button** (CONTROLS): PS / Guide only, SELECT + START (por defecto) o Hold
SELECT (1 segundo, como antes). PS / Guide abre siempre. Con SELECT + START, el
juego recibe cada uno por separado con 80 ms de retraso y ninguno si van juntos
(`chord_filter` en `sfex_port.c`); con otro boton apretado no se toca nada, asi
que START + golpe y el reinicio L1+L2+R1+R2+START+SELECT siguen igual.

## Teclas F en uso

| Tecla | Que hace |
|---|---|
| F1, F10 | Menu |
| F2 / F4 | Practice: reproducir / grabar al dummy (R3 / L3). F4 graba tambien en el port de KOF XI Atomiswave |
| F3 | Modo del control (runtime) |
| F5 / Shift+F5 | Guardar / cargar estado rapido |
| F6 / Ctrl+F6 | Scanlines / intercambiar puertos |
| F7 | Estados |
| F8 | Retroceder |
| F9 | Avance rapido |
| F11, F12 | Libres |

## Secciones (formato comun a los ports, 13 dic 2026)

Las mismas pestanas y el mismo orden que el menu del port de KOF XI PS2
(transversal); lo exclusivo de este port va en su pestana o al final:

| Pestana | Que tiene |
|---|---|
| VIDEO | Imagen del runtime (Display, preset, PGXP como carpeta); despues Window (16:9 / 4:3), Full picture, Arcade proportions y arte lateral |
| ON-SCREEN INFO | Input history, Button style, Bottom band, Notifications |
| TRAINING | Frame meter, Frame meter position, Practice: record dummy (+ Max recording), Practice stage |
| GAME | Everything unlocked, Auto save and load, Secret challengers, Skip loading screens, Fast loading, Fast CD drive, disco |
| CONTROLS | Player 1 / Player 2 (ver abajo), Controller 1 port, Menu button |
| SYSTEM | Sonido y el resto del System del runtime; Pause in menu, Exit confirmation |
| ADVANCED | Hotkeys, otros mods, General |
| REPLAYS | Exclusiva de este port: Save replays, Stop replay, Page y la lista |

RESUME, RESTART GAME, LAUNCHER y QUIT GAME van en la columna izquierda; las
tres ultimas preguntan una vez ("REALLY QUIT?"). NETPLAY va despues de REPLAYS
cuando exista. El reparto esta en `psx_menu_provider.cpp` (`port_feature_tab`,
`port_option_tab`, `remap_section`, `kOrder`).

## Controls 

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
