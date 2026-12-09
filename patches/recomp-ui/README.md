# Parches sobre recomp-ui

- `0001-launcher-show-after-first-frames.patch`: la ventana del launcher se crea
  oculta y se muestra despues de los dos primeros cuadros dibujados. Evita el
  fondo blanco que pinta Windows mientras el launcher arranca.

Se aplican solos al configurar CMake (y en build.sh).
- `0002-launcher-repaint-after-show.patch`: al mostrar la ventana (que Windows
  maximiza recien en ese momento) lee las medidas nuevas y pinta un cuadro del
  color de fondo a tamano completo, sin franjas blancas.
- `0003-launcher-modern-preset.patch`: agrega el preset de imagen **Modern**
  (junto a Faithful y Best) con los valores elegidos para el port: 4x, filtro
  stable, mipmaps, anisotropico 4, sin dithering, FXAA, PGXP de geometria,
  color y proyeccion. Pensado para jugar competitivo.
- `0004-launcher-preset-tooltip.patch`: el tooltip dice "All presets use 4:3" (antes "Both").

## 0005-menu-launcher-settings-and-mods.patch
El menu F10 (proveedor de recomp-ui) agrega, desde el mismo catalogo que usa
el launcher (`GameInfo.mods`): las paginas de Settings (General, Display,
PGXP, con sus grupos como carpetas) y cada mod con su interruptor y sus
opciones (carpeta "Mods/<grupo>/<mod>"). Los cambios van por
`PsxMenuHost.mod_set` (se guardan como en el launcher; las opciones de mods
con plugin en vivo se aplican al momento). Las filas existentes se ordenan en
las secciones del launcher; CRT y PGXP simples se reemplazan por las
completas. El port registra este proveedor (src/port/sfex_port.c) para que
aparezca tambien en juegos de un disco.

## 0006-menu-order-mods-font.patch
Menu F10: secciones en orden System, Display, Audio, Input, PGXP, Mods,
General; un mod con opciones es una sola carpeta (primero "Enabled", luego
sus opciones) y uno sin opciones es solo su interruptor; fuente Lato del
launcher (assets/fonts) en vez de la de pixeles de ImGui; la descripcion se
muestra solo en la fila elegida.

## 0007-menu-readability.patch
Menu F10 mas legible: letra a un tamano absoluto (15 px cada 720 lineas, sin
escalar dos veces), descripcion mas chica y con el alto correcto (antes se
salia de la fila), ayuda inferior mas chica y corta en una linea, "< valor >"
en la fila elegida, ruta de carpetas ("Mods  >  ..."), el nombre del juego
como titulo y "Paused" a la derecha. Las descripciones de Settings dicen
"Applies when the game restarts." en vez del texto tecnico.

## 0008-menu-second-pass.patch
Menu F10, segunda pasada:
- Las filas de accion (Resume, Restart game, Quit...) ya no dicen "OPEN"; una
  accion puede mostrar un texto que le da el proveedor.
- **Aviso de reinicio**: un ajuste que espera reiniciar el juego (paginas de
  Settings, interruptores de mods y opciones que su plugin no aplica en vivo)
  queda marcado "(restart)" despues del nombre mientras su valor sea distinto
  al del inicio, y el titulo cuenta "N changes wait for Restart game".
- **Picture preset** (primera fila de Display): Faithful / Best / Modern, los
  mismos valores del launcher (parche 0003). Guarda cada opcion como el
  launcher y aplica al momento lo que se puede (resolucion interna,
  antialiasing, dithering y los filtros de imagen); "Custom" cuando no
  coincide ninguno.
- **System > Hotkeys**: los atajos del runtime con la tecla configurada
  (config.ini [KeyMap]); el port le pasa `host_keymap_label` con
  `recomp_ui_psx_menu_set_hotkey_label`. Se cambian en el launcher.
- El texto de estado del pie admite 160 caracteres (antes 48, cortaba los
  mensajes largos).

## 0009-menu-side-panel.patch
Menu F10 rediseñado como **panel lateral** (diseño A, ver docs/MENU_F10.md):
- Panel a la derecha (47 % del ancho, mínimo 600 px cada 720 líneas) y el
  juego visible a la izquierda, oscurecido solo un 30 %: los cambios de imagen
  se ven al momento.
