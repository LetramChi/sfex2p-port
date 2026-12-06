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
| 07 | Logo CAPCOM |

## Candidatos

| Direccion | Tam | Titulo | Mode Select | Pelea/Pausa | CAPCOM | Notas |
|---|---|---|---|---|---|---|
| 0x801DDEBD | u8 | 16 | 4 | 10 | 8 | posible indice de escena |
| 0x801E3654 | u16 | 0x041A | 0x0105 | 0x020C | 0x041A | estado + sub-estado? |
| 0x801E4818 | u32 | 2 | 15 | 6 | 2 | |
| 0x801DDDF1 | u8 | - | ARCADE 0, VERSUS 2 | | | posible cursor (grilla 2 columnas) |

`0x801E4D58` guarda el nombre del ultimo archivo leido del CD
(TITLE.PAC, SELECT2.PAC, PL18_2.OVL, CAPDEMO.PAC): util para depurar, pero
no sirve como estado porque queda el ultimo cargado.

Falta descartar candidatos con mas pantallas: OPTION, seleccion de
personaje, PRACTICE/DIRECTOR.
