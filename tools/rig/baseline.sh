#!/bin/bash
# baseline.sh: the regression gate. The same plan run twice on the rig, on the last good release and on a candidate build, and
# the two result tables compared check by check, with no person or AI to run or judge it. Tools/rig/plans/README.md, "The
# regression gate", says what each verdict means.
#
#   bash tools/rig/baseline.sh run <candidate> [--base <release tag>] [--plan <plan>]
#       <candidate>  a build.yml run id (run:<id>, or a bare number of 7 digits or more) or a pull request number (pr:<n>, #<n>,
#                    or a shorter bare number); either is fetched and its sha256 checked as runplan.sh does (only the repository
#                    owner's own pull requests, the hashes the run printed). Default --base: the newest release in releases.lock
#                    (v0.29.10 and 0.29.10 are the same); default --plan: tools/rig/plans/baseline.plan.
#   bash tools/rig/baseline.sh compare <base dir> <candidate dir> [--out <report.md>]
#       the diff again, offline, from two saved runs (stage/baseline/<date>-<candidate>/base and .../cand): no rig, no game
#   bash tools/rig/baseline.sh counters
#       a plan's `run` line (baseline.plan's final step): each game's net status counters the gate compares, "COUNTER <who> <name> <n>"
#
# A run, in order (on the PC that hosts the rig; it never runs anything but runplan.sh there):
#   1. both builds fetched and checked before the rig is taken (runplan.sh --fetch-only): the base release's zip against
#      releases.lock and GitHub's digest, the candidate's files against the hashes its build.yml run printed;
#   2. the rig taken once for both runs (rigq.sh take baseline-<candidate>), freed at the end whatever happens;
#   3. the plan with the base release (runplan.sh --release <base> --held), then with the candidate (--run or --pr), each into
#      its own folder. Each run backs up the inis, sessions and saves, starts and joins both games in the plan's cell, runs the
#      plan, and puts everything back (the release, the backup, the ini hashes checked) as every runplan.sh run does. The same
#      plan, cell, placements, walks and fuzz seed both times, and the same time cap for repro scripts (REPRO_CAP, 1200 s,
#      exported to both). A base run whose put back failed stops the gate there: the candidate would start from another state;
#   4. both result tables gathered (runplan's results.tsv and those of the scripts its steps ran, smoke.sh's), and diffed check
#      by check and metric by metric (baseline.awk, with tools/rig/baseline.tol's tolerances);
#   5. each plan step that holds an INCONCLUSIVE check (RIG on a side, or not made by the candidate) run once more on both builds,
#      in a plan of only those steps, and those checks judged again from the rerun;
#   6. stage/baseline/<date>-<candidate>/report.md written, and the verdict printed as the last line:
#          GATE: PASS|FAIL <n> regressions, <n> fixed, <n> inconclusive
#      Exit 0 on PASS, 1 on anything else (a FAIL, or a gate that could not run, said on the GATE line).
# Folder: base/ and cand/ (each: run/ the runplan folder, sub/ the gathered script results, checks.tsv, metrics.tsv, run.txt
# (runplan.sh's output), runplan.rc; rerun/ the same for step 5), diff.tsv, report.md, fetch-*.txt.
# `bash tools/rig/assert.sh selftest` tests the gathering and the diff on made-up result files (no game, no VM).
BL_RIG="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BL_AWK="$BL_RIG/baseline.awk"
BL_TOL=${BASELINE_TOL:-$BL_RIG/baseline.tol}

bl_gate_fail() { echo "baseline: $*" >&2; echo "GATE: FAIL 0 regressions, 0 fixed, 0 inconclusive (the gate could not run: $*)"; exit 1; }

