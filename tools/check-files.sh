#!/usr/bin/env bash
# Every config and script file the repository tracks must parse: YAML (workflows, issue forms), JSON, TOML, shell and
# PowerShell. A file that doesn't parse often fails silently where it is used: GitHub hides an issue form that isn't
# valid YAML (the bug form was missing from the New issue page for a month over a colon in its text), and a broken
# workflow or rig script is only seen when it runs. Issue forms must also have their name, description and body.
# The plugin's ini and the language files are checked by the unit tests (IniFileTests, TextTests).
#
# Run by CI (tests.yml) and by hand: bash tools/check-files.sh. Needs python3 with PyYAML for YAML (Ubuntu:
# python3-yaml) and pwsh or powershell for .ps1; a checker that is missing is said, and fails the run under CI.
# Submodules (lib/) are not ours and are left out. Exit 1 when any file fails.
set -uo pipefail
cd "$(git rev-parse --show-toplevel)" || exit 1

bad=0
fail() { echo "::error file=$1::$2"; bad=1; }
missing_tool() {
	if [ -n "${CI:-}" ]; then fail "$1" "no $2 to check it with"; else echo "skipped $1: no $2 here"; fi
}
mapfile -t files < <(git ls-files -- '*.yml' '*.yaml' '*.json' '*.toml' '*.sh' '*.ps1' | grep -v '^lib/')

py=""
for p in python3 python; do
	if command -v "$p" >/dev/null 2>&1 && "$p" -c 'import sys; sys.exit(sys.version_info < (3, 11))' 2>/dev/null; then py=$p; break; fi
done
ps=""
for p in pwsh powershell; do command -v "$p" >/dev/null 2>&1 && { ps=$p; break; }; done

# A missing `}` that a later extra `}` balances parses: the functions after it are defined only inside the one above,
# when it runs, and a call of them before that is "command not found" (an empty result a check may take as a pass: the
# rig's death-drop checks, #732). bash --pretty-print (5.2+) prints the parsed script without running it, a top-level
# function from its "name () " line at column 0 to its "}" at column 0: a function our source starts at column 0 (meant
# as a top-level one) that it prints indented inside such a body was nested by a missing brace. One inside a top-level
# if or a here-document is not.
pretty=0
if bash --pretty-print -c ':' >/dev/null 2>&1; then pretty=1; fi
nested_functions() {  # nested_functions <file>: "<name> (line N)" for each column-0 function that parses as nested
	local text parsed inner top
	text=$(tr -d '\r' < "$1")
	parsed=$(bash --pretty-print <<<"$text" 2>/dev/null)
	inner=$(awk '
		/^[A-Za-z_][A-Za-z0-9_:.-]* \(\) *$/ { body = 1; next }
		/^\} *$/ { body = 0; next }
		body && /^[ \t]+[A-Za-z_][A-Za-z0-9_:.-]* \(\) *$/ { sub(/^[ \t]+/, ""); sub(/ \(\) *$/, ""); print }' <<<"$parsed")
	[ -n "$inner" ] || return 0
	top=$(sed -nE 's/^([A-Za-z_][A-Za-z0-9_:.-]*) \(\) *$/\1/p' <<<"$parsed")
	# by name: a name defined in a function on purpose (indented) and again at the top level is nested only when the source
	# has more of it at column 0 than the parse has at the top level
	grep -nE '^[A-Za-z_][A-Za-z0-9_:.-]*[[:space:]]*\(\)[[:space:]]*(\{|$)' <<<"$text" | sed -nE 's/^([0-9]+):([A-Za-z_][A-Za-z0-9_:.-]*).*/\2 \1/p' |
		while read -r name line; do
			grep -qxF -- "$name" <<<"$inner" || continue
			written=$(grep -cE "^${name}[[:space:]]*\(\)[[:space:]]*(\{|\$)" <<<"$text")
			parsed_top=$(grep -cxF -- "$name" <<<"$top")
			[ "$written" -le "$parsed_top" ] || echo "$name (line $line)"
		done
}

structured=()
scripts=()
for f in "${files[@]}"; do
	case "$f" in
		# the rig scripts are checked out with CRLF (they run on Windows): bash -n reads them as Git Bash runs them
		*.sh)
			if ! out=$(tr -d '\r' < "$f" | bash -n 2>&1); then
				fail "$f" "shell syntax: ${out//$'\n'/ }"
			elif [ $pretty -eq 0 ]; then
				missing_tool "$f" "bash 5.2+ (--pretty-print) to find a function nested by a missing }"
			else
				nested=$(nested_functions "$f")
				[ -z "$nested" ] || fail "$f" "defined inside the function above it (a missing } before it?): ${nested//$'\n'/, }"
			fi
			;;
		*.ps1) scripts+=("$f") ;;
		*) structured+=("$f") ;;
	esac
done

