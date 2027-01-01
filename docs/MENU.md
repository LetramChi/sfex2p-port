# The game menu (F1)

Since 21 Dec 2026 it uses the **format shared by the ports** (zn-fighters, KOF XI
Atomiswave and KOF XI PS2; measurements in `docs/menu.md` of the PS2 port): a panel in the
middle, actions and categories on the left, options on the right. Before that it was
a side panel with tabs (8 Dec 2026).

Code, in `src/menu/`: `psx_menu_panel.cpp`
(drawing and mouse), `psx_menu_font.h` (5 x 8 pixel letters, made for the
ports), `psx_menu_provider.cpp` (options and navigation), `psx_menu_controls.cpp`
(controls).

## Measurements

- Always inside the game's picture: it never covers the side panels (1 Jan 2027).
- Panel of 620 x 310 units (down to 490 wide, so that the letters stay large), at the
  largest whole scale that fits in 88% of the height and in the width of the picture: 2 at 720p, 3 at
  1080p, 4 at 1440p. Lines of 16; left column of 115. At 490 a line of an option has room for 52 letters.
- Around it, the game darkened to half; the side panels stay as they are.

## Colors (from the arcade poster; in `psx_menu_panel.h`)

| Use | Color |
|---|---|
| Panel background | #120D1A |
| Top border and mark of the chosen option | #E8452E |
| Category bar: with focus / without it | #A82E20 / #5C1E18 |
| Titles, chosen value and messages | #FFA046 |
| Bar of the chosen option | #322442 |
| Text / secondary / disabled | #E2E5EC / #9A96AA / #564E68 |
| RESTART | #78C8FF |

## Keys

| | Keyboard | Controller | Mouse |
|---|---|---|---|
| Open / close | F1 | PS / Guide, and the Menu button one; START closes | |
| Move | Up / Down | d-pad, left stick | pointer, wheel |
| Open category, change value | Right, Enter | Right, ✕ | left button |
| Previous value; go back if the line has no value | Left | Left | |
| Back / close | Esc, Backspace | ○ | right button |
| Another category | Q / E, Page Up / Page Down, Tab | L1 / R1, L2 / R2 | |

It opens again where it was closed if the focus was on the options; if not, on
RESUME.

**Menu button** (CONTROLS): PS / Guide only, SELECT + START (default) or Hold
SELECT (1 second, as before). PS / Guide always opens it. With SELECT + START, the
game gets each one separately with 80 ms of delay, and neither if they are pressed together
(`chord_filter` in `sfex_port.c`); with another button pressed nothing is touched, so
START + attack and the L1+L2+R1+R2+START+SELECT reset stay the same.

## F keys in use

| Key | What it does |
|---|---|
| F1 | Menu |
| F2 / F4 | Practice: play back / record the dummy (R3 / L3). F4 also records in the KOF XI Atomiswave port |
| F3 | Show FPS; online, also ping, delay and rollback |
| F5 / Shift+F5 | Quick save / quick load a state |
| F6 | Screen filter: the last one chosen, or none (it is saved) |
| F7 | States |
| F9 | Fast forward |
| F11 | Full screen / window (also Alt+Enter) |
| F8 | After a TAKE OVER in a replay: go back to where control was taken (L3) |
| F10, F12 | Free |

## Sections (format shared by the ports, 13 Dec 2026)

The same tabs in the same order as the menu of the KOF XI PS2 port
(shared); what only this port has goes in its own tab or at the end:

On the left, above RESTART GAME, **NEW: V0.2.0** appears only when there is a newer release (`sfex_update.c`): it opens
its page in the browser.

