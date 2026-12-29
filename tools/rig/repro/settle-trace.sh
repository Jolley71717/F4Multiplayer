#!/bin/bash
# settle-trace.sh <action> [args]
# One settlement action by a player's real input, for the rig plan that traces settlement sync in both games (tools/rig/plans/,
# docs/ENGINE-TRACE.md). Each call does one thing and returns, so the plan turns the engine trace on before it and reads the
# counts after it. No save, no load and no restart, since the trace lasts as long as the game's process.
#
# Actions
#   setup                        The set-up, by console and the dev channel, said so in the output. Sanctuary is made the host's
#                                (WorkshopScript.SetOwnedByPlayer, as the workshop checks do it) and the friend's own game's too,
#                                which stands in for the friend claiming it (a friend whose game doesn't own it gets no workshop
#                                mode by E, as workbench-not-owned.sh shows). Codsworth is made Sanctuary's settler in the host's
#                                game (WorkshopParentScript.AddActorToWorkshopPUBLIC) and held in place there with setrestrained
#                                and a setpos of the NPC, never of a player, as the sharedws-assign smoke step does. Both games
#                                must be joined at Sanctuary with bSharedWorkshop and bSharedWorkshopEdit on.
#   enter <who>                  That player walks to Sanctuary's workbench and presses E (a real walk and a real key).
#   leave <who>                  Out of workshop mode by a real Tab (lib.sh ws_leave, which says if it had to ask the game).
#   build <who> <name> <menu path> [base]
#                                The piece from the build menu with its keys, turned green with real mouse moves and put down
#                                with Enter, as workshop-real-menu.sh does. Kept as <name>, that game's piece.
#   scrap <who> <name|ref>       The player looks at the piece (turnto, the rig's aim) until workshop mode highlights it, presses
#                                the Scrap key of that game's control map and confirms with Accept, else E. A name the other
#                                game put down means its piece, so this game's copy of it is the one aimed at.
#   store <who> <name|ref>       The same with the Store key, the yes or no box answered with Accept, else E.
#   assign <who> <name|ref>      Codsworth highlighted and Accept (Command), then the piece highlighted and Accept (Assign).
#   carry <who> <x> <y> <edgeY>  The piece that player holds, carried by a real walk to there, over the cell's border at y=edgeY,
#                                turned with the mouse until it may be put down on that side, and put down with Accept.
#   cell <name> north|south      Both games keep the piece in the cell north (0000DD3F) or south (0000DD60) of y = 90112, looked
#                                at for up to 20 s.
#   watch <who> <name>           That player looks at the piece until workshop mode highlights it, and presses nothing.
#   nudge-back <who> <name>      The piece under that player's crosshair picked up with Accept and let go with Cancel, with no new
#                                look first: it must stand where it stood before the key.
#   ghost <who> <menu path>      A new piece's ghost from the build menu, left in that player's hands.
#   letgo <who>                  What that player holds let go of with Cancel. Exit 1 when nothing is held any more.
#   make <name> <base> <near> <dx> <dy> [wire|stack|alone]
#                                Set-up by the dev channel, said so: a host's piece made that far from another one, finished with
#                                the engine's steps, and wired to it (wswire) or standing on it (wsstack).
#   shift <who> <name> <x> <y>   A move without the grab (dev wsmove), for a piece no look can pick up here (a turret).
#   nudge <who> <name> <dx> <dy> A shift by that many units.
#   wired <a> <b>                The host's grids hold both pieces, and name nothing that is gone.
#   marker                       A map marker both maps hide, shown on the friend's map by its console (showmap <id> 1), said so.
#   free                         Codsworth let go (setrestrained 0).
#   look <who> <name|ref> [label]  One look at the piece from where the player stands: what the pick met, and what is highlighted.
# Pieces are put down on open ground west of the bench (HOST_SPOT for the host, FRIEND_SPOT for the friend, each "x y").
# Exit 0 when done (REPRO: NO), 2 when the scene could not be reached (REPRO: VOID, which says why). Names are kept in $PLAN_OUT.
cd "$(dirname "$0")" || exit 2
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/settle-trace}}
REPRO_NAME=settle-trace
. ./lib.sh
NORTH_CELL=0000DD3F; SOUTH_CELL=0000DD60   # Sanctuary's cells on both sides of y = 90112
BENCH=000250FE; CODSWORTH=${SETTLER:-0001CA7D}; CODS_SPOT=${CODS_SPOT:-"-79500 89560 7840"}
STATE=${PLAN_OUT:-$REPRO_OUT}/settle-trace.names
ACTION=$1; shift
touch "$STATE"

