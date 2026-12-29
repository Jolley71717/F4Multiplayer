#!/bin/bash
# joinplans.sh: several test plans as one, so a batch's plans share a start of the two games. Prints the joined plan.
#
#   bash tools/rig/joinplans.sh "<title>" <plan>[:<step>,<step>...] ... > <file>.plan
#   bash tools/rig/runplan.sh <file>.plan --partner ...
#
# <plan> is a name in tools/rig/plans (1104) or a path. With steps named, only those, in the plan's own order. A step's name
# gets its plan's in front (1104-early). Between two plans both players go back to the cell by console and must be joined. The
# plans' `final` steps become one at the end. All the plans must want the same cell, and put the same release back.
# One plan that wants a `newsession` gives it to them all, and the joined plan says whose it is.
# It doesn't know which plans may share a game: two that use up the same quest may not (their own headers say what they use).
PLANS="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/plans"
die() { echo "joinplans: $*" >&2; exit 2; }
[ $# -ge 2 ] || die "usage: joinplans.sh \"<title>\" <plan>[:<step>,...] ..."
title=$1; shift
cell=""; restore=""; fresh=""; heads=""; body=""; finals=""; first=1
for spec in "$@"; do
	name=${spec%%:*}; want=""; [[ $spec == *:* ]] && want=${spec#*:}
	f=$name; [ -f "$f" ] || f="$PLANS/$name.plan"
	[ -f "$f" ] || die "no plan $name"
	name=$(basename "$f" .plan)
	c=$(awk '$1 == "cell" { print $2; exit }' "$f"); c=${c:-SanctuaryExt}
	r=$(awk '$1 == "restore" { print $2; exit }' "$f"); r=${r:-latest}
	[ -z "$cell" ] || [ "$cell" = "$c" ] || die "$name wants the cell $c, the ones before it $cell"
	[ -z "$restore" ] || [ "$restore" = "$r" ] || die "$name puts $r back, the ones before it $restore"
	cell=$c; restore=$r
	grep -qE '^[[:blank:]]*newsession([[:space:]]|$)' "$f" && fresh+="${fresh:+, }$name"
	! grep -qE '^[[:blank:]]*hostini[[:blank:]]' "$f" || die "$name sets the host's ini before the games start: run it by itself"
	for s in ${want//,/ }; do
		awk -v s="$s" '{ sub(/\r$/, "") } $1 == "step" && $2 == s { ok = 1 } END { exit !ok }' "$f" || die "$name has no step $s"
	done
	heads+=$(awk '{ sub(/\r$/, "") } $1 == "timeline"' "$f")$'\n'
	[ $first = 1 ] || body+="step to-$name"$'\n'"coc host $cell"$'\n'"coc vm $cell"$'\n'"wait 5"$'\n'"need vm 'net status' 'status=joined' rejoin -- the VM is in the host's session"$'\n\n'
	first=0
	body+=$(awk -v n="$name" -v w=",$want," '{ sub(/\r$/, "") }
		$1 == "step" { on = (w == ",," || index(w, "," $2 ",")); if (on) { sub(/^step[ \t]+/, "step " n "-"); print } next }
		$1 == "final" { on = 0 } on' "$f")$'\n\n'
	finals+=$(awk '{ sub(/\r$/, "") } $1 == "step" { on = 0 } on; $1 == "final" { on = 1 }' "$f")$'\n'
done
printf 'title  %s\ncell   %s\nrestore %s\n%s%s\n%s' "$title" "$cell" "$restore" "${fresh:+newsession -- for $fresh$'\n'}" "$(grep . <<<"$heads")" "$body"
if grep -q '[^[:space:]]' <<<"$finals"; then printf 'final\n%s' "$(grep . <<<"$finals")"; echo; fi
