# jitter.awk -v who=<ep2|en0001A4D2|sme> -v label=<text> [-v from=<ms> -v to=<ms>] <trace.csv>: the probe's numbers for one puppet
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
#   drive             of its moving frames, how many were placed, glided, or put on its path while gliding (mode), and,
#                     gliding, how far off its path it was before the step (err): mean, p95, max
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
# Step evenness (M1) and off the line (M2) are smooth.awk's, run on the same rows (who=ep2).
#
# Our own player's rows (sme) give S2: frames moving faster than MOVING u/s whose graph Direction (which is what we send) is
# more than 45 degrees off the way they really went, for each camera (first/third person) and weapon state (out/away).
BEGIN { FS = ","; MOVING = 100; OFF = 0.125 }
FNR == 1 { next }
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
		if (v > MOVING && $9 >= 0 && $8 >= 0) {
			k = ($10 == 1 ? "first" : "third") "-" ($11 == 1 ? "out" : "away")
			frames[k]++; if (turn($8, $9) > OFF) off[k]++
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
	if (NF >= 37) { Ea[n] = $34; Ep[n] = $35; Eh[n] = $37; engcols = 1 }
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
		if ($31 == 1) { ed[++ne] = $32; esum += $32 }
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
	lx = x; ly = y; lz = z; lstate = $20; lair = air; lplayed = $28
}
END {
	if (who == "sme") {
		if (!length(frames)) { printf "%s: no moving rows of our player (a build without trace probe, or nobody moved)\n", label; exit }
		printf "%s: our graph's Direction (sent) more than 45 deg off the way we went (S2):", label
		for (k in frames) printf " %s %d/%d (%.1f%%)", k, off[k], frames[k], off[k] * 100 / frames[k]
		printf "\n"
		exit
	}
	if (m < 10) { printf "%s: too few moving frames (%d of %d rows)\n", label, m, n; exit }
	asort(fd); asort(dd); asort(ed)
	printf "%s: %d moving frames of %d (frame %.1f ms)\n", label, m, n, ftn ? ftsum / ftn : 0
	printf "  M3 found-put: mean %.2f p95 %.2f p99 %.2f max %.2f u, %d over 0.5 u (%.1f%%) | drawn-put: mean %.2f p95 %.2f p99 %.2f max %.2f u, %d over 0.5 u\n", \
		nf ? fsum / nf : 0, pct(fd, nf, 0.95), pct(fd, nf, 0.99), nf ? fd[nf] : 0, fover, nf ? fover * 100 / nf : 0, \
		nd ? dsum / nd : 0, pct(dd, nd, 0.95), pct(dd, nd, 0.99), nd ? dd[nd] : 0, dover
	printf "  M4 vertical: dz sign changes %d (%.1f a second) | controller state changes %d, friend in-air changes %d | no controller %d rows\n", \
		bobs, (mt > 0 ? bobs * 1000 / mt : 0), statechanges, airchanges, noctrl
	printf "  M5 direction: played more than 45 deg off the way it went %d/%d (%.1f%%) | S1 Direction rewritten between our updates %d/%d | bAnimationDriven %d/%d\n", \
		sideways, dn, dn ? sideways * 100 / dn : 0, rewritten, rn, driven, m
	printf "  drive: placed %d, glided %d, put on its path while gliding %d | gliding, off its path: mean %.2f p95 %.2f max %.2f u\n", \
		modes[0], modes[1], modes[2], ne ? esum / ne : 0, pct(ed, ne, 0.95), ne ? ed[ne] : 0
	drawn()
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
