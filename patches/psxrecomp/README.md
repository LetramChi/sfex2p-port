# Parches propios sobre psxrecomp

`build.sh` aplica aqui cada `*.patch` (en orden) sobre el submodulo
`psxrecomp/`, y salta los que ya estan aplicados. Asi el submodulo sigue
apuntando al psxrecomp oficial, sin fork.

Por ahora no hay parches.

- **Pantalla negra al volver a Mode Select tras un Reset** (registro SR del
  scheduler de hilos), reportado en psxrecomp v0.3.2: **no ocurre** con la
  version fijada (`1a7366d`). Probado el 5 dic 2026 en Windows: Reset desde
  la pausa -> NOW LOADING -> MODE SELECT sin problemas. No hace falta parche.

## 0001-mod-window-aspect.patch
Agrega `psx_mod_set_window_aspect(num, den)`: el mod pide que la ventana del
juego se cree con ese aspecto (16:9) manteniendo la altura, mientras el juego
conserva su 4:3 con pillarbox. Asi la ventana nace 16:9, sin pasar por 4:3.

## 0002-hud-under-osd.patch
La capa HUD del titulo (paneles del overlay 16:9 y dialogo de salida) se dibuja
antes que los avisos del host (mensajes OSD arriba a la izquierda, barra de
volumen, tira de rewind, menu de savestates). Asi los paneles opacos de los
margenes no tapan esos mensajes.
