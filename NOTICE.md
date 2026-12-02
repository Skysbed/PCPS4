# PCPS4 licensing

PCPS4 is open source, and free to use, study, change and share. It is not for sale: nobody may sell PCPS4 or charge for copies of it.

Two licences apply, depending on the part:

| Part | Licence |
|---|---|
| The Wine engine and everything built into it: `build-ps4-module/`, `wineps4/`, `wine-ps4-shims/`, `wine-ps4-all-changes.patch`, `wine-ps4-audio-driver.patch` | LGPL-2.1-or-later (`LICENSE`), the same as Wine |
| Everything else written for PCPS4: `launcher/`, `eboot-src/`, `tools/`, `steam/`, `docs/` and the documentation files | PolyForm Noncommercial 1.0.0 (`LICENSE-POLYFORM-NC.md`) |
| `mesa-radv-orbis-changes.patch` | MIT, the same as Mesa |
| Third-party files listed below | their own licences |

Required Notice: Copyright Skysbed (https://github.com/Skysbed)

The PolyForm Noncommercial licence lets anyone use, change and share that code for any noncommercial purpose: personal use, study, hobby projects, and noncommercial organisations. Selling it, or using it in a paid product or service, needs written permission from the copyright holder.

The Wine parts stay under LGPL-2.1-or-later, as Wine's own licence requires, and that licence adds no further restrictions.

## Earlier releases

Versions published before this change were offered under LGPL-2.1-or-later as a whole, and anyone who already has one keeps those rights. The terms above apply from this change onward.

## The PCPS4 name and logo

The name "PCPS4" and its logo identify the official builds from https://github.com/Skysbed/ps4-windows-games. Changed versions and forks are welcome under the licences above, but they must use a different name and logo, and must not present themselves as official PCPS4 builds. Saying a fork is "based on PCPS4" is fine.

## Third-party parts

- **Wine** (https://www.winehq.org): LGPL-2.1-or-later. The `.patch` files and the Wine modules change Wine.
- **prospero-win** (https://github.com/mpereiraesaa/prospero-win): LGPL-2.1-or-later. Files taken from it or derived from it: `build-ps4-module/pw_wine_dl.c`, `pw_wine_dl-ps4.patch`, `pw_wine_dmem_core.c`, `pw_wine_dmem_ps4.c`, `inc/pw_wine_dmem.h`, `wineps4audio/pw_audio_mix.c`, `wineps4audio/pw_audio_mix.h`, `wineps4audio/include/prospero_win.h`, `wineps4audio/unix.c`. The generated `*_desc.c` files come from its descriptor generator.
- **WinePS4** (https://github.com/iHaiDeeZ/WinePS4): LGPL-2.1-or-later. `build-ps4-module/ps4_ifaddrs.c` is ported from it.
- **Mesa** (https://mesa3d.org): MIT. `mesa-radv-orbis-changes.patch` changes Mesa's RADV driver.
- **FreeBSD** (https://www.freebsd.org): BSD licence. Some headers in `wine-ps4-shims/` (for example `machine/trap.h` and `sys/cdio.h`) are copies of FreeBSD system headers.
- **OpenOrbis PS4 Toolchain** (https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain): `build-ps4-module/link_ps4mod.x` comes from its linker scripts, under that project's licence.
- **Figtree font** (https://github.com/erikdkennedy/figtree): SIL Open Font License 1.1 (`launcher/fonts/OFL.txt`).
- **Sounds** in `launcher/recordings/`: Creative Commons 0, from Freesound. Sources are in `launcher/recordings/SOURCES.md`.
- **puff.c** by Mark Adler (zlib licence): the inflate decoder in `launcher/game_art.h` is modelled on it. Copyright (C) 2002-2013 Mark Adler. This software is provided 'as-is', without any express or implied warranty; see https://github.com/madler/zlib/blob/develop/contrib/puff/puff.c for the full zlib licence.

PCPS4 does not include or distribute the Steam client, any game, or any Sony or Microsoft software.
