# waytake.awk -v ID=<mover's player id> -v TAKE=<name> <mover trace.csv> <watcher trace.csv> <mover legs.csv> <watcher legs.csv>
# One take of tools/rig/repro/standin-strafe-back.sh: how the mover's own game drew them, against how the watcher's game drew
# their stand-in, over the rows where they moved (faster than MOVING u/s). One line:
#   <take> me: first=<0|1> drawn=<0|1> legs=<dir> off=<dir> sent=<dir> shaped=<0|1> back=<0|1> | standin: legs=<dir> off=<dir> back=<0|1> fed=<dir>
#     | facing=<ok|OFF|TURNED> legs=<ok|OFF> way=<ok|MISSED|EXTRA> | me: <events> | standin: <events>
# All directions are turns against the body's own heading (0 ahead, 0.25 right, 0.5 behind, 0.75 left), circular means:
#   me legs      the mover's own graph's Direction (sme column dirGraph): the way their own legs play
#   me off       the way the mover really went against their own heading (sme dirReal): 0 when the body turns to face the move
#   me sent      the Direction their state carried (sme sentDir; in first person shaped by BodyFacing.h, shaped=1)
#   me back      the mover's own graph went into a Backward state in the take (legs probe: an event its graph sent out naming
#                Backward or RunBack, such as CBTTransitionInRunBack): their body backpedalled
#   standin legs the way the clip it played goes (ep column engWay: the engine's walk of the body by the clip's own root
#                motion, as jitter.awk reads it). Not dirRead or our iSyncDirection, since Puppets writes those itself (Direction 0.5
#                and iSyncDirection 1 going back), so they read back 0.5 and 1 under a forward clip. fed: what we fed it (dirSent)
#   standin off  the way the stand-in really went against its own heading (ep dirReal)
#   standin back the stand-in's graph went into a Backward state in the take, by its own events out (as for me back)
#   first, drawn the mover's camera (1 first person) and weapon (1 out) over the take, as their game had them
# Judged:
#   facing  OFF when the stand-in's off is more than 45 degrees from what its friend's state asked (me sent): it faced
#           another way than the body its friend's game drew (a strafe drawn as a sideways run facing the move, or the reverse)
#           TURNED when the weapon is out and the state asked for another way (me sent) than the mover went against their own
#           heading (me off), by more than 45 degrees: their body strafed (its weapon-out graph has the strafes) and the stand-in is
#           turned to face the move instead. Weapon away the graph has only forward clips, and the game's own holstered body turns
#           too, so the line only says "turned (the game's own holstered body)" and it isn't counted
#   legs    OFF when the stand-in's legs are more than 45 degrees from the way it really went (standin off): a forward clip
#           sliding back or sideways (the moonwalk), or a backpedal going forward
#   way     MISSED when the state asked for going back (me sent within 0.2 of 0.5) and the mover's own graph went into a Backward
#           state but the stand-in's never did; EXTRA when the stand-in's did and the state did not ask. With a pistol out the
#           game's own body backs up on a backward clip with no such event (moveBackward is refused, 2026-12-16), so there the
#           stand-in's owes none either, and legs tells a moonwalk
# A take with too few moving rows on either side says so and is not judged.
BEGIN {
	FS = ","; MOVING = 25; TWO_PI = 6.283185307
	if (ID == "") ID = 1
	who = "ep" ID
}
function addturn(key, t) { if (t < 0) return; sx[key] += sin(TWO_PI * t); cx[key] += cos(TWO_PI * t); n[key]++ }
function mean(key,  a) {
	if (n[key] < 3) return -1
	a = atan2(sx[key], cx[key]) / TWO_PI
	return a < 0 ? a + 1 : a
}
function apart(a, b,  d) { d = a - b; d -= int(d + (d < 0 ? -0.5 : 0.5)); return d < 0 ? -d : d }
function fmt(t) { return t < 0 ? "-" : sprintf("%.2f", t) }
function note(side, name,  k) {
	k = side SUBSEP "last"
	if (ev[k] == name) return
	ev[k] = name
	if (evn[side] >= 12) { if (evn[side] == 12) { ev[side] = ev[side] " ..."; evn[side]++ } return }
	ev[side] = ev[side] (evn[side]++ ? " " : "") name
}
FNR == 1 { file++ }
# The mover's own trace: sme rows (ms,sme,x,y,z,rz,speed,dirGraph,dirReal,first,drawn,sneak,moveMode,sentHeading,sentDir,shaped)
file == 1 && $2 == "sme" && $7 + 0 > MOVING {
	addturn("meLegs", $8 + 0); addturn("meOff", $9 + 0); addturn("meSent", $15 + 0)
	shaped += ($16 + 0); first += ($10 + 0); drawn += ($11 + 0); smeRows++
}
# The watcher's trace: the stand-in's rows (ep<id>; speedSent col 7, dirSent 27, dirReal 29, engWay 56)
file == 2 && $2 == who && $7 + 0 > MOVING {
	addturn("siLegs", $56 + 0); addturn("siFed", $27 + 0); addturn("siOff", $29 + 0); epRows++
}
# The legs probes: ms,who,kind,name,value,taken,thread (the mover's own graph is "me", the stand-in p<id>)
(file == 3 && $2 == "me") || (file == 4 && $2 == "p" ID) {
	side = file == 3 ? "me" : "si"
	if (($3 == "sent" && $6 == "1") || $3 == "out") {
		if ($3 == "out" && $4 ~ /[Bb]ackward|[Rr]un[Bb]ack/) back[side] = 1
		if (tolower($4) ~ /walk|run|jog|sprint|move|back|forward|turn|strafe|lean/) note(side, $4)
	}
}
END {
	if (smeRows < 5 || epRows < 5) {
		printf "%s not judged: %d moving rows of the mover's own, %d of the stand-in's\n", TAKE, smeRows, epRows
		exit
	}
	meSent = mean("meSent"); siOff = mean("siOff"); siLegs = mean("siLegs")
	if (siLegs < 0) {
		printf "%s not judged: the stand-in's rows carry no engWay (the clip's own way), a build without the engine columns\n", TAKE
		exit
	}
	facing = meSent >= 0 && siOff >= 0 && apart(meSent, siOff) > 0.125 ? "OFF" : "ok"
	meOff = mean("meOff"); weaponOut = drawn * 2 > smeRows
	turned = meSent >= 0 && meOff >= 0 && apart(meSent, meOff) > 0.125
	if (turned && weaponOut && facing == "ok") facing = "TURNED"
	legs = siLegs >= 0 && siOff >= 0 && apart(siLegs, siOff) > 0.125 ? "OFF" : "ok"
	wantBack = meSent >= 0 && apart(meSent, 0.5) < 0.2
	way = wantBack && back["me"] && !back["si"] ? "MISSED" : (!wantBack && back["si"] ? "EXTRA" : "ok")
	printf "%s me: first=%d drawn=%d legs=%s off=%s sent=%s shaped=%d back=%d | standin: legs=%s off=%s back=%d fed=%s | facing=%s legs=%s way=%s%s | me: %s | standin: %s\n",
		TAKE, (first * 2 > smeRows), weaponOut, fmt(mean("meLegs")), fmt(meOff), fmt(meSent), (shaped * 2 > smeRows), back["me"] + 0,
		fmt(siLegs), fmt(siOff), back["si"] + 0, fmt(mean("siFed")), facing, legs, way, (turned && !weaponOut ? " turned (the game's own holstered body)" : ""), ev["me"], ev["si"]
}
