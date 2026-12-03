# strides.awk legs.csv: one actor's foot events in a window after a mark, from a `legsprobe` file (ms,who,kind,name,value,taken,thread)
# that watches that actor alone (`legsprobe start me` in the walker's game, `legsprobe start <stand-in>` in the watcher's). The
# window starts SETTLE ms after the first mark named MARK and lasts WINDOW ms. One line:
#   feet=<n> gap=<ms> mark=<ms|->
# feet  FootLeft and FootRight events the actor's graph sent out in the window: a walk's steps, which a glide has none of
# gap   the longest time in the window with no foot event, its edges counted (from its start to the first, from the last to its
#       end; the whole window when there is none): a held pose shows as one long gap among steps
# mark  when the mark was (- none: then feet=0 gap=- and the caller has no window to judge)
# Used by tools/rig/steps.sh's sneak_holster on the walker's own graph and on its stand-in in the other game.
BEGIN { FS = ","; if (SETTLE == "") SETTLE = 0; if (WINDOW == "") WINDOW = 4000 }
NR == 1 && $1 == "ms" { next }
$3 == "mark" && $4 == MARK && markT == "" { markT = $1 + 0; from = markT + SETTLE; to = from + WINDOW; last = from; next }
markT != "" && $3 == "out" && ($4 == "FootLeft" || $4 == "FootRight") && $1 + 0 >= from && $1 + 0 <= to {
	t = $1 + 0
	if (t - last > gap) gap = t - last
	last = t; feet++
}
END {
	if (markT == "") { print "feet=0 gap=- mark=-"; exit }
	if (to - last > gap) gap = to - last
	printf "feet=%d gap=%.0f mark=%.0f\n", feet, gap, markT
}
