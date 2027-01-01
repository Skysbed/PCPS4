<p align="center"><img src="launcher/art/icon0.png" width="200" alt="PCPS4 hourglass logo"></p>

# PCPS4: Windows games on your PS4

**Run PC (Windows) games on a jailbroken PS4.**

<p align="center">
  <a href="https://skysbed.github.io/PCPS4/donate/"><img alt="Support PCPS4" src="https://img.shields.io/badge/Support_PCPS4-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white"></a>
  &nbsp;
  <a href="https://github.com/Skysbed/PCPS4/releases/tag/v0.5.1-alpha"><img alt="Download v0.5.1-alpha" src="https://img.shields.io/badge/Download_v0.5.1--alpha-2F81F7?style=for-the-badge&logo=github&logoColor=white"></a>
</p>

<p align="center">
  <a href="https://skysbed.github.io/PCPS4/">Website</a> &nbsp;·&nbsp;
  <a href="#install-pcps4-and-add-your-first-game">Install</a> &nbsp;·&nbsp;
  <a href="#what-works-today">What works</a> &nbsp;·&nbsp;
  <a href="#support-pcps4">Donate</a> &nbsp;·&nbsp;
  <a href="https://github.com/Skysbed/PCPS4/discussions/categories/q-a">Get help</a>
</p>

## Coming next: PCPS4 Desktop

![The PCPS4 desktop](docs/pcps4-desktop.png)

The next version is planned for between 9 and 15 January. That's an estimate, and I'll try my best to make it. It isn't out yet, so v0.5.1 is still the one to download for now.

- **Desktop:** your PS4 can open into a real desktop where you use Windows programs like on a PC. The launcher stays for gaming, and you can switch between the two.
- **Saves:** PCPS4 keeps copies of your saves, so you can go back to an earlier one if something goes wrong.
- **Steam:** I'm working on signing in, downloading the games you own and playing them, without copying everything over yourself.
- **Graphics:** a lot of driver fixes, and many small things that make PCPS4 nicer to use.