_put() { grep -v "^$1 " "$STATE" > "$STATE.new"; echo "$1 $2 $3" >> "$STATE.new"; mv -f "$STATE.new" "$STATE"; }   # _put <name> <who> <ref>
_who_of() { awk -v n="$1" '$1 == n { print $2 }' "$STATE" | tail -1; }
_ref_of() { awk -v n="$1" '$1 == n { print $3 }' "$STATE" | tail -1; }
# _target <who> <name|ref> prints that game's reference for it, its own piece or its copy of the other game's
_target() {
	local w r; [[ $2 =~ ^[0-9A-F]{8}$ ]] && { echo "$2"; return; }
	w=$(_who_of "$2"); r=$(_ref_of "$2"); [ -n "$r" ] || return 1
	if [ "$w" = "$1" ]; then echo "$r"; else r=$(_other_of "$1" "$r"); echo "${r:-$(_ref_of "$2@$1")}"; fi   # nothing lists a scrapped pair any more: then the one remembered at the build
}
# _hosts_of <friend's ref>: the host's own piece that this piece of the friend's stands for. The settlement is the host's, so a
# piece the friend builds is a copy of the one the host's game made for it: the pair is in the friend's list, the host lists none.
_hosts_of() { [[ $1 =~ ^[0-9A-F]{8}$ ]] || return 1; dc vm "wspower copies" | grep -oE "(^| )$1(\s\(not loaded\))?=[0-9]+:[0-9A-F]{8}" | grep -oE '[0-9A-F]{8}$' | head -1; }
_other_of() { if [ "$1" = host ]; then _hosts_of "$2"; else ws_copy_of "$1" "$2"; fi; }   # _other_of <who> <the other game's ref>
# _key <who> <event> prints that event's virtual key in the game's workshop control map (dev `controls workshop`) as 0x..
_key() { local v; v=$(dc "$1" "controls workshop" | grep -oE "(^| )$2=[0-9A-F]+" | head -1 | sed 's/.*=//'); [ -n "$v" ] && echo "0x$v"; }
_held() { local h; h=$(field "$(ws_state "$1")" held); [ -n "$h" ] && [ "$h" != 00000000 ]; }
_selected() { [ "$(field "$(ws_state "$1")" selected)" = "$2" ]; }
# _aim <who> <ref> turns the look at the piece's 3D until workshop mode highlights it on two reads 0.4 s apart. Nothing is pressed.
# The aims are those of steps.sh's _sws_aim_press, the bound's middle, each of the 4 largest nodes with a body a ray meets, heights and
# sides within the bound (tenths of its radius), then heights over the piece's own origin.
# _at <who> <ref>: "x y z", or gone (scrapped, or no such reference any more); an unanswered call gives neither. _apart <a> <b> <least> <most>: the two spots are that far from each other
_at() { local r; [ -n "$2" ] || { echo gone; return; }; r=$(dc "$1" "refinfo $2"); case "$r" in "error"*|"no "*) echo gone; return ;; esac; { [ "$(field "$r" disabled)" = true ] || [ "$(field "$r" deleted)" = true ]; } && { echo gone; return; }; echo "$(field "$r" x) $(field "$r" y) $(field "$r" z)"; }
_apart() { awk -v a="$1" -v b="$2" -v lo="$3" -v hi="$4" 'BEGIN { split(a, p, " "); split(b, q, " "); if (p[1] == "" || q[1] == "") exit 1; d = sqrt((p[1]-q[1])^2 + (p[2]-q[2])^2 + (p[3]-q[3])^2); exit !(d >= lo && d <= hi) }'; }
# _place <who> <ref> [max]: farther than max units (600), set-up by console (said): the player put 170 units beside the piece, towards the workbench
_place() {
	local who=$1 ref=$2 max=${3:-600} r x y z b bx by d p
	r=$(dc "$who" "refinfo $ref"); x=$(field "$r" x); y=$(field "$r" y); z=$(field "$r" z); [ -n "$z" ] || return 1
	read -r bx by <<<"$(pos_of "$who")"; d=$(dist_xy "${bx%.*} ${by%.*}" "${x%.*} ${y%.*}"); [ "${d:-9999}" -le "$max" ] && return 0
	b=$(dc "$who" "refinfo $BENCH")
	p=$(awk -v x="$x" -v y="$y" -v z="$z" -v bx="$(field "$b" x)" -v by="$(field "$b" y)" 'BEGIN { l=sqrt((bx-x)^2+(by-y)^2); if (l<1) { bx=x+1; by=y; l=1 } printf "%d %d %d", x+170*(bx-x)/l, y+170*(by-y)/l, z+12 }')
	say "set-up (console): $who placed at $p, beside $ref ($d units away before)"
	dc "$who" "setpos 14 $p" >/dev/null; sleep 4
}
_aim() {
	local who=$1 ref=$2 t r f dz ds nn nd ni nr cz oz h p m best="" bm=99999 aims="0:0 "
	dc "$who" "wsmode pick $ref" >/dev/null
	t=$(dc "$who" "turnto $ref 500 aim 0")
	r=$(grep -oE 'radius=[0-9]+' <<<"$t" | head -1 | cut -d= -f2); { is_int "$r" && [ "$r" -gt 0 ]; } || r=30
	nd=$(dc "$who" "nodes $ref" | tr ';' '\n' | grep -oE "#[0-9]+ [a-z]+ '[^']*' c=\([^)]*\) r=[0-9]+ body b[0-9]+:L[0-9]+" | grep -vE ':L(49|12)$' | sed -E 's/^#([0-9]+) .* r=([0-9]+) body.*/\1 \2/' | sort -k2,2nr | head -4)
	while read -r ni nr; do
		is_int "$ni" && is_int "$nr" || continue; [ "$nr" -gt 0 ] || nr=20
		for f in 0:0 -4:0 4:0 -7:0 7:0 0:-5 0:5; do aims+="n$ni/$(( nr * ${f%%:*} / 10 )):$(( nr * ${f#*:} / 10 )) "; done
	done <<<"$nd"
	for f in -4:0 4:0 -7:0 7:0 -2:0 2:0 0:-6 0:6 4:-6 4:6; do aims+="$(( r * ${f%%:*} / 10 )):$(( r * ${f#*:} / 10 )) "; done
	cz=$(dc "$who" "wsmode pick $ref" | grep -oE "$ref: center \([-0-9]+, [-0-9]+, [-0-9]+\)" | head -1 | grep -oE '[-0-9]+\)$' | tr -d ')')
	oz=$(field "$(dc "$who" "refinfo $ref")" z); oz=${oz%%.*}
	if is_int "$cz" && is_int "$oz"; then for h in 15 40 70 110; do aims+="$(( oz + h - cz )):0 "; done; fi
	for f in $aims; do
		nn=""; case "$f" in n*/*) nn=${f%%/*}; nn="node ${nn#n}"; f=${f#*/};; esac
		dz=${f%%:*}; ds=${f#*:}
		[ "$f" = 0:0 ] && [ -z "$nn" ] || t=$(dc "$who" "turnto $ref 500 aim ${nn:+$nn }$dz $ds")
		case "$t" in error*|"") dc "$who" "wsmode pick off" >/dev/null; AIMED="turnto said '$t'"; return 1;; esac
		sleep 1.2
		if ! _selected "$who" "$ref"; then   # the try whose ray passed nearest is the one told: the last ones look over the piece on purpose
			p=$(dc "$who" "wsmode pick $ref"); m=$(grep -oE "$ref: center .* miss=[0-9]+" <<<"$p" | grep -oE '[0-9]+$'); is_int "$m" && [ "$m" -lt "$bm" ] && { bm=$m; best="aim ${nn:+$nn }$dz:$ds: $p"; }
			continue
		fi
		sleep 0.4
		if _selected "$who" "$ref"; then dc "$who" "wsmode pick off" >/dev/null; AIMED="aimed ${nn:+at $nn }$dz:$ds"; return 0; fi
	done
	dc "$who" "wsmode pick off" >/dev/null; AIMED="never highlighted (radius $r), the nearest try: $(cut -c1-900 <<<"${best:-none told a miss}")"
	return 1
}
# _aim_round <who> <ref>: _aim, and when something stands in front of the piece (a wall, a thing with no reference), again from the
# other three sides of it, placed there by console (said so).
_aim_round() {
	local who=$1 ref=$2 side r p bx by first
	_aim "$who" "$ref" && return 0
	first=$AIMED
	for side in 90 180 270; do
		r=$(dc "$who" "refinfo $ref"); read -r bx by <<<"$(pos_of "$who")"
		p=$(awk -v x="$(field "$r" x)" -v y="$(field "$r" y)" -v z="$(field "$r" z)" -v bx="$bx" -v by="$by" 'BEGIN { a = 3.14159265 / 2; dx = bx - x; dy = by - y; l = sqrt(dx*dx + dy*dy); if (l < 1) { dx = 1; dy = 0; l = 1 } printf "%d %d %d", x + 160 * (dx*cos(a) - dy*sin(a)) / l, y + 160 * (dx*sin(a) + dy*cos(a)) / l, z + 20 }')
		say "set-up (console): $who placed at $p, a quarter further round $ref (nothing highlighted from the last side)"
		dc "$who" "setpos 14 $p" >/dev/null; sleep 4
		_aim "$who" "$ref" && { AIMED="$AIMED, from side $side"; return 0; }
	done
	AIMED="$first (and from no other side)"; return 1
}
# _confirm <who> <menu> answers the engine's own confirmation yes with the real key (Accept, else E)
_confirm() {
	local who=$1 menu=$2 k
	wait_for 6 menu_open "$who" "$menu" || { CONFIRMED="no $menu opened"; return 1; }
	k=$(_key "$who" Accept); rkey "$who" "${k:-0x0D}"; sleep 1
	if menu_open "$who" "$menu"; then rkey "$who" $VK_E; sleep 1; CONFIRMED="Accept, then E"; else CONFIRMED="Accept"; fi
	! menu_open "$who" "$menu"
}
_near() { rwalk "$1" "$2" "${3:-180}" 0.6 >/dev/null; }   # a real walk to about that far from the reference
_done() { _repro_finish; say "settle-trace: $ACTION: $*"; say "REPRO: NO - done"; exit 0; }