# All PowerShell scripts in one run (a PowerShell start is slow); it prints "<file>|<line>: <error>" for each error
if [ ${#scripts[@]} -gt 0 ]; then
	if [ -z "$ps" ]; then
		for f in "${scripts[@]}"; do missing_tool "$f" "PowerShell"; done
	else
		# The files go in an environment variable and the code in -Command: no script file to run (a machine whose
		# execution policy runs none still parses), and Windows PowerShell would append -Command's further arguments
		# to the command text
		root=$(pwd); command -v cygpath >/dev/null 2>&1 && root=$(cygpath -w "$root")
		finished=0
		while IFS='|' read -r f why; do
			if [ "$f" = done ]; then finished=1; elif [ -n "$f" ]; then fail "$f" "PowerShell syntax: $why"; fi
		done < <(CHECK_ROOT=$root CHECK_FILES=$(printf '%s\n' "${scripts[@]}") "$ps" -NoProfile -NonInteractive -Command '
			foreach ($f in ($env:CHECK_FILES -split "`n" | Where-Object { $_ })) {
				$e = $null
				[void][System.Management.Automation.Language.Parser]::ParseFile((Join-Path $env:CHECK_ROOT $f), [ref]$null, [ref]$e)
				foreach ($x in $e) { "$f|line $($x.Extent.StartLineNumber): $($x.Message)" }
			}
			"done|"' 2>&1 | tr -d '\r')
		[ $finished -eq 1 ] || fail "${scripts[0]}" "the PowerShell parse did not run to its end"

		# The bug report script's scrub on the cases the plugin's is tested on (tests/ReportScrubCases.txt). Run from
		# its text, as the parse is, so no execution policy is in the way and none is changed.
		report=dist/F4Multiplayer-report.ps1
		out=$(CHECK_SCRIPT="$root/$report" CHECK_CASES="$root/tests/ReportScrubCases.txt" "$ps" -NoProfile -NonInteractive -Command '
			& ([scriptblock]::Create([System.IO.File]::ReadAllText($env:CHECK_SCRIPT))) -SelfTest $env:CHECK_CASES' 2>&1 | tr -d '\r')
		if ! grep -qE '^self-test: [0-9]+ cases, 0 failed$' <<<"$out"; then
			fail "$report" "the scrub's self-test failed: ${out//$'\n'/ | }"
		fi

		# What the script says about F4SE's log (tests/f4se-logs): a plugin F4SE couldn't load, explained with the error;
		# not installed at all; nothing for one that loaded correctly.
		f4se_says() {
			CHECK_SCRIPT="$root/$report" CHECK_LOG="$root/tests/f4se-logs/$1" "$ps" -NoProfile -NonInteractive -Command '
				& ([scriptblock]::Create([System.IO.File]::ReadAllText($env:CHECK_SCRIPT))) -F4seLog $env:CHECK_LOG' 2>&1 | tr -d '\r'
		}
		out=$(f4se_says couldnt-load.log)
		if ! grep -q "^F4SE couldn't load F4Multiplayer.dll the last time the game started (error 126" <<<"$out" ||
			! grep -q 'antivirus' <<<"$out" || ! grep -q 'Vortex' <<<"$out" || ! grep -q 'Visual C++' <<<"$out" ||
			! grep -q "^F4SE's line: plugin F4Multiplayer.dll .*couldn't load plugin 126" <<<"$out"; then
			fail "$report" "f4se.log with a plugin F4SE couldn't load: ${out//$'\n'/ | }"
		fi
		out=$(f4se_says not-installed.log)
		grep -q "^F4SE didn't find F4Multiplayer.dll" <<<"$out" || fail "$report" "f4se.log without the plugin: ${out//$'\n'/ | }"
		out=$(f4se_says loaded.log)
		[ -z "$out" ] || fail "$report" "f4se.log with the plugin loaded should say nothing: ${out//$'\n'/ | }"
	fi
fi

if [ ${#structured[@]} -gt 0 ]; then
	if [ -z "$py" ]; then
		for f in "${structured[@]}"; do missing_tool "$f" "python 3.11+"; done
	else
		"$py" - "${structured[@]}" <<'EOF' || bad=1
import json, pathlib, sys, tomllib
try:
    import yaml
except ImportError:
    yaml = None
import os
bad = 0
def fail(path, why):
    global bad
    print(f"::error file={path}::{why}")
    bad = 1
for name in sys.argv[1:]:
    path = pathlib.Path(name)
    text = path.read_text(encoding="utf-8-sig")
    try:
        if name.endswith((".yml", ".yaml")):
            if yaml is None:
                if os.environ.get("CI"):
                    fail(name, "no PyYAML to check it with")
                else:
                    print(f"skipped {name}: no PyYAML here")
                continue
            data = yaml.safe_load(text)
            if name.startswith(".github/ISSUE_TEMPLATE/") and path.name != "config.yml":
                missing = [k for k in ("name", "description", "body") if not (isinstance(data, dict) and data.get(k))]
                if missing:
                    fail(name, "issue form without " + ", ".join(missing))
            if name.startswith(".github/workflows/") and not (isinstance(data, dict) and data.get("jobs")):
                fail(name, "workflow without jobs")
        elif name.endswith(".json"):
            json.loads(text)
        elif name.endswith(".toml"):
            tomllib.loads(text)
    except Exception as error:
        fail(name, f"does not parse: {' '.join(str(error).split())}")
sys.exit(bad)
EOF
	fi
fi

# The rig's drawn-path bar (tools/rig/jitter.awk, D: the pass criterion of tools/rig/repro/standin-jitter.sh) on two made-up
# stand-ins running at 300 u/s: one drawn where it is put (PASS), one the engine walks 9 u on along its heading on three
# frames of four (FAIL, as the rig saw on 2026-11-29). gawk, as on the rig.
if command -v gawk >/dev/null 2>&1; then
	made() {  # made <push 0|1>: probe rows of ep1, the 37 columns DevCommands' TraceProbe writes
		gawk -v push="$1" 'BEGIN { print "ms,who,x,y,z"; for (i = 0; i < 200; i++) { t = 1000 + i * 33; x = i * 10; px = (i - 1) * 10; d = px + (push && i % 4 ? 9 : 0)
			printf "%d,ep1,%.2f,0,0,90,300,33,1,%.2f,0,0,%.2f,0,0,1,%.2f,0,0,0,0,1,0,0,300,0,0.25,0.25,0.25,0,1,0,%d,%.2f,%.2f,1,0\n", t, x, px, d, d, t, push ? 9 : 0, push ? 9 : 0 } }'
	}
	for case in "0 PASS" "1 FAIL"; do
		set -- $case
		out=$(made "$1" | gawk -f tools/rig/jitter.awk -v who=ep1 -v label=check | grep '^  D drawn path')
		grep -q " $2 (bars" <<<"$out" || fail tools/rig/jitter.awk "the drawn-path bar's self-test: push $1 should $2, got: ${out:-nothing}"
	done
	# Its vertical bar (V) on a made-up jump of the friend (their own trace's sme rows, up 47 u and down in 0.6 s), drawn
	# 120 ms late: on the friend's arc (PASS), or dropped 20 u on every other frame in the air (FAIL, as the rig saw).
	friend=$(mktemp)
	jumped() {  # jumped <drop 0|1>: the watcher's ep1 rows; the friend's rows go to $friend
		gawk -v drop="$1" -v out="$friend" 'function h(t,  s) { s = (t - 3000) / 1000; return s > 0 && s < 0.6 ? 313 * s - 522 * s * s : 0 }
			BEGIN { print "ms,who,x,y,z" > out; for (t = 1000; t < 7000; t += 20) printf "%d,sme,%.2f,0,%.2f,90,300,0,0,0,0,0\n", t, t * 0.3, h(t) > out
				print "ms,who,x,y,z"; for (i = 1; i < 290; i++) { w = 1100 + i * 20; d = w - 20 - 120; z = h(d) - (drop && h(d) > 0 && i % 2 ? 20 : 0)
					printf "%d,ep1,%.2f,0,%.2f,90,300,20,1,%.2f,0,%.2f,%.2f,0,%.2f,1,%.2f,0,%.2f,0,0,1,0,0,300,0,0.25,0.25,0.25,0,1,0,%d,0,0,1,0\n", w, (w - 120) * 0.3, h(w - 120), d * 0.3, h(d), d * 0.3, z, d * 0.3, z, w } }'
	}
	for case in "0 PASS" "1 FAIL"; do
		set -- $case
		rows=$(jumped "$1")
		out=$(gawk -f tools/rig/jitter.awk -v who=ep1 -v label=check - "$friend" <<<"$rows" | grep '^  V drawn vertical')
		grep -q " $2 (bars" <<<"$out" || fail tools/rig/jitter.awk "the vertical bar's self-test: drop $1 should $2, got: ${out:-nothing}"
	done
	# Its gait bar (G, public issue #703) on a made-up friend walking at 110 u/s with only the running bit (0x80) for 6.6 s:
	# their stand-in told walk (PASS) or run (FAIL, the slow-motion run).
	gaited() {  # gaited <gait 0|2>: probe rows of ep1 with the moveMode and gait columns (41)
		gawk -v gait="$1" 'BEGIN { print "ms,who,x,y,z"; for (i = 0; i < 200; i++) { t = 1000 + i * 33; x = i * 3.63
			printf "%d,ep1,%.2f,0,0,90,110,33,1,%.2f,0,0,%.2f,0,0,1,%.2f,0,0,0,0,1,0,0,110,0,0,0,0,0,1,0,%d,0,0,1,0,0,0,80,%d\n", t, x, x, x, x, t, gait } }'
	}
	for case in "0 PASS" "2 FAIL"; do
		set -- $case
		out=$(gaited "$1" | gawk -f tools/rig/jitter.awk -v who=ep1 -v label=check | grep '^  G gait')
		grep -q " $2 (bars" <<<"$out" || fail tools/rig/jitter.awk "the gait bar's self-test: told $1 should $2, got: ${out:-nothing}"
	done
	# Its legs bar (L) on a made-up friend running backwards at 236 u/s (facing +x, going -x; the sme rows' sent heading),
	# drawn 120 ms late, its legs given back (0.5) or forward, and its graph's Direction read back (what the engine's channels
	# wrote over ours, GraphChannels.h) back (PASS) or forward: a run sliding back (FAIL, as the rig saw with the legs given back).
	backed() {  # backed <given Direction> <graph Direction>: the watcher's ep1 rows; the friend's rows go to $friend
		gawk -v played="$1" -v graph="$2" -v out="$friend" 'function fx(t) { return 2000 - t * 0.236 }
			BEGIN { print "ms,who,x,y,z" > out; for (t = 1000; t < 7000; t += 20) printf "%d,sme,%.2f,0,0,90,236,0.5,0.5,1,1,0,A6,90,0.5,1\n", t, fx(t) > out
				print "ms,who,x,y,z"; for (i = 1; i < 290; i++) { w = 1100 + i * 20; d = w - 20 - 120
					printf "%d,ep1,%.2f,0,0,90,236,20,1,%.2f,0,0,%.2f,0,0,1,%.2f,0,0,0,0,1,0,%.2f,236,0,0.5,%.2f,0.5,0,1,0,%d,0,0,1,0\n", w, fx(w - 120), fx(d), fx(d), fx(d), graph, played, w } }'
	}
	for case in "0.5 0.5 PASS" "0.5 0 FAIL" "0 0 FAIL"; do
		set -- $case
		rows=$(backed "$1" "$2")
		out=$(gawk -f tools/rig/jitter.awk -v who=ep1 -v label=check - "$friend" <<<"$rows" | grep '^  L legs')
		grep -q " $3 (bars" <<<"$out" || fail tools/rig/jitter.awk "the legs bar's self-test: given $1, played $2 should $3, got: ${out:-nothing}"
	done
	# Its holds line (H) on a made-up stand-in running at 300 u/s with its legs fed back (0.5), held by the process's
	# freezeGraphLocomotionChannels for its first 100 rows with Direction 0 read back (as the rig saw going back), then not.
	out=$(gawk 'BEGIN { print "ms,who,x,y,z"; for (i = 0; i < 200; i++) { t = 1000 + i * 33; x = i * 10; h = i < 100
		printf "%d,ep1,%.2f,0,0,90,300,33,1,%.2f,0,0,%.2f,0,0,1,%.2f,0,0,0,0,1,0,%.2f,300,0,0.5,0.5,0.5,0,0,0,%d,0,0,1,0,0,0,80,2,0.5,300,%d,0,0,0,0,1\n", t, x, x, x, x, h ? 0 : 0.5, t, h } }' |
		gawk -f tools/rig/jitter.awk -v who=ep1 -v label=check | grep '^  H holds')
	grep -q "process freeze 99/199, bFreezeDirectionUpdate 0, bFreezeSpeedUpdate 0 | Direction read back off the one fed 99/199, 99 of them held" <<<"$out" ||
		fail tools/rig/jitter.awk "the holds line's self-test: 99 held frames off the Direction fed, got: ${out:-nothing}"
	# Its legs-mode line (P) on the same stand-in with the post-channel columns, held (and so reading 0 back) for its first
	# <held> rows: the bar is the back leg's Direction and Speed read back on 90% of its rows after its first two.
	for c in "1 channel back read back 198/198, Speed>0 198/198, lag 1.0 max 1 rows (1 legs) | held at poll 1/200, channels gave ours 199/200, engine walked it back 0/0 | PASS" \
		"100 process back read back 100/198, Speed>0 198/198, lag 100.0 max 100 rows (1 legs) | held at poll 100/200, channels gave ours 100/200, engine walked it back 0/0 | FAIL"; do
		set -- $c; held=$1; mode=$2; shift 2
		out=$(gawk -v held="$held" -v mode="$mode" 'BEGIN { print "ms,who,x,y,z"; for (i = 0; i < 200; i++) { t = 1000 + i * 33; x = i * 10; h = i < held
			printf "%d,ep1,%.2f,0,0,90,300,33,1,%.2f,0,0,%.2f,0,0,1,%.2f,0,0,0,0,1,0,%.2f,300,0,0.5,0.5,0.5,0,0,0,%d,0,0,1,0,0,0,80,2,0.5,300,0,0,-1,0,1,-1,%s,1,%d,%.4f,300,0,-1\n", t, x, x, x, x, h ? 0 : 0.5, t, mode, h, h ? 0 : 0.5 } }' |
			gawk -f tools/rig/jitter.awk -v who=ep1 -v label=check | grep '^  P legs')
		grep -qF "P legs $mode: $*" <<<"$out" || fail tools/rig/jitter.awk "the legs-mode line's self-test: $mode held $held rows should read: $*, got: ${out:-nothing}"
	done
	rm -f "$friend"
