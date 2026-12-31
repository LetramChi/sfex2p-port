# Towards a PC game without psxrecomp

LetramChi's goal (22 Dec 2026): as close as possible to a PC game, or all the way there, without
psxrecomp. One stage at a time, with the game working at the end of each one.

| Stage | What changes | Status |
|---|---|---|
| 1. Own saves | Progress in files, without a memory card | Tested by LetramChi: imports the card, one file for each Director |
| 2. Extracted data | The first start takes the files out of the disc to data/ | Done; tested in the game on Linux (with and without the image); and by LetramChi: music, voices, replays and starting without the disc |
| 3. Direct loading | Reading those files without simulating the CD reader | Done: files and music |
| 4. No BIOS | The BIOS functions the game uses, rewritten in C | Done; LetramChi on Windows: start, sound and Director saves fine |
| 5. Compiled code | The whole game in C from the start, overlays included | Done; LetramChi on Windows: Director, clones and memory card fine |
| 6. Own controls, sound and video | Replacing the imitated console; video is the hardest part | Done (25 Dec 2026): the executable uses nothing from psxrecomp. LetramChi still has to test the last three deliveries on Windows |
| 7. Decompilation | Readable, matching C; 999 known functions in the executable | |

Since stage 6 there is no psxrecomp in the game (there is in generating the code,
until stage 7). Netplay: psxrecomp's depends on its console; GekkoNet fits
this goal better. LetramChi (23 Dec 2026): first the game without
psxrecomp; netplay is looked at when that is ready. License: PolyForm Noncommercial while any of its code remains.

## Stage 1: own saves (src/port/sfex_saves.cpp)

- `saves/progress.mcs` (BASLUS-01105SYSTEM) and `saves/director1..7.mcs`
  (BASLUS-01105DATA1..7, from Director and Bonus). `.mcs` = a 128-byte directory
  entry + 8 KB blocks: the common format of a single PS1 save.
- The game still sees two cards, built in memory on opening; when saving, only
  the file that changed is written.
- Slot 2 (23 Dec 2026): `saves/progress2.mcs` and `saves/director8..14.mcs`. Inside
  they have the same names as those of slot 1 (the game uses "bu10:" instead of
  "bu00:"). The automatic one is always slot 1; slot 2 is saved and loaded by hand. With
  slot 2's progress loaded, the automatic save stops (message "Slot 2 loaded:
  auto save is off") so as not to overwrite slot 1's, until slot 1 is loaded or saved or the
  game is opened again. What is imported goes to slot 1.
- Deleting a `directorN.mcs` with the game closed leaves that space as NO DATA; the
  others do not move. They are not renamed to change places: the number is also
  inside.
- On opening, the `.mcd` / `.mcr` / `.mc` cards and the `.mcs` files with another name
  in saves/ that hold data from this game are imported and moved, untouched, to
  saves/imported/. What was replaced stays in saves/backup/. That is also how the previous
  card1.mcd moves over. A card chosen in the launcher outside saves/ is
  copied only if there is no progress yet, and it is not moved.
- To go back to an earlier version of the port: copy saves/imported/card1.mcd to
  saves/ (with the progress from that moment).
- Director (src/port/sfex_director.c): each save takes 5 blocks and a
  card has 15, so only 2 of the 7 of each slot fit in it. They do not go in the card:
  the port answers firstfile (exists or not) / open / lseek / read / write / close for BASLUS-01105DATA1..7
  and the game's space count (fewer than 11 blocks used) always passes. They are
  the first files that did not go through the BIOS. Online and in a
  replay the core answers (stage 4), on the card. For an emulator 2 fit per card.
- Saving progress from the game (MEMORY CARD): the game writes 64 sectors
  or more; the file is written once, when it finishes (memcard_service, 20
  quiet frames), and meanwhile it runs at Fast loading speed (x8).
  The log says how long it took ("guardado desde el juego en N ms"). Tested by
  LetramChi before this change: more than 6 seconds.
- Invalid file: it goes to saves/backup/ and the .bak is used.

## Stage 2: extracted data (src/port/sfex_data.cpp, patch 0021)