# _refresh <name>: a piece the friend built is its copy of the host's, and a rejoin takes the copies away and makes new ones under new
# IDs (2026-12-23: FF00120B buried at the link's loss, FF001268 after it). So the name goes to the copy that stands for the same piece
# of the host's now; with none listed (scrapped, or not back yet) the old one stays, and the check that follows says so.
_refresh() {
	local h c; [ "$(_who_of "$1")" = vm ] || return 0
	h=$(_ref_of "$1@host"); [ -n "$h" ] || return 0
	c=$(ws_copy_of vm "$h"); [ -n "$c" ] && [ "$c" != "$(_ref_of "$1")" ] || return 0
	say "settle-trace: $1 is $c in the friend's game now, no longer $(_ref_of "$1") (its copy of the host's $h was made again)"; _put "$1" vm "$c"
}

need_session
[ "$ACTION" = build ] || for a in "$@"; do _refresh "$a"; done
case "$ACTION" in
setup)
	r=$(dc host rules)
	[ "$(field "$r" sharedWorkshop)" = true ] || verdict VOID "the host's bSharedWorkshop is off (rules: sharedWorkshop=$(field "$r" sharedWorkshop))"
	[ "$(field "$r" sharedWorkshopEdit)" = true ] || verdict VOID "the host's bSharedWorkshopEdit is off (rules: sharedWorkshopEdit=$(field "$r" sharedWorkshopEdit))"
	for w in host vm; do
		if [ "$(field "$(dc $w "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)" != true ]; then
			say "set-up: Sanctuary made $w's own (console $BENCH.cf WorkshopScript.SetOwnedByPlayer 1)"
			dc $w "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3
		fi
	done
	dc vm "wsmode host" >/dev/null   # the shared mode the host's rules give, with no dev override
	ri=$(dc host "refinfo $CODSWORTH")
	{ [ "$(field "$ri" dead)" = false ] && [ "$(field "$ri" disabled)" != true ]; } || verdict VOID "Codsworth does not stand in the host's Sanctuary ($(cut -c1-160 <<<"$ri"))"
	[ "$(field "$ri" companion)" = false ] || verdict VOID "Codsworth is the host's companion (the host's game gives a companion no job)"
	say "set-up: Codsworth made Sanctuary's settler in the host's game (console AddActorToWorkshopPUBLIC), held at $CODS_SPOT (setrestrained, setpos of the NPC)"
	dc host "console cqf WorkshopParent \"WorkshopParentScript.AddActorToWorkshopPUBLIC\" $CODSWORTH $BENCH" >/dev/null; sleep 3
	dc host "console $CODSWORTH.setrestrained 1" >/dev/null
	dc host "setpos $CODSWORTH $CODS_SPOT" >/dev/null; sleep 3
	for e in Accept XButton Cancel; do [ -n "$(_key vm $e)" ] || verdict VOID "the friend's workshop control map has no key for $e ($(dc vm 'controls workshop' | cut -c1-200))"; done
	_done "Sanctuary the host's and the friend's game's; Codsworth the host's settler; keys Accept=$(_key vm Accept) Scrap=$(_key vm XButton) Store=$(_key vm Cancel)" ;;
enter)
	who=$1
	_ws_in "$who" && _done "$who was in workshop mode already"
	ws_enter_real "$who" $BENCH || { say "again after: $ENTER_SAID, ${BENCH_DIST:-?} units from the workbench"; _place "$who" $BENCH 130; ws_enter_real "$who" $BENCH; } || verdict VOID "$who's real E at the workbench opened no workshop mode ($ENTER_SAID)"
	_done "$who in workshop mode by a real E ($ENTER_SAID)" ;;
