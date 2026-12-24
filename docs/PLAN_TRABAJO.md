# Plan de trabajo: salida con confirmacion + netplay GekkoNet

Base verificada el 5 dic 2026: arranca, menus, peleas, cargas, sonido y
Reset -> Mode Select OK con psxrecomp `1a7366d`, sin parches.

## Estado (6 dic 2026)

| Bloque | Estado |
|---|---|
| 0 Infraestructura (paquete sfex.port, HUD GL, RAM) | Probado en Windows (6 dic 2026) |
| 1A Esc con confirmacion | Probado OK |
| 1B START en MODE SELECT | Reemplazado (9 dic): SELECT mantenido 1 s abre el menu F10 en cualquier pantalla; START vuelve a ser solo el original |
| 1C Cargas rapidas | Activo (x8); falta medir con cronometro |
| Arranque directo (fast_boot, sin logos BIOS; replays del framework off) | Probado OK: Reset a MODE SELECT sigue bien |
| Todo desbloqueado (sfex.unlock-all, activo por defecto, sin depender de la memory card) | Probado OK: personajes, Hayate, MANIAC MODE completo, modos extra; textos del juego en amarillo (indicador de 100%) |
| 2 Netplay GekkoNet | En pausa (LetramChi quiere revisar otras cosas antes) |

Leccion: al registrar un transform de pad el runtime deja de gestionar el
modo del control; el port fuerza DIGITAL (el juego ignora botones en DualShock).

Regla general: todo se hace con APIs publicas de psxrecomp desde codigo del
port (`src/`), sin parchear el framework. Cada bloque termina con una version
para probar y su lista de pruebas.

---

## Bloque 0 - Infraestructura del port (base de todo lo demas)

psxrecomp solo llama codigo propio del juego (vblank, activacion) si un
paquete de mods lo declara. Se arma una vez y lo usan los bloques 1 y 2.

| # | Tarea | Archivos |
|---|---|---|
| 0.1 | Paquete precargado `sfex.port` (manifest con plugin de activacion y de vblank), activo por defecto | `mods/preloaded/packages/sfex.port/1.0.0/manifest.toml`, catalogo |
| 0.2 | Registro de plugins por constructor estatico (`psx_mod_register_activation_plugin`, `psx_mod_register_vblank_plugin`) | `src/port/sfex_port.c` |
| 0.3 | Compilar `src/` siempre via `EXTRAS_SOURCES` | `CMakeLists.txt` |
| 0.4 | Mini renderer de texto para la capa HUD (OpenGL: fuente bitmap propia, recuadro semitransparente) | `src/port/sfex_hud_gl.c`, `src/port/font8x8.h` |
| 0.5 | Lectura de RAM del juego (helper `sfex_ram_u8/u16/u32`) | `src/port/sfex_ram.h` |

Prueba: el juego arranca igual que antes y el log muestra `sfex.port activo`.

---

## Bloque 1 - Salir del juego con confirmacion

### 1A. Tecla Esc (no depende de la RAM)

| # | Tarea |
|---|---|
| 1A.1 | Capturar Esc con el input sink (`psx_host_set_input_sink`) y consumir el evento |
| 1A.2 | Al abrir: `psx_host_pause_push("sfex_exit")` + `psx_host_set_ui_capture(1)` (el juego se congela y no recibe botones) |
| 1A.3 | Dialogo centrado `SALIR DEL JUEGO` / `NO  SI`, NO marcado por defecto, dibujado en la capa HUD (`psx_host_set_hud_draw_cb`) |
| 1A.4 | Navegacion: izquierda/derecha (teclado y control), X/Enter confirma, O/Esc cancela |
| 1A.5 | SI: enviar `SDL_QUIT` (mismo camino que la X de la ventana: guarda memory card y sale) |
| 1A.6 | NO/cancelar: cerrar dialogo, `ui_capture(0)`, `pause_pop` |
| 1A.7 | No abrir si esta abierto el menu F10, el de savestates (F7) o el rewind |

### 1B. START en MODE SELECT (depende de la RAM)

| # | Tarea |
|---|---|
| 1B.1 | Confirmar la variable de pantalla con los savestates 08-11 (OPTION, seleccion de personaje, PRACTICE/DIRECTOR, titulo despues de salir). Candidato principal: `0x801DDEBD` = 4 en Mode Select |
| 1B.2 | Si el boton START del control se presiona con pantalla = Mode Select: consumir el evento y abrir el mismo dialogo |
| 1B.3 | En cualquier otra pantalla START funciona normal |
| 1B.4 | Documentar la variable en `docs/RAM_MAP.md` |

