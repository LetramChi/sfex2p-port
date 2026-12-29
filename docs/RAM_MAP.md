# Mapa de RAM (SLUS-01105) - en construccion

Encontrado comparando savestates con `tools/re/ramdiff.py`. Los savestates
no se suben al repo.

## Savestates de referencia (5 dic 2026)

| Slot | Pantalla |
|---|---|
| 00 | Titulo (PRESS START) |
| 01 | MODE SELECT, cursor en ARCADE |
| 02 | MODE SELECT, cursor en VERSUS |
| 03 | Pelea |
| 04 | Pausa en pelea (menu) |
| 05 | Pausa en pelea (RESET NO/YES) |
| 06 | MODE SELECT tras volver de una pelea, cursor en ARCADE |
| 08 | OPTION MENU |
| 09 | PLAYER SELECT |
| 10 | Submenu PRACTICE (Training / Trial) |
| 11 | Logo CAPCOM tras salir de MODE SELECT con START |
| 07 | Logo CAPCOM |

Savestates 08-11 (6 dic 2026): 08 OPTION MENU, 09 PLAYER SELECT,
10 submenu PRACTICE (Training/Trial, dentro de Mode Select), 11 logo CAPCOM
tras salir con START.

## Confirmado

| Direccion | Tam | Significado | Valores |
|---|---|---|---|
| 0x801DDEBD | u8 | Modulo/escena actual | 16 titulo y seleccion de personaje, 4 menus (MODE SELECT, OPTION, submenu PRACTICE), 10 pelea y pausa, 8 logo CAPCOM |
| 0x800D0553 | u8 | Submenu dentro del modulo de menus (solo valido si escena = 4) | 0 grilla principal de MODE SELECT, 2 OPTION / submenu PRACTICE |

**Regla "estoy en MODE SELECT":** `0x801DDEBD == 4 && 0x800D0553 == 0`.
Se cumple en los slots 01, 02 y 06 (incluye llegar desde una pelea) y falla en
los otros 9. Se verificara en vivo con un indicador de depuracion.

## Progreso y desbloqueos (6 dic 2026)

| Direccion | Tam | Significado |
|---|---|---|
| 0x801F4ED0..0x801F4EFF | 2 bytes x 24 personajes | Combo sets completados (Expert Mode); 0 = nada, FFFF = completo. Con todo en FF se habilitan Hayate (grilla extendida) y MANIAC MODE |
| 0x801F4F08..0x801F4F0B | bits | Desbloqueos (personajes/modos). Partida nueva: 7E F7 E3 03; tras la secuencia de Select en MODE SELECT: FF FF E3 43 (igual que con todo desbloqueado) |

Memory card con todo desbloqueado (SLUS-01105, bloque `BASLUS-01105SYSTEM`):
en el bloque de datos, offset 0x270 = `0F 0F` + 48 bytes `FF` (24 personajes x
2 = todos los combo sets completos). El codigo CodeBreaker "Unlock Everything"
(0x801F4F0E..) no corresponde a estas variables en esta version.
`tools/gme_to_mcd.py` convierte una tarjeta .gme a la .mcd cruda del port.

**Unlock all (verificado con la tarjeta completa, 6 dic 2026):** escribir FF en
0x801F4ED0..0x801F4EFF, FF FF E3 43 en 0x801F4F08..0x801F4F0B y 01 01 01 01 en
0x801EEB20..0x801EEB23 (modos extra: MANIAC MODE en EB20, SAMPLE DATA en EB23;
EB21/EB22 probablemente los juegos bonus extra). Con la tarjeta completa ademas
0x801EEB2B = 2 (sin identificar, no se escribe).

"PRESS L2 BUTTON TO SECRET SELECT." existe en el modulo de menus, pero con todo
desbloqueado L2 no hace nada especial en PLAYER SELECT: texto sin uso o de
otro modo; no se sigue investigando por ahora.

### MANIAC MODE y datos de la memory card

El bloque de la tarjeta se lee a un buffer temporal en 0x8012752C (offset 0 del
bloque) y el juego copia cada campo a su lugar:

