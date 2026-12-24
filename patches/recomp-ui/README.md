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
El menu completo (F1) (diseno en docs/MENU.md):
- Pestana Replays (sfex2p-port), con el interruptor Save replays arriba: las repeticiones de peleas que lista el
  titulo (`PsxMenuHost.replay_menu`, psxrecomp 0005): Stop replay, Page
  (10 por pagina, 5 paginas) y una fila por pelea; elegir una la reproduce y
  cierra el menu.
- Filas del catalogo del launcher: paginas de Settings y cada mod con su
  interruptor y opciones; aviso de reinicio (etiqueta RESTART, franja "N
  changes wait for Restart game") y "Applies after Restart game".
- Panel en el formato comun de los ports (`psx_menu_panel.cpp`, letra en
  `psx_menu_font.h`): no usa el dibujo de la biblioteca ni sus fuentes.
- Picture preset (Faithful / Best / Modern, mismos valores que el launcher,
  aplica en vivo lo que puede), Hotkeys (atajos con su tecla, via
  `recomp_ui_psx_menu_set_hotkey_label`), acciones en la columna izquierda. Del mod del port, Exit confirmation, Fast loading y
  Fast CD drive van a Game (los dos ultimos como una fila Off / velocidad),
  Practice: record dummy es una fila Off / Play once / Loop en Extra, y
  lo exclusivo del juego va a Extra sin carpetas (overlay 16:9 y Picture
  position planos mientras estan encendidos).
- Controls: Player 1 / 2 con Device, Quick remap, Test controller (panel
  arcade), una fila por boton con la accion del juego
  (`recomp_ui_psx_menu_set_attack_buttons`) y Reset. Archivo: `src/consoles/psx/psx_menu_controls.cpp`.
- Internal resolution por los ajustes de video (en vivo y guardada, con Match
  display), no por el paquete de mods que ya no existe. Sin Render thread ni
  Present thread: el dibujo propio no los usa.
- Navegacion en dos columnas, mouse, F1 y PS / Guide. Ver docs/MENU.md.

## 0003-restart-in-place.patch
- RESTART GAME pide seguir en la misma ventana si ningun cambio espera reinicio.
