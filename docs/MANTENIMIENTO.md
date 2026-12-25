# Mantenimiento de los submodulos y sus parches

El port usa psxrecomp oficial como submodulo (recomp-ui salio el 24 dic 2026; lo que se
usaba de el esta en src/menu/). Lo propio va en
`patches/<submodulo>/*.patch`, un parche por tema:

| Submodulo | Parche | Tema |
|---|---|---|
| psxrecomp | 0001-presentation-osd | ventana 16:9, imagen desplazada, avisos en la franja |
| psxrecomp | 0002-player-settings | filas de Settings del menu F1, ajuste port_log |
| psxrecomp | 0003-rollback-tools | ganchos netbench y selfcheck del rollback |
| psxrecomp | 0004-windows-relaunch | Restart game sin dejar la ventana vieja (Windows) |
| psxrecomp | 0005 a 0025 | uno por uno en patches/psxrecomp/README.md |

## Como se aplican

`tools/apply_patches.py` lo corre `build.sh` (paso 1-2) y CMake al
configurar. Guarda un sello con el commit fijado del submodulo y el hash de la
serie. Si coinciden, no toca nada. Si cambio cualquiera de los dos, vuelve los
archivos del submodulo a su commit, borra solo los archivos que crean los
parches y aplica la serie entera. Si un parche no calza, deja el submodulo
limpio y se detiene con error.

Por eso un parche ya subido **se puede editar**: el siguiente build lo nota.
Un arreglo pequeno va dentro del parche de su tema; un tema nuevo, como
parche nuevo al final.

## Editar un parche

1. Con el submodulo ya parchado (despues de un build), cambiar los archivos
   en `psxrecomp/`.
2. Regenerar el parche de ese tema con `tools/rebase_patches.sh`:
   ```
   tools/rebase_patches.sh start psxrecomp fijado
   # editar en .rebase/psxrecomp, luego: git commit --amend o git rebase -i
   tools/rebase_patches.sh export psxrecomp
   ```
   `start` deja un commit por parche en `.rebase/<submodulo>`.
3. `python tools/apply_patches.py`, compilar, probar y commitear.

## Actualizar psxrecomp

```
tools/rebase_patches.sh start psxrecomp            # rebasa sobre origin/master
# si hay conflictos: resolver en .rebase/psxrecomp, git add, git rebase --continue
tools/rebase_patches.sh export psxrecomp           # escribe los .patch y mueve el submodulo
python tools/apply_patches.py
```

Despues compilar (`build.ps1`: el paso de generar vuelve a traducir el juego
con el recompilador nuevo) y probar: arranque, menu F1, overlay 16:9, una
pelea. Commitear el submodulo y `patches/` juntos.

Cosas que revisar en cada actualizacion:
- `aot/overlays.json`: formato y pasos en `psxrecomp/docs/AOT_SHARDING.md`.
- `src/port/sfex_kernel_dispatch.c` es copia del despachador que genera
  psxrecomp: compararlo con el que genere la version nueva.
- Claves de `game.toml` que upstream haya retirado
  (`recompiler/src/config_loader.cpp`).
- Ids de ajustes del launcher que use el preset Modern
  (`recompiler/src/player_settings.h`): el launcher y el menu los nombran.
  En #1120 los paquetes `image-filtering`, `internal-resolution` y
  `crt-filter` pasaron a `psx.runtime.settings`.
- APIs `psx_mod_*` que usa `src/port/`.
- La lista de fuentes de `CMakeLists.txt` (`SFEX_PSXRECOMP`, `SFEX_CORES`): si un archivo cambio de
  nombre o pide otro nuevo.

## Actualizacion del 9 dic 2026

- psxrecomp `4714e2a` -> `d5cab160` (11 merges, hasta #1120). Los tres
  parches entraron sin conflictos.
- recomp-ui `41db92d` -> `ff93c64` (hasta #270). El preset Modern se paso a
  los ids nuevos de `psx.runtime.settings` en el launcher y en el menu F1.
- Upstream ya no compila sin el C generado del juego (se retiro el "setup
  host"): siempre se compila con `build.ps1` / `build.sh` y el disco.