### Pruebas bloque 1

1. Esc en el titulo, en Mode Select, en pelea y en pausa: aparece el dialogo y el juego queda congelado (la musica se pausa).
2. NO con teclado y con control: vuelve al juego sin que el juego reciba el boton.
3. Esc de nuevo con el dialogo abierto: cancela.
4. SI: el juego se cierra; al volver a abrir, la memory card conserva lo guardado.
5. START en Mode Select: dialogo. START en titulo, seleccion de personaje, OPTION y pelea: comportamiento normal del juego.
6. START mantenido presionado: no abre y cierra el dialogo en bucle.
7. F10, F7 y la X de la ventana siguen funcionando igual.

---

## Bloque 1C - Cargas rapidas (pedido 6 dic 2026)

Las pantallas NOW LOADING / PLEASE WAIT vienen del lector de CD emulado a
velocidad real (2x). psxrecomp ofrece dos palancas que el port activa desde
su paquete (las genericas del catalogo estan ocultas y deprecadas):

| Opcion | API | Efecto | Riesgo |
|---|---|---|---|
| Carga acelerada (por defecto ON) | `psx_mod_set_load_acceleration(mult, 0)` | Mientras el juego lee del CD corre mas rapido que el tiempo real; el juego no nota diferencia | Bajo: no cambia el tiempo interno del juego |
| Lector de CD rapido (opcional) | `psx_mod_set_disc_speed(div, n)` | El CD entrega datos antes (x2..x8) | Medio: puede destapar bugs de tiempo; subir de a poco |

Lo que NO se elimina con esto: esperas fijas del propio juego (tiempo
minimo de la pantalla VS, fundidos). Quitarlas exige parchear el contador de
cada pantalla (mapa de RAM), queda para despues.

En red: ambas quedan OFF en partidas GekkoNet hasta verificar que no rompen
la sincronizacion (la acelerada adelanta cuadros; los dos lados deben ir igual).

Opciones en el launcher (Mods > Street Fighter EX2 Plus): Carga acelerada
(x2..x32 / sin limite) y Lector de CD rapido (x1..x8).

### Sin pantallas de carga (22 dic 2026, `src/port/sfex_loads.c`)

Opcion "Skip loading screens" (encendida): el juego lee todo con
LoadFile(ruta, destino) en 0x80145A7C, que espera a la tarea del CD
(0x80144F98, estado en 0x801D0E2C). El port copia el archivo a la RAM cuando el
estado es 1 (pedido) y lo deja en 0: un cuadro por archivo. El fundido de la
musica del CD pasa de 22 cuadros a 6, y el aviso del centro (0x801320B0: NOW
LOADING / PLEASE WAIT, los bloques que se mueven y el recuadro que oscurece) no
se ve: queda la ultima imagen, sostenida por el host (`psx_host_hold_image`,
parche psxrecomp 0012) mientras 0x801F4F18 no sea 0. La pantalla PLEASE WAIT ... del arranque
(0x801B9064) dura lo que tarda la busqueda de 116 archivos en el disco
(0x801455D8): el port contesta CdSearchFile (0x801CAB38) al instante. En red y mientras se graba o se ve una repeticion no actua (ahi sigue
Fast loading). Banco: `tools/re/banco/cargas.c` (377 archivos iguales). El
registro anota "carga: N archivos en M cuadros".

### Pruebas bloque 1C
1. Medir con cronometro: titulo -> Mode Select, Mode Select -> pelea, pelea -> siguiente pelea (antes y despues).
2. 10 peleas seguidas en arcade con carga acelerada: sin cuelgues.
3. Lector de CD x2, x4, x8: anotar desde que valor algo falla (si falla).
4. Musica y voces correctas al salir de cada carga.

---

## Bloque 2 - Netplay GekkoNet (puente real)

El adaptador `src/net/sfex_gekko.c` ya esta probado con un juego falso
(dos procesos, ~400 rollbacks, mismo estado). Falta conectarlo al runtime.

