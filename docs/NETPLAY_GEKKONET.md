# Netplay with GekkoNet

> **Status (28 Dec 2026):** played over the internet with a 6-letter code, without IPs or opening ports.
> Tested here with two simulated houses; still missing between two real ones.

Our own code, in `src/net/`; GekkoNet decides which frames to go back to and repeat. Nothing from psxrecomp's netplay
is used.

## How to play

Both PCs need the same version and the same disc. The options in F1 > GAME can be different: online they count the same for both (everything unlocked; no secret challengers; Practice with its original stage).

1. One player opens **F1 > NETPLAY > Create a room**. That is P1. The code is copied: send it to the other player.
2. The other one, **Join with a code**. That is P2. In the same house the room shows up by itself: just accept.
3. Both are in the **room**: it shows who the other one is, the ping and whether they said READY. When both say it,
   3 seconds are counted (choosing it again stops the count) and it starts in MODE SELECT, controlled by P1. P1 must have
   been in MODE SELECT once with the room open: the menu asks for it, and opens again by itself on getting there.
   The menu also opens by itself when the rival arrives; in the middle of a fight it only tells you, and opens when it ends.
   NETPLAY messages show even with Notifications on None.
4. **Match set** (P1 chooses it in the room): No set, FT3, FT5 or FT10. VERSUS wins count, kept by the
   game itself (P2 joins with START in the character select; if not, the CPU plays); between fights its CONTINUE / CHARACTER CHANGE menu goes on as usual. Each online match starts 0 to 0. When
   someone completes the set the result is shown and both go back to the room; READY starts another. Changing the set clears
   both players' READY. If someone leaves before that, the set does not count.
5. **Leave the match** takes both back to the room, with the same code: READY again, and another match. If the
   guest leaves, the room stays open; if P1 closes it, it is over for both.

By IP, without a server (the same house, or if it is down), there are these options. `tools/netplay-host.bat` and
`tools/netplay-join.bat`, copied next to the executable, use them; the package does not have them:

| Option | |
|---|---|
| `--net-host` | Waits for the other player; is P1 |
| `--net-join IP[:port]` | Connects to the host; is P2 |
| `--net-room host`, `--net-room CODE` | Same as the menu: open a room or join one |
| `--net-port N` | UDP port (7845) |
| `--net-delay N` | Frames of own delay, 0 to 8 (each is 17 ms). Without it the host chooses it from the ping, for both |
| `--net-rollback N` | Frames guessed at most, 1 to 8 (6) |

The options can be added at the end of the .bat files. Online there is no pause, fast forward
or save states. If the other side stops answering for 12 s, the match is cut and the game goes on alone.

## How it works

- `room/`: the room. These are the files of KOF XI United (`docs/netplay.md` in kofxi-dev explains why they are
  like this) and they should stay the same in both; what belongs to this game is in `room/release.h`.
  `meet.c` asks how this PC looks from outside (STUN) and gives those addresses to the code server;
  both call at the same time and each router lets the answer in. The server is our own since 29 Dec 2026,
  `sfex2p.versusfcl.workers.dev` (`server/sfex2p-match`): it only introduces the players.
- **Strict routers** (mobile internet, some houses and companies): they use a different port for each address, and the
  other side does not know where to call. Two ways, automatic and without asking anything (29 Dec 2026, those of KOF XI United):
  - `router.c` asks the router to open the port (NAT-PMP and UPnP at once). It is enough for one of the
    two to do it, even if both are strict. It is closed at the end; if the PC is turned off, the router closes it in 2 hours
    or less. While the room or the match goes on, it is asked for again every hour, for sessions of many hours (1 Jan 2027;
    test: `tests/net`)
    (those that know nothing about time limits leave it open). It is turned off with `open_port = false` in `[netplay]` of settings.toml.
  - `hard()` in `room.c`: if they do not hear each other after 5 s, the strict side opens 200 ports and the other tries at random.
    It takes 5 to 10 s more and only works if one of the two is ordinary.
  - Both strict and neither opens the port: there is no way without a relay, and the game says so after 25 s.
- **Back to the room** (30 Dec 2026, `match_over` in sfex_net.c and `room_back` in room.c): the match gives the
  port back and nobody has to be found again. Each match has its own key. The one still in the match finds out
  through GekkoNet or, if that message is lost, because the room's signed packets reach it (`room_calls`). A desync,
  options that do not match and a cut also go back there. While playing, the host tells the
  server every 45 s that the room is still alive: without that it would forget the code after 2 minutes.
- `sfex_link.c`: goes on over the same port and with the key the room made (everything encrypted; by IP, open).
  A greeting compares version, disc and the options that write to the game's memory, and says which one differs.
  Then it sends the compressed starting state (~1 MB) as fast as that house's upload can take.
- `sfex_net.c`: the host saves in MODE SELECT, sends its settings, memory cards and state, and
  both load it. At the end, each one gets its own settings and memory cards back.
- On every frame GekkoNet gives a list (go back to this frame, advance with these buttons, save).
  Advancing is letting the game run to the next end of frame; saving and going back are done at the
  first point between two blocks of code.
