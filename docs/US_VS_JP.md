# US (SLUS-01105) vs JP (SLPS-02508)

Comparison of the discs with `tools/re/dump_disc.py` and of the executables
with `tools/re/exe_diff.py` (17 Dec 2026).

## Files

- Same executable in size and address (0x80130000, 0xB5000 bytes); the
  code differs in ~340 stretches (text at 1 byte/char in US vs 2 bytes in JP,
  menus, memory card, etc.).
- 254 identical files. Only in US: `MOG16/EGAME.PAL`, `EGEF_1.D`,
  `EGEF_2.D` and `STR/M04.XA`.
- `MOG16/GEF_*.D` / `EGEF_*.D` are sheets of HUD texts (READY, KO,
  PERFECT, HERE COMES A NEW CHALLENGER...), 256x256 8 bpp with
  `GAME.PAL` (19 CLUTs of 256 colors). They have no blood. US loads `GEF_*`
  while preparing the fight (0x801BA600) and `EGEF_*` from 0x801B93AC.
- Character overlays (`OVL/PLxx_1.OVL`, `OVL2/PLxx_2.OVL`): same
  size except PL05, PL07, PL08, PL13, PL1E (and OVL3/PL1D, PL1F). Garuda's
  (PL0B, boss PL14) only changes in addresses (jal/lui/addiu) and 6
  single words: the data of his attacks is the same.
- Effects (`SPCT.D`, `FIRE.D`) identical.
- Endings: both discs have `ENDP/ENDxxP.PAC` per character (smaller in
  US).

## Blood

It is not in the data (effect graphics and Garuda's overlay are the same): it was
removed in the code.

- Color: the effect's handler (US 0x801669BC / JP 0x8016719C) is the same in
  both except for the color: JP writes red 0xA0 / green 0 and US the other way round (US
  0x80166BB8/BC0, 0x801670CC/D0 and 0x801670DC/E0). Without the correction the blood
  comes out green.
- Two functions create the effect (object of type 7). US left them empty:
  - JP 0x801670A8 (owner, variant, duration) -> US 0x801669A4. The overlays of
    Blanka (PL10) and Vulcano Rosso (PL18) still call it.
  - JP 0x80167108 (player, x, y, z, h) -> US 0x801669B4. In JP it is called by
    the hit function and Hayate's overlay (PL1E, 8 calls that US
    removed: that is why its overlay changes size).
- Hit function (JP 0x8019E618 / US 0x8019DE40, a0 = player being hit,
  a1 = hit data):
  - JP: `if (hit[7] == 3) blood(...); else if (!(hit[0xC] & 8)) spark();`
  - US: `if (hit[7] == 3 || !(hit[0xC] & 8)) spark();`
- Object allocator by type: JP 0x8014428C, US 0x801442C0
  (obj+2 = type, obj+0xB8 = work area).

The port (src/port/sfex_blood.c, option "Blood (Japanese version)") replaces
the spark when the hit function calls it with a hit of type 3, and the
empty body of 0x801669A4, and corrects the color. Hayate draws blood with his hits
of type 3 (seen in the game). So do the own attacks of Hayate and Shadowgeist
(see "Character overlays"): the port replaces the spark functions
that US added in their overlays.

The blood uses up random numbers from the game (0x801C0D58, seed 0x801F59F0):
a replay recorded with blood has a B in its name ("-95sB.psxrpl") and
those without it are played back without blood, so they do not go out of sync.

## Sagat's voice ("Tiger Genocide!")

PLSND/P16S.PAC and the sound table are the same. In Sagat's overlay
(PL16 and PL1C, file +0x3D8C) US asks for sound 4 and JP for 7: it is the only
instruction that differs. The port changes the argument on entering 0x801B6488
(src/port/sfex_jp_voice.c). In the overlays that measure the same in both
versions there is no other change of this kind.

Name: JP writes "Tiger Genocide" and US "Tiger Cyclone", in ARCADE.OVL
(+0x12DC4, loaded at 0x80100000), QUESDAT1/2.PAC (+0x3AFB and +0x3D24, loaded at
0x8005C000 / 0x8009C000) and QUES_DAT.PAC (+0x550, loaded at 0x80128000). The
port changes it in RAM.

## Auto save (21 Dec 2026)

