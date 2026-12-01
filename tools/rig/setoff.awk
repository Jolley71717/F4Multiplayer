# setoff.awk legs.csv: each marked take's set-off, from a `legsprobe` file (ms,who,kind,name,value,taken,thread) of the game that
# draws the stand-in (public issue #711; tools/rig/repro/standin-relaxed-back.sh). One line per mark segment:
#   <mark> relaxed=<0|1> firstTaken=<0|1|-> exit=<0|1> back=<ms|-> speed=<ms|->
# relaxed     the stand-in's graph entered its weapon-drawn relaxed idle (a taken RelaxedStateStart or g_archetypeRelaxedStateStart
#             row) after the last stop it took and before the take's first MoveStart: the take set off from that idle
# firstTaken  whether the graph took the take's first MoveStart (the relaxed idle refuses it, yet acts on it)
# exit        the graph's ExitOnMoveStart came out after that start (the relaxed idle's way out)
# back        ms from the graph's first entry into a locomotion state (CBTTransitionIn*) after that start to its first entry into
#             RunBack: how long the legs showed a forward move while their friend went back (- none in the take)
# speed       ms from that entry to the first Speed over 0 read off the graph: how long it moved while fed Speed 0, held to stand
#             (- none)
# Only rows of the stand-in (who WHO: its form id, as `legsprobe start <id>` labels it; p1 by default) count, and only the first 2000 ms after the take's first MoveStart.
#
# Then the verdict, by the marks' names (what comes before the first "-"; other marks are not judged), against MAX ms (150):
#   relaxedBack  a take that set off from the relaxed idle (relaxed=1 firstTaken=0 exit=1) going back: back at most MAX
#   relaxedFwd   the same going forward: speed at most MAX (fed its speed, so its gait and way are told, within MAX)
#   crouchBack   crouched, stood up, then back (the issue's own words): back at most MAX, whatever it set off from
#   VERDICT YES <why>   a judged take missed its bar (the forward run going back, or the legs held at Speed 0)
#   VERDICT NO <why>    at least two relaxedBack takes set off from the relaxed idle, and every judged take met its bar
#   VERDICT VOID <why>  fewer than two did (the scene was not reached: the idle flavour never relaxed the stand-in)
# On main the relaxed idle's set-off was found by the next resync's stop: back and speed 208 to 497 ms (the rig, 2026-11-29).
BEGIN { FS = ","; if (WHO == "") WHO = "p1"; if (MAX == "") MAX = 150; WINDOW = 2000 }
function flush(  kind, b, s, ex) {
	if (seg == "") return
	b = inT && backT ? sprintf("%.0f", backT - inT) : "-"
	s = inT && speedT ? sprintf("%.0f", speedT - inT) : "-"
	printf "%s relaxed=%d firstTaken=%s exit=%d back=%s speed=%s\n", seg, relaxed, (first ? firstTaken : "-"), exitSeen, b, s
	kind = seg; sub(/-.*/, "", kind)
	ex = relaxed && first && firstTaken == 0 && exitSeen
	if (kind == "relaxedBack" && ex) {
		nBack++
		if (b == "-" || b + 0 > MAX) bad = bad " " seg ":back=" b
	} else if (kind == "relaxedFwd" && ex) {
		nFwd++
		if (s == "-" || s + 0 > MAX) bad = bad " " seg ":speed=" s
	} else if (kind == "crouchBack" && first) {
		nCrouch++
		if (b == "-" || b + 0 > MAX) bad = bad " " seg ":back=" b
	} else if (kind == "relaxedBack" || kind == "relaxedFwd") {
		missed = missed " " seg
	}
}
NR == 1 { next }
$3 == "mark" { flush(); seg = $4; first = 0; firstTaken = "-"; relaxed = 0; exitSeen = 0; inT = 0; backT = 0; speedT = 0; next }
$2 != WHO { next }
$3 == "sent" && ($4 == "RelaxedStateStart" || $4 == "g_archetypeRelaxedStateStart" || $4 == "g_archetypeRelaxedStateStartInstant") && $6 == 1 { lastRelax = $1 + 0 }
$3 == "sent" && $4 == "MoveStop" && $6 == 1 { lastStop = $1 + 0 }
seg == "" { next }
$3 == "sent" && $4 == "MoveStart" && !first { first = $1 + 0; firstTaken = $6; relaxed = (lastRelax > 0 && lastRelax > lastStop) ? 1 : 0; next }
!first || $1 - first > WINDOW { next }
$3 == "out" && $4 == "ExitOnMoveStart" { exitSeen = 1 }
$3 == "out" && $4 ~ /^CBTTransitionIn/ && !inT { inT = $1 + 0 }
$3 == "out" && $4 == "CBTTransitionInRunBack" && !backT { backT = $1 + 0 }
$3 == "var" && $4 == "Speed" && $5 + 0 > 0 && !speedT { speedT = $1 + 0 }
END {
	flush()
	judged = sprintf("%d relaxed back, %d relaxed forward, %d crouch-stand back takes judged (bar %d ms)%s", nBack, nFwd, nCrouch, MAX, missed != "" ? "; not from the relaxed idle:" missed : "")
	if (bad != "") print "VERDICT YES missed the bar:" bad "; " judged
	else if (nBack >= 2) print "VERDICT NO " judged
	else print "VERDICT VOID " judged
}