| Tab | What it has |
|---|---|
| VIDEO | Picture preset; **PICTURE**: Internal resolution, Texture filter, 3D correction, Antialiasing, Screen filter, Distant textures, Glow, Dithering, Smooth scaling; **WINDOW**: Fullscreen, Shape (16:9 / 4:3), Window size, VSync |
| ON-SCREEN INFO | Input history, Button style, Hits and damage, Notifications |
| TRAINING | Frame meter, Hit boxes, Practice: record dummy (+ Max recording), Practice stage |
| GAME | Everything unlocked, Secret challengers |
| CONTROLS | Player, Device, Quick remap, Test controller, Menu button, Controller 1 port; **BUTTONS**: one line per button and Reset this device |
| SYSTEM | Volume, Audio buffer, Low latency input, Graphics card (Windows only, sfex_card.h), Pause while this menu is open, Save log, Tell about new versions (Windows only); **KEYBOARD SHORTCUTS** |
| REPLAYS | Only in this port: Save replays, Stop replay (only while one is running) and the list, 10 per page |
| NETPLAY | Create room, Join with a code, Your name, Input delay, Max rollback. With a room open: the code, Match set (No set, FT3, FT5, FT10; P1 chooses it) and Close the room. With a rival: READY, Match set, the rival, Ping, Input delay and leave; below, the steps left and how the last set ended; the menu opens there by itself when a match ends (`psx_menu_netplay.cpp`) |

When a controller is plugged in or out, "P1 controller connected" or "P1 controller disconnected" shows (same for P2),
also with the menu open. With Notifications on IMPORTANT ONLY just the disconnection one stays.

RESUME, RESTART GAME and QUIT GAME are in the left column; the
last two ask once ("REALLY QUIT?"). What goes where, and the order, is in a single
table, `kPlaces` in `psx_menu_provider.cpp`.

**A single level (29 Dec 2026)**: no option is inside another. What used to be folders (CRT filter,
Image filtering, PGXP, Change buttons, Hotkeys, and the ADVANCED tab) are lines of their category under a
title, as in KOF XI United. The title cannot be chosen, and stays visible with the first line it heads.

## What applies at once (29 Dec 2026)

All of VIDEO, including the window shape and the presets, plus Low latency input and Audio buffer. It is saved to
settings.toml and the main thread reads it again and applies it (`settings_now` in `sfex_host.cpp`). With the game
paused the picture is put together again with Screen filter, Antialiasing, Glow and Smooth scaling; what changes the
drawing (Texture filter, 3D correction, Distant textures, Dithering) shows when the game goes on. Picture settings can
also be changed online.

Only these wait:

| Option | What it needs | Why |
|---|---|---|
| Graphics card | close and open the game | Windows chooses it when the program opens |
| Save log | the next time it is opened | the file is opened first |
| Everything unlocked, Secret challengers | RESTART GAME | they change the game from the start |

Settings that were joined (an older settings.toml is still understood):

- Scanlines + Scanline strength + Screen model -> **Screen filter**. Screen model did nothing: it was only
  written to the log. CRT TV adds red, green and blue stripes (and does not use FXAA, which would erase them).
- Texture mipmaps + Anisotropic -> **Distant textures** (Console / Standard = 4x / High = 16x).
- PGXP vertex correction + Perspective-correct textures -> **3D correction**.

## psxrecomp settings that are not shown (22 Dec 2026)

They do not exist in this port: a value saved before is ignored, and the one in the
code counts (`src/port/sfex_settings.cpp` and `sfex_host.cpp`).

