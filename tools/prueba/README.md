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
