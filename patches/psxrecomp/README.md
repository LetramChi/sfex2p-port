# Parches propios sobre psxrecomp

psxrecomp solo se usa para traducir el juego a C (build.sh, paso 4); el ejecutable no compila ni incluye
nada suyo. Queda un parche, sobre el traductor. `tools/apply_patches.py` (desde `build.sh`) lo aplica sobre
el submodulo, que sigue apuntando al psxrecomp oficial: `d5cab160` (9 dic 2026, merge #1120).

Los 28 anteriores eran para partes que ya no se usan. Salieron el 25 dic 2026; estan en el historial de git
(hasta c234895). Sin ellos la traduccion es la misma, byte por byte.

## 0001-patched-image.patch
- `patched_image` en prepared_files.py: traducir un modulo como queda despues de que el port lo
  cambia en memoria (docs/NATIVO.md, etapa 5).
