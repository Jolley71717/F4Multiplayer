# The names a TLC model (.cfg) lists under one of its keywords, one a line: awk -v want=INVARIANT -f cfgnames.awk M.cfg
# (INVARIANT or INVARIANTS) or -v want=PROPERTY (PROPERTY or PROPERTIES). Comments are dropped first (\* to the end of the
# line, and (* ... *) over any lines), and a section ends only at the next keyword of the config language, wherever it
# stands on its line: a comment or an indent never ends one. Used by specs/tla/runall.sh and tools/check-files.sh.
BEGIN {
	split("CONSTANT CONSTANTS INIT NEXT SPECIFICATION INVARIANT INVARIANTS PROPERTY PROPERTIES CHECK_DEADLOCK " \
		"SYMMETRY VIEW CONSTRAINT CONSTRAINTS ACTION_CONSTRAINT ACTION_CONSTRAINTS ALIAS POSTCONDITION", k, " ")
	for (i in k) keyword[k[i]] = 1
	if (want != "INVARIANT" && want != "PROPERTY") { print "cfgnames.awk: want=INVARIANT or want=PROPERTY" > "/dev/stderr"; exit 2 }
	section = ""
	inblock = 0
}
{
	line = $0
	sub(/\r$/, "", line)
	out = ""
	while (line != "") {
		if (inblock) {
			p = index(line, "*)")
			if (p == 0) { line = ""; break }
			line = substr(line, p + 2)
			inblock = 0
			continue
		}
		pc = index(line, "\\*")
		pb = index(line, "(*")
		if (pc == 0 && pb == 0) { out = out line; break }
		if (pb == 0 || (pc != 0 && pc < pb)) { out = out substr(line, 1, pc - 1); break }
		out = out substr(line, 1, pb - 1) " "
		line = substr(line, pb + 2)
		inblock = 1
	}
	n = split(out, tok, /[ \t]+/)
	for (i = 1; i <= n; i++) {
		t = tok[i]
		if (t == "") continue
		if (t in keyword) {
			section = (t == "INVARIANT" || t == "INVARIANTS") ? "INVARIANT" : (t == "PROPERTY" || t == "PROPERTIES") ? "PROPERTY" : t
			continue
		}
		if (section == want) print t
	}
}
