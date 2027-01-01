# RAM map (SLUS-01105) - work in progress

Found by comparing savestates with `tools/re/ramdiff.py`. The savestates
are not uploaded to the repo.

## Reference savestates (5 Dec 2026)

| Slot | Screen |
|---|---|
| 00 | Title (PRESS START) |
| 01 | MODE SELECT, cursor on ARCADE |
| 02 | MODE SELECT, cursor on VERSUS |
| 03 | Fight |
| 04 | Pause in a fight (menu) |
| 05 | Pause in a fight (RESET NO/YES) |
| 06 | MODE SELECT after coming back from a fight, cursor on ARCADE |
| 08 | OPTION MENU |
| 09 | PLAYER SELECT |
| 10 | PRACTICE submenu (Training / Trial) |
| 11 | CAPCOM logo after leaving MODE SELECT with START |
| 07 | CAPCOM logo |

Savestates 08-11 (6 Dec 2026): 08 OPTION MENU, 09 PLAYER SELECT,
10 PRACTICE submenu (Training/Trial, inside Mode Select), 11 CAPCOM logo
after leaving with START.

## Confirmed

| Address | Size | Meaning | Values |
|---|---|---|---|
| 0x801DDEBD | u8 | Current module/scene | 16 title and character select, 4 menus (MODE SELECT, OPTION, PRACTICE submenu), 10 fight and pause, 8 CAPCOM logo |
| 0x800D0553 | u8 | Submenu inside the menu module (only valid if scene = 4) | 0 main MODE SELECT grid, 2 OPTION / PRACTICE submenu |

**"I am in MODE SELECT" rule:** `0x801DDEBD == 4 && 0x800D0553 == 0`.
It is true in slots 01, 02 and 06 (including arriving from a fight) and false in
the other 9. It will be checked live with a debug indicator.

## Progress and unlocks (6 Dec 2026)

| Address | Size | Meaning |
|---|---|---|
| 0x801F4ED0..0x801F4EFF | 2 bytes x 24 characters | Combo sets completed (Expert Mode); 0 = nothing, FFFF = complete. With everything at FF, Hayate (extended grid) and MANIAC MODE are enabled |
| 0x801F4F08..0x801F4F0B | bits | Unlocks (characters/modes). New game: 7E F7 E3 03; after the Select sequence in MODE SELECT: FF FF E3 43 (same as with everything unlocked) |

Memory card with everything unlocked (SLUS-01105, block `BASLUS-01105SYSTEM`):
in the data block, offset 0x270 = `0F 0F` + 48 bytes `FF` (24 characters x
2 = all combo sets complete). The CodeBreaker code "Unlock Everything"
(0x801F4F0E..) does not match these variables in this version.
`tools/gme_to_mcd.py` converts a .gme card to the port's raw .mcd.

**Unlock all (checked with the complete card, 6 Dec 2026):** write FF to
0x801F4ED0..0x801F4EFF, FF FF E3 43 to 0x801F4F08..0x801F4F0B and 01 01 01 01 to
0x801EEB20..0x801EEB23 (extra modes: MANIAC MODE at EB20, SAMPLE DATA at EB23;
EB21/EB22 probably the extra bonus games). With the complete card, also
0x801EEB2B = 2 (not identified, not written).

"PRESS L2 BUTTON TO SECRET SELECT." exists in the menu module, but with everything
unlocked L2 does nothing special in PLAYER SELECT: unused text or from
another mode; not being looked into for now.

### MANIAC MODE and memory card data

The card's block is read to a temporary buffer at 0x8012752C (offset 0 of the
block) and the game copies each field to its place:

| Card (block) | Working RAM | Content |
|---|---|---|
| 0x272..0x2A1 | 0x801F4ED0..0x801F4EFF | combo sets (Expert) |
| 0x2A2 | 0x801F53D0 | 01 with MANIAC complete |
| 0x2A4..0x2D3 | 0x801F53D2..0x801F5401 | 24 entries of 2 bytes; bit 0 of the first byte = MANIAC completed with that character (the rest looks obfuscated) |
| 0x2D4..0x333 | 0x801E6010..0x801E606F | 24 MANIAC times (u32, frames); FFFFFFFF = no record |
| 0x34C.. | 0x801F5298.. | ranking tables (initials + score) |

The port marks MANIAC complete with 0x801F53D0 and the bits 0; the times (records)
are not made up. Checked: with everything complete the game shows its texts in
yellow (PRESS START BUTTON, names in MANIAC MODE) instead of white.

### Palettes of the menu text

- `0x801F5400`: table of 16 CLUTs (u16) that the game builds at start
  (0x80145E98): palette i = 0x78D0 + i (VRAM x = 256 + 16*i, y = 483).
  0 white (normal text), 1 yellow/orange, 4 and 5 blue.
- The main text function is `0x801464D8` (a0 x, a1 y, a2 string,
  a3 palette; bit 0x80 = semi-transparent). Variants: 0x8011A97C,
  0x801466C0, 0x80146820.
- The last per-character MANIAC entry (0x801F5400) falls on top of
  entry 0 of the table: with that entry completed, bit 0 leaves the
  normal palette at 0x78D1 (yellow). That is how the menus turn golden.
- BUTTON CONFIG (overlay, 0x801B8B3C) draws each row with
  `a3 = (cursor == row)` (per-player cursor at 0x801EB0CC), so the chosen
  row uses palette 1: in golden it looks like the rest. The port changes
  entry 1 (`0x801F5402`) to 0x78D4 (blue) while entry 0 is 0x78D1.

## Ruled out

- `0x801E4818` (u32): 15 in all menus, does not tell MODE SELECT apart.
- `0x801EEB1A` (u16): idle counter (0x1518 = 5400 frames = 90 s,
  goes down while you are in the menu), not a state.
- `0x801FB160` / `0x801FC8B0`: pointer 0x800D02E0 only in MODE SELECT, but
  it is in a thread's stack (return address): fragile.
- `0x801DDDF1`: not the cursor (9 in OPTION, 63 in a fight).

## Others

- `0x801E4D58`: name of the last file read from the CD (TITLE.PAC,
  SELECT2.PAC, PL18_2.OVL, CAPDEMO.PAC). Useful for debugging; no good as
  a state because the last one loaded stays there.

## Inputs and characters (Training savestates A-F, 6 Dec)
| Address | Content |
|---|---|
| 0x801EEB38 | P1 controller buffer (BIOS): `00 41` + PS1 buttons active low (16 bits) |
| 0x801F5270 | P1 input of the game, PS1 buttons active high with swapped bytes (square=0x0080, R2=0x0002, L2=0x0001, right=0x2000); repeated at +8, +0x10, +0x18 |
| 0x801E589C | P1 character in a fight (outside a fight garbage 0x3f/0xff stays) |
| 0x801E589E | P2 character in a fight |
| player struct + 2 (0x801E7FD2 / 0x801E984E) | Copy of the character (also 0x801EEB1D for P2); the port uses it if the main one does not give a known name (after the arcade bonus the CPU stopped showing) |

The game stores the physical buttons (not translated): shortcuts (L1/L2) are
interpreted later with the button configuration. Pending: find that
configuration in RAM.

Character IDs = index/2 of the game's name table (0x80100468):
0 Kairi, 1 Hokuto, 2 Nanase, 3 Doctrine Dark, 4 Pullum, 5 Sharon, 6 Skullomania,
7 Shadow, 8 Cracker Jack, 9 Guile, 10 Dhalsim, 11 Garuda, 12 Ryu, 13 Ken,
14 Chun-Li, 15 Zangief, 16 Blanka, 17 Vega, 18-20 ?, 21 M.Bison, 22 Sagat,
23 Darun, 24 Vulcano Rosso, 25 Area, 26-29 ?, 30 Hayate.

