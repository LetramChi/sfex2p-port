# Running the game without its original disc (Linux, no screen)

To test changes to the port when you only have the game's extracted
files, not the image. It includes nothing from the game.

1. `mkdisc.cpp`: builds a `.bin` with those files in their place (list: path, lba,
   size, mode, separated by tabs; the .XA files get one tone per channel: there is no
   music). It compiles against recomp-image-core and libchdr.
2. Generate the C with `psxrecomp_cli.py generate` in a COPY of the repo
   (apply_probe.py changes game.toml) and compile with `-O1`: about 4 minutes.
3. `Xvfb :77 -screen 0 1280x960x24 &` and `play.sh <build> <output> [new]`: title,
   Arcade and a fight with the keyboard (`key.py`, needs python-xlib), with screenshots.
   Always close the previous run: it keeps the keyboard.

Video is done in software: it is good for seeing that things work, not for measuring speed.

## Comparing against psxrecomp

Each part that was replaced has its own comparison: it runs the same thing, at random, through the original code (in the
submodule) and through the port's. `gte/` (3D math), `exacto/` (exact positions, PGXP), `dibujo.c` (drawing on the
CPU), `memoria/`, `dma/`, `sonido/`, `cd_*`. The one for drawing with OpenGL compared inside the game and left with
gpu_render.c; it is in the git history (tools/prueba/video, up to 903d106).

Since 25 Dec 2026 the port has its own headers, and these comparisons mix both: run them at
c234895 (memoria, dma and sonido, at the commit that added them).

## Execution identity

It is fixed in `src/port/sfex_execution.h`. If it changes, states and replays already saved stop opening.
The core has its own separate number, KERNEL_ID in sfex_kernel_dispatch.c.

## Before uploading

Compile and link for Windows too: some code only exists there. From Linux, with MinGW:
`cmake -S . -B wb -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PWD/psxrecomp/cmake/toolchain-mingw-w64.cmake`
and `ninja -C wb`.