leave)
	ws_leave "$1"; _ws_in "$1" && verdict VOID "$1 did not leave workshop mode"
	_done "$1 out of workshop mode ($WS_LEFT)" ;;
build)
	who=$1 name=$2 path=$3 base=$4
	_ws_in "$who" || verdict VOID "$who is not in workshop mode (enter first)"
	if [ "$who" = host ]; then spot=${HOST_SPOT:--79750 89150}; else spot=${FRIEND_SPOT:--79900 89350}; fi
	dc "$who" "pad unplug" >/dev/null
	# shellcheck disable=SC2086
	rwalk "$who" $spot 60
	ws_top "$who" || verdict VOID "$who's build menu did not go back to its top ($(ws_path "$who"))"
	# shellcheck disable=SC2046
	ws_nav "$who" $(tr ',' ' ' <<<"$path") || verdict VOID "$who: $WS_NAV"
	if [ -n "$base" ]; then for i in $(seq 1 12); do [ "$(field "$(ws_state "$who")" heldBase)" = "$base" ] && break; rkey "$who" $VK_RIGHT; sleep 0.7; done; fi
	g=$(field "$(ws_state "$who")" held); gb=$(field "$(ws_state "$who")" heldBase)
	{ [ -n "$g" ] && [ "$g" != 00000000 ]; } || verdict VOID "$who holds no ghost after the menu ($WS_NAV)"
	ws_green "$who" || verdict VOID "$who's ghost $g never green"
	rkey "$who" $VK_ENTER; sleep 1.5
	if [ "$(field "$(ws_state "$who")" held)" = "$g" ] || [ "$(field "$(dc "$who" "refinfo $g")" deleted)" != false ]; then verdict VOID "$who's Enter put no piece down ($(ws_state "$who" | cut -c1-160))"; fi
	_put "$name" "$who" "$g"
	ws_top "$who"   # nothing held after, so the next ghost is the menu's to make
	# The plan's checks judge what came of it. This only waits for it, up to 30 s. The host's piece gets a copy in the friend's
	# game, and the friend's piece becomes its copy of the piece the host's game made for it.
	o=vm; [ "$who" = vm ] && o=host; sed -i "/^$name@/d" "$STATE"
	_landed() { G2=$(_other_of "$o" "$g"); [ -n "$G2" ] && _put "$name@$o" "$o" "$G2"; }
	if wait_for 30 _landed; then said="it landed in the other game"; else said="nothing in the other game after 30 s"; fi
	_done "$who put down $g (base $gb) as $name by Enter, $said" ;;
