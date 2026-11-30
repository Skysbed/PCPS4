# Installing PCPS4 on a jailbroken PS4

## You need

- A jailbroken PS4 with [GoldHEN](https://github.com/GoldHEN/GoldHEN) and its **FTP** server on. Tested on one console: a base PS4.
- A computer on the same network, with any FTP app.
- About 1 GB free.

## Install

1. Download the `.pkg` from [Releases](../../releases).
2. Copy it to `/data/pkg/` on the PS4 over FTP (port 2121), or put it on a USB drive.
3. In **GoldHEN > Package Installer**, install it. If PCPS4 is already installed, delete the app first. Your games in `/data/pcps4` stay.
4. Open **PCPS4**.

## Add a game

Copy the game's whole folder into `/data/pcps4/games/`. It appears in the launcher once copying has finished.

- **64-bit Windows games only.** You bring your own games; none are included.
- Press **Triangle** on a game to choose a different program if the wrong one was picked.
- For arguments, environment settings or several ways to run, add a `pcps4.txt`. See [launcher/README.md](launcher/README.md).
- For Minecraft: Java Edition, see "Running Minecraft" in [WINE_PS4_STATUS.md](WINE_PS4_STATUS.md).

## Going back

The launcher can be replaced on its own: a `launcher.prx` in `/data/pcps4/sce_module/` is used instead of the packaged one. Delete or rename that file to go back.

## Reporting a problem

Open an [issue](../../issues) with your **PS4 model, firmware, GoldHEN version, PCPS4 version and the game**, what happened, and `/data/pcps4/launcher.log`. Remove network addresses before posting.
