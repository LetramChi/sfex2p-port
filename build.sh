#!/usr/bin/env bash
# build.sh - genera y compila Street Fighter EX2 Plus desde TU disco.
#
# Uso:  ./build.sh "/ruta/Street Fighter EX2 Plus (USA).cue" "/ruta/SCPH1001.BIN"
# En Windows usa build.ps1 (llama a este script dentro de MSYS2 MinGW64).
#
# Pasos: submodulos -> parches -> identidad del disco -> generar C -> compilar
# -> paquete portable para testers (dist/).
set -euo pipefail
cd "$(dirname "$0")"

DISC="${1:-}"
BIOS="${2:-}"
BUILD_DIR="${BUILD_DIR:-build-release}"
GEKKONET="${SFEX_GEKKONET:-OFF}"

die() { echo "error: $*" >&2; exit 1; }
[ -n "$DISC" ] && [ -f "$DISC" ] || die "falta el .cue del disco (argumento 1)"
[ -n "$BIOS" ] && [ -f "$BIOS" ] || die "falta la BIOS SCPH1001.BIN (argumento 2)"
case "$DISC" in *.cue|*.CUE) ;; *) die "el disco debe ser un .cue con sus .bin al lado";; esac

PY="${PYTHON:-python3}"
command -v "$PY" >/dev/null || PY=python
command -v cmake >/dev/null || die "falta cmake"
command -v ninja >/dev/null || die "falta ninja"

echo "== 1/6 submodulos"
git submodule update --init --recursive

echo "== 2/6 parches propios sobre psxrecomp"
shopt -s nullglob
for sub in psxrecomp recomp-ui; do
    list=(patches/$sub/*.patch)
    start=0
    # en serie: el ultimo ya aplicado se reconoce al reves; los anteriores tambien
    for ((i=${#list[@]}-1; i>=0; i--)); do
        if git -C "$sub" apply --reverse --check --ignore-whitespace "../${list[i]}" 2>/dev/null; then
            start=$((i+1)); break
        fi
    done
    [ "$start" -gt 0 ] && echo "   $sub: $start de ${#list[@]} parches ya aplicados"
    for ((i=start; i<${#list[@]}; i++)); do
        git -C "$sub" apply --ignore-whitespace "../${list[i]}" && echo "   aplicado: ${list[i]}" \
            || { echo "   no calza: ${list[i]} (los siguientes no se aplican)"; break; }
    done
done
shopt -u nullglob

echo "== 3/6 identidad del disco"
mkdir -p disc seeds
"$PY" psxrecomp/tools/new_project_layout/probe_disc.py "$DISC" \
    --json-out disc/probe.json --out-dir disc --players 2 \
    $( [ -s seeds/ghidra_funcs.txt ] || echo "--write-seeds seeds/ghidra_funcs.txt" )
"$PY" tools/apply_probe.py disc/probe.json game.toml

echo "== 4/6 generar el C del juego (tarda varios minutos la primera vez)"
"$PY" psxrecomp/psxrecomp_cli.py generate \
    --config game.toml --project-root . --disc "$DISC" --bios "$BIOS"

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
echo "Para testers: el .zip de dist/ (carpeta SFEX2Plus con LEEME.txt)."
echo "Primer arranque: control en modo DIGITAL y multitap apagado."
