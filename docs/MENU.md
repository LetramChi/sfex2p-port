# Menu del juego (F1)

Desde el 21 dic 2026 usa el **formato comun de los ports** (zn-fighters, KOF XI
Atomiswave y KOF XI PS2; medidas en `docs/menu.md` del port PS2): panel al
centro, acciones y categorias a la izquierda, opciones a la derecha. Antes era
un panel lateral con pestanas (8 dic 2026).

Codigo, en `src/menu/`: `psx_menu_panel.cpp`
(dibujo y mouse), `psx_menu_font.h` (letra de 5 x 8 pixeles, propia de los
ports), `psx_menu_provider.cpp` (opciones y navegacion), `psx_menu_controls.cpp`
(controles).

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
| Abrir / cerrar | F1 | PS / Guide, y el de Menu button; START cierra | |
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
| F1 | Menu |
| F2 / F4 | Practice: reproducir / grabar al dummy (R3 / L3). F4 graba tambien en el port de KOF XI Atomiswave |
| F3 | Mostrar FPS; en red, tambien ping, delay y rollback |
| F5 / Shift+F5 | Guardar / cargar estado rapido |
| F6 | Screen filter: el ultimo elegido, o nada (se guarda) |
| F7 | Estados |
| F9 | Avance rapido |
| F11 | Pantalla completa / ventana (tambien Alt+Enter) |
| F8 | Tras TAKE OVER en una repeticion: volver a donde se tomo el control (L3) |
| F10, F12 | Libres |

## Secciones (formato comun a los ports, 13 dic 2026)

Las mismas pestanas y el mismo orden que el menu del port de KOF XI PS2
(transversal); lo exclusivo de este port va en su pestana o al final:

| Pestana | Que tiene |
|---|---|
| VIDEO | Picture preset; **PICTURE**: Internal resolution, Texture filter, 3D correction, Antialiasing, Screen filter, Distant textures, Glow, Dithering, Smooth scaling; **WINDOW**: Fullscreen, Shape (16:9 / 4:3), Window size, VSync |
| ON-SCREEN INFO | Input history, Button style, Hits and damage, Notifications |
| TRAINING | Frame meter, Practice: record dummy (+ Max recording), Practice stage |
| GAME | Everything unlocked, Secret challengers |
| CONTROLS | Player, Device, Quick remap, Test controller, Menu button, Controller 1 port; **BUTTONS**: una linea por boton y Reset this device |
| SYSTEM | Volume, Audio buffer, Low latency input, Graphics card (solo Windows, sfex_card.h), Pause while this menu is open, Save log; **KEYBOARD SHORTCUTS** |
| REPLAYS | Exclusiva de este port: Save replays, Stop replay (solo mientras una corre) y la lista, 10 por pagina |
| NETPLAY | Create room, Join with a code, Your name, Input delay, Max rollback. Con una sala abierta: el codigo, Match set (No set, FT3, FT5, FT10; lo elige P1) y Close the room. Con rival: READY, Match set, el, Ping, Input delay y salir; abajo, los pasos que faltan y como termino el ultimo set; el menu se abre ahi solo al terminar una partida (`psx_menu_netplay.cpp`) |

Al conectar o sacar un control sale "P1 controller connected" o "P1 controller disconnected" (P2 igual),
tambien con el menu abierto. Con Notifications en IMPORTANT ONLY queda solo el de desconexion.

RESUME, RESTART GAME y QUIT GAME van en la columna izquierda; las
dos ultimas preguntan una vez ("REALLY QUIT?"). El reparto y el orden estan en una sola
tabla, `kPlaces` en `psx_menu_provider.cpp`.

**Un solo nivel (29 dic 2026)**: ninguna opcion queda dentro de otra. Lo que eran carpetas (CRT filter,
Image filtering, PGXP, Change buttons, Hotkeys, y la pestana ADVANCED) son lineas de su categoria bajo un
titulo, como en KOF XI United. El titulo no se elige y sigue a la vista con la primera linea que encabeza.

## Que se aplica al momento (29 dic 2026)

Todo VIDEO, tambien la forma de la ventana y los presets, mas Low latency input y Audio buffer. Se guarda en
settings.toml y el hilo principal lo relee y lo aplica (`settings_now` en `sfex_host.cpp`). Con el juego en
pausa la imagen se arma otra vez con Screen filter, Antialiasing, Glow y Smooth scaling; lo que cambia el
dibujo (Texture filter, 3D correction, Distant textures, Dithering) se ve al seguir. Los ajustes de imagen se
pueden cambiar tambien en red.