JP: with the option in the card menu (bit 0x20000 of the options, 0x801F4A88)
and changed data (0x801EE3B8), on entering the menu or the title it loads CARD.OVL and
runs its save (0x80120004 with argument 1). US removed the row (the loop reaches
0xF instead of 0x10; the text "AUTO SAVE" is still at 0x80100A14), the change of the bit
and states 0x10 / 0x11 of MENU.OVL and DEMO.OVL. It keeps the changed-data
mark (0x801EEB10) and the automatic mode of CARD.OVL. Loading at start
(0x801B9544, states 0x1E / 0x1F) is still in the executable but does not run: in JP
state 4 (0x801B95F0) goes to 0x1E and in US (0x801B9534) it jumps to 5.

The port (src/port/sfex_autosave.c, option "Auto save and load" in GAME) does not use that
screen: it builds the file by reading the RAM and writes it half a second after the
last change, to saves/progress.mcs (docs/NATIVE.md, stage 1).

- File BASLUS-01105SYSTEM, one block: header 0x200 (title, palette and icon
  from CARD.OVL), name 0x200, data 0x21A-0x85B (list at 0x801251D4), XOR of
  0x200-0x85D at 0x85E.
- Loading at start (22 Dec 2026): when the game asks for PL2/BAS.PAC (once,
  with the new-game values already set) it copies the file to the RAM. No
  screen and no questions. Tested outside the game: the RAM ends up the same, byte for
  byte, as with the game's own load (0x80125558). Online it does not load.
- Backup: after a good load it copies the progress to `progress.mcs.bak` (just one,
  as it was when the game was opened). If the file turns out damaged it is recovered from
  there; if that one is no good either, it says so and touches nothing.
- On closing or restarting it saves whatever is missing (psx_mod_set_closing_callback).
- It only writes if RAM and file matched earlier in the session (the load at
  start or one by hand). If it could not load, it says so and does not overwrite the file.
- After loading a state the same is required again.
- With "Everything unlocked", what the option forces (0x801F4F08, 0x801EEB20 and
  bit 0 of each MANIAC MODE entry, 0x801F53D0) is not
  saved: what the file had stays.
- During netplay and replays it does not save.
- Tested outside the game: the file comes out the same, byte for byte, as the one built by the
  game's code, and the game's load routine reads it.

## The stage missing in US (19 in JP, 18 in US)

The stage data is identical on both discs (STG2/SxxD.PAC,
STTEX/STxx.PD, OVL3/STxx.OVL): the missing one is on the American disc.
It was removed from the stage select in OVL3/RECORD.OVL (Director, Camera Edit):

- Stage carousel (cursor at +0xE11, 4 slots at +0x942..):
  - JP: 19 (goes up to 0x13 and wraps; going back from 1 jumps to 0x13;
    the slots go back to 0 on reaching 0x13).
  - US: 18 (0x13 -> 0x12 in those three comparisons: US 0x8010E730,
    0x8010E798, 0x8010E848).
- On starting, US translates the index with a table at 0x80100488 (overlay):
  `00..09, 0B..12, 16` -> stage 0x0A cannot be chosen. JP has no
  table. The stage goes to gs+8 = 0x801E6678.
- The character -> stage table in the executable (US 0x801CF494 / JP
  0x801CF638) is the same in both.

- The thumbnail is there too: US skips the 10th (UV table at 0x80100438
  and `if (slot >= 9) palette++` at 0x8010EDEC and 0x8010F08C).
- Also, on loading any fight (0x801BA03C), US does
  `if (stage == 0x0A) stage = 1`; JP does not. That is why Shadowgeist
  (0x13, who is assigned 0x0A) fights on 1 in Arcade.

The port (src/port/sfex_jp_stage.c) leaves 0x0A on loading and puts back
Director's Japanese carousel. The carousel's random button still chooses
among the first 17, as in US (JP: 19).

Practice has no stage select in either version: when
preparing the fight, ARCADE.OVL sets 0x18 (black background) if the mode is 5
(US 0x80102644, JP 0x801025E0). 0x17 and 0x18 load by a separate path,
without the STTEX textures (0x801BA4D4).

The port adds the option "Practice stage" (src/port/sfex_practice_stage.c).
In Practice the game loads QUES.OVL at 0x80118000, where the stage's animated code
goes (9 of the 19 have it; table at 0x801D9468), and when drawing it
skips the scenery (0x801377D0) and that code (0x80140CF8). The port puts the
code at 0x800C8000, in a block of the effects memory (below), with the
addresses moved 0x50000, and calls both parts. Tested outside the game
with a MIPS interpreter: 3000 frames of the 9 give the same writes in
both places (GTE not computed), and they use at most 0x4E6C bytes.