scrap | store)
	who=$1; ref=$(_target "$who" "$2") || true
	[ -n "$ref" ] || verdict VOID "$who has no piece for '$2' ($(cat "$STATE" | tr '\n' ' '))"
	_ws_in "$who" || verdict VOID "$who is not in workshop mode (enter first)"
	ws_top "$who"; _held "$who" && verdict VOID "$who's workshop mode holds something ($(ws_state "$who" | cut -c1-120))"
	# First to the spot its owner built it from, a way that game walked from the bench (the friend's straight walk from the
	# bench to the host's generator stuck 826 units off on something between), then up to the piece.
	ow=$(_who_of "$2"); if [ "$ow" = host ]; then spot=${HOST_SPOT:--79750 89150}; elif [ "$ow" = vm ]; then spot=${FRIEND_SPOT:--79900 89350}; else spot=""; fi
	# shellcheck disable=SC2086
	[ -n "$spot" ] && rwalk "$who" $spot 60
	_place "$who" "$ref"; _near "$who" "$ref"
	_aim_round "$who" "$ref" || verdict VOID "$who's workshop mode never highlighted $ref: $AIMED"
	if [ "$ACTION" = scrap ]; then k=$(_key "$who" XButton); m=ExamineConfirmMenu; else k=$(_key "$who" Cancel); m=MessageBoxMenu; fi
	rkey "$who" "$k"; sleep 1
	_confirm "$who" "$m" || verdict VOID "$who's $ACTION of $ref: the confirmation ($m) was not answered yes ($CONFIRMED; $(menus "$who"))"
	_done "$who pressed $ACTION ($k) on $ref ($AIMED) and confirmed with $CONFIRMED" ;;
assign)
	who=$1; ref=$(_target "$who" "$2") || true
	[ -n "$ref" ] || verdict VOID "$who has no piece for '$2' ($(cat "$STATE" | tr '\n' ' '))"
	_ws_in "$who" || verdict VOID "$who is not in workshop mode (enter first)"
	ws_top "$who"; _held "$who" && verdict VOID "$who's workshop mode holds something ($(ws_state "$who" | cut -c1-120))"
	k=$(_key "$who" Accept)
	_near "$who" $CODSWORTH 200
	_aim "$who" $CODSWORTH || verdict VOID "$who's workshop mode never highlighted Codsworth: $AIMED"
	rkey "$who" "$k"; sleep 1.5
	_commanded() { [ "$(field "$(dc "$who" wsmode)" assignCommanded)" = $CODSWORTH ]; }
	wait_for 5 _commanded || verdict VOID "$who's Accept on Codsworth gave no command mode (wsmode assignCommanded=$(field "$(dc "$who" wsmode)" assignCommanded))"
	_place "$who" "$ref"; _near "$who" "$ref"
	_aim "$who" "$ref" || verdict VOID "$who's workshop mode never highlighted $ref for the job: $AIMED"
	rkey "$who" "$k"; sleep 1.5
	_done "$who commanded Codsworth and gave him $ref with Accept ($k)" ;;
grab)
	# The real pick-up of a piece that stands: highlighted, then Accept. Workshop mode holds the piece itself after it, not a ghost.
	who=$1; ref=$(_target "$who" "$2") || true
	[ -n "$ref" ] || verdict VOID "$who has no piece for '$2'"
	_ws_in "$who" || verdict VOID "$who is not in workshop mode (enter first)"
	ws_top "$who"; _held "$who" && verdict VOID "$who's workshop mode holds something ($(ws_state "$who" | cut -c1-120))"
	_place "$who" "$ref"; _near "$who" "$ref"
	FROM=$(_at "$who" "$ref")
	if ! _aim "$who" "$ref"; then   # once more from the spot it was built from (the friend stood 130 units over the generator, 2026-12-23)
		if [ "$who" = host ]; then spot=${HOST_SPOT:--79750 89150}; else spot=${FRIEND_SPOT:--79900 89350}; fi
		# shellcheck disable=SC2086
		rwalk "$who" $spot 60; _place "$who" "$ref"; _near "$who" "$ref"
		_aim_round "$who" "$ref" || verdict VOID "$who's workshop mode never highlighted $ref: $AIMED"
	fi
	rkey "$who" "$(_key "$who" Accept)"; sleep 1.5
	h=$(field "$(ws_state "$who")" held)
	[ "$h" = "$ref" ] || verdict VOID "$who's Accept on $ref picked nothing up (held=$h; $(menus "$who"))"
	echo "$FROM" > "$REPRO_OUT/from-$2"
	_done "$who holds $ref by a real Accept ($AIMED)" ;;
