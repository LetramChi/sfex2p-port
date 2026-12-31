#!/usr/bin/env bash
# copy_dlls.sh - copies next to the .exe the MSYS2/MinGW DLLs it needs.
# It only does something on Windows (MSYS2 MinGW64). Usage: tools/copy_dlls.sh [build-release]
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD_DIR="${1:-build-release}"

case "$(uname -s)" in
    MINGW*|MSYS*) ;;
    *) exit 0 ;;
esac

EXE="$BUILD_DIR/Street_Fighter_EX2_Plus.exe"
[ -f "$EXE" ] || { echo "error: $EXE does not exist" >&2; exit 1; }

# ldd lists all the dependencies; we keep those in /mingw64
# (the Windows ones are already in the system). It repeats until no new
# ones appear, in case a copied DLL depends on another.
copied=1
while [ "$copied" -eq 1 ]; do
    copied=0
    for f in "$BUILD_DIR"/*.exe "$BUILD_DIR"/*.dll; do
        [ -f "$f" ] || continue
        while read -r dll; do
            [ -n "$dll" ] || continue
            base="$(basename "$dll")"
            if [ ! -f "$BUILD_DIR/$base" ]; then
                cp "$dll" "$BUILD_DIR/" && echo "   copied: $base"
                copied=1
            fi
        done < <(ldd "$f" 2>/dev/null | awk '{print $3}' | grep -i '/mingw64/' || true)
    done
done
echo "   DLLs ready in $BUILD_DIR/"