else
	missing_tool tools/rig/jitter.awk gawk
fi

# The set-off bar (tools/rig/setoff.awk: the verdict of tools/rig/repro/standin-relaxed-back.sh, issue #711) on made-up legsprobe
# rows: two takes that set off from the relaxed idle going back and one going forward, each entering the Run 30 ms after its
# refused start and RunBack (and Speed over 0) <spell> ms after that, and one crouch-stand back take: 5 ms (the fix) is NO, 300 ms
# (main: the resync's stop found it 208 to 497 ms on) YES, and without the relaxed idle's rows the scene was not reached, VOID.
if command -v gawk >/dev/null 2>&1; then
	for c in "5 1 NO" "300 1 YES" "5 0 VOID"; do
		set -- $c
		out=$(gawk -v spell="$1" -v relax="$2" 'function row(t, kind, name, value, taken) { printf "%.3f,%s,%s,%s,%s,%s,job\n", t, kind == "mark" ? "-" : "p1", kind, name, value, taken }
			function take(name, t, fwd) {
				if (relax) row(t - 3000, "sent", "RelaxedStateStart", "", 1)
				row(t - 100, "mark", name, "", -1); row(t, "sent", "MoveStart", "", 0); row(t + 30, "out", "ExitOnMoveStart", "", -1)
				row(t + 30, "out", "CBTTransitionInRun", "", -1); row(t + 30 + spell, "sent", "MoveStart", "", 1)
				if (!fwd) row(t + 30 + spell, "out", "CBTTransitionInRunBack", "", -1)
				row(t + 31 + spell, "var", "Speed", "260.0000", -1); row(t + 2500, "sent", "MoveStop", "", 1) }
			BEGIN { print "ms,who,kind,name,value,taken,thread"; take("relaxedBack-1", 10000, 0); take("relaxedBack-2", 20000, 0); take("relaxedFwd-1", 30000, 1)
				row(39900, "mark", "crouchBack-1", "", -1); row(40000, "sent", "MoveStart", "", 1); row(40001, "out", "CBTTransitionInRun", "", -1)
				row(40002, "out", "CBTTransitionInRunBack", "", -1); row(40003, "var", "Speed", "260.0000", -1) }' | gawk -f tools/rig/setoff.awk | grep '^VERDICT')
		grep -q "^VERDICT $3 " <<<"$out" || fail tools/rig/setoff.awk "the set-off bar's self-test: spell $1 ms, relaxed rows $2 should be $3, got: ${out:-nothing}"
	done
else
	missing_tool tools/rig/setoff.awk gawk
fi

# The take judge (tools/rig/waytake.awk: tools/rig/repro/standin-strafe-back.sh) on made-up trace and legsprobe rows. A friend
# whose state asks to go back (sentDir 0.5), whose stand-in goes back on a backward clip (engWay 0.5) and whose graph enters a
# Backward state of its own is all ok. In the moonwalk our own writes all say back (iSyncDirection 1, runbackstart taken, dirRead
# 0.5) while the clip is a forward one (engWay 0) and the graph enters no Backward state, legs OFF, and way MISSED when the
# mover's own graph did enter one (the last number), but ok when it didn't. A stand-in
# that went the way it was asked but faced it (dirReal 0 against sentDir 0.25, a strafe drawn as a run facing the move) is
# facing OFF. A stand-in with no engWay is not judged. A mover who went left (dirReal 0.75) while their state asked for ahead
# (sentDir 0.99) is facing TURNED with the weapon out, and only said to have turned with it away.
if command -v gawk >/dev/null 2>&1; then
	wt=$(mktemp -d)
	for c in "0.50 0.50 0.50 1 facing=ok_legs=ok_way=ok" "0.50 0.50 0.00 0 legs=OFF_way=MISSED 0.50 0 1" "0.50 0.50 0.00 0 legs=OFF_way=ok" "0.50 0.50 0.50 0 facing=ok_legs=ok_way=ok 0.50 1" "0.25 0.00 0.00 0 facing=OFF" "0.50 0.50 -1 0 not_judged" \
		"0.99 0.99 0.99 0 facing=TURNED_legs=ok_way=ok 0.75 1" "0.99 0.99 0.99 0 facing=ok_legs=ok_way=ok_turned 0.75 0"; do
		set -- $c
		gawk -v d="$1" -v went="${6:-$1}" -v out="${7:-0}" 'BEGIN { print "ms,sme,x,y,z,rz,speed,dirGraph,dirReal,first,drawn,sneak,moveMode,sentHeading,sentDir,shaped"
			for (i = 1; i <= 6; i++) printf "%d,sme,0,0,0,0,200,%s,%s,1,%d,0,4,0,%s,1\n", i, d, went, out, d }' > "$wt/m.csv"
		gawk -v d="$1" -v real="$2" -v eng="$3" 'BEGIN { for (i = 1; i <= 6; i++) { printf "%d,ep1", i
			for (c = 3; c <= 56; c++) printf ",%s", c == 7 ? 200 : c == 24 || c == 27 ? d : c == 29 ? real : c == 56 ? eng : 0; print "" } }' > "$wt/w.csv"
		{ printf 'ms,who,kind,name,value,taken,thread\n'; [ "${8:-0}" = 1 ] && printf '3,me,out,CBTTransitionInRunBack,,,1\n'; } > "$wt/ml.csv"
		{ printf 'ms,who,kind,name,value,taken,thread\n1,p1,var,iSyncDirection,1,,1\n2,p1,sent,runbackstart,,1,1\n'
			[ "$4" = 1 ] && printf '3,p1,out,CBTTransitionInRunBack,,,1\n'; } > "$wt/wl.csv"
		out=$(gawk -f tools/rig/waytake.awk -v ID=1 -v TAKE=t "$wt/m.csv" "$wt/w.csv" "$wt/ml.csv" "$wt/wl.csv")
		for want in $5; do
			grep -qF "${want//_/ }" <<<"$out" || fail tools/rig/waytake.awk "the take judge's self-test ($c) should read ${want//_/ }, got: ${out:-nothing}"
		done
	done
	rm -rf "$wt"