- Do not apply: PS1 mouse, JogCon, analog anti-deadzone, movie filters
  (the disc has no movies, only music and voices in STR/*.XA).
- Change how the game runs (replays, online): Projection scale, PGXP precise
  culling, BIOS kernel HLE and Keep BIOS intro.
- No use for the player: Skip BIOS boot animation (always on),
  memory card folder (always `saves`).
- Too technical: the other PGXP ones (tolerance,
  position fallback, projection, depth buffer and its threshold, color, seam, CPU),
  Texture window batching, Accurate blending, Post shader, Supersample and the
  dynamic resolution limits.
- Enhanced audio: it only worked without music, so it could not be noticed in fights.
- Renderer: only with `--renderer software` or `renderer = "software"` in settings.toml
  (the panels and the picture need OpenGL).
- SELECT + R3 / R1 / L1 start
  unassigned (SELECT belongs to the game and the menu). They can be assigned in config.ini.
- Disc changes only show in games with several discs.

## Always on (22 Dec 2026)

By design they are always active, with no option in the menu or in the
launcher. In `src/port/sfex_options.cpp`, `fixed` (the whole feature) or an option without
a name (fixed); whatever the player had saved is ignored.

- Skip loading screens, Auto save and load.
- Full picture, Arcade proportions.
- Blood from the Japanese version, Tiger Genocide, Shadowgeist's stage and clones.
- Loading note, Exit confirmation.

To make one an option again, remove its `built_in` line; with
`default_enabled = false` it is also off (to look for a bug). PGXP is still
an option, and so is **Everything unlocked** (22 Dec 2026): it starts
on and can be turned off to unlock things by playing (after a restart). The automatic
save does not write what it forces; saving by hand from MEMORY CARD with
the option on does leave it in the file.

Options that start off (22 Dec 2026): **Save replays** (REPLAYS) and
**Practice: record dummy** (TRAINING: Off / Play once / Loop). They apply at
once, without a restart. The replay list always works: Save replays
only decides whether fights are recorded, from the next one on.

## Controls

Same format as the other ports: a single page for both players.

- **Player** (◀ ▶): whose lines are below.
- **Device** (◀ ▶ or ✕): keyboard, each connected controller, or none; saved
  as in the launcher.
- **BUTTONS**: one row per button (□ ✕ ○ △ L1 L2 R1 R2, directions,
  START, SELECT) with the game's action (BUTTON CONFIG) and the physical button, and at the
  end **Reset this device** (asks for a second press).
- **Quick remap** and **Test controller**, for the chosen player.
- Remapping a row: ✕ and press the new button; 5 s with nothing = the
  previous one stays. If the button was already in another row, they swap.
- Quick remap: arcade panel, the 6 attacks in order (LP MP HP LK MK HK); green
  assigned, orange the next one with its countdown, gray pending. Esc to stop.
- Test controller: arcade panel (stick, 6 attacks, L1, L2, SELECT, START) that
  lights up with what the game receives after the mapping; last button and direction
  in numeric notation. Hold ○ for 1 s to go back.
- Files: keyboard in keybinds.ini, controllers in input.ini [mapping.<guid>]; the
  runtime loads them again at once.

## Replays

Newest first, 10 per page ("Page 1 / 3" next to the title). On a fight
◀ ▶ changes the page (◀ on the first one goes back to the left column) and ✕
plays it. The length goes on the right, like the value of an option.

While watching one: START / Space / Enter pauses; right, one frame; left, one frame back, and held down it
rewinds at 2x (after 2.5 s, at 4x); up / down, speed; R1 / N, next round; L1 / L2 (1 / 2), TAKE OVER;
triangle / Backspace, to the list. When left is released it goes on running or paused, as it was.

**How it rewinds** (`sfex_rollback.c`, "rewinding a replay"): it saves a point every 15 frames with the same thing the
game uses online; to go to a frame it loads the point before it and plays up to there, without showing it, with the buttons from
the tape. Panels, meter, hits and wins go back with it (`sfex_wide_look_*`). It uses 1 to 1.5 MB per second of
fight, up to 192 MB: after that it drops one of every two old points. It is freed at the end. The log says how many
points it saved and how long each trip took. Test: `--replay fight.psxrpl --rewind-test`, which goes back several times (once
to the very start) and has to end `in_sync`.

## Restart game in the same window (24 Dec 2026)

- At start the freshly turned on game is kept in memory (315 KB) and RESTART GAME
  goes back to that moment: same process, same window, no wait (src/port/sfex_restart.c).
  Before that it saves pending progress and
  closes the current replay, and afterwards it loads the progress again.
- The program is launched again (the window closes and opens) only if there is a change marked
  RESTART, while watching a replay, or if the game was opened from a replay or a
  state.
