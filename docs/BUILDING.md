# Building

## What you need

- **Street Fighter EX2 Plus (USA)**, `SLUS-01105`, as a `.cue` with its `.bin` files next to it (a Redump-style copy).
  A `.chd` is fine for playing, not for building: the characters, menus and stages are translated
  by reading the `.cue`.
- **Windows**: [MSYS2](https://www.msys2.org) in `C:\msys64`. The script installs the rest
  (compiler, cmake, ninja, python and git). If MSYS2 is in another folder: `-Msys "D:\msys64"`.
- **Linux**: C and C++ compiler, cmake 3.28 or newer, ninja, python 3, git, zlib and OpenGL.
- An internet connection the first time, for the submodules and libraries.

## Build

Step by step for Windows, from zero: [README](../README.md#windows-step-by-step). The repo has to be cloned with Git:
*Download ZIP* leaves out the submodules. In PowerShell, not in the MSYS2 window:

```powershell
.\build.ps1 -Disc "D:\PS1\Street Fighter EX2 Plus (USA).cue"
```

```bash
./build.sh "/path/to/Street Fighter EX2 Plus (USA).cue"
```

What the script does:

1. Downloads the submodules and applies `patches/` to them (`tools/apply_patches.py`).
2. Reads the identity of your disc and writes it to `game.toml` (`tools/apply_probe.py`).
3. Translates the program and the modules in `aot/overlays.json` to C, in `generated/`.
4. Compiles in `build-release/`.
5. Makes the package in `dist/`.

`generated/`, `disc/`, `build-release/` and `dist/` are never uploaded to the repo: the first two come from your disc.

The first time takes several minutes. After that only what changed is rebuilt; a change in `game.toml` means
translating again, and one in the compiler options means compiling all the game code again.

## Update

With the game closed:

```powershell
git pull
.\build.ps1 -Disc "D:\PS1\Street Fighter EX2 Plus (USA).cue"
```

## Where saves go

- In `build-release/`, inside the repo: to `saves/`, in the root of the repo.
- In the package: to `saves/`, inside its folder. The game knows the folder is its own because it has
  `licenses/psxrecomp-LICENSE`.

## Package for testers

`dist/SFEX2Plus/` and `dist/SFEX2Plus-v<version>-<commit>-windows-x64.zip`, with its `.sha256`. It has the
`.exe` (which needs no extra DLL), the licenses, `LEEME.txt` and `README.txt` (templates in `packaging/`).
The version comes from the `VERSION` file.

It has no disc, saves, personal settings or logs: if `tools/make_portable.py` finds any, it
stops. To make it again without compiling:

```
python tools/make_portable.py build-release
```

## Common problems

| Message | What to do |
|---|---|
| `The game is still open` | Close the game and try again |
| `not a git repository` | The folder came from *Download ZIP*: clone the repo instead |
| `MSYS2 not found` | Install it in `C:\msys64` or use `-Msys` |
| `building needs the .cue with its .bin files` | Build from the `.cue`, not from the `.chd` |
