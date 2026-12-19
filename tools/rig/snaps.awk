# snaps.awk <a window of a game's plugin log>: how often the engine-driven mode (dev `puppetdrive move on`, EngineDrive.h)
# had to put a body right, from two of Puppets' lines (src/game/Puppets.cpp). The plugin logs each only at counts 1 to 5 and
# every 50th (MoveSync::Loggable), so both counts here are the least the window can hold: steps.sh's engine_glide takes the
# larger of these and the dev commands' exact counters.
#   "Puppets: <id> was <n> u off its path ... (<cause>): put on it, its character controller with it (<N> snaps so far)"
#       N counts every snap of the game's puppets since the last `puppetdrive move on` or `off` (one counter for all)
#   "Puppets: <id>'s graph was out of step with its owner's copy (moving=<b>); sent <event> again (<N> so far)"
#       N counts that body's resends (a counter for each)
# One line:
#   snaps=<n> snapLines=<n> causes=<cause:n,...|-> resyncs=<n> resyncLines=<n> resyncIds=<n> events=<event:n,...|->
# snaps    the largest "snaps so far" (0: none); causes the lines by the snap's cause, in the order first seen
# resyncs  for each body, its largest N less its smallest, plus one, all added: the resends the window shows
# events   the resend lines by the event sent again, in the order first seen
/Puppets: [0-9A-Fa-f]+ was [0-9.]+ u off its path.*\([0-9]+ snaps so far\)/ {
	sl++
	match($0, /\([0-9]+ snaps so far\)/); n = substr($0, RSTART + 1, RLENGTH - 1) + 0
	if (n > snaps) snaps = n
	if (match($0, /\([A-Za-z]+\): put on it/)) { c = substr($0, RSTART + 1, RLENGTH - 13); if (!(c in cause)) co[++nc] = c; cause[c]++ }
	next
}
/Puppets: [0-9A-Fa-f]+'s graph was out of step with its owner's copy.*sent [A-Za-z]+ again \([0-9]+ so far\)/ {
	rl++
	match($0, /Puppets: [0-9A-Fa-f]+'s graph/); id = substr($0, RSTART + 9, RLENGTH - 17)
	match($0, /sent [A-Za-z]+ again \([0-9]+ so far\)/); s = substr($0, RSTART + 5, RLENGTH - 5)
	e = substr(s, 1, index(s, " ") - 1); n = substr(s, index(s, "(") + 1) + 0
	if (!(e in ev)) eo[++ne] = e; ev[e]++
	if (!(id in lo)) { ids++; lo[id] = n; hi[id] = n }
	if (n < lo[id]) lo[id] = n
	if (n > hi[id]) hi[id] = n
}
END {
	for (id in lo) r += hi[id] - lo[id] + 1
	cs = ""; for (i = 1; i <= nc; i++) cs = cs (i > 1 ? "," : "") co[i] ":" cause[co[i]]
	es = ""; for (i = 1; i <= ne; i++) es = es (i > 1 ? "," : "") eo[i] ":" ev[eo[i]]
	printf "snaps=%d snapLines=%d causes=%s resyncs=%d resyncLines=%d resyncIds=%d events=%s\n", snaps, sl, cs == "" ? "-" : cs, r, rl, ids, es == "" ? "-" : es
}