| Tarjeta (bloque) | RAM de trabajo | Contenido |
|---|---|---|
| 0x272..0x2A1 | 0x801F4ED0..0x801F4EFF | combo sets (Expert) |
| 0x2A2 | 0x801F53D0 | 01 con MANIAC completo |
| 0x2A4..0x2D3 | 0x801F53D2..0x801F5401 | 24 entradas de 2 bytes; bit 0 del primer byte = MANIAC completado con ese personaje (el resto parece ofuscado) |
| 0x2D4..0x333 | 0x801E6010..0x801E606F | 24 tiempos de MANIAC (u32, cuadros); FFFFFFFF = sin record |
| 0x34C.. | 0x801F5298.. | tablas de ranking (iniciales + puntaje) |

El port marca MANIAC completo con 0x801F53D0 y los bits 0; los tiempos (records)
no se inventan. Verificado: con todo completo el juego muestra sus textos en
amarillo (PRESS START BUTTON, nombres en MANIAC MODE) en vez de blanco.

### Paletas del texto de menus

- `0x801F5400`: tabla de 16 CLUT (u16) que arma el juego al iniciar
  (0x80145E98): paleta i = 0x78D0 + i (VRAM x = 256 + 16*i, y = 483).
  0 blanco (texto normal), 1 amarillo/naranja, 4 y 5 azul.
- La funcion de texto principal es `0x801464D8` (a0 x, a1 y, a2 cadena,
  a3 paleta; bit 0x80 = semitransparente). Variantes: 0x8011A97C,
  0x801466C0, 0x80146820.
- La ultima entrada de MANIAC por personaje (0x801F5400) cae encima de la
  entrada 0 de la tabla: con esa entrada completada el bit 0 deja la
  paleta normal en 0x78D1 (amarillo). Asi se ponen dorados los menus.
- BUTTON CONFIG (overlay, 0x801B8B3C) dibuja cada fila con
  `a3 = (cursor == fila)` (cursor por jugador en 0x801EB0CC), o sea la fila
  elegida usa la paleta 1: en dorado es igual al resto. El port cambia la
  entrada 1 (`0x801F5402`) a 0x78D4 (azul) mientras la entrada 0 sea 0x78D1.

## Descartados

- `0x801E4818` (u32): 15 en todos los menus, no distingue MODE SELECT.
- `0x801EEB1A` (u16): contador de inactividad (0x1518 = 5400 cuadros = 90 s,
  baja mientras estas en el menu), no es estado.
- `0x801FB160` / `0x801FC8B0`: puntero 0x800D02E0 solo en MODE SELECT, pero
  esta en una pila de hilo (direccion de retorno): fragil.
- `0x801DDDF1`: no es el cursor (9 en OPTION, 63 en pelea).

## Otros

- `0x801E4D58`: nombre del ultimo archivo leido del CD (TITLE.PAC,
  SELECT2.PAC, PL18_2.OVL, CAPDEMO.PAC). Util para depurar; no sirve como
  estado porque queda el ultimo cargado.

## Entradas y personajes (savestates A-F de Training, 6 dic)
| Direccion | Contenido |
|---|---|
| 0x801EEB38 | Buffer del control P1 (BIOS): `00 41` + botones PS1 activos en bajo (16 bits) |
| 0x801F5270 | Entrada P1 del juego, botones PS1 activos en alto con bytes invertidos (cuadrado=0x0080, R2=0x0002, L2=0x0001, derecha=0x2000); se repite en +8, +0x10, +0x18 |
| 0x801E589C | Personaje P1 en pelea (fuera de pelea queda basura 0x3f/0xff) |
| 0x801E589E | Personaje P2 en pelea |
| struct jugador + 2 (0x801E7FD2 / 0x801E984E) | Copia del personaje (tambien 0x801EEB1D para P2); el port la usa si la principal no da un nombre conocido (tras el bonus del arcade la CPU dejo de mostrarse) |

El juego guarda los botones fisicos (sin traducir): los atajos (L1/L2) se
interpretan mas tarde con la configuracion de botones. Pendiente: ubicar esa
configuracion en RAM.