| # | Tarea | API de psxrecomp |
|---|---|---|
| 2.1 | Guardar estado diferido: pedir checkpoint y serializar en memoria al llegar al borde seguro | `savestate_request_checkpoint`, `boot_state_save_buffer_raw` |
| 2.2 | Cargar estado en memoria | `savestate_request_load_blob_quiet` |
| 2.3 | Adaptar `sfex_gekko.c`: el Save se completa en el callback del checkpoint (antes del siguiente update de GekkoNet) | - |
| 2.4 | Botones de ambos jugadores: transform de pad por jugador; el control fisico del puerto 1 se toma como entrada local, la salida es el pad de GekkoNet | `psx_mod_set_pad_transform` |
| 2.5 | Borde de cuadro: plugin de vblank llama `sfex_net_frame()`; si hay que esperar al rival, esperar atendiendo la red | `psx_mod_register_vblank_plugin` |
| 2.6 | Durante re-simulacion: no presentar cuadros ni audio | por definir (revisar `psx_netplay_is_resimulating` / host pause) |
| 2.7 | Determinismo: forzar renderer software 1x como fuente del estado en red | `[video]` / opciones del runtime |
| 2.8 | Arranque de prueba por linea de comandos o variables: `--host <puerto>` / `--join <ip:puerto>` | `src/net/sfex_net_cli.c` |
| 2.9 | Medir tamano y costo del guardado por cuadro (objetivo: que el Acer mantenga 60 fps) | log de tiempos |

Requisito: ambos jugadores con 'Everything unlocked' activo (plantel identico).

### Pruebas bloque 2

1. Dos instancias en el mismo PC (puertos distintos): sincronizan y se juega.
2. LAN entre tus dos PCs: P1 = anfitrion, P2 = invitado, botones correctos para cada lado.
3. Delay 0-2 y rollback 4-8: sin desync en 10 peleas (el log avisa si hay desync).
4. Desconectar un lado: el otro avisa a los 12 s y no se cuelga.
5. Rendimiento en el Acer (Iris Xe): 60 fps estables con rollback activo.
6. Cargas entre peleas en modo arcade: siguen sincronizados.

---

## Bloque 3 - Despues de que el netplay funcione en LAN

- Codigos de partida con el worker de Cloudflare de KOF XI (sin VPN)
- Modo arcade estilo Fightcade (ganador sigue contra la CPU, perdedor vuelve con moneda + START)
- Delay ajustable en partida, aviso de inicio y de desconexion
- Espectadores y repeticiones
- Capa de KOF XI: menu F2, ventana 16:9, historial de botones, medidor de cuadros

---

## Bloque 4 - Version arcade (ZN-2) en el mismo ejecutable (mas adelante)

Idea (6 dic 2026): igual que gibletto/mvc2-naomi-dc y cvs2-naomi-dc, un solo
ejecutable que juega la version de consola o la arcade segun los archivos
que tenga el jugador. Si estan los dos, pregunta al primer inicio y recuerda
la eleccion (asi lo hace mvc2: `roms/` para arcade, `disc/` para consola).

**Hardware arcade** (MAME `sfex2p`, driver `sony/zn.cpp`, placa COH-3002C):

| Parte | Detalle | Diferencia con PS1 |
|---|---|---|
| CPU | CXD8661R (R3000A, PS1 mejorada) a 100 MHz | Mas rapida: menos slowdown |
| Programa | `m534002c-59.ic353` (512 KB) + 6 ROMs de 8 MB en bancos | Sin CD: datos en ROM, sin cargas |
| Sonido | Z80 8 MHz + QSound (4 MB de samples) + SPU | Musica y voces QSound del arcade |
| Region | ROM de pais 512 KB (sets sfex2p / pu / pj / pa / ph) | |
| Proteccion | 2 x CAT702 + uPD78081 | Hay que emular la respuesta |
| Video | 640x480 60 Hz | |

**Lo que haria falta:**
1. Recompilar el programa de la ROM arcade con psxrecomp (mismo tipo de CPU).
2. Modulo de hardware ZN-2 en el runtime: ROMs en bancos, CAT702, QSound
   (Z80 + mezclador), entradas arcade (monedas, test/service) y EEPROM/ajustes.
3. Menu TEST del arcade (dificultad, timer, free play) con F2, como en KOF XI
   y mvc2-naomi-dc.
4. Selector al inicio (consola/arcade) y rutas `roms/sfex2p/` y `disc/`.
5. Netplay: misma capa GekkoNet; los dos jugadores deben usar la misma version.

**Referencia:** ArcadeDuck (StillJC, GPL-3) ya emula `sfex2p` como
"working", con la CPU al 148 %. Su codigo GPL-3 no se puede mezclar con
psxrecomp (PolyForm Noncommercial): solo se usa como guia de comportamiento,
igual que MAME.