else
	missing_tool tools/rig/waytake.awk gawk
fi

# The step counter (tools/rig/strides.awk: sneak_holster's probe of the walker's own graph and of its stand-in) on made-up legsprobe
# rows: steps every 800 ms through a 4 s window from 1 s after the mark are 6 steps with no stretch over 800 ms; the same with none
# between 1 s and 3.8 s after the mark (a pose held) is a 3200 ms stretch; with no mark there is no window. Only the named actor's
# rows count: another actor's steps between them (every 800 ms, 400 ms off) change nothing, and a file whose rows are all another
# actor's has no steps (a stale or wrong file is no walk).
if command -v gawk >/dev/null 2>&1; then
	for c in "0 1 FF000ABC feet=6 gap=800" "1 1 FF000ABC feet=3 gap=3200" "0 0 FF000ABC feet=0 gap=-" "0 1 FF000DEF feet=0 gap=4000"; do
		set -- $c
		out=$(gawk -v hold="$1" -v marked="$2" 'BEGIN { print "ms,who,kind,name,value,taken,thread"
				if (marked) print "10000.000,-,mark,holster,,-1,main"
				for (t = 9400; t < 16000; t += 800) {
					if (!(hold && t > 11000 && t < 13800)) printf "%.3f,FF000ABC,out,%s,,-1,job\n", t, (t / 800) % 2 ? "FootLeft" : "FootRight"
					printf "%.3f,me,out,%s,,-1,job\n", t + 400, (t / 800) % 2 ? "FootRight" : "FootLeft"
				} }' |
			gawk -v MARK=holster -v WHO="$3" -v SETTLE=1000 -v WINDOW=4000 -f tools/rig/strides.awk)
		grep -q "^$4 $5 " <<<"$out" || fail tools/rig/strides.awk "the step counter's self-test: hold $1, mark $2, who $3 should give '$4 $5', got: ${out:-nothing}"
	done
