#!/usr/bin/env bash
# build.sh - genera y compila Street Fighter EX2 Plus desde TU disco.
#
# Uso:  ./build.sh "/ruta/Street Fighter EX2 Plus (USA).cue"
#       (no desde un .chd: los modulos del juego se leen del .cue)
# En Windows usa build.ps1 (llama a este script dentro de MSYS2 MinGW64).
#
# Pasos: submodulos -> parches -> identidad del disco -> generar C -> compilar
# -> paquete portable para testers (dist/).
set -euo pipefail
cd "$(dirname "$0")"

DISC="${1:-}"
BUILD_DIR="${BUILD_DIR:-build-release}"

die() { echo "error: $*" >&2; exit 1; }
[ -n "$DISC" ] && [ -f "$DISC" ] || die "missing disc: pass the .cue as the first argument"
case "$DISC" in
    *.cue|*.CUE) ;;
    *.chd|*.CHD) die "building needs the .cue with its .bin files (a .chd is only for playing)";;
    *) die "the disc must be a .cue with its .bin files next to it";;
esac

PY="${PYTHON:-python3}"
command -v "$PY" >/dev/null || PY=python
command -v cmake >/dev/null || die "falta cmake"
command -v ninja >/dev/null || die "falta ninja"

echo "== 1-2/6 submodulos y parches propios (patches/)"
# psxrecomp solo traduce el juego a C (paso 4). Restaura el submodulo y aplica la
# serie entera si cambio el commit fijado o algun parche (tools/apply_patches.py); si no, no toca nada.
"$PY" tools/apply_patches.py --update-submodules

echo "== 3/6 identidad del disco"
mkdir -p disc seeds
"$PY" psxrecomp/tools/new_project_layout/probe_disc.py "$DISC" \
    --json-out disc/probe.json --out-dir disc --players 2 \
    $( [ -s seeds/ghidra_funcs.txt ] || echo "--write-seeds seeds/ghidra_funcs.txt" )
"$PY" tools/apply_probe.py disc/probe.json game.toml

echo "== 4/6 generar el C del juego (tarda varios minutos la primera vez)"
# Tambien los modulos del disco (aot/overlays.json): personajes, menus, escenarios.
"$PY" psxrecomp/psxrecomp_cli.py generate \
    --config game.toml --project-root . --disc "$DISC"

echo "== 5/6 compilar"
cmake -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" --target sfex2plus

# De builds anteriores al 25 dic 2026 (con las instrucciones de psxrecomp): ya no sirven.
rm -rf "$BUILD_DIR"/CMakeFiles/psx-runtime* "$BUILD_DIR/shared-cores" "$BUILD_DIR/psx_execution" \
    "$BUILD_DIR/recomp-net" "$BUILD_DIR/assets" "$BUILD_DIR"/_deps/psx_libwebp* "$BUILD_DIR"/_deps/libjuice*

# Windows: copiar las DLL de MinGW (zlib, libstdc++, etc.) junto al .exe
bash tools/copy_dlls.sh "$BUILD_DIR"
case "$(uname -s)" in MINGW*|MSYS*) cp tools/netplay-*.bat "$BUILD_DIR/";; esac

echo "== 6/6 paquete portable para testers"
"$PY" tools/make_portable.py "$BUILD_DIR" --out-dir dist

echo
echo "Listo. El ejecutable quedo en $BUILD_DIR/ (Street_Fighter_EX2_Plus)."
echo "Para testers: el .zip de dist/ (carpeta SFEX2Plus con LEEME.txt y README.txt)."
