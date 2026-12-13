# glide.awk legs.csv: a glide (a body that moves with its legs still) from a `legsprobe` file (ms,who,kind,name,value,taken,thread)
# that also holds the rig's own place marks of the body it watched. The rig (steps.sh engine_glide) reads the body's place
# (`refinfo`) and marks it in the probe at once (`legsprobe mark glide pos <x> <y>`), so each place is on the probe's own clock,
# a dev call late (the same lateness for every mark, so the speeds hold). `glide leg <name>` starts a leg, `glide end` ends it;
# place marks outside a leg are not read. WHO is the body's label in the who column (its form id as 8 hex digits): only its
# FootLeft and FootRight events count (without WHO every actor's do).
# Per leg, from its place marks: the speed across the ground between each two in a row. A moving stretch is a run of those at
# PACE u/s or faster; one of SPAN ms or longer is judged: its foot events, and its longest time with none, its edges counted
# (from its start to the first, from the last to its end; the whole stretch when it has none). It glides when it has no foot
# event, or a time with none longer than GAP ms. Two marks more than BREAK ms apart (the rig's reads stalled) end a stretch
# and are never judged. A place mark may also give where the game's own player was (`glide pos <x> <y> <px> <py>`): with NEAR,
# two marks either of which is more than NEAR u from it (a body the engine may not animate that far off) end a stretch too.
# One line a leg, in the order the legs began, then one line for all of them together (leg=all):
#   leg=<name> samples=<n> moving=<ms> spans=<n> speed=<u/s> top=<u/s> feet=<n> gap=<ms|-> still=<ms> glides=<n> at=<ms|-> far=<ms>
# samples  place marks in the leg; moving the time in moving stretches (judged or not); spans the stretches judged
# speed    the mean speed over the moving stretches (weighted by time; 0 when none); top the fastest between two marks
# feet     foot events in the judged stretches; gap the longest time with none in them (- when none was judged)
# still    the longest judged stretch with no foot event at all (0: none)
# glides   judged stretches that glide; at when the first of them began (probe ms; - none)
# far      the time between marks left out as further than NEAR from the player
# A file with no leg prints only leg=all, with samples=0.
BEGIN { FS = ","; if (PACE == "") PACE = 60; if (SPAN == "") SPAN = 1000; if (GAP == "") GAP = 1500; if (BREAK == "") BREAK = 2000 }
NR == 1 && $1 == "ms" { next }
$3 == "mark" {
	nw = split($4, w, " ")
	if (w[1] != "glide") next
	if (w[2] == "leg") { L++; name[L] = (nw >= 3 ? w[3] : "leg" L); NS[L] = 0; inLeg = 1; next }
	if (w[2] == "end") { inLeg = 0; next }
	if (w[2] == "pos" && inLeg && nw >= 4) {
		k = ++NS[L]; T[L, k] = $1 + 0; X[L, k] = w[3] + 0; Y[L, k] = w[4] + 0
		FAR[L, k] = (NEAR != "" && nw >= 6 && sqrt((w[3] - w[5]) ^ 2 + (w[4] - w[6]) ^ 2) > NEAR + 0)
	}
	next
}
(WHO == "" || $2 == WHO) && $3 == "out" && ($4 == "FootLeft" || $4 == "FootRight") { F[++NF_] = $1 + 0 }
# judge <from> <to>: one moving stretch, against the foot events (sorted)
function judge(a, b,    i, c, last, g) {
	c = 0; last = a; g = 0
	for (i = 1; i <= NF_; i++) {
		if (F[i] < a) continue
		if (F[i] > b) break
		if (F[i] - last > g) g = F[i] - last
		last = F[i]; c++
	}
	if (b - last > g) g = b - last
	spans++; feet += c; if (g > gap) gap = g
	if (c == 0 && b - a > still) still = b - a
	if (c == 0 || g > GAP) { glides++; if (at == "") at = a }
}
function reset() { samples = 0; moving = 0; spans = 0; feet = 0; gap = -1; still = 0; glides = 0; at = ""; sumd = 0; sumt = 0; top = 0; far = 0 }
function out(n) {
	printf "leg=%s samples=%d moving=%.0f spans=%d speed=%.0f top=%.0f feet=%d gap=%s still=%.0f glides=%d at=%s far=%.0f\n", n, samples, moving, spans,
		(sumt > 0 ? sumd / sumt * 1000 : 0), top, feet, (gap < 0 ? "-" : sprintf("%.0f", gap)), still, glides, (at == "" ? "-" : sprintf("%.0f", at)), far
}
END {
	# the foot events by time (a job thread's row can come in a little out of order)
	for (i = 2; i <= NF_; i++) { v = F[i]; j = i - 1; while (j >= 1 && F[j] > v) { F[j + 1] = F[j]; j-- } F[j + 1] = v }
	reset(); A_samples = 0; A_moving = 0; A_spans = 0; A_feet = 0; A_gap = -1; A_still = 0; A_glides = 0; A_at = ""; A_sumd = 0; A_sumt = 0; A_top = 0; A_far = 0
	for (l = 1; l <= L; l++) {
		reset(); n = NS[l]; samples = n
		# each step's speed; -1 for one not to be read (no time between, a stall of the reads, or too far from the player)
		for (k = 1; k < n; k++) {
			dt = T[l, k + 1] - T[l, k]
			if (dt <= 0 || dt > BREAK) { V[k] = -1; continue }
			if (FAR[l, k] || FAR[l, k + 1]) { V[k] = -1; far += dt; continue }
			D[k] = sqrt((X[l, k + 1] - X[l, k]) ^ 2 + (Y[l, k + 1] - Y[l, k]) ^ 2); V[k] = D[k] / dt * 1000
			if (V[k] > top) top = V[k]
		}
		k = 1
		while (k < n) {
			if (V[k] < PACE) { k++; continue }
			a = T[l, k]
			while (k < n && V[k] >= PACE) { sumd += D[k]; sumt += T[l, k + 1] - T[l, k]; k++ }
			b = T[l, k]; moving += b - a
			if (b - a >= SPAN) judge(a, b)
		}
		out(name[l])
		A_samples += samples; A_moving += moving; A_spans += spans; A_feet += feet; if (gap > A_gap) A_gap = gap; if (still > A_still) A_still = still
		A_glides += glides; if (A_at == "" && at != "") A_at = at; A_sumd += sumd; A_sumt += sumt; if (top > A_top) A_top = top; A_far += far
	}
	samples = A_samples; moving = A_moving; spans = A_spans; feet = A_feet; gap = A_gap; still = A_still; glides = A_glides; at = A_at; sumd = A_sumd; sumt = A_sumt; top = A_top; far = A_far
	out("all")
}