## Button configuration (savestates G-J in BUTTON CONFIG, 6 Dec)
0x801F54A0 = P1, 0x801F54AA = P2 (10 bytes each), order:
LP MP HP LK MK HK PUNCHx3 KICKx3 EXCEL GUARD-BREAK. Value = PS1 button with swapped
bytes (square 0x80, triangle 0x10, R1 0x08, X 0x40, circle 0x20,
R2 0x02, L1 0x04, L2 0x01).

Which actions have a button is kept apart: u16 at 0x801E5DB8 (P1) and 0x801E5DBA (P2),
bit n = action n (0-5 LP..HK, 6 PUNCHx3, 7 KICKx3, 8 EXCEL, 9 GUARD BREAK). An
action on "--" leaves its old code in the table, so the table alone does not
tell PUNCHx3 on L1 from EXCEL on L1 (both 04). Savestates of 9 Dec, all
with the same table 04 01 04 01 except the last one:

| State | Shortcuts | Assigned |
|---|---|---|
| DEFAULT | 04 01 04 01 | 03F (the 4 shortcuts on "--") |
| PUNCHx3 L1, KICKx3 L2 | 04 01 04 01 | 0FF |
| EXCEL L1, GUARD BREAK L2 | 04 01 04 01 | 33F |
| PUNCHx3 L1, EXCEL L2 | 04 04 01 04 | 17F |

The history translates a physical button to the assigned action that has its code
(if the mask is not loaded, it uses the table alone). Shortcuts are shown
as P3, K3, EX and GB.

## Practice: HIT / DAMAGE / TOTAL / SCORE counter

Savestates V1..V4, C1, C2 (Practice, Ryu vs Ken). In Practice health
refills by itself, so these are no use to find the health.

| Address | Type | Content |
|---|---|---|
| 0x800AC011 | u8 | HIT of the last combo |
| 0x800AC013 | u8 | DAMAGE (last hit) |
| 0x800AC016 | u16 | TOTAL (combo damage) |
| 0x800AC018 | u32 | SCORE |
| 0x800AC020 | u8 | hits counted (goes up even if the combo is cut) |
| 0x801F5451 | u8 | maximum HIT |
| 0x801E66E9 | u8 | maximum DAMAGE |
| 0x801F5460 | u32 | maximum SCORE |

## State of each player (E1..E3 + V/C, Practice)

Large structure per player: P1 `0x801E7FD0`, P2 `0x801E984C` (0x187C
apart; the game indexes it like this at 0x801055FC). The offsets below are from
`base + 0x1798` (P1 `0x801E9768`, P2 `0x801EAFE4`):

