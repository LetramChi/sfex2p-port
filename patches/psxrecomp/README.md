# Our patches to psxrecomp

psxrecomp is only used to translate the game to C (build.sh, step 4); the executable does not compile or include
anything of it. One patch is left, to the translator. `tools/apply_patches.py` (from `build.sh`) applies it to
the submodule, which still points to the official psxrecomp: `d5cab160` (9 Dec 2026, merge #1120).

The previous 28 were for parts no longer used. They left on 25 Dec 2026; they are in the git history
(up to 5554ce4). Without them the translation is the same, byte for byte.

## 0001-patched-image.patch
- `patched_image` in prepared_files.py: translate a module as it is after the port
  changes it in memory (docs/NATIVE.md, stage 5).