[Read more and join in](https://github.com/Skysbed/PCPS4/discussions/9)

**Compatibility in v0.5.1-alpha.** PCPS4 is a work in progress. Most Windows games may still fail to load, show a black screen, or exit before the first frame. The launcher can recognize a game even when the PS4 graphics driver or the Windows compatibility layer lacks a feature its engine needs. The [tested games below](#what-works-today) list results from specific builds. We’ll update those results as compatibility improves. **Use it at your own risk:** see the [disclaimer](#disclaimer).

> ### 🎄 An early Christmas present
> I thought a handful of people would ever see this. Thousands of you downloaded it.
> So this is for you: a completely new launcher, and our official logo. Thank you, and merry Christmas.

## Launcher preview

![Animated tour of PCPS4 Home, Library, and Settings](docs/launcher-tour.gif)

[Open the full-resolution tour with sound](docs/launcher-preview-final.mp4) · [Download the MP4](https://github.com/Skysbed/PCPS4/raw/refs/heads/main/docs/launcher-preview-final.mp4)

The preview shows the launcher with an example library. Games are supplied separately. Steam is in development and the v0.5.1-alpha package cannot launch it.

## Launcher features

- A new look with its own opening, smooth animation and sound.
- **Drop a game in:** copy a game's folder to `/data/pcps4/games` over FTP and it shows up by itself. No setup file needed.
- **Logos by themselves:** each game's logo is read from its own `.exe`. Put a `cover.png` in the folder to use your own.
- It tells you when a game is still copying, is 32-bit (not supported yet) or is missing its program.
- It warns you before starting a multi-process game (still a work in progress), which can make the PS4 stop responding.

## Install PCPS4 and add your first game

1. **Install the launcher.** Get `PCPS4-launcher-0.5.1.pkg` from the [v0.5.1-alpha release](https://github.com/Skysbed/PCPS4/releases/tag/v0.5.1-alpha) and install it with GoldHEN’s Package Installer. If you’re upgrading, follow the instructions on the release page.
2. **Prepare the game on your computer.** Use an installed or extracted **64-bit Windows game** you own. Find the folder containing the game’s executable and keep its DLLs, data folders, and other files together.
3. **Copy the entire game folder to the PS4.** Enable FTP in GoldHEN, then connect from an FTP client on the same network using the address and port GoldHEN displays. Open `/data/pcps4/games/` (create the folder if needed) and upload one folder per game. For example, the finished layout on the PS4 could look like this:

   ```text
   /data/pcps4/games/
   └── MyGame/
       ├── MyGame.exe
       ├── MyGame_Data/
       └── other files that came with the game
   ```

4. **Open PCPS4 and select the game in Library.** Wait for the transfer to finish, then press **✕** to play. If the tile is missing, choose **Settings → Look for games again**. If it reports a missing program, check that the game folder contains the extracted Windows executable.

If a game still won’t start, include the game name, PKG version, and exact launcher message when asking in [community Q&A](https://github.com/Skysbed/PCPS4/discussions/categories/q-a).

## What works today

**Public download · v0.5.1-alpha.** The released PKG includes the redesigned launcher and the v0.1.0 game runtime. It detects folders containing 64-bit Windows games and displays their covers. In-game audio and the Steam client are still pending a runtime release. See the [release notes](https://github.com/Skysbed/PCPS4/releases/tag/v0.5.1-alpha) when comparing your results.

**Development build · tested on PS4.** These results come from the project console. Games were tested on different runtime revisions.

| Game or feature | Observed on the development console |
|---|---|
| Minecraft: Java Edition 26.3 | About 60 FPS in a 1080p Vulkan world. World saving and game sound work. The multiplayer list showed pings for Hypixel and CubeCraft. |
| Horizon | Playable in a world with the controller through Windows.Gaming.Input. Worlds save, and preloading game resources speeds up startup. No sound yet. |
| SuperTuxKart 1.5 | The 64-bit Windows build runs with Vulkan and with Direct3D 9 through DXVK. |
| Muck | In one on-console session the overlay showed about 60 FPS at Ultra settings and 99% GPU utilization. Performance varies by scene, and some builds crash at startup. |
| Steam | Sign-in, the Library, the Store, and game downloads work. Just Act Natural reached its menu and started Steamworks with Steam running in the background. Starting games from Steam is still being worked on. |
| Input and audio | XInput and Windows.Gaming.Input can read the DualShock 4. A keyboard/mouse mapping covers games that need it. Game sound plays through the PS4 in Minecraft; other games are still being checked. |

## Support PCPS4

I build PCPS4 on my own, and every build is free for anyone to use. It has taken countless
late nights, a lot of my own money, and more crashes than I can count. If PCPS4 has brought
your PS4 back to life, or saved you buying a gaming PC, I'd be really grateful if you chipped
in. Any amount helps.

- **Crypto:** send **USDC** on the **Base** network to

  `0x4918ddd712990b7a52c20c35af2227f5d1d6757f`

  <img src="docs/donate/usdc-base-qr.svg" width="160" alt="QR code of the PCPS4 USDC address">

  Only send USDC. Base is best (fees are cents); Polygon, Arbitrum and Optimism also reach
  this address (on Polygon, native USDC, not USDC.e). Solana and Tron can't.

  > **This README is the official source for this address.** It starts `0x4918dd` and ends
  > `d6757f`. If a page, video or message shows a different address for PCPS4, it isn't me.
  > I'll never DM you an address.

- **PayPal or card:** [donate with PayPal or any card](https://www.paypal.com/donate/?hosted_button_id=VFNU9ZJ99MYXY), one-off or monthly. PayPal shows the name **INNONET**: that's the business account that collects PayPal donations for PCPS4.

The current goal is Claude Ultra (US$200/month), then ChatGPT Pro (US$500/month, for Codex):
the two AI coding tools that do a lot of the heavy lifting on PCPS4. After that, donations keep
the test PS4 running, and the rest supports me so I can keep working on it.
[See the goal and step-by-step help](https://skysbed.github.io/PCPS4/donate/).

Can't donate? Starring the repo, sharing PCPS4 or reporting a bug helps too. Thank you. ❤️

---

# For developers

## Development priorities

- Make Steam game launches reliable from installation through first-time setup and gameplay.
- Check frame times, input, and audio across more games, and rerun games after shared runtime changes.
- Extend compatibility to 32-bit Windows games and continue testing PS4 Pro mode.

For build history and technical details, see [the porting notes](WINE_PS4_STATUS.md). For help with the public release, see [the installation guide](INSTALL.md) or [ask the community](https://github.com/Skysbed/PCPS4/discussions/categories/q-a).

## How it works

PCPS4 runs Wine on Orbis OS. A native launcher starts the game, Wine provides the Windows APIs, and Mesa RADV sends Vulkan work to the PS4 GPU. DXVK translates Direct3D 8 through 11 to Vulkan. OpenGL uses Mesa Zink.

The public runtime hosts Wine and its server inside the PS4 app. Development builds can also run helper processes for Steam while the main app handles game rendering.

## What's in this repository

| Path | What it is |
|---|---|
| `wine-ps4-all-changes.patch` | The complete diff against upstream Wine that makes it build and run for PS4 (129 files; includes bring-up instrumentation) |
| `mesa-radv-orbis-changes.patch` | Changes to the RADV ORBIS Mesa tree (base commit `1a59cc1`): splitting submissions larger than one console IB, video-out handover between swapchains, BGRA scan-out, copy-mode scan-out without overwriting queued frames, a bounded image acquire |
| `build-ps4-module/` | Per-module build pipeline: linker script (16 KiB alignment), TLS stripping, PRX descriptor generation, packaging manifest, the RADV/`win32u`/`winevulkan` link shims, an import-tag verifier, the `scePad` XInput module, the controller-as-keyboard/mouse module, the kernel-pipe fallback, the GPU submit keepalive, the PS4 direct-memory backend, and the module build scripts |
| `eboot-src/` | The bootstrap: runs the launcher, then loads `ntdll.prx` (from `/data/pcps4` if present) and calls `__wine_main`; returns to the launcher when a game exits |
| `launcher/` | The native PS4 game launcher (drawn in software, sound, `scePad` input), its logo, font and sounds. See [launcher/README.md](launcher/README.md) |
| `tools/` | On-console test programs (filesystem, clock and wait accuracy, OpenGL), a Java thread-dump agent, and the Minecraft download/arguments scripts |
| `wine-ps4-audio-driver.patch`, `wineps4/` | The Wine audio driver for the PS4 (sound through `sceAudioOut`) |
| `steam/` | Notes and the launcher tile for the Steam client (in development) |
| `wine-ps4-shims/` | Headers and shims for the gaps between Wine and OrbisOS/FreeBSD 9 |
| `WINE_PS4_STATUS.md` | Build recipe + status; start here to understand the port |
| `BUILD.md` | Step-by-step guide to build the whole thing from source |

## Build and diagnostic requirements

- A **jailbroken PS4** ([GoldHEN](https://github.com/GoldHEN/GoldHEN)) with the
  FTP and klog plugins enabled.
- Build tools on a host machine: the OpenOrbis toolchain, orbis-compat, and
  host Wine build tools (see `BUILD.md` for the exact steps).
- The console address is read from `PCPS4_CONSOLE_IP` at runtime; nothing here
  hardcodes an address:

  ```bash
  export PCPS4_CONSOLE_IP=<the PS4's address on your local network>
  python3 build-ps4-module/klog_capture.py klog.txt 120
  ```

## Credits and standing on shoulders

This project is assembled from, and impossible without, these projects:

- [Wine](https://gitlab.winehq.org/wine/wine) (LGPL-2.1-or-later) — the whole
  Windows compatibility core
- [Mesa](https://gitlab.freedesktop.org/mesa/mesa) — its RADV driver is the GPU
  backend behind the libvulkan bridge
- [orbis-ports/mesa-ps4](https://github.com/orbis-ports/mesa-ps4) — the
  reference for cross-building Mesa for Orbis OS
- [orbis-ports/orbis-compat](https://github.com/orbis-ports/orbis-compat) and
  [orbis-ports/orbis-porting-kit](https://github.com/orbis-ports/orbis-porting-kit)
  (both now archived, superseded by orbis-ports/orbsdk) — the PS4 platform layer
  (libc and pthread shims, toolchain files) the PS4 modules here were built with
- [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain)
  — the homebrew SDK (linker scripts, `create-fself`, `create-gp4`, PKG tools)
- [PS4-OpenGNM](https://github.com/PS4-OpenGNM) —
  [opengnm](https://github.com/PS4-OpenGNM/opengnm) and
  [opengnm-psbc](https://github.com/PS4-OpenGNM/opengnm-psbc) for GNM command
  submission and the shader compiler; our earlier
  experiments with its [vulkan-ps4](https://github.com/PS4-OpenGNM/vulkan-ps4) driver taught us most
  of the DXBC/GNM lessons before RADV took over
- [prospero-win](https://github.com/mpereiraesaa/prospero-win) and
  [PS5_Mesa](https://github.com/mpereiraesaa/PS5_Mesa) — the PS5-side ports that
  proved this exact Wine + DXVK + RADV stack on PS5 hardware first; the
  in-process wineserver approach comes from their work
- [DXVK](https://github.com/doitsujin/dxvk) — D3D→Vulkan layers, as on PC and PS5
- [GoldHEN](https://github.com/GoldHEN/GoldHEN) — the jailbreak environment
  (FTP for package install, klog for kernel-level logs)

### See also

- [playden-ps5](https://github.com/leolobato/playden-ps5) — Steam + Wine on a
  jailbroken PS5, built on the same underlying stack; a PS4 equivalent is the
  gap this project targets.

## Disclaimer

- **Use at your own risk.** PCPS4 is a work in progress. It comes as is, with no warranty, and I'm not liable for any damage or loss from using it, as far as the law allows. It can freeze the console, and it could lose save data or other data on the PS4. Back up anything you care about first.
- **Your console, your choice.** PCPS4 needs a PS4 that is already jailbroken. It doesn't include or provide any jailbreak or exploit. Jailbreaking is your own decision and may void your console's warranty.
- **Only use games you own.** PCPS4 includes no games, and I won't help anyone get them. Don't use it for piracy.
- **Online services.** Using Steam or online games through PCPS4 may break those services' terms, and anti-cheat systems may flag your account. Doing so is at your own risk.
- **Not affiliated.** PCPS4 is an independent project, not affiliated with or endorsed by Sony Interactive Entertainment, Microsoft, Valve or any game developer. PlayStation and PS4 are trademarks of Sony Interactive Entertainment; Windows and DirectX are trademarks of Microsoft; Steam is a trademark of Valve. All other trademarks belong to their owners and are used only to describe compatibility.
- **No Sony or Microsoft software is included.** PCPS4 uses Wine, Mesa and DXVK, which are written independently, not Windows or PlayStation system files.

## License

PCPS4 is free and its source is public, but it is not for sale. The Wine engine parts stay
LGPL-2.1-or-later like Wine itself (`LICENSE`). Everything else written for
PCPS4 (the launcher, the boot loader, tools and docs) is under the PolyForm
Noncommercial 1.0.0 licence (`LICENSE-POLYFORM-NC.md`): use it, change it and
share it freely, but don't sell it. The Mesa patch is MIT like Mesa, and
third-party files keep their own licences. Forks are welcome under a different name.
[NOTICE.md](NOTICE.md) has which licence covers which folder, the third-party
parts, and the rule for the PCPS4 name and logo.
