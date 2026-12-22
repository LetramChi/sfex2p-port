# US (SLUS-01105) vs JP (SLPS-02508)

Comparacion de los discos con `tools/re/dump_disc.py` y de los ejecutables
con `tools/re/exe_diff.py` (17 dic 2026).

## Archivos

- Mismo ejecutable en tamano y direccion (0x80130000, 0xB5000 bytes); el
  codigo difiere en ~340 tramos (texto 1 byte/char en US vs 2 bytes en JP,
  menus, tarjeta de memoria, etc.).
- 254 archivos identicos. Solo en US: `MOG16/EGAME.PAL`, `EGEF_1.D`,
  `EGEF_2.D` y `STR/M04.XA`.
- `MOG16/GEF_*.D` / `EGEF_*.D` son hojas de textos del HUD (READY, KO,
  PERFECT, HERE COMES A NEW CHALLENGER...), 256x256 8 bpp con
  `GAME.PAL` (19 CLUT de 256 colores). No tienen sangre. US carga `GEF_*`
  en la preparacion de la pelea (0x801BA600) y `EGEF_*` desde 0x801B93AC.
- Overlays de personajes (`OVL/PLxx_1.OVL`, `OVL2/PLxx_2.OVL`): mismo
  tamano salvo PL05, PL07, PL08, PL13, PL1E (y OVL3/PL1D, PL1F). El de
  Garuda (PL0B, jefe PL14) solo cambia en direcciones (jal/lui/addiu) y 6
  palabras sueltas: los datos de sus golpes son los mismos.
- Efectos (`SPCT.D`, `FIRE.D`) identicos.
- Finales: los dos discos traen `ENDP/ENDxxP.PAC` por personaje (US mas
  chicos).

## Sangre

No esta en los datos (graficos de efectos y overlay de Garuda iguales): la
quitaron en el codigo.

- Color: el manejador del efecto (US 0x801669BC / JP 0x8016719C) es igual en
  las dos salvo el color: JP escribe rojo 0xA0 / verde 0 y US al reves (US
  0x80166BB8/BC0, 0x801670CC/D0 y 0x801670DC/E0). Sin corregirlo la sangre
  sale verde.
- Dos funciones crean el efecto (objeto de tipo 7). US las dejo vacias:
  - JP 0x801670A8 (dueno, variante, duracion) -> US 0x801669A4. La siguen
    llamando los overlays de Blanka (PL10) y Vulcano Rosso (PL18).
  - JP 0x80167108 (jugador, x, y, z, h) -> US 0x801669B4. En JP la llaman
    la funcion de golpe y el overlay de Hayate (PL1E, 8 llamadas que US
    quito: por eso su overlay cambia de tamano).
- Funcion de golpe (JP 0x8019E618 / US 0x8019DE40, a0 = jugador que recibe,
  a1 = datos del golpe):
  - JP: `if (hit[7] == 3) sangre(...); else if (!(hit[0xC] & 8)) chispa();`
  - US: `if (hit[7] == 3 || !(hit[0xC] & 8)) chispa();`
- Asignador de objetos por tipo: JP 0x8014428C, US 0x801442C0
  (obj+2 = tipo, obj+0xB8 = area de trabajo).

El port (src/port/sfex_blood.c, opcion "Blood (Japanese version)") reemplaza
la chispa cuando la llama la funcion de golpe con un golpe de tipo 3 y el
cuerpo vacio de 0x801669A4, y corrige el color. Hayate sangra con sus golpes
de tipo 3 (visto en el juego). Los golpes propios de Hayate y Shadowgeist
(ver "Overlays de personajes") tambien: el port reemplaza las funciones de
chispa que US agrego en sus overlays.

La sangre gasta numeros al azar del juego (0x801C0D58, semilla 0x801F59F0):
una repeticion grabada con sangre lleva una B en el nombre ("-95sB.psxrpl") y
las que no la llevan se reproducen sin sangre, para que no se desincronicen.