- Un solo foco: las secciones son pestañas arriba y se cambian con **L1 / R1**
  (teclado: Q / E, Re Pág / Av Pág o Tab). ○ / Esc vuelve de una carpeta y, en
  la raíz de una sección, cierra el menú.
- Secciones con nombres para el jugador: **Game** (System y Disc), **Picture**
  (Display, con PGXP como carpeta), **Sound**, **Controls**, **EX2 Plus** (las
  opciones del mod del port, sin la carpeta Mods) y **More** (General, Hotkeys
  y los demás mods).
- Letra Lato regular y negrita rasterizada al tamaño en que se dibuja (21 px las
  filas, 19 los valores, 17 la descripción, 16 las pestañas, 15 la ayuda, cada
  720 líneas) y otra vez si cambia el alto de la ventana.
- Fila elegida con fondo naranja y el valor como "‹ valor ›"; la descripción va
  en un lugar fijo abajo (la lista ya no salta) y los mensajes de estado salen
  ahí mismo.
- **Reinicio**: un ajuste cambiado que espera reiniciar lleva una etiqueta
  ámbar RESTART junto al nombre; si hay alguno, una franja ámbar dice "N
  changes wait for Restart game (Game tab)"; los ajustes que se aplican al
  reiniciar muestran "Applies after Restart game" sobre su descripción.
- Ayuda con los botones dibujados (✕, ○, ◀▶, F10).
Otro host (el launcher) sigue con el diseño de dos columnas: el panel se
activa solo cuando el proveedor registra sus fuentes.

## 0010-menu-side-panel-tweaks.patch
Ajustes tras probar el panel en el juego:
- El panel es casi opaco (97 %): antes se veia el juego a traves del texto.
- Game parte con Resume game, Restart game, Return to launcher, Quit game y
  despues Pause in menu (antes Restart game quedaba al final).

## 0011-menu-flat-picture-position.patch
EX2 Plus: "Vertical position" queda directo en la pestaña, sin la carpeta
Picture position ni su interruptor Enabled (apagarlo era lo mismo que elegir
Bottom y pedía reiniciar). Si la funcion estaba apagada se muestra como antes,
para poder volver a encenderla.

## 0012-menu-controls.patch
Pestana **Controls** del menu F10 (diseno del lienzo, docs/MENU_F10.md):
- Controls > Player 1 / Player 2 con Device (teclado, cada control conectado o
  ninguno, por PsxMenuHost.launcher_settings_apply, que tambien guarda
  settings.toml), Quick remap, Test controller, una fila por boton y Reset to
  default.
- Las filas de golpes muestran la accion del juego: el port entrega su BUTTON
  CONFIG con `recomp_ui_psx_menu_set_attack_buttons` (sin ella, la
  distribucion de fabrica).
- Remapeo: ✕ en la fila y el boton nuevo (5 s sin nada = queda el anterior);
  un boton ya usado se intercambia. Teclado en keybinds.ini
  (consoles/psx/psx_binds), controles en input.ini [mapping.<guid>]
  (psx_pad_binds); el runtime recarga con PsxMenuHost.reload_bindings.
- Quick remap y Test controller dibujan un panel arcade (palanca, LP MP HP / LK
  MK HK, L1, L2, SELECT, START) dentro del panel lateral con un gancho nuevo
  del renderer (`recomp_runtime_ui_imgui_set_side_custom`).
- Simbolos ✕ ○ △ □ de Noto Sans Symbols 2 (ya incluida) mezclados en la letra.
- Archivo nuevo: src/consoles/psx/psx_menu_controls.cpp (en recomp_ui.cmake).

## 0013-menu-nav-keyboard-tabs.patch
Navegacion del menu F10:
- La ayuda de abajo (y las teclas junto a las pestanas) sigue al ultimo
  dispositivo usado: Enter / Esc / Q E con teclado, ✕ ○ L1 R1 con control.
- ▲ desde la primera fila pone el cursor en las pestanas (contorno blanco):
  ◀ ▶ cambian de seccion, ▼ o ✕ vuelven a la lista, ○ / Esc cierra.
- L2 / R2 tambien cambian de seccion y la palanca izquierda mueve como la cruz.