IDs de personaje = indice/2 de la tabla de nombres del juego (0x80100468):
0 Kairi, 1 Hokuto, 2 Nanase, 3 Doctrine Dark, 4 Pullum, 5 Sharon, 6 Skullomania,
7 Shadow, 8 Cracker Jack, 9 Guile, 10 Dhalsim, 11 Garuda, 12 Ryu, 13 Ken,
14 Chun-Li, 15 Zangief, 16 Blanka, 17 Vega, 18-20 ?, 21 M.Bison, 22 Sagat,
23 Darun, 24 Vulcano Rosso, 25 Area, 26-29 ?, 30 Hayate.

## Configuracion de botones (savestates G-J en BUTTON CONFIG, 6 dic)
0x801F54A0 = P1, 0x801F54AA = P2 (10 bytes cada uno), orden:
LP MP HP LK MK HK PUNCHx3 KICKx3 EXCEL GUARD-BREAK. Valor = boton PS1 con bytes
invertidos (cuadrado 0x80, triangulo 0x10, R1 0x08, X 0x40, circulo 0x20,
R2 0x02, L1 0x04, L2 0x01).

Que acciones tienen boton esta aparte: u16 en 0x801E5DB8 (P1) y 0x801E5DBA (P2),
bit n = accion n (0-5 LP..HK, 6 PUNCHx3, 7 KICKx3, 8 EXCEL, 9 GUARD BREAK). Una
accion en "--" deja su codigo viejo en la tabla, asi que la tabla sola no
distingue PUNCHx3 en L1 de EXCEL en L1 (ambos 04). Savestates del 9 dic, todos
con la misma tabla 04 01 04 01 salvo el ultimo:

| Estado | Atajos | Asignados |
|---|---|---|
| DEFAULT | 04 01 04 01 | 03F (los 4 atajos en "--") |
| PUNCHx3 L1, KICKx3 L2 | 04 01 04 01 | 0FF |
| EXCEL L1, GUARD BREAK L2 | 04 01 04 01 | 33F |
| PUNCHx3 L1, EXCEL L2 | 04 04 01 04 | 17F |

El historial traduce un boton fisico a la accion asignada que tiene su codigo
(si la mascara no esta cargada, usa la tabla sola). Los atajos se muestran
como P3, K3, EX y GB.

## Practice: contador HIT / DAMAGE / TOTAL / SCORE

Savestates V1..V4, C1, C2 (Practice, Ryu vs Ken). En Practice la vida se
recupera sola, asi que estas no sirven para ubicar la vida.

| Direccion | Tipo | Contenido |
|---|---|---|
| 0x800AC011 | u8 | HIT del ultimo combo |
| 0x800AC013 | u8 | DAMAGE (ultimo golpe) |
| 0x800AC016 | u16 | TOTAL (dano del combo) |
| 0x800AC018 | u32 | SCORE |
| 0x800AC020 | u8 | golpes contados (sube aunque el combo se corte) |
| 0x801F5451 | u8 | HIT maximo |
| 0x801E66E9 | u8 | DAMAGE maximo |
| 0x801F5460 | u32 | SCORE maximo |

## Estado de cada jugador (E1..E3 + V/C, Practice)

Estructura grande por jugador: P1 `0x801E7FD0`, P2 `0x801E984C` (separacion
0x187C; el juego la indexa asi en 0x801055FC). Los offsets de abajo son desde
`base + 0x1798` (P1 `0x801E9768`, P2 `0x801EAFE4`):

| Offset | Tipo | Contenido |
|---|---|---|
| +0x0C | u16 | contador que avanza cada cuadro (no se reinicia en las capturas) |
| +0x12 | u8 | accion: 00 parado, 01 agachado, 12 H.PUNCH (Ryu), 13 golpe del combo C2, 16 bloqueando (E5, Darun), 1C recibiendo golpe |
| +0x13 | u8 | postura: 00 de pie, 01 agachado, 03 en el aire (P2 en el combo C2) |
| +0x14 | u8 | **vida** (200 = llena; C2: 200 - 64 = 136; 0xFF tras el KO y antes de iniciar el round) |
| +0x17 | u8 | cuadro dentro de la animacion actual |
| +0x20 | u8 | **golpes recibidos** en el combo en curso (contador del juego: C2 = 9, W5 = 6, V4 = 1); vuelve a 0 al recuperarse y sigue subiendo despues del KO |

V4 es un intercambio: los dos quedan con accion 1C.