## Voz de Sagat ("Tiger Genocide!")

PLSND/P16S.PAC y la tabla de sonidos son iguales. En el overlay de Sagat
(PL16 y PL1C, archivo +0x3D8C) US pide el sonido 4 y JP el 7: es la unica
instruccion distinta. El port cambia el argumento al entrar a 0x801B6488
(src/port/sfex_jp_voice.c). En los overlays que miden lo mismo en las dos
versiones no hay otro cambio de este tipo.

Nombre: JP escribe "Tiger Genocide" y US "Tiger Cyclone", en ARCADE.OVL
(+0x12DC4, carga en 0x80100000), QUESDAT1/2.PAC (+0x3AFB y +0x3D24, cargan en
0x8005C000 / 0x8009C000) y QUES_DAT.PAC (+0x550, carga en 0x80128000). El
port lo cambia en RAM.

## Auto save (21 dic 2026)

JP: con la opcion del menu de tarjeta (bit 0x20000 de las opciones, 0x801F4A88)
y datos cambiados (0x801EE3B8), al entrar al menu o al titulo carga CARD.OVL y
corre su guardado (0x80120004 con argumento 1). US quito la fila (el bucle llega
a 0xF en vez de 0x10; el texto "AUTO SAVE" sigue en 0x80100A14), el cambio del bit
y los estados 0x10 / 0x11 de MENU.OVL y DEMO.OVL. Conserva la marca de datos
cambiados (0x801EEB10) y el modo automatico de CARD.OVL. La carga al arrancar
(0x801B9544, estados 0x1E / 0x1F) sigue en el ejecutable pero no corre: en JP el
estado 4 (0x801B95F0) pasa al 0x1E y en US (0x801B9534) salta al 5.

El port (src/port/sfex_autosave.c, opcion "Auto save and load" en GAME) no usa esa
pantalla: arma el archivo leyendo la RAM y lo escribe medio segundo despues del
ultimo cambio, en saves/progress.mcs (docs/NATIVO.md, etapa 1).

- Archivo BASLUS-01105SYSTEM, un bloque: cabecera 0x200 (titulo, paleta e icono
  de CARD.OVL), nombre 0x200, datos 0x21A-0x85B (lista en 0x801251D4), XOR de
  0x200-0x85D en 0x85E.
- Carga al arrancar (22 dic 2026): cuando el juego pide PL2/BAS.PAC (una vez,
  con los valores de partida nueva ya puestos) copia el archivo a la RAM. Sin
  pantalla ni preguntas. Probado fuera del juego: la RAM queda igual, byte a
  byte, que con la carga del juego (0x80125558). En red no carga.
- Respaldo: al cargar bien copia el progreso a `progress.mcs.bak` (uno solo,
  como estaba al abrir el juego). Si el archivo aparece danado lo recupera de
  ahi; si tampoco sirve, avisa y no toca nada.
- Al cerrar o reiniciar guarda lo que falte (psx_mod_set_closing_callback).
- Solo escribe si RAM y archivo coincidieron antes en la sesion (la carga del
  arranque o una a mano). Si no se pudo cargar, avisa y no pisa el archivo.
- Al cargar un estado se vuelve a exigir lo mismo.
- Con "Everything unlocked", lo que la opcion fuerza (0x801F4F08, 0x801EEB20 y el
  bit 0 de cada entrada de MANIAC MODE, 0x801F53D0) no se
  guarda: queda lo que tenia el archivo.
- Durante netplay y repeticiones no guarda.
- Probado fuera del juego: el archivo sale igual, byte a byte, al que arma el
  codigo del juego, y la rutina de carga del juego lo lee.

## Escenario que falta en US (19 en JP, 18 en US)

Los datos de los escenarios son identicos en los dos discos (STG2/SxxD.PAC,
STTEX/STxx.PD, OVL3/STxx.OVL): el que falta esta en el disco americano.
Lo quitaron en la seleccion de escenario de OVL3/RECORD.OVL (Director, Camera Edit):

