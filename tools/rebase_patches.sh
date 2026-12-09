#!/usr/bin/env bash
# rebase_patches.sh - lleva la serie de patches/<sub> a un commit nuevo de upstream.
#
#   tools/rebase_patches.sh start  <psxrecomp|recomp-ui> [ref]   (ref: origin/master;
#                                                                 "fijado" = sin actualizar)
#   tools/rebase_patches.sh export <psxrecomp|recomp-ui>
#
# start: crea un worktree en .rebase/<sub> en el commit fijado, convierte cada
#        parche en un commit (mensaje = nombre del archivo) y los rebasa sobre
#        ref. Si hay conflictos se detiene: resolverlos en .rebase/<sub>,
#        "git add" y "git rebase --continue" ahi mismo.
# export: escribe cada commit como patches/<sub>/<nombre>.patch, mueve el
#        submodulo del repo al commit nuevo y borra el worktree. Despues:
#        python tools/apply_patches.py, compilar, probar y commitear.
# Ver docs/MANTENIMIENTO.md.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT="$PWD"
mode="${1:-}"; sub="${2:-}"; ref="${3:-origin/master}"
case "$sub" in psxrecomp|recomp-ui) ;; *) echo "uso: $0 start|export psxrecomp|recomp-ui [ref]" >&2; exit 2;; esac
wt="$ROOT/.rebase/$sub"

case "$mode" in
start)
    [ -e "$wt" ] && { echo "ya existe $wt (export o borralo con: git -C $sub worktree remove --force $wt)" >&2; exit 1; }
    pin="$(git ls-files -s -- "$sub" | awk '{print $2}')"
    git -C "$sub" fetch -q origin
    [ "$ref" = fijado ] && ref="$pin"
    target="$(git -C "$sub" rev-parse "$ref")"
    echo "$sub: $(git -C "$sub" log -1 --format='%h %ci' "$pin") -> $(git -C "$sub" log -1 --format='%h %ci' "$target")"
    mkdir -p "$ROOT/.rebase"
    git -C "$sub" worktree add -q --detach "$wt" "$pin"
    git -C "$wt" config user.name "sfex2p-port"
    git -C "$wt" config user.email "sfex2p-port@localhost"
    for p in "$ROOT"/patches/"$sub"/*.patch; do
        git -C "$wt" apply --ignore-whitespace "$p"
        git -C "$wt" add -A
        git -C "$wt" commit -q -m "$(basename "$p" .patch)"
    done
    git -C "$wt" checkout -q -B sfex-topics
    echo "$target" > "$ROOT/.rebase/$sub.target"
    if git -C "$wt" rebase -q "$target"; then
        echo "Rebase sin conflictos. Revisa y luego: $0 export $sub"
    else
        echo
        echo "Conflictos: resuelvelos en $wt, git add, git rebase --continue;"
        echo "al terminar: $0 export $sub"
        exit 1
    fi
    ;;
export)
    [ -d "$wt" ] || { echo "no hay $wt (corre start primero)" >&2; exit 1; }
    git -C "$wt" status --porcelain | grep -q . && { echo "el worktree tiene cambios sin commitear" >&2; exit 1; }
    [ -d "$wt/.git/rebase-merge" ] || [ -d "$(git -C "$wt" rev-parse --git-dir)/rebase-merge" ] && { echo "el rebase no termino" >&2; exit 1; }
    target="$(cat "$ROOT/.rebase/$sub.target")"
    git rm -q --cached "patches/$sub/"*.patch 2>/dev/null || true
    rm -f "patches/$sub/"*.patch
    for c in $(git -C "$wt" rev-list --reverse "$target..HEAD"); do
        name="$(git -C "$wt" log -1 --format=%s "$c")"
        git -C "$wt" diff --binary "$c^" "$c" > "patches/$sub/$name.patch"
        echo "   patches/$sub/$name.patch"
    done
    git add "patches/$sub/"*.patch
    git -C "$sub" worktree remove --force "$wt"
    git -C "$sub" branch -q -D sfex-topics 2>/dev/null || true
    rm -f "$ROOT/.rebase/$sub.target"
    git update-index --cacheinfo "160000,$target,$sub"
    echo "Submodulo $sub fijado en ${target:0:8}. Ahora: python tools/apply_patches.py"
    ;;
*) echo "uso: $0 start|export psxrecomp|recomp-ui [ref]" >&2; exit 2;;
esac