Seen in the game (21 Dec 2026): red blood, Shadowgeist's own, Tiger
Genocide, 0x0A in Arcade and the 19 stages of Camera Edit.

## Character overlays of different size (21 Dec 2026)

In the other characters the only differences are addresses and padding
(plus Sagat's sound). Those of different size (P1 addresses, base
0x8002C000; P2 = +0x40000):

- **PL1E Hayate**: JP calls the blood 8 times (0x80167108), two at a time, at 4
  points of his own attacks. US put a single spark at each point: added
  function 0x80031CA0 (player, body part; object 0x1B), called from
  0x80030F24, 0x80030F90, 0x800312CC and 0x800317E4. JP takes the position from
  +0x260 + 0xD8*part (parts 1, 3, 1, 1).
- **PL07 / PL13 Shadowgeist**: in one of his own attacks (US 0x80033178) JP creates
  object 0x6E with duration and part taken from the hit data; US a
  spark halfway between the players (added function 0x800338E8). 0x6E
  is a blood jet of its own (0x8003A1C0): same texture as the
  common blood, red 0xA0. It is still in US and in red: when they removed the call they did not
  change the color.
- **PL05 Sharon**: the throw. JP remembers the rival's animation and puts it back
  some frames later, when the hit starts; US puts it back at once and
  handles one case apart (action 0x1C, animation 0x333). It looks like a US
  fix, not censorship.
- **PL08 Cracker Jack**: the counter drawn at the bottom on his side. JP draws
  a 14-16 x 12 sign to the right of the number; US leaves the polygon
  ready but does not draw it. It would be the unit in Japanese (not confirmed).

## Shadowgeist's Meteor Combo: the arcade clones (21 Dec 2026)

Compared with 4 states from zn-fighters (sfex2p, RAM in the file from
0x27450) taken during the super. P1 overlay at 0x41000; players at
0x2B5100 and + 0x1804. The player structure is the PS1 one with 4 bytes fewer
from about +0x1D8.

- Routine: arcade 0x80047100, PS1 0x80031FA8 (P2 + 0x40000). Same steps (+5),
  phases (+7), counts and frames of the super (PS1 +0x1654).
- On going to step 2 the arcade creates two objects of type 0x25 (0x802C4230 + side
  * 0x41B0, + 0x20D8): a 0xD8 header and a whole copy of the player. They have
  the same position, animation and frame; only the turn changes (+0x4A, +0x52).
- Phase 2 (count 75 -> 0): while 0x1A or more are left, accumulated += 0x1143C and
  the turn changes by accumulated >> 16, one to each side: 1351 at the end (of
  0x1000 per full turn). It matches the states (55 after 10 frames). After that they
  turn with the original.
- At frame 0x163 they go to state 5 and disappear.
- Their handler (0x8004B794): pose, drawing and nothing else. They do not hit.
- When phase 3 starts 6 bolts come out (object 0x60; durations 0x82 and 0x6E per
  character); PS1 creates the original's 2 (0x80031F38).

PS1 effects memory: 0x800AC000-0x800D0000. List of blocks (root
0x801E4D38; previous, next, used, bytes); clear 0x801446EC, ask
0x801449C0, free 0x801449F0. **It is not free**: files are also loaded there
and in a savestate it looks unused. The first version of the clones wrote
directly in that area and the game froze when creating the bolts (EPC 0x800378F4).
Whatever the port adds goes in blocks of the list (src/port/sfex_heap.h).

- The clones take 0x12110 and their bolts 0x7C40; the super asks for 0x4E50 more. If there is
  not enough, the clones' bolts or the clones are lost, never the game's own things.
  In a normal fight there is enough; in Practice with stages 3, 8, 12 and 16 the
  clones come out without their bolts.
- The block is not freed while a clone's bolt is left (it reads its copy).
- The hands change mesh during the super (0x80140B34): the largest one is reserved.
- Test bench: tools/re/banco (meteor.py). It runs the whole super with the
  port's code; the version that froze fails at the same point.

PS1: pose 0x80133548 (player, +0x88, +0x204, +0x20C) and drawing 0x80133E80
(player, side; if the side is the same as the frame's buffer it computes the light). Each
mesh has its polygons already built: {list, bytes of one set, set 0, set 1}.
The port (src/port/sfex_clones.c) copies structure and meshes and calls those
functions. Tested outside the game with a savestate and a MIPS interpreter with
GTE: the clones are drawn well and only their copies are written.
