# Parches propios sobre psxrecomp

`build.sh` aplica aqui cada `*.patch` (en orden) sobre el submodulo
`psxrecomp/`, y salta los que ya estan aplicados. Asi el submodulo sigue
apuntando al psxrecomp oficial, sin fork.

Por ahora no hay parches. Pendiente de verificar con el disco:

- **Pantalla negra al volver a Mode Select tras un Reset** (registro SR del
  scheduler de hilos). Se reporto en psxrecomp v0.3.2. Upstream cambio mucho
  esa zona despues (ChangeThread dentro de handlers, bits de modo en RFE,
  noviembre 2026), asi que primero hay que probar si sigue pasando con la
  version fijada (`1a7366d`). Si pasa, se diagnostica con el debug-server y
  el arreglo va como parche aqui y como PR a upstream.