| Offset | Type | Content |
|---|---|---|
| +0x0C | u16 | counter that advances every frame (does not reset in the captures) |
| +0x12 | u8 | action: 00 standing, 01 crouching, 12 H.PUNCH (Ryu), 13 hit of combo C2, 16 blocking (E5, Darun), 1C being hit |
| +0x13 | u8 | stance: 00 standing, 01 crouching, 03 in the air (P2 in combo C2) |
| +0x14 | u8 | **health** (200 = full; C2: 200 - 64 = 136; 0xFF after the KO and before the round starts) |
| +0x17 | u8 | frame inside the current animation |
| +0x20 | u8 | **hits received** in the current combo (the game's counter: C2 = 9, W5 = 6, V4 = 1); goes back to 0 on recovering and keeps going up after the KO |

V4 is a trade: both end up with action 1C.

Copy for the health bar (W1..W5, Versus): `0x801F43A0` P1 health,
`0x801F43A1` P2 health, `0x801F43A2` / `0x801F43A3` red part that goes down with
a delay. Missing: hit counter outside Practice (it can be worked out from the
health and action 1C), blocking and rounds won.

## Position of the players (frame by frame logs, 9 Dec 2026)

| Address | Type | Content |
|---|---|---|
| structure + 0x10 | s32 | horizontal position (16.16); the whole part is the s16 at + 0x12 |
| 0x801E7FE2 / 0x801E985E | s16 | x of P1 / P2 (structure + 0x12). Copies at + 0xDC, + 0x164 and + 0x184 |

- When the round changes (0x801E6679) both appear at x = -352 / +352
  (distance 704) in the 16 rounds measured.
- Nobody moves before ~104 frames from that change, even while holding
  a direction ("Round 1... Fight" intro): 104 to 111 frames with the
  direction already pressed.
- No fixed walls show up: in a single log x goes from -22856 to 18616
  inside the fight. It has to be confirmed in the game whether stages have
  corners; until then the corner reset is not done.
- The game's Practice already resets the position with SELECT ("SELECT BUTTON :
  POSITION RESET"). The port had a reset of its own (commit 1f98ed4) and it was
  removed as a duplicate. Careful: outside Practice the game does not use SELECT, but in
  Practice it does; holding SELECT to open the menu (Hold SELECT option) also resets the
  position there.

## Round and time (W1..W5, R1, R2)

| Address | Type | Content |
|---|---|---|
| 0x801E6679 | u8 | current round (1, 2, ...) |
| 0x801E667C | u8 | time (99..0) |
| 0x801E667D | u8 | fraction of the second |
| 0x801E667E | u8 | rounds won by P1 |
| 0x801E667F | u8 | rounds won by P2 |
| 0x801F43AC / AD | u8 | copy of the rounds won for the scoreboard |

## Information line (bottom strip)

`src/port/sfex_combo.c` uses the game's hit counter (+0x20) and the health
(+0x14) of the one being hit: hits = counter; damage = health before the first hit
minus the current health (0xFF counts as 0). Block damage does not move the
counter, and neither do throws: if health goes down with the counter at 0 and the one
being hit is not blocking (action +0x12 other than 0x16, in that frame and the
previous one) it is shown as 1 hit with that damage; a combo that starts within
60 frames adds the damage of the throw. It is cleared when the round changes (0x801E6679). It works in any
mode and is the same on both sides online.

## Arcade state: continue and GAME OVER
Log of 8 Dec (wins 2, loses to Shadow and does not continue):

| Address | Use |
|---|---|
| 0x801E6670 | module: 1 fight (and the introduction of each fight), 3 continue, 6 ranking / initials |
| 0x801E6671 | step inside the module. In a fight: 1 introduction, 3 round, 4 playing, 5-8 end of round. In the continue: 0-2 entry, 3 countdown, 4 the countdown ran out (GAME OVER), 5 next screen |
| 0x801E6673 | sub-step (counts 0..n inside each step) |
| 0x801E667A | digit of the continue countdown (10 -> 0) |
| 0x801E667B | frames of each digit (120 -> 0; 255 at the end) |

Full game of 8 Dec (beats Shadow, loses twice to Kairi and
continues, reaches Bison II): on continuing, P1's challenger flags
(0x801E6694) go back to 0xC0, "Shadow beaten" (0x08) and "Kairi
scheduled" (0x02) are lost, and the stage goes back to the normal rival; without the port's Bison II
fix, M.Bison would not lead to Bison II. Against Bison II a single
round is fought (0-1 and module 2, ending). At the start of each fight the round changes one frame
before the health goes from the previous fight (53/255) to 200/200.

The port considers the game over (no names, wins, strip or
meter) with module 3 and step >= 4 with the digit at 0, or with module 6. The
continue, the GAME OVER and the ranking share scene 2.

In the demo (attract mode) the ranking comes when the fight ends without
the scene changing and with the characters still valid in RAM (state log
of two demos, 8 Dec). In the demo the module 0x801E6670 is 0 (1 in the
arcade being played), the step stays at 4 and the time at 99 all along. When
the fight ends the health of both (+0x14 of the state block) goes to 0 for about 6 s;
then, already in the ranking, it goes back to 200 with the action at 0x1E and the
scoreboard health bar 0x801F43A0 at 0 (200 during the fight). The port considers the demo
over (no names) when the fight was "alive" (bar != 0 and some
health != 0) and stops being so.

## Mode, scene and fights won (panels)

Savestates F1-F6 (arcade), W/R (versus), V/C/E (practice):

| Address | Values |
|---|---|
| 0x801EEAB0 (mode) | 0 arcade (also the demo and P2's challenge), 1 versus (also VS Bison II from Bonus), 5 practice, 7 options, 9 bonus (Barrel, Excel Break, Satellite Fall), 10 director (Performance), 11 director (Camera Edit / Watch). In MODE SELECT and in Director's menu the value follows the cursor (8 seen on the way to Director). Log of 10 Dec 2026 |
| 0x801DDEBD (scene) | 4 menus and winner screen, 2 continue/ranking, 16 title; in a fight 5 or 10 in the savestates, but not always (a fight is recognized by valid characters outside those three) |

The scene does not change during the fight (nor between rounds) and changes at the
end; the value depends on the fight (log of EXTRA mode: 10->5, 8->4,
6->5, 8->3, 7->2 when losing to the CPU, straight to the continue). A fight
ends at that change with the loser KO'd (health 0xFF) or time 0; the winner is
the one with more rounds (0x801E667E/F).
The port counts the fights ("N WINS" next to P1/P2):
- Versus and VS Bison II (Bonus): the game's own counter, the "00 WIN 04" of
  the character select: 0x801EB0F0 / 0x801EB0F2 (u16, up to 999; added in ARCADE.OVL
  0x801099F8 only in mode 1). It is one for both modes and the game does not clear it
  until it is closed. It is not shown in MODE SELECT: there the mode stays at the last one
  played (1 or 9) until another is chosen, and it is recognized by scene 4 and 0x800D0553 = 0.
- Team Battle is mode 2: not counted.
- Arcade: both the human and the CPU add up; if the CPU wins (the side nobody touches)
  its win is seen during the continue and everything resets on leaving it
  (continuing or game over); also in the title. P2's challenge is also
  mode 0.
- End of the arcade (beating Bison without Bison II pending, beating Bison II or
  losing to Bison II): there is no continue; the ending, the credits (with
  a minigame), GAME OVER and the ranking come. The wins are cleared on leaving
  the winner screen and are not shown (nor the hits strip) until the
  title.
- Backup: if it was not counted at the scene change, it is counted when the
  rounds go back to 0-0.
- Practice and fights with nobody touching the controller (demo): they do not add up and
  the counter is not shown.

## Frame meter (log in Practice, Ryu vs Ken, 7 Dec 2026)

Per player, in its structure (P1 0x801E7FD0, P2 0x801E984C):

| Offset | Content |
|---|---|
| +0x17AA (state +0x12) | Action: 0 standing, 0x02/0x04 walking forward, 0x05 backward, 0x07 before the jump, 0x0A in the air, 0x0C falling, 0x11 getting up / going back to guard, 0x12 normal attack (standing or in the air), 0x13 special, 0x16 blocking, 0x1A knocked down in the air, 0x1B on the ground, 0x1C being hit, 0x21-0x23 Excel activation (37 frames, the game stops) |
| +0x17B9 (state +0x21) | Frame inside the attack (0, 1, 2...); stops during hit stop; bit 0x80 once the projectile has hit |
| +0x73 | Bit 0x08: attack active (bit 0x04 almost always set) |
| +0x05 | Phase of the attack: in normals 1 for the whole attack; in the Hadoken 1 frames 1-6, 2 from 7 (the ball comes out), 3 from 25, 0 at the end (49) |

Ryu: L.PUNCH 3 / 4 / 7 (13 frames, +2 on hit); H.PUNCH 9 / 5 / 18
(31 frames, +6 on hit, +4 on block); jumping heavy kick +3 on hit.
Chains, cancels and Excel (log of 7 Dec, Excel whiffed and on hit):
the action stays at 0x12 / 0x13 without going through 0 and the counter goes back to 0 or 1
with each new attack; the button that activates the Excel shows up as a 1-frame
attack before 0x21. Knockdown: 0x1A 22 frames, 0x1B 13, 0x11 16.

Hit stop: 8 frames with L.PUNCH, 10-11 with heavy attacks. In
specials bit 0x08 of +0x73 always turns on in frames 1-12
(Hadoken), so the meter uses the phase: startup until phase 2 (Hadoken
7), active while phase 2 and the bit coincide. But there are body specials with
the active part in phase 1 (arcade log of 7 Dec: the CPU's rush
active in 12-20, off in 21-22, phase 2 in 23 and another active part in
35-41): frames with the bit in phase 1 are left in doubt and decided when
phase 1 ends (still on when going to phase 2 = charging the
projectile, startup; it turns off earlier or the rival gets stunned = attack).
Phases 3 and 4 of multi-hit specials also have active parts.
Trade: bit 0x08 turns on in the same frame in which the action has already
gone to 0x1C. After a KO (health > 200) the game repeats the ending with the controls
at 0 and the health restored; the round (0x801E6679) changes when the
next one starts. Maniac (mode 10, Kairi's demo that fails): after the Ryuujin
Kyaku the Excel leaves 58 frames between the impact and the next active attack;
with 59 Zangief has already gone from 0x1C to 0x16 (blocks), the hit counter goes back
to 0 and the health to 200 (challenge restarted). In that mode bit 0x04 of +0x73 is
not set. The ball is not in the
players' structures: in savestates H1-H4 (ball near Ryu,
halfway, near Ken, hitting) no position moving with it showed up
outside the GPU drawing lists (0x801EEDxx / 0x801EF5xx).

Since 29 Dec 2026 the drawing is the one from KOF XI United. What decides each thing:

- Hit stop, the flash of a super and the Excel activation are not drawn and do not count.
- The introduction and the READY (module 0x801E6670 = 1 with step 0x801E6671 at 1 to 3) do not count: the poses
  use actions 0x12 and 0x13.
- An attack touched the rival if the rival starts being hit or blocking. If already stunned, only if their
  hit counter goes up (+0x17B8) or there is hit stop: before, an attack that whiffed while the rival
  was recovering from the previous one said HIT.
- With more than four active parts, two are written and how many there are: `ACTIVE 1(1)3.. X9`.
- Online it goes back with the game (`sfex_wide_moment`); `--rollback-test` compares it too. On loading a
  state it starts from zero, also on opening a replay and on coming back from it. TAKE OVER does not touch it.

## Frame by frame log (frame meter)

With `SFEX_STATE_LOG=1` in the environment the port writes `sfex_state_log.bin`
next to the exe during fights: both player structures whole,
round/time and bars, storing only the bytes that change on each frame,
plus each player's buttons. `tools/statelog.py` reads it
(`--off` for extra columns, `--changed A-B` to see what changes between two
frames).

## Arcade progress (savestates A1-A7)

Arcade structure at 0x801E6670 (`gs`), in the RAM of the fights:

| Address | Content |
|---|---|
| 0x801E6686 / 87 (gs+0x16 / +0x17) | Fights won by P1 / P2 = index of the next stage (limit 7; copied to 0x801E7F3C on loading the fight) |
| 0x801E668A | Continues used (0 -> 1 on continuing) |
| 0x801E668E / 0x801E668F | Rounds won in a row (0..5; back to 0 on continuing) |
| 0x801E6694 / 96 (gs+0x24 / +0x26) | Challenger flags of P1 / P2 (see below) |
| 0x801E669C (gs+0x2c) | Flags of the game: bit 2 = human side (0 P1, 1 P2); bit 0x40000 appears on continuing |
| 0x801E66F0..0x801E66F9 | Rival beaten in each stage; the code writes `66F0[gs+0x16] = CPU character` and the new game function sets them to 0 |
| 0x801EEB08+side | Special finishes (raises 0x200 on reaching 2T) |
| 0x801EEB0C+side | "5C" counter (goes up with a 1500 point bonus) |
| 0x801EEB0E+side | "5E" counter |

CPU characters that only appear in arcade: **0x12 Kairi** (savestate
K) and **0x13 Shadowgeist** (savestates shadow/shadow2; the game calls him
SHADOW), both after the 2nd win; **0x1B Bison II** (savestate vs_bison_II; the game's scoreboard says BISON, the panel BISON II to tell him apart). Bosses as CPU: Garuda **0x14**, Sagat **0x1C**, Bison **0x1A** (list of rivals of the savestate after beating Bison). Bonus (ORK-99 satellite and Cycloid of the Excel bonus): the CPU is **0x1D**. Beating
each one sets bit 0x10 / 0x08 / 0x20.

5E counter = Excel activations (in shadow2: 5 after two fights without
losing rounds, threshold 2T = 4 at difficulty 0); with 0x400 missing (without the
finish that gives it) Kairi was not met and Shadowgeist came out.

### Challenger decision (0x80108F40, on winning a fight)

T = table 0x801000D0 [02 03 01 00] indexed by the difficulty
((0x801F51E0 >> 9) & 3). F = the winner's flags.

- 2nd win (if 0x80133170 is true) with !(F&8), 5E counter >= 2T,
  5C >= 2T-1 and F with 0x1C0, or 3rd win with !(F&8), 5E >= 3T and F with 0xC0:
  F |= 0x1001 -> **Shadowgeist**.
- 2nd win (if 0x80133170 is false) or 3rd, with !(F&0x10), 5C >= 2T-1 and F
  with 0x640: F |= 0x1002 -> **Kairi**.
- 7th win (Bison) with !(F&0x20), F&0x18 (beat a challenger) and F with
  0x8C0: F |= 4 -> **Bison II**.

0x1000 = challenger pending; the screen between fights (0x8011960C) consumes it and
sets up the fight. Bits the game removes: 0x40 on losing a round, 0x40|0x80
on a double draw, 0x80 with gs+0x2c & 0x20, 0x800 against character 0x1A;
all to 0 on continuing. 0x100 is set when the player enters, 0x200 with 2T
special finishes, 0x400 with the finish of bit 0x10 at 0x801F4399.

Also, on winning a round against boss Bison (0x1A) without a Super finish
(0x801F4399 & 2) the game removes 0x800 in that same frame (0x80108D64), right
before deciding: Bison II requires beating Bison with a Super finish. If he does not
come out, the decision sets 0x2000 (ending). The copy that survives the change of
module is 0x801F53C8 (flags) and 0x801E7F3C (wins), saved on leaving
the fight (0x8019D390) and restored on loading the next one (0x801048C4).

The option "Secret challengers always" (sfex.secret-challengers) keeps
F |= 0xFC0 and the 5C / 5E counters at 9 during arcade fights on the human
side: the game decides by itself. For Bison II, if after beating Bison
0x2000 is left without 4 / 0x20, it changes it to 4 (Bison II pending).

## Recording and playing back the dummy (src/port/sfex_training.c)

- With PARTNER ACTION = HUMAN the game moves the dummy with port 2. The port
  drives that port with `psx_mod_set_controller_source(1, ...)` (no
  second controller needed; the runtime combines the source with a physical one).
- The source is sampled once per frame, after P1's transform: it is the
  clock of the recording.
- The Practice fight is NOT scene 10 of 0x801DDEBD: the Practice log
  (9 Dec) goes through 4, 9, 5 and 1. The port uses the rule of sfex_wide.c
  (scene other than 2, 4 and 16) plus both healths <= 200.
- Directions stored as forward / back according to P2's side (x at
  structure + 0x12); buttons translated from P1's BUTTON CONFIG to P2's.

## Slowest step of a super's motion (history, next to INPUTS)

Measured with sfex_state_log.bin in Practice with Ryu (10 Dec, ~130 attempts at
Shinkuu Hadouken, Shinkuu Tatsumaki and Shin Shoryuken). A super "came out" if the
rival is frozen for 10 frames or more (the super's pause).

What decides is not the total but each step: the frames between entering one
direction of 236236 / 214214 and entering the next one (the last one, up to the
button). By the slowest step:

| Slowest step | Came out |
|---|---|
| 6-8 | 18 of 23 |
| 9-10 | 21 of 35 |
| 11 or more | 1 of 83 (that 1 is a case with more than 40 frames between steps: another reading) |

The slow step is almost always going back from the first 6 to the second 2 (6 5 4 1 2).
With the total the separation was worse (20 or fewer came out 26 of 32, but there were
supers with 26 and 29 frames in total that came out with every step at 10 or
less). Failures with fast steps have other causes (gauge, buttons
apart, going through up and jumping). src/port/sfex_motion.c: green up to 9,
yellow 10, red from 11.

Other types (measured, not shown):
- Ryu's specials: what counts is the button after the last direction
  (Hadoken up to 8 frames, Shoryuken up to ~11); the first 6 of the Shoryuken
  can last long.
- Charge (Guile): minimum charge 49 frames; Sonic Boom accepts the button up to ~15
  frames after releasing back, Somersault only ~6.
- 360 (Zangief): a turn in 16 frames or fewer comes out, 26-30 does not (no data in
  between); if it ends at up, the button must arrive within ~3 frames or he jumps.

Director (modes 10 and 11): 0x801E6671 is 4 while recording (also
paused) and 15 from when it ends: "WATCH THE REPLAY?", "SAVE?" and the save list.
The scene does not change (5); this is used to hide the meter and the HIT / DMG line there.

## Hit test (1 Jan 2027)

Once per frame, `0x80142D1C`. Everything is spheres (place and radius), and two touch if their distance is less than both radii
together. The port draws them in `sfex_boxes.c`.

Per player, in its structure (P1 0x801E7FD0, P2 0x801E984C):

| Offset | Content |
|---|---|
| +0x24C + 216 x bone | the bone in the world: nine s16 (4096 = 1), and at +20 its place, three s32. 26 bones |
| +0x58 | pointer to the move: byte 0 its number, 3..8 its attack spheres, 9..12 its own body spheres |
| +0x5C, +0x60, +0x64 | lists of this frame: attack, own body spheres, body groups that are off. 3 bytes each: first frame, how many more, which ones (one bit each); FF ends |
| +0x70 | bit 0: which of the two sets of lists; 0x08000000: it has an attack out |
| +0x1E0 | s16: frame of the move |
| +0x17B2 | not 0: it cannot be hit |
| +0x17B7 | not 0: the attack has already hit |

| Address | Content |
|---|---|
| 0x801E4D20, D28, D30 | two pointers each: spheres of the body, of the attacks and the moves' own. 8 bytes: bone, radius, x y z (s16) |
| 0x801D096C | how many spheres each group of the body has: 1 2 2 2 2 3 3 (head, trunk, trunk, arm, arm, leg, leg) |
| 0xFC73FFFF (in the code) | actions, a bit each, in which the arms (groups 3 and 4) do not count |
| 0x801E5F24 | the camera, like a bone. The picture: 800 / distance, middle at 256, 128; the height is 0.625 |
| 0x801EECA8 + 0x10D8 x 0..3 | projectiles: +0 in use, +0x12 +0x16 +0x1A place, +0x68 whose, +0xC2 radius, +0xC4 bit 1 it can hit, +0xC6..+0xCC second sphere, +0xCE..+0xD4 the one against other projectiles |

An attack is also tested at up to four places between the last frame and this one. Throws go by distance.
That both EX games keep it like this was known from the arcade version in
[MARE](https://github.com/tmcleroy/mare); the addresses here are from this game's own code.