else
	missing_tool tools/rig/strides.awk gawk
fi

# The link guard's matcher (.github/scripts/link_guard.py, run by link-guard.yml on every issue and comment) on made-up
# texts: the malware-spam pattern (a Discord CDN zip with its ?ex= query, a file locker, a shortener, a program on any
# other host) is flagged; GitHub's own attachments, this repository's own files and plain links to pages are not.
if [ -n "$py" ]; then
	guard=.github/scripts/link_guard.py
	while IFS='|' read -r want text; do
		[ -n "$want" ] || continue
		status=0
		out=$(printf '%s\n' "$text" | "$py" -I "$guard" --repo Jolley71717/F4Multiplayer 2>&1) || status=$?
		case "$want:$status" in
			flag:1 | clean:0) ;;
			*) fail "$guard" "the matcher's self-test: should be $want (exit ${status}, ${out//$'\n'/; }): $text" ;;
		esac
	done <<'EOF'
flag|Here is a fix that cleans the crash log: https://cdn.discordapp.com/attachments/1312345678/1312345679/fix.zip?ex=6750a1b2&is=674f5032&hm=0a1b2c3d&
flag|Download the tool [here](https://www.mediafire.com/file/abc123def/log_sanitizer.rar/file)
flag|bare host: cdn.discordapp.com/attachments/1/2/fix.zip
flag|https://media.discordapp.net/attachments/1/2/screenshot.png
flag|join discord.gg/abcdef for the patch
flag|https://discord.com/x/../invite/abcdef
flag|https://drive.google.com/file/d/1AbCdEf/view?usp=sharing
flag|https://bit.ly/3xYzAbc
flag|Setup here: https://example.org/downloads/F4MP-Setup.EXE
flag|percent-encoded: https://files.example.net/get/f%69x%2Ezip
flag|in a query: https://dl.example.net/get?file=patch.7z
flag|another repository's release: https://github.com/someone/thing/releases/download/v1/fix.7z
flag|a branch named files: https://raw.githubusercontent.com/someone/thing/files/1/fix.zip
flag|a fork's commit under this repository's path: https://raw.githubusercontent.com/Jolley71717/F4Multiplayer/0123abc/fix.zip
flag|https://github.com/Jolley71717/F4Multiplayer/archive/0123abc.zip
flag|https://github.com/someone/thing/zipball/main
flag|dot segments: https://raw.githubusercontent.com/Jolley71717/F4Multiplayer/main/%2e%2e/0123abc/fix.zip
flag|dot segments: https://github.com/ianpatt/f4se/releases/download/../../../../someone/thing/releases/download/v1/fix.zip
flag|a backslash: https://files.example.net/a\fix.zip
flag|upper case: https://github.com/someone/thing/ZIPBALL/main
clean|My logs: https://github.com/user-attachments/files/34226735/F4Multiplayer-logs.zip
clean|Screenshot: https://github.com/user-attachments/assets/0f1e2d3c-4b5a-6978-8a9b-0c1d2e3f4a5b
clean|old upload: https://github.com/Jolley71717/F4Multiplayer/files/12345678/F4Multiplayer.log.zip
clean|https://private-user-images.githubusercontent.com/123/456-abc.png?jwt=eyJ0eXAi
clean|See https://www.nexusmods.com/fallout4/mods/109812?tab=files and https://github.com/Jolley71717/F4Multiplayer/issues/684
clean|Release: https://github.com/Jolley71717/F4Multiplayer/releases/download/v0.26.1/F4Multiplayer-0.26.1.zip
clean|The script: https://github.com/Jolley71717/F4Multiplayer/blob/main/dist/F4Multiplayer-report.ps1
clean|I unpacked F4Multiplayer-0.26.1.zip and ran F4MPServer.exe, then mailed someone@mega.nz
clean|F4SE: https://f4se.silverlock.org/beta/f4se_0_06_23.7z or https://github.com/ianpatt/f4se/releases/download/v0.7.2/f4se_0_07_02.7z
clean|code, not a link: if (this->s.id == player's.id) return;
clean|no links at all
EOF
else
	missing_tool .github/scripts/link_guard.py "python 3.11+"
fi

# The rig's save checker (tools/rig/savescheck.sh; specs/tla/README.md, "RigSaves: checking a real run") on made-up backups.
out=$(bash tools/rig/savescheck.sh selftest 2>&1)
grep -qE '^selftest: [0-9]+ cases, 0 failed$' <<<"$out" || fail tools/rig/savescheck.sh "the save checker's self-test failed: ${out//$'\n'/ | }"

# The TLA+ models' manifest (specs/tla/models.txt, run by tla.yml): every model there and only those, each line
# "<config.cfg> <Spec> <minutes> pass" or "... violates <Invariant>" with the spec and the invariant real (the invariant
# among the model's INVARIANTS, or an action property among its PROPERTIES, and defined in the spec), each spec's time limits fitting in one job (tla.yml runs one per
# spec: tools/tla/matrix.py), and the workflow checking tla2tools.jar against the sha256 the README gives before it uses it.
tla=specs/tla
if [ -f "$tla/models.txt" ]; then
	listed=()
	while read -r cfg spec minutes expect inv rest; do
		case "$cfg" in '' | '#'*) continue ;; esac
		where="$tla/models.txt"
		listed+=("$cfg")
		[ -f "$tla/$cfg" ] && [[ "$cfg" == *.cfg ]] || { fail "$where" "$cfg: no such model in $tla"; continue; }
		[ -f "$tla/$spec.tla" ] || fail "$where" "$cfg: no spec $spec.tla"
		[[ "$minutes" =~ ^[1-9][0-9]{0,3}$ ]] || fail "$where" "$cfg: the time limit '$minutes' is not a number of minutes"
		[ -z "$rest" ] || fail "$where" "$cfg: more than an expectation: $rest"
		case "$expect" in
			pass) [ -z "$inv" ] || fail "$where" "$cfg: pass takes no invariant ($inv)" ;;
			violates)
				if ! [[ "$inv" =~ ^[A-Za-z][A-Za-z0-9_]*$ ]]; then
					fail "$where" "$cfg: violates needs an invariant's name"
				else
					tr -d '\r' < "$tla/$cfg" | awk '/^(INVARIANT|PROPERT)(S|Y|IES)?([[:space:]]|$)/ { on = 1; for (i = 2; i <= NF; i++) print $i; next }
						/^[^[:space:]]/ { on = 0 } on { print $1 }' | grep -qxF "$inv" ||
						fail "$where" "$cfg: $inv is not among the model's INVARIANTS or PROPERTIES"
					[ ! -f "$tla/$spec.tla" ] || grep -qE "^$inv ==" "$tla/$spec.tla" || fail "$where" "$cfg: $spec.tla defines no $inv"
				fi
				;;
			*) fail "$where" "$cfg: expected 'pass' or 'violates <Invariant>', got '$expect'" ;;
		esac
	done < <(tr -d '\r' < "$tla/models.txt")
	dupes=$(printf '%s\n' "${listed[@]}" | sort | uniq -d)
	[ -z "$dupes" ] || fail "$tla/models.txt" "listed twice: ${dupes//$'\n'/, }"
	for f in "$tla"/*.cfg; do
		[ -e "$f" ] || continue
		case "$(basename "$f")" in
			# a generator's model (tools/tla/vectors.py) or a log checker's (tools/tla/logtrace.py): checked below
			*Gen.cfg | *Gen_*.cfg | *Trace.cfg) continue ;;
		esac
		grep -qxF "$(basename "$f")" <<<"$(printf '%s\n' "${listed[@]}")" || fail "$f" "not in $tla/models.txt (CI would never run it)"
	done
	# Test vectors (specs/tla/README.md, "Model-driven tests of the code"): each generator's models have their spec, the
	# spec has a formatter in tools/tla/vectors.py, its vectors are committed, and tla.yml checks they are what it gives.
	for f in "$tla"/*Gen.cfg "$tla"/*Gen_*.cfg; do
		[ -e "$f" ] || continue
		gen=$(basename "$f" .cfg); gen=${gen%%_*}; spec=${gen%Gen}
		[ -f "$tla/$gen.tla" ] || fail "$f" "no generator spec $gen.tla"
		grep -qE "^FORMATTERS = .*\"$spec\"" tools/tla/vectors.py || fail "$f" "tools/tla/vectors.py has no formatter for $spec"
		[ -f "tests/${spec}Vectors.h" ] || fail "$f" "no committed vectors tests/${spec}Vectors.h (tools/tla/vectors.py $spec)"
		tr -d '\r' < .github/workflows/tla.yml | grep -qF "tools/tla/vectors.py $spec --check" ||
			fail "$f" ".github/workflows/tla.yml doesn't check tests/${spec}Vectors.h (tools/tla/vectors.py $spec --check)"
		# ... and a test replays them (F4MPTests builds every tests/*.cpp)
		grep -lqF "#include \"${spec}Vectors.h\"" tests/*.cpp 2>/dev/null ||
			fail "$f" "no test in tests/ includes ${spec}Vectors.h (nothing replays the vectors)"
	done
	# The log checker (README.md, "Checking a real run"): its spec and model, and each sample run listed in
	# trace/samples.txt with what it must give, every sample folder listed, and tla.yml running them.
	for f in "$tla"/*Trace.cfg; do
		[ -e "$f" ] || continue
		[ -f "${f%.cfg}.tla" ] || fail "$f" "no spec $(basename "${f%.cfg}").tla"
	done
	if [ -d "$tla/trace" ]; then
		samples="$tla/trace/samples.txt"
		if [ ! -f "$samples" ]; then
			fail "$tla/trace" "no samples.txt (tools/tla/logtrace.py --samples)"
		else
			while read -r name want rest; do
				case "$name" in '' | '#'*) continue ;; esac
				case "$want" in pass | misfit | dupe) ;; *) fail "$samples" "$name: expected pass, misfit or dupe, not '$want'" ;; esac
				[ -z "$rest" ] || fail "$samples" "$name: more than a folder and what it must give"
				ls "$tla/trace/$name"/*.log > /dev/null 2>&1 || fail "$samples" "$name: no folder of .log files"
			done < <(tr -d '\r' < "$samples")
			for d in "$tla"/trace/*/; do
				[ -d "$d" ] || continue
				tr -d '\r' < "$samples" | grep -qE "^$(basename "$d")[[:space:]]" || fail "$d" "not in $samples (CI would never check it)"
			done
		fi
		tr -d '\r' < .github/workflows/tla.yml | grep -qF "tools/tla/logtrace.py --samples" ||
			fail "$samples" ".github/workflows/tla.yml doesn't run tools/tla/logtrace.py --samples"
	fi
	flow=.github/workflows/tla.yml
	hash=$(sed -nE 's/.*sha256 `([0-9a-f]{64})`.*/\1/p' "$tla/README.md" | head -n 1)
	if [ ! -f "$flow" ]; then
		fail "$tla/models.txt" "no $flow to run the models"
	elif [ -z "$hash" ]; then
		fail "$tla/README.md" "says no sha256 of tla2tools.jar"
	else
		flowtext=$(tr -d '\r' < "$flow")  # checked out with CRLF
		grep -qE "^  TLA2TOOLS_SHA256: $hash\$" <<<"$flowtext" || fail "$flow" "does not pin tla2tools.jar to the sha256 $tla/README.md gives ($hash)"
		grep -qE 'TLA2TOOLS_URL: https://github\.com/tlaplus/tlaplus/releases/download/v1\.7\.4/tla2tools\.jar$' <<<"$flowtext" ||
			fail "$flow" "does not download tla2tools.jar v1.7.4 from the TLA+ project's release"
		grep -qF 'sha256sum -c' <<<"$flowtext" || fail "$flow" "does not check tla2tools.jar's sha256 before using it"
		# one job per spec, its models one after another, each taking its whole limit at most: a spec's limits added up
		# must fit in a job's (the plan job's MAX_MINUTES), which tools/tla/matrix.py checks as the workflow does
		grep -qF 'timeout-minutes: ${{ matrix.minutes }}' <<<"$flowtext" && grep -qF 'tools/tla/matrix.py --max "$MAX_MINUTES"' <<<"$flowtext" ||
			fail "$flow" "does not run one job per spec with the time limit tools/tla/matrix.py gives"
		jobmin=$(sed -nE 's/^          MAX_MINUTES: ([0-9]+)$/\1/p' <<<"$flowtext" | head -n 1)
		if [ -z "$jobmin" ]; then
			fail "$flow" "says no MAX_MINUTES for a spec's job"
		elif [ -n "$py" ]; then
			"$py" tools/tla/matrix.py --max "$jobmin" > /dev/null || fail "$tla/models.txt" "a spec's models do not fit in a job of $jobmin minutes (tools/tla/matrix.py)"
			# a pull request runs the specs it touches: its own files only, none for the README, all for the tools
			grep -qF 'since="--since HEAD^1"' <<<"$flowtext" || fail "$flow" "does not run only the specs a pull request touches (matrix.py --since)"
			pick() { "$py" tools/tla/matrix.py --files "$@" | "$py" -c 'import json,sys; print(" ".join(e["spec"] for e in json.load(sys.stdin)))'; }
			[ "$(pick specs/tla/README.md specs/tla/traces/x.out)" = "" ] || fail tools/tla/matrix.py "--files: the README and traces touch a spec"
			[ "$(pick specs/tla/ItemPickupGen.tla specs/tla/ItemPickup_Calm.cfg)" = "ItemPickup" ] || fail tools/tla/matrix.py "--files: a spec's own files don't pick that spec alone"
			every=$("$py" tools/tla/matrix.py | "$py" -c 'import json,sys; print(" ".join(e["spec"] for e in json.load(sys.stdin)))')
			for f in tools/tla/vectors.py specs/tla/runall.sh specs/tla/run.sh specs/tla/models.txt; do
				[ "$(pick "$f")" = "$every" ] || fail tools/tla/matrix.py "--files: a change to $f doesn't run every spec"
			done
		else
			missing_tool tools/tla/matrix.py "python 3.11+"
		fi
	fi
