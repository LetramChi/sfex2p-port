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
   - Probarlo entre dos casas de verdad.
   - Traer lo nuevo de KOF XI United 0.4.0 (revisado el 29 dic, `docs/netplay.md` de kofxi-dev), en este orden:
     1. Routers estrictos: **hecho** el 29 dic (`router.c` y los 200 puertos de `room.c`), con servidor de codigos propio.
     2. Sala con READY de los dos y vuelta a ella con el mismo codigo: **hecho** el 30 dic.
     3. Grabar las peleas en red. Alla son unos KB; aca cada archivo lleva el estado inicial, y hay que anotar los
        botones de cada cuadro de nuevo cuando se rehace.
     4. Mirar una pelea (`hall.c`, por el servidor de codigos) y chat. Pide lo anterior.
     5. Marcador FT3 / FT5 / FT10: **hecho** el 31 dic (en VERSUS).
   - **NETPLAY en MODE SELECT**, en el lugar de DIRECTOR (idea de LetramChi, 30 dic; falta que decida). El menu escribe sus
     lineas con la letra del juego: " DIRECTOR " son 10 letras en MENU.OVL + 0x1D8A4, y al lado esta la tabla de lo que
     abre cada una. Hay que decidir por donde se entra a Director, y que hace esa linea dentro de una partida en red.
   - El permiso del router dura 2 horas y no se renueva (`LONG` en router.c): pendiente, LetramChi lo dejo para despues.
   - Al traer cambio de delay en plena partida: `SetDelay` de GekkoNet pierde botones al subir; el arreglo esta en la
     copia de kofxi-dev (`src/input.cpp`). Hoy el delay es fijo y no afecta.
2. **Repeticiones con controles a la vista**: barra de tiempo y saltar a un punto. Hoy son teclas y un aviso con el
   tiempo. Ya rebobinan (29 dic, [MENU.md](MENU.md)), asi que saltar es pedir el cuadro (`sfex_rewind_to`).
   **Rebobinar en vivo**, sin red, es lo que sigue:
   - En Practice: guardar tambien la posicion de la grabacion del rival (`sfex_training.c`).
   - En Arcade y Versus: si se esta grabando la pelea, la cinta se corta en ese cuadro.
   - Aca no hay cinta de donde sacar los botones: hay que anotarlos mientras se juega.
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
