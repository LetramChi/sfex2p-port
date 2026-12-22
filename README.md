# Street Fighter EX2 Plus - port nativo (PS1, USA)

Port nativo de **Street Fighter EX2 Plus** (PlayStation, `SLUS-01105`) para
Windows, Linux y macOS, hecho por **recompilacion estatica**: el codigo MIPS
del juego se traduce a C y se compila como un programa normal, sobre el
runtime de hardware PS1 de [psxrecomp](https://github.com/mstan/psxrecomp).

El juego en red usa **[GekkoNet](https://github.com/HeatXD/GekkoNet)** (rollback),
igual que el port de KOF XI.

## Estado

| Parte | Estado |
|---|---|
| Base del proyecto (psxrecomp, launcher, configuracion) | Lista |
| Generar y compilar desde tu disco | Funciona en Windows (MSYS2): arranca, menus y peleas OK |
| Adaptador GekkoNet (rollback) | Probado con un juego de prueba (`tests/net`) |
| Puente GekkoNet con el runtime | En desarrollo (`src/net/sfex_psx_bridge.c`) |

## Requisitos

- Tu disco original **Street Fighter EX2 Plus (USA)** como `.cue` + `.bin`.
  Para jugar en red, mejor un dump Redump completo (todas las pistas).
- BIOS: ninguna. El port usa **OpenBIOS** (libre, viene incluida). Tu
  **SCPH-1001** (US) es opcional: si la pasas al compilar, se puede elegir en
  Settings.
- Windows: [MSYS2](https://www.msys2.org) instalado en `C:\msys64`.

No se incluye ningun archivo del juego ni de la BIOS de Sony, y el codigo C generado
desde el disco **no se sube al repo** (`generated/` esta en `.gitignore`).

## Compilar

Windows (PowerShell, en la carpeta del repo):

```powershell
.\build.ps1 -Disc "D:\PS1\Street Fighter EX2 Plus (USA).cue" -Bios "D:\PS1\SCPH1001.BIN"
```

Linux / macOS:

```bash
./build.sh "/ruta/Street Fighter EX2 Plus (USA).cue" /ruta/SCPH1001.BIN
```

La BIOS (`-Bios` / segundo argumento) es opcional: sin ella el port queda solo
con OpenBIOS.

El script baja los submodulos, aplica los parches de `patches/`, lee la
identidad de tu disco (`tools/apply_probe.py` la escribe en `game.toml`),
genera el C del juego y compila. El ejecutable queda en `build-release/`.

Para compilar con el netplay en desarrollo: `-GekkoNet` (Windows) o
`SFEX_GEKKONET=ON ./build.sh ...`.

### Paquete para testers

El ultimo paso del build (`tools/make_portable.py`) arma `dist/SFEX2Plus/` y
`dist/SFEX2Plus-v<version>-<commit>-windows-x64.zip` con su `.sha256`. Trae el
.exe, sus DLL, el catalogo de mods, el arte, las licencias y `LEEME.txt`
(instrucciones para el tester, plantilla en `packaging/LEEME.txt`). No trae
disco, BIOS retail, saves, ajustes personales ni logs: el script se detiene si
encuentra alguno. Cada tester elige su disco en el launcher; la BIOS de
Sony es opcional (Settings).

Los saves, `settings.toml`, `input.ini`, `keybinds.ini` y los logs quedan
dentro de esa carpeta. La carpeta trae `licenses/psxrecomp-LICENSE`, y con
ese archivo el runtime la toma como raiz propia. En `build-release/`, dentro
del repo, el runtime sube hasta la raiz del repo y por eso ahi los saves
caen en `saves/` del repo.

Para volver a armarlo sin compilar: `python tools/make_portable.py build-release`.

## Notas de juego

- **Control en modo digital.** En modo analog/DualShock el juego ignora los
  botones. Multitap apagado.
- **Monitores de 120 Hz o mas:** `game.toml` deja `vsync = "off"` para que el
  juego no corra al doble de velocidad.

## Estructura

```text
game.toml              configuracion del juego (identidad, BIOS, video, control)
build.ps1 / build.sh   generar + compilar desde tu disco
src/port/              funciones del port: salida con confirmacion, cargas rapidas
mods/preloaded/        paquete sfex.port (opciones en el launcher, grupo Port)
src/net/               netplay GekkoNet (adaptador + puente con el runtime)
tests/net/             prueba del adaptador con dos procesos por UDP
tools/apply_probe.py   escribe la identidad del disco en game.toml
tools/make_portable.py paquete portable para testers (dist/)
tools/apply_patches.py aplica patches/ sobre los submodulos (build.sh y CMake)
tools/rebase_patches.sh editar parches y actualizar submodulos (docs/MANTENIMIENTO.md)
packaging/LEEME.txt    instrucciones que van dentro del paquete
patches/               parches propios por tema sobre psxrecomp y recomp-ui
docs/                  diseno del netplay y hoja de ruta
psxrecomp/             submodulo: framework (PolyForm Noncommercial + PERMISSIONS.md)
recomp-ui/             submodulo: launcher
third_party/GekkoNet/  submodulo: rollback (BSD-2)
```

## Licencias

- psxrecomp: PolyForm Noncommercial 1.0.0 con permisos adicionales
  (`psxrecomp/PERMISSIONS.md`): el port debe ser gratis.
- GekkoNet: BSD-2-Clause.
- Street Fighter EX2 Plus es propiedad de Capcom / Arika. Necesitas tu propia
  copia del juego.
