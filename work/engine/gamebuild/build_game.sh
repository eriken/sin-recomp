#!/bin/sh
# Builds the SiN gameplay library (libsin_game.dylib) from Ritual's SiN 1.10
# source release. The app doesn't contain Ritual's code: on the player's Mac the
# launcher runs `build_game.sh all`, which downloads the source from its public
# upstream copy at a pinned commit, checks every file against source.sha256
# (checksums only, no code), applies the port's patch and compiles it with
# Apple's Command Line Tools. Development builds (build_macos.sh) use `compile`
# on the local checkout. The app carries this folder as
# Contents/Resources/gamebuild, with build_macos.sh copying in the other files:
#   compat_gcc.h, compat.h, game_sources.txt   (work/engine)
#   SiN-gameplay-macos.sinpatch        (patches)
#   sinpatch.py                        (work/tools)
#   build.id                           (a hash of all of these: a library built
#                                       from other files is rebuilt)
#
#   build_game.sh all <folder>                the player's build, into <folder>
#   build_game.sh compile <source> <out>      compile + link <out>/libsin_game.dylib
#   build_game.sh manifest <source>           prints source.sha256 for a pristine copy
#
# `all` prints "progress <0..1> <text>" lines for the launcher, "total <n>" and
# one "compiled <file>" per source file; an error ends with "error: <text>".
# SIN_GAME_SOURCE=<folder or .tar.gz> uses a local copy instead of downloading.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=jimdose/SiN_110_Source
REVISION=51f633c0b4971201e320e6452db643f2ed829419
URL="https://codeload.github.com/$REPO/tar.gz/$REVISION"

fail() { echo "error: $*"; exit 1; }

compile() {
	SRC=$1 OUT=$2
	[ -f "$SRC/g_main.cpp" ] || fail "no SiN source in $SRC"
	mkdir -p "$OUT/obj"
	ASSERTS=$([ "${SIN_ASSERTS:-0}" = 1 ] && echo "" || echo "-DNDEBUG")
	# -fno-delete-null-pointer-checks: the 1998 code tests references against NULL
	# (Archiver::WriteEvent "if ( &ev == NULL )"); clang would delete those checks.
	# (Quoted inside: these flags are written into compile_one.sh below.)
	GAMEFLAGS="-O1 -g $ASSERTS -fPIC -DSIN -DC_ONLY -include \"$HERE/compat_gcc.h\" -fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks -w -I\"$SRC\""
	CXXGAME="-std=gnu++98 -fms-extensions -fdelayed-template-parsing -Wno-microsoft-template -Wno-writable-strings"
	JOBS=$(sysctl -n hw.ncpu 2>/dev/null || echo 8)
	# Per-file compile script (macOS xargs limits command lines to 255 bytes with -I).
	# Paths are quoted: the player's folder has spaces (~/Games/SiN Recomp).
	cat > "$OUT/compile_one.sh" <<SCRIPT
#!/bin/sh
f="\$1"
o="$OUT/obj/\$(basename "\$f" | sed 's/\\.[^.]*\$//').o"
if [ ! "\$o" -nt "$SRC/\$f" ]; then
case "\$f" in
*.c) clang -std=gnu99 $GAMEFLAGS -c "$SRC/\$f" -o "\$o" || exit 255 ;;
# actor.cpp defines 'inline' members that other files call; keep out-of-line copies.
actor.cpp) clang++ $CXXGAME $GAMEFLAGS -fno-inline -c "$SRC/\$f" -o "\$o" || exit 255 ;;
*) clang++ $CXXGAME $GAMEFLAGS -c "$SRC/\$f" -o "\$o" || exit 255 ;;
esac
fi
echo "compiled \$f"
SCRIPT
	echo "total $(grep -c . "$HERE/game_sources.txt")"
	xargs -P "$JOBS" -n 1 sh "$OUT/compile_one.sh" < "$HERE/game_sources.txt" || fail "compiling SiN's game code failed"
	clang++ -dynamiclib -o "$OUT/libsin_game.dylib" "$OUT"/obj/*.o || fail "linking SiN's game code failed"
}

case "${1:-}" in
compile)
	[ $# = 3 ] || fail "usage: build_game.sh compile <source> <out>"
	compile "$2" "$3"
	;;
manifest)
	[ $# = 2 ] || fail "usage: build_game.sh manifest <source>"
	(cd "$2" && find . -type f ! -path './.git/*' | sed 's#^\./##' | LC_ALL=C sort | while IFS= read -r f; do shasum -a 256 "$f"; done)
	;;
all)
	[ $# = 2 ] || fail "usage: build_game.sh all <folder>"
	DEST=$2
	WORK="$DEST/build"
	rm -rf "$WORK"
	mkdir -p "$WORK/src"
	echo "progress 0.01 Downloading SiN's game code"
	if [ -n "${SIN_GAME_SOURCE:-}" ] && [ -d "$SIN_GAME_SOURCE" ]; then
		(cd "$SIN_GAME_SOURCE" && tar -cf - --exclude .git .) | (cd "$WORK/src" && tar -xf -) || fail "copying $SIN_GAME_SOURCE failed"
	else
		ARCHIVE="${SIN_GAME_SOURCE:-}"
		if [ -z "$ARCHIVE" ]; then
			ARCHIVE="$WORK/source.tar.gz"
			curl -fsSL --retry 3 --connect-timeout 20 -o "$ARCHIVE" "$URL" || fail "couldn't download SiN's game code from github.com/$REPO (check the internet connection)"
		fi
		tar -xzf "$ARCHIVE" -C "$WORK/src" --strip-components 1 || fail "the downloaded game code couldn't be unpacked"
	fi
	echo "progress 0.06 Checking SiN's game code"
	(cd "$WORK/src" && shasum -a 256 -s -c "$HERE/source.sha256") || fail "SiN's game code isn't the expected release (github.com/$REPO changed?)"
	echo "progress 0.08 Applying the macOS patch"
	python3 -I "$HERE/sinpatch.py" apply "$WORK/src" "$HERE/SiN-gameplay-macos.sinpatch" || fail "the macOS patch couldn't be applied"
	echo "progress 0.10 Compiling SiN's game code"
	compile "$WORK/src" "$WORK"
	mv -f "$WORK/libsin_game.dylib" "$DEST/libsin_game.dylib"
	cp "$HERE/build.id" "$DEST/build.id"
	rm -rf "$WORK"
	echo "progress 1 Done"
	;;
*)
	fail "usage: build_game.sh all <folder> | compile <source> <out> | manifest <source>"
	;;
esac
