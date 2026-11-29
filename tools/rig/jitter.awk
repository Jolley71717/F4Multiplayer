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
	if (n && $1 <= t) next
	n++; dt = n > 1 ? $1 - t : 0; t = $1
	x = $3; y = $4; z = $5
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
}
