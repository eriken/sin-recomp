#!/bin/sh
# Regression check over every map in the retail archives (macOS or Linux build).
# Each map: SpawnEntities with its full entity string, connect the player, run
# 10 s of game time, wait (up to 180 s, following level changes) until scripted
# sequences give the player control, then walk 3 s in each of four directions, twice.
# Prints one line per map and a summary; full logs go to <build>/maps/<map>.log.
# CUTSCENE = the player never got control (expected for intro/cinema/ending maps).
#   sh work/engine/test_maps.sh [map ...]      (default: all maps)
# Needs a build first (build_macos.sh or build_linux.sh). Exit status is the
# number of maps that failed to load, crashed or left the player unable to walk.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ASSETS="${SIN_TEST_ASSETS:-$HERE/../assets/baseq2}"   # SIN_TEST_ASSETS: another data folder (e.g. SiN Gold's base)
if [ -x "$HERE/build-macos/sin_headless" ]; then
	BUILD="$HERE/build-macos"; LIB="$BUILD/libsin_game.dylib"
else
	BUILD="$HERE/build-linux"; LIB="$BUILD/libsin_game.so"
fi
RUNNER="$BUILD/sin_headless"
[ -x "$RUNNER" ] || { echo "Build first: sh $HERE/build_macos.sh"; exit 1; }
mkdir -p "$BUILD/maps"
MAPS=${*:-$("$RUNNER" "$ASSETS" --maps)}
JOBS=$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)

# Run in parallel; each run writes its own log. (Paths go through the
# environment: BSD xargs -I limits the command line to 255 bytes.)
SIN_WAIT_CONTROL=180
export RUNNER ASSETS LIB BUILD SIN_WAIT_CONTROL
for m in $MAPS; do echo "$m"; done | xargs -P "$JOBS" -n 1 sh -c \
	'"$RUNNER" "$ASSETS" "$LIB" "$1" 100 > "$BUILD/maps/$1.log" 2>&1 || true' sh

fail=0
printf '%-16s %-9s %-14s %6s %8s %6s  %s\n' MAP RESULT NOW_ON EDICTS CONTROL WALKED NOTES
for m in $MAPS; do
	log="$BUILD/maps/$m.log"
	line=$(grep '^== RESULT' "$log" | tail -1 || true)
	if [ -z "$line" ]; then
		notes=$(grep -m1 'crash\|FAILED' "$log" || echo "no result line")
		printf '%-16s %-9s %-14s %6s %8s %6s  %s\n' "$m" CRASH - - - - "$notes"
		fail=$((fail + 1)); continue
	fi
	val() { echo "$line" | tr ' ' '\n' | grep "^$1=" | cut -d= -f2; }
	stage=$(val stage); now=$(val now_on); edicts=$(val edicts); control=$(val control_at); walked=$(val walked); missing=$(val missing)
	notes=""
	[ "$missing" != 0 ] && notes="unimplemented: $(echo "$line" | awk '{print $NF}')"
	result=OK
	if [ "$stage" = cutscene ]; then result=CUTSCENE; notes="no player control after 180 s $notes"
	elif [ "$stage" != done ]; then result=FAIL; notes="stopped at $stage: $(grep -m1 'FAILED' "$log" | cut -c1-120) $notes"; fail=$((fail + 1))
	elif [ "${walked%.*}" -lt 32 ]; then result=STUCK; notes="player moved ${walked} units $notes"; fail=$((fail + 1))
	fi
	printf '%-16s %-9s %-14s %6s %8s %6s  %s\n' "$m" "$result" "$now" "$edicts" "$control" "$walked" "$notes"
done
total=$(echo $MAPS | wc -w | tr -d ' ')
echo "== $((total - fail)) of $total maps OK (logs in $BUILD/maps/)"
exit $fail