- `data/` sits next to `saves/`: `files/` (the 384 files with their names),
  `disc.bin` (sectors that belong to no file) and `disc.map` (the index, in
  text). About 420 MB, almost all of it music and voices (STR/*.XA).
- The copy starts in the background as soon as the launcher accepts the disc, without
  waiting for Play (LetramChi's idea); without a launcher, on the first-time screen. If it
  finishes before Play it is already used; if not, that time the game is played from the image and
  it goes on copying more slowly. Choosing another disc cuts the copy and starts another. At the end everything is read again and compared with the image (SHA-256);
  `disc.map` is written only if it is identical.
- If it is closed before that, there is no space or a `data/` file is missing, there is no valid
  index: it goes on with the image and copies again. Without an image, it asks for one.
- If the image is there and changed (size or date), it is copied again.
- Each sector is rebuilt bit by bit (header, EDC and ECC are computed), so
  mods, replays and netplay see the same disc: you can play with someone
  using .cue/.bin or .chd. With `--disc` or when joining an online match the
  requested image is used.
- `data/` is content from the game: not for the repo nor for the portable version.
- The game still reads through the imitated CD reader: that is stage 3.
- Editing a file in `data/` changes the game, but it is no longer the same disc:
  replays and netplay with others stop matching.
- Bench (22 Dec 2026): a disc built with the 379 US files in place and made-up
  XA; the same on Linux and on Windows (wine).

### Without a launcher (LetramChi's request; 23 Dec 2026)

The .exe goes straight into the game (src/port/sfex_setup.cpp, patch 0024). If the
`data/` files are missing, a screen of our own comes first, which:

- asks for the disc image (button, or drop it on the window) if it does not know it, and
  says why the chosen one is no good;
- copies showing the progress, checks and goes into the game. Cancel closes it;
- if it cannot copy (no space, odd disc), says why and lets you play
  from the image.

It works with mouse, keyboard or controller. With `--no-launcher` or `--disc` (tests,
RESTART GAME) it does not show. The launcher is still in F1 > LAUNCHER and with `--launcher`; the
saved option "Skip launcher" no longer counts. All it has left is: Renderer (OpenGL or
Software) and online play (until GekkoNet).

On coming back from the launcher to a game, the panels covered the game: sfex_hud_gl.c
was still using the textures of the previous window. Fixed.

## Cleanup: what was removed from psxrecomp (22 Dec 2026)

CMakeLists.txt (SFEX_SLIM_OUT) takes out of the build 14 files this game does not use
and src/port/sfex_slim.c answers the minimum that others ask of them: debug
server and histories, overlay compiler, virtual reality, PS1 video
(MDEC) and its HD version, HD textures and text translation.

- psxrecomp was building the port in development mode: it wrote down each memory write
  of the game in histories of hundreds of MB. Now PSX_HAS_TCP_DEBUG and
  PSX_HAS_DIAGNOSTIC_RINGS are 0. In a fight, on Linux: from 748 to 344 MB.
- MDEC: neither the executable nor the overlays touch 0x1F801820/4. Its section in
  savestates and replays is kept byte for byte: a state from the previous
  version opens and goes on.
- A saved configuration naming the removed packages is ignored without an error.
- Interpreted code in an Arcade fight: 1.2% of the instructions (a figure
  for stage 5).
- Left for later: netplay and lobby (on moving to GekkoNet), launcher and
  the mod system.
- Tests without the original disc: tools/prueba/README.md.

### Second cleanup (23 Dec 2026)

- Another 26 files out (6,300 lines): overlay capture, remaining development
  traces, commands by file, mouse, JogCon wheel, 8 MB of RAM and leftovers of virtual reality.
  Their replacements go in sfex_slim.c.
- Enhanced audio (second mixer): LetramChi removed it the same day.
- Vulkan (5,400 lines) with PSX_ENABLE_VULKAN=OFF. OpenGL and software stay; a
  saved configuration with Vulkan opens in OpenGL.
- Rewinding during the game (F8), with PSX_REWIND=OFF and patch 0023, which leaves it
  off even if it was saved as active. The code in psx_rewind.c stays:
  the measurement in sfex_netbench.c hangs from it, and it will be used for GekkoNet.
  Going back inside a replay is something else and stays.
- The execution identity does not change: savestates and replays still open.
- The launcher files for other consoles leave together with the launcher: its
  code uses more than 30 of their functions.

## Stage 3: without a CD reader (src/port/sfex_cd.c, patch 0022)

- Everything the game does with the CD goes through its routine 0x80144F98, once per
  frame. It is made again in C: it copies the files to the RAM in one go and
  decodes the music and the voices (XA), which enter the SPU where they used to.
- The simulated reader stays only for a file that could not be copied (backup,
  never seen).
- Before, online and while recording or watching a replay, loading used the
  reader's timing. Now it is always direct.
- Nothing is kept outside the game's RAM. A 4-byte mark (MARK) says that
  the port handles the CD; a state that does not have it is adopted.
  An earlier savestate, on the other hand, is adopted: the music goes on where it was.
- **Do not touch psxrecomp's `spu.c` or `cdrom.c`**: they are part of the "execution
  identity" (Street_Fighter_EX2_Plus.execution.json). If they change, all earlier
  savestates and replays stop opening. The same goes for gte.cpp, pgxp.cpp and
  the others on that list. That is why patch 0022 goes in iso_reader_c.cpp. `spu.c` is no
  longer compiled (stage 6), but the identity is still computed with the file
  (same for `cdrom.c`, `sio.c` and `gpu.c`).
- Checked (22 Dec 2026): decoder equal to psxrecomp's in 16,000 sectors;
  the routine against the original in an emulator (tools/prueba/cd_contra_original.py),
  108,600 frames: the same except that the end of the track is noticed one frame earlier, and
  pausing right at that end, which repeats one second.

## Stage 4: without a BIOS (src/port/sfex_kernel.c, patch 0025; 23 Dec 2026)

- The port no longer brings OpenBIOS nor accepts Sony's. Our own core reads
  SLUS_011.05 from `data/`, puts it in the RAM and jumps to its start: the game is on
  screen in a quarter of a second (before, several).
- It answers what the game asks for: interrupts, threads, events, controllers (read at each
  VBlank through the simulated serial port) and memory card (against memcard.c, with the notice at the
  next VBlank). It was made by looking at the code of OpenBIOS (MIT, license in licenses/).
- All its state lives in the game's RAM (0x500-0x7FFF), so savestates,
  replays and rollback save it with nothing extra.
- A call it does not know is written once to the log ("sfex: nucleo: llamada ...
  sin hacer") and returns 0. None came up in the tests.
- sfex_kernel_dispatch.c is the dispatcher psxrecomp generates for a BIOS, without
  the BIOS table. **When updating psxrecomp it has to be compared with the new one**
  (recompiler, generation of the OpenBIOS dispatch).
- **If the core's behavior changes, raise SFEX_KERNEL_ID** (the 0x53464B31 in
  sfex_kernel.h): sfex_kernel.c is not part of the execution identity, and that number
  is what prevents opening a state or a replay made with another core.
- The execution identity changed: earlier savestates and replays do not
  open. Progress and Director do. States now go to saves/states/
  (the old ones stay, untouched, in saves/openbios/ or saves/scph1001/).
- Gone: the launcher's BIOS row, `-Bios` in build.ps1 and the bios/ folder.

## Stage 5: all the code compiled (aot/overlays.json; 23 Dec 2026)

- The game's executable was already translated to C; the 86 modules it loads from the disc
  (characters, menus, stages, Director...) were interpreted. Now
  `psxrecomp_cli.py generate` reads them from the disc and translates them too
  (tools/aot_overlay_pipeline.py, `static`), and they go inside the .exe.
- aot/overlays.json says each file and where it is loaded, always fixed: player 1
  0x8002C000, player 2 0x8006C000, ARCADE / DEMO / MENU / RECORD 0x80100000, stages and
  screens 0x80118000, CARD 0x80120000, BONUSLD 0x800AC800. `excluded_ranges` are
  data tables at the end (and at the beginning of PL18_1), with their checksum.
- Interpreted in an Arcade fight: from 4.9% to 156 instructions out of 1,900
  million. In the same tests it advances about 25% more in the same time.
- Cost: about 535 MB in generated/, the .exe goes from 23 to 82 MB (zip: +20 MB) and the
  first build takes longer.
- **A port hook on a function of these modules must be in game.toml,
  mod_function_entry_funcs**; when interpreted, registering it was enough.
- **If the port changes the game's code in memory, that version has to be translated too**:
  it goes in aot/overlays.json, `prepared_files` (method `patched_image`, patch 0029), with the
  changed words or the offset. Today there are two cases: Camera Edit with 19 stages
  (sfex_jp_stage.c) and the 9 animated Practice stages, moved to 0x800C8000
  (sfex_practice_stage.c). Without that the game stops with "unknown code address".
- The execution identity does not change: states from stage 4 open. Its
  replays can be watched, and in the one tested the RAM ends the same, but they say "out of
  sync": the check includes internal data (cycles, cache, interpreted code).
- They are not generated from a .chd (the tool reads .cue): build.sh does not accept it. For playing it does work.
- 24 Dec 2026: a report from LetramChi showed 1.7 million interpreted instructions at
  14 points. They were `switch` cases also reached straight on from the previous
  case: the translator misses them. tools/prueba/entradas_modulos.py looks for them in
  the tables of the 87 modules: 199, plus 5 small functions at the end (formatting the card)
  and ST00.OVL (16 bytes). They go in aot/overlays.json (`dispatch_entries`, `entries`). In the
  tests, 0 interpreted instructions. The game's executable had none missing.
- A replay from before this ends the same, but the simulated cache differs for a moment:
  the verdict no longer looks at that part if the memory and the final cycle match.
- What is missing to stop depending on psxrecomp when running is stage 6.

## Stage 6: controls, sound and video (in progress)

### Controllers in a separate thread (src/port/sfex_pads.cpp; 23 Dec 2026)

- Problem: when plugging in or unplugging a controller the game froze for some seconds.
  SDL looks for, opens and reads the controllers inside SDL_PollEvent, in the thread that draws, and
  Windows goes through all the devices again. Same cause and same fix as in
  Hyper SFA MAX and KOF XI: it is shared by all the ports.
- A thread of our own does all that every 1 ms and keeps a copy (buttons, axes, name,
  GUID); the game and the F1 menu read the copy. Vibration is requested from the thread.
- No patches: CMakeLists.txt puts sfex_pads.h before main.cpp, imgui_impl_sdl3.cpp and
  psx_menu_controls.cpp, and there the SDL names become the sfex_pads_* functions. If
  psxrecomp starts using another SDL controller function, add it to that list.
- While Windows is searching (more than 200 ms) the buttons count as released, so that
  none stays pressed; the keyboard keeps working.
- The thread starts with the first frame and stops when the game window closes: the
  launcher and the setup screen use SDL directly.
- sfex_port.log: "control conectado / desconectado" and "Windows tardo N ms en revisar los
  controles".
- Test with a virtual controller and forced searches of 2 and 1.5 s: before, the game
  stopped for 2081 and 1543 ms; now it does not stop.

### Controllers without a serial port (src/port/sfex_input.c; 23 Dec 2026)

- Replaces psxrecomp's sio.c (3,700 lines: port, multitap, mouse, light gun, JogCon
  and the memory card protocol) with 260. The core copies buttons and sticks straight to
  the game's memory at each VBlank (read_pads in sfex_kernel.c).
- The game did not use the port: its only access is writing a 0 at the start.
- The game does not handle vibration, before or now: it reads the controllers with the
  BIOS's simple function, which does not turn it on.
- The controller section of a savestate keeps its size and places (655 bytes), so
  earlier states open and KERNEL_ID does not change. A replay from stage 5
  ends with 0 different pages of RAM, with the "out of sync" message (the
  internal timing changes). A new one stays in sync.
- When updating psxrecomp: if it adds sio_* functions, linking says which ones are missing.

### Sound: own mixer (src/port/sfex_sound.c; 23 Dec 2026)

- Replaces psxrecomp's spu.c (2,250 lines, the whole chip). Measured in Arcade,
  Practice, Barrel, Bison II and Director: the game uses 24 ADPCM voices with pitch, volume
  and envelope, plus the music (sfex_cd.c). It never asks for reverb, noise, modulation,
  sweeps, capture or interrupts.
- If some screen asked for any of that, sfex_port.log says "el juego pidio un efecto
  de sonido que no esta": report it and add it.
- Test: tools/prueba/sonido/comparar.c puts through the mixer what the game asked for
  (recorded with spu.c, with its timing) and compares the result: 172 s, 12.3 million
  values, 0 different.
- Earlier states open (same format, with zeros for what does not exist). An earlier
  replay ends with 0 different pages of RAM and the "out of sync" message.
- psxrecomp's voices and sound banks for mods are not there: no mod of the port uses them.

### CD reader (src/port/sfex_disc.c; 23 Dec 2026)

- Replaces psxrecomp's cdrom.c (4,100 lines). The files and the music already belonged to the
  port (sfex_cd.c): the game only greets the reader at the start (CdInit) and waits for its
  notices. sfex_disc.c gives them and leaves the image or data/ mounted for reading.
- If a file cannot be read there is no longer a reader to fall back on: it is tried again on each
  frame and written to sfex_port.log ("carga: no se pudo leer el sector").
- Pending: 1 of every several new replays says "out of sync" from frame 0
  ("core" part) although it ends with 0 different pages. Seen 1 time in 4 recordings;
  it is not known whether it happened before. Look for which piece of data does not travel in the state (interrupts,
  timers, i-cache or page bitmap).

### Video, part 1: the drawing commands (src/port/sfex_gpu.c; 23 Dec 2026)

- Replaces psxrecomp's gpu.c (9,100 lines). The game uses 20 drawing commands plus
  copies, texture uploads and settings; it does not read video memory back nor use 24
  bits (if it did, sfex_port.log would say so). One function handles all the polygons and
  another all the rectangles. PGXP stays the same.
- The revealed top lines and the whole pages (our own patches to gpu.c) now
  live here.
- sfex_gpu_none.c: 165 widescreen and movie functions that psxrecomp still
  asks about; they answer "no changes". It leaves with the base.
- Test: tools/prueba/video/armar.sh links an executable with both modules, which
  run at the same time and compare each call, each answer and the state on each frame:
  11 million comparisons (Arcade, Practice, bonus, Bison II, Director, menus;
  software and OpenGL), 0 different. An error put in on purpose shows up.
- Earlier states open.

### Video, part 2: drawing with OpenGL (src/port/sfex_gl*.c; 23 Dec 2026)

- Replaces gpu_gl_renderer.c (12,400 lines) and six other psxrecomp sources
  (drawing threads, intermediate scenes, batches) with 2,500 lines:
  - sfex_gl.c: the video memory on the GPU, at the internal resolution. A single vertex
    format and a single program for what has a texture and what does not, so they go in
    the same batch. A polygon that subtracts with a texture goes alone.
  - sfex_gl_present.c: the window (proportions, panels, scanlines, FXAA, bloom, texts,
    screenshots, last picture repeated in pauses).
  - sfex_gl_none.c: what main.cpp still asks about (stereo, virtual reality, invented
    frames, widescreen, another thread); it leaves with the base.
- Render thread, Present thread and Automatic resolution were removed from the menu. They were for
  much heavier games. A frame takes between 10 and 50% less on the test
  machine, which draws on the CPU.
- Internal resolution works again in F1 (it was gray: the menu was looking for a package
  psxrecomp no longer brings). It changes live, without a restart, and has "Match display".
- The highest resolution is the one that fits in a texture of the card (16x on one with
  16384). psxrecomp went further up with a separate window.
- Test: tools/prueba/video/cinta.c records what the game asks to draw and repeats it in
  two executables; comparar.py compares each picture and the video memory. 90 frames from
  45 moments (logos, menus, select, Arcade, Practice, bonus, Bison II) with 24
  combinations of options: the game's picture is identical, except:
  - bloom: before, the opaque texts of the menus glowed too, and they should not;
  - the side panels, with the window smaller than the internal resolution, came out
    smoothed because of a setting left over from the previous frame (up to 18 of 255);
  - PGXP's "seam fix" (off and hidden): 27 points in 47 million.
  Also identical with mask tests and transparencies set at random, which the game
  does not use.
- Earlier replays and states stay the same.

What comes next in video:

- gpu_sw_renderer.c (2,100 lines, drawing on the CPU: it stays for when there is no OpenGL and
  for the online match) and gpu_render.c (shares the work between the two). They go with the base of
  the program, once it is decided whether drawing on the CPU stays.

### Base of the program, step 1: second cleanup (23 Dec 2026)

Measured with gcov (start, Arcade, Practice, bonus, select, menus, saving and loading a
state, with OpenGL): of the 55,800 lines with instructions left from psxrecomp
12,400 run. The launcher, watching a replay and online play were not part of the measurement.

- 26 files leave the build: Vulkan, drawing in another thread, the second pass of the
  scene, automatic resolution, draw distance, mod textures/texts/files,
  test captures and meters. What the rest asks of them is in sfex_slim_more.c.
- Kept on purpose: crash_trace.c and freeze_heartbeat.c (reports if the game crashes
  or freezes; on 25 Dec sfex_crash.c replaced them), program_set_lock.c (so that two
  copies do not write the same saved games).
- The execution identity does not change: states and replays still open.

Order of what comes next: 2) inside of the console (memory, GTE, DMA, interrupts,
timing); 3) states and replays; 4) window, options, mods, launcher and start.

### Without psxrecomp's online play (23 Dec 2026)

- psx_netplay*.c, the rooms, recomp-net, rbengine and libjuice leave: 17 files and three
  libraries. What the rest asks is in sfex_slim_net.c ("there is no match"). The
  launcher no longer shows NETPLAY. The next one is with GekkoNet.
- The identity of states and replays is fixed in src/port/sfex_execution.h. Before,
  psxrecomp computed it from its sources: when online play was turned off it changed and the old states
  did not open. Touching gte.cpp and the others on that list no longer changes it; what matters
  now is that the result is the same.
- Before uploading something that removes files, also build for Windows (tools/prueba/README.md). The
  new drawing was uploaded without doing it and did not link.
- Left from psxrecomp in the executable: 107 files of runtime/src (79,900 lines, with
  a lot that is not used) and the "shared-cores" libraries.

### Base of the program, step 2: inside of the console (finished on 24 Dec 2026)

**3D math (src/port/sfex_gte.c; 24 Dec 2026)**

- Replaces psxrecomp's gte.cpp (2,900 lines) with about 480. The game uses 10 of the 22
  GTE operations, in 17 variants (counted in the generated code). If another one
  came up, sfex_port.log says "3D: operacion ... que no estaba prevista".
- PGXP stays the same, with its fallback by screen position: this build does not have the
  per-instruction notices (PSX_PGXP=1), so that fallback is used.
- Test: tools/prueba/gte/comparar.sh puts the same random registers and operations
  through both and compares the 64 registers and each notice to PGXP: 300 million steps, 0
  different. An error put in on purpose shows up before 2,000 steps.
- A fight recorded with the previous version stays in sync, with the same cycles.

**Data transfer and clocks (src/port/sfex_dma.c, sfex_timers.c; 24 Dec 2026)**

- They replace dma.c, dma_gpu_ll.c and timers.c (2,400 lines) with about 510. Of the seven
  channels the game uses three: drawing, sound and the ordering table. Any other request is written to
  sfex_port.log ("dma: pedido que no estaba previsto") and taken as finished.
- Each frame's list is read straight from memory; before, it was copied whole first.
- Same format in the states (the places for the videos and the reader, at zero).
- Test: tools/prueba/dma/comparar.sh, random requests through both: 40 million
  steps, 0 different in registers, states, deadlines, memory and notices.

**Interrupts, timing and threads (src/port/sfex_irq.c, sfex_time.c, sfex_threads.c;
24 Dec 2026)**

- They replace interrupts.c, psx_cycles.c, traps.c and psx_fiber.c (5,800 lines) with about
  840. sfex_time.c keeps the clock and brings the devices up to date at the cycle of each
  notice; sfex_irq.c interrupts the game at each end of frame; sfex_threads.c passes the
  turn between the game's threads, and by the same path loads states and restarts.
- The game uses a single route: one notice per frame, never one inside another. If one
  came back to another place, sfex_port.log says "aviso atendido en ... vuelve a ...". In front of a
  GTE command the notice waits for the next block: the system comes back after the command, in the
  middle of a block, and the game closed (31 Dec 2026, in the CONTINUE menu of Versus). A
  SYSCALL or BREAK with nobody to handle it stops the game with its address.
- The states carry the same data: the old ones open.
- Test: here there is no random comparison, because the result depends on the whole game.
  What is compared is a fight recorded with the previous version: 1,745 frames in
  sync, the 30 memory checks the same and the same final cycle (4,220,052,480).
  Also: old states, restarting from the menu and a new fight recorded and played back.

**Memory (src/port/sfex_memory.c; 24 Dec 2026)**

- Replaces memory.c and kernel_patch_ranges.c (3,160 lines) with about 480: the 2 MB, the
  fast 1 KB, the distribution to the devices and the watch over the code (if something
  writes on top of the program, that part no longer runs translated).
- Out: BIOS in a file, 8 MB, separate memory for mods, isolating the cache, test
  modes and fixes for other games. An access nobody expected is written to sfex_port.log
  ("memoria: ... no estaba prevista", with the PC); none came up in the tests.
- Test: tools/prueba/memoria/comparar.sh, random accesses and queries through both: 100
  million steps, 0 different in data, cycles, notices, pages and requests to the
  devices. Old and new fights in sync, with the same final cycle.
- Speed does not change in a measurable way.

**Without interpreter or loader (src/port/sfex_code.c; 24 Dec 2026)**

- dirty_ram_interp.c, overlay_loader.c and seven files that depended on them leave
  (11,350 lines); 168 stay, most of them answers to what main.cpp and the crash
  reports ask. Everything that runs is compiled C: there is nothing to interpret with.
- Which function goes: the program's, or that of the module loaded at that address. It
  is checked once with the checksum of its bytes and remembered until something writes
  on top of that code (before, until any variable of the same page changed).
- An address without a translation closes the game saying which one ("unknown code address"). Before
  publishing a change in modules: tools/prueba/entradas_modulos.py, "faltan 0".
- Tests: four fights (three recorded with versions that interpreted) in sync and with
  the same final cycle, old states, restart, the 9 Practice stages and Camera
  Edit (carousel 1, 19, 18 and a fight on 10).

### Base of the program, step 3: states and replays (24 Dec 2026)

**Savestates (src/port/sfex_state.c)**

- Replaces boot_state.c, savestate.c, mod_snapshot.c, psx_rewind.c and gpu_vram_dirty.c
  (4,700 lines) with about 690. The .pst file is the same, block by block.
- The file is checked whole before applying anything; if damaged or from another version it is rejected and
  the game goes on. On opening, the translator's signature is no longer looked at (the identity in
  sfex_execution.h, the core's number and the game are enough).
- Test: an executable with both codes together saved and loaded at the same instant:
  identical bytes, compressed and uncompressed, in five old states and four new ones.
- sfex_netbench.c (SFEX_NET_BENCH=1) measures again: it had lost its hook when the
  interrupts changed. Saving in memory: 0.8 ms, 3.6 MB (test machine).

**Replays (src/port/sfex_record.c)**

- Replaces replay_session.c, replay_file.c, replay_identity.c, replay_frontend.cpp,
  replay_checkpoint.cpp, replay_input_scope.c, replay_recording_policy.c, mod_builtin_replay.c
  and netplay_state_digest.c (2,780 lines) with about 740. sfex_replay.c (when to record, names, viewer) does not change.
- Same .psxrpl file: the old ones can be watched, and the new ones open with the previous version.
- While recording, the signature of the 2 MB of memory was computed every second, although only the
  last one is used. Now a copy is kept and the signature is computed at the end. The whole .exe is no longer
  read either to write down its signature on the first recording.
- The "Replay from a different build" message is gone: it is checked at the end, which is what matters.
- The Playable Replays package (recording from the start) is gone; the port has its own.
- Tests: five fights in sync; eight files damaged or from another game, rejected with their
  reason; TAKE OVER of P1 and P2; loading a state while recording keeps what was played.

**The port's keys**: since 14 Dec (Loading... from the first frame) the F1 menu kept
the keys: Esc, the viewer's shortcuts and Practice's F2 / F4 did not arrive. sfex_hooks_ensure
takes them again on each frame.

### Base of the program, step 4: window, options, mods, launcher and start

**Part 1: without a launcher (24 Dec 2026)**

- The recomp-ui submodule (90,000 lines) and its patches are gone. About 7,000 lines of the F1 menu
  stay in src/menu/ (panel, options, controls; MIT license next to them) and the imgui library in
  src/third_party/imgui/.
- psxrecomp's main.cpp leaves the build. src/port/sfex_host.cpp takes its place: the same
  code without the launcher, the online rooms, Vulkan, debugging or functions nobody
  calls. 25,654 -> 16,450 lines. It is still psxrecomp code, now in the port and
  open to trimming; it is not our own version yet.
- LAUNCHER is gone from the F1 menu. The .exe always goes straight to the game and asks for the disc only if
  the data/ files are missing. `--launcher` is ignored; `--no-launcher` still counts.
- What could only be changed in the launcher: the shortcut keys go in config.ini ([KeyMap]) and software
  drawing in settings.toml (`renderer = "software"`) or with `--renderer software`.
- The package no longer has the launcher's fonts and images (assets/).

**Part 2: sfex_host.cpp under 10,000 lines (24 Dec 2026)**

- 16,450 -> 9,920 lines. Gone: psxrecomp's online play, several discs, consoles from other
  regions and arcade boards, choosing a BIOS (the system belongs to the port), internal widescreen
  (the picture is always 4:3), mouse, light gun and wheel, automatic resolution, drawing in another thread,
  preloading of modules, meters and about 80 PSX_* test environment variables. PSX_HEADLESS,
  PSX_HIDDEN_WINDOW and PSX_GAME_MODE stay.
- It was done with Clang's tree: what has a fixed answer in this port is marked ("is there an online
  match" -> no) and the branches that cannot run are deleted; then, the unused functions
  according to the linker.
- 11 psxrecomp files and about 700 "turned off" answers of src/port
  (sfex_slim*.c, sfex_gpu_none.c, sfex_gl_none.c) that nobody asks any more also leave.
- The built-in mods Fast Loading, CD Speed and Bezel are gone: since the game reads from data/
  they sped up nothing. The catalog is left with sfex.port only.
- Tests against the previous executable: three replays in sync, old states, F1
  menu the same on all its pages, remapping, restart, first start, Esc, viewer and TAKE OVER.

**Part 3: the options belong to the port (24 Dec 2026)**

- `src/port/sfex_options.cpp` (about 750 lines) replaces psxrecomp's mod system:
  mod_runtime, mod_packages, iso_reader_c, legacy_player_settings, the function replacements,
  the "immediate sites" and the recomp-mod-core library, about 13,500 lines used to
  install, check and mix packages. Here there was only one, ours.
- The list of options, with their texts, is in that file (`features()`). There is no longer a
  `mods/preloaded` or `mods/bundled`, and the tester package does not have them.
- What was chosen stays in `mods/state.toml`, with the same format: nobody loses their options. A value
  that does not exist is ignored; before, the game did not start.
- The order in which the features are turned on is that of the list and must not be changed: recorded
  replays depend on it.
- The Fast loading and Fast CD drive features, which no longer did anything, and the conversions of
  settings from versions of early December are gone.
- Tests against the previous executable: four replays in sync, old states, all the
  F1 pages the same pixel by pixel, same options saved starting from the defaults and from
  others changed, and live changes.

**Part 4: the settings belong to the port (24 Dec 2026)**

- `src/port/sfex_settings.cpp` (about 350 lines) replaces config_loader, host_enhancements and the
  settings pages of psxrecomp's launcher, about 6,500 lines. A single table says each setting,
  its default value, which values it accepts and how it is shown in F1.
- **The game no longer reads game.toml.** It stays only for translating the disc's code, and the package does
  not have it. Nor game_options.toml, which was empty. The `--game` option is gone.
- `settings.toml` stays the same for the player: files from before are read, and on saving only
  the keys in use stay. A bad line is skipped; before, the whole file was discarded. It is written
  apart and swapped in one go, so a cut while saving does not leave it half done.
- The folder for disc/ and saves/ is decided as before (`game_root`): the executable's in the package, the
  root of the repository when developing.
- sfex_host.cpp goes down to about 8,800 lines: language choice, several discs, supersample,
  automatic resolution and the look rows of packages that do not exist are gone.
- game.toml keeps for now what nobody reads: changing it means translating all the modules
  again. It is trimmed in the final tidying.
- Tests against the previous executable: old settings.toml with everything changed (same log, same
  pages, same values saved), replays, states, first start.

**Part 5: the failure reports belong to the port (25 Dec 2026)**

- `src/port/sfex_crash.c` (about 370 lines) replaces crash_trace, freeze_heartbeat, freeze_dump_policy,
  starvation_ring, start_refusal and execution_counts, about 3,250 lines. With this step 4 ends.
- **While playing nothing is written to the disk.** Before, on Windows, psx_freeze_heartbeat.json was written
  again 10 times per second, and psx_last_run_report.json was always made on closing.
- If the game crashes it leaves `sfex_crash.txt`; if it does not advance for 6 seconds, `sfex_freeze.txt`, which is deleted
  if it goes on afterwards. They are short text: what happened, version, frame, the game's registers, the last
  messages and the program's calls. They do not include the player's folder.
- The calls go as `file+position`. To give them names you need the .map of that same build:
  the base of the .exe is 0x140000000, so look for 0x140000000 + position.
- The reason for a normal close and that of a start that could not go on go to sfex_port.log.
- PSX_EXECUTION_COUNTS is gone: the translated code was adding up instructions in about 190,000 places, only for
  that report. The executable goes down 2 MB; in speed it is not noticeable.
- Tests: crash, stack overflow, abort, internal error, a freeze that goes on, a freeze that does not, and pause, on
  Linux and on Windows with wine. The stack overflow only on Linux: wine does not tell programs about it.
- Left from psxrecomp, not counting libraries, 48 files and about 13,200 lines (they were 53 and 16,300). Step 5 comes next, the final tidying.

**Step 5, final tidying: what is seen (25 Dec 2026)**

- Our own icon (`assets/icon.svg` and `.ico`), inside the .exe; there is no longer a loose PNG. On other systems
  `src/port/sfex_icon.cpp` sets it.
- Without psxrecomp's name: window title, headers of keybinds.ini and input.ini, messages of
  sfex_host.cpp. `sfex_keybinds.c` is psxrecomp's psx_keybinds.c with the text changed.
- The package goes from 21 to 14 files: out go the icon, psx_game_version.txt and the licenses of
  libraries the .exe does not have.
- licenses/psxrecomp-LICENSE and PERMISSIONS stay on purpose: its license asks for it while there is code of theirs.

**Step 5: our own build instructions (25 Dec 2026)**

- `CMakeLists.txt` (210 lines) no longer uses psxrecomp's runtime.cmake (3,300, plus 30 cmake files). It lists
  what is compiled; before, it started from everything in psxrecomp and took things away (SFEX_SLIM_OUT).
- Of psxrecomp's ten internal libraries 8 loose files stay, those the executable used.
  libwebp, OpenSSL and the others are gone. The .exe no longer needs any extra DLL.
- codegen_setup.c/.h and tools/prueba/win_simbolos.py, which served the above, are gone.
- The compiler definitions are the same ones that change the result: states and replays still
  open.

### Step 5: the remaining files, first batch (25 Dec 2026)
- Of 53 psxrecomp files 17 are left. 36 leave (about 4,400 lines) and sfex_host.cpp loses another 1,700.
- New: `sfex_clock.c` (waiting for the next frame, counter of frames shown) and `sfex_hash.c`
  (SHA-256 and CRC-32: there were three copies of the first). The rest went into files already there: the
  start of the game and calling its functions in sfex_kernel_dispatch.c; the instruction memory and the
  pace of the screen in sfex_time.c; writing to its memory and comparing the program in sfex_memory.c.
- There is no longer a "chosen BIOS": the core is one, with no registry or fallback.
- Controllers: always digital (the game ignores the analog sticks). Before, a controller set to "analog" lost
  the stick, and one recognized as a wheel was presented as a JogCon. The port's button filter
  (`sfex_pad_filter`) and the Practice dummy (`sfex_training_p2`) are called directly, without a mod registry.
- Gone: the backup menu without OpenGL (3 settings; now a message), Ctrl+C to "reinsert" the disc,
  the Analog button, wheel vibration, and the test input over the network.
- The title with FPS now also counts the frames shown with OpenGL (it gave 0).

### Step 5: sound, saving, messages and keys (25 Dec 2026)
- Of 17 psxrecomp files 8 are left.
- `sfex_audio.c`: the reserve between the game and the speaker. Same method as before; in a comparison of
  14.7 million samples (empty and overflowing reserve included) none was different.
- `sfex_saves.cpp` now has both cards in memory: it no longer goes through memcard.c nor is there a "folder" to
  register. `sfex_file.c` writes a whole file or nothing (next to it, to the disk, and only then replaces it).
- `sfex_osd.c`: messages, volume bar and state viewer (F7). `sfex_hotkeys.c`: [KeyMap] of config.ini.
  `sfex_overlay.c`: pause, slow motion, who draws on top and reopening the executable.
- The actions that did nothing leave config.ini: AnalogMode, OpenLauncher, MouseCapture, CaptureMark
  and Rewind. If they are written there, they are ignored.
- memcard.enable1 / enable2 leave settings.toml: the slots are always there (the .mcs files fill them).

### Step 5: the disc (25 Dec 2026)
- Of 8 psxrecomp files 4 are left, all for drawing: gpu_render, gpu_sw_renderer, pgxp, pgxp_session.
- `sfex_image.cpp` reads the disc: .bin, .cue (and its .bin, even if it was renamed together with the .cue), .chd or
  data/. `sfex_folder.h` is the format of data/ (before, in patch 0021). Compared with the previous reader
  on .cue, .chd and data/: the 190,104 sectors, the 384 files and the signature are the same.
- `sfex_data_choose` and `sfex_setup_run` are called directly, without a registry of providers.
- A disc that is no good is always rejected and it says why. Before, one without an index was tried anyway, and an .iso with
  2048 bytes per sector (which has no music or voices) was accepted.
- Gone: games with several discs, .sbi, audio tracks, .car / .iso, and the PAL / JP region.

### Step 5: the drawing (25 Dec 2026)
- **No psxrecomp source file is compiled any more.** The four that were left (5,100 lines) are gone.
- `sfex_draw.h` is the list of what whoever draws can do; `sfex_gl.c` (OpenGL) and `sfex_soft.c`
  (CPU, for when there is no OpenGL) fulfill it. sfex_gpu.c calls them directly.
- `sfex_soft.c` gives the same pixels as gpu_sw_renderer.c at the four scales (tools/prueba/dibujo.c:
  40,000 random commands per scale). It does not filter textures: in this game the other did not either.
- `sfex_exact.c`: the PGXP option. pgxp.cpp followed the CPU's registers; this game stores its vertices
  straight from the chip, so it is enough to remember that copy. 10 million random steps without differences
  (tools/prueba/exacto). With PGXP on, the picture of three replays (two with OpenGL, one on the CPU) is
  the same pixel by pixel in the frames compared.
- From the presentation, 24-bit movies, psxrecomp's own widescreen and the per-player views
  online are gone. So are more than 120 filler functions that only the files no longer there asked for;
  what is left is in `sfex_slim.c`.

### Step 5: the headers (25 Dec 2026)
- **The executable no longer uses anything from psxrecomp when compiling**: no sources, headers or libraries. From about
  117 headers it goes to 15 new, short ones in `src/port/`, with only what this game uses.
- `src/game/` has the three names the translated code asks for; all three lead to `src/port/sfex_cpu.h`:
  the CPU, reading and writing memory, adding time. Without a debugger or modes not used here, the Linux
  executable goes from 101 to 80 MB (with its symbols).
- libchdr comes in `src/third_party/libchdr`. psxrecomp stays as a tool: it translates the disc to C, and nothing else.
- Of 29 patches one is left, the translator's, and `game.toml` only has what the translator reads. With that the 375
  C files come out the same, byte for byte.
- The package goes down to 12 files (the toml11 license, no longer used, is gone).
- The light gun (GunCon) leaves keybinds.ini. If a file has it written, it is ignored.
- Checked against the previous version: picture the same pixel by pixel in five frames of two replays
  (OpenGL and CPU), and three replays that end at the same cycle.

### Step 5: cleaning up what the game does not use (25 Dec 2026)
- `sfex_host.cpp` goes from 5,567 to about 4,000 lines. psxrecomp's online play, skipping videos, internal
  widescreen, mouse, light gun, rewinding, the performance measurements and the OpenGL test without a window are gone.
- `recomp_launcher.h` is gone (3,400 lines: the launcher's interface, with lobby, accounts and mod catalog).
  The F1 menu used 15 pieces of data from it: they stay in `src/menu/menu_data.h`.
- The contract between the menu and the program (`PsxMenuHost`) loses the disc changes and the versions.
- The video settings are four (full screen, who draws, resolution, vsync) and are applied in
  `video_apply`.
- The controller mode leaves settings.toml (`controller.pN_mode`): it was always digital. If it is written,
  it is ignored.
- The PNG captures psxrecomp's debugger asked for are gone (`sfex_png.c`).

### Start

On each opening psxrecomp read the 447 MB of data/ again to compute its signature
(3.7 s on the test machine). Now the signature already in disc.map is used,
checked when the copy was made; on opening, the size of each file is checked. From a
.cue nothing changes.
