Street Fighter EX2 Plus - native port (test build)
Version @VERSION@ (@COMMIT@)
==========================================================

Thanks for testing. This is a build for testers: it may have bugs.
(Version en espanol: LEEME.txt)


WHAT YOU NEED
-------------
- 64-bit Windows 10 or 11 and a graphics card with OpenGL.
- Your own game disc: Street Fighter EX2 Plus (USA), SLUS-01105,
  as a .cue with its .bin next to it (a Redump-style copy), or a .chd made
  from that copy.

You do not need a PlayStation BIOS: the port comes with OpenBIOS, a free one.
The package does NOT include the game.


FIRST START
-----------
1. Unzip the SFEX2Plus folder wherever you like (Desktop, Documents, a USB
   drive). Do not move the .exe out of the folder.
2. Open @EXE@.
3. Choose your disc (.cue or .chd), or drop the file on the window. The game
   files are copied once (you see the progress) and the game starts.

From then on the .exe goes straight to the game.

If Windows shows "Windows protected your PC", press "More info" and then
"Run anyway" (the .exe is not signed).


OPTIONAL: THE SONY BIOS
-----------------------
If you have your own SCPH1001.BIN (version 2.2) you can pick it in the
launcher (F1 menu > LAUNCHER), Settings. "Use OpenBIOS" goes back to the included one.
- Replays and saved states only work with the BIOS they were made with.
- The memory card works with both.
- To play online or share replays, both players need the same BIOS.


CONTROLS
--------
- Game menu (options, controls, quit): F1. On the controller: the PS / Guide
  button, or SELECT + START (it can be changed in CONTROLS > Menu button).
- Quit: Esc (asks EXIT GAME? NO / YES).
- In the menu, CONTROLS: change the buttons of each player,
  Quick remap (press the attacks in order) and Test controller.
- A player with a controller assigned does not take keyboard input: with P1
  on the controller and P2 on the keyboard, the keyboard moves only P2. If
  the controller is unplugged, that player goes back to the keyboard.
- Messages at the top left: menu > ON-SCREEN INFO > Notifications (All, Important
  only: just when something goes wrong, or None).
- Loading screens are skipped by themselves.
- Progress (records, options, unlocked content) loads by itself when the game
  starts and saves by itself when it changes, in
  saves\progress.mcs. What you save in Director goes to saves\director1.mcs
  to director7.mcs. progress.mcs.bak is a copy from when the game was last
  opened; it is used by itself if the save gets damaged.
- To bring your progress from an emulator or an older version: with the game
  closed, copy the memory card (.mcd or .mcr) or the single save (.mcs) into
  saves\ and open the game. It replaces your progress; the previous one goes
  to saves\backup and the card to saves\imported. US version only.
- To take it to an emulator: import progress.mcs in its memory card manager.
- F5 quick-saves the state, Shift+F5 loads it, F7 opens the states.
- In Practice, SELECT resets the position (that is the game's own).
- Record the opponent in Practice (off by default): in the menu, set
  TRAINING > Practice: record dummy to Play once or Loop (Max recording:
  15, 30 or 60 seconds). Then, in TRAINING OPTION, set PARTNER ACTION to
  HUMAN. L3 (or F4) starts recording: your controller moves the opponent;
  L3 again stops. R3 (or F2) plays it back.
- Replays (off by default: menu > REPLAYS > Save replays): every fight you
  play (Arcade, Versus, Practice, Bonus VS Bison II and Director) is
  recorded on its own, with the buttons of both players (the last 50 are
  kept, in saves\replays). To watch them: F1 menu > REPLAYS. When it ends,
  or with Stop replay, you are back on the list (your game stays where it
  was; close the menu to keep playing). Saved ones can be watched even
  while Save replays is Off. The list shows date, mode, characters with
  the rounds each one won (2-1: the one on the left won) and the length.
  Watching a replay does not add wins.
  While watching: START or Space pauses; right steps one frame; up / down
  change the speed (1/4x to 4x); R1 or N skips to the next round; triangle
  or Backspace goes back to the list.
  TAKE OVER: L1 (or 1) takes P1 and L2 (or 2) takes P2 from that moment; the
  other side keeps doing what it did in the recorded fight. When that fight
  ends, or with F1 > Stop replay, you are back on the list.
  Replays can be shared between players with the same version, the same BIOS
  and the same game dump (one using .cue/.bin and the other .chd is fine).
  If a replay goes out of sync, "out of sync" shows at the end: let us know.


WHERE EVERYTHING GOES
---------------------
Everything is saved inside this same folder:
- saves\            your progress, replays and states
- data\             the game files, copied from your disc the first time
                    (about 420 MB). After that the disc image is no
                    longer needed. Do not share it.
- settings.toml     launcher and menu settings
- input.ini         controller buttons
- keybinds.ini      keyboard keys
- sfex_port.log     log of the last session (and sfex_port.old.log)

To move to a new version: copy saves\, data\, settings.toml, input.ini,
keybinds.ini, bios.cfg and disc.cfg to the new folder.


IF SOMETHING GOES WRONG
-----------------------
Send:
1. What you were doing and what happened (game mode, characters, moment).
2. A screenshot or video if you can.
3. The sfex_port.log and sfex_port.old.log files from this folder.
   If the game closed by itself, also psx_crash.txt if it shows up.


----------------------------------------------------------
Third-party licenses in the licenses\ folder.
