# baseline.awk: the regression gate's two pure steps (tools/rig/baseline.sh), with no game: gawk -f baseline.awk -v MODE=...
#
# MODE=collect -v CK=<checks out> -v MT=<metrics out>, reading one build's run as tagged lines (baseline.sh bl_raw), TAB-separated:
#   R <top|sub> <plan step> <status> <section> <check name> <reason>   a row of a results.tsv: runplan's own (top) or that of a
#                                                                       script a plan step ran (sub: smoke.sh's)
#   O <plan step> <line>                                               a line a `run` script printed (run-<step>-<time>.txt)
#   S <section> <seconds>                                              runplan's sections.tsv
# writes
#   CK: <key> TAB <plan step> TAB <status> TAB <rows> TAB <reason>      one line a check, in the order first seen. The key is
#       "<section>::<name>" for runplan's own rows and "<plan step>::<section>::<name>" for a script's, with every 8-hex-digit
#       word (a reference id, which differs run to run) written <id>. A name recorded more than once (each game's log check of a
#       step, a step made again after a rig fault) is one check: FAIL if any row failed; else RIG if no row passed or warned (or
#       a RIGFAULT); else WARN if any warned; else PASS. HEAL and VOID rows are no verdict and left out, and so are the
#       install and put back sections (the rig's own set-up; baseline.sh reads put back itself). A repro script's verdict line
#       is a check "<plan step>::repro verdict": REPRO: NO is PASS, YES (the bug happened) FAIL, VOID (no scene) RIG.
#   MT: <metric>[<instance>] TAB <value>                                the numbers the checks print:
#       lag_ms[<key>]               movement trace's best lag (a row "movement ...: lag", its first number)
#       frame_p50_ms, frame_p99_ms  our frame cost (a row "perf after <step> (<who>)": p50=, p99=), per row
#       jitter_p95_pct[<step>: <who> moves, <leg>]   standin-jitter.sh's drawn stand-in, step speed off its average, p95 %
#       snapBacks[<who>], graphResyncs[<who>], ...   a "COUNTER <who> <name> <n>" line (baseline.sh counters)
#       warn_per_min                the [W] lines of runplan's step log checks (both games) a minute of the plan's sections
#       crash_count                 the new crash logs runplan's end check ("no crash") names
#
# MODE=compare -v A=<base checks> -v B=<candidate checks> -v MA=<base metrics> -v MB=<candidate metrics> -v TOL=<baseline.tol>
#              [-v A2=<base rerun checks> -v B2=<candidate rerun checks>] [-v MA2=<base rerun metrics> -v MB2=<candidate rerun metrics>]
#              MA2/MB2 are used when both hold a metric: the gate re-runs only its INCONCLUSIVE steps, so a metric is compared
#              with whichever run has it on both sides. A metric only one side of one run made is left out.
# prints one line a check and a metric, <kind> TAB <plan step or "metric"> TAB <key> TAB <base> TAB <candidate> TAB <note>, then
# "GATE: PASS|FAIL <n> regressions, <n> fixed, <n> inconclusive". Checks, base -> candidate (a missing side is "-"):
#   PASS->FAIL, PASS->WARN, WARN->FAIL, missing->FAIL   REGRESSION
#   FAIL->PASS, FAIL->WARN                              FIXED
#   RIG on either side, or not made by the candidate    INCONCLUSIVE; with A2/B2 (the rerun of those steps) it is judged again
#                                                       from the rerun's rows, where they have the check
#   FAIL->FAIL STILL-FAILING, WARN->PASS BETTER, the same SAME, missing->PASS/WARN/RIG NEW: said, never counted
# Metrics, with TOL's "<metric> <up|down> <abs> <rel %>" (up: a larger value is worse): worse than the base by more than the
# larger of abs and rel % of the base's value is a REGRESSION; better by more than that IMPROVED; otherwise SAME (exactly at the
# tolerance is SAME). A metric on one side only is MISSING, one with no TOL line UNCHECKED: said, never counted.
# The gate FAILs on any regression; when no check was made on both sides; and when more checks than TOL's "inconclusive_max"
# (default 3) stay INCONCLUSIVE.

BEGIN { FS = "\t"; OFS = "\t"; nk = 0; wseen = 0; wsum = 0; secs = 0 }

function norm(s) { gsub(/\y[0-9A-Fa-f]{8}\y/, "<id>", s); return s }
function clean(s) { gsub(/[\t\r\n]/, " ", s); return substr(s, 1, 200) }
function metric(name, inst, v) { mv[name "[" norm(inst) "]"] = v + 0; if (!((name "[" norm(inst) "]") in mo)) { mo[name "[" norm(inst) "]"] = ++nm; mord[nm] = name "[" norm(inst) "]" } }
function plain(name, v) { mv[name] = v + 0; if (!(name in mo)) { mo[name] = ++nm; mord[nm] = name } }
function addst(k, step, st, why) {
	if (!(k in rows)) { order[++nk] = k; stepof[k] = step; why0[k] = clean(why) }
	rows[k]++; has[k, st] = 1
	if (st != "PASS" && !(k in whybad)) whybad[k] = clean(why)
}
function agg(k) {
	if ((k, "FAIL") in has) return "FAIL"
	if ((k, "RIGFAULT") in has) return "RIG"
	if ((k, "RIG") in has && !((k, "PASS") in has) && !((k, "WARN") in has)) return "RIG"
	if ((k, "WARN") in has) return "WARN"
	return "PASS"
}

