#!/bin/sh
# macOS (Apple silicon) build: the original gameplay library as a dylib and the
# SiN app (engine host + SDL3/OpenGL client). Needs Xcode command-line tools,
# pkg-config, SDL3 and FFmpeg (brew install sdl3 pkg-config ffmpeg).
#   sh work/engine/build_macos.sh && work/engine/build-macos/sin
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
SRC="$HERE/../source/sin-game"
OUT="${OUT:-$HERE/build-macos}"
[ -f "$SRC/g_main.cpp" ] || { echo "Run python3 work/tools/prepare_sources.py first"; exit 1; }
mkdir -p "$OUT/obj"
ASSERTS=$([ "${SIN_ASSERTS:-0}" = 1 ] && echo "" || echo "-DNDEBUG")
# -fno-delete-null-pointer-checks: the 1998 code tests references against NULL
# (Archiver::WriteEvent "if ( &ev == NULL )"); clang would delete those checks.
GAMEFLAGS="-O1 -g $ASSERTS -fPIC -DSIN -DC_ONLY -include $HERE/compat_gcc.h -fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks -w -I$SRC"
CXXGAME="-std=gnu++98 -fms-extensions -fdelayed-template-parsing -Wno-microsoft-template -Wno-writable-strings"
JOBS=$(sysctl -n hw.ncpu 2>/dev/null || echo 8)
# Per-file compile script (macOS xargs limits command lines to 255 bytes with -I).
cat > "$OUT/compile_one.sh" <<SCRIPT
#!/bin/sh
f="\$1"
o="$OUT/obj/\$(basename "\$f" | sed 's/\\.[^.]*\$//').o"
[ "\$o" -nt "$SRC/\$f" ] && exit 0
case "\$f" in
*.c) exec clang -std=gnu99 $GAMEFLAGS -c "$SRC/\$f" -o "\$o" ;;
# actor.cpp defines 'inline' members that other files call; keep out-of-line copies.
actor.cpp) exec clang++ $CXXGAME $GAMEFLAGS -fno-inline -c "$SRC/\$f" -o "\$o" ;;
*) exec clang++ $CXXGAME $GAMEFLAGS -c "$SRC/\$f" -o "\$o" ;;
esac
SCRIPT
xargs -P "$JOBS" -n 1 sh "$OUT/compile_one.sh" < "$HERE/game_sources.txt"
clang++ -dynamiclib -o "$OUT/libsin_game.dylib" "$OUT"/obj/*.o
SDL_CFLAGS=$(pkg-config --cflags sdl3)
SDL_LIBS=$(pkg-config --libs sdl3)
# FFmpeg plays SiN's movies (Cinepak and Indeo 5): Homebrew's (brew install
# ffmpeg), or with FFMPEG_PREFIX the minimal static one from
# work/tools/build_ffmpeg.sh (release builds: nothing to bundle).
AV_PKGS="libavformat libavcodec libswscale libswresample libavutil"
if [ -n "${FFMPEG_PREFIX:-}" ]; then
	AV_CFLAGS=$(PKG_CONFIG_PATH="$FFMPEG_PREFIX/lib/pkgconfig" pkg-config --cflags $AV_PKGS)
	AV_LIBS=$(PKG_CONFIG_PATH="$FFMPEG_PREFIX/lib/pkgconfig" pkg-config --libs --static $AV_PKGS)
else
	AV_CFLAGS=$(pkg-config --cflags $AV_PKGS)
	AV_LIBS=$(pkg-config --libs $AV_PKGS)
fi
# The version (repository VERSION file) goes into the app: launcher and Info.plist.
VERSION=$(cat "$HERE/../../VERSION" 2>/dev/null || echo 0.0.0)
ENGFLAGS="-std=c++17 -O2 -g $ASSERTS -Wall -Wno-unused-function -Wno-deprecated-declarations -DSIN -DC_ONLY -include $HERE/compat_gcc.h -I$SRC -I$HERE -DSIN_RECOMP_VERSION=\"$VERSION\""
clang -std=gnu99 -O2 $ASSERTS -DSIN -DC_ONLY -include "$HERE/compat_gcc.h" -I"$SRC" -w -c "$HERE/pmove.c" -o "$OUT/engine_pmove.o"
clang -std=gnu99 -O2 $ASSERTS -DSIN -DC_ONLY -include "$HERE/compat_gcc.h" -I"$SRC" -w -c "$SRC/q_shared.c" -o "$OUT/engine_q_shared.o"
clang++ $ENGFLAGS $SDL_CFLAGS $AV_CFLAGS -o "$OUT/sin" "$HERE/client/main_sdl.cpp" "$HERE/client/movie.cpp" "$HERE/client/launcher.cpp" "$HERE/client/gamedata.cpp" "$HERE/client/renderer.cpp" "$HERE/client/sound.cpp" "$HERE/client/effects.cpp" "$HERE/client/hud.cpp" "$HERE/client/sprites.cpp" "$HERE/client/menu.cpp" "$HERE/client/screentext.cpp" "$HERE/client/terminal.cpp" "$HERE/client/images.cpp" \
	"$HERE/client/glapi.cpp" "$HERE/engine.cpp" "$HERE/imports.cpp" "$HERE/fs.cpp" "$HERE/cmodel.cpp" "$HERE/world.cpp" \
	"$HERE/models.cpp" "$OUT/engine_pmove.o" "$OUT/engine_q_shared.o" $SDL_LIBS $AV_LIBS -framework OpenGL
# Headless test runner (no window): sin_headless, used by test_maps.sh.
clang++ $ENGFLAGS -o "$OUT/sin_headless" "$HERE/headless.cpp" "$HERE/client/terminal.cpp" "$HERE/engine.cpp" "$HERE/imports.cpp" "$HERE/fs.cpp" \
	"$HERE/cmodel.cpp" "$HERE/world.cpp" "$HERE/models.cpp" "$OUT/engine_pmove.o" "$OUT/engine_q_shared.o"
# App bundle so it can be launched from Finder/open (logs go to build-macos/sin.log).
APP="$OUT/SiN.app"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp "$OUT/sin" "$OUT/libsin_game.dylib" "$APP/Contents/MacOS/"
# The app's own icon (an original drawing, icon/AppIcon.svg; no SiN art).
cp "$HERE/icon/AppIcon.icns" "$APP/Contents/Resources/AppIcon.icns"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>sin</string>
<key>CFBundleIconFile</key><string>AppIcon</string>
<key>CFBundleIdentifier</key><string>com.eriken.sin-recomp</string>
<key>CFBundleName</key><string>SiN</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>$VERSION</string>
<key>CFBundleVersion</key><string>$VERSION</string>
<key>LSMinimumSystemVersion</key><string>14.0</string>
<key>NSHighResolutionCapable</key><true/>
</dict></plist>
PLIST
codesign --force --deep -s - "$APP" >/dev/null 2>&1 || true
echo "Built $APP"
echo "Run:   open \"$APP\"     or   $OUT/sin [map]"
