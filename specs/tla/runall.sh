#!/bin/sh
# Runs the models models.txt lists, each with its time limit, and checks each gives what models.txt expects:
#   ./runall.sh                      every model
#   ./runall.sh ItemPickup_Late ...  only those (config names, with or without .cfg)
# Prints a table (model, expected, got, distinct states, depth or trace length, time) and, under GitHub Actions, adds it
# to the job summary. Exit 1 when any model gives something else than expected. The environment is run.sh's (TLA2TOOLS,
# JAVA, JAVA_OPTS, TLC_WORKERS); TLC_TIMEOUT is set from models.txt.
cd "$(dirname "$0")" || exit 1
summary="${GITHUB_STEP_SUMMARY:-/dev/null}"
picked=" $(for a in "$@"; do printf '%s ' "$(basename "$a" .cfg)"; done)"
table="| Model | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- |"
bad=0
ran=0
# read the manifest from a descriptor of its own: TLC must not eat it as its standard input
while read -r cfg spec minutes expect inv rest <&3; do
	case "$cfg" in '' | '#'*) continue ;; esac
	name="$(basename "$cfg" .cfg)"
	if [ "$#" -gt 0 ]; then
		case "$picked" in *" $name "*) ;; *) continue ;; esac
	fi
	ran=$((ran + 1))
	case "$expect" in violates) expected="violates $inv" ;; *) expected="$expect" ;; esac
	echo "== $name ($spec, at most $minutes min): expecting $expected"
	start=$(date +%s)
	TLC_TIMEOUT="$minutes" sh ./run.sh "$spec" "$cfg" > /dev/null 2>&1 < /dev/null
	code=$?
	seconds=$(( $(date +%s) - start ))
	out="traces/$name.out"
	violated="$(sed -nE 's/^Error: Invariant ([A-Za-z0-9_]+) is violated.*/\1/p' "$out" | head -n 1)"
	# a temporal property's violation names no property: it is the model's one PROPERTY (tools/check-files.sh checks it has one)
	if [ -z "$violated" ] && grep -q '^Error: Temporal properties were violated' "$out"; then
		violated="$(tr -d '\r' < "$cfg" | awk '/^PROPERT(Y|IES)([[:space:]]|$)/ { on = 1; for (i = 2; i <= NF; i++) print $i; next }
			/^[^[:space:]]/ { on = 0 } on { print $1 }')"
		[ "$(printf '%s\n' "$violated" | grep -c .)" = 1 ] || violated="a temporal property"
	fi
	if [ -n "$violated" ]; then
		got="violates $violated"
	elif grep -q 'No error has been found' "$out"; then
		got="pass"
	elif [ "$code" = 0 ] && grep -q '^Finished in' "$out" && tr -d '\r' < "$cfg" | grep -qE '^\\\* TLC options: .*-simulate'; then
		got="pass"   # a simulation says no "No error has been found": every behaviour it drew kept the invariants
	elif [ "$code" = 124 ]; then
		got="timeout"
	else
		got="error (exit $code)"
	fi
	# the last count TLC gave: its final one, or its last progress report if it was stopped
	states="$(sed -nE 's/.* ([0-9,]+) distinct states found.*/\1/p' "$out" | tail -n 1)"
	# a simulation counts the states it drew, not distinct ones
	[ -n "$states" ] || states="$(sed -nE 's/.* ([0-9,]+) states (checked|generated).*/\1 drawn/p' "$out" | tail -n 1)"
	if [ -n "$violated" ]; then
		depth="$(grep -cE '^State [0-9]+:' "$out") steps"
	else
		depth="$(sed -nE 's/^The depth of the complete state graph search is ([0-9]+).*/\1/p' "$out" | tail -n 1)"
	fi
	time="$((seconds / 60))m $((seconds % 60))s"
	row="| $name | $expected | $got | ${states:--} | ${depth:--} | $time |"
	table="$table
$row"
	echo "   got $got: ${states:-?} distinct states, ${depth:-?}, $time"
	if [ "$got" != "$expected" ]; then
		bad=1
		case "$expected:$got" in
			violates*:pass) why="no longer violates $inv: the code or the spec changed; update README.md (its finding and results table) and models.txt" ;;
			*:timeout) why="ran out of its $minutes minutes" ;;
			*) why="expected $expected, got $got (see traces/$name.out)" ;;
		esac
		echo "::error file=specs/tla/$cfg::$name: $why"
	fi
done 3< models.txt
if [ "$ran" -eq 0 ]; then
	echo "::error::no model of models.txt matches: $*"
	exit 1
fi
echo
echo "$table"
{
	echo "### TLA+ models"
	echo
	echo "$table"
	echo
	if [ "$bad" -eq 0 ]; then echo "Every model gave what models.txt expects."; else echo "**Some models did not give what models.txt expects** (see the errors above the table in the log)."; fi
} >> "$summary"
exit "$bad"
