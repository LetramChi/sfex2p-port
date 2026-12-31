#!/usr/bin/env bash
# build.sh - generates and builds Street Fighter EX2 Plus from YOUR disc.
#
# Usage:  ./build.sh "/path/Street Fighter EX2 Plus (USA).cue"
#       (not from a .chd: the game's modules are read from the .cue)
# On Windows use build.ps1 (it calls this script inside MSYS2 MinGW64).
#
# Steps: submodules -> patches -> disc identity -> generate C -> compile
# -> portable package for testers (dist/).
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
command -v cmake >/dev/null || die "cmake is missing"
command -v ninja >/dev/null || die "ninja is missing"

echo "== 1-2/6 submodules and our own patches (patches/)"
# psxrecomp only translates the game to C (step 4). Restores the submodule and applies the
# whole series if the pinned commit or any patch changed (tools/apply_patches.py); if not, it touches nothing.
"$PY" tools/apply_patches.py --update-submodules

echo "== 3/6 disc identity"
mkdir -p disc seeds
"$PY" psxrecomp/tools/new_project_layout/probe_disc.py "$DISC" \
    --json-out disc/probe.json --out-dir disc --players 2 \
    $( [ -s seeds/ghidra_funcs.txt ] || echo "--write-seeds seeds/ghidra_funcs.txt" )
"$PY" tools/apply_probe.py disc/probe.json game.toml

echo "== 4/6 generate the game's C (takes several minutes the first time)"
# Also the disc's modules (aot/overlays.json): characters, menus, stages.
"$PY" psxrecomp/psxrecomp_cli.py generate \
    --config game.toml --project-root . --disc "$DISC"

echo "== 5/6 compile"
cmake -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" --target sfex2plus

# From builds before 25 Dec 2026 (with psxrecomp's instructions): no longer useful.
rm -rf "$BUILD_DIR"/CMakeFiles/psx-runtime* "$BUILD_DIR/shared-cores" "$BUILD_DIR/psx_execution" \
    "$BUILD_DIR/recomp-net" "$BUILD_DIR/assets" "$BUILD_DIR"/_deps/psx_libwebp* "$BUILD_DIR"/_deps/libjuice*

# Windows: copy the MinGW DLLs (zlib, libstdc++, etc.) next to the .exe
bash tools/copy_dlls.sh "$BUILD_DIR"
case "$(uname -s)" in MINGW*|MSYS*) cp tools/netplay-*.bat "$BUILD_DIR/";; esac

echo "== 6/6 portable package for testers"
"$PY" tools/make_portable.py "$BUILD_DIR" --out-dir dist

echo
echo "Done. The executable is in $BUILD_DIR/ (Street_Fighter_EX2_Plus)."
echo "For testers: the .zip in dist/ (SFEX2Plus folder with LEEME.txt and README.txt)."