- Carrusel de escenarios (cursor en +0xE11, 4 casillas en +0x942..):
  - JP: 19 (avanza hasta 0x13 y vuelve; al retroceder desde 1 salta a 0x13;
    las casillas vuelven a 0 al llegar a 0x13).
  - US: 18 (0x13 -> 0x12 en esas tres comparaciones: US 0x8010E730,
    0x8010E798, 0x8010E848).
- Al empezar, US traduce el indice con una tabla en 0x80100488 (overlay):
  `00..09, 0B..12, 16` -> el escenario 0x0A no se puede elegir. JP no
  tiene tabla. El escenario va a gs+8 = 0x801E6678.
- La tabla personaje -> escenario del ejecutable (US 0x801CF494 / JP
  0x801CF638) es igual en las dos.

- La miniatura tambien esta: US se salta la 10a (tabla de UV en 0x80100438
  y `if (casilla >= 9) paleta++` en 0x8010EDEC y 0x8010F08C).
- Ademas, al cargar cualquier pelea (0x801BA03C), US hace
  `if (escenario == 0x0A) escenario = 1`; JP no. Por eso Shadowgeist
  (0x13, al que se le asigna el 0x0A) pelea en el 1 en Arcade.

El port (src/port/sfex_jp_stage.c) deja el 0x0A al cargar y repone el
carrusel japones de Director. El boton de azar del carrusel sigue eligiendo
entre los 17 primeros, como en US (JP: 19).

Practice no tiene seleccion de escenario en ninguna de las dos versiones: al
preparar la pelea, ARCADE.OVL pone el 0x18 (fondo negro) si el modo es 5
(US 0x80102644, JP 0x801025E0). El 0x17 y el 0x18 cargan por un camino aparte,
sin las texturas de STTEX (0x801BA4D4).

El port agrega la opcion "Practice stage" (src/port/sfex_practice_stage.c).
En Practice el juego carga QUES.OVL en 0x80118000, donde va el codigo animado
del escenario (9 de los 19 lo tienen; tabla en 0x801D9468), y al dibujar se
salta el decorado (0x801377D0) y ese codigo (0x80140CF8). El port pone el
codigo en 0x800C8000, en un bloque de la memoria de efectos (abajo), con las
direcciones corridas 0x50000 y llama a las dos partes. Probado fuera del juego
con un interprete de MIPS: 3000 cuadros de los 9 dan las mismas escrituras en
los dos lugares (GTE sin calcular), y usan como maximo 0x4E6C bytes.

Visto en el juego (21 dic 2026): sangre roja, la de Shadowgeist, Tiger
Genocide, el 0x0A en Arcade y los 19 escenarios de Camera Edit.

## Overlays de personajes de distinto tamano (21 dic 2026)

En los demas personajes las unicas diferencias son direcciones y relleno
(mas el sonido de Sagat). Los de distinto tamano (direcciones de P1, base
0x8002C000; P2 = +0x40000):

- **PL1E Hayate**: JP llama 8 veces a la sangre (0x80167108), de a dos, en 4
  puntos de sus golpes propios. US puso en cada punto una sola chispa: funcion
  agregada 0x80031CA0 (jugador, parte del cuerpo; objeto 0x1B), llamada desde
  0x80030F24, 0x80030F90, 0x800312CC y 0x800317E4. JP toma la posicion de
  +0x260 + 0xD8*parte (partes 1, 3, 1, 1).
- **PL07 / PL13 Shadowgeist**: en un golpe propio (US 0x80033178) JP crea el
  objeto 0x6E con duracion y parte sacadas de los datos del golpe; US una
  chispa a medio camino entre los jugadores (funcion agregada 0x800338E8). El
  0x6E es un chorro de sangre propio (0x8003A1C0): misma textura que la
  sangre comun, rojo 0xA0. Sigue en US y en rojo: al quitar la llamada no
  cambiaron el color.
