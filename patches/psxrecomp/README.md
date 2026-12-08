# Parches propios sobre psxrecomp

`build.sh` aplica aqui cada `*.patch` (en orden) sobre el submodulo
`psxrecomp/`, y salta los que ya estan aplicados. Asi el submodulo sigue
apuntando al psxrecomp oficial, sin fork.

Por ahora no hay parches.

- **Pantalla negra al volver a Mode Select tras un Reset** (registro SR del
  scheduler de hilos), reportado en psxrecomp v0.3.2: **no ocurre** con la
  version fijada (`1a7366d`). Probado el 5 dic 2026 en Windows: Reset desde
  la pausa -> NOW LOADING -> MODE SELECT sin problemas. No hace falta parche.

## 0001-mod-window-aspect.patch
Agrega `psx_mod_set_window_aspect(num, den)`: el mod pide que la ventana del
juego se cree con ese aspecto (16:9) manteniendo la altura, mientras el juego
conserva su 4:3 con pillarbox. Asi la ventana nace 16:9, sin pasar por 4:3.

## 0002-hud-under-osd.patch
La capa HUD del titulo (paneles del overlay 16:9 y dialogo de salida) se dibuja
antes que los avisos del host (mensajes OSD arriba a la izquierda, barra de
volumen, tira de rewind, menu de savestates). Asi los paneles opacos de los
margenes no tapan esos mensajes.

## 0003-present-shift-and-osd-anchor.patch
- `psx_mod_set_present_shift_y(rows)`: corre la imagen del juego hacia arriba
  `rows` filas (camino 15-bit), dejando la misma cantidad de filas negras abajo,
  sin cambiar la escala. SF EX2 Plus dibuja en las filas 12..227: con 6 queda
  centrada (opcion "Picture position" del port).
- `psx_mod_set_osd_in_game(1)`: los mensajes OSD del host se anclan a la
  esquina de la imagen del juego en vez de la esquina de la ventana (con el
  overlay 16:9 no quedan sobre el panel P1).

## 0004-present-shift-anchor-top.patch
Corrige 0003: `glViewport` usa origen abajo, asi que al achicar la imagen hay
que subir su base (`ly += cut`). Sin esto la imagen quedaba en su lugar y se
veia una franja de fondo extra arriba.

## 0005-osd-in-bottom-band.patch
`psx_mod_set_osd_in_band(1)`: los avisos OSD de una linea se dibujan dentro de
la franja negra inferior que deja `psx_mod_set_present_shift_y`, escalados
para caber (con varias lineas siguen en la esquina superior del juego).

## 0006-osd-band-centered.patch
Los avisos de una linea en la franja inferior van centrados (y achicados si no
caben en el ancho del juego): los lados de la franja son para la linea de
informacion de P1 y P2.

## 0007-osd-status-bottom-left.patch
Con `psx_mod_set_osd_in_band(1)` la linea de estado (FPS; en red, la conexion)
sale de la imagen de avisos y se dibuja aparte abajo a la izquierda, fuera del
juego, en el espacio bajo la tarjeta del panel P1 (alto de la ventana / 14).
Sin espacio al costado (layout 4:3) va al centro de la franja cuando no hay un
aviso. Los avisos breves siguen centrados en la franja. La imagen de estado
viaja con las demas en el hilo de render (5 imagenes en vez de 4). Solo el
renderer GL la dibuja.

## 0008-osd-status-fit.patch
La linea de estado se achica para caber al costado aunque cambie de largo
("Game 122 FPS 2.03x" en avance rapido); antes un caracter de mas la mandaba
grande al centro de la franja. Solo va a la franja si quedaria de menos de
7 px de alto, y ahi con el mismo tamano que los avisos.

## 0009-menu-player-settings.patch
Las filas del menu F10 que vienen de las paginas de Settings del launcher
(paquete `psx.runtime.settings`: General, Display, PGXP) se guardan en
settings.toml con el mismo codigo del launcher (`player_settings_set`), en
vez de mandarse al catalogo de mods. Se aplican al iniciar el juego otra vez.

