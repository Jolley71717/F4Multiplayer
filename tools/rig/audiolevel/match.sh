#!/bin/bash
# match.sh <audiolevel file> <plugin log> [from HH:MM:SS] [to HH:MM:SS]: for each voice line in the plugin log (a debug-level
# "Conversations: <speaker> says '...'" line: a line our engine said, with its subtitle, or a friend's line we played, with its
# file), how loud the recorder heard the machine around it. Both files must come from the same machine (one clock). The line is
# logged as its sound starts: a window reaching a whole second back credits the tail of the line before (BEFORE_MS=1000 for ±1 s).
#
# Per line: the loudest 100 ms rms and peak (dBFS) from BEFORE_MS before to AFTER_MS after the log line (300 and 1000 by default),
# the local floor (the median 100 ms rms of the 3 s before that window), the rise over the floor, a verdict (sound: a rise of 6 dB
# or more; faint: 3 to 6; none: under 3), and the 100 ms rms values of the window. A line that starts softly ("It's... it's REALLY
# you!") can come up only 2 s in: AFTER_MS=3000 for such. Lines that follow each other raise the floor of the next.
rec=${1:?audiolevel file}; log=${2:?plugin log}; from=${3:-00:00:00}; to=${4:-99:99:99}
grep -E "Conversations: [0-9A-F]{8} says " "$log" | awk -v f="[$from" -v t="[$to" '$1 >= f && $1 < t' | awk -v REC="$rec" -v B="${BEFORE_MS:-300}" -v A="${AFTER_MS:-1000}" '
function ms(s,  t) { split(s, t, ":"); return (t[1] * 3600 + t[2] * 60 + t[3]) * 1000 }
BEGIN {
	while ((getline l < REC) > 0) {
		if (l !~ / rms=/) continue
		split(l, f, " "); split(f[4], r, "="); split(f[5], p, "=")
		n++; T[n] = ms(substr(f[1], 2, 12)); R[n] = r[2]; P[n] = p[2]
	}
	if (!n) { print "no level lines in " REC; exit 1 }
}
{
	t = ms(substr($1, 2, 12)); mx = -200; pk = -200; s = ""; k = 0; delete fl
	for (i = 1; i <= n; i++) {
		if (T[i] >= t - B && T[i] <= t + A) { if (R[i] > mx) mx = R[i]; if (P[i] > pk) pk = P[i]; s = s sprintf("%.0f ", R[i]) }
		if (T[i] >= t - B - 3000 && T[i] < t - B) fl[++k] = R[i]
	}
	if (mx == -200) { printf "%s no level lines around it | %s\n", $1, substr($0, index($0, "Conversations: ") + 15, 100); next }
	asort(fl); floor = k ? fl[int((k + 1) / 2)] : -120; rise = mx - floor
	verdict = rise >= 6 ? "sound" : rise >= 3 ? "faint" : "none"
	printf "%s %-5s rise=%.1f maxRms=%.1f maxPeak=%.1f floor=%.1f | %s\n   rms per 100 ms: %s\n", $1, verdict, rise, mx, pk, floor,
		substr($0, index($0, "Conversations: ") + 15, 100), s
}'
