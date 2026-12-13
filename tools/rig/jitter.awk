# jitter.awk -v who=<ep2|en0001A4D2|sme> -v label=<text> [-v from=<ms> -v to=<ms>] [-v friend=sme] <trace.csv> [<friend's trace.csv>]: the
# probe's numbers for one puppet
# (rows a build writes with `trace start <hz> probe`, src/DevCommands.cpp TraceCmd), or for our own player as the sender (sme).
# from/to keep only the rows stamped in that span (one leg of a course). Used by tools/rig/repro/standin-jitter.sh.
#
# A puppet's rows (ep<id> a friend's stand-in, en<form id> a mirrored NPC; one per engine update, stamped with the engine
# frame's time) give, over its frames moving faster than MOVING u/s:
#   M3 engine fights  |found - put|: how far the engine moved it between two of our updates; |drawn - put|: how far the
#                     place last drawn (its 3D) was from where it was put. Mean, p95, p99, max; frames over 0.5 u.
#   M4 vertical       sign changes of the per-frame dz it is put at (a body bobbing on stairs or a ledge), changes of its
#                     controller's state, and changes of its friend's in-air flag, for scale
#   M5 direction      frames whose played Direction (dirPlayed: the sender's when placed, the drawn one when gliding) is
#                     more than 45 degrees off the way the body really went (dirReal): the sideways run. S1: frames whose
#                     Direction read back before ours was written differs from what we played the frame before by more
#                     than 45 degrees: something else wrote it.
#   drive             of its moving frames, how many were placed, glided, put on its path while gliding, or moved by the
#                     engine with our step (puppetdrive move on, EngineDrive.h) (mode), and, gliding, how far off its path it
#                     was before the step (err): mean, p95, max; moved by the engine, the same across the ground apart, and
#                     the step the body really took (realX realY, from where the update before left it: mode-3 rows after
#                     another) on the one asked of the engine's movement calls (engAskX engAskY), in its own frame, as signed
#                     shares: along it (1 when the frame conversion is right, -1 mirrored) and across it (0 with no steady
#                     sideways part), against the ask of the same frame and of the frame before
#   also              frames the graph said bAnimationDriven, frames with no controller, the engine frame time
#   D  drawn path     what is on screen: the place its 3D was drawn at (drawn, read as each engine frame's first update
#                     began, so where the frame before left it), frame to frame, on the time it was drawn (wallMs of the
#                     update that put it there: on frames of uneven length the engine's frame timer is a frame out of step
#                     with it), over frames whose drawn 300 ms average speed is over MOVING: each step's speed off that
#                     average (mean and p95 weighted by how long each frame is shown; stalls under 0.3x, leaps over 1.7x),
#                     back-steps (a step going back against the 300 ms way by more than half a unit), reversals (a step
#                     more than 90 degrees off the step before, both over a unit), the change of velocity a frame
#                     against the average speed (mean, p95), vertical bobs a second (dz sign changes over a quarter unit),
#                     and the engine's own walk of it a frame (Actor::ApplyMovementDelta, asked and applied, and on how many
#                     frames it was held: builds with the engine columns). PASS when back-steps and reversals are at most
#                     1% and the step speed is off its average by at most 15% mean and 40% p95: what the pass criterion of
#                     tools/rig/repro/standin-jitter.sh is. The put path (M1, smooth.awk) can be even while what is drawn
#                     jumps: 2026-11-29 the glided put path was 7% off and the drawn one far off (the engine walked the body
#                     forward along its heading between our updates, StandInMove.h); with that walk held, the glide's steps
#                     on the frame timer's time stalled and leapt on the time they were drawn (Puppets::GlideClock).
#   V  drawn vertical with the mover's own trace as a second file (their game's, its who=friend rows, sme by default): the
#                     drawn height against the friend's own, the two traces lined up by the shift that best lays the drawn
#                     path across the ground on theirs (their clocks may differ: the shift has the stand-in's delay in it too).
#                     Over the spans the friend goes up or down faster than VMOVING (a jump, a fall off a ledge, stairs, a
#                     curb), from 100 ms before to 250 ms after, each span's heights fitted within 40 ms more (its shape, not
#                     its timing): how far the drawn height is off theirs (mean, p95), how far a frame's step up or down is
#                     off theirs over that frame (p95, max), the worst of that after the friend lands (landing snap), steps
#                     going down while they go up or the other way (z back-steps, over half a unit), and reversals while they
#                     go steadily one way; with the engine's vertical columns, the engine's fall asked and applied a frame.
#                     PASS when back-steps are at most 2%, reversals 1%, the height off theirs 1.5 u mean and 5 u p95, and the
#                     landing snap 6 u. 2026-11-29: with the walk held, the engine's fall dropped the body 6-29 u under the
#                     arc between our updates in a jump (StandInMove::Mode::kAll); glided, its height rounded the arc
#                     (MotionDrive::Tuning::heightFromPath). A 30 Hz path itself cuts about 4 u off a landing's corner.
#                     The back-steps are split: the put's own (the update's put went back against the friend too: the path or
#                     the drive) and the engine's between updates (the put went their way, what was drawn did not); and how
#                     often the put went back at all. Of the engine's: whether the actor's own place (found, col 15) went back
#                     too, by the last step end's write (finAfter) or by another writer after it, or only its 3D apart from its
#                     place; and how far the 3D and the place are off the put as each update begins.
#   W  (builds with the Seen3D columns, 68-77) the engine's vertical back-steps by the first point on the way from the put
#             to what is drawn where the 3D's root height went back too: as our update ended, as the step end's write was
#             done, before and after its animation step, as the next update began, or only in the drawn world height; and
#             how far each point is off the put. The point it first shows at is what moves the body apart from our put.
#   Z  step ends  (builds with the fin columns, 57-64; 65-67 for the steps up) over all its rows: its character controller's
#             physics step ends (bhkCharacterMoveFinishEvent: the controller's place handed to the actor), how many kept the
#             height it was at (game/StandInMove.h KeepsHeight, puppetdrive height ours or fall), on how many rows a step would
#             have dropped it over half a unit (the controller falling under where we put it: in a jump, off a rim) and how
#             far, and on how many the write did drop it; the same lifted, and the steps against the friend's way up or down
#             (StandInMove::Against). No bar: with height ours, "the write dropped it" and "lifted it" should be near none
#             while the friend goes up or down.
#   G  gait   (builds with the moveMode and gait columns) moving frames by the friend's sent speed (their legs': walk-pace
#             under 150 u/s, run-pace over 175, Gait::WALK_PACE and RUN_PACE) against the gait its graph was told (Gait.h),
#             and the moveMode bits the friend's game sent: a walk-pace frame told run is a friend walking played as a slow
#             run (public issue #703). PASS when, of the frames at a steady walk's pace (a second under 150), at most 2% were
#             told run, of those at a steady run's (half a second over 175) at most 1% told walk, and no change of the gait
#             told was turned back within 500 ms (a flicker at the threshold).
#   F  facing the heading our update gave it, frame to frame while its friend moves: turn rate mean and p95, and turn
#             reversals (a turn back against the frame before, both over a degree): a twitching facing (issue #704, a friend
#             in first person sent their camera's yaw).
#   L  legs   with the mover's own trace: over the frames its friend goes faster than MOVING (their way over 100 ms, the
#             traces lined up as for V), by the friend's camera: frames whose legs (the heading given plus the Direction the
#             graph played: read back on the next row, dirRead, since the engine's channels write it over ours on every
#             animation update, game/GraphChannels.h; the one given on a trace without it) go more than 45 degrees off the
#             friend's way; and of the frames the friend goes back against the body
#             they send (more than 135 degrees off it: the sme rows' sentHeading, their own heading on an older build), how
#             many legs played back (within 45 degrees of 0.5) and how many a forward run sliding back (within 45 of 0).
#             PASS when, for each camera, the legs are off at most 5%, going back is shown back on at least 90% (with 10
#             frames or more of it) and slides on at most 1%.
#   H  holds  (builds with the hold columns) moving frames on which, as the update began, the engine's channels were held
#             from writing the legs' Direction and speed (game/GraphChannels.h): by the process's
#             freezeGraphLocomotionChannels (an animation-driven movement agent's), the graph's bFreezeDirectionUpdate or its
#             bFreezeSpeedUpdate; and of those frames, how many still read back a Direction more than 45 degrees off the one
#             fed (feedDir on the row before): a hold that our update's (Puppets::Feed, Thaw) did not take off. No bar.
#   P  legs mode  (builds with puppetlegs, Puppets' post-channel columns) for each puppetlegs mode (col 50) and each way its
#             legs were fed (feedDir col 42, moving: feedSpeed col 43 over MOVING): forward 0, right 0.25, back 0.5, left
#             0.75: frames judged (each fed leg's first 2 rows left out), of them the Direction read back (dirRead, col 24)
#             within 0.05 of the one fed and Speed read back (col 25) over 0; the rows each leg took to read its Direction
#             back (mean, max); and over all its moving frames the process's hold as the channels ran (heldPoll col 52),
#             the Direction channel giving the graph ours (chDir col 53), and the engine walking the body back (engWay col
#             56 within 45 degrees of 0.5) of the frames it walked it. PASS when every way with 10 frames judged or more
#             reads both back on 90% of them, going back among them.
# Step evenness (M1) and off the line (M2) are smooth.awk's, run on the same rows (who=ep2).
#
# Our own player's rows (sme) give S2: frames moving faster than MOVING u/s whose Direction sent (the sent columns: in first
# person a third-person body's, game/BodyFacing.h; an older build's rows: our graph's, against our own heading) is
# more than 45 degrees off the way they really went, for each camera (first/third person) and weapon state (out/away).
BEGIN { FS = ","; MOVING = 100; OFF = 0.125; VMOVING = 60; if (friend == "") friend = "sme" }
FNR == 1 { next }
# V: the friend's own rows, from their game's trace (the second file)
ARGIND == 2 { if (who != "sme" && $2 == friend && (nfr == 0 || $1 > Ft[nfr])) { nfr++; Ft[nfr] = $1; Fx[nfr] = $3; Fy[nfr] = $4; Fz[nfr] = $5; Fh[nfr] = NF >= 15 && $14 > -999 ? $14 : $6; Fc[nfr] = $10 } next }
$2 != who { next }
(from != "" && $1 < from) || (to != "" && $1 > to) { next }
function turn(a, b,   d) { d = a - b; if (d < 0) d = -d; while (d > 1) d -= 1; return d > 0.5 ? 1 - d : d }
function hex(s) { return strtonum("0x" s) }
function pct(arr, n, q,   k) { if (n == 0) return 0; k = int(n * q); if (k < 1) k = 1; if (k > n) k = n; return arr[k] }
who == "sme" {
	if (n && $1 <= t) next
	n++; dt = n > 1 ? $1 - t : 0; t = $1
	sx = $3; sy = $4
	if (n > 1 && dt > 0 && dt < 200) {
		v = sqrt((sx - px) ^ 2 + (sy - py) ^ 2) / dt * 1000
		# the Direction we sent against the heading we sent (a build with the sent columns), else our graph's against our heading
		if (NF >= 16 && $14 > -999) { sd = $15; sr = (atan2(sx - px, sy - py) * 57.29578 - $14) / 360; sr -= int(sr); if (sr < 0) sr += 1 } else { sd = $8; sr = $9 }
		if (v > MOVING && sr >= 0 && sd >= 0) {
			k = ($10 == 1 ? "first" : "third") "-" ($11 == 1 ? "out" : "away")
			frames[k]++; if (turn(sd, sr) > OFF) off[k]++
		}
	}
	px = sx; py = sy
	next
}
{
	pw = cw; cw = $33 != "" ? $33 : $1  # the wall time of this update, and of the one before it (D)
	if (n && $1 <= t) next
	n++; dt = n > 1 ? $1 - t : 0; t = $1
	x = $3; y = $4; z = $5
	# D: where it was drawn as this frame began (its 3D; the engine's place when there is none), at the time it was drawn: that
	# of the update that put it there, the one before this
	Dt[n] = pw != "" ? pw : cw; if ($16 == 1) { Dx[n] = $17; Dy[n] = $18; Dz[n] = $19 } else { Dx[n] = $13; Dy[n] = $14; Dz[n] = $15 }
	# L: the heading this update gave, the Direction its legs were given, at the time it ran; and the graph's Direction read
	# back as it began, what the engine's channels wrote over ours on the animation update before: what was played
	Lt[n] = cw; Lh[n] = $6; Lp[n] = $28; Lg[n] = $24
	# P: by legs mode and the way its legs were fed, whether the graph read back what was fed (game/GraphChannels.h)
	if (NF >= 56 && $43 > MOVING && $42 >= 0) {
		Pm = $50; Pmodes[Pm] = 1
		Pw = turn($42, 0) < 0.05 ? "forward" : turn($42, 0.25) < 0.05 ? "right" : turn($42, 0.5) < 0.05 ? "back" : turn($42, 0.75) < 0.05 ? "left" : ""
		if (Pw != "") {
			if (Pw != Plw || Pm != Plm) { Pk = 0; Pfound = 0; Pruns[Pm, Pw]++ }
			Pk++
			Pgot = $24 >= 0 && turn($24, $42) <= 0.05
			if (Pgot && !Pfound) { Pfound = 1; Plag[Pm, Pw] += Pk - 1; if (Pk - 1 > Plagmax[Pm, Pw]) Plagmax[Pm, Pw] = Pk - 1; Plagn[Pm, Pw]++ }
			if (Pk > 2) { Pn[Pm, Pw]++; if (Pgot) Pok[Pm, Pw]++; if ($25 > 0) Psp[Pm, Pw]++ }
		}
		Plw = Pw; Plm = Pm
		PN[Pm]++
		if ($52 == 1) Pheld[Pm]++
		if ($53 >= 0 && turn($53, $42) <= 0.05) Pch[Pm]++
		if ($56 >= 0) { Pew[Pm]++; if (turn($56, 0.5) <= OFF) Peb[Pm]++ }
	} else if (NF >= 56) Plw = ""
	if (NF >= 37) { Ea[n] = $34; Ep[n] = $35; Eh[n] = $37; engcols = 1 }
	if (NF >= 39) { Ez[n] = $38; Ezp[n] = $39; engz = 1 }
	# Z: its controller's step ends since the update before (bhkCharacterMoveFinishEvent, StandInMove::KeepsHeight)
	if (NF >= 64) {
		Zrows++; Zcalls += $57; Zkept += $58; if ($64 == 1) Zours++; else if ($64 == 2) Zfall++
		if ($57 > 0 && $62 > 0.5) { Zd++; Zdsum += $62; if ($62 > Zdmax) Zdmax = $62; if ($58 > 0) Zdk++ }
		if ($57 > 0) { zl = $59 - $61; if (zl > 0.5) { Zl++; if (zl > Zlmax) Zlmax = zl } }
		# the steps up, and those against the way the friend's path went (builds with finLift finRise finAgainst, 65-67)
		if (NF >= 67) {
			Zx = 1; Zag += $67
			if ($57 > 0 && $65 > 0.5) { Zu++; Zusum += $65; if ($65 > Zumax) Zumax = $65 }
			if ($57 > 0) { zr = $61 - $59; if (zr > 0.5) { Zr++; if (zr > Zrmax) Zrmax = zr } }
		}
	}
	# V's split: the put of the update before this one (put col 12) and the drawn place (col 19): a frame's drawn step less the
	# put's own step is what the engine did between our updates
	Pz[n] = $9 == 1 ? $12 : ""
	# ... and where the engine's share was: the actor's own place as this update began (found, col 15), and where the last
	# controller step end left it (finAfter, col 61, builds with the fin columns)
	Qz[n] = $15; Az[n] = NF >= 64 && $57 > 0 ? $61 : ""
	# W: its 3D's root on the way from the put to what is drawn (builds with the Seen3D columns, 68-77): local as our update
	# ended, local as the last step end's write was done, world before and after its last animation step, local as this
	# update began; -99999 not seen
	if (NF >= 77) {
		Wx = 1
		W[n, 1] = $70; W[n, 2] = $72; W[n, 3] = $74; W[n, 4] = $75; W[n, 5] = $68
		Wpl[n] = $77; Wan[n] = $73
	}
	# G: the gait its graph was told against its friend's pace (the sent speed, their own legs') and moveMode bits; F: how its facing
	# (the heading our update gave) turns frame to frame
	if (NF >= 41 && $7 > 25) {
		g = $7 < 150 ? "walk-pace" : $7 <= 175 ? "between" : "run-pace"; G[g " " ($41 == 2 ? "run" : $41 == 1 ? "jog" : "walk")]++; Gm[sprintf("%X", and(hex($40), 0x1C0))]++; gn++
		# steady paces (Gait::WALK_PACE, RUN_PACE): under 150 for a second, over 175 for half of one; a change of the gait
		# told turned back within 500 ms is a flicker
		if ($7 < 150) { if (Gslow == "") Gslow = $1 } else Gslow = ""
		if ($7 > 175) { if (Gfast == "") Gfast = $1 } else Gfast = ""
		if (Gslow != "" && $1 - Gslow >= 1000) { Gw++; if ($41 == 2) Gwr++ }
		if (Gfast != "" && $1 - Gfast >= 500) { Gr++; if ($41 == 0) Grw++ }
		if (Glast != "" && $41 != Glast) { Gchanges++; if (Gchanged != "" && $1 - Gchanged < 500 && $41 == Gbefore) Gflick++; Gbefore = Glast; Gchanged = $1 }
		Glast = $41
	} else if (NF >= 41) { Gslow = Gfast = "" }
	if (n > 1 && dt > 0 && dt < 200) { dh = $6 - lh; while (dh > 180) dh -= 360; while (dh < -180) dh += 360; if ($7 > 25) { Fn++; Fs += (dh < 0 ? -dh : dh) * 1000 / dt; Ft2[Fn] = (dh < 0 ? -dh : dh) * 1000 / dt; if ((dh > 1 || dh < -1) && (ldh > 1 || ldh < -1) && dh * ldh < 0) Fr++ } ldh = dh }
	lh = $6
	speed = (n > 1 && dt > 0) ? sqrt((x - lx) ^ 2 + (y - ly) ^ 2) / dt * 1000 : 0
	if ($8 > 0) { ftsum += $8; ftn++ }
	if ($20 == -1) noctrl++
	if (n > 1 && $20 != lstate && $20 != -1 && lstate != -1) statechanges++
	air = and(hex($30), 8) != 0
	if (n > 1 && air != lair) airchanges++
	if (n > 1 && dt > 0 && dt < 200 && speed > MOVING) {
		m++; mt += dt
		if ($26 == 1) driven++
		modes[$31 + 0]++
		if (NF >= 49) {
			Hn++; held = 0
			if ($44 == 1) { Hc++; held = 1 }
			if ($46 == 1) { Hd++; held = 1 }
			if ($47 == 1) { Hs++; held = 1 }
			if ($24 >= 0 && lfeed != "" && lfeed >= 0 && turn($24, lfeed) > OFF) { Hoff++; if (held) Hheldoff++ }
		}
		if ($31 == 1) { ed[++ne] = $32; esum += $32 }
		# moved by the engine (mode 3): its error across the ground apart, and the step the body really took (realX realY, from
		# where the update before left it) against the one asked (engAskX engAskY), both in its own frame: the signed share along
		# the asked step (dot / |asked|^2: 1 when the frame conversion is right, -1 mirrored) and across it (cross / |asked|^2:
		# 0 with no steady sideways part); against this frame's ask and the one a frame before (the body's step may trail it)
		if ($31 == 3) {
			ee[++nee] = $32; eesum += $32
			if (NF >= 60 && lmode == 3) {
				Edot += $59 * $57 + $60 * $58; Ecross += $57 * $60 - $58 * $59; Esq += $57 * $57 + $58 * $58
				if (lask != "") { Pdot += $59 * lax + $60 * lay; Pcross += lax * $60 - lay * $59; Psq += lax * lax + lay * lay }
			}
		}
		if ($9 == 1) {
			f = sqrt(($13 - $10) ^ 2 + ($14 - $11) ^ 2 + ($15 - $12) ^ 2); fd[++nf] = f; fsum += f; if (f > 0.5) fover++
			if ($16 == 1) { d = sqrt(($17 - $10) ^ 2 + ($18 - $11) ^ 2 + ($19 - $12) ^ 2); dd[++nd] = d; dsum += d; if (d > 0.5) dover++ }
		}
		if ($29 >= 0 && $28 >= 0) {
			dn++; if (turn($28, $29) > OFF) sideways++
		}
		if ($24 >= 0 && lplayed != "" && lplayed >= 0) { rn++; if (turn($24, lplayed) > OFF) rewritten++ }
		dz = z - lz
		if (dz != 0) { s = dz > 0 ? 1 : -1; if (ls != 0 && s != ls) bobs++; ls = s }
	}
	lx = x; ly = y; lz = z; lstate = $20; lair = air; lplayed = $28; lfeed = NF >= 42 ? $42 : ""; lmode = $31; if (NF >= 60 && $31 == 3) { lask = 1; lax = $57; lay = $58 } else lask = ""
}
END {
	if (who == "sme") {
		if (!length(frames)) { printf "%s: no moving rows of our player (a build without trace probe, or nobody moved)\n", label; exit }
		printf "%s: the Direction we sent more than 45 deg off the way we went (S2):", label
		for (k in frames) printf " %s %d/%d (%.1f%%)", k, off[k], frames[k], off[k] * 100 / frames[k]
		printf "\n"
		exit
	}
	if (m < 10) { printf "%s: too few moving frames (%d of %d rows)\n", label, m, n; exit }
	asort(fd); asort(dd); asort(ed); asort(ee)
	printf "%s: %d moving frames of %d (frame %.1f ms)\n", label, m, n, ftn ? ftsum / ftn : 0
	printf "  M3 found-put: mean %.2f p95 %.2f p99 %.2f max %.2f u, %d over 0.5 u (%.1f%%) | drawn-put: mean %.2f p95 %.2f p99 %.2f max %.2f u, %d over 0.5 u\n", \
		nf ? fsum / nf : 0, pct(fd, nf, 0.95), pct(fd, nf, 0.99), nf ? fd[nf] : 0, fover, nf ? fover * 100 / nf : 0, \
		nd ? dsum / nd : 0, pct(dd, nd, 0.95), pct(dd, nd, 0.99), nd ? dd[nd] : 0, dover
	printf "  M4 vertical: dz sign changes %d (%.1f a second) | controller state changes %d, friend in-air changes %d | no controller %d rows\n", \
		bobs, (mt > 0 ? bobs * 1000 / mt : 0), statechanges, airchanges, noctrl
	printf "  M5 direction: played more than 45 deg off the way it went %d/%d (%.1f%%) | S1 Direction rewritten between our updates %d/%d | bAnimationDriven %d/%d\n", \
		sideways, dn, dn ? sideways * 100 / dn : 0, rewritten, rn, driven, m
	printf "  drive: placed %d, glided %d, put on its path while gliding %d, moved by the engine %d | gliding, off its path: mean %.2f p95 %.2f max %.2f u\n", \
		modes[0], modes[1], modes[2], modes[3], ne ? esum / ne : 0, pct(ed, ne, 0.95), ne ? ed[ne] : 0
	if (nee) printf "  engine-moved: off its path across the ground: mean %.2f p95 %.2f max %.2f u | the body's real step on the asked one: along %.2f across %.2f (on the one a frame before: along %.2f across %.2f)\n", \
		eesum / nee, pct(ee, nee, 0.95), ee[nee], (Esq > 0 ? Edot / Esq : 0), (Esq > 0 ? Ecross / Esq : 0), (Psq > 0 ? Pdot / Psq : 0), (Psq > 0 ? Pcross / Psq : 0)
	if (Hn) printf "  H holds of the channels as the update began (game/GraphChannels.h): process freeze %d/%d, bFreezeDirectionUpdate %d, bFreezeSpeedUpdate %d | Direction read back off the one fed %d/%d, %d of them held\n", \
		Hc, Hn, Hd, Hs, Hoff, Hn, Hheldoff
	for (Pm in Pmodes) {
		line = sprintf("  P legs %s:", Pm); pass = Pn[Pm, "back"] >= 10
		split("forward right back left", Pways, " ")
		for (i = 1; i <= 4; i++) {
			w = Pways[i]; k = Pn[Pm, w] + 0
			if (k == 0 && !Pruns[Pm, w]) continue
			line = line sprintf(" %s read back %d/%d, Speed>0 %d/%d, lag %.1f max %d rows (%d legs) |", w, Pok[Pm, w], k, Psp[Pm, w], k,
				Plagn[Pm, w] ? Plag[Pm, w] / Plagn[Pm, w] : -1, Plagn[Pm, w] ? Plagmax[Pm, w] : -1, Pruns[Pm, w])
			if (k >= 10 && (Pok[Pm, w] < 0.9 * k || Psp[Pm, w] < 0.9 * k)) pass = 0
		}
		printf "%s held at poll %d/%d, channels gave ours %d/%d, engine walked it back %d/%d | %s\n", line, Pheld[Pm], PN[Pm], Pch[Pm], PN[Pm], Peb[Pm], Pew[Pm], pass ? "PASS" : "FAIL"
	}
	drawn()
	vertical()
	if (Zrows) printf "  Z controller step ends: %d over %d rows, %d kept their height (height ours on %d rows, fall on %d) | a step would drop it over 0.5 u on %d rows (mean %.1f, max %.1f u), kept on %d | the write dropped it over 0.5 u on %d rows (max %.1f u)%s\n", \
		Zcalls, Zrows, Zkept, Zours, Zfall, Zd, Zd ? Zdsum / Zd : 0, Zdmax, Zdk, Zl, Zlmax, \
		Zx ? sprintf(" | a step would lift it over 0.5 u on %d rows (mean %.1f, max %.1f u), the write lifted it on %d (max %.1f u) | steps against the friend's way up or down %d", Zu, Zu ? Zusum / Zu : 0, Zumax, Zr, Zrmax, Zag) : ""
	gaitfacing()
	legs()
}
# D: the drawn path's smoothness, frame to frame (see the top)
function drawn(   i, lo, hi, ax, ay, tsum, net, avg, v, r, along, dvx, dvy, acc, s, ls, sx, sy, sz, st, dtt, rel, ac, m, an, rs, as, stalls, leaps, back, flips, bobs, mt, ea, ep, eh, en, pass, tw, wp, c, j, q) {
	for (i = 2; i <= n; i++) { dtt[i] = Dt[i] - Dt[i - 1]; sx[i] = Dx[i] - Dx[i - 1]; sy[i] = Dy[i] - Dy[i - 1]; sz[i] = Dz[i] - Dz[i - 1]; st[i] = sqrt(sx[i] ^ 2 + sy[i] ^ 2) }
	lo = 2; hi = 1; ax = ay = tsum = 0
	for (i = 3; i < n; i++) {
		# the steps ending within 150 ms of this frame: their net way and speed
		while (hi < n && Dt[hi + 1] <= Dt[i] + 150) { hi++; ax += sx[hi]; ay += sy[hi]; tsum += dtt[hi] }
		while (lo <= hi && Dt[lo] < Dt[i] - 150) { ax -= sx[lo]; ay -= sy[lo]; tsum -= dtt[lo]; lo++ }
		if (dtt[i] < 2 || dtt[i] > 200 || tsum <= 0) continue
		net = sqrt(ax ^ 2 + ay ^ 2); avg = net / tsum * 1000
		if (avg < MOVING) continue
		v = st[i] / dtt[i] * 1000; r = (v - avg) / avg; if (r < 0) r = -r
		m++; rel[m] = sprintf("%014.6f %.3f", r, dtt[i]); rs += r * dtt[i]; tw += dtt[i]; if (v < 0.3 * avg) stalls++; if (v > 1.7 * avg) leaps++  # weighted by how long the frame is shown
		along = (sx[i] * ax + sy[i] * ay) / net; if (along < -0.5) back++
		if (st[i] > 1 && st[i - 1] > 1 && sx[i] * sx[i - 1] + sy[i] * sy[i - 1] < 0) flips++
		if (dtt[i - 1] >= 2 && dtt[i - 1] <= 200) {
			dvx = sx[i] / dtt[i] - sx[i - 1] / dtt[i - 1]; dvy = sy[i] / dtt[i] - sy[i - 1] / dtt[i - 1]
			acc = sqrt(dvx ^ 2 + dvy ^ 2) * 1000 / avg; as += acc; ac[++an] = acc
		}
		if (sz[i] > 0.25 || sz[i] < -0.25) { s = sz[i] > 0 ? 1 : -1; if (ls && s != ls) bobs++; ls = s }
		mt += dtt[i]
		if (engcols) { ea += Ea[i]; ep += Ep[i]; eh += Eh[i]; en++ }
	}
	if (m < 10) { printf "  D drawn path: too few moving frames (%d)\n", m; return }
	asort(rel); asort(ac)
	for (j = 1; j <= m; j++) { split(rel[j], q, " "); c += q[2]; if (c >= 0.95 * tw) { wp = q[1] + 0; break } }
	pass = back * 100 / m <= 1 && flips * 100 / m <= 1 && rs / tw * 100 <= 15 && wp * 100 <= 40
	printf "  D drawn path (what is on screen): %d frames | step speed off its 300 ms average (time-weighted): mean %.1f%%, p95 %.0f%% | stalls %.1f%%, leaps %.1f%% | back-steps %.1f%% | reversals %.1f%% | velocity change a frame: mean %.2f, p95 %.2f x its speed | z bobs %.1f a second | ", \
		m, rs / tw * 100, wp * 100, stalls * 100 / m, leaps * 100 / m, back * 100 / m, flips * 100 / m, (an ? as / an : 0), pct(ac, an, 0.95), (mt > 0 ? bobs * 1000 / mt : 0)
	if (en) printf "engine walk a frame: asked %.2f, applied %.2f u, held on %d/%d | ", ea / en, ep / en, eh, en
	else printf "engine walk: no columns (an older build) | "
	printf "%s (bars: back-steps and reversals 1%%, step speed 15%% mean, 40%% p95)\n", pass ? "PASS" : "FAIL"
}
# V: the friend's place at the time a_t of their trace, linearly between their rows (in FX, FY, FZ); 0 outside it
function fat(a_t,   lo, hi, mid, a) {
	if (nfr < 2 || a_t < Ft[1] || a_t > Ft[nfr]) return 0
	lo = 1; hi = nfr
	while (hi - lo > 1) { mid = int((lo + hi) / 2); if (Ft[mid] <= a_t) lo = mid; else hi = mid }
	a = Ft[hi] > Ft[lo] ? (a_t - Ft[lo]) / (Ft[hi] - Ft[lo]) : 0
	FX = Fx[lo] + (Fx[hi] - Fx[lo]) * a; FY = Fy[lo] + (Fy[hi] - Fy[lo]) * a; FZ = Fz[lo] + (Fz[hi] - Fz[lo]) * a
	return 1
}
# V: how far the drawn path is across the ground from the friend's a_shift ms earlier (mean square, every a_every-th frame)
function across(a_shift, a_every,   i, c, k) {
	for (i = 2; i <= n; i += a_every) if (fat(Dt[i] - a_shift)) { c += (Dx[i] - FX) ^ 2 + (Dy[i] - FY) ^ 2; k++ }
	return k >= 50 ? c / k : -1
}
# V, L: the shift (ms) that best lays the drawn path across the ground on the friend's: their row at Dt - shift; "" when the
# traces do not overlap. Found once.
function lineup(   s, c, best, bc) {
	if (lined) return LD
	lined = 1; LD = ""
	for (s = -3000; s <= 3000; s += 20) { c = across(s, 4); if (c >= 0 && (best == "" || c < bc)) { bc = c; best = s } }
	if (best == "") return LD
	LD = best; for (s = best - 20; s <= best + 20; s++) { c = across(s, 1); if (c >= 0 && c < bc) { bc = c; LD = s } }
	return LD
}
# L: the friend's row at or before a_t (an index of their rows), 0 outside them
function fidx(a_t,   lo, hi, mid) {
	if (nfr < 1 || a_t < Ft[1] || a_t > Ft[nfr]) return 0
	lo = 1; hi = nfr
	while (hi - lo > 1) { mid = int((lo + hi) / 2); if (Ft[mid] <= a_t) lo = mid; else hi = mid }
	return Ft[hi] <= a_t ? hi : lo
}
function wrapdeg(a) { while (a >= 180) a -= 360; while (a < -180) a += 360; return a }
# L: the stand-in's legs against the way its friend goes (see the top)
function legs(   D, i, j, k, x0, y0, tv, ty, rel, ly, off, cam, judged, offn, back, shown, slid, pass, line, g, fromGraph, given, src) {
	if (!nfr) return
	D = lineup()
	if (D == "") { printf "  L legs: the two traces do not overlap\n"; return }
	fromGraph = 0
	for (i = 1; i <= n; i++) {
		if (Lp[i] < 0 || Lt[i] == "") continue
		# what the legs played: the graph's Direction read back on the next row (the engine's channels write it over ours on
		# every animation update, GraphChannels.h), else, on a trace without it, the one given
		if (i < n && Lg[i + 1] != "" && Lg[i + 1] >= 0) { g = Lg[i + 1]; fromGraph++ } else g = Lp[i]
		# the friend's way over 100 ms around the time this frame shows them, as a heading (degrees, 0 along +y)
		if (!fat(Lt[i] - D - 50)) continue
		x0 = FX; y0 = FY
		if (!fat(Lt[i] - D + 50)) continue
		tv = sqrt((FX - x0) ^ 2 + (FY - y0) ^ 2) / 0.1
		if (tv < MOVING) continue
		ty = atan2(FX - x0, FY - y0) * 57.29578
		j = fidx(Lt[i] - D); if (!j) continue
		cam = Fc[j] == 1 ? "first" : "third"
		# the friend's legs against the body they send (in first person a third-person body's, game/BodyFacing.h)
		rel = wrapdeg(ty - Fh[j])
		ly = Lh[i] + g * 360
		off = wrapdeg(ly - ty); if (off < 0) off = -off
		judged[cam]++; if (off > 45) offn[cam]++
		if (rel > 135 || rel < -135) {
			back[cam]++
			if (turn(g, 0.5) <= OFF) shown[cam]++
			if (turn(g, 0) <= OFF) slid[cam]++
			if (turn(Lp[i], 0.5) <= OFF) given[cam]++
		}
	}
	if (!length(judged)) { printf "  L legs: no frames with the friend moving over %d u/s\n", MOVING; return }
	pass = 1; line = ""
	for (k in judged) {
		line = line sprintf(" %s person: legs more than 45 deg off the friend's way %d/%d (%.1f%%), going back %d frames: legs back %d (%.0f%%; given back %d), a forward run sliding back %d;", \
			k, offn[k], judged[k], offn[k] * 100 / judged[k], back[k], shown[k], back[k] ? shown[k] * 100 / back[k] : 100, given[k], slid[k])
		if (offn[k] > 0.05 * judged[k] || (back[k] >= 10 && shown[k] < 0.9 * back[k]) || slid[k] > 0.01 * back[k]) pass = 0
	}
	src = fromGraph ? "the graph's Direction as played" : "the Direction given (no graph read-back in this trace)"
	printf "  L legs against the friend's way (%s; the friend's trace %d ms earlier):%s %s (bars: off 5%%, going back shown back 90%%, sliding 1%%)\n", src, D, line, pass ? "PASS" : "FAIL"
}
# V: the drawn vertical against the friend's (see the top)
function vertical(   s, c, best, bc, D, has, fz, fv, core, arc, last, i, ws, we, sh, bs, bsc, e, er, ne, esum, se, ses, nse, sz, fdz, psz, pfdz, back, flips, na, lsnap, lastcore, spans, shs, pass, ez, ezp, en, fz1, fz0, pst, pback, bput, beng, qst, bsink, bwriter, b3d, gap, g3, gl, ng, gsum3, gsuml, ws1, wst, wo, Wb, Wsum, Wk, Wanim, Wrows, Wname, line) {
	if (!nfr) { printf "  V drawn vertical: no friend trace (give the mover's trace as a second file)\n"; return }
	D = lineup()
	if (D == "") { printf "  V drawn vertical: the two traces do not overlap\n"; return }
	# the friend's height and vertical speed at the time each frame was drawn
	for (i = 1; i <= n; i++) if (fat(Dt[i] - D)) { has[i] = 1; fz[i] = FZ; if (fat(Dt[i] - D - 40)) { fv[i] = (fz[i] - FZ) / 0.04; core[i] = fv[i] > VMOVING || fv[i] < -VMOVING } }
	# its spans: the friend going up or down faster than VMOVING, from 100 ms before to 250 ms after (the take-off and the landing)
	last = -1e18; for (i = 1; i <= n; i++) { if (core[i]) last = Dt[i]; if (has[i] && Dt[i] - last <= 250) arc[i] = 1 }
	last = 1e18; for (i = n; i >= 1; i--) { if (core[i]) last = Dt[i]; if (has[i] && last - Dt[i] <= 100) arc[i] = 1 }
	for (i = 2; i <= n; i++) {
		if (!arc[i] || arc[i - 1]) continue
		for (we = i; we < n && arc[we + 1]; we++);
		ws = i; i = we; if (we - ws < 4) continue
		spans++
		# its shape, not its timing: the shift within 40 ms that fits the span's heights best
		bs = 0; bsc = -1
		for (sh = -40; sh <= 40; sh += 2) { c = 0; for (e = ws; e <= we; e++) if (fat(Dt[e] - D - sh)) c += (Dz[e] - FZ) ^ 2; if (bsc < 0 || c < bsc) { bsc = c; bs = sh } }
		shs += bs < 0 ? -bs : bs
		for (lastcore = we; lastcore > ws && !core[lastcore]; lastcore--);
		psz = pfdz = 0
		for (e = ws + 1; e <= we; e++) {
			if (Dt[e] - Dt[e - 1] < 2 || Dt[e] - Dt[e - 1] > 200 || !fat(Dt[e - 1] - D - bs)) { psz = pfdz = 0; continue }
			fz0 = FZ; if (!fat(Dt[e] - D - bs)) continue
			fz1 = FZ; na++
			er[++ne] = Dz[e] - fz1 < 0 ? fz1 - Dz[e] : Dz[e] - fz1; esum += er[ne]
			sz = Dz[e] - Dz[e - 1]; fdz = fz1 - fz0
			se = sz - fdz < 0 ? fdz - sz : sz - fdz; ses[++nse] = se
			if (e > lastcore && se > lsnap) lsnap = se
			# the put's own step over the same frame (its update before this one's against the one before that): a back-step it
			# shares is the path's or the drive's (the put went back too), one it does not is the engine's between our updates
			pst = Pz[e] != "" && Pz[e - 1] != "" ? Pz[e] - Pz[e - 1] : 0
			if ((fdz > 0.5 || fdz < -0.5) && (pst > 0.5 || pst < -0.5) && pst * fdz < 0) pback++
			if ((fdz > 0.5 || fdz < -0.5) && (sz > 0.5 || sz < -0.5) && sz * fdz < 0) {
				back++
				if ((pst > 0.5 || pst < -0.5) && pst * fdz < 0) bput++
				else {
					beng++
					# the engine's: did the actor's own place go back too (and was that the step end's write or something after
					# it), or only its 3D, apart from its place?
					qst = Qz[e] - Qz[e - 1]
					if ((qst > 0.5 || qst < -0.5) && qst * fdz < 0) { if (Az[e] != "" && (Az[e] - Qz[e] < 0.1 && Qz[e] - Az[e] < 0.1)) bsink++; else bwriter++ }
					else b3d++
					# W: the first point on the way from the put to what is drawn where its height went back too
					if (Wx) {
						ws1 = 6
						for (s = 1; s <= 5; s++) {
							if (W[e, s] == -99999 || W[e - 1, s] == -99999 || W[e, s] == "" || W[e - 1, s] == "") continue
							wst = W[e, s] - W[e - 1, s]
							if ((wst > 0.5 || wst < -0.5) && wst * fdz < 0) { ws1 = s; break }
						}
						Wb[ws1]++
					}
				}
			}
			# W: how far each point is off the put, over the spans
			if (Wx && Pz[e] != "") {
				for (s = 1; s <= 5; s++) if (W[e, s] != -99999 && W[e, s] != "") { wo = W[e, s] - Pz[e]; Wsum[s] += wo < 0 ? -wo : wo; Wk[s]++ }
				if (Wpl[e] != -99999 && Wpl[e] != "") { wo = Wpl[e] - Pz[e]; Wsum[6] += wo < 0 ? -wo : wo; Wk[6]++ }
				Wanim += Wan[e]; Wrows++
			}
			# how far apart the 3D, the actor's place and the put are as each update begins, over the spans
			if (Pz[e] != "") { gap = Dz[e] - Qz[e]; g3[++ng] = gap < 0 ? -gap : gap; gsum3 += g3[ng]; gap = Qz[e] - Pz[e]; gl[ng] = gap < 0 ? -gap : gap; gsuml += gl[ng] }
			if ((sz > 0.5 || sz < -0.5) && (psz > 0.5 || psz < -0.5) && sz * psz < 0 && fdz * pfdz > 0 && (fdz > 0.5 || fdz < -0.5) && (pfdz > 0.5 || pfdz < -0.5)) flips++  # against a friend going steadily one way
			psz = sz; pfdz = fdz
			if (engz) { ez += Ez[e]; ezp += Ezp[e]; en++ }
		}
	}
	if (na < 10) { printf "  V drawn vertical: too few frames moving up or down (%d): no jump, fall, ledge or stairs in this trace\n", na; return }
	asort(er); asort(ses)
	pass = back * 100 / na <= 2 && flips * 100 / na <= 1 && esum / ne <= 1.5 && pct(er, ne, 0.95) <= 5 && lsnap <= 6
	printf "  V drawn vertical against the friend's (jumps, falls, ledges, stairs): %d frames in %d spans (friend's trace %d ms earlier, fitted %.0f ms more a span) | z off the friend's: mean %.1f, p95 %.1f u | a frame's z step off the friend's: p95 %.1f, max %.1f u | landing snap %.1f u | z back-steps %.1f%% | z reversals %.1f%% | ", \
		na, spans, D, spans ? shs / spans : 0, esum / ne, pct(er, ne, 0.95), pct(ses, nse, 0.95), ses[nse], lsnap, back * 100 / na, flips * 100 / na
	if (en) printf "engine vertical a frame: asked %.2f, applied %.2f u | ", ez / en, ezp / en
	printf "of the back-steps, the put's own %d and the engine's between updates %d; the put went back on %.1f%% | ", bput, beng, pback * 100 / na
	if (ng) { asort(g3); asort(gl) }
	printf "the engine's: its place went back too %d (the step end's write %d, another writer after it %d), only its 3D apart from its place %d; as each update began, 3D off its place mean %.2f p95 %.2f u, its place off the put mean %.2f p95 %.2f u | ", \
		bsink + bwriter, bsink, bwriter, b3d, ng ? gsum3 / ng : 0, pct(g3, ng, 0.95), ng ? gsuml / ng : 0, pct(gl, ng, 0.95)
	printf "%s (bars: z back-steps 2%%, reversals 1%%, z off 1.5 u mean, 5 u p95, landing snap 6 u)\n", pass ? "PASS" : "FAIL"
	if (Wx) {
		split("our update's end (local)|the step end's write (local)|before its animation step (world)|after its animation step (world)|this update's start (local)|only the drawn world height", Wname, "|")
		line = "  W the engine's back-steps by where on the way from the put to what is drawn the 3D first went back:"
		for (s = 1; s <= 6; s++) line = line sprintf(" %s %d;", Wname[s], Wb[s])
		line = line " | off the put, mean:"
		for (s = 1; s <= 5; s++) line = line sprintf(" %s %.2f u;", Wname[s], Wk[s] ? Wsum[s] / Wk[s] : 0)
		printf "%s the actor's own height after its animation step %.2f u | animation steps an update %.2f\n", line, Wk[6] ? Wsum[6] / Wk[6] : 0, Wrows ? Wanim / Wrows : 0
	}
}
# G and F (see the top)
function gaitfacing(   k, line, ftmp, i) {
	if (gn) {
		line = ""; for (k in G) line = line sprintf(" %s %d,", k, G[k])
		printf "  G gait told against its friend's pace (moving frames by the sent speed: walk-pace under 150 u/s, run-pace over 175):%s | moveMode bits sent (0x40 walking, 0x80 running, 0x100 sprinting):", substr(line, 1, length(line) - 1)
		for (k in Gm) printf " %s %d", k, Gm[k]
		printf " | steady walk-pace (a second under 150) told run %d/%d (%.1f%%) | steady run-pace (half a second over 175) told walk %d/%d (%.1f%%) | gait changes %d, flickers (turned back within 500 ms) %d | ", \
			Gwr, Gw, Gw ? Gwr * 100 / Gw : 0, Grw, Gr, Gr ? Grw * 100 / Gr : 0, Gchanges, Gflick
		if (Gw + Gr == 0) printf "no steady pace to judge\n"
		else printf "%s (bars: steady walk told run 2%%, steady run told walk 1%%, no flicker)\n", (Gwr <= 0.02 * Gw && Grw <= 0.01 * Gr && Gflick == 0) ? "PASS" : "FAIL"
	}
	if (Fn >= 10) {
		for (i = 1; i <= Fn; i++) ftmp[i] = Ft2[i]
		asort(ftmp)
		printf "  F facing given, frame to frame while its friend moves: turn mean %.0f, p95 %.0f degrees a second | turn reversals (both over a degree) %.1f%% of %d frames\n", Fs / Fn, pct(ftmp, Fn, 0.95), Fr * 100 / Fn, Fn
	}
}