**Dificultad:** alta. Es como un segundo port: el runtime de psxrecomp no
conoce el hardware ZN-2. Va despues de que la version PSX tenga netplay y la
capa de KOF XI.

---

## Bloque 5 - Imagen moderna (6 dic 2026)

Orden acordado con LetramChi:

1. **Preset "Moderno"** como base en game.toml [video]: 4x, perspective_texturing,
   texture_filtering = stable, mipmap + anisotropico 4, dithering off, FXAA.
   Elegir filtro y dithering definitivos con capturas comparativas.
2. **PGXP de geometria** (geometry_correction) a prueba en escenarios y personajes;
   revisar grietas en mallas. Si funciona, habilita tambien bloom.
3. **Ventana 16:9 con overlay estilo KOF XI**: paneles laterales con info de cada
   jugador, sin tocar la imagen del juego.
   Referencia visual (LetramChi, 6 dic 2026): replay de FightSet en el navegador
   (fightset.com/sfa2u/1793916469233-6221): marcador arriba (nombres, pais,
   avatar, FT5 y juego), y a cada lado del juego un panel por jugador con
   palanca + 6 botones en vivo e historial de entradas (cuadros, direccion y
   boton), como el que ya tiene KOF XI.
   Botones de SF EX2 Plus: 6 (LP MP HP / LK MK HK). L1/L2/R1/R2 son atajos del
   BUTTON CONFIG. que equivalen a varios botones (p. ej. Excel = 2 botones,
   algunos supers = 3). El panel debe mostrar los botones del juego que el
   atajo activa, no "L2": leer la entrada ya traducida por el juego (variable
   de RAM a encontrar) o aplicar la tabla de BUTTON CONFIG. del jugador.

Despues: widescreen real en la pelea, interpolacion de cuadros (solo offline),
texturas HD.

Nota red: todo es visual y local, salvo dithering "fine" (la VRAM depende de la
escala); en netplay la simulacion usa el renderer software 1x.

### Resultado capturas (6 dic 2026)
Elegido B (stable, dithering off). Bilinear deja costuras en el fondo 2D (armado
por piezas); xBR da efecto "oleo" en el fondo pre-renderizado; dithering fine no
se nota a 4x. Pendiente: stable no reconoce a los personajes como 3D (sus
texturas quedan sin filtrar); PGXP CPU propagation no lo cambia.

### Referencias DuckStation (equivalencias)
| DuckStation | psxrecomp |
|---|---|
| Resolucion 4x en 1080p (6x si sobra GPU) | internal_resolution 4x (o display) |
| PGXP Geometry Correction on | geometry_correction (PGXP vertex correction) |
| Perspective Correct Textures / Colours, Culling Correction, Preserve Projection Precision | perspective_texturing, pgxp_color_correction, PGXP precise culling, pgxp_preserve_projection |
| True Color (dithering off) | dithering off |
| Texture/Sprite filtering JINC2 por separado | no hay JINC2; stable separa mundo 3D de sprites |
| AA off o bajo (texto/HUD se ablandan) | antialiasing_mode: evaluar off vs fxaa |
| CRT shader a 1x-2x como look alternativo | post_shader / CRT filter |

### Comparacion de capturas (misma escena)
Guardar con F7 un savestate en plena pelea y cargarlo en cada prueba:

| Captura | Resolucion | Perspectiva | Filtro | Dithering |
|---|---|---|---|---|
| A Nativo | 1x | off | nearest | on |
| B Moderno | 4x | on | stable | off |
| C | 4x | on | bilinear | off |
| D | 4x | on | xbr | off |
| E | 4x | on | stable | fine |

---

## Orden de ejecucion

1. Bloque 0 completo
2. 1A (Esc) -> version de prueba
3. 1B (START en Mode Select) cuando lleguen los savestates 08-11 + 1C (cargas rapidas) -> version de prueba
4. Bloque 2 -> prueba en el mismo PC -> prueba en LAN
5. Bloque 3
6. Bloque 4 (version arcade)

## Lo que necesito de LetramChi

- Savestates 08-11 (para 1B)
- Probar cada version con su lista de pruebas y mandar capturas o el log si algo falla
- Para el bloque 2: los dos PCs en la misma red

### Bloque 5 — Resultado paso 2 (PGXP geometria) — 2026-12-06
- Pruebas F y G: sin grietas, huecos ni efectos desplazados en varios escenarios.
- Preset final = G: geometry_correction + pgxp_color_correction + pgxp_preserve_projection
  (commit fa9012a). Fuera: precise culling (cambia logica, nunca en netplay),
  CPU propagation y depth buffer.