- The one that is ahead runs up to 3% slower, so both guess about the same. It corrects from
  0.15 frames on: with 0.75 both ended more than one frame apart and one alone did all the rollbacks.
- **Automatic delay**: the host measures the ping for half a second before starting. Up to 45 ms (measured;
  reading once per frame adds about 16), delay 0; up to 100, 1; up to 160, 2; up to 230, 3; up to 280, 4; more, 5.
- **The photo in the VS screen**: before each fight the game reads the screen (512 x 240) into its memory,
  sets bit 15 and uploads it again. If that fell on a frame redone without drawing, the photo was another one
  and the two PCs ended up different. Online the game gets a mark, the same on both, and when uploading it each
  PC puts in its own photo (`shot_*` in sfex_gpu.c).
- The panels show each player's name instead of the character (which is already under the health bar), and the buttons the match used: your own at once and the rival's
  `rollback + 1` frames later, when they can no longer change.
- Both compare the sum of the memory; if it differs, the match is cut and it is written to `sfex_port.log`.

## Network tests

- `--net-tape fight.psxrpl`: each side plays its player's hands from that replay, and at the end the
  memory and the clock have to be those of the replay.
- `SFEX_NET_MASH=9000`: random buttons for that many frames, from MODE SELECT.
- `SFEX_NET_AGAIN=2`, with the previous one and a room: two more matches, going back to the room in between. With `SFEX_NET_MASH`
  both say READY by themselves.
- `SFEX_NET_FAST=1`, on both: each round ends within seconds and P1 wins it, to test a whole set.
- `SFEX_NET_LAG`, `SFEX_NET_JITTER` (ms) and `SFEX_NET_LOSS` (%): simulated bad network.

- `SFEX_NET_UPLOAD` (KB/s): the house's upload, with a router's queue.
- `tools/nettest/up.sh cone cone`: two houses with their routers inside one Linux; `strict`, a strict router.
  Then, `tools/nettest/upnp.sh`: a router that opens ports.
  `SFEX_MATCH_SERVER` and `SFEX_STUN` point to the test servers.

Over the internet (28 Dec 2026, two simulated houses and the real code server running there):

| Test | Result |
|---|---|
| Code, 170 ms ping, 2% loss, 600 KB/s upload, 4,000 frames | connects; no differences, 60 FPS |
| 330 ms, 3%, 250 KB/s, 3,000 frames | connects; no differences, 60 FPS on average with 1 of every 5 frames over 20 ms |
| Linux against Windows (Wine) | connects; no differences |
| Same house, no internet | connects |
| Three matches in a row in the same room, with one strict router (30 Dec) | no differences |
| P2 leaves the match, leaves the room and comes back with the same code | gets in |
| The code server answers 500 twice | tries again and gives the code |
| It always answers 500 | says so; the room stays for this network, and the guest gets the message |
| A code that does not exist | says so |
| One strict router, the host's or the guest's (29 Dec) | connects with the 200 ports; no differences |
| Both strict, and one opens the port (UPnP or NAT-PMP, with miniupnpd) | connects; no differences; the port is closed at the end |
| Both strict and neither opens it | does not connect; says so after 25 s |

Results (26 Dec 2026, two copies on one PC):

| Test | Result |
|---|---|
| Two recorded fights, without lag and with 40 ms one way, 15 of jitter and 3% loss | same as the replay |
| Windows executable (Wine) against the Linux one | same as the replay |
| 9,000 random frames, menus, loading and fights, with 30 ms, 20 of jitter and 2% | no differences; 539 trips back of up to 7 frames |
| 14,000 random frames, with 45 ms, 25 of jitter and 3%, delay 1 | no differences; about 1,800 trips of 3.3 frames on each side |
| OpenGL against Software, going into a fight | no differences |
| The other side closes suddenly | message on screen and the game goes on |
| Different versions | rejected with a message |

## Going back and playing again (done, 26 Dec 2026)

`src/port/sfex_rollback.c`, already with the native port:

- **Saving** at the first point between two blocks of code of each frame. The game's
  memory, the sound memory and the textures and palettes go in 4 KB pages, and only those that
  changed are copied (about 50 per frame in a fight); processor, clocks and chips are ~17 KB and go whole.
- **Going back** puts back only the pages that differ and the buttons of that frame (the game reads them
  after the save point).
- **Playing again**: without picture, sound, panels, messages or automatic save. What the port
  writes to the game's memory (everything unlocked, secret challengers, clones, stages and
  Japanese voices) is repeated. The two screens in video memory are not saved: the game
  draws them whole on every frame.
- **Palettes**: in the middle of a fight the game copies them and darkens them by drawing on top. All
  of that is followed separately, and at the end what is different is uploaded to the card.

### The test

```
Street_Fighter_EX2_Plus --no-launcher --replay fight.psxrpl --rollback-test 7
Street_Fighter_EX2_Plus --no-launcher --replay fight.psxrpl --rollback-stress 3
```

- `--rollback-test N`: every so often it goes back N frames, plays them with random buttons, goes back
  again and plays them with the previous ones; it compares every frame byte by byte and says what differs.
