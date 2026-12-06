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
