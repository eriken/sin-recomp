# Source provenance and notices

SiN Recomp's own code (the engine host, the client, the tools and the tests in this repository) is licensed under the GNU General Public License, version 2 or (at your option) any later version. The full text is in [LICENSE](LICENSE). This repository includes no retail game data and none of Ritual's SiN source code.

SiN Recomp is an unofficial fan project, not affiliated with or endorsed by any holder of rights in SiN. "SiN" is a trademark of its respective owner.

| Component | Pinned source | Licence | Local changes |
| --- | --- | --- | --- |
| SiN 1.10 gameplay release (Ritual Entertainment) | [jimdose/SiN_110_Source](https://github.com/jimdose/SiN_110_Source/tree/51f633c0b4971201e320e6452db643f2ed829419) | Ritual's terms (`license.txt` and the source headers in that checkout); not GPL | patches/SiN-gameplay-macos.sinpatch (applied by work/tools/sinpatch.py) |
| Yamagi Quake II collision and world code | [yquake2/yquake2](https://github.com/yquake2/yquake2/tree/4e2ad5e7d876ed1a3f403b42e8cad5ec4f0e8769) (`src/common/collision.c`, `src/server/sv_world.c`) | GPL-2.0-or-later | work/engine/cmodel.cpp and work/engine/world.cpp, adapted for SiN BSP and entity flags |
| Quake II/Yamagi movement | [src/common/pmove.c](https://github.com/yquake2/yquake2/blob/4e2ad5e7d876ed1a3f403b42e8cad5ec4f0e8769/src/common/pmove.c) | GPL-2.0-or-later ([LICENSE-pmove.txt](work/engine/LICENSE-pmove.txt)) | work/engine/pmove.c, adapted for SiN |
| Quake II normal tables | id Software's Quake II (`anorms.h`, `anormtab.h`) | GPL-2.0-or-later | work/engine/anorms.h, work/engine/client/anormtab.h, unchanged |
| SiN BSP format reference | [bnoordhuis/bspc sinfiles.h](https://github.com/bnoordhuis/bspc/blob/6c11357e6d79a89e88cda2fe0e67c99a8923e116/sinfiles.h) | Consulted only | Used as a guide when writing the on-disk readers; nothing copied, no BSP compiler included |

## Ritual's SiN code

The SiN checkout carries `license.txt` / `license.doc` and restrictive notices in its source headers. Making the source available didn't give anyone a general right to relicense the game, and the GPL above doesn't apply to it. `prepare_sources.py` fetches it from the pinned upstream revision. The compatibility patch holds only the port's portability changes. It identifies the original files and the lines it replaces by SHA-256 hashes, without quoting them, so it carries no context or removed lines and applies only to that exact revision.

The macOS app doesn't contain Ritual's code, in source or compiled form. It carries [work/engine/gamebuild](work/engine/gamebuild): a build script, the patch, and a list of SHA-256 checksums of the original files (no code). On the player's Mac, the launcher downloads the source from the pinned upstream revision, checks every file against that list, applies the patch and compiles it with Apple's Command Line Tools into a separate library, `~/Games/SiN Recomp/game/libsin_game.dylib`, for that player's own use. The engine loads it at run time through the game/engine interface that SiN's own engine used.

## Libraries in the macOS app

| Library | Licence | How it's used |
| --- | --- | --- |
| [SDL3](https://libsdl.org) | zlib ([licenses/SDL3-zlib.txt](licenses/SDL3-zlib.txt)) | Release builds bundle Homebrew's build in `SiN Recomp.app/Contents/Frameworks` |
| [FFmpeg](https://ffmpeg.org) 7.1.1: libavformat, libavcodec, libswscale, libswresample, libavutil | LGPL-2.1-or-later ([licenses/LGPL-2.1.txt](licenses/LGPL-2.1.txt)); built without `--enable-gpl` or nonfree parts | Release builds link a minimal static build into the `sin` executable. It's built from the unmodified release tarball (`https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz`, SHA-256 pinned) by [work/tools/build_ffmpeg.sh](work/tools/build_ffmpeg.sh), which also records the exact configuration. Because the app's own source is public, anyone can rebuild and relink it with another FFmpeg. Local builds can use Homebrew's shared FFmpeg instead. |
| OpenGL, Cocoa and the other system frameworks | Part of macOS | Not bundled |

The app carries these licence texts, this file and a short notice (the GPL and the source link) inside its bundle, in `SiN Recomp.app/Contents/Resources/Licenses`.

Retail game data must come from the player's own copy of SiN Gold. It is never part of this repository or the app.