drop)
	# The real put-down: a turn with the mouse, on until the piece is green, then Accept.
	who=$1; h=$(field "$(ws_state "$who")" held); _held "$who" || verdict VOID "$who holds nothing"
	b=$(dc "$who" "refinfo $h" | cut -c1-200); FROM=$(_at "$who" "$h")
	dc "$who" focus >/dev/null; for i in 1 2; do dc "$who" "mouse 400 0" >/dev/null; sleep 0.6; done
	ws_green "$who" || verdict VOID "$who's piece $h never green"
	rmark "$who" drop; rkey "$who" "$(_key "$who" Accept)"; sleep 1.5
	_held "$who" && verdict VOID "$who's Accept put $h not down ($(ws_state "$who" | cut -c1-160))"
	# Never tried again when it went back: the mod's own words say why, and the plan fails here.
	if ! _apart "$(_at "$who" "$h")" "$FROM" 8 99999; then
		say "settle-trace: $who's $h stands where it stood after the put-down: $(rsince "$who" drop | grep -E "$h (put back|let go)" | tail -1 | cut -c1-400)"; _repro_finish; exit 1
	fi
	_done "$who put $h down by a real Accept; before: $b; after: $(dc "$who" "refinfo $h" | cut -c1-200)" ;;
carry)
	who=$1 tx=$2 ty=$3 edge=$4
	h=$(field "$(ws_state "$who")" held); _held "$who" || verdict VOID "$who holds nothing"
	b=$(dc "$who" "refinfo $h" | cut -c1-200); FROM=$(_at "$who" "$h")
	[ "$ty" -gt "$edge" ] && side=1 || side=-1
	_past() { local y; y=$(field "$(dc "$who" "refinfo $h")" y); y=${y%.*}; is_int "$y" && [ $(( (y - edge) * side )) -ge 40 ]; }   # clear of the border, on the side it is carried to
	rwalk "$who" "$tx" "$ty" 60 0.5
	green=""; dc "$who" focus >/dev/null
	for p in 25 35 15; do
		pitch_down "$who" "$p"
		for i in $(seq 1 9); do
			[ "$(field "$(ws_state "$who")" canPlace)" = true ] && _past && { green=1; break 2; }
			dc "$who" "mouse 400 0" >/dev/null; sleep 0.9
		done
	done
	[ -n "$green" ] || verdict VOID "$who's piece $h never green past y=$edge (walk: $WALKED; $(ws_state "$who" | cut -c1-120); $(_at "$who" "$h"))"
	rmark "$who" drop; rkey "$who" "$(_key "$who" Accept)"; sleep 1.5
	_held "$who" && verdict VOID "$who's Accept put $h not down ($(ws_state "$who" | cut -c1-160))"
	if ! _apart "$(_at "$who" "$h")" "$FROM" 8 99999; then   # as drop: never tried again when it went back
		say "settle-trace: $who's $h stands where it stood after the put-down: $(rsince "$who" drop | grep -E "$h (put back|let go)" | tail -1 | cut -c1-400)"; _repro_finish; exit 1
	fi
	_done "$who carried $h over y=$edge and put it down by a real Accept; before: $b; after: $(dc "$who" "refinfo $h" | cut -c1-200)" ;;
cell)
	name=$1; case "$2" in north) want=$NORTH_CELL ;; south) want=$SOUTH_CELL ;; *) verdict VOID "cell wants north or south, not '$2'" ;; esac
	_ok() { A=$(field "$(dc host "refinfo $(_target host "$name")")" cell); B=$(field "$(dc vm "refinfo $(_target vm "$name")")" cell); [ "$A" = "$want" ] && [ "$B" = "$want" ]; }
	if wait_for 20 _ok; then _done "$name is in the $2 cell in both ($want)"; fi
	say "settle-trace: $name is not in the $2 cell ($want) in both: host '$A', friend '$B'"; _repro_finish; exit 1 ;;
watch)
	who=$1; ref=$(_target "$who" "$2") || true; [ -n "$ref" ] || verdict VOID "$who has no piece for '$2'"
	_ws_in "$who" || verdict VOID "$who is not in workshop mode (enter first)"
	ws_top "$who"; _held "$who" && verdict VOID "$who's workshop mode holds something ($(ws_state "$who" | cut -c1-120))"
	_place "$who" "$ref"; _near "$who" "$ref"
	_aim "$who" "$ref" || verdict VOID "$who's workshop mode never highlighted $ref: $AIMED"
	_done "$who looks at $ref, highlighted and not held ($AIMED)" ;;
ghost)
	who=$1; _ws_in "$who" || verdict VOID "$who is not in workshop mode (enter first)"
	ws_top "$who" || verdict VOID "$who's build menu did not go back to its top ($(ws_path "$who"))"
	# shellcheck disable=SC2046
	ws_nav "$who" $(tr ',' ' ' <<<"$2") || verdict VOID "$who: $WS_NAV"
	_held "$who" || verdict VOID "$who holds no ghost after the menu ($WS_NAV)"
	_done "$who holds the ghost $(field "$(ws_state "$who")" held)" ;;
letgo)
	who=$1; h=$(field "$(ws_state "$who")" held)
	_held "$who" || { say "settle-trace: $who holds nothing any more ($(ws_state "$who" | cut -c1-160))"; _repro_finish; exit 1; }
	rkey "$who" "$(_key "$who" Cancel)"; sleep 1.5
	[ "$(field "$(ws_state "$who")" held)" = "$h" ] && verdict VOID "$who's Cancel let $h not go ($(ws_state "$who" | cut -c1-160))"
	_done "$who let go of $h with Cancel" ;;
