# Changelog

## [0.1.0] - 2026-12-25

- The CD's three programs (`PS.EXE`, `RB.EXE`, `RBMB.EXE`, June 1994) and the
  VGA and AdLib drivers from its archive, lifted to C and linked in one
  executable; `GCD.COM`'s chaining is reproduced by the host.
- Title, menus, single missions, careers, the mission builder and the mission
  recorder run.
- Missions end: crash, death or return to base, the debriefing, and the career's
  next mission.
- Fixed: AdLib notes that the driver ended and began again in one timer interrupt
  reached the emulated chip as one held note, which died away. From the title to the
  end of a flight, 19 of 102 were lost; now none are.
- Fixed: a false band across the ground in steep dives, and a "SHELL system error"
  on starting a Balloon Defense mission.
- The flying loop keeps the game's own tempo on any machine, and tapes play at
  the length they were recorded at.
- Joystick and pad on the game port, with the game's own calibration;
  `controller.ini` remaps the buttons.
- Closing the window after a career mission saves it.
- Settings, off by default: the 3D world at the window's resolution, and drawn
  between the game's frames. `--classic` turns both off.
- Seen working: victories and their medal in the career's record, a tape recorded and
  played back, a mission built, saved and flown.
- `Setup.cmd`: from your CD (or its image) to a shortcut. It takes a folder holding
  the `.iso` too, and says so when the pcrecomp beside it is too old.
- The launcher's files, and the installer workflow.
- What F11, F12 and the settings menu change in `--classic` is no longer saved over your own settings.
