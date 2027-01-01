Street Fighter EX2 Plus - native port (early version)
Version @VERSION@ (@COMMIT@)
==========================================================

Thanks for trying it. This is an early version: it may have bugs.
(Version en espanol: LEEME.txt)


WHAT YOU NEED
-------------
- 64-bit Windows 10 or 11 and a graphics card with OpenGL.
- Your own game disc: Street Fighter EX2 Plus (USA), SLUS-01105,
  as a .cue with its .bin next to it (a Redump-style copy), or a .chd made
  from that copy.

You do not need a PlayStation BIOS.
The package has no images, music or voices of the game: they are copied from
your disc. Without the disc it does not start.


FIRST START
-----------
1. Unzip the SFEX2Plus folder wherever you like (Desktop, Documents, a USB
   drive), but not in Program Files: Windows does not let it save there. Do not
   move the .exe out of the folder.
2. Open @EXE@.
3. Choose your disc (.cue or .chd), or drop the file on the window. The game
   files are copied once (you see the progress) and the game starts.

From then on the .exe goes straight to the game.

If Windows shows "Windows protected your PC", press "More info" and then
"Run anyway" (the .exe is not signed).


PICTURE
-------
The full picture is shown, as in the arcade: the PlayStation game leaves the
top 12 lines black, and here they are drawn. The image keeps its own
proportions instead of being stretched to 4:3 (about 5% taller). Always on.


NETPLAY (EARLY TEST)
--------------------
Play with anyone, in your house or in another country. No account, no ports.
Both need this same version and the same disc.
1. One player: F1 > NETPLAY > Create a room. The 6-letter code is copied:
   send it to the other player. You are player 1.
2. The other: F1 > NETPLAY > Join with a code. You are player 2.
3. The menu says what is left to do, and opens by itself when the rival comes.
   Player 1 has to pass once by MODE SELECT. When both choose READY it starts
   there, and player 1 chooses the mode.
4. Leave the match takes both back to the room, for another one.
5. For a set, player 1 chooses FT3, FT5 or FT10 in Match set, in the room.
   VERSUS wins count (player 2 joins with START in the character select). When
   it ends, both go back to the room with the result.
F3 shows the ping. With a direct connection the other player's PC knows your
IP address, as in most fighting games: play with people you trust.
Some networks (mobile internet, offices) do not allow it: the game tells you.
Without the code server, by IP: netplay-host.bat and netplay-join.bat.
If something goes wrong, send sfex_port.log from both PCs.


CONTROLS
--------
- Game menu (options, controls, quit): F1. On the controller: the PS / Guide
  button, or SELECT + START (it can be changed in CONTROLS > Menu button).
- Quit: Esc (asks EXIT GAME? NO / YES).
- Full screen: F11 or Alt+Enter.
- In the menu, CONTROLS: change the buttons of each player,
  Quick remap (press the attacks in order) and Test controller.
- A player with a controller assigned does not take keyboard input: with P1
  on the controller and P2 on the keyboard, the keyboard moves only P2. If
  the controller is unplugged, a message shows and that player goes back
  to the keyboard.
- Messages at the top left: menu > ON-SCREEN INFO > Notifications (All, Important
  only: just when something goes wrong, or None).
- Loading screens are skipped by themselves.
- Progress (records, options, unlocked content) loads by itself when the game
  starts and saves by itself when it changes, in
  saves\progress.mcs. What you save in Director goes to saves\director1.mcs
  to director7.mcs (slot 1) and director8.mcs to director14.mcs (slot 2).
  progress.mcs.bak is a copy from when the game was last
  opened; it is used by itself if the save gets damaged.
- To bring your progress from an emulator or an older version: with the game
  closed, copy the memory card (.mcd or .mcr) or the single save (.mcs) into
  saves\ and open the game. It replaces your progress; the previous one goes
  to saves\backup and the card to saves\imported. US version only.
- To take it to an emulator: import progress.mcs in its memory card manager.
- F5 quick-saves the state, Shift+F5 loads it, F7 opens the states.
- Fast forward: Tab (hold) or F9 (toggle). All the keys are in the menu,
  SYSTEM > Keyboard shortcuts.
- In Practice, SELECT resets the position (that is the game's own).
- Hit boxes (off by default): menu > TRAINING > Hit boxes. Blue: where a
  fighter can be hit. Red: an attack. Orange: a projectile. Throws have none.
  They are not shown in netplay.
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
  While watching: START or Space pauses; right steps one frame; left goes
  back one, and rewinds while you hold it, up to the start; up / down
  change the speed (1/4x to 4x); R1 or N skips to the next round; triangle
  or Backspace goes back to the list.
  TAKE OVER: L1 (or 1) takes P1 and L2 (or 2) takes P2 from that moment; the
  other side keeps doing what it did in the recorded fight. L3 or F8 takes
  you back to where you took over, paused, to try again as many times as you
  want. When that fight
  ends, or with F1 > Stop replay, you are back on the list.
  Replays can be shared between players with the same version and the
  same game dump (one using .cue/.bin and the other .chd is fine).
  If a replay goes out of sync, "out of sync" shows at the end: let us know.


WHERE EVERYTHING GOES
---------------------
Everything is saved inside this same folder:
- saves\            your progress, replays and states
- data\             the game files, copied from your disc the first time
                    (about 420 MB). After that the disc image is no
                    longer needed. Do not share it.
- settings.toml     menu settings
- input.ini         controller buttons
- keybinds.ini      keyboard keys
- sfex_port.log     log of the last session (and sfex_port.old.log)

When there is a new version, the game tells you as it opens, and F1 shows NEW
above RESTART GAME: it opens the download page. The game only asks GitHub for
the number of the last version; to turn it off: F1 > SYSTEM > Tell about new
versions.

To move to a new version: close the game and unzip the new one where you
unzipped this one, over the same SFEX2Plus folder, replacing its files. Your
progress, settings and game files stay. States and replays may not open in
another version.


IF SOMETHING GOES WRONG
-----------------------
Send:
1. What you were doing and what happened (game mode, characters, moment).
2. A screenshot or video if you can.
3. The sfex_port.log and sfex_port.old.log files from this folder.
   If the game closed by itself, also sfex_crash.txt; if it stopped
   responding, sfex_freeze.txt.


----------------------------------------------------------
Street Fighter EX2 Plus belongs to Capcom and Arika. This project is not
related to them. It is free: if you paid for it, ask for your money back.
Source code: https://github.com/LetramChi/sfex2p-port
Licenses in the licenses\ folder.