Copia para la barra de vida (W1..W5, Versus): `0x801F43A0` vida P1,
`0x801F43A1` vida P2, `0x801F43A2` / `0x801F43A3` parte roja que baja con
retraso. Falta: contador de hits fuera de Practice (se puede calcular con la
vida y la accion 1C), bloqueo y rounds ganados.

## Posicion de los jugadores (registros cuadro a cuadro, 9 dic 2026)

| Direccion | Tipo | Contenido |
|---|---|---|
| estructura + 0x10 | s32 | posicion horizontal (16.16); la parte entera es el s16 en + 0x12 |
| 0x801E7FE2 / 0x801E985E | s16 | x de P1 / P2 (estructura + 0x12). Copias en + 0xDC, + 0x164 y + 0x184 |

- Al cambiar el round (0x801E6679) los dos aparecen en x = -352 / +352
  (distancia 704) en los 16 rounds medidos.
- Nadie se mueve antes de ~104 cuadros desde ese cambio, aunque se mantenga
  una direccion (intro "Round 1... Fight"): de 104 a 111 cuadros con la
  direccion ya presionada.
- No aparecen paredes fijas: en un mismo registro x va de -22856 a 18616
  dentro de la pelea. Falta confirmar en el juego si los escenarios tienen
  esquina; hasta entonces el reinicio en esquinas no esta hecho.