- `--rollback-stress N`: goes back N frames on every frame, at normal speed.

When the replay ends it closes and adds the result to `rollback-result.txt`.
`tools/rollback-test.bat`, copied next to the executable, runs the five tests.

### Results

Development PC (2 cores, no graphics card, drawing on the CPU), three fights:

| | |
|---|---|
| Differences after going back 7 frames | 0 (memory, chips, sound and replay) |
| Picture with and without rollback 3 on every frame | the same in the 6 frames compared, OpenGL and Software |
| Saving / going back | 0.17-0.20 ms / 0.31-0.36 ms |
| Re-simulating a frame, with its save | 1.3 ms |
| Going back 7 whole frames | 9.2 ms |

Before (psxrecomp, Dec 2026): saving 3.3-3.5 ms and 6-9 ms per re-simulated frame.

Two real PCs, the same Arcade fight (8,834 frames, OpenGL 4x). Work per frame, out of 16.7 ms:

| Rollback on every frame | Laptop A (Ryzen, RTX 3070 Ti) | Laptop B (Ryzen, RTX 3060) | Laptop B, from a USB drive |
|---|---|---|---|
| 1 | 3.9 ms | 6.1 ms | 8.3 ms |
| 3 | 5.8 ms | 6.9 ms | 9.6 ms |
| 5 | 8.2 ms | 8.6 ms | 11.6 ms |
| 7 | 10.6 ms | 11.1 ms | 13.9 ms |

- 0 differences in the 15 runs.
- The slow run was with the game on a USB drive (D:): it stayed at ~52 fps although the work
  fit, and the base game cost three times as much. In one of the two runs the machine started on battery;
  the report now writes down battery, pauses and waits for the disk.
- On Laptop B there were single pauses of 0.5 to 5.5 s. They do not come from the rollback (going back and repeating never takes
  more than 122 ms). Music and files were read from the disk during the fight: now everything is read ahead of time.
- Laptop C (i5-1135G7, Iris Xe, from USB, plugged in): 6.8 / 10.2 / 13.4 / 16.4 ms
  with rollback 1 / 3 / 5 / 7, and 0 differences. The disk no longer slows it down (max 6.8 ms). With 2x internal
  resolution it is the same as with 4x: it is not the card. The 18.7 ms average is misleading: ~70 of 8,834
  frames go over 20 ms, and ~55 pauses of about 320 ms each raise it.
- **Pauses from USB** (~330 ms every ~144 frames, only from the USB drive). The 30 captures of "where
  it was" fall in the same place: the state log (`sfex_statelog.c`), which writes
  `sfex_state_log.bin` on every frame of a fight and was turned on by a `sfex_state_log.on` file next
  to the exe. Now it is only turned on with the SFEX_STATE_LOG=1 variable. Confirmed: from the USB drive,
  16.69 ms per frame in all the tests and without those pauses.
- Along the way, `sfex_port.log` is written by another thread in blocks (on Windows it went out letter by letter) and the
  .exe and the disc are read whole on opening.

### Stages

`--rollback-stage N` (1 to 19, in Director's order), without `--replay`: it waits for the title demo
(Dhalsim against Blanka), sets that stage, measures 1,500 frames and closes.

- 0 differences in all 19.
- Drawings per frame: from 814 (9 and 19) to 874 (15). Next come 16 (864), 12 and 18 (855).
- The time to re-simulate changes more between two runs of the same stage (14: 1.21 and 1.65 ms)
  than between stages: characters and supers weigh more.

### On two real PCs

26 Dec 2026, Laptop A (host) and Laptop C (guest), both on wifi, delay 2, 20,925 frames:

| | Laptop A | Laptop C |
|---|---|---|
| Ping | 17 to 28 ms | 17 to 33 ms |
| Waits for the rival | 0 | only in the first 1,800 frames |
| Trips back | 0 (the guest hardly pressed any buttons) | 4, of 2.5 frames (max 5) |

No differences. It felt heavy: with that network there is margin to spare, and the default delay went down to 1.

Second match, delay 1, 26,795 frames and 3 fights: 60 FPS on both, 6 and 7 frames over 20 ms, 1 trip
back on Laptop A and 669 of one frame on Laptop C. It still felt heavier than offline.

## From the controller to the picture

Each frame was computed, waited for its turn and only then was shown. Now it is shown as soon as it is
ready and the wait comes after, online and offline (SYSTEM > Low latency input; off, the old way comes back). The
log says how long passes between reading the controller and showing the frame that used it. On the development PC, without a
graphics card: 49 ms before and 31 after; with 1x resolution and online, 11 to 12 ms.

The game also takes its own time to react. Getting ahead of it (run-ahead) is left for after measuring it.

## What is missing

- Two strict routers that do not open the port: it needs a relay.
- Changing the delay in the middle of a match. GekkoNet loses buttons when raising it (seen in KOF XI; the fix
  is 2 lines in `GekkoLib/src/input.cpp`): today the delay stays fixed from the start.
- Recording online fights, and spectators.
- Keeping P2 from moving MODE SELECT, if the game allows it.