Solo esperan:

| Opcion | Que hace falta | Por que |
|---|---|---|
| Graphics card | cerrar y abrir el juego | Windows la elige al abrir el programa |
| Save log | la proxima vez que se abre | el archivo se abre primero |
| Everything unlocked, Secret challengers | RESTART GAME | cambian el juego desde el arranque |

Ajustes que se juntaron (un settings.toml de antes se entiende igual):

- Scanlines + Scanline strength + Screen model -> **Screen filter**. Screen model no hacia nada: solo se
  anotaba en el log. CRT TV suma franjas de rojo, verde y azul (y no usa FXAA, que las borraria).
- Texture mipmaps + Anisotropic -> **Distant textures** (Console / Standard = 4x / High = 16x).
- PGXP vertex correction + Perspective-correct textures -> **3D correction**.

## Ajustes de psxrecomp que no se muestran (22 dic 2026)

No existen en este port: un valor guardado antes se ignora y vale el que trae el
codigo (`src/port/sfex_settings.cpp` y `sfex_host.cpp`).

- No aplican: mouse de PS1, JogCon, anti-deadzone analogo, filtros de video
  (el disco no tiene peliculas, solo musica y voces en STR/*.XA).
- Cambian como corre el juego (replays, red): Projection scale, PGXP precise
  culling, BIOS kernel HLE y Keep BIOS intro.
- Sin utilidad para el jugador: Skip BIOS boot animation (siempre encendido),
  carpeta de la memory card (siempre `saves`).
- Demasiado tecnicos: los demas de PGXP (tolerance,
  position fallback, projection, depth buffer y su umbral, color, seam, CPU),
  Texture window batching, Accurate blending, Post shader, Supersample y los
  limites de resolucion dinamica.
- Enhanced audio: solo actuaba sin musica, asi que en las peleas no se notaba.
- Renderer: solo con `--renderer software` o `renderer = "software"` en settings.toml
  (los paneles y la imagen necesitan OpenGL).
- SELECT + R3 / R1 / L1 parten sin
  asignar (SELECT es del juego y del menu). Se pueden asignar en config.ini.
- Los cambios de disco solo aparecen en juegos de varios discos.

## De fabrica (22 dic 2026)

Decision de LetramChi: vienen siempre activas, sin opcion en el menu ni en el
launcher. En `src/port/sfex_options.cpp`, `fixed` (la funcion entera) u opcion sin
nombre (fija); lo que el jugador tuviera guardado se ignora.

- Skip loading screens, Auto save and load.
- Full picture, Arcade proportions.
- Sangre de la version japonesa, Tiger Genocide, escenario y clones de Shadowgeist.
- Loading note, Exit confirmation.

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
- **BUTTONS**: una fila por boton (□ ✕ ○ △ L1 L2 R1 R2, direcciones,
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

Mientras se ve una: START / Espacio / Enter pausa; derecha, un cuadro; izquierda, un cuadro atras, y mantenida
rebobina a 2x (a los 2,5 s, a 4x); arriba / abajo, velocidad; R1 / N, round siguiente; L1 / L2 (1 / 2), TAKE OVER;
triangulo / Retroceso, a la lista. Al soltar izquierda sigue corriendo o en pausa, como estaba.

**Como rebobina** (`sfex_rollback.c`, "rebobinar una repeticion"): guarda un punto cada 15 cuadros con lo mismo que
usa el juego en red; para ir a un cuadro carga el punto anterior y juega hasta ahi, sin mostrar, con los botones de
la cinta. Paneles, medidor, golpes y victorias vuelven con el (`sfex_wide_look_*`). Gasta 1 a 1,5 MB por segundo de
pelea, con tope de 192 MB: despues suelta uno de cada dos puntos viejos. Se libera al terminar. El log dice cuantos
puntos guardo y cuanto tardo cada vuelta. Prueba: `--replay pelea.psxrpl --rewind-test`, que vuelve varias veces (una
hasta el inicio) y tiene que terminar `in_sync`.

## Restart game en la misma ventana (24 dic 2026)

- Al arrancar se guarda en memoria el juego recien encendido (315 KB) y RESTART GAME
  vuelve a ese momento: mismo proceso, misma ventana, sin espera (src/port/sfex_restart.c).
  Antes guarda el progreso pendiente,
  cierra la repeticion en curso, y despues vuelve a cargar el progreso.
- Se relanza el programa (la ventana se cierra y se abre) solo si hay un cambio marcado
  RESTART, al estar viendo una repeticion, o si el juego se abrio desde una repeticion o un
  estado.
