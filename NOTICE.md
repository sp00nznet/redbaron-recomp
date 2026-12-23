# Notice

The MIT license in [LICENSE](LICENSE) covers what is ours in this repository:
the runtime, the lifter driver, the setup scripts, the tests and the
documentation. It does not cover the game.

*Red Baron* is © 1990-1995 Dynamix and Sierra On-Line, and is not ours to
license. Its programs, data and disc are not in this repository and are
excluded by `.gitignore`. The screenshots show the running game.

- You need your own copy of the game to use any of this. Setup copies your CD's
  files into `game/`; the pipeline reads them from there.
- Lifted code is a derivative work of the program it came from. Anything the
  pipeline writes into `work/` carries whatever license the original carries,
  not this one. The MIT grant stops at our own work.

## Third-party code

| Path | Upstream | License |
|---|---|---|
| `third_party/ymfm/` | [ymfm](https://github.com/aaronsgiles/ymfm), © 2021 Aaron Giles; OPL family sources only, unmodified | BSD-3-Clause, [third_party/ymfm/LICENSE](third_party/ymfm/LICENSE) |

The runtime (`src/`) and `tools/lift.py` began as the
[Stunts recomp](https://github.com/sp00nznet/stunts-recomp)'s, our own MIT
work. The build uses, but does not include, the
[pcrecomp](https://github.com/sp00nznet/pcrecomp) toolkit (MIT).
