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

No esta en los datos (graficos de efectos y overlay de Garuda iguales):
la decision es codigo del ejecutable principal. Falta ubicarla con una
traza en el port (efecto que se crea cuando pega Garuda).

## Auto save

El menu de tarjeta de US (`OVL3/MENU.OVL`) conserva la entrada
"AUTO SAVE" con el mismo formato que JP (tabla de 0x1C bytes: DATA LOAD
0x9D8, DATA SAVE 0x9F4, AUTO SAVE 0xA10). El overlay carga en 0x80100000.
Hay que ver si US la oculta (cantidad de entradas) y si la logica sigue.

RAM: las opciones no estan en el mismo lugar (byte de opciones US
0x801F5907, JP 0x801F519F).
