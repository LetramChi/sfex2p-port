# Parches sobre recomp-ui

- `0001-launcher-show-after-first-frames.patch`: la ventana del launcher se crea
  oculta y se muestra despues de los dos primeros cuadros dibujados. Evita el
  fondo blanco que pinta Windows mientras el launcher arranca.

Se aplican solos al configurar CMake (y en build.sh).
