# Parches propios sobre psxrecomp

`build.sh` aplica aqui cada `*.patch` (en orden) sobre el submodulo
`psxrecomp/`, y salta los que ya estan aplicados. Asi el submodulo sigue
apuntando al psxrecomp oficial, sin fork.

Por ahora no hay parches.

- **Pantalla negra al volver a Mode Select tras un Reset** (registro SR del
  scheduler de hilos), reportado en psxrecomp v0.3.2: **no ocurre** con la
  version fijada (`1a7366d`). Probado el 5 dic 2026 en Windows: Reset desde
  la pausa -> NOW LOADING -> MODE SELECT sin problemas. No hace falta parche.
