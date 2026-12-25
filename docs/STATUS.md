# Status

State of the recompilation, and what each wall was. Everything here was seen in
frames from the game's own framebuffer unless it says otherwise.

## The programs

The CD (`REDBARON\`) starts from `BARONCD.BAT`, which runs `GCD.COM`
(742 bytes; `BARON.COM` on an installed copy is the same file). It

1. writes 029Ah to 0:0510 and the free paragraphs to 0:0512. The programs stop
   with "run Red Baron by typing 'BARONCD'" when 0:0510 is not theirs;
2. runs `PS.EXE`: title, credits, menus, careers, debriefings;
3. loops on the exit code: 1 `PS.EXE`, 2 `RB.EXE` (flying, and the tape
   player), 3 `RBMB.EXE` (the mission builder), 0 back to DOS.

`RB.EXE` leaves 03E7h at 0:0510 and `RBMB.EXE` 0457h, which is how `PS.EXE`
knows to go to the menu instead of the title. The missions themselves travel in
`SIM.IN`, `SIM.OUT` and `SCRIPT.DAT`. All three are plain Borland C++ MZ
programs: no packer, no overlays. The video and sound code is not in them:
`VMCODE2.OVL` (chunk `OVL:VGA`) and `SXCODE2.OVL` (chunk `SSM:ADL`), LZW-packed
in the `VOLUME.00x` archive, are read into the heap and far-called.
`tools/lift.py` unpacks and lifts those two along with each program.

`main.c` does `GCD.COM`'s part over the three lifted programs in one process.

### Which build

The CD's programs are dated June 1994, Dynamix's own rework ("to run smoothly and
correctly on any machine available", its README). The Expansion Disk
has older ones, and installing it over the CD's copy puts them back. Setup
checks the CRC and takes only the 1994 build.

### Copy protection

None met: neither the menus nor a single mission or a career mission asked for a
word from the manual, and nothing was removed or changed.

## The lift

| | functions | instructions | undecodable targets |
|---|---|---|---|
| `PS.EXE` + drivers | 1731 | 97,217 | 3 |
| `RB.EXE` + drivers | 1979 | 113,697 | 1 |
| `RBMB.EXE` + drivers | 845 | 46,145 | 1 |

The undecodable targets are data behind entries the scan guessed wrong; no run
has reached one (each would be logged as a `[miss]`). 77 instructions
of forms the lifter does not know sit in three such false functions.

What the lift had to learn, beyond the Stunts recomp's:

- **Near-pointer tables in DGROUP** (`call [bx+table]`) name routines nothing
  else does: a Borland prologue right behind another routine's return is one.
- **Jumps into unrolled runs**: the long shift (`add cx, end / jmp cx`, 8 entries)
  and the ground texture span (`sub dx, ax / jmp dx`, 400 entries, 7 bytes each).
  The period is read off the code before the run's end.
- **Far calls by hand**: `push cs / push label / push seg:off / retf`, in the
  external cameras. pcrecomp's `push_calls`, with the site found by pattern.
- **A register loaded from a table of code addresses** in the drivers.
- **Divides that fault on purpose.** `RB.EXE` hooks INT 0 (`rb_32C10`): the handler
  halves the dividend and returns to the same divide until the quotient fits. The
  lifted divide now runs again too (`div_fault`); before, a steep dive showed a
  band of sky or water across the ground.
- **A segment only data points into.** `PS.EXE`'s mission builders (segment 1260)
  were taken for part of the segment before, so their switch read the wrong
  table and a Balloon Defense mission ended in "A SHELL system error has
  occured". Far pointers in data now mark where a segment starts.

## What runs

| Area | State |
|---|---|
| Dynamix logo, title, credits | Working |
| Single missions | Historic mission and dogfight with an ace flown: stick (arrow keys), guns, look and outside views, F10 preferences, being shot at |
| Career | Started, assigned to a Jasta, first mission flown with wingmen |
| Leaving a mission | Abort returns to the menu, restart restarts |
| Ending a mission | Crashed, shot down, killed by flak or returned to base: "Your mission is over", the picture, the debriefing, back to the main menu or the aerodrome. Victories: Richthofen shot down counts 1 in the debriefing; three in a career mission count 3, with an Iron Cross |
| Mission score | The game's own (`rb_0F568`): mission points, kills and losses, times the Realism Panel's "Overall difficulty" in percent. With every switch off that is 0, and so is the score: three victories score 0 there and 77 at Novice (40); Richthofen scores 12 at the 4 the CD's settings give |
| The career's record | Moves on after a mission (1st, 2nd mission; Oct. to Nov. 1916) and is there after a restart. The game writes `ROSTER.DAT` when the next flight starts and at Quit; closing the window after a mission does it too (below). Closing it in the air loses that mission |
| Outside views | The black strip below them is the game's: its view table in `RB.EXE` ends the picture at line 140 (F7 to F9) or 160 (F5, F6), and `rb_1AF93` fills lines 141 to 199 with colour 208, black in `BARON.PAL`; messages go there. The same at every detail setting |
| Mission recorder | The CD's tapes load and play. A mission was recorded and saved, listed and played back with its kill |
| Mission builder | A mission with new navigation points and a flight of its own, saved as `TEST` and flown from the builder; `PS.EXE`'s list of custom missions flies too |
| Plane viewer, other options, quit | Working |
| Sound | AdLib music, engine and guns through an emulated OPL2. Checked by level only, not by ear against the original |
| Mouse | Menus answer clicks |
| Joystick | Detected at start-up; stick, rudder, throttle and buttons; Alt+C's calibration goes through its three steps and the stick flies after it |

Checked on 2026-12-23 on a clean Windows VM: `Setup.cmd` from a fresh clone and
the CD's image to the shortcut (4 minutes, tools already there), then
`tools/livetest.py` on what it built: 307 frames flown under real key
messages in the real window, 19.7 a second, PASS (and again after the fixes to divides and segments). That test needs a logged-in
session; over ssh it finds no window.

Checked again on 2026-12-25 the same way, with the pcrecomp `main` of that day (c5ef977)
and a folder holding the CD's image: 8 minutes on a busy machine; the self-test, the README's two
scripted flights, `tools/hdcheck.py` and `tools/livetest.py` all passed.

## Pace

The flying loop of `RB.EXE` (`rb_26CA5`) times each frame with a 236.7 Hz tick
and steps the world by *ticks / rate*. The rate is the Time Scale slider's:
80 to 10, 33 as shipped. A step is never less than a quarter, so with the
slider as shipped a frame counts as at least 8.25 ticks (35 ms) however quickly
it was drawn. The 1994 build puts one brake on that: each frame waits until the DOS
clock has moved, and that moves 18.2 times a second. The wait is not part of
the time measured, so on a fast PC the war runs at 35/55, about 0.64 of the
slider's rate; on one that takes 50 ms to draw, at about 0.9. In our first
runs, with a DOS clock that moved every 10 ms, it ran at about twice the rate (by frame count).

The host holds each page flip until the frame has lasted the game's own smallest
step, rounded up to the 4 ticks it counts in: 12 ticks, 19.7 frames a second, as
shipped. The tempo is then the slider's at every setting on any machine.
Measured over real time (`--realtime`) and emulated time: 19.7 frames a second,
1.00 of the slider's rate, both. No original was timed next to it.

Tapes carry the ticks each frame took when it was recorded (40, about 0.17 s, on the CD's). The
player shows a frame per move of the DOS clock whatever it took, four times too
fast for those; the host shows each as long as it lasted.

## Closing the window

`PS.EXE` adds a mission to the pilot's record only after the debriefing and the
medals, and `ps_05987` (roster and settings) writes the files only at Quit
or when the next flight starts. When the window closes on `PS.EXE` with a mission
flown and not saved, `ps_idle` (src/dos.c, called from the menus' input poll)
presses Enter for the player until the aerodrome or the main menu comes up, on a clock
eight times as fast, then calls `ps_05987`. Closed at "Safe
Return" and at the debriefing, the three victories were there after a restart.

## The joystick

Port 201h counts like the real one: each axis stays high for a number of reads
that grows with its position, buttons are active low. The game measures the centre
when it starts, so in a window the joystick is always there, centred, pad or
no pad. `CONTROL.PRF` on the CD has the joystick off; the first run copies
it to `saves\` with it on.

`RB_PILOT=1` (src/pilot.c) is a test pilot: it reads where the nearest enemy is
from the game's memory and flies at it with the joystick. It is how the scripted
victories were made.

## The world redrawn (src/hd3d.c)

`rb_3E1DF` draws the sorted objects, `rb_3F9D0` one of them, `rb_3928D` a
model's polygons through `rb_2F34B`, `rb_3EF06` a sphere, `rb_39456` the
horizon and `rb_399BF` the banded one of a level camera. `tools/lift.py` calls out around
these. For each polygon the host keeps the model's own corners, and for each
object the matrix and place the pipeline had (DS:8802, DS:8804), so the redrawn picture
has none of the rounding to whole pixels. Bitmaps (smoke, explosions) and
everything drawn after the world are not redrawn: each byte of video
memory carries a mark of who wrote it last, and the redrawn world goes only where
the world's polygons did.

Between two steps each object moves from its last matrix and place to the new
one. Objects are matched by model and nearest position (99% are found);
a new view or camera does not blend. Nothing is written to the game's memory and
its time does not change: `tools/hdcheck.py` compares.

Wider views: not done. The viewport is 320 pixels wide in the same page the
cockpit art is drawn in, and the game clips and drops objects against it, so there is
nothing to show beside it.
