#!/usr/bin/env bash
# build.sh - genera y compila Street Fighter EX2 Plus desde TU disco.
#
# Uso:  ./build.sh "/ruta/Street Fighter EX2 Plus (USA).cue"
#       (tambien puede ser un .chd)
# En Windows usa build.ps1 (llama a este script dentro de MSYS2 MinGW64).
#
# Pasos: submodulos -> parches -> identidad del disco -> generar C -> compilar
# -> paquete portable para testers (dist/).
set -euo pipefail
cd "$(dirname "$0")"

DISC="${1:-}"
BUILD_DIR="${BUILD_DIR:-build-release}"
GEKKONET="${SFEX_GEKKONET:-OFF}"

die() { echo "error: $*" >&2; exit 1; }
[ -n "$DISC" ] && [ -f "$DISC" ] || die "falta el disco, .cue o .chd (argumento 1)"
case "$DISC" in
    *.cue|*.CUE|*.chd|*.CHD) ;;
    *) die "el disco debe ser un .cue con sus .bin al lado, o un .chd";;
esac

PY="${PYTHON:-python3}"
command -v "$PY" >/dev/null || PY=python
command -v cmake >/dev/null || die "falta cmake"
command -v ninja >/dev/null || die "falta ninja"

echo "== 1-2/6 submodulos y parches propios (patches/)"
# Restaura el submodulo y aplica la serie entera si cambio el commit fijado o
# algun parche (tools/apply_patches.py); si no, no toca nada.
"$PY" tools/apply_patches.py --update-submodules

echo "== 3/6 identidad del disco"
mkdir -p disc seeds
case "$DISC" in
    *.chd|*.CHD)   # el lector de CHD (libchdr) se compila la primera vez
        "$PY" - <<'PYEOF' || die "no se pudo preparar el lector de .chd"
import sys
from pathlib import Path
sys.path[:0] = ["psxrecomp", "psxrecomp/tools"]
import psxrecomp_cli as cli
from sdk_progress import ProgressReporter
sys.exit(0 if cli.ensure_chd_reader(Path(".").resolve(), ProgressReporter()) else 1)
PYEOF
        ;;
esac
"$PY" psxrecomp/tools/new_project_layout/probe_disc.py "$DISC" \
    --json-out disc/probe.json --out-dir disc --players 2 \
    $( [ -s seeds/ghidra_funcs.txt ] || echo "--write-seeds seeds/ghidra_funcs.txt" )
"$PY" tools/apply_probe.py disc/probe.json game.toml

echo "== 4/6 generar el C del juego (tarda varios minutos la primera vez)"
# Tambien los modulos del disco (aot/overlays.json): personajes, menus, escenarios.
# Se leen de un .cue; desde un .chd quedan sin compilar y el juego los interpreta.
AOT=()
case "$DISC" in
    *.chd|*.CHD)
        AOT=(--no-aot-static)
        rm -f generated/overlays_static*
        echo "aviso: con un .chd el juego corre algo mas lento; conviene compilar desde el .cue";;
esac
"$PY" psxrecomp/psxrecomp_cli.py generate \
    --config game.toml --project-root . --disc "$DISC" ${AOT[@]+"${AOT[@]}"}

echo "== 5/6 compilar"
cmake -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DSFEX_GEKKONET="$GEKKONET"
cmake --build "$BUILD_DIR" --target psx-runtime

# Windows: copiar las DLL de MinGW (zlib, libstdc++, etc.) junto al .exe
bash tools/copy_dlls.sh "$BUILD_DIR"

echo "== 6/6 paquete portable para testers"
"$PY" tools/make_portable.py "$BUILD_DIR" --out-dir dist

echo
echo "Listo. El ejecutable quedo en $BUILD_DIR/ (Street_Fighter_EX2_Plus)."
echo "Para testers: el .zip de dist/ (carpeta SFEX2Plus con LEEME.txt y README.txt)."
echo "Primer arranque: control en modo DIGITAL y multitap apagado."
