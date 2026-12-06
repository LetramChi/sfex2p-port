#!/usr/bin/env bash
# copy_dlls.sh - copia junto al .exe las DLL de MSYS2/MinGW que necesita.
# Solo hace algo en Windows (MSYS2 MinGW64). Uso: tools/copy_dlls.sh [build-release]
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD_DIR="${1:-build-release}"

case "$(uname -s)" in
    MINGW*|MSYS*) ;;
    *) exit 0 ;;
esac

EXE="$BUILD_DIR/Street_Fighter_EX2_Plus.exe"
[ -f "$EXE" ] || { echo "error: no existe $EXE" >&2; exit 1; }

# ldd lista todas las dependencias; nos quedamos con las de /mingw64
# (las de Windows ya estan en el sistema). Se repite hasta que no aparezcan
# nuevas, por si una DLL copiada depende de otra.
copied=1
while [ "$copied" -eq 1 ]; do
    copied=0
    for f in "$BUILD_DIR"/*.exe "$BUILD_DIR"/*.dll; do
        [ -f "$f" ] || continue
        while read -r dll; do
            [ -n "$dll" ] || continue
            base="$(basename "$dll")"
            if [ ! -f "$BUILD_DIR/$base" ]; then
                cp "$dll" "$BUILD_DIR/" && echo "   copiada: $base"
                copied=1
            fi
        done < <(ldd "$f" 2>/dev/null | awk '{print $3}' | grep -i '/mingw64/' || true)
    done
done
echo "   DLLs listas en $BUILD_DIR/"