## 0010-fps-title-no-repeat.patch
Con la lectura de FPS activa, al reiniciar la sesion de presentacion (carga
de savestate o vuelta al juego) se olvidaba el titulo base sin devolverlo a la
ventana: el siguiente segundo tomaba el titulo ya decorado y quedaba
"[Game 60 fps] [Present ...] [Game 60 fps] [Present ...]". Ahora se restaura
el titulo base antes de olvidarlo.

## 0011-setting-port-log.patch
Ajuste "Save log (sfex_port.log)" en la pagina General del launcher y del menu
F10 (`[runtime] port_log` en settings.toml, activo por defecto). El port lo lee
de settings.toml al escribir su primer mensaje (src/port/sfex_log.c).

## 0012-netbench-hooks.patch
Ganchos para la prueba de factibilidad del rollback (netplay GekkoNet):
`g_psx_netbench` (psx_rewind.h) con configure / inicio y fin de cuadro / poll
en el borde de snapshot, con el PC de reanudacion ya resuelto y si es seguro
capturar ahi. NULL salvo que el port lo instale (src/port/sfex_netbench.c,
con SFEX_NET_BENCH=1); sin eso el runtime no cambia.

## 0013-selfcheck-resim-time.patch
El selfcheck de rollback de psxrecomp (PSX_RB_SELFCHECK=1) agrega a su
veredicto `resim_ms_por_cuadro=#1/#2/#3`: lo que tarda cada re-simulacion, por
cuadro. Va aparte de 0012 porque un parche ya aplicado no se puede cambiar: el
CMake solo detecta parches nuevos al final de la serie.

## 0014-selfcheck-resim-net.patch
Agrega `neto_sin_digests=#1/#2/#3` al veredicto del selfcheck: el tiempo por
cuadro de cada re-simulacion menos lo que gasta el propio selfcheck en los
digests (CRC de RAM, VRAM, SPU, etc. en cada cuadro), que un rollback real no
hace.

## 0015-selfcheck-irq-trace.patch
Diagnostico del desvio vivo vs re-simulacion del selfcheck. Con
`PSX_SC_TRACE_WIN=N` (y `PSX_RB_SELFCHECK=1`) graba, para la ventana N, cada
entrada a `psx_check_interrupts` y cada entrega de IRQ (ciclo, PC de
reanudacion, PC dirty, I_STAT, I_MASK, SR, hash de registros, si estaba
interpretando) durante el RECORD en vivo y durante la re-simulacion #1. Al
cargar para la #2 compara ambas: escribe en stderr `sc_trace ... idx=` con la
primera diferencia y su contexto, y deja `sc_trace_wN_live.txt` y
`sc_trace_wN_r1.txt` (unas 3000 entradas a cada lado del punto). Sin la
variable no graba nada.

## 0016-selfcheck-snap-gate.patch
La traza de 0015 mostro que el desvio de la ventana 10 no era del rollback:
el selfcheck tomaba su snapshot en un borde donde el codigo interpretado de RAM
(0x8006e9xx) estaba por llamar a una funcion nativa (0x801a4ef4), con el PC de
reanudacion publicado todavia en la funcion de afuera (0x8013035c). Al
recargar, la re-simulacion partia en 0x8013035c con los registros de adentro.
El rollback y el rewind ya rechazan esos puntos con
`psx_irq_resume_context_snapshot_safe_at()`; ahora el selfcheck usa el mismo
criterio y el mismo orden de candidatos. La linea `snap` agrega `gate`,
`rechazados` (bordes inseguros que el criterio anterior habria tomado) y el
contexto del punto (`old`, `old_safe`, `site`, `cu`, `dd`, `dpc`).
`PSX_SC_SNAP_GATE=0` vuelve al criterio anterior.