nudge-back)
	who=$1; ref=$(_target "$who" "$2") || true; [ -n "$ref" ] || verdict VOID "$who has no piece for '$2'"
	wait_for 5 _selected "$who" "$ref" || verdict VOID "$who's crosshair is no longer on $ref ($(ws_state "$who" | cut -c1-160))"
	FROM=$(_at "$who" "$ref")
	rkey "$who" "$(_key "$who" Accept)"; sleep 1.5
	h=$(field "$(ws_state "$who")" held); [ "$h" = "$ref" ] || verdict VOID "$who's Accept on $ref picked nothing up (held=$h)"
	rkey "$who" "$(_key "$who" Cancel)"; sleep 1.5
	_held "$who" && verdict VOID "$who's Cancel let nothing go ($(ws_state "$who" | cut -c1-160))"
	A=$(_at "$who" "$ref")
	if _apart "$A" "$FROM" 0 2; then _done "$who picked $ref up and cancelled: it stands where it did ($A)"; fi
	say "settle-trace: $who picked $ref up and cancelled: it stood at $FROM and is at $A now"; _repro_finish; exit 1 ;;
make)
	name=$1 base=$2 near=$(_target host "$3") dx=$4 dy=$5 how=${6:-alone}
	[ -n "$near" ] || verdict VOID "the host has no piece for '$3'"
	read -r x y z <<<"$(_at host "$near")"; [ -n "$z" ] || verdict VOID "the host's $near does not stand"
	r=$(dc host "wsreport place $base $BENCH quiet" | grep -oE '[0-9A-F]{8}' | head -1); [ -n "$r" ] || verdict VOID "the host made no piece of base $base"
	dc host "setpos $r $(awk -v x="$x" -v y="$y" -v z="$z" -v dx="$dx" -v dy="$dy" 'BEGIN { printf "%.1f %.1f %.1f", x + dx, y + dy, z }')" >/dev/null
	dc host "wsreport $r $BENCH" >/dev/null; sleep 2
	f=$(dc host "wsfinish $r $BENCH"); case "$f" in finished*) ;; *) verdict VOID "the host's finish of $r: $(cut -c1-160 <<<"$f")" ;; esac
	_put "$name" host "$r"; _at host "$r" > "$REPRO_OUT/from-$name"
	case "$how" in
	wire) f=$(dc host "wswire $near $r") ;;
	stack) f=$(dc host "wsstack $r $near") ;;
	*) f=alone ;;
	esac
	case "$f" in error*) verdict VOID "$how of $r and $near: $(cut -c1-160 <<<"$f")" ;; esac
	_copied() { [ -n "$(_target vm "$name")" ]; }   # (_target itself answers yes with nothing to print)
	wait_for 30 _copied || verdict VOID "the friend has no copy of $name ($r)"
	_done "set-up (dev channel): the host's $r (base $base) made as $name, $how: $(cut -c1-160 <<<"$f")" ;;
shift)
	who=$1; ref=$(_target "$who" "$2") || true; [ -n "$ref" ] || verdict VOID "$who has no piece for '$2'"
	r=$(dc "$who" "refinfo $ref"); z=$(field "$r" z); rz=$(field "$r" rz); echo "$(_at "$who" "$ref")" > "$REPRO_OUT/from-$2"
	f=$(dc "$who" "wsmove $ref $3 $4 $z ${rz:-0}")
	case "$f" in "copy "*asked* | "moved "*arrived=true*) _done "$who's $ref moved without the grab (dev wsmove): $(cut -c1-300 <<<"$f")" ;; esac
	say "settle-trace: $who's wsmove of $ref: $(cut -c1-300 <<<"$f")"; _repro_finish; exit 1 ;;
nudge)
	who=$1; ref=$(_target "$who" "$2") || true; read -r x y _ <<<"$(_at "$who" "$ref")"
	[ -n "$y" ] || verdict VOID "$who has no piece standing for '$2'"
	exec bash ./settle-trace.sh shift "$who" "$2" "$(awk -v a="$x" -v b="$3" 'BEGIN { printf "%.1f", a + b }')" "$(awk -v a="$y" -v b="$4" 'BEGIN { printf "%.1f", a + b }')" ;;
wired)
	a=$(_target host "$1"); b=$(_target host "$2"); g=$(dc host "wsgrid $BENCH")
	if [ -n "$a" ] && [ -n "$b" ] && grep -q "$a" <<<"$g" && grep -q "$b" <<<"$g" && grep -q 'gone named=0' <<<"$g"; then _done "the host's grids hold $a and $b, and nothing that is gone"; fi
	say "settle-trace: the host's grids don't hold $a and $b, or name something gone: $(cut -c1-300 <<<"$g")"; _repro_finish; exit 1 ;;
look)
	# look <who> <name|ref> [label]: from where the player stands, one look at the piece's centre: the pick's whole reply and what is highlighted.
	who=$1; ref=$(_target "$who" "$2") || true; [ -n "$ref" ] || verdict VOID "$who has no piece for '$2'"
	dc "$who" "wsmode pick $ref" >/dev/null; dc "$who" "turnto $ref 500 aim 0" >/dev/null; sleep 2.5
	r=$(dc "$who" "wsmode pick $ref"); s=$(ws_state "$who"); dc "$who" "wsmode pick off" >/dev/null
	say "settle-trace: look ${3:-}: $who at $(pos_of "$who") on $ref: $r"
	_done "look ${3:-}: $who's selected=$(field "$s" selected) held=$(field "$s" held)" ;;