# ---- collect ------------------------------------------------------------------------------------------------------------------------
MODE == "collect" && $1 == "R" {
	src = $2; step = $3; st = $4; sec = $5; name = $6; why = $7
	if (sec == "install" || sec == "put back") next
	key = norm((src == "top" ? sec : step "::" sec) "::" name)
	if (st == "PASS" || st == "FAIL" || st == "WARN" || st == "RIG" || st == "RIGFAULT") addst(key, step, st, why)
	else next   # HEAL, VOID: no verdict
	if (name ~ /^movement .*: lag$/ && match(why, /^-?[0-9]+(\.[0-9]+)?/)) metric("lag_ms", key, substr(why, RSTART, RLENGTH))
	if (name ~ /^perf after /) {
		if (match(why, /p50[= ]([0-9]+(\.[0-9]+)?)/, m)) metric("frame_p50_ms", key, m[1])
		if (match(why, /p99[= ]([0-9]+(\.[0-9]+)?)/, m)) metric("frame_p99_ms", key, m[1])
	}
	if (src == "top" && name ~ / plugin log warnings$/) { wseen = 1; if (match(why, /^([0-9]+) new \[W\]/, m)) wsum += m[1] }
	if (src == "top" && name == "no crash") {
		if (st == "PASS") plain("crash_count", 0)
		else if (match(why, /new crash logs: (.*)$/, m)) plain("crash_count", int(split(m[1], w, " ") / 2))
	}
	next
}
MODE == "collect" && $1 == "O" {
	step = $2; line = $3; for (i = 4; i <= NF; i++) line = line " " $i
	if (match(line, /REPRO: (YES|NO|VOID)/, m)) {
		k = norm(step "::repro verdict"); addst(k, step, (m[1] == "NO" ? "PASS" : m[1] == "YES" ? "FAIL" : "RIG"), substr(line, RSTART))
	}
	if (match(line, /== ([a-z]+) moves, ([a-z]+) watches: ([A-Za-z_]+)/, m)) { leg[step] = m[1] " moves, " m[3]; want[step] = 1 }
	else if (want[step] && index(line, "D drawn path (what")) {
		if (match(line, /p95 ([0-9]+(\.[0-9]+)?)%/, m)) metric("jitter_p95_pct", step ": " leg[step], m[1])
		want[step] = 0
	}
	if (match(line, /^COUNTER (host|vm) ([A-Za-z][A-Za-z0-9]*) (-?[0-9]+(\.[0-9]+)?)$/, m)) metric(m[2], m[1], m[3])
	next
}
MODE == "collect" && $1 == "S" { if ($2 != "install" && $2 != "end" && $2 != "put back") secs += $3; next }
MODE == "collect" { next }

