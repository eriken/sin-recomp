#!/bin/sh
# Release package: a self-contained copy of SiN.app (every non-system library
# it links copied into Contents/Frameworks and relinked there), signed, in
# SiN-Recomp-<version>.dmg with an Applications shortcut. No game data is
# included: the launcher imports it from the player's own SiN Gold. Nor is
# Ritual's game code: the app carries Contents/Resources/gamebuild and builds
# libsin_game.dylib on the player's Mac (client/gamebuild.h), so the
# development library build_macos.sh put in the bundle is taken out here.
#   sh work/engine/build_macos.sh && sh work/engine/package_macos.sh
# SIGN_IDENTITY (a "Developer ID Application: ..." certificate in a keychain)
# signs the app with the hardened runtime and a secure timestamp, and the DMG
# too, ready for notarization (the release workflow notarizes and staples).
# Without it the app is signed ad hoc, which runs only after the player
# approves it in System Settings.
# Release builds link the minimal static FFmpeg (FFMPEG_PREFIX, see
# work/tools/build_ffmpeg.sh), so only SDL3 gets bundled; with Homebrew's
# FFmpeg its libraries are bundled too (larger, fine for local tests).
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUT="${OUT:-$HERE/build-macos}"
VERSION=$(cat "$HERE/../../VERSION")
DIST="${DIST:-$OUT/dist}"
[ -d "$OUT/SiN.app" ] || { echo "Build first: sh $HERE/build_macos.sh"; exit 1; }
rm -rf "$DIST"
mkdir -p "$DIST/stage"
APP="$DIST/SiN.app"   # worked on under a name without spaces, renamed at the end
cp -R "$OUT/SiN.app" "$APP"
rm -f "$APP/Contents/MacOS/libsin_game.dylib"
[ -f "$APP/Contents/Resources/gamebuild/build_game.sh" ] || { echo "The app lacks Contents/Resources/gamebuild"; exit 1; }
FW="$APP/Contents/Frameworks"
mkdir -p "$FW"

# A library outside the system: an absolute Homebrew/local path, or @rpath/...
# (looked up in the Homebrew lib folder).
resolve() {
	case "$1" in
	/System/*|/usr/lib/*|@executable_path/*|@loader_path/*) return 1 ;;
	@rpath/*) for d in /opt/homebrew/lib /usr/local/lib; do [ -f "$d/${1#@rpath/}" ] && { echo "$d/${1#@rpath/}"; return 0; }; done; return 1 ;;
	*) [ -f "$1" ] && { echo "$1"; return 0; }; return 1 ;;
	esac
}
# Copy each binary's outside libraries into Frameworks and point it at them,
# following their own dependencies until none are left.
queue="$APP/Contents/MacOS/sin"
while [ -n "$queue" ]; do
	set -- $queue
	bin="$1"; shift; queue="$*"
	for dep in $(otool -L "$bin" | tail -n +2 | awk '{print $1}'); do
		src=$(resolve "$dep") || continue
		name=$(basename "$dep")
		[ "$name" = "$(basename "$bin")" ] && continue   # a dylib's own id
		case "$dep" in @executable_path/*) continue ;; esac
		if [ ! -f "$FW/$name" ]; then
			cp -L "$src" "$FW/$name"
			chmod u+w "$FW/$name"
			install_name_tool -id "@executable_path/../Frameworks/$name" "$FW/$name" 2>/dev/null
			queue="$queue $FW/$name"
		fi
		install_name_tool -change "$dep" "@executable_path/../Frameworks/$name" "$bin" 2>/dev/null
	done
done
# Nothing may still point outside the app or the system.
bad=0
for f in "$APP/Contents/MacOS/"* "$FW/"*; do
	[ -f "$f" ] || continue
	if otool -L "$f" | tail -n +2 | awk '{print $1}' | grep -Ev '^(/System/|/usr/lib/|@executable_path/|@loader_path/)' | grep -q .; then
		echo "still links outside the app: $f"; otool -L "$f"; bad=1
	fi
done
[ $bad = 0 ] || exit 1
plutil -replace CFBundleName -string "SiN Recomp" "$APP/Contents/Info.plist"
# The minimum macOS is the highest any binary in the app was built for
# (Homebrew's SDL3 targets the macOS it was built on).
minos=$(for f in "$APP/Contents/MacOS/"* "$FW/"*; do [ -f "$f" ] && otool -l "$f" | awk '/LC_BUILD_VERSION/{b=1} b&&/minos/{print $2; b=0}'; done | sort -t. -k1,1n -k2,2n | tail -1)
[ -n "$minos" ] && plutil -replace LSMinimumSystemVersion -string "$minos" "$APP/Contents/Info.plist"
echo "minimum macOS: ${minos:-unknown}"
# Licence texts inside the bundle (covered by its signature): the app's GPL,
# the bundled libraries' licences and the provenance list.
ROOT="$HERE/../.."
LIC="$APP/Contents/Resources/Licenses"
mkdir -p "$LIC"
cp "$ROOT/LICENSE" "$LIC/GPL-2.0 (SiN Recomp).txt"
cp "$ROOT/licenses/LGPL-2.1.txt" "$LIC/LGPL-2.1 (FFmpeg).txt"
cp "$ROOT/licenses/SDL3-zlib.txt" "$LIC/zlib (SDL3).txt"
cp "$ROOT/work/engine/LICENSE-pmove.txt" "$LIC/Yamagi Quake II.txt"
cp "$ROOT/THIRD_PARTY.md" "$LIC/THIRD_PARTY.md"
cat > "$LIC/NOTICE.txt" <<TXT
SiN Recomp $VERSION

SiN Recomp is an unofficial fan project, not affiliated with or endorsed by
any holder of rights in SiN. "SiN" is a trademark of its respective owner.

SiN Recomp's own code is free software under the GNU General Public License,
version 2 or later. Source code: https://github.com/eriken/sin-recomp
This folder has the licence texts and lists every third-party part
(THIRD_PARTY.md). The game library in the app is built from Ritual
Entertainment's SiN 1.10 source release, under Ritual's own terms.
TXT
# Sign inside out: libraries, the game library, then the app (its executable).
SIGN_IDENTITY="${SIGN_IDENTITY:--}"
if [ "$SIGN_IDENTITY" = "-" ]; then
	sign() { codesign --force -s - "$@"; }
else
	sign() { codesign --force --options runtime --timestamp -s "$SIGN_IDENTITY" "$@"; }
fi
for f in "$FW/"*; do [ -f "$f" ] && sign "$f"; done
# The app itself with its entitlement (loading the game code built on the player's Mac).
if [ "$SIGN_IDENTITY" = "-" ]; then sign "$APP"; else sign --entitlements "$HERE/sin.entitlements" "$APP"; fi
codesign --verify --deep --strict "$APP"
mv "$APP" "$DIST/stage/SiN Recomp.app"
ln -s /Applications "$DIST/stage/Applications"
DMG="$DIST/SiN-Recomp-$VERSION.dmg"
hdiutil create -volname "SiN Recomp $VERSION" -srcfolder "$DIST/stage" -ov -format UDZO "$DMG" >/dev/null
[ "$SIGN_IDENTITY" = "-" ] || codesign --force --timestamp -s "$SIGN_IDENTITY" "$DMG"
echo "Packaged $DMG ($(du -h "$DMG" | cut -f1)); bundled: $(ls "$DIST/stage/SiN Recomp.app/Contents/Frameworks" | tr "\n" " ")"
