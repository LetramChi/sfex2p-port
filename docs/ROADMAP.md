# Roadmap

As of 25 Dec 2026. The detail of what was done is in [NATIVE.md](NATIVE.md); the previous plan
(PLAN_TRABAJO.md) stays in the git history.

## Done

- The game runs without psxrecomp: its own core instead of a BIOS, memory, timing, 3D math, drawing
  (OpenGL and CPU), sound, disc, controls, saves and menu. psxrecomp only translates the disc to C
  when building.
- First start that asks for the disc (.cue, .bin or .chd) and copies the files. Portable package.
- Full picture with the arcade's proportions; 16:9 window with panels, or 4:3.
- F1 menu in the format shared by the ports; controls with Quick remap and Test controller.
- Training: frame meter, hits and damage, recording the opponent, Practice stage.
- Replays with TAKE OVER, save states, automatic progress.
- Content from the Japanese and arcade versions: blood, Sagat's voice, Shadowgeist's stage and clones.

## What comes next

1. **Online play with GekkoNet** (rollback). It is already played over the internet with a code, from MODE SELECT and with the
   host as P1 ([NETPLAY_GEKKONET.md](NETPLAY_GEKKONET.md)). Missing:
   - Testing it between two real houses.
   - Bringing what is new in KOF XI United 0.4.0 (reviewed on 29 Dec, `docs/netplay.md` in kofxi-dev), in this order:
     1. Strict routers: **done** on 29 Dec (`router.c` and the 200 ports of `room.c`), with our own code server.
     2. Room with READY from both and going back to it with the same code: **done** on 30 Dec.
     3. Recording online fights. There it is a few KB; here each file carries the starting state, and the buttons
        of each frame have to be written down again when it is redone.
     4. Watching a fight (`hall.c`, through the code server) and chat. It needs the previous one.
     5. FT3 / FT5 / FT10 score: **done** on 31 Dec (in VERSUS).
   - **NETPLAY in MODE SELECT**, in the place of DIRECTOR (LetramChi's idea, 30 Dec; he has not decided yet). The menu writes its
     lines with the game's own letters: " DIRECTOR " is 10 letters at MENU.OVL + 0x1D8A4, and next to it is the table of what
     each one opens. It has to be decided how to get into Director, and what that line does inside an online match.
   - The router permission lasts 2 hours and is not renewed (`LONG` in router.c): pending, LetramChi left it for later.
   - When changing the delay in the middle of a match is brought in: GekkoNet's `SetDelay` loses buttons when raising it; the fix is in the
     copy in kofxi-dev (`src/input.cpp`). Today the delay is fixed and this does not matter.
2. **Replays with visible controls**: a time bar and jumping to a point. Today it is keys and a message with the
   time. They already rewind (29 Dec, [MENU.md](MENU.md)), so jumping means asking for the frame (`sfex_rewind_to`).
   **Rewinding live**, offline, is what comes next:
   - In Practice: also save the position of the opponent's recording (`sfex_training.c`).
   - In Arcade and Versus: if the fight is being recorded, the tape is cut at that frame.
   - Here there is no tape to take the buttons from: they have to be written down while playing.
3. **Disc patch**: an executable to choose which improvements to apply to the original .bin.
4. **Box viewer** (hitbox / hurtbox). The memory map of the fighting engine is missing. The same is missing for two things
   from KOF XI United's meter: the white line (frames in which you cannot be hit) and the projectile mark.

## Later on

- **Byte-for-byte decompilation** of the executable and its 87 modules, in a separate repo. With that it builds without
  psxrecomp's translator. First a test: find the compiler and match about 10 functions.
- **Arcade version (ZN-2)** in the same executable, choosing console or arcade. It is almost a second port:
  ROMs in banks, CAT702 protection, QSound and arcade inputs. The zn-fighters project already covers
  that board.

## Dropped

- Widescreen in the fight (widened 3D camera).
- Frame advance in Practice.
- Selectable bosses (Bison II, Cycloid), for now.