- El Practice del juego ya reinicia la posicion con SELECT ("SELECT BUTTON :
  POSITION RESET"). El port tuvo un reinicio propio (commit 63db8b7) y se
  quito por duplicado. Ojo: fuera de Practice el juego no usa SELECT, pero en
  Practice si; mantener SELECT para abrir el menu (opcion Hold SELECT) tambien reinicia la
  posicion ahi.

## Round y tiempo (W1..W5, R1, R2)

| Direccion | Tipo | Contenido |
|---|---|---|
| 0x801E6679 | u8 | round actual (1, 2, ...) |
| 0x801E667C | u8 | tiempo (99..0) |
| 0x801E667D | u8 | fraccion del segundo |
| 0x801E667E | u8 | rounds ganados P1 |
| 0x801E667F | u8 | rounds ganados P2 |
| 0x801F43AC / AD | u8 | copia de los rounds ganados para el marcador |

## Linea de informacion (franja inferior)

`src/port/sfex_combo.c` usa el contador de golpes del juego (+0x20) y la vida
(+0x14) de quien recibe: golpes = contador; dano = vida antes del primer golpe
menos la vida actual (0xFF cuenta como 0). El dano en bloqueo no mueve el
contador, y los agarres tampoco: si la vida baja con el contador en 0 y quien
recibe no esta bloqueando (accion +0x12 distinta de 0x16, en ese cuadro y el
anterior) se muestra como 1 golpe con ese dano; un combo que empiece dentro de
60 cuadros suma el dano del agarre. Se limpia al cambiar el round (0x801E6679). Funciona en cualquier
modo y es igual en ambos lados en red.

## Estado del arcade: continue y GAME OVER
Registro del 8 dic (gana 2, pierde con Shadow y no continua):

| Direccion | Uso |
|---|---|
| 0x801E6670 | modulo: 1 pelea (y presentacion de cada pelea), 3 continue, 6 ranking / iniciales |
| 0x801E6671 | paso dentro del modulo. En pelea: 1 presentacion, 3 round, 4 en juego, 5-8 fin de round. En el continue: 0-2 entrada, 3 cuenta, 4 la cuenta se acabo (GAME OVER), 5 siguiente pantalla |
| 0x801E6673 | sub-paso (cuenta 0..n dentro de cada paso) |
| 0x801E667A | digito de la cuenta del continue (10 -> 0) |
| 0x801E667B | cuadros de cada digito (120 -> 0; 255 al terminar) |

Partida completa del 8 dic (le gana a Shadow, pierde dos veces con Kairi y
continua, llega a Bison II): al continuar, las banderas de reto de P1
(0x801E6694) vuelven a 0xC0, se pierden "Shadow vencido" (0x08) y "Kairi
programado" (0x02), y la etapa vuelve al rival normal; sin el arreglo de Bison II
del port, M.Bison no daria paso a Bison II. Contra Bison II se pelea un solo
round (0-1 y modulo 2, final). Al empezar cada pelea el round cambia un cuadro
antes de que la vida pase de la pelea anterior (53/255) a 200/200.

El port da la partida por terminada (sin nombres, victorias, franja ni
medidor) con modulo 3 y paso >= 4 con el digito en 0, o con modulo 6. El
continue, el GAME OVER y el ranking comparten la escena 2.

En la demostracion (attract mode) el ranking viene al terminar la pelea sin
que cambie la escena y con los personajes aun validos en RAM (registro de
estado de dos demos, 8 dic). En la demo el modulo 0x801E6670 vale 0 (1 en el
arcade jugado), el paso queda en 4 y el tiempo en 99 todo el rato. Al terminar
la pelea la vida de ambos (+0x14 del bloque de estado) pasa a 0 por unos 6 s;
despues, ya en el ranking, vuelve a 200 con la accion en 0x1E y la barra de
vida del marcador 0x801F43A0 en 0 (200 durante la pelea). El port da la demo
por terminada (sin nombres) cuando la pelea estuvo "viva" (barra != 0 y alguna
vida != 0) y deja de estarlo.

## Modo, escena y peleas ganadas (paneles)

Savestates F1-F6 (arcade), W/R (versus), V/C/E (practice):

| Direccion | Valores |
|---|---|
| 0x801EEAB0 (modo) | 0 arcade (tambien la demostracion y el desafio de P2), 1 versus (tambien VS Bison II de Bonus), 5 practice, 7 opciones, 9 bonus (Barrel, Excel Break, Satellite Fall), 10 director (Performance), 11 director (Camera Edit / Watch). En MODE SELECT y en el menu de Director el valor sigue al cursor (8 visto en el camino a Director). Log del 10 dic 2026 |
| 0x801DDEBD (escena) | 4 menus y pantalla del ganador, 2 continue/ranking, 16 titulo; en pelea 5 o 10 en las savestates, pero no siempre (la pelea se reconoce por personajes validos fuera de esas tres) |

La escena no cambia durante la pelea (tampoco entre rounds) y cambia al
terminar; el valor depende de la pelea (log del modo EXTRA: 10->5, 8->4,
6->5, 8->3, 7->2 al perder con la CPU, directo al continue). Una pelea
termina en ese cambio con el perdedor en KO (vida 0xFF) o tiempo 0; la gana
quien tiene mas rounds (0x801E667E/F).
El port cuenta las peleas ("N WINS" junto a P1/P2):
- Versus y VS Bison II (Bonus): el contador del propio juego, el "00 WIN 04" de
  la seleccion: 0x801EB0F0 / 0x801EB0F2 (u16, hasta 999; suma en ARCADE.OVL
  0x801099F8 solo en modo 1). Es uno para los dos modos y el juego no lo borra
  hasta cerrarse. En MODE SELECT no se muestra: ahi el modo queda en el ultimo
  jugado (1 o 9) hasta elegir otro, y se reconoce por escena 4 y 0x800D0553 = 0.
- Team Battle es el modo 2: no se cuenta.
- Arcade: suman el humano y la CPU; si gana la CPU (el lado que nadie toca)
  su victoria se ve durante el continue y todo se reinicia al salir de el
  (continuar o game over); tambien en el titulo. El desafio de P2 tambien es
  modo 0.
- Fin del arcade (vencer a Bison sin Bison II pendiente, vencer a Bison II o
  perder contra Bison II): no hay continue; vienen el final, los creditos (con
  un minijuego), GAME OVER y el ranking. Las victorias se borran al salir de
  la pantalla del ganador y no se muestran (ni la franja de golpes) hasta el
  titulo.
- Respaldo: si no se conto en el cambio de escena, se cuenta cuando los
  rounds vuelven a 0-0.
- Practice y peleas sin nadie tocando el control (demostracion): no suman y
  el contador no se muestra.

## Medidor de cuadros (registro en Practice, Ryu vs Ken, 7 dic 2026)

Por jugador, en su estructura (P1 0x801E7FD0, P2 0x801E984C):

| Offset | Contenido |
|---|---|
| +0x17AA (estado +0x12) | Accion: 0 de pie, 0x02/0x04 caminando adelante, 0x05 atras, 0x07 antes del salto, 0x0A en el aire, 0x0C cayendo, 0x11 levantandose / volviendo a la guardia, 0x12 golpe normal (de pie o en el aire), 0x13 especial, 0x16 bloqueando, 0x1A derribado en el aire, 0x1B en el suelo, 0x1C recibiendo golpe, 0x21-0x23 activacion del Excel (37 cuadros, el juego se detiene) |
| +0x17B9 (estado +0x21) | Cuadro dentro del golpe (0, 1, 2...); se detiene durante la pausa del impacto; bit 0x80 cuando el proyectil ya pego |
| +0x73 | Bit 0x08: golpe activo (bit 0x04 casi siempre puesto) |
| +0x05 | Fase del golpe: en los normales 1 todo el golpe; en el Hadoken 1 cuadros 1-6, 2 desde el 7 (sale la bola), 3 desde el 25, 0 al terminar (49) |

Ryu: L.PUNCH 3 / 4 / 7 (13 cuadros, +2 al pegar); H.PUNCH 9 / 5 / 18
(31 cuadros, +6 al pegar, +4 bloqueado); patada fuerte en salto +3 al pegar.
Cadenas, cancelaciones y Excel (registro del 7 dic, Excel al aire y pegando):
la accion sigue en 0x12 / 0x13 sin pasar por 0 y el contador vuelve a 0 o 1
con cada golpe nuevo; el boton que activa el Excel aparece como un golpe de 1
cuadro antes de 0x21. Derribo: 0x1A 22 cuadros, 0x1B 13, 0x11 16.

Pausa del impacto: 8 cuadros con L.PUNCH, 10-11 con golpes fuertes. En los
especiales el bit 0x08 de +0x73 se enciende en los cuadros 1-12 siempre
(Hadoken), asi que el medidor usa la fase: arranque hasta la fase 2 (Hadoken
7), activo mientras fase 2 y bit coinciden. Pero hay especiales de cuerpo con
la parte activa en la fase 1 (registro arcade del 7 dic: embestida de la CPU
activa en 12-20, apagada en 21-22, fase 2 en 23 y otra parte activa en
35-41): los cuadros con el bit en la fase 1 quedan en duda y se deciden al
terminar la fase 1 (sigue encendido al pasar a la fase 2 = carga del
proyectil, arranque; se apaga antes o el rival queda aturdido = golpe). Las
fases 3 y 4 de los especiales de varios golpes tambien tienen partes activas.
Intercambio: el bit 0x08 se enciende en el mismo cuadro en que la accion ya
paso a 0x1C. Tras un KO (vida > 200) el juego repite el final con los mandos
en 0 y la vida restaurada; el round (0x801E6679) cambia al empezar el
siguiente. Maniac (modo 10, demostracion de Kairi que falla): tras el Ryuujin
Kyaku el Excel deja 58 cuadros entre el impacto y el siguiente golpe activo;
con 59 Zangief ya paso de 0x1C a 0x16 (bloquea), el contador de golpes vuelve
a 0 y la vida a 200 (reto reiniciado). En ese modo el bit 0x04 de +0x73 no
esta puesto. La bola no esta en las
estructuras de los jugadores: en las savestates H1-H4 (bola cerca de Ryu, a
mitad, cerca de Ken, pegando) no aparecio una posicion que avance con ella
fuera de las listas de dibujo de la GPU (0x801EEDxx / 0x801EF5xx).

Desde el 29 dic 2026 el dibujo es el de KOF XI United. Lo que decide cada cosa:

- La pausa del impacto, el destello de un super y la activacion del Excel no se dibujan ni cuentan.
- La presentacion y el READY (modulo 0x801E6670 = 1 con el paso 0x801E6671 en 1 a 3) no cuentan: las poses
  usan las acciones 0x12 y 0x13.
- Un golpe toco al rival si este pasa a recibir o a bloquear. Si ya estaba aturdido, solo si sube su
  contador de golpes (+0x17B8) o si hay pausa del impacto: antes un golpe al aire hecho mientras el rival
  se recuperaba del anterior decia HIT.
- Con mas de cuatro partes activas se escriben dos y cuantas son: `ACTIVE 1(1)3.. X9`.
- En red vuelve atras con el juego (`sfex_wide_moment`); `--rollback-test` tambien lo compara. Al cargar un
  estado parte de cero, tambien al abrir una repeticion y al volver de ella. TAKE OVER no lo toca.

## Registro cuadro a cuadro (medidor de cuadros)

Con `SFEX_STATE_LOG=1` en el entorno el port escribe `sfex_state_log.bin`
junto al exe durante las peleas: las dos estructuras de jugador completas,
round/tiempo y barras, guardando solo los bytes que cambian en cada cuadro,
mas los botones de cada jugador. `tools/statelog.py` lo lee
(`--off` para columnas extra, `--changed A-B` para ver que cambia entre dos
cuadros).

## Progreso del arcade (savestates A1-A7)

Estructura del arcade en 0x801E6670 (`gs`), en la RAM de las peleas:

| Direccion | Contenido |
|---|---|
| 0x801E6686 / 87 (gs+0x16 / +0x17) | Peleas ganadas por P1 / P2 = indice del stage siguiente (tope 7; se copia a 0x801E7F3C al cargar la pelea) |
| 0x801E668A | Continues usados (0 -> 1 al continuar) |
| 0x801E668E / 0x801E668F | Rounds ganados seguidos (0..5; vuelve a 0 al continuar) |
| 0x801E6694 / 96 (gs+0x24 / +0x26) | Banderas de retadores de P1 / P2 (ver abajo) |
| 0x801E669C (gs+0x2c) | Flags de la partida: bit 2 = lado humano (0 P1, 1 P2); bit 0x40000 aparece al continuar |
| 0x801E66F0..0x801E66F9 | Rival vencido en cada stage; el codigo escribe `66F0[gs+0x16] = personaje de la CPU` y la funcion de partida nueva las pone en 0 |
| 0x801EEB08+lado | Remates especiales (sube 0x200 al llegar a 2T) |
| 0x801EEB0C+lado | Contador "5C" (sube con un bonus de 1500 puntos) |
| 0x801EEB0E+lado | Contador "5E" |

Personajes de la CPU que solo aparecen en arcade: **0x12 Kairi** (savestate
K) y **0x13 Shadowgeist** (savestates shadow/shadow2; el juego lo nombra
SHADOW), los dos tras la 2a victoria; **0x1B Bison II** (savestate vs_bison_II; el marcador del juego dice BISON, el panel BISON II para distinguirlo). Jefes como CPU: Garuda **0x14**, Sagat **0x1C**, Bison **0x1A** (lista de rivales de la savestate tras vencer a Bison). Bonus (satelite ORK-99 y Cycloid del bonus Excel): la CPU es **0x1D**. Vencer a
cada uno pone el bit 0x10 / 0x08 / 0x20.

Contador 5E = activaciones de Excel (en shadow2: 5 tras dos peleas sin
perder rounds, umbral 2T = 4 en dificultad 0); con 0x400 ausente (sin el
remate que lo da) no se cumplio Kairi y salio Shadowgeist.

### Decision de retadores (0x80108F40, al ganar una pelea)

T = tabla 0x801000D0 [02 03 01 00] indexada por la dificultad
((0x801F51E0 >> 9) & 3). F = banderas del ganador.

- 2a victoria (si 0x80133170 da verdadero) con !(F&8), contador 5E >= 2T,
  5C >= 2T-1 y F con 0x1C0, o 3a victoria con !(F&8), 5E >= 3T y F con 0xC0:
  F |= 0x1001 -> **Shadowgeist**.
- 2a victoria (si 0x80133170 da falso) o 3a, con !(F&0x10), 5C >= 2T-1 y F
  con 0x640: F |= 0x1002 -> **Kairi**.
- 7a victoria (Bison) con !(F&0x20), F&0x18 (vencio a un retador) y F con
  0x8C0: F |= 4 -> **Bison II**.

0x1000 = retador pendiente; la pantalla entre peleas (0x8011960C) lo consume y
monta la pelea. Bits que el juego quita: 0x40 al perder un round, 0x40|0x80
en empate doble, 0x80 con gs+0x2c & 0x20, 0x800 contra el personaje 0x1A;
todo a 0 al continuar. 0x100 se pone al entrar el jugador, 0x200 con 2T
remates especiales, 0x400 con el remate de bit 0x10 en 0x801F4399.

Ademas, al ganar un round contra Bison jefe (0x1A) sin remate Super
(0x801F4399 & 2) el juego quita 0x800 en ese mismo cuadro (0x80108D64), justo
antes de decidir: Bison II pide vencer a Bison rematando con Super. Si no
sale, la decision pone 0x2000 (final). La copia que sobrevive al cambio de
modulo es 0x801F53C8 (banderas) y 0x801E7F3C (victorias), guardadas al salir
de la pelea (0x8019D390) y restauradas al cargar la siguiente (0x801048C4).

La opcion "Secret challengers always" (sfex.secret-challengers) mantiene
F |= 0xFC0 y los contadores 5C / 5E en 9 durante las peleas de arcade del lado
humano: el juego decide solo. Para Bison II, si tras vencer a Bison quedo
0x2000 sin 4 / 0x20, lo cambia por 4 (Bison II pendiente).

## Grabar y reproducir al dummy (src/port/sfex_training.c)

- Con PARTNER ACTION = HUMAN el juego mueve al dummy con el puerto 2. El port
  maneja ese puerto con `psx_mod_set_controller_source(1, ...)` (no hace falta
  un segundo control; el runtime combina la fuente con uno fisico).
- La fuente se muestrea una vez por cuadro, despues del transform de P1: es el
  reloj de la grabacion.
- La pelea de Practice NO es la escena 10 de 0x801DDEBD: el log de Practice
  (9 dic) pasa por 4, 9, 5 y 1. El port usa el criterio de sfex_wide.c
  (escena distinta de 2, 4 y 16) mas las dos vidas <= 200.
- Direcciones guardadas como adelante / atras segun el lado de P2 (x en
  estructura + 0x12); botones traducidos de la BUTTON CONFIG de P1 a la de P2.

## Paso mas lento del movimiento de los super (historial, junto a INPUTS)

Medido con sfex_state_log.bin en Practice con Ryu (10 dic, ~130 intentos de
Shinkuu Hadouken, Shinkuu Tatsumaki y Shin Shoryuken). Un super "salio" si el
rival queda congelado 10 cuadros o mas (la pausa del super).

Lo que decide no es el total sino cada paso: los cuadros entre entrar a una
direccion del 236236 / 214214 y entrar a la siguiente (la ultima, hasta el
boton). Con el paso mas lento:

| Paso mas lento | Salieron |
|---|---|
| 6-8 | 18 de 23 |
| 9-10 | 21 de 35 |
| 11 o mas | 1 de 83 (el 1 es un caso con mas de 40 cuadros entre pasos: otra lectura) |

El paso lento casi siempre es volver del primer 6 al segundo 2 (6 5 4 1 2).
Con el total la separacion era peor (20 o menos salia 26 de 32, pero hubo
supers con 26 y 29 cuadros de total que salieron con todos los pasos en 10 o
menos). Los fallos con pasos rapidos son por otras causas (barra, botones
separados, pasar por arriba y saltar). src/port/sfex_motion.c: verde hasta 9,
amarillo 10, rojo desde 11.

Otros tipos (medidos, no se muestran):
- Especiales de Ryu: lo que cuenta es el boton tras la ultima direccion
  (Hadoken hasta 8 cuadros, Shoryuken hasta ~11); el 6 inicial del Shoryuken
  puede durar mucho.
- Carga (Guile): carga minima 49 cuadros; Sonic Boom acepta el boton hasta ~15
  cuadros despues de soltar atras, Somersault solo ~6.
- 360 (Zangief): giro en 16 cuadros o menos sale, 26-30 no (sin datos entre
  medio); si termina arriba, el boton debe llegar en ~3 cuadros o salta.

Director (modos 10 y 11): 0x801E6671 vale 4 durante la grabacion (tambien en
pausa) y 15 desde que termina: "WATCH THE REPLAY?", "SAVE?" y la lista de guardado.
La escena no cambia (5); con esto se ocultan ahi el medidor y la linea HIT / DMG.
