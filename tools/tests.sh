#!/usr/bin/env bash
# Runs every unit test once, in parts side by side: the quest classifier's (the slow ones) on their own, the rest in even parts.
#
#   tools/tests.sh [parts]      parts: how many run at a time, the quest classifier's one included (default 4, at least 2)
#
# $TESTS is the binary (default build/windows/x64/releasedbg/F4MPTests.exe, else build/linux/x86_64/releasedbg/F4MPTests); build it
# first (xmake build -y F4MPTests). $TESTS_OUT is where the logs go (default build/tests/<date-time>): part-<k>.log.
#
# Prints the failures and one line of all parts together. Exit code: 0 when every part ended with its summary and nothing failed,
# 1 when a test failed, 2 when a part ended early (a crash) or ran no test, 125 on a usage error.
set -uo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
parts=${1:-4}
slow="quest classifier"

die() { echo "tests.sh: $*" >&2; exit 125; }

[[ "$parts" =~ ^[1-9][0-9]?$ ]] && [ "$parts" -ge 2 ] || die "parts must be a whole number from 2 to 99, got '$parts'"
tests=${TESTS:-}
if [ -z "$tests" ]; then
	for candidate in "$root/build/windows/x64/releasedbg/F4MPTests.exe" "$root/build/linux/x86_64/releasedbg/F4MPTests"; do
		if [ -x "$candidate" ]; then tests=$candidate; break; fi
	done
fi
[ -n "$tests" ] && [ -x "$tests" ] || die "no F4MPTests binary (build it, or set TESTS): '${tests:-none found}'"
out=${TESTS_OUT:-$root/build/tests/$(date +%Y%m%d-%H%M%S)}
mkdir -p "$out" || die "cannot make $out"

rest=$((parts - 1))
start=$SECONDS
"$tests" "$slow" > "$out/part-1.log" 2>&1 &
for ((k = 1; k <= rest; k++)); do
	"$tests" --not "$slow" --part "$k/$rest" > "$out/part-$((k + 1)).log" 2>&1 &
done
wait

run=0 failed=0 early=0
for ((k = 1; k <= parts; k++)); do
	log="$out/part-$k.log"
	if [[ "$(grep -E '^[0-9]+ tests, [0-9]+ failed' "$log" | tail -1)" =~ ^([0-9]+)\ tests,\ ([0-9]+)\ failed ]] && [ "${BASH_REMATCH[1]}" -gt 0 ]; then
		run=$((run + BASH_REMATCH[1])); failed=$((failed + BASH_REMATCH[2]))
	else
		early=$((early + 1)); echo "part $k ended early: $(grep -E '^(CRASHED|EXITED)' "$log" | tail -1) (see $log)"
	fi
	grep -E '^(  FAILED|FAILED|FIXED\?) ' "$log"
done
echo "$run tests, $failed failed, in $parts parts, $((SECONDS - start)) s$([ "$early" -gt 0 ] && echo "; $early ended early")"
[ "$early" = 0 ] || exit 2
[ "$failed" = 0 ]