fi

# The rig's saves. backup.sh's comparison of the saves (new, changed, missing; a slot file by its hash) on made-up lists, and the
# game's own autosaves turned off wherever a rig run starts a game: a run lost a VM save twice in a week to the game's autosaves.
# Each script that drives the games starts with rig_start (guard.sh: the lock, then the autosaves off), the repros' lib.sh turns
# them off as it is sourced, and every line that starts a game or runs rig.sh join has the autosaves turned off within 5 lines.
out=$(bash tools/rig/backup.sh selftest 2>&1)
grep -qE '^selftest: [0-9]+ cases, 0 failed$' <<<"$out" || fail tools/rig/backup.sh "the saves comparison's self-test failed: ${out//$'\n'/ | }"
for f in tools/rig/smoke.sh tools/rig/hits.sh tools/rig/trace.sh tools/rig/cleanup.sh; do
	grep -qE '^[^#]*rig_start \|\| exit 2' "$f" || fail "$f" "does not start with rig_start (guard.sh: the rig held, the game's own autosaves off)"
	! grep -qE '^[^#]*rig_guard \|\| exit' "$f" || fail "$f" "calls rig_guard alone: rig_start also turns the game's own autosaves off"
done
grep -qE '^\[ "\$VM_SSH" = selftest-no-vm \] \|\| repro_autosave_off up' tools/rig/repro/lib.sh ||
	fail tools/rig/repro/lib.sh "does not turn the game's own autosaves off as it is sourced (repro_autosave_off up)"
for f in tools/rig/*.sh tools/rig/repro/*.sh; do
	while IFS=: read -r line _; do
		sed -n "${line},$((line + 5))p" "$f" | grep -qE '(_autosave_off_after|repro_autosave_off|rig_autosave_off) ' ||
			fail "$f" "line $line starts a game or runs rig.sh join without turning the game's own autosaves off in the 5 lines after it"
	done < <(tr -d '\r' < "$f" | grep -nE '(bash "\$STAGE/rig\.sh" join|in-vm-3-game\.ps1|f4se_loader\.exe|restart-game\.ps1)' | grep -vE '^[0-9]+:[[:space:]]*#' | grep -vE '^[0-9]+:[^#]*taskkill //IM f4se_loader\.exe')   # (a taskkill of the loader stops a game)
done

# LF everywhere, or git warns at every edit on Windows
bash tools/lint-line-endings.sh || bad=1

[ $bad -eq 0 ] && echo "check-files: ${#files[@]} files parse"
exit $bad
