# SiN Recomp

SiN (Ritual Entertainment, 1998) running natively on Apple-silicon Macs.

It uses Ritual's own game code, from the source they released, so levels, enemies, scripts and cutscenes behave as they did in the original. Only the part underneath (graphics, sound, input, loading the game's files) is new and written for macOS.

The whole campaign loads and plays, from the bank to the credits, with saving and loading, the original menus, music and cutscenes. A few modern touches are added: smooth motion at your screen's refresh rate (120 Hz on ProMotion Macs), sharper textures and smoother edges. See [what's changed](docs/progress-log.md) and [the status of each level](docs/map-status.md).

> SiN Recomp is an unofficial fan project. It is not affiliated with, endorsed by or supported by Ritual Entertainment, Activision, Nightdive Studios, GOG, Valve or any other holder of rights in SiN. "SiN" is a trademark of its respective owner and is used here only to say which game this works with. You need your own purchased copy of SiN Gold; no game data is included.

## Play

You need a Mac with Apple silicon, macOS 15 or later, and your own copy of **SiN Gold** from GOG or Steam. No game files are included.

1. Download `SiN-Recomp-<version>.dmg` from [Releases](../../releases), open it and drag **SiN Recomp** into Applications.
2. Open it. The app is signed and notarized by Apple, so macOS only asks once whether you want to open an app downloaded from the internet.
3. The first time, the launcher asks for Apple's free **Command Line Tools**: choose **Install dependencies...** and click Install in Apple's installer. SiN Recomp uses them to build SiN's game code on your Mac (see [Licence](#licence)). If Apple's installer doesn't open, click the clipboard icon beside it to copy the Terminal command, then paste it into Terminal.
4. In the launcher, import your game:
   - **GOG:** download GOG's SiN Gold installer for Mac (`sin_gold_....pkg`), choose **Import SiN Gold from GOG** and pick it. Nothing gets installed; the launcher only copies the game files out of it.
   - **Steam:** SiN Gold is a Windows game, so Steam for Mac won't install it. Valve's `steamcmd` can download it (needs [Homebrew](https://brew.sh)). Put your Steam username in place of `YOUR_STEAM_NAME`:

     ```sh
     brew install --cask steamcmd
     xattr -dr com.apple.quarantine /opt/homebrew/Caskroom/steamcmd
     steamcmd +@sSteamCmdForcePlatformType windows +force_install_dir ~/Downloads/SiN-Steam +login YOUR_STEAM_NAME +app_update 1313 validate +quit
     ```

     The `xattr` line stops macOS from wrongly reporting steamcmd as damaged. Then choose **Import SiN Gold from Steam** and pick the `SiN-Steam` folder in Downloads. A SiN Gold folder copied from a Windows PC works too.
5. Press **Play**. After an import, the launcher downloads Ritual's SiN source code from its public copy on GitHub and builds it, which takes under a minute.

The original SiN without the Gold edition isn't supported, and neither is the Wages of Sin expansion.

**Controls:** WASD to move, mouse to look, left click to fire, Space to jump, Ctrl or C to crouch, Shift to walk, E to use things (and reload), 1–9 or the mouse wheel to change weapons, Tab for the mission computer, F5 to quicksave, F9 to quickload, Esc for the menu. You can change these in Options → Controls. At a computer terminal in the game, use the arrow keys and Enter, type at the prompt, and press Esc to step away.

The imported game data is kept in `~/Games/SiN Recomp/`. Saves and settings are kept separately, in `~/Library/Application Support/SiN Recomp/`. The launcher's **Uninstall game data** removes the game data and keeps your saves and settings.

## Build it yourself

You need Xcode's command-line tools, Python 3 and [Homebrew](https://brew.sh):

```sh
brew install sdl3 pkg-config ffmpeg
git clone https://github.com/eriken/sin-recomp.git
cd sin-recomp
python3 work/tools/prepare_sources.py      # downloads Ritual's SiN 1.10 source and applies the macOS patch
sh work/engine/build_macos.sh
open work/engine/build-macos/SiN.app
```

`sh work/engine/test_maps.sh` checks that every level loads and can be played (about 3 seconds). [CLAUDE.md](CLAUDE.md) has the detailed notes: how the engine is put together, test tools and options, and what's known about the original game's behaviour.

A release is made by changing the number in `VERSION` on `main`; GitHub Actions then builds the app, packages the DMG and publishes it.

SiN Recomp is for Macs only. Pull requests adding Windows or Linux support won't be accepted; fork the project instead. See [CONTRIBUTING.md](CONTRIBUTING.md).

## Project layout

- `work/engine/`: the new engine (game services, collision, models) and `client/` (graphics, sound, menus, the Mac app), plus the test runner.
- `patches/`: the small portability patch applied to Ritual's game code.
- `work/tools/`: source setup and release tools.
- `docs/`: progress log, level status and notes.

## Licence

The code in this repository is free software under the [GNU General Public License, version 2 or (at your option) any later version](LICENSE). Some of it comes from Quake II via Yamagi Quake II, which uses the same licence.

That licence doesn't cover Ritual's SiN game code. It isn't in this repository or in the app: the app downloads it from its upstream copy and builds it on your Mac, and `prepare_sources.py` does the same for a development checkout. Ritual's own terms apply to it. Nor does it cover the game data, which comes from your own copy of SiN Gold. [THIRD_PARTY.md](THIRD_PARTY.md) lists every third-party part, its exact upstream version and its licence.

The original game's executable was studied only to make this port behave the same way and work with the original game data. None of its code was copied: the notes in this repository describe its behaviour, and everything here was written anew or comes from the sources listed above.