- **PL05 Sharon**: el agarre. JP recuerda la animacion del rival y la repone
  unos cuadros despues, al empezar el golpe; US la repone de inmediato y
  trata aparte un caso (accion 0x1C, animacion 0x333). Parece una correccion
  de US, no censura.
- **PL08 Cracker Jack**: el contador que se dibuja abajo en su lado. JP dibuja
  un cartel de 14-16 x 12 a la derecha del numero; US deja preparado el
  poligono pero no lo dibuja. Seria la unidad en japones (sin confirmar).

## Meteor Combo de Shadowgeist: clones del arcade (21 dic 2026)

Comparado con 4 estados de zn-fighters (sfex2p, RAM en el archivo desde
0x27450) tomados durante el super. Overlay de P1 en 0x41000; jugadores en
0x2B5100 y + 0x1804. La estructura del jugador es la de PS1 con 4 bytes menos
desde +0x1D8 aprox.

- Rutina: arcade 0x80047100, PS1 0x80031FA8 (P2 + 0x40000). Mismos pasos (+5),
  fases (+7), cuentas y cuadros del super (PS1 +0x1654).
- Al pasar al paso 2 el arcade crea dos objetos de tipo 0x25 (0x802C4230 + lado
  * 0x41B0, + 0x20D8): cabecera de 0xD8 y una copia entera del jugador. Llevan
  la misma posicion, animacion y cuadro; solo cambia el giro (+0x4A, +0x52).
- Fase 2 (cuenta 75 -> 0): mientras quedan 0x1A o mas, acumulado += 0x1143C y
  el giro cambia en acumulado >> 16, uno hacia cada lado: 1351 al final (de
  0x1000 por vuelta). Coincide con los estados (55 a los 10 cuadros). Despues
  giran con el original.
- En el cuadro 0x163 pasan al estado 5 y desaparecen.
- Su manejador (0x8004B794): pose, dibujo y nada mas. No golpean.
- Al empezar la fase 3 salen 6 rayos (objeto 0x60; duraciones 0x82 y 0x6E por
  personaje); PS1 crea los 2 del original (0x80031F38).

Memoria de efectos de PS1: 0x800AC000-0x800D0000. Lista de bloques (raiz
0x801E4D38; anterior, siguiente, usado, bytes); vaciar 0x801446EC, pedir
0x801449C0, soltar 0x801449F0. **No esta libre**: tambien se cargan archivos ahi
y en un savestate parece sin uso. La primera version de los clones escribia
directo en esa zona y el juego se colgaba al crear los rayos (EPC 0x800378F4).
Lo que el port ponga va en bloques de la lista (src/port/sfex_heap.h).

- Los clones ocupan 0x12110 y sus rayos 0x7C40; el super pide 0x4E50 mas. Si no
  alcanza se pierden los rayos de los clones o los clones, nunca lo del juego.
  En una pelea normal alcanza; en Practice con los escenarios 3, 8, 12 y 16 los
  clones salen sin sus rayos.
- El bloque no se suelta mientras quede un rayo de un clon (lee su copia).
- Las manos cambian de malla durante el super (0x80140B34): se reserva la mayor.
- Banco de prueba: tools/re/banco (meteor.py). Corre el super entero con el
  codigo del port; la version que se colgaba falla en el mismo punto.

PS1: pose 0x80133548 (jugador, +0x88, +0x204, +0x20C) y dibujo 0x80133E80
(jugador, lado; si el lado es igual al buffer del cuadro calcula la luz). Cada
malla trae sus poligonos armados: {lista, bytes de un juego, juego 0, juego 1}.
El port (src/port/sfex_clones.c) copia estructura y mallas y llama a esas
funciones. Probado fuera del juego con un savestate y un interprete de MIPS con
GTE: los clones se dibujan bien y solo se escribe en sus copias.