# bl_step_of <run-<step>-<HHMMSS>.txt>: the plan step a run file belongs to
bl_step_of() { local b=${1##*/}; b=${b#run-}; b=${b%.txt}; echo "${b%-[0-9][0-9][0-9][0-9][0-9][0-9]}"; }

# bl_gather <side dir>: the result files of the scripts the plan's steps ran (the folders they name in their output: smoke.sh's
# "smoke run folder: <dir>", a repro script's "logs and notes: <dir>") copied into <side>/sub/<nn>-<step>/, in the run's order
bl_gather() {
	local s=$1 f step d n=0 x
	rm -rf "$s/sub"
	while IFS= read -r f; do
		[ -f "$f" ] || continue
		step=$(bl_step_of "$f")
		while IFS= read -r d; do
			[ -d "$d" ] || continue
			n=$((n + 1)); x=$(printf '%s/sub/%02d-%s' "$s" "$n" "$step"); mkdir -p "$x"
			for g in results.tsv sections.tsv summary.txt report.txt; do [ -f "$d/$g" ] && cp -f "$d/$g" "$x/"; done
			echo "$d" > "$x/from.txt"
		done < <(tr -d '\r' < "$f" | sed -nE 's/^[a-z]+ run folder: (.+)$/\1/p; s/^([0-9:]+ )?logs and notes: (.+)$/\2/p')
	done < <(ls -1tr "$s"/run/run-*.txt 2>/dev/null)
}

# bl_raw <side dir>: the run as baseline.awk's tagged lines (R, O, S: see baseline.awk)
bl_raw() {
	local s=$1 f x step
	[ -f "$s/run/results.tsv" ] || return 1
	tr -d '\r' < "$s/run/results.tsv" | awk -F'\t' -v OFS='\t' '{ print "R", "top", $2, $1, $2, $3, $4 }'
	[ -f "$s/run/sections.tsv" ] && tr -d '\r' < "$s/run/sections.tsv" | awk -F'\t' -v OFS='\t' '{ print "S", $1, $2 }'
	while IFS= read -r f; do
		[ -f "$f" ] || continue
		tr -d '\r' < "$f" | awk -v s="$(bl_step_of "$f")" -v OFS='\t' '{ print "O", s, $0 }'
	done < <(ls -1tr "$s"/run/run-*.txt 2>/dev/null)
	for x in "$s"/sub/*/; do
		[ -f "$x/results.tsv" ] || continue
		step=$(basename "$x"); step=${step#[0-9][0-9]-}
		tr -d '\r' < "$x/results.tsv" | awk -F'\t' -v OFS='\t' -v st="$step" '{ print "R", "sub", st, $1, $2, $3, $4 }'
	done
	return 0
}

# bl_collect <side dir>: its checks.tsv and metrics.tsv (baseline.awk collect); 1 when it holds no run
bl_collect() { [ -f "$1/run/results.tsv" ] || return 1; bl_raw "$1" > "$1/raw.tsv"; awk -v MODE=collect -v CK="$1/checks.tsv" -v MT="$1/metrics.tsv" -f "$BL_AWK" "$1/raw.tsv"; }

# bl_compare <base dir> <candidate dir>: the diff (baseline.awk compare) to stdout, the GATE line last. Each side's rerun/ (step 5)
# is read too when both have one: it carries a re-measured check for a step that was inconclusive, and with it that metric's
# values, so MA2/MB2 go in alongside A2/B2 rather than leaving the metrics on the first run's numbers.
bl_compare() {
	local a=$1 b=$2 a2="" b2="" am="" bm=""
	bl_collect "$a" || { echo "GATE: FAIL 0 regressions, 0 fixed, 0 inconclusive (no run in $a)"; return 1; }
	bl_collect "$b" || { echo "GATE: FAIL 0 regressions, 0 fixed, 0 inconclusive (no run in $b)"; return 1; }
	if [ -d "$a/rerun" ] && [ -d "$b/rerun" ] && bl_collect "$a/rerun" && bl_collect "$b/rerun"; then a2="$a/rerun/checks.tsv"; b2="$b/rerun/checks.tsv"; am="$a/rerun/metrics.tsv"; bm="$b/rerun/metrics.tsv"; fi
	awk -v MODE=compare -v A="$a/checks.tsv" -v B="$b/checks.tsv" -v MA="$a/metrics.tsv" -v MB="$b/metrics.tsv" -v A2="$a2" -v B2="$b2" -v MA2="$am" -v MB2="$bm" -v TOL="$BL_TOL" -f "$BL_AWK" < /dev/null
}

# bl_subplan <plan> <step...>: the plan's header and only those steps (a bare `final` is the step "final"), for the rerun
bl_subplan() {
	local p=$1; shift
	tr -d '\r' < "$p" | awk -v want=" $* " '
		/^[[:blank:]]*step[[:blank:]]+/ { split($0, w, /[[:blank:]]+/); n = (w[1] == "" ? w[3] : w[2]); in_ = 1; keep = index(want, " " n " ") > 0 }
		/^[[:blank:]]*final[[:blank:]]*$/ { in_ = 1; keep = index(want, " final ") > 0 }
		!in_ || keep { print }'
}

# bl_report <gate dir> <diff file> <title line>: report.md from the diff (markdown tables, one a kind)
bl_report() {
	local dir=$1 diff=$2 side f
	echo "# Regression gate: $3"
	echo
	echo '```'; tail -1 "$diff"; echo '```'
	echo
	for side in base cand; do
		f="$dir/$side/run/build.txt"; [ -f "$f" ] && echo "- $side: $(sed 's/^runplan: //' "$f" | head -1)"
		f="$dir/$side/run/summary.txt"; [ -f "$f" ] && echo "  - $(grep -m1 '^VERDICT' "$f") (runplan exit $(cat "$dir/$side/runplan.rc" 2>/dev/null))"
		f="$dir/$side/rerun/run/summary.txt"; [ -f "$f" ] && echo "  - rerun: $(grep -m1 '^VERDICT' "$f") (steps: $(grep -E '^step ' "$dir/rerun.plan" 2>/dev/null | cut -d' ' -f2 | tr '\n' ' '))"
	done
	echo
	head -n -1 "$diff" | awk -F'\t' '
		function cell(s) { gsub(/\|/, "\\|", s); return s }
		function table(title, kinds, what,    i, n) {
			n = 0; for (i = 1; i <= NR0; i++) if (index(kinds, " " K[i] " ")) n++
			if (!n) return
			printf "## %s (%d)\n\n| %s | step | check or metric | base | candidate | note |\n|---|---|---|---|---|---|\n", title, n, what
			for (i = 1; i <= NR0; i++) if (index(kinds, " " K[i] " ")) printf "| %s | %s | %s | %s | %s | %s |\n", K[i], cell(S[i]), cell(X[i]), cell(A[i]), cell(B[i]), cell(N[i])
			print ""
		}
		{ NR0 = NR; K[NR] = $1; S[NR] = $2; X[NR] = $3; A[NR] = $4; B[NR] = $5; N[NR] = $6 }
		END {
			table("Regressions: block the gate", " REGRESSION ", "kind")
			table("Fixed", " FIXED ", "kind")
			table("Inconclusive: not compared (RIG on a side, or not made by the candidate), after one rerun", " INCONCLUSIVE ", "kind")
			n = 0; for (i = 1; i <= NR0; i++) if (S[i] == "metric") n++
			if (n) {
				printf "## Metrics (%d)\n\n| verdict | step | metric | base | candidate | note |\n|---|---|---|---|---|---|\n", n
				for (i = 1; i <= NR0; i++) if (S[i] == "metric") printf "| %s | %s | %s | %s | %s | %s |\n", K[i], "-", cell(X[i]), A[i], B[i], cell(N[i])
				print ""
			}
			table("Said, not counted", " STILL-FAILING BETTER NEW ", "kind")
			n = 0; for (i = 1; i <= NR0; i++) if (K[i] == "SAME" && S[i] != "metric") n++
			printf "%d check(s) the same on both builds (diff.tsv lists them).\n", n
		}'
}

# bl_side <gate dir> <side: base|cand> <folder under the side: run|rerun/run> <plan> <build options...>: one runplan.sh run into
# that folder, with the rig held for it; its exit code in <side>/runplan.rc (rerun: rerun.rc)
bl_side() {
	local dir=$1 side=$2 sub=$3 plan=$4 rcf log; shift 4
	rcf="$dir/$side/runplan.rc"; log="$dir/$side/run.txt"; [ "$sub" = run ] || { rcf="$dir/$side/rerun.rc"; log="$dir/$side/rerun.txt"; }
	mkdir -p "$dir/$side/$sub"
	echo "baseline: $side: runplan.sh $(basename "$plan") $* (into $side/$sub)"
	# without the engine trace on both sides: a release's own run has none, and frame times are compared
	bash "$BL_RIG/runplan.sh" "$plan" "$@" --no-trace --out "$dir/$side/$sub" --held --owner "$F4MP_RIG_OWNER" 2>&1 | tee "$log" | tail -25
	echo "${PIPESTATUS[0]}" > "$rcf"
}

bl_counters() {
	. "$BL_RIG/env.sh"
	local who s c v
	for who in host vm; do
		s=$(dc "$who" 'net status')
		[ -n "$s" ] || { echo "COUNTERS: the $who game's net status gave no answer"; continue; }
		for c in snapBacks graphResyncs; do
			v=$(grep -oE "(^|[ (|])$c=[0-9]+" <<<"$s" | head -1 | cut -d= -f2)
			[ -z "$v" ] && [ "$c" = graphResyncs ] && v=0   # Puppets::Describe leaves graphResyncs out while it is 0
			[ -n "$v" ] && echo "COUNTER $who $c $v"
		done
	done
	return 0
}

bl_run() {
	local cand="" base="" plan="$BL_RIG/plans/baseline.plan" copt label dir rc steps title
	while [ $# -gt 0 ]; do
		case "$1" in --base | --plan) [ $# -ge 2 ] || bl_gate_fail "$1 wants a value";; esac
		case "$1" in
		--base) base=${2#v}; shift 2;; --plan) plan=$2; shift 2;;
		-*) bl_gate_fail "unknown option $1";;
		*) [ -z "$cand" ] || bl_gate_fail "one candidate only ($cand, then $1)"; cand=$1; shift;;
		esac
	done
	case "$cand" in
	run:[0-9]*) copt="--run ${cand#run:}"; label="run${cand#run:}";;
	pr:[0-9]* | \#[0-9]*) cand=${cand#pr:}; cand=${cand#\#}; copt="--pr $cand"; label="pr$cand";;
	[0-9][0-9][0-9][0-9][0-9][0-9][0-9]*) copt="--run $cand"; label="run$cand";;
	[0-9]*) copt="--pr $cand"; label="pr$cand";;
	*) bl_gate_fail "the candidate is a build.yml run id or a pull request number (run:<id>, pr:<n>), not '$cand'";;
	esac
	[[ ${copt#* } =~ ^[0-9]+$ ]] || bl_gate_fail "the candidate is a build.yml run id or a pull request number, not '$cand'"
	[ -f "$plan" ] || [ ! -f "$BL_RIG/plans/$plan.plan" ] || plan="$BL_RIG/plans/$plan.plan"
	[ -f "$plan" ] || bl_gate_fail "no such plan: $plan"
	plan="$(cd "$(dirname "$plan")" && pwd)/$(basename "$plan")"
	[ -n "$base" ] || base=$(tr -d '\r' < "$BL_RIG/releases.lock" | grep -vE '^[[:blank:]]*(#|$)' | awk '{print $1}' | grep -v -- '-rc' | sort -V | tail -1)   # a release, never an rc's gate line
	[ -n "$base" ] || bl_gate_fail "tools/rig/releases.lock names no release to compare with"
	. "$BL_RIG/env.sh"
	bash "$BL_RIG/runplan.sh" --check "$plan" > /dev/null || bl_gate_fail "the plan does not read: bash tools/rig/runplan.sh --check $plan"
	dir="$STAGE/baseline/$(date +%Y%m%d-%H%M%S)-$label"; mkdir -p "$dir/base" "$dir/cand" || bl_gate_fail "could not make $dir"
	echo "baseline: $label against release $base, plan $(basename "$plan"); folder $dir"
	export REPRO_CAP=${REPRO_CAP:-1200}   # the same time cap for every repro script, on both runs
	# 1. both builds fetched and checked before the rig is taken
	# shellcheck disable=SC2086
	bash "$BL_RIG/runplan.sh" "$plan" --release "$base" --fetch-only > "$dir/fetch-base.txt" 2>&1 || bl_gate_fail "the base release $base: $(tail -1 "$dir/fetch-base.txt")"
	# shellcheck disable=SC2086
	bash "$BL_RIG/runplan.sh" "$plan" $copt --fetch-only > "$dir/fetch-cand.txt" 2>&1 || bl_gate_fail "the candidate $cand: $(tail -1 "$dir/fetch-cand.txt")"
	# 2. the rig, once for both runs; freed however this ends
	[ -f "$STAGE/rigq.sh" ] || bl_gate_fail "no rigq.sh in $STAGE: the rig can't be taken"
	BL_OWNER="baseline-$label"
	bash "$STAGE/rigq.sh" take "$BL_OWNER" || bl_gate_fail "the rig could not be taken"
	export F4MP_RIG_OWNER=$BL_OWNER
	trap 'bash "$STAGE/rigq.sh" free "$BL_OWNER" > /dev/null 2>&1' EXIT
	trap 'exit 130' INT TERM
	# 3. the base, then the candidate
	bl_side "$dir" base run "$plan" --release "$base"
	rc=$(cat "$dir/base/runplan.rc")
	[ "$rc" = 2 ] && bl_gate_fail "the base run could not start (base/run.txt)"
	if awk -F'\t' '$2 == "put back" && $1 == "FAIL" { f = 1 } END { exit !f }' "$dir/base/run/results.tsv" 2>/dev/null; then
		bl_gate_fail "the rig was not put back after the base run, so the candidate would not start from the same state: $(awk -F'\t' '$2 == "put back" && $1 == "FAIL" { printf "%s; ", $3 }' "$dir/base/run/results.tsv")(base/run/results.tsv)"
	fi
	# shellcheck disable=SC2086
	bl_side "$dir" cand run "$plan" $copt
	[ "$(cat "$dir/cand/runplan.rc")" = 2 ] && bl_gate_fail "the candidate run could not start (cand/run.txt)"
	# 4. gathered and diffed
	bl_gather "$dir/base"; bl_gather "$dir/cand"
	bl_compare "$dir/base" "$dir/cand" > "$dir/diff.tsv"
	# 5. the steps of the inconclusive checks, once more on both builds
	steps=$(awk -F'\t' '$1 == "INCONCLUSIVE" { print $2 }' "$dir/diff.tsv" | sort -u | while read -r s; do
		{ grep -qE "^[[:blank:]]*step[[:blank:]]+$s[[:blank:]]*(\$|--)" "$plan" || { [ "$s" = final ] && grep -qE '^[[:blank:]]*final[[:blank:]]*$' "$plan"; }; } && echo "$s"; done | tr '\n' ' ')
	if [ -n "${steps// /}" ]; then
		echo "baseline: inconclusive checks in step(s) $steps: those steps once more on both builds"
		bl_subplan "$plan" $steps > "$dir/rerun.plan"
		bl_side "$dir" base rerun/run "$dir/rerun.plan" --release "$base"
		# shellcheck disable=SC2086
		bl_side "$dir" cand rerun/run "$dir/rerun.plan" $copt
		bl_gather "$dir/base/rerun"; bl_gather "$dir/cand/rerun"
		bl_compare "$dir/base" "$dir/cand" > "$dir/diff.tsv"
	fi
	# 6. the report and the verdict
	bash "$STAGE/rigq.sh" free "$BL_OWNER" > /dev/null 2>&1; trap - EXIT
	title="$label against release $base ($(basename "$plan"), $(date '+%F %H:%M'))"
	bl_report "$dir" "$dir/diff.tsv" "$title" > "$dir/report.md"
	echo "baseline: report $dir/report.md"
	tail -1 "$dir/diff.tsv"
	[[ $(tail -1 "$dir/diff.tsv") == "GATE: PASS "* ]]
}

bl_compare_cmd() {
	local a=$1 b=$2 out="" d; shift 2
	[ "$1" = --out ] && { out=$2; [ -n "$out" ] || bl_gate_fail "--out wants a file"; }
	[ -d "$a" ] && [ -d "$b" ] || bl_gate_fail "compare wants two run folders (stage/baseline/<date>-<candidate>/base and .../cand)"
	d=$(mktemp -d)
	bl_compare "$a" "$b" > "$d/diff.tsv"
	bl_report "$(dirname "$a")" "$d/diff.tsv" "$(basename "$(dirname "$b")") ($a against $b, compared again offline)" > "$d/report.md"
	if [ -n "$out" ]; then cp -f "$d/report.md" "$out"; echo "baseline: report $out"; else cat "$d/report.md"; echo; fi
	tail -1 "$d/diff.tsv"
	local v; v=$(tail -1 "$d/diff.tsv"); rm -rf "$d"
	[[ $v == "GATE: PASS "* ]]
}

if [ "${BASH_SOURCE[0]}" = "$0" ]; then
	case "$1" in
	run) shift; bl_run "$@"; exit $? ;;
	compare) shift; [ $# -ge 2 ] || bl_gate_fail "compare wants <base dir> <candidate dir>"; bl_compare_cmd "$@"; exit $? ;;
	counters) bl_counters; exit 0 ;;
	*) sed -n '2,34p' "$0"; exit 1 ;;
	esac
fi
