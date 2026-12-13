# held3d.awk <enginetrace.csv, sorted by seq>: 917's held 3D roots against the engine's job-list step, from the engine trace's ring
# (dev `enginetrace dump`: columns seq,frame,probe,thread,main,tag,extra). Used by plans/batch.sh `etrace heldcheck`.
#   f4mp_drop3d_hold     tag = the low 32 bits of the held 3D root's address, extra = the reference's form ID (decimal); sent on
#                        every Hold, and again with the same root when a hold restarts
#   f4mp_drop3d_release  tag = the same root bits, as Drop3D::Frame lets it go (HOLD_FRAMES = 2 of our frames later)
#   JobList_MainStep     the engine's job-list step +BD7240 on the main thread (extra 0 entered, 1 returned): the drain span
#   the drops            Actor_Reset3D, Actor_Reset3DRun, AIProcess_Update3dModel (tag = the actor's form ID) and any probe
#                        whose name holds Set3D (none in the trace's own table): a row of these for a reference whose root is
#                        held, inside a drain span, is the drop the hold is there to keep out of the drain
# Checks: every hold is let go (one still held at the end is allowed only within 3 frames of the last row); every release
# names a held root (one within 3 frames of the first row may be a hold from before the trace); no drop of a held reference
# inside a drain span. Prints one line per finding (at most 5 of each) and a last line
#   held3d: PASS|FAIL|EMPTY holds=.. restarts=.. releases=.. drains=.. drops=.. dropsInDrain=.. heldDropsInDrain=.. unreleased=.. orphanReleases=.. faceAtOnce=.. queued=..
# Exit 0 PASS, 1 FAIL, 3 EMPTY (no hold or no drain span in the rows: nothing to judge).
BEGIN { FS = ","; DROP = "^(Actor_Reset3D|Actor_Reset3DRun|AIProcess_Update3dModel)$|Set3D"; first = "" }
$1 == "seq" { next }
NF < 7 { next }
{
	frame = $2 + 0; probe = $3; tag = toupper($6); ex = $7 + 0
	if (ex < 0) ex += 4294967296
	if (first == "") first = frame
	last = frame
}
probe == "JobList_MainStep" {
	if ($5 == 1) { if (ex == 0) { indrain = 1; drains++ } else indrain = 0 }
	next
}
probe == "f4mp_drop3d_hold" {
	holds++; id = sprintf("%08X", ex)
	if (tag in held) { restarts++; heldat[tag] = frame; next }
	held[tag] = id; heldat[tag] = frame; heldform[id]++
	next
}
probe == "f4mp_drop3d_release" {
	releases++
	if (tag in held) { heldform[held[tag]]--; delete held[tag]; delete heldat[tag]; next }
	if (frame - first <= 3) { early++; next }
	orphan++; if (orphan <= 5) printf "release of root %s at frame %d (row %s) with no hold of it\n", tag, frame, $1
	next
}
probe == "f4mp_reset3d_queued" { if (ex == 1) faceNow++; else queued++; next }
probe ~ DROP {
	drops++
	if (!indrain) next
	inDrain++
	if (heldform[tag] > 0) { bad++; if (bad <= 5) printf "%s of %s at frame %d (row %s, thread %s) inside the job-list step while its root is held\n", probe, tag, frame, $1, $4 }
}
END {
	for (t in held) if (last - heldat[t] > 3) { open++; if (open <= 5) printf "root %s of %s held at frame %d never let go (last row frame %d)\n", t, held[t], heldat[t], last }
	verdict = (bad || orphan || open) ? "FAIL" : (!holds || !drains) ? "EMPTY" : "PASS"
	printf "held3d: %s holds=%d restarts=%d releases=%d drains=%d drops=%d dropsInDrain=%d heldDropsInDrain=%d unreleased=%d orphanReleases=%d earlyReleases=%d faceAtOnce=%d queued=%d\n", \
		verdict, holds, restarts, releases, drains, drops, inDrain, bad, open, orphan, early, faceNow, queued
	exit verdict == "PASS" ? 0 : verdict == "FAIL" ? 1 : 3
}
