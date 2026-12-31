# Maintaining the submodules and their patches

psxrecomp is a submodule and only translates the game to C. Our changes to it are in `patches/psxrecomp/*.patch`;
today there is a single patch, to the translator (see patches/psxrecomp/README.md).

## How they are applied

`build.sh` runs `tools/apply_patches.py` (step 1-2). It keeps a stamp with the submodule's pinned commit and the hash of
the series. If both match, it touches nothing. If either changed, it takes the submodule's
files back to its commit, deletes only the files the patches create
and applies the whole series. If a patch does not fit, it leaves the submodule
clean and stops with an error.

That is why a patch already uploaded **can be edited**: the next build notices.
A small fix goes inside the patch of its topic; a new topic, as a
new patch at the end.

## Editing a patch

1. With the submodule already patched (after a build), change the files
   in `psxrecomp/`.
2. Make the patch of that topic again with `tools/rebase_patches.sh`:
   ```
   tools/rebase_patches.sh start psxrecomp fijado
   # edit in .rebase/psxrecomp, then: git commit --amend or git rebase -i
   tools/rebase_patches.sh export psxrecomp
   ```
   `start` leaves one commit per patch in `.rebase/<submodule>` (`fijado` means "the pinned commit").
3. `python tools/apply_patches.py`, build, test and commit.

## Updating psxrecomp

```
tools/rebase_patches.sh start psxrecomp            # rebases onto origin/master
# if there are conflicts: solve them in .rebase/psxrecomp, git add, git rebase --continue
tools/rebase_patches.sh export psxrecomp           # writes the .patch files and moves the submodule
python tools/apply_patches.py
```

Then build (`build.ps1`: the generate step translates the game again
with the new recompiler) and test: start, F1 menu, 16:9 overlay, a
fight. Commit the submodule and `patches/` together.

Things to check on every update:
- `aot/overlays.json`: format and steps in `psxrecomp/docs/AOT_SHARDING.md`.
- `src/port/sfex_kernel_dispatch.c` is a copy of the dispatcher that
  psxrecomp generates: compare it with the one the new version makes.
- `game.toml` keys that upstream has retired
  (`recompiler/src/config_loader.cpp`).
- What the generated code asks for (`src/port/sfex_cpu.h`): if a new version uses another function or macro,
  it does not compile, or it warns "implicit declaration".

## Update of 9 Dec 2026

- psxrecomp `4714e2a` -> `d5cab160` (11 merges, up to #1120). The three
  patches went in without conflicts.
- recomp-ui `41db92d` -> `ff93c64` (up to #270). The Modern preset moved to
  the new ids of `psx.runtime.settings` in the launcher and in the F1 menu.
- Upstream no longer compiles without the C generated from the game (the "setup
  host" was retired): always build with `build.ps1` / `build.sh` and the disc.
