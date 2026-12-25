# Contributing

Issues and pull requests are welcome.

## The one rule

**Nothing from the game goes in the repository.** No game files (the `.EXE`s,
the `VOLUME.00x` archive, missions, tapes, rosters), no lifted C and nothing
else from `work/`, `game/` or `saves/`, no disassembly listings. The tool ships;
its output is made on each person's machine from their own copy. `.gitignore`
covers the usual paths; check `git status` before you commit anyway.
Screenshots of the game running are fine.

## Where your code comes from

Contributions must be your own work or MIT-compatible. No cracks and no patched
executables: `tools/unpack.py` checks the CD's programs by CRC. Fixes that would
help other recomps go to [pcrecomp](https://github.com/sp00nznet/pcrecomp).

## Testing

Run headless, and never run the original programs. Before a pull request:

1. `build\Release\selftest.exe` exits with 0.
2. `py tools\hdcheck.py` and `py tools\livetest.py` end in PASS.
3. The two scripted flights in the README's *Checking it* still get there.
