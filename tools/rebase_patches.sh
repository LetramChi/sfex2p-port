#!/usr/bin/env bash
# rebase_patches.sh - takes the series patches/<sub> to a new upstream commit.
#
#   tools/rebase_patches.sh start  <psxrecomp> [ref]   (ref: origin/master;
#                                                                 "fijado" = without updating)
#   tools/rebase_patches.sh export <psxrecomp>
#
# start: creates a worktree in .rebase/<sub> at the pinned commit, turns each
#        patch into a commit (message = name of the file) and rebases them onto
#        ref. If there are conflicts it stops: solve them in .rebase/<sub>,
#        "git add" and "git rebase --continue" right there.
# export: writes each commit as patches/<sub>/<name>.patch, moves the
#        repo's submodule to the new commit and deletes the worktree. Then:
#        python tools/apply_patches.py, build, test and commit.
# See docs/MAINTENANCE.md.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT="$PWD"
mode="${1:-}"; sub="${2:-}"; ref="${3:-origin/master}"
case "$sub" in psxrecomp) ;; *) echo "usage: $0 start|export psxrecomp [ref]" >&2; exit 2;; esac
wt="$ROOT/.rebase/$sub"

case "$mode" in
start)
    [ -e "$wt" ] && { echo "$wt already exists (export or delete it with: git -C $sub worktree remove --force $wt)" >&2; exit 1; }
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
        echo "Rebase without conflicts. Check and then: $0 export $sub"
    else
        echo
        echo "Conflicts: solve them in $wt, git add, git rebase --continue;"
        echo "when done: $0 export $sub"
        exit 1
    fi
    ;;
export)
    [ -d "$wt" ] || { echo "$wt does not exist (run start first)" >&2; exit 1; }
    git -C "$wt" status --porcelain | grep -q . && { echo "the worktree has uncommitted changes" >&2; exit 1; }
    [ -d "$wt/.git/rebase-merge" ] || [ -d "$(git -C "$wt" rev-parse --git-dir)/rebase-merge" ] && { echo "the rebase did not finish" >&2; exit 1; }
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
    echo "Submodule $sub pinned at ${target:0:8}. Now: python tools/apply_patches.py"
    ;;
*) echo "usage: $0 start|export psxrecomp [ref]" >&2; exit 2;;
esac
