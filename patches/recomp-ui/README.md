# Parches propios sobre recomp-ui

Se aplican como los de psxrecomp (`tools/apply_patches.py`, ver
`patches/psxrecomp/README.md`). Fijado: `ff93c64` (merge #270, 9 dic 2026).
Serie consolidada el 9 dic 2026 desde 13 parches.

## 0001-launcher.patch
- La ventana del launcher se crea oculta y se muestra despues de dos cuadros,
  ya repintada a tamano completo: sin el fondo ni las franjas blancas de
  Windows al arrancar.
- Preset de imagen **Modern** junto a Faithful y Best (pensado para jugar
  competitivo): 4x, smooth scaling, texturas stable, peliculas nearest,
  mipmaps, anisotropico 4, sin dithering, FXAA, PGXP de geometria, color y
  proyeccion. Desde psxrecomp #1120 todos los valores son del paquete
  `psx.runtime.settings`. El tooltip dice "All presets use 4:3".

## 0002-menu-f10.patch
El menu F10 completo (diseno en docs/MENU_F10.md):
- Pestana Replays (sfex2p-port), con el interruptor Save replays arriba: las repeticiones de peleas que lista el
  titulo (`PsxMenuHost.replay_menu`, psxrecomp 0005): Stop replay, Page
  (10 por pagina, 5 paginas) y una fila por pelea; elegir una la reproduce y
  cierra el menu.
- Filas del catalogo del launcher: paginas de Settings y cada mod con su
  interruptor y opciones; aviso de reinicio (etiqueta RESTART, franja "N
  changes wait for Restart game") y "Applies after Restart game".
- Panel lateral (47 % del ancho) con pestanas Game, Picture, Sound,
  Controls, Extra y More; letra Lato rasterizada al tamano de dibujo;
  fila elegida naranja, descripcion en un lugar fijo, botones dibujados.
- Picture preset (Faithful / Best / Modern, mismos valores que el launcher,
  aplica en vivo lo que puede), Hotkeys (atajos con su tecla, via
  `recomp_ui_psx_menu_set_hotkey_label`), Game con Resume arriba, los ajustes
  y al final, bajo una linea (`recomp_runtime_ui_imgui_set_side_separator`),
  Restart / Return to launcher / Quit. Del mod del port, Exit confirmation, Fast loading y
  Fast CD drive van a Game (los dos ultimos como una fila Off / velocidad),
  Practice: record dummy es una fila Off / Play once / Loop en Extra, y
  lo exclusivo del juego va a Extra sin carpetas (overlay 16:9 y Picture
  position planos mientras estan encendidos).
- Controls: Player 1 / 2 con Device, Quick remap, Test controller (panel
  arcade), una fila por boton con la accion del juego
  (`recomp_ui_psx_menu_set_attack_buttons`) y Reset; simbolos ✕ ○ △ □ de
  Noto Sans Symbols 2. Archivos nuevos: `src/consoles/psx/psx_menu_controls.cpp`
  y `src/common/backends/imgui/runtime_ui_side_fonts.h`.
- Navegacion: L1/R1, L2/R2, Q/E o Tab cambian de pestana; ▲ desde la primera
  fila va a las pestanas; la ayuda sigue al ultimo dispositivo (teclado o
  control); la palanca izquierda mueve como la cruz.
