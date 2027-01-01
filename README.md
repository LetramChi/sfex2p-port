# Street Fighter EX2 Plus: native PC port

**Street Fighter EX2 Plus** (PlayStation, USA, `SLUS-01105`) as a PC game. It is not an emulator:
the code on the disc is translated to C and compiled, and the video, sound, controls and saves
belong to the port.

**You need your own disc.** This repo has no game files, and you do not need a PlayStation BIOS.

![A fight in the 16:9 window, with each player's wins and input history at the sides](docs/capturas/pelea.jpg)

| System | Status |
|---|---|
| Windows 10 / 11 (64-bit) | The version people play, and the one testers get |
| Linux | Builds and is used for development tests; there is no package |
| macOS | Not tested |

**Highlights:** [online play](#online-play) with a 6-letter code and FT3 / FT5 / FT10 sets ·
[full, sharp picture](#picture) · [frame meter and hit boxes](#training) · [replays with rewind](#replays) ·
[Japanese and arcade content](#content) · no loading screens

**Want to play?** [Get the package](#play) or, if there is none yet, [build it yourself](#build) step by step.

## Features

### Online play

Two people in the same house or in different countries, with rollback
([GekkoNet](https://github.com/HeatXD/GekkoNet)). No account and no ports to open. **It is still being tested.**

1. One player opens **F1 > NETPLAY > Create a room**. The 6-letter code is copied: send it to the other player.
2. The other one chooses **Join with a code** and types or pastes it.
3. The menu shows what is left to do, step by step, and **opens by itself when your rival arrives** (in the
   middle of a fight it only tells you, and opens when the fight ends).
4. When both choose **READY**, the match starts in MODE SELECT and P1 picks the mode.
5. Leaving the match takes both back to the room, ready for another one with the same code.

![Left, the room with its code and an FT3 set; right, with the rival already in](docs/capturas/salas.jpg)

- **Sets:** P1 can choose FT3, FT5 or FT10 in *Match set*. VERSUS fights count, the side panels show how many
  wins are left, and when the set ends both go back to the room with the result.
- **Names:** the panels show each player's name, wins and inputs on both PCs.
- **Input delay** adjusts itself to the ping, or you can set it by hand.
- **F3** shows FPS, ping, delay and rollback.
- Picture, sound and control settings can be different on each PC. Everything is unlocked online for both.
- Both need the same version of the port. With a strict router the game looks for a way through; if both
  routers are strict and neither opens the port, it cannot connect, and it tells you.

![The same online fight, seen by P1 and by P2](docs/capturas/enlinea.jpg)

*The same fight on both sides.* How it works: [NETPLAY_GEKKONET.md](docs/NETPLAY_GEKKONET.md).

### As a PC game

- The `.exe` goes straight into the game, with no loading screens. The first time it asks for your disc and
  copies the files; after that the disc image is no longer needed.
- Progress saves and loads by itself, with a backup copy. You can bring it from an emulator's memory card
  (`.mcd`, `.mcr` or `.mcs`) and take it back.
- Portable: saves, settings and controls stay in the game folder.
- Restarting the game is instant and does not close the window.
- Save states, with quick save and quick load.

### Picture

- **Full picture, as in the arcade.** On PlayStation the game does not draw the top 12 lines and leaves a
  black band. The port draws them. It also keeps the picture's own proportions instead of stretching it to 4:3
  (which makes it about 5% taller). It is always on.

![The same frame as on PlayStation, with the black band, and in the port](docs/capturas/comparativo.jpg)

*The same frame. The PlayStation picture was made with the port, at the console's resolution and without those lines.*

- 16:9 window with side panels (character or player name, wins and input history), or classic 4:3.
- Three ready-made styles: *Faithful* (like the console), *Best* (smooth and detailed) and *Modern*, the default
  (4x, sharp 2D and stable 3D).
- Or each setting on its own: internal resolution, 3D correction (PGXP), antialiasing, distant textures, glow,
  scanlines and CRT TV. They are in the F1 menu and apply at once, without restarting.
- On laptops with two graphics cards you choose which one to use (*Graphics card*: Auto, Integrated or Dedicated).

![The same frame with Faithful, Best, Modern and the CRT filter with scanlines](docs/capturas/estilos.jpg)

*The same frame in the three styles, and Modern with the CRT filter and scanlines.*

![F1 menu, video page](docs/capturas/menu.jpg)

### Controls

- Low latency: the buttons are read right before each frame is computed, and the picture is shown as soon as it
  is ready. On one laptop we measured 2.4 ms from reading the controller to the port handing over the picture (this does not
  include the controller, the game itself or the screen).
- Each player chooses a device and buttons. *Quick remap* assigns the six attacks in order, and *Test
  controller* shows on an arcade panel what the game receives.
- Controllers can be plugged in and out while you play, and a message tells you.

![Left, Test controller; right, the replay list](docs/capturas/menus.jpg)

### Content

- Every character and mode available from the start. You can turn it off to unlock them by playing.

![Character select, with everyone available](docs/capturas/personajes.jpg)

- From the Japanese version: the blood, the voice in Sagat's Tiger Genocide and the Shadowgeist stage that the
  American one removed.
- From the arcade: Shadowgeist's clones in his Meteor Combo.
- Secret challengers every time, optional: Shadowgeist, Kairi and Bison II appear without meeting their conditions.
- Director: each recording goes to its own file, 7 per slot. The memory card no longer fills up.

![Fight against Bison II](docs/capturas/bison2.jpg)

### Training

- Frame meter (turn it on in the menu): startup, active, recovery and total of each move, multi-hit moves in
  parts, like `3(4)2`, and the advantage: light blue if it is yours, red if it is not. It also works while
  stepping through a replay frame by frame and with a recorded opponent.
- Hit boxes (turn them on in the menu), read where the game reads them: blue, where a fighter can be hit; red, an
  attack; orange, a projectile.
- Hits, damage and percentage of each player's last combo.
- Input history with arcade names (LP MP HP LK MK HK) or PlayStation symbols.
- Record the opponent in Practice, up to 60 seconds, and play it back once or in a loop.
- Practice on any of the 19 stages.

![Frame meter](docs/capturas/medidor.jpg)

![Hit boxes](docs/capturas/cajas.jpg)

### Replays

- Records your Arcade, Versus, Practice, Director and VS Bison II fights by itself, and keeps the last 50. It is
  off by default: F1 menu > REPLAYS > Save replays.
- **Rewind**: hold left and the fight goes back, all the way to the start if you want. One tap is one frame back.
- Pause, frame advance, speed from 1/4x to 4x and round skip.
- **TAKE OVER**: take control of one player in the middle of a replay. L3 or F8 goes back to that moment to try
  again, as many times as you want.
- They can be shared with other players who have the same version.

## Play

The easy way is the ready-made package, with nothing to build:

1. Look for `SFEX2Plus-...-windows-x64.zip` in [Releases](https://github.com/LetramChi/sfex2p-port/releases).
2. Unzip the folder wherever you like.
3. Open `Street_Fighter_EX2_Plus.exe`. If Windows shows "Windows protected your PC", press *More info* and
   then *Run anyway*: the `.exe` is not signed.
4. Choose your disc: a `.cue` with its `.bin`, or a `.chd`. About 420 MB are copied, only once.

Some antivirus programs may block it by mistake, as they do with new programs that few people have. Do not turn your
antivirus off for it: first check that your zip is the one published here. The release page shows its `sha256`, and in
PowerShell this says what yours is:

```
Get-FileHash SFEX2Plus-v0.1.0-windows-x64.zip
```

If they are not the same, delete it. If they are, and it is still blocked, [tell us](https://github.com/LetramChi/sfex2p-port/issues)
the name of the detection, or [build it](#build) yourself.

The full manual is inside the package: [README.txt](packaging/README.txt) (English) and
[LEEME.txt](packaging/LEEME.txt) (Spanish).

### Keys

| Key | What it does |
|---|---|
| F1, or SELECT + START on the controller | Menu: options, controls, replays, online play, restart and quit |
| Esc | Quit (asks first) |
| F11 or Alt+Enter | Full screen |
| F5 / Shift+F5 / F7 | Save state / load it / see the states |
| Tab / F9 | Fast forward: hold / toggle |
| F3 | FPS; online, also ping, delay and rollback |
| F6 | Screen filter (scanlines or CRT) |
| F8 (L3) | After a TAKE OVER: go back to the moment you took control |
| F4 / F2 (L3 / R3) | In Practice: record the opponent / play it back |

The full list is in the menu, in SYSTEM > Keyboard shortcuts.

Default keyboard for player 1; you can change it in the menu, in CONTROLS:

| Arrows | Z | A | W | X | S | R | Enter | Right Shift |
|---|---|---|---|---|---|---|---|---|
| Move | LP | MP | HP | LK | MK | HK | START | SELECT |

## Build

### Windows, step by step

> **Do not use *Code > Download ZIP*.** That file leaves out parts the build needs. Follow step 2 instead.

You need your own copy of **Street Fighter EX2 Plus (USA)**, as a `.cue` with its `.bin` files next to it (a `.chd` is
only for playing), a few GB of free space and an internet connection.

1. **Install [MSYS2](https://www.msys2.org)** in its default folder, `C:\msys64`. Close the window it opens at the
   end: you do not have to type anything there.
2. **Get the project.** Install [GitHub Desktop](https://desktop.github.com). Then, on this page, choose
   *Code > Open with GitHub Desktop* and press *Clone*.
3. **Open PowerShell in the project folder.** In GitHub Desktop, *Repository > Show in Explorer*. Click the
   address bar of that window, type `powershell` and press Enter.
4. **Build.** Paste this, with the path to your `.cue` between the quotes:

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\build.ps1 -Disc "D:\PS1\Street Fighter EX2 Plus (USA).cue"
   ```

   To get that path, Shift + right-click your `.cue` and choose *Copy as path*: it comes with the quotes. The first
   time it downloads the tools and can take a good while. It is ready when it says `Done`.
5. **Play.** Open `build-release\Street_Fighter_EX2_Plus.exe`.

The same package as in Releases is left in `dist\`, to take it to another PC.

**To update:** close the game, press *Fetch origin* and *Pull origin* in GitHub Desktop, and repeat steps 3 and 4.

| If you see | What to do |
|---|---|
| `command not found` | You are in the MSYS2 window. Use PowerShell (step 3) |
| `running scripts is disabled on this system` | Use the whole command of step 4, with `-ExecutionPolicy Bypass` |
| `not a git repository` | The folder came from *Download ZIP*. Delete it and do step 2 |
| `MSYS2 not found` | Install it in `C:\msys64`, or add `-Msys` with its folder |
| `The disc does not exist` | Check the path of the `.cue`, and that it is between quotes |
| `the disc is ..., expected ...` | It is another version of the game: it has to be the American one, `SLUS-01105` |

Anything else: send a screenshot of the last lines in PowerShell.

### Linux

```bash
git clone https://github.com/LetramChi/sfex2p-port.git
cd sfex2p-port
./build.sh "/path/to/Street Fighter EX2 Plus (USA).cue"
```

What to install first, options and more problems: [docs/BUILDING.md](docs/BUILDING.md).

## How it is made

The starting point was [psxrecomp](https://github.com/mstan/psxrecomp), which translates PS1 games to C.
Today it is used only for that: translating the game from your disc, once, when you build. Everything that runs
belongs to the port: the core that replaces the BIOS, memory and timing, the 3D math, drawing, sound, disc
reading, controls, saves, replays and options. Some parts began as psxrecomp code and keep its license. The
whole path is in [docs/NATIVE.md](docs/NATIVE.md).

| Folder | What is in it |
|---|---|
| `src/port/` | The port |
| `src/game/` | What the translated code includes |
| `src/menu/` | The F1 menu and the control files |
| `src/net/` | Online play: rooms by code, encrypted connection and rollback |
| `server/` | The code server (Cloudflare) |
| `aot/`, `seeds/`, `symbols.toml`, `game.toml` | What the translator needs |
| `assets/` | The icon |
| `patches/` | Our own change to the translator |
| `packaging/` | Texts for the tester package |
| `tools/` | Packaging, images, tests and research on the game |
| `psxrecomp/`, `third_party/` | Submodules: the translator and GekkoNet |

`python tools/imagenes/extraer.py` takes every image out of your disc, sorted, and builds
`imagenes/index.html` to see them in the browser.

**Documents**

| Document | What it is about |
|---|---|
| [NATIVE.md](docs/NATIVE.md) | The way to a game without psxrecomp: what was done, step by step |
| [ROADMAP.md](docs/ROADMAP.md) | What comes next |
| [BUILDING.md](docs/BUILDING.md) | Building and making the package |
| [MENU.md](docs/MENU.md) | Menu, keys and options |
| [NETPLAY_GEKKONET.md](docs/NETPLAY_GEKKONET.md) | Online play: how to use it, how it works and how it is tested |
| [US_VS_JP.md](docs/US_VS_JP.md) | Differences between the American and Japanese versions |
| [RAM_MAP.md](docs/RAM_MAP.md) | Map of the game's memory |
| [MAINTENANCE.md](docs/MAINTENANCE.md) | Submodules and patches |

## If something goes wrong

Tell us what you were doing and attach these files from the game folder: `sfex_port.log` and
`sfex_port.old.log`. If the game closed by itself, also `sfex_crash.txt`; if it froze, `sfex_freeze.txt`.
For online problems, send the logs from both PCs.

## Licenses

- Street Fighter EX2 Plus belongs to Capcom and Arika. This project is not related to them, and none of these licenses
  gives rights over the original game.
- psxrecomp: PolyForm Noncommercial 1.0.0 with [additional permissions](https://github.com/mstan/psxrecomp/blob/master/PERMISSIONS.md).
  **The port has to be free.** `src/port/sfex_host.cpp` came from its `main.cpp` and has the same license.
- `src/menu` (from recomp-ui) and imgui: MIT, with their license next to them.
- `src/net/room` and `server/sfex2p-match` (rooms by code): AGPL-3.0, with [permission](src/net/room/NOTICE.md) to be part of
  this port. Based on KOF XI United by LetramChi and contributors, https://github.com/LetramChi/kofxi-united.
- GekkoNet: BSD-2-Clause. Monocypher (encryption for online play): BSD-2-Clause or CC0.