- Rendimiento medido con la tecla F en peleas reales (Excel, superes, KO, combos de 12 hits):
  Game 60 fps 1.00x, Present 59.9-60 fps, 0 hitch, max 17 ms. Sin tirones.
- Textos 2D (HUD, READY, KO): se dejan en nearest, fieles al original.
- Pendiente opcional: medir input lag con camara lenta 240 fps vs DuckStation.
- Log PSX_RUNTIME_PERF_DIAG: ~45 % de margen libre por cuadro (RTX 3070 Ti, panel 165 Hz).
- Audio: buffer por defecto 180 ms = sonido ~170 ms atrasado. Fijado [audio] buffer_ms = 60
  (cola ~50-60 ms, sin underruns en pelea). Probado 40 ms en RTX 3070 Ti: cola ~32-40 ms,
  sin underruns en pelea. Se deja 60 por defecto como margen para PCs mas modestos.

### Bloque 5 — Paso 3: ventana 16:9 con overlay (estilo KOF XI)
- 3a (HECHO y probado 6 dic): ventana nace 16:9 (parche psxrecomp 0001), launcher sin destello
  (parches recomp-ui 0001/0002), paneles opacos tambien en cargas, arte reemplazable (recurso
  "artwork"), botones arcade/consola. Detalle original: feature `wide-overlay` (16:9 por defecto / 4:3 clasica, historial on/off).
  Ensancha la ventana a 16:9 manteniendo la altura (el juego queda 4:3 centrado), arte propio en
  los margenes (assets/overlay/bezel_16x9.png, generado por tools/make_bezel.py) y paneles P1/P2
  con historial: cuadros, direccion numerica, flecha y botones. Capa HUD multicapa
  (sfex_hud_gl.c), panel sin SDL/GL (sfex_panel.c, tests/port/panel_test.c).
  Fuente del historial en 3a: transform de pad (botones fisicos PS1; no funciona en red).
- 3b (pendiente savestates): leer de la RAM los 6 botones del juego ya traducidos (atajos L2...),
  personaje de cada jugador y el inicio de cada pelea para limpiar el historial. Valido en red.

### Bloque 5 — Franja inferior (acordado 6 dic)
- Opcion "Bottom band" del overlay 16:9: Info line (defecto) / Frame meter / Empty.
- (Quitada el 22 dic 2026: ya no hay franja que mover) Picture position: Auto (defecto; Top si la franja tiene contenido, si no Centered) / Top /
  Centered / Bottom (original). Avisos de una linea dentro de la franja (parche psxrecomp 0005).
- Full picture (22 dic 2026, encendida): sin la franja negra. El arcade muestra 240 lineas;
  la consola arma lo mismo, muestra 228 y recorta las 12 de arriba (0x80143360). La GPU del
  port las dibuja (`psx_mod_set_reveal_top_rows`, parche psxrecomp 0013) sin tocar la RAM.
  Las 12 de abajo no se pueden: 228..239 y 468..479 guardan paletas en VRAM. La linea de
  info va sobre la imagen.
- Arcade proportions (22 dic 2026, encendida): la consola muestra 228 de las 240 lineas de un
  cuadro 4:3; estiradas a 4:3 quedaban 5 % mas altas. La imagen va en 80:57
  (`psx_mod_set_picture_aspect`, parche psxrecomp 0014; `sfex_game_width` en los paneles):
  a 1080p, 1515 de ancho y paneles de 202.
- Info line: ultimo combo de P1 (izq) y P2 (der), avisos al centro; en red ping/delay/rollback.
- Frame meter estilo SF6 (opcional). Ambos requieren RAM (fase 3b, savestates A-F).
- Esquinas superiores de los paneles: nombre de personaje (y jugador en red), victorias de la sesion.

## Pendientes anotados

- Repeticiones: controles de reproduccion (pedido de LetramChi, 24 dic 2026; mas adelante). Hoy
  hay teclas sin nada en pantalla: START pausa, derecha avanza un cuadro, arriba / abajo
  velocidad, R1 round siguiente, L1 / L2 tomar el control. Falta una barra visible con
  tiempo, y retroceder / saltar.
- Ordenar la carpeta de trabajo cuando ya no quede nada de psxrecomp (24 dic 2026): sacar
  psxrecomp, recomp-ui y patches; el traductor queda recortado en tools/, con su licencia.
