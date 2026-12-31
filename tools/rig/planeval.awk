# planeval.awk: one log check of a test plan (tools/rig/plans/README.md) over a window of a game's plugin log.
#
#     MODE=<mode> RE1=... RE2=... OP=... N=... LO=... HI=... awk -f planeval.awk <window file>
#
# The arguments come in the environment, never with -v: -v turns "\(" into "(" and a regex would change.
# Prints one verdict line, "PASS <reason>" or "FAIL <reason>", then up to 4 "CTX <log line>" lines: the lines a person
# needs to see why (the offending line and its neighbours, or the last lines before what was missing).
#
# Modes (RE1, RE2 and RES are extended regexes; RES is a list split by the character \x1f):
#   has      a line matches RE1
#   none     no line matches RE1
#   count    the lines matching RE1, compared with OP and N (== != < <= > >=)
#   order    lines matching each of RES, in that order (each after the one before)
#   before   a line matches RE1, and it comes before the first line matching RE2 (if any)
#   within   every line matching RE1 is followed within N s by a line matching RE2; "\1" in RE2 is replaced by RE1's
#            first group, taken literally (a stand-in's id). The gaps are said.
#   spacing  consecutive lines matching RE1 are between LO and HI s apart (needs two lines)
#   quiet    between two consecutive lines matching RE1, no line matches RE2 (needs two lines of RE1)
#   rising   the number in RE1's first group never goes down (needs a line)
#   each     every id in RE1's first group has a later line matching RE2, "\1" replaced by that id
#   report   never fails: the count of lines matching RE1, and the first of them (PASS, said as a note by the runner)
# Every mode but report FAILs on an empty window: a check that saw no log must never pass.
# A line's time is its "[HH:MM:SS.mmm]" stamp; a line with none takes the one before; a stamp far below the last is the
# next day.

function stamp(line,    m, t) {
	if (match(line, /^\[([0-9]+):([0-9]+):([0-9]+)(\.([0-9]+))?\]/, m)) {
		t = m[1] * 3600 + m[2] * 60 + m[3] + (m[5] != "" ? ("0." m[5]) + 0 : 0)
		if (have && t + dayadd < lastt - 43200) dayadd += 86400
		lastt = t + dayadd; have = 1
	}
	return have ? lastt : -1
}
function cut(s) { return length(s) > 220 ? substr(s, 1, 217) "..." : s }
function ctx(i) { if (i >= 1 && i <= n && nctx < 4) { print "CTX " cut(L[i]); nctx++ } }
function ctxrange(a, b,    i) { for (i = a; i <= b; i++) ctx(i) }
function hms(t,    s) { t = t % 86400; s = sprintf("%02d:%02d:%06.3f", int(t / 3600), int(t % 3600 / 60), t - int(t / 60) * 60); return s }
function lit(s) { gsub(/[][\\.^$*+?(){}|\/]/, "\\\\&", s); return s }  # s as a regex that matches only itself
function sub1(re, g,    out) { out = re; gsub(/\\1/, lit(g), out); return out }
function first(re, from,    i) { for (i = from; i <= n; i++) if (L[i] ~ re) return i; return 0 }
function cmp(a, op, b) {
	if (op == "==") return a == b; if (op == "!=") return a != b; if (op == "<") return a < b
	if (op == "<=") return a <= b; if (op == ">") return a > b; if (op == ">=") return a >= b
	return -1
}
function verdict(ok, why) { print (ok ? "PASS " : "FAIL ") why }

{ n++; L[n] = $0; T[n] = stamp($0) }

