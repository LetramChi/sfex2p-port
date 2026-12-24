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
| F9 | Avance rapido |
| F11 | Pantalla completa / ventana (tambien Alt+Enter y Ctrl+F) |
| F12 | Libre |

## Secciones (formato comun a los ports, 13 dic 2026)

Las mismas pestanas y el mismo orden que el menu del port de KOF XI PS2
(transversal); lo exclusivo de este port va en su pestana o al final:

| Pestana | Que tiene |
|---|---|
| VIDEO | Imagen del runtime (Display, preset, filtros, correccion de perspectiva y geometria); despues Window (16:9 / 4:3) y arte lateral |
| ON-SCREEN INFO | Input history, Button style, Hits and damage, Notifications |
| TRAINING | Frame meter, Practice: record dummy (+ Max recording), Practice stage |
| GAME | Everything unlocked, Secret challengers |
| CONTROLS | Player, Device, Change buttons, Quick remap, Test controller (ver abajo), Menu button, Controller 1 port |
| SYSTEM | Sonido y el resto del System del runtime; Pause in menu |
| ADVANCED | Low latency input, Audio buffer, Save log, Mods, Hotkeys |
| REPLAYS | Exclusiva de este port: Save replays, Stop replay (solo mientras una corre) y la lista, 10 por pagina |

RESUME, RESTART GAME, LAUNCHER y QUIT GAME van en la columna izquierda; las
tres ultimas preguntan una vez ("REALLY QUIT?"). NETPLAY ira despues de REPLAYS
cuando exista. El reparto esta en `psx_menu_provider.cpp` (`port_feature_tab`,
`port_option_tab`, `remap_section`, `kOrder`).

## Ajustes de psxrecomp que no se muestran (22 dic 2026)

`[runtime] hidden_settings` de game.toml: salen del menu y de Settings del
launcher, y un valor guardado antes se ignora (vale el del juego).

- No aplican: mouse de PS1, JogCon, anti-deadzone analogo, filtros de video
  (el disco no tiene peliculas, solo musica y voces en STR/*.XA).
- Cambian como corre el juego (replays, red): Projection scale, PGXP precise
  culling, BIOS kernel HLE y Keep BIOS intro.
- Sin utilidad para el jugador: Skip BIOS boot animation (siempre encendido),
  carpeta de la memory card (siempre `saves`).
- Demasiado tecnicos, vale el valor de game.toml: los demas de PGXP (tolerance,
  position fallback, projection, depth buffer y su umbral, color, seam, CPU),
  Texture window batching, Accurate blending, Post shader, Supersample y los
  limites de resolucion dinamica.
- Enhanced audio: solo actuaba sin musica, asi que en las peleas no se notaba.
- Renderer: solo en el launcher (los paneles y la imagen necesitan OpenGL).
- `[controller] select_shortcuts = false`: SELECT + R3 / R1 / L1 parten sin
  asignar (SELECT es del juego y del menu). Se pueden asignar en el launcher.
- Mods ocultos: TCP Debug Server, Bezel Artwork, Playable Replays.
- Los cambios de disco solo aparecen en juegos de varios discos.

## De fabrica (22 dic 2026)

Decision de LetramChi: vienen siempre activas, sin opcion en el menu ni en el
launcher. `built_in = true` en `mods/preloaded/packages/sfex.port/1.0.0/manifest.toml`
(patch psxrecomp 0019); lo que el jugador tuviera guardado se ignora.

- Skip loading screens, Fast loading (x8), Auto save and load.
- Full picture, Arcade proportions.
- Sangre de la version japonesa, Tiger Genocide, escenario y clones de Shadowgeist.
- Loading note, Exit confirmation.
- Fast CD drive, al reves: siempre apagado.

Para que una vuelva a ser opcion, quitar su linea `built_in`; con
`default_enabled = false` ademas queda apagada (buscar una falla). PGXP sigue
siendo opcion, y tambien **Everything unlocked** (LetramChi, 22 dic 2026): parte
activa y se puede apagar para desbloquear jugando (al reiniciar). El guardado
automatico no escribe lo que ella fuerza; guardar a mano desde MEMORY CARD con
la opcion puesta si lo deja en el archivo.

Opciones que parten apagadas (LetramChi, 22 dic 2026): **Save replays** (REPLAYS) y
**Practice: record dummy** (TRAINING: Off / Play once / Loop). Se aplican al
momento, sin reiniciar. La lista de repeticiones funciona siempre: Save replays
solo decide si se graba, desde la pelea siguiente.

## Controls 

Mismo formato que los otros ports: una sola pagina para los dos jugadores.

- **Player** (◀ ▶): de quien son las lineas de abajo.
- **Device** (◀ ▶ o ✕): teclado, cada control conectado o ninguno; se guarda
  como en el launcher.
- **Change buttons**: una fila por boton (□ ✕ ○ △ L1 L2 R1 R2, direcciones,
  START, SELECT) con la accion del juego (BUTTON CONFIG) y el boton fisico, y al
  final **Reset this device** (pide una segunda pulsacion).
- **Quick remap** y **Test controller**, del jugador elegido.
- Remapear una fila: ✕ y presionar el boton nuevo; 5 s sin nada = queda el
  anterior. Si el boton ya estaba en otra fila, se intercambian.
- Quick remap: panel arcade, los 6 golpes en orden (LP MP HP LK MK HK); verde
  asignado, naranja el siguiente con su cuenta, gris pendiente. Esc para.
- Test controller: panel arcade (palanca, 6 golpes, L1, L2, SELECT, START) que se
  ilumina con lo que recibe el juego segun el mapeo; ultimo boton y direccion
  en notacion numerica. Mantener ○ 1 s para volver.
- Archivos: teclado en keybinds.ini, controles en input.ini [mapping.<guid>]; el
  runtime los recarga al momento.

## Replays

La mas nueva primero, 10 por pagina ("Page 1 / 3" junto al titulo). En una pelea
◀ ▶ cambia de pagina (◀ en la primera vuelve a la columna izquierda) y ✕ la
reproduce. La duracion va a la derecha, como el valor de una opcion.

## Restart game en la misma ventana (24 dic 2026)

- Al arrancar se guarda en memoria el juego recien encendido (315 KB) y RESTART GAME
  vuelve a ese momento: mismo proceso, misma ventana, sin espera (src/port/sfex_restart.c;
  patches/psxrecomp/0027 y patches/recomp-ui/0003). Antes guarda el progreso pendiente,
  cierra la repeticion en curso, y despues vuelve a cargar el progreso.
- Se relanza el programa (la ventana se cierra y se abre) solo si hay un cambio marcado
  RESTART, al estar viendo una repeticion, o si el juego se abrio desde una repeticion o un
  estado. LAUNCHER tambien relanza; se va con el launcher.
