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
