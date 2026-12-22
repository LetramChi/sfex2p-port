#!/usr/bin/env bash
# Arma una carpeta limpia del juego compilado, lista para copiar a otro PC.
#
#   scripts/make_portable.sh [destino] [--con-disco] [--con-bios]
#   scripts/make_portable.sh destino --actualizar
#
# Por defecto: dist/SFEX2P. Lleva solo lo que el juego necesita para correr:
#   - el ejecutable y las DLL que no son de Windows (si las importa)
#   - overlay/ (arte lateral), assets/ (launcher), mods/bundled (sin el
#     servidor de depuracion), OpenBIOS (bios/), xdelta3, game.toml y game_options.toml
# Nada personal ni de desarrollo: sin logs, grabaciones (.bin), capturas,
# saves, settings.toml / keybinds.ini / estado de los mods (se crean al abrir
# el juego), reportes ni archivos de compilacion.
#
# --con-disco copia disc/ (tu .cue + .bin) y --con-bios tu SCPH1001.BIN, para
# probar en tus propios PCs. La BIOS de Sony es opcional: el juego usa OpenBIOS
# hasta que se elija la otra en Settings.
#
# --actualizar pone al dia una carpeta ya armada despues de compilar: reemplaza
# solo los archivos del programa (exe, DLL, assets, overlay, mods/bundled,
# game.toml, game_options.toml) y no toca disc/, bios/, saves ni tus ajustes.
set -euo pipefail

repo="$(cd "$(dirname "$0")/.." && pwd)"
build="$repo/build-release"
exe_name="Street_Fighter_EX2_Plus.exe"
dest="$repo/dist/SFEX2P"
with_disc=0
with_bios=0
update=0
for a in "$@"; do
    case "$a" in
        --actualizar) update=1 ;;
        --con-disco) with_disc=1 ;;
        --con-bios) with_bios=1 ;;
        -*) echo "opcion desconocida: $a" >&2; exit 2 ;;
        *) dest="$a" ;;
    esac
done

[ -f "$build/$exe_name" ] || { echo "No hay $exe_name en build-release: compila primero." >&2; exit 1; }

echo "Destino: $dest"
# se borra y se arma de nuevo: nunca la raiz, la carpeta personal, el repo ni build-release
case "$(cd "$(dirname "$dest")" 2>/dev/null && pwd)/$(basename "$dest")" in
    /|//*|"$HOME"|"$repo"|"$build"|/c|/c/|/c/Users|/c/Users/*/) echo "Destino no permitido: $dest" >&2; exit 1 ;;
esac
[ -n "$dest" ] && [ "$dest" != "/" ] || { echo "Destino vacio" >&2; exit 1; }
if [ "$update" = 1 ]; then
    [ -f "$dest/$exe_name" ] || { echo "No hay una carpeta armada en $dest (falta $exe_name)." >&2; exit 1; }
    rm -rf "$dest/assets" "$dest/overlay" "$dest/mods/bundled"   # se copian de nuevo
else
    rm -rf "$dest"
fi
mkdir -p "$dest"

cp "$build/$exe_name" "$dest/"
for d in overlay assets; do
    [ -d "$build/$d" ] && cp -r "$build/$d" "$dest/"
done
for f in xdelta3.exe xdelta3 game.toml game_options.toml; do
    [ -f "$build/$f" ] && cp "$build/$f" "$dest/"
done
# Mods: solo los paquetes de la compilacion (mods/bundled). Fuera quedan el
# estado de tus mods (mods/*.toml, se crea al abrir), mods/texture-packs (se
# crea al abrir) y psx.integration.debug-server (servidor TCP de depuracion,
# solo para desarrollo).
if [ -d "$build/mods/bundled" ]; then
    mkdir -p "$dest/mods/bundled"
    for pkg in "$build"/mods/bundled/*/; do
        name="$(basename "$pkg")"
        [ "$name" = "psx.integration.debug-server" ] && continue
        cp -r "$pkg" "$dest/mods/bundled/"
    done
fi
# bios/: OpenBIOS y su licencia (la BIOS por defecto); la de Sony se agrega con
# --con-bios.
mkdir -p "$dest/bios"
for f in openbios.bin OpenBIOS.LICENSE; do
    [ -f "$build/bios/$f" ] || { echo "Falta bios/$f en build-release: compila de nuevo." >&2; exit 1; }
    cp "$build/bios/$f" "$dest/bios/"
done

# DLL que no son de Windows: las que estan junto al exe (p. ej. libz-1.dll) y
# las que el exe toma de MSYS2. Las de C:/Windows ya estan en cualquier PC.
for dll in "$build"/*.dll; do
    [ -f "$dll" ] && cp "$dll" "$dest/" && echo "  DLL: $(basename "$dll")"
done
if command -v ldd >/dev/null 2>&1; then
    { ldd "$build/$exe_name" 2>/dev/null || true; } |
        awk '$3 ~ /^\// && tolower($3) !~ /^\/c\/windows\// {print $3}' |
        while read -r dll; do
            b="$(basename "$dll")"
            if [ -f "$dll" ] && [ ! -f "$dest/$b" ]; then cp "$dll" "$dest/" && echo "  DLL: $b"; fi
        done || true
fi

if [ "$with_disc" = 1 ]; then
    if [ -d "$repo/disc" ]; then
        # solo la imagen: el runtime saca el ejecutable del juego del propio
        # disco (SLUS_011.05, SYSTEM.CNF y los .json son de la compilacion)
        mkdir -p "$dest/disc"
        find "$repo/disc" -maxdepth 1 \( -iname '*.cue' -o -iname '*.bin' \) -exec cp {} "$dest/disc/" \;
        echo "  disco copiado (.cue + .bin)"
    else
        echo "  (no encontre disc/ en el repo)"
    fi
fi
if [ "$with_bios" = 1 ]; then
    bios="$(find "$build" "$build/bios" "$repo" "$repo/psxrecomp/bios" -maxdepth 1 \
                 -iname 'scph1001.bin' 2>/dev/null | head -1 || true)"
    if [ -n "$bios" ]; then
        mkdir -p "$dest/bios"
        # se elige en Settings
        cp "$bios" "$dest/bios/SCPH1001.BIN"
        echo "  BIOS copiada ($bios)"
    else
        echo "  (no encontre SCPH1001.BIN en build-release, el repo ni psxrecomp/bios)"
    fi
fi

du -sh "$dest" | awk '{print "Tamano: " $1}'
echo "listo"
