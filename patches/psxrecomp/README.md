# Parches propios sobre psxrecomp

`tools/apply_patches.py` (desde `build.sh` y al configurar CMake) aplica aqui
cada `*.patch`, en orden, sobre el submodulo `psxrecomp/`. El submodulo sigue
apuntando al psxrecomp oficial, sin fork.

**Mantenimiento.** Un parche se puede editar o reemplazar aunque ya este
subido: el script guarda un sello con el commit fijado y el hash de la serie,
y si cambia alguno restaura el submodulo y aplica todo de nuevo. Para
actualizar psxrecomp: mover el submodulo, rebasar los tres temas (ver
docs/MANTENIMIENTO.md) y regenerar los `.patch`.

Fijado: `d5cab160` (9 dic 2026, merge #1120). Serie consolidada el 9 dic 2026
desde 16 parches incrementales; el resultado sobre el commit anterior era
identico.

## 0001-presentation-osd.patch
Presentacion para el overlay 16:9 y los avisos del host:
- `psx_mod_set_window_aspect(num, den)`: la ventana nace con ese aspecto
  (16:9) manteniendo la altura; el juego conserva su 4:3 con pillarbox.
- La capa HUD del titulo (paneles del overlay, dialogo de salida) se dibuja
  antes que los avisos del host, que quedan encima.
- `psx_mod_set_present_shift_y(rows)`: sube la imagen `rows` filas sin
  cambiar la escala (SF EX2 Plus dibuja en 12..227; con 6 queda centrada,
  opcion "Vertical position"). `glViewport` usa origen abajo: al recortar se
  sube la base.
- `psx_mod_set_osd_in_game(1)`: los OSD se anclan a la imagen del juego.
- `psx_mod_set_osd_in_band(1)`: los avisos de una linea van centrados en la
  franja negra inferior (achicados si no caben); la linea de estado (FPS, red)
  va aparte abajo a la izquierda, bajo la tarjeta de P1, y se achica para
  caber aunque cambie de largo. Solo el renderer GL.
- Con la lectura de FPS, reiniciar la sesion de presentacion ya no repite el
  titulo decorado ("[Game 60 fps] ... [Game 60 fps] ...").

## 0002-player-settings.patch
- Las filas del menu F10 que vienen de las paginas de Settings del launcher
  (`psx.runtime.settings`) se guardan en settings.toml con
  `player_settings_set`, como el launcher, en vez de ir al catalogo de mods.
- Ajuste "Save log (sfex_port.log)" (`[runtime] port_log`, activo por
  defecto) en General; el port lo lee en src/port/sfex_log.c.

## 0003-rollback-tools.patch
Herramientas para el rollback (netplay GekkoNet). Sin las variables de
entorno el runtime no cambia.
- `g_psx_netbench` (psx_rewind.h): ganchos de configure, inicio y fin de
  cuadro y poll en el borde de snapshot (src/port/sfex_netbench.c,
  `SFEX_NET_BENCH=1`).
- Selfcheck (`PSX_RB_SELFCHECK=1`): el veredicto agrega
  `resim_ms_por_cuadro` y `neto_sin_digests` (#1/#2/#3).
- `PSX_SC_TRACE_WIN=N`: traza de `psx_check_interrupts` y entregas de IRQ en
  el RECORD en vivo y en la re-simulacion #1; escribe la primera diferencia y
  `sc_trace_wN_live.txt` / `sc_trace_wN_r1.txt`.
- El selfcheck elige su snapshot con el mismo criterio que el rollback
  (`psx_irq_resume_context_snapshot_safe_at`, mismo orden de candidatos); la
  linea `snap` muestra `gate`, `rechazados` y el contexto del punto.
  `PSX_SC_SNAP_GATE=0` vuelve al criterio anterior.

## 0004-windows-relaunch.patch
- Windows: al relanzarse (Restart game, cambios que piden reinicio) el
  proceso viejo termina con `TerminateProcess` despues de crear el nuevo.
  Con `_exit` la limpieza de DLL de ExitProcess (driver de video, audio) podia
  quedarse esperando y dejaba la ventana vieja junto a la nueva.

## 0005-fight-replays.patch
Repeticiones de peleas con dos jugadores, sobre el grabador de psxrecomp
(replay_session / replay_file, que solo guardaba P1):
- `replay_session_set_two_players(1)`: en cada cuadro tambien se guarda la
  palabra que recibe P2 (`replay_session_note_p2`, desde main.cpp justo antes
  de observar P1) en una entrada nueva, saltable, `REPLAY_TAG_P2_INPUT`
  (tramos de palabras iguales); un P2 conectado o apretando ya no corta la
  grabacion (`replay_input_scope.c`). Un lector antiguo la ignora.
- Al reproducir un archivo con esa entrada P2 recibe su palabra
  (`replay_session_p2`, `apply_replay_p1_to_sio`).
- `replay_session_set_takeover(0)`: el control en vivo no corta la
  reproduccion (el visor la termina el mismo).
- `replay_session_amend_boundary`: con la entrada de baja latencia el host
  vuelve a leer los controles justo antes de que corra el juego; el cuadro
  recien grabado se corrige con esa lectura (la que el juego usa). Sin esto la
  repeticion guardaba la lectura temprana y se desincronizaba.
- Menu: `PsxReplayMenu` (lista, reproducir, detener) registrado por el titulo
  con `psx_menu_set_replay_menu` y expuesto al proveedor del menu como
  `PsxMenuHost.replay_menu` (recomp-ui 0002: pestana Replays).
- `psx_menu_request_open`: el titulo pide que el menu se abra en el proximo
  servicio del host (`host_pause_service`), donde el jugador lo dejo. Al
  terminar una repeticion se vuelve asi a la lista.


## 0006-controller-owns-seat.patch
Un jugador asignado a un control deja de recibir el teclado
(`pad_sources_for`, `main.cpp`). Upstream deja las teclas de cada jugador
siempre activas, y como todos los jugadores parten con el mismo mapa de
teclado, con P1 en un control y P2 en teclado cada tecla movia a los dos.
El teclado sigue activo para un jugador de teclado que adopto un control, y
vuelve si se desconecta el control del jugador.

## 0007-replay-viewer.patch
Lo que el visor de repeticiones necesita del host (`host_overlay.h`):
- `psx_host_pause_step`: con el host en pausa deja correr exactamente un
  cuadro del juego y vuelve a pausar. `host_pause_loop` sale sin soltar la
  pausa y no vuelve a entrar en ese mismo vblank (contador
  `s_host_vblank_serial`), asi el paso es de un cuadro con o sin la entrada
  de baja latencia.
- `psx_host_set_speed_percent`: velocidad del titulo. Sobre 100 usa el camino
  del avance rapido manual (sin su aviso); bajo 100 `host_slow_hold` retiene
  cada cuadro el tiempo extra atendiendo la ventana y vuelve a anclar el
  ritmo. Mientras no sea 100 se descarta el audio del host. En red no aplica.

## 0008-replay-disc-content.patch
Las repeticiones identifican el disco por su contenido
(`REPLAY_DISC_DIGEST_CONTENT`, con `disc_content_sha256`: la pista de datos
del .cue o todos los sectores decodificados del .chd). Un .chd y el .cue/.bin
del que salio comparten repeticiones, y renombrar archivos o editar el .cue
ya no importa. Las repeticiones anteriores (tipo CUE/FILE) se siguen
comprobando contra el digest antiguo del disco en uso.

## 0009-replay-seat-takeover.patch
TAKE OVER de un lado (`replay_session_take_seat`): durante una reproduccion
el control P1 en vivo toma P1 o P2 y el otro lado sigue la grabacion (neutro
cuando se acaba). El control cuenta recien despues de soltarlo (el boton que
lo pidio no llega al juego). Se dejan de comprobar los digests y la
reproduccion ya no termina en el END grabado: sigue hasta
`replay_session_shutdown`, que la cierra con `REPLAY_RESULT_TAKEN_OVER`.

## 0010-osd-level.patch
`host_osd_set_level`: que avisos muestra `host_osd_push`. Todos, solo los
importantes (texto con failed, could not, out of sync, error, cannot...) o
ninguno. La barra de volumen y la linea de estado no cambian. El port lo
maneja con la opcion Notifications (menu F10 > Game).

## 0011-startup-splash.patch
Al abrir la ventana se presenta enseguida un cuadro con el bezel (y la capa
HUD del titulo: el aviso "Loading..." del port), en vez de quedar en negro
hasta el primer cuadro del juego. `gl_renderer_present_blank` (pantalla
apagada: arranque, cargas) tambien dibuja el bezel alrededor de la imagen
negra, igual que alrededor de los cuadros del juego. Como en el port de
KOF XI PS2 (09-loading-notice).

Tambien en este parche:
- `psx_mod_set_bezel_pixels(rgba, w, h)`: el bezel desde pixeles que dibuja el
  titulo (sin archivo). La activacion de los plugins corre antes de abrir la
  ventana y antes de configurar la carpeta saves, asi que el arte de fabrica
  del port no podia escribirse a un PNG a tiempo: la ventana quedaba negra.
- Tamano de la ventana: si el titulo pidio un aspecto
  (`psx_mod_set_window_aspect`), el alto es al menos 3/4 del de la pantalla
  (multiplo de 8, minimo 480), como en KOF XI PS2; tope 95% del ancho y el alto
  util. Un tamano mayor elegido en el launcher se respeta. Antes: el ancho del
  launcher (3x = 960, 4:3) ensanchado a 16:9, 1280x720 en una pantalla de 1440.

## 0012-hold-image.patch
- `psx_host_hold_image(vblanks)` (host_overlay.h): deja en la ventana la imagen
  que ya esta, sin presentar cuadros nuevos. La usa `src/port/sfex_loads.c`
  mientras el juego carga sobre una imagen congelada.

## 0013-reveal-top-rows.patch
- `psx_mod_set_reveal_top_rows`: la GPU dibuja, limpia y copia tambien las lineas
  de arriba que el juego recorta (12 en este). Opcion Full picture.

## 0014-picture-aspect.patch
- `psx_mod_set_picture_aspect`: una imagen 4:3 se muestra en otra proporcion
  (OpenGL). Opcion Arcade proportions.

## 0015-closing-callback.patch
- `psx_mod_set_closing_callback`: aviso al terminar la sesion (salir, reiniciar,
  volver al launcher) antes de escribir las tarjetas. Lo usa el auto guardado.

## 0016-reveal-backgrounds.patch
- Con `psx_mod_set_reveal_top_rows`: las pantallas 2D (menus) cuyo fondo empieza
  justo en el recorte (sprite de 216 de alto en la linea 12) lo extienden hasta
  arriba: una textura que se repite sigue hacia arriba y una imagen se estira a
  toda la altura. Tambien sube el borde de las franjas de titulo (cuadros sin
  textura de 256 o mas de ancho). Banco: `tools/re/banco/gpu`.

## 0017-whole-page-rects.patch
- `psx_mod_set_whole_page_rects`: un cuadro 2D que llega al borde de su pagina
  de texturas (coordenada 255) y mide un pixel mas que la textura se dibuja 1:1.
  Quita la linea negra del marco de la pantalla VS.
  Si va espejado (255 -> 0) se corre el otro extremo: correr el 255 dejaba una
  linea vertical en el destello del final del round (22 dic 2026).

## 0018-hidden-settings.patch
- `[runtime] hidden_settings` en game.toml: ajustes que no salen en Settings ni
  en el menu y cuyo valor guardado se ignora. "Resample input before present"
  pasa a llamarse "Low latency input". Bezel y servidor de depuracion ocultos.

## 0019-built-in-features.patch
- `built_in = true` en un [[feature]]: sin interruptor (vale default_enabled y se
  ignora lo guardado o pedido); solo se lista si le queda una opcion que no lo
  sea. En un [[option]]: no se ofrece y vale su default.

## 0020-save-files.patch
- `memcard_set_folder`: el juego registra de donde sale y adonde va la tarjeta 1
  (en memoria); la 2 queda sin insertar y el launcher no muestra el panel de
  tarjetas. En red la copia del invitado sigue siendo un .mcd en saves/netplay.
  Lo usa src/port/sfex_saves.cpp.
- Un sector escrito por el juego espera a que termine (`memcard_flush_sector`,
  `memcard_service`), y una racha de sectores cuenta como carga para Fast
  loading. Solo cambia el ritmo en la ventana, no los cuadros del juego.

## 0021-disc-folder.patch

La firma del disco se toma de disc.map en vez de releer todo data/ en cada apertura.
- `disc_folder.h`: un disco de una pista guardado como carpeta de archivos
  (`disc.map`). `PS1::ISOReader` abre ese indice igual que un .cue o .chd.
- `set_disc_folder_provider`: el juego dice que disco usar, antes del launcher
  (si falta la imagen) y al partir. Lo usa src/port/sfex_data.cpp.

## 0022-mounted-disc-reader.patch
- `iso_mounted_read_raw`: lee un sector del disco montado sin pasar por el lector
  simulado (src/port/sfex_cd.c). En iso_reader_c.cpp porque cdrom.c y spu.c son
  parte de la identidad de ejecucion.

## 0023-rewind-built-out.patch
- Con `-DPSX_REWIND=OFF`, ni una configuracion guardada ni F8 ni el boton del
  control activan el rebobinado. En main.cpp porque psx_rewind.c es parte de la
  identidad de ejecucion.

## 0024-title-start.patch
- `set_first_run_provider` (disc_path.h): el juego trae su propio arranque. Sin
  `--launcher` se entra directo, y antes de buscar el disco se le pregunta al
  proveedor (src/port/sfex_setup.cpp), con la comprobacion del disco y donde
  recordarlo. Si contesta vacio, el jugador salio.

## 0025-own-kernel.patch
- `PSXRECOMP_NO_BIOS`: no se compila ni se copia ninguna BIOS. El juego registra su
  nucleo como si fuera una, con image_size 0 (src/port/sfex_kernel_dispatch.c), y
  con eso no se busca archivo, el launcher no muestra la fila BIOS y las
  repeticiones llevan el numero del nucleo. Los savestates van en saves/states/.

## 0027-restart-in-place.patch
- Restart game sin relanzar (src/port/sfex_restart.c) y `psx_starts_from_file()`.

## 0028-replay-verdict.patch
- Una repeticion con la misma memoria y el mismo ciclo al final esta en sincronia aunque la
  cache simulada haya diferido (paso entre dos versiones del port).

Desde el paso 3 (sfex_state.c, sfex_record.c) no se compilan los fuentes de estados y
repeticiones que tocan 0015 y siguientes: esos trozos se iran con la limpieza final.

## 0029-patched-image.patch
- `patched_image` en prepared_files.py: traducir un modulo como queda despues de que el port lo
  cambia en memoria (docs/NATIVO.md, etapa 5).
