# Contributing

SiN Recomp is a macOS port, for Apple-silicon Macs only.

**Pull requests that add Windows or Linux support won't be accepted.** If you want SiN on another platform, you're welcome to fork the project; the licence allows it (see [LICENSE](LICENSE) and [THIRD_PARTY.md](THIRD_PARTY.md)). The Linux build script in this repository exists only to run the headless tests and isn't a supported way to play.

Bug reports and fixes for the Mac version are welcome. Please keep in mind:

- No game data in issues or pull requests: no files from SiN Gold, and no screenshots or recordings that are mostly retail art.
- Ritual's game code isn't part of this repository. Changes to it go into the port's patch (`patches/`) and must stay portability fixes only, never changes to how the game plays. [CLAUDE.md](CLAUDE.md) explains how.
- Run `sh work/engine/test_maps.sh` and `sh work/engine/test_progress.sh` before sending a change to the engine.
