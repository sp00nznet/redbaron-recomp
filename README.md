# Red Baron — Static Recompilation

Static recompilation of **Red Baron** (Dynamix / Sierra, 1990), the DOS version
on the 1994-95 CD, from its shipping code to C, built as a native Windows
program. The game is three programs that start each other: the menus
(`PS.EXE`), the flying (`RB.EXE`) and the mission builder (`RBMB.EXE`).
`tools/lift.py` lifts all three, with the VGA and AdLib drivers they load from
the game's archive (about 4,500 functions), and they run in one executable.
`src/` is a small model of a DOS PC (DOS, VGA, the timer, the keyboard and mouse,
an OPL2) for them to run on. No DOSBox, no emulator.

Built on the [pcrecomp](https://github.com/sp00nznet/pcrecomp) toolchain, whose
16-bit decoder and lifter do the work, no IDA. The runtime comes from the
[Stunts recomp](https://github.com/sp00nznet/stunts-recomp).

![Guns firing in a banked turn, recompiled](docs/screenshots/firing.png)

## Getting Started

You need **your own Red Baron CD** (the one that also holds *A-10 Tank Killer*),
or an `.iso` of it. Nothing from the game is in this repository or downloaded
for you; everything is built on your machine from your copy. A hard disk copy
with the Expansion Disk on it has older programs, and setup says so.

### The setup script

1. Download this repository (the green **Code** button, then **Download ZIP**)
   and unzip it somewhere with 1 GB free.
2. Double-click **`Setup.cmd`**.
3. Play with the **`Red Baron`** shortcut in that folder.

The script checks for Python 3, CMake, git and the Visual Studio 2022 C++
compiler and asks before installing any of them (`-Yes` answers yes to every
install), fetches the pcrecomp toolkit beside this folder, asks where your CD
is (`Setup.cmd -Game D:\` or `-Game RedBaron.iso` skips the question), copies
the game into `game\`, lifts, builds and runs the self-test. A rerun skips
finished steps; if it stops, it says why, and the details are in `setup.log`.

### By hand

Prerequisites: Windows 10/11, Python 3.10+, CMake 3.20+, Git, Visual Studio
2022 (or its Build Tools) with *Desktop development with C++*.

```
git clone https://github.com/sp00nznet/pcrecomp ..\pcrecomp
py tools\unpack.py RedBaron.iso
py tools\lift.py
cmake -B build -A Win32 -DPCRECOMP_HOME=..\pcrecomp
cmake --build build --config Release -- -m
build\Release\redbaron.exe
```

This needs a pcrecomp `main` of 23 December 2026 or later; Setup says so if yours
is older. Lifted code goes to `work\` and is never committed. Rosters, tapes and settings
the game writes go to `saves\`; `game\` is only read.

**Playing.** The mouse, or the arrow keys and Enter, work the menus. In the air
the arrow keys are the stick, Space fires, F2 to F4 look around, F5 to F9 are the
outside views, F10 the detail and Time Scale panel, Esc leaves. The rest is in the
manual on your CD. The window is the shared pcrecomp presenter's: F11 or Alt+Enter
toggles fullscreen, F12 changes the scaling, Ctrl+Shift+F10 or a right-click on
the black bars opens its menu (F9 and F10 stay the game's), and its settings are
kept in `redbaron.ini` beside the program. Options are listed at the top of [`src/main.c`](src/main.c).

## What the recompilation changes

**The tempo no longer depends on the computer.** The game steps the war by the
time each frame took to draw, but never by less than a fixed minimum, so its
speed followed the CPU. Here every frame is held to that minimum: 19.7 frames a
second as shipped, and the war runs at the rate the game's own Time Scale slider
says. Tapes in the mission recorder play at the length they were recorded
at. How that was worked out: [docs/STATUS.md](docs/STATUS.md#pace).

**A joystick, and a pad on it.** The game port answers as a joystick with rudder
and throttle. The left stick flies, the right one is the rudder and the throttle (so are
the triggers), A fires, B holds the rudder on the stick, X clears a jam,
Y goes outside, LB and RB look around, Start is Esc and Back is F10.
Everything but the sticks and triggers can be changed in `controller.ini`. The CD's settings say
"joystick off"; the first run turns it on, and the game's Preferences
turn it off again. Alt+C in the air is the game's own calibration.

**Closing the window after a mission keeps it.** The game writes a career only when
the next flight starts or at its own Quit. When the window closes
on the pages after a mission, they are answered with Enter until the mission has
counted, and the roster is saved as Quit does it; the one before stays as
`ROSTER.BAK`. **A career mission still being flown is lost.**

**Two settings, both off at first**, in the window's menu:

- *World at the window's resolution*: sky, ground and aircraft are drawn again from
  the game's own polygons at the window's size. The cockpit, the gauges, smoke
  and messages stay the game's pixels, scaled.
- *Smooth motion between the game's frames*: the world is drawn between the last two of the
  19.7 steps a second, at your screen's rate, one step (51 ms) behind. The game
  still steps as it did.

`--classic` runs without either. The view is not made wider: the game
clips its world and draws its cockpits to 320 pixels.

**A Nintendo 3DS port?** Plausible on the New 3DS. In flight the game takes
4.6% of one core of a Ryzen 5 7600X, 2.1% (1.1 ms a frame) without the sound
chip. Taking an 804 MHz ARM11 as 25 to 35 times slower (an estimate, not a
measurement), a frame is 27 to 38 ms there, inside the 51 ms it has; the sound
would need the second core or a cheaper synth. The original 3DS would manage
about 10 frames a second, which the game's variable step allows for.

## Status

**Playable, by script.** Title, menus, single missions, careers, the mission
recorder and the mission builder run from the lifted code. All of it was tested
by script on our test machines: nobody has played it through by hand, listened to
it, or tried it with a real joystick or pad yet. There is no Linux or macOS build.

| Area | State |
|---|---|
| Version | The CD's programs of June 1994, VGA and AdLib |
| Lift (`tools/lift.py`) | About 4,500 functions; pcrecomp's own decoder |
| Title, credits, menus | Working |
| Flying | Working: stick, guns, look and outside views, enemies that shoot back |
| Career | Missions fly one after another; victories and medals reach the pilot's record and are there after a restart |
| Ending a mission | Victory, crash, death or return to base, through to the debriefing |
| Mission recorder and builder | A mission recorded, saved and played back; one built, saved and flown |
| Sound | AdLib (OPL2 via ymfm, BSD-3-Clause); measured, not listened to. No MT-32, no Sound Blaster speech |
| Joystick, pad | Working with scripted input, with the game's own calibration |

The details, and each wall and its fix: [docs/STATUS.md](docs/STATUS.md).

### Checking it

```
build\Release\redbaron.exe --headless --mute --seconds 24 --keys "3000:ESC,5000:ENTER,8000:CLICK@200;188,12000:ENTER,16000:DOWN,17000:ENTER,19000:RIGHT+900,21500:SPACE+3000" --shot-at "22300:firing.bmp"
```

Headless runs are deterministic: no window, no sound device, frames from the
game's framebuffer. That one flies against Richthofen, banks right and fires.
This one sets the realism to Expert, dives into the ground and goes through the
debriefing to the main menu:

```
build\Release\redbaron.exe --headless --mute --save work\crash --seconds 97 --keys "3000:ESC,6000:DOWN,7000:ENTER,10000:ENTER,13000:CLICK@177;185,15000:CLICK@270;41,16500:CLICK@256;174,19000:CLICK@276;185,22000:DOWN,23000:ENTER,27000:UP+20000,50000:ENTER,70000:ENTER,80000:ENTER,90000:ENTER" --shot-at "87000:debriefing.bmp,95000:menu.bmp"
```

`py tools\livetest.py` runs the normal window on an invisible desktop and flies
with real key messages. `py tools\hdcheck.py` flies one script with and without the
two settings and compares the game's memory and pictures.

## Screenshots

All from the recompiled game's own frames.

![Richthofen shot down: the world at 1280x960, over the game's own cockpit](docs/screenshots/hd.png)

| | |
|---|---|
| ![Title](docs/screenshots/title.png) | ![Main menu](docs/screenshots/menu.png) |
| ![A career mission](docs/screenshots/career.png) | ![The outside view](docs/screenshots/chase.png) |
| ![The debriefing](docs/screenshots/debriefing.png) | ![The mission recorder](docs/screenshots/recorder.png) |
| ![The mission builder](docs/screenshots/builder.png) | ![Three victories in a pilot's record](docs/screenshots/record.png) |
| ![Three victories in a debriefing](docs/screenshots/victory.png) | ![The outside view at 1280x960](docs/screenshots/hd-chase.png) |

## Credits and references

- [ymfm](https://github.com/aaronsgiles/ymfm) by Aaron Giles (BSD-3-Clause)
  for the OPL2.

## Contributors

See [CONTRIBUTORS.md](CONTRIBUTORS.md) for who did what, and
[CONTRIBUTING.md](CONTRIBUTING.md) before you send something.

## License

MIT for the code in this repository ([LICENSE](LICENSE)); ymfm is BSD-3-Clause.
See [NOTICE.md](NOTICE.md). Red Baron itself is not included and remains its
owners'.
