#!/bin/sh
# Headless Linux build (GCC) of the original gameplay library and the engine host.
# Used for fast automated testing; the macOS app build is separate.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
SRC="$HERE/../source/sin-game"
OUT="${OUT:-$HERE/build-linux}"
mkdir -p "$OUT/obj"
# Retail SiN shipped as a release build, so assertions are off by default.
# SIN_ASSERTS=1 turns them on for debugging (some fire on legitimate retail data).
ASSERTS=$([ "${SIN_ASSERTS:-0}" = 1 ] && echo "" || echo "-DNDEBUG")
GAMEFLAGS="-O1 -g $ASSERTS -fPIC -DSIN -DC_ONLY -include $HERE/compat_gcc.h -fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks -w -I$SRC"
JOBS=$(nproc 2>/dev/null || echo 4)
# Game library: only rebuild objects older than their source.
for f in $(cat "$HERE/game_sources.txt"); do
	o="$OUT/obj/$(basename "$f" | sed 's/\.[^.]*$//').o"
	[ "$o" -nt "$SRC/$f" ] && continue
	case "$f" in
	*.c) echo "gcc -std=gnu99 $GAMEFLAGS -c $SRC/$f -o $o" ;;
	actor.cpp) echo "g++ -std=gnu++98 -fms-extensions -fpermissive -fkeep-inline-functions $GAMEFLAGS -c $SRC/$f -o $o" ;;
	*) echo "g++ -std=gnu++98 -fms-extensions -fpermissive $GAMEFLAGS -c $SRC/$f -o $o" ;;
	esac
done | xargs -P "$JOBS" -I{} sh -c '{}'
g++ -shared -o "$OUT/libsin_game.so" "$OUT"/obj/*.o -Wl,--no-undefined
# Engine host.
ENGFLAGS="-std=c++17 -O1 -g $ASSERTS -Wall -Wno-unused-function -DSIN -DC_ONLY -include $HERE/compat_gcc.h -I$SRC -I$HERE"
gcc -std=gnu99 -O1 -g $ASSERTS -DSIN -DC_ONLY -include "$HERE/compat_gcc.h" -I"$SRC" -w -c "$HERE/pmove.c" -o "$OUT/engine_pmove.o"
gcc -std=gnu99 -O1 -g $ASSERTS -DSIN -DC_ONLY -include "$HERE/compat_gcc.h" -I"$SRC" -w -c "$SRC/q_shared.c" -o "$OUT/engine_q_shared.o"
g++ $ENGFLAGS -o "$OUT/sin_headless" "$HERE/headless.cpp" "$HERE/client/terminal.cpp" "$HERE/engine.cpp" "$HERE/imports.cpp" "$HERE/fs.cpp" "$HERE/cmodel.cpp" "$HERE/world.cpp" "$HERE/models.cpp" \
	"$OUT/engine_pmove.o" "$OUT/engine_q_shared.o" -ldl -rdynamic
echo "Built $OUT/libsin_game.so and $OUT/sin_headless"
# Offscreen renderer test host (needs Mesa EGL at runtime; no headers required).
if [ "${SIN_OFFSCREEN:-0}" = 1 ]; then
	g++ $ENGFLAGS -o "$OUT/sin_offscreen" "$HERE/client/offscreen.cpp" "$HERE/client/renderer.cpp" "$HERE/client/sprites.cpp" "$HERE/client/images.cpp" "$HERE/client/menu.cpp" "$HERE/client/screentext.cpp" "$HERE/client/terminal.cpp" \
		"$HERE/client/glapi.cpp" "$HERE/engine.cpp" "$HERE/imports.cpp" "$HERE/fs.cpp" "$HERE/cmodel.cpp" "$HERE/world.cpp" \
		"$HERE/models.cpp" "$OUT/engine_pmove.o" "$OUT/engine_q_shared.o" -ldl
	echo "Built $OUT/sin_offscreen"
fi
