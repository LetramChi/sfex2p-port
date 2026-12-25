# Correr el juego sin su disco original (Linux, sin pantalla)

Para probar cambios del port cuando solo se tienen los archivos del juego
extraidos, no la imagen. No incluye nada del juego.

1. `mkdisc.cpp`: arma un `.bin` con esos archivos en su lugar (lista: ruta, lba,
   tamano, modo, separados por tabulador; los .XA van con un tono por canal: no hay
   musica). Se compila contra recomp-image-core y libchdr.
2. Generar el C con `psxrecomp_cli.py generate` en una COPIA del repo
   (apply_probe.py cambia game.toml) y compilar con `-O1`: unos 4 minutos.
3. `Xvfb :77 -screen 0 1280x960x24 &` y `play.sh <build> <salida> [nuevo]`: titulo,
   Arcade y pelea con el teclado (`key.py`, necesita python-xlib), con capturas.
   Cerrar siempre la corrida anterior: se queda con el teclado.

El video es por software: sirve para ver que funciona, no para medir velocidad.

## Comparar contra psxrecomp

Cada parte que se reemplazo tiene su comparador: corre lo mismo, al azar, por el codigo original (en el
submodulo) y por el del port. `gte/` (calculo 3D), `exacto/` (posiciones exactas, PGXP), `dibujo.c` (dibujo por
CPU), `memoria/`, `dma/`, `sonido/`, `cd_*`. El del dibujo con OpenGL comparaba dentro del juego y salio con
gpu_render.c; esta en la historia de git (tools/prueba/video, hasta 903d106). Los de memoria, dma y sonido
pueden pedir funciones que ya salieron: correrlos en el commit que los agrego.

## Identidad de ejecucion

Antes de subir, comparar `Street_Fighter_EX2_Plus.execution.json` con el del build
anterior: `identity` debe ser igual. Si cambia, los savestates y repeticiones ya
guardados dejan de abrir (paso a proposito el 23 dic 2026, al sacar la BIOS). El
nucleo propio no entra: tiene su numero, KERNEL_ID en sfex_kernel_dispatch.c. Entran en ella, entre otros, spu.c, cdrom.c y
psx_rewind.c de psxrecomp.

## Antes de subir

Compilar y enlazar tambien para Windows: hay codigo que solo existe ahi. Desde Linux, con MinGW:
`cmake -S . -B wb -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PWD/psxrecomp/cmake/toolchain-mingw-w64.cmake`
y `ninja -C wb`.
