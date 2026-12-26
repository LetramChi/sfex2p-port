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

1. **Juego en red con GekkoNet** (rollback). Hay una base probada con un juego falso
   ([NETPLAY_GEKKONET.md](NETPLAY_GEKKONET.md)); el rollback del juego ya funciona;
   falta conectar los dos y medir en cada PC.
   - Partida desde un estado en MODE SELECT, con el anfitrion como P1.
   - Conexion por codigo de partida, sin cuenta. Prueba en LAN primero.
   - Modo arcade estilo Fightcade, delay ajustable y aviso de desconexion.
   - Espectadores, despues.
2. **Repeticiones con controles a la vista**: barra de tiempo, retroceder y saltar. Hoy son teclas sin
   nada en pantalla.
3. **Parche del disco**: un ejecutable que deja elegir que mejoras aplicar al .bin original.
4. **Visor de cajas** (hitbox / hurtbox). Falta el mapa de memoria del motor de pelea.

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