# ---- compare ------------------------------------------------------------------------------------------------------------------------
function readchecks(f, S, R, P, seq,    line, x) {
	if (f == "") return 0
	while ((getline line < f) > 0) { split(line, x, "\t"); S[x[1]] = x[3]; R[x[1]] = x[5]; P[x[1]] = x[2]; if (seq != "" && !(x[1] in ko)) { ko[x[1]] = ++nko; kord[nko] = x[1] } }
	close(f); return 1
}
function readmetrics(f, M,    line, x) {
	if (f == "") return
	while ((getline line < f) > 0) { split(line, x, "\t"); M[x[1]] = x[2]; if (!(x[1] in mo)) { mo[x[1]] = ++nm; mord[nm] = x[1] } }
	close(f)
}
function cls(a, b) {
	if (a == "") return (b == "FAIL" ? "REGRESSION" : "NEW")
	if (b == "") return "INCONCLUSIVE"
	if (a == "RIG" || b == "RIG") return "INCONCLUSIVE"
	if (a == b) return (a == "FAIL" ? "STILL-FAILING" : "SAME")
	if (a == "PASS") return "REGRESSION"
	if (a == "WARN") return (b == "FAIL" ? "REGRESSION" : "BETTER")
	return "FIXED"   # FAIL -> PASS or WARN
}
function abs(v) { return v < 0 ? -v : v }
MODE == "compare" { next }
END {
	if (MODE == "collect") {
		for (i = 1; i <= nk; i++) { k = order[i]; print k, stepof[k], agg(k), rows[k], ((k in whybad) ? whybad[k] : why0[k]) > CK }
		if (wseen && secs > 0) plain("warn_per_min", sprintf("%.2f", wsum * 60 / secs))
		for (i = 1; i <= nm; i++) print mord[i], mv[mord[i]] > MT
		close(CK); close(MT); exit 0
	}
	if (MODE != "compare") { print "baseline.awk: MODE is collect or compare" > "/dev/stderr"; exit 2 }
	incmax = 3
	while ((getline line < TOL) > 0) {
		sub(/\r$/, "", line)
		sub(/#.*/, "", line); n = split(line, t, " ")
		if (n == 0) continue
		if (t[1] == "inconclusive_max") { incmax = t[2] + 0; continue }
		if (n >= 4) { tw[t[1]] = t[2]; ta[t[1]] = t[3] + 0; tr[t[1]] = t[4] + 0 }
	}
	close(TOL)
	nko = 0; nm = 0
	readchecks(A, SA, RA, PA, "seq"); readchecks(B, SB, RB, PB, "seq")
	re = (A2 != "" && B2 != ""); if (re) { readchecks(A2, SA2, RA2, PA2, ""); readchecks(B2, SB2, RB2, PB2, "") }
	readmetrics(MA, MVA); readmetrics(MB, MVB)
	reM = (MA2 != "" && MB2 != ""); if (reM) { readmetrics(MA2, MVA2); readmetrics(MB2, MVB2) }
	reg = 0; fixed = 0; inc = 0; made = 0
	for (i = 1; i <= nko; i++) {
		k = kord[i]; a = (k in SA) ? SA[k] : ""; b = (k in SB) ? SB[k] : ""; step = (k in PB) ? PB[k] : PA[k]
		kind = cls(a, b); note = (b == "" ? "not made by the candidate" : (b == "FAIL" || b == "WARN" || b == "RIG") ? RB[k] : (a != "PASS" && a != "") ? "base: " RA[k] : "")
		if (kind == "INCONCLUSIVE" && re) {
			if ((k in SA2) || (k in SB2)) {
				a = (k in SA2) ? SA2[k] : a; b = (k in SB2) ? SB2[k] : b; kind = cls(a, b)
				note = "after a rerun" ((k in SB2) && SB2[k] != "PASS" ? ": " RB2[k] : "")
			} else note = "the rerun made it on neither side" (note != "" ? "; " note : "")
		}
		if ((a == "PASS" || a == "FAIL" || a == "WARN") && (b == "PASS" || b == "FAIL" || b == "WARN")) made++
		if (kind == "REGRESSION") reg++; else if (kind == "FIXED") fixed++; else if (kind == "INCONCLUSIVE") inc++
		print kind, step, k, (a == "" ? "-" : a), (b == "" ? "-" : b), note
	}
	for (i = 1; i <= nm; i++) {
		k = mord[i]; base = k; sub(/\[.*$/, "", base)
		rr = (reM && (k in MVA2) && (k in MVB2))   # both sides measured this metric again, so its rerun values are the newest pair
		xa = rr ? MVA2[k] : ((k in MVA) ? MVA[k] : "")
		xb = rr ? MVB2[k] : ((k in MVB) ? MVB[k] : "")
		if (xa == "" || xb == "") {   # no run measured it on both sides
			if (rr || (!reM && !((k in MVA) || (k in MVB)))) continue # a metric only one side of a rerun made, or none at all: nothing to compare
			print "MISSING", "metric", k, ((xa == "") ? "-" : xa), ((xb == "") ? "-" : xb), "on one side only"; continue
		}
		a = xa + 0; b = xb + 0
		if (!(base in tw)) { print "UNCHECKED", "metric", k, xa, xb, "no tolerance for " base " in the tolerance file"; continue }
		d = (tw[base] == "down") ? a - b : b - a   # how much worse the candidate is
		allow = ta[base]; r = tr[base] * abs(a) / 100; if (r > allow) allow = r
		tol = sprintf("tolerance %g (%g, or %g%% of %g)", allow, ta[base], tr[base], a)
		if (d > allow + 1e-9) { reg++; print "REGRESSION", "metric", k, xa, xb, sprintf("worse by %g, %s%s", d, tol, rr ? ", from the rerun" : "") }
		else if (-d > allow + 1e-9) print "IMPROVED", "metric", k, xa, xb, sprintf("better by %g, %s", -d, tol)
		else print "SAME", "metric", k, xa, xb, sprintf("%s by %g, %s%s", (d > 0 ? "worse" : "better"), abs(d), tol, rr ? ", from the rerun" : "")
	}
	why = ""; v = "PASS"
	if (reg > 0) v = "FAIL"
	else if (made == 0) { v = "FAIL"; why = " (no check was made on both sides: nothing was compared)" }
	else if (inc > incmax) { v = "FAIL"; why = " (more than the " incmax " inconclusive allowed: too little was compared)" }
	print "GATE: " v " " reg " regressions, " fixed " fixed, " inc " inconclusive" why
}