body)
	# body <who> <name|ref>: does that piece have a collision body a look can meet, in that game? The pick's whole reply is said.
	who=$1; ref=$(_target "$who" "$2") || true; [ -n "$ref" ] || verdict VOID "$who has no piece for '$2'"
	_place "$who" "$ref"; dc "$who" "wsmode pick $ref" >/dev/null; dc "$who" "turnto $ref 500 aim 0" >/dev/null; sleep 2.5
	r=$(dc "$who" "wsmode pick off"); say "settle-trace: body: $who $ref: $r"
	case "$r" in
	*"no collision"*) say "settle-trace: $who's $ref has no collision"; _repro_finish; exit 1 ;;
	*"$ref: "*"bodies "*|*"$ref: bodies "*) _done "$who's $ref: $(grep -oE 'bodies [0-9]+ .*' <<<"$r" | head -1 | cut -c1-300)" ;;
	*) verdict VOID "the pick gave no line for $ref" ;;
	esac ;;
same)
	# same <name|ref> [gone|moved]: (a name: each game's own reference for it, the piece or the copy) both games have the piece standing within 8 units of each other (or, with gone, neither has it standing), looked at for up to 20 s
	ref=$1; gone=$2
	_ok() { A=$(_at host "$(_target host "$ref")"); B=$(_at vm "$(_target vm "$ref")"); if [ -n "$gone" ]; then [ "$A" = gone ] && [ "$B" = gone ]; else [ "$A" != gone ] && [ "$B" != gone ] && awk -v a="$A" -v b="$B" 'BEGIN { split(a, p, " "); split(b, q, " "); if (p[1] == "" || q[1] == "") exit 1; d = sqrt((p[1]-q[1])^2 + (p[2]-q[2])^2 + (p[3]-q[3])^2); exit !(d <= 8) }'; fi; }
	if [ "$gone" = moved ]; then
		f=$(cat "$REPRO_OUT/from-$ref" 2>/dev/null); [ -n "$f" ] || verdict VOID "$ref was never picked up, so it can't have moved"
		_ok() { A=$(_at host "$(_target host "$ref")"); B=$(_at vm "$(_target vm "$ref")"); [ "$A" != gone ] && [ "$B" != gone ] && _apart "$A" "$B" 0 8 && _apart "$A" "$f" 8 99999; }
	fi
	if wait_for 20 _ok; then _done "$ref ${gone:-stands alike} in both: host $A, friend $B"; fi
	say "settle-trace: $ref differs: host $A, friend $B"; _repro_finish; exit 1 ;;
landed)
	# landed <name>: the other game has a copy of that piece, of the same base and within 8 units, looked at for up to 30 s
	NAME=$1; w=$(_who_of "$1"); g=$(_ref_of "$1"); [ -n "$g" ] || verdict VOID "no piece named '$1'"; o=vm; [ "$w" = vm ] && o=host
	_ok() { _refresh "$NAME"; g=$(_ref_of "$NAME"); C=$(_target "$o" "$NAME"); [ -n "$C" ] || return 1; P=$(dc "$w" "describe $g"); Q=$(dc "$o" "describe $C"); [ -n "$(field "$P" base)" ] && [ "$(field "$P" base)" = "$(field "$Q" base)" ] && _apart "$(_at "$w" "$g")" "$(_at "$o" "$C")" 0 8; }
	if wait_for 30 _ok; then _done "$w's $1 ($g, base $(field "$P" base)) stands in $o's game as $C"; fi
	say "settle-trace: $w's $1 ($g, base $(field "$P" base)) is not in $o's game as it should be: copy '$C', base $(field "$Q" base)"; _repro_finish; exit 1 ;;
marker)
	# A marker neither map shows yet (its flags byte 00 in both games, by dev markers), then the friend's console ShowMap of it with
	# travel. That stands in for the friend finding the place. It sets the flags a discovery sets, and a walk there is out of
	# the rig's reach. The friend's MapShare reports it at its next poll (2 s), and the host's applies it with its own ShowMap.
	for q in "" e a o i n r s t l; do
		for id in $(dc host "markers $q" | grep -oE "[0-9A-F]{8} '[^']*' \[00" | cut -c1-8); do
			dc vm "markers $id" | grep -qE "$id '[^']*' \[00" && { MARK=$id; break 2; }
		done
	done
	[ -n "$MARK" ] || verdict VOID "no map marker found that both maps still hide (dev markers, 10 queries)"
	say "settle-trace: the friend's console showmap $MARK 1 (a discovery's flags, set by console)"
	dc vm "console showmap $MARK 1" >/dev/null
	_done "the friend's map shows $MARK ($(dc vm "markers $MARK" | cut -c1-120))" ;;
free)
	dc host "console $CODSWORTH.setrestrained 0" >/dev/null
	_done "Codsworth let go" ;;
*)
	verdict VOID "no such action '$ACTION' (setup, enter, leave, build, scrap, store, assign, grab, drop, carry, body, same, landed, look, cell, watch, nudge-back, ghost, letgo, make, shift, nudge, wired, marker, free)" ;;
esac
