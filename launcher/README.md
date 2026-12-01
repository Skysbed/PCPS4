# The launcher

| File | What it is |
|---|---|
| `pcps4_launcher.c` | The launcher: drawing, library, input, sound, the opening |
| `game_detect.h`, `game_art.h` | Finds the program in a dropped-in folder; reads PNG covers and the logo inside a Windows `.exe` |
| `hourglass.h`, `make_icon.c` | The logo, and the package icon drawn from it |
| `gen_font.py` | Bakes Figtree into `launcher_font.h` (Pillow with Raqm) |
| `gen_sounds.py`, `rec_tools.py`, `recordings/` | Cuts `launcher_sounds.h` from CC0 recordings (numpy, ffmpeg); sources in `recordings/SOURCES.md` |
| `build.sh` | Builds `launcher.prx` |
| `preview.sh`, `preview.c`, `preview_stubs.h` | Draws every screen on a computer |
| `tests.c`, `sound_test.c`, `risk_test.c` | Detection and fuzz tests; sound thread test; experimental-mode safety checks |

A game folder may contain a `pcps4.txt` (`name=`, `info=`, `exe=`, `arg=`, `env=`, `color=`, `hidden=1`, `mode=`), `cover.png` and `hero.rgb`. All are optional.

Licence: LGPL-2.1-or-later like the rest. Figtree is under the SIL Open Font License (`fonts/OFL.txt`). The recordings are CC0.
