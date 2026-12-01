#!/bin/sh
# Progression check: do the levels' exits lead on?
#  1. Every exit trigger of every story level, each from a fresh start: the
#     player is moved into the trigger (the game's own "*1 origin" command) and
#     must arrive in the level it names, with control.
#  2. The story from intro_start to the credits, carrying the game state along:
#     at each level the first exit to somewhere new; levels that only open their
#     exit after real play (objectives, a gunner, a boss) are skipped through
#     their script's exit and listed.
#   sh work/engine/test_progress.sh
# Exit status: the number of failures (wrong destination, no control on
# arrival, a level with no way on). "No level change" for an exit is not a
# failure: that exit waits for something the player does first.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ASSETS="${SIN_TEST_ASSETS:-$HERE/../assets/baseq2}"   # SIN_TEST_ASSETS: another data folder
if [ -x "$HERE/build-macos/sin_headless" ]; then
	BUILD="$HERE/build-macos"; LIB="$BUILD/libsin_game.dylib"
else
	BUILD="$HERE/build-linux"; LIB="$BUILD/libsin_game.so"
fi
RUNNER="$BUILD/sin_headless"
[ -x "$RUNNER" ] || { echo "Build first: sh $HERE/build_macos.sh"; exit 1; }
mkdir -p "$BUILD/exits"
JOBS=$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)
LEVELS=$("$RUNNER" "$ASSETS" --levels | awk '{print $1}')

export RUNNER ASSETS LIB BUILD
for m in $LEVELS; do echo "$m"; done | xargs -P "$JOBS" -n 1 sh -c \
	'"$RUNNER" "$ASSETS" "$LIB" --exittest "$1" > "$BUILD/exits/$1.log" 2>&1 || true' sh &
"$RUNNER" "$ASSETS" "$LIB" --campaign > "$BUILD/exits/campaign.log" 2>&1 || true
wait

fail=0
pass=0
locked=""
for m in $LEVELS; do
	log="$BUILD/exits/$m.log"
	if ! grep -q '^== exittest' "$log"; then echo "CRASH  $m (see $log)"; fail=$((fail + 1)); continue; fi
	pass=$((pass + $(grep -o 'PASS exit' "$log" | wc -l)))
	grep -o 'FAIL.*' "$log" | sed "s/^/       $m: /" || true
	fail=$((fail + $(grep -o 'FAIL' "$log" | wc -l)))
	if grep -q 'no level change' "$log"; then locked="$locked $m"; fi
done
echo "== exits: $pass lead to the right level with control; waiting for play:${locked:- none}"
grep -E '^== (route|left|needs|reached)|^FAIL' "$BUILD/exits/campaign.log" || true
grep -q '^== campaign: 0 failure' "$BUILD/exits/campaign.log" || fail=$((fail + 1))
echo "== progression: $fail failure(s) (logs in $BUILD/exits/)"
exit $fail
