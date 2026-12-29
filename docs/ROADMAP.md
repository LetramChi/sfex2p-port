# Hoja de ruta

Al 25 dic 2026. El detalle de lo hecho esta en [NATIVO.md](NATIVO.md); el plan anterior
(PLAN_TRABAJO.md) quedo en el historial de git.

## Hecho

- El juego corre sin psxrecomp: nucleo propio en vez de BIOS, memoria, tiempos, calculo 3D, dibujo
  (OpenGL y por CPU), sonido, disco, controles, guardados y menu. psxrecomp solo traduce el disco a C
  al compilar.
- Primer inicio que pide el disco (.cue, .bin o .chd) y copia los archivos. Paquete portable.
- Imagen completa y con las proporciones del arcade; ventana 16:9 con paneles o 4:3.
- Menu F1 con el formato comun de los ports; controles con Quick remap y Test controller.
- Entrenamiento: medidor de cuadros, golpes y dano, grabar al rival, escenario de Practice.
- Repeticiones con TAKE OVER, estados guardados, progreso automatico.
- Contenido de la version japonesa y del arcade: sangre, voz de Sagat, escenario y clones de Shadowgeist.

## Lo que sigue

1. **Juego en red con GekkoNet** (rollback). Ya se juega por internet con un codigo, desde MODE SELECT y con el
   anfitrion como P1 ([NETPLAY_GEKKONET.md](NETPLAY_GEKKONET.md)). Falta:
   - Probarlo entre dos casas de verdad, y los routers estrictos (UPnP, NAT-PMP o un relevo).
   - Modo arcade estilo Fightcade, delay ajustable y aviso de desconexion.
   - Espectadores, despues.
2. **Repeticiones con controles a la vista**: barra de tiempo, retroceder y saltar. Hoy son teclas sin
   nada en pantalla. **Rebobinar** es viable (medido el 29 dic): el rollback ya guarda la partida en 0,5 ms y vuelve
   en 0,5 ms, y entre dos puntos separados por 4 cuadros cambian 63 paginas de 4 KB. Con un punto cada 4 cuadros
   son unos 4 MB por segundo de pelea (30 s = 120 MB; guardando solo lo que cambia de cada pagina, unos 40 MB).
   - Primero en las repeticiones: volver tambien la posicion de la cinta (`s_at` y `s_next_sum` en
     `sfex_record.c`), y despues TAKE OVER desde ese punto.
   - Despues en Practice: volver la posicion de la grabacion del rival (`sfex_training.c`).
   - En Arcade y Versus sin red: si se esta grabando la pelea, la cinta se corta en ese cuadro. En red no.
   - Las dos pantallas no se guardan: al volver hay que jugar un cuadro para ver la imagen. El sonido se calla.
3. **Parche del disco**: un ejecutable que deja elegir que mejoras aplicar al .bin original.
4. **Visor de cajas** (hitbox / hurtbox). Falta el mapa de memoria del motor de pelea. Lo mismo falta para dos cosas
   del medidor de KOF XI United: la linea blanca (cuadros en que no te pueden pegar) y la marca de proyectil.

## Mas adelante

- **Decompilacion byte a byte** del ejecutable y sus 87 modulos, en un repo aparte. Con eso se compila sin
  el traductor de psxrecomp. Primero una prueba: encontrar el compilador y hacer calzar unas 10 funciones.
- **Version arcade (ZN-2)** en el mismo ejecutable, eligiendo consola o arcade. Es casi un segundo port:
  ROMs en bancos, proteccion CAT702, sonido QSound y entradas de arcade. El proyecto zn-fighters ya cubre
  esa placa.

## Descartado

- Pantalla ancha en la pelea (camara 3D ensanchada).
- Avance de cuadro en Practice.
- Jefes seleccionables (Bison II, Cycloid), por ahora.