END {
	mode = ENVIRON["MODE"]; re1 = ENVIRON["RE1"]; re2 = ENVIRON["RE2"]; op = ENVIRON["OP"]
	nn = ENVIRON["N"] + 0; lo = ENVIRON["LO"] + 0; hi = ENVIRON["HI"] + 0
	if (n == 0 && mode != "report") { verdict(0, "the window holds no log lines: nothing was read, so nothing was checked"); exit }

	if (mode == "has") {
		i = first(re1, 1)
		if (i) { c = 0; for (j = i; j <= n; j++) if (L[j] ~ re1) c++; verdict(1, c " line(s), the first at " hms(T[i])) }
		else { verdict(0, "no line matches /" re1 "/ in " n " lines; the last lines:"); ctxrange(n - 2, n) }

	} else if (mode == "none" || mode == "count" || mode == "report") {
		c = 0; f = 0; for (i = 1; i <= n; i++) if (L[i] ~ re1) { c++; if (!f) f = i }
		if (mode == "report") { verdict(1, c " line(s)" (f ? ", the first at " hms(T[f]) : "")); if (f) ctx(f) }
		else if (mode == "none") { if (c == 0) verdict(1, "none in " n " lines"); else { verdict(0, c " line(s) match, the first at " hms(T[f]) ":"); ctxrange(f - 1, f + 1) } }
		else {
			r = cmp(c, op, nn)
			if (r < 0) verdict(0, "unknown comparison '" op "'")
			else if (r) verdict(1, c " line(s) (want " op " " nn ")")
			else { verdict(0, c " line(s), want " op " " nn (f ? "; the first:" : "")); if (f) ctx(f) }
		}

	} else if (mode == "order") {
		k = split(ENVIRON["RES"], R, "\037"); at = 0; said = ""
		for (j = 1; j <= k; j++) {
			i = first(R[j], at + 1)
			if (!i) {
				verdict(0, (j == 1 ? "no line matches /" R[1] "/" : "found up to /" R[j - 1] "/ (" hms(T[at]) "), then no /" R[j] "/ after it; from there:"))
				if (at) ctxrange(at, at + 2); else ctxrange(n - 2, n)
				exit
			}
			at = i; said = said (j > 1 ? ", " : "") hms(T[i])
		}
		verdict(1, k " in order at " said)

	} else if (mode == "before") {
		a = first(re1, 1); b = first(re2, 1)
		if (!a) { verdict(0, "no line matches /" re1 "/" (b ? "; the other came first:" : "")); if (b) ctx(b); else ctxrange(n - 2, n) }
		else if (b && b < a) { verdict(0, "/" re2 "/ came first (" hms(T[b]) "), then /" re1 "/ (" hms(T[a]) "):"); ctx(b); ctx(a) }
		else verdict(1, "at " hms(T[a]) (b ? ", before the other at " hms(T[b]) : ", the other never came"))

	} else if (mode == "within") {
		c = 0; bad = 0; gmin = ""; gmax = ""
		for (i = 1; i <= n; i++) {
			if (!match(L[i], re1, m)) continue
			c++; want = sub1(re2, (1 in m) ? m[1] : ""); hit = 0
			for (j = i + 1; j <= n && T[j] - T[i] <= nn; j++) if (L[j] ~ want) { hit = j; break }
			if (hit) { g = T[hit] - T[i]; if (gmin == "" || g < gmin) gmin = g; if (gmax == "" || g > gmax) gmax = g }
			else { bad++; if (bad == 1) { badi = i } }
		}
		gaps = (gmin == "" ? "" : sprintf(" (gaps %.2f-%.2f s)", gmin, gmax))
		if (c == 0) { verdict(0, "no line matches /" re1 "/, so nothing to time"); ctxrange(n - 2, n) }
		else if (bad) { verdict(0, bad " of " c " had no match within " nn " s" gaps "; the first:"); ctxrange(badi, badi + 2) }
		else verdict(1, c " of " c " within " nn " s" gaps)

	} else if (mode == "spacing" || mode == "quiet") {
		k = 0; for (i = 1; i <= n; i++) if (L[i] ~ re1) I[++k] = i
		if (k < 2) { verdict(0, k " line(s) match /" re1 "/: two are needed to check " (mode == "spacing" ? "their spacing" : "what lies between")); if (k) ctx(I[1]); else ctxrange(n - 2, n); exit }
		if (mode == "spacing") {
			said = ""
			for (j = 2; j <= k; j++) {
				g = T[I[j]] - T[I[j - 1]]; said = said (j > 2 ? ", " : "") sprintf("%.1f", g)
				if (g < lo || g > hi) { verdict(0, sprintf("a gap of %.1f s, want %s-%s s (gaps so far: %s):", g, lo, hi, said)); ctx(I[j - 1]); ctx(I[j]); exit }
			}
			verdict(1, k " lines, gaps " said " s")
		} else {
			for (j = 2; j <= k; j++) for (i = I[j - 1] + 1; i < I[j]; i++) if (L[i] ~ re2) {
				verdict(0, "/" re2 "/ at " hms(T[i]) ", between the lines at " hms(T[I[j - 1]]) " and " hms(T[I[j]]) ":"); ctx(I[j - 1]); ctx(i); ctx(I[j]); exit
			}
			verdict(1, "nothing between " k " lines")
		}

	} else if (mode == "rising") {
		k = 0; prev = ""; previ = 0
		for (i = 1; i <= n; i++) {
			if (!match(L[i], re1, m) || !(1 in m)) continue
			k++; v = m[1] + 0
			if (prev != "" && v < prev) { verdict(0, "went down from " prev " to " v ":"); ctx(previ); ctx(i); exit }
			prev = v; previ = i; if (k == 1) v0 = v
		}
		if (k == 0) { verdict(0, "no line matches /" re1 "/"); ctxrange(n - 2, n) } else verdict(1, k " line(s), from " v0 " to " prev)

	} else if (mode == "each") {
		k = 0; miss = 0; said = ""
		for (i = 1; i <= n; i++) {
			if (!match(L[i], re1, m) || !(1 in m) || (m[1] in SEEN)) continue
			SEEN[m[1]] = i; k++
		}
		for (id in SEEN) {
			want = sub1(re2, id); i = SEEN[id]; hit = 0
			for (j = i + 1; j <= n; j++) if (L[j] ~ want) { hit = 1; break }
			if (!hit) { miss++; said = said (miss > 1 ? " " : "") id; MISS[miss] = i }
		}
		if (k == 0) { verdict(0, "no line matches /" re1 "/: no ids to follow"); ctxrange(n - 2, n) }
		else if (miss) { verdict(0, miss " of " k " with no ending: " said "; their first lines:"); for (j = 1; j <= miss; j++) ctx(MISS[j]) }
		else verdict(1, "all " k " ended")

	} else verdict(0, "unknown check '" mode "'")
}
