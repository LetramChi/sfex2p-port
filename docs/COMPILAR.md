# Compilar

## Qué hace falta

- **Street Fighter EX2 Plus (USA)**, `SLUS-01105`, como `.cue` con sus `.bin` al lado (copia tipo Redump).
  Un `.chd` sirve para jugar, no para compilar: los personajes, menús y escenarios se traducen
  leyendo el `.cue`.
- **Windows**: [MSYS2](https://www.msys2.org) en `C:\msys64`. El script instala lo demás
  (compilador, cmake, ninja, python y git). Si MSYS2 está en otra carpeta: `-Msys "D:\msys64"`.
- **Linux**: compilador de C y C++, cmake 3.28 o más nuevo, ninja, python 3, git, zlib y OpenGL.
- Conexión a internet la primera vez, para los submódulos y bibliotecas.

## Compilar

```powershell
.\build.ps1 -Disc "D:\PS1\Street Fighter EX2 Plus (USA).cue"
```

```bash
./build.sh "/ruta/Street Fighter EX2 Plus (USA).cue"
```

Pasos del script:

1. Baja los submódulos y les aplica `patches/` (`tools/apply_patches.py`).
2. Lee la identidad de tu disco y la escribe en `game.toml` (`tools/apply_probe.py`).
3. Traduce a C el programa y los módulos de `aot/overlays.json`, en `generated/`.
4. Compila en `build-release/`.
5. Arma el paquete en `dist/`.

`generated/`, `disc/`, `build-release/` y `dist/` no se suben al repo: los dos primeros salen de tu disco.

La primera vez tarda varios minutos. Después se rehace solo lo que cambió; un cambio en `game.toml` obliga
a traducir de nuevo, y uno en las opciones del compilador, a compilar todo el código del juego.

## Actualizar

Con el juego cerrado:

```powershell
git pull
.\build.ps1 -Disc "D:\PS1\Street Fighter EX2 Plus (USA).cue"
```

## Dónde quedan los guardados

- En `build-release/`, dentro del repo: en `saves/`, en la raíz del repo.
- En el paquete: en `saves/`, dentro de su carpeta. El juego la reconoce como propia porque trae
  `licenses/psxrecomp-LICENSE`.

## Paquete para testers

`dist/SFEX2Plus/` y `dist/SFEX2Plus-v<version>-<commit>-windows-x64.zip`, con su `.sha256`. Trae el
`.exe` (no necesita ninguna DLL aparte), las licencias, `LEEME.txt` y `README.txt` (plantillas en `packaging/`).
La versión sale del archivo `VERSION`.

No lleva disco, guardados, ajustes personales ni logs: si `tools/make_portable.py` encuentra alguno, se
detiene. Para volver a armarlo sin compilar:

```
python tools/make_portable.py build-release
```

## Problemas comunes

| Mensaje | Qué hacer |
|---|---|
| `The game is still open` | Cierra el juego y repite |
| `No encuentro MSYS2` | Instálalo en `C:\msys64` o usa `-Msys` |
| `building needs the .cue with its .bin files` | Compila desde el `.cue`, no desde el `.chd` |
