#!/bin/bash
# companion-loot.sh <step>: what a companion takes from a shared container is gone from it in the friend's game too.
#   setup   the host's companion recruited (console), the container stocked in both games, and the friend opens it and sees the rows
#   host    the host orders their companion to loot it: they hold it all, it is told once, and the friend finds the container empty
#   npc     somebody who is nobody's companion takes the same (console removeallitems): nothing is told, the friend's stays full
#   friend  the friend's own companion is recruited and ordered to loot it, and the host finds the container empty
#   shut    shared storage: the container shut to the friend by its owner (dev storage rule), the friend's companion is ordered to loot it:
#           nothing moves, the friend is told once, and the order isn't tried again (after the step friend)
#   clean   both dismissed, the container emptied
# The order is real input. A with the crosshair on the companion puts them in command mode (the activate handler's button event, +DE0E40,
# ID 2234894). A with the crosshair on a container out of the player's own reach is then the command to loot it (ActivateRef +5144B0,
# ID 2201147, gives it by +D733A0, ID 2233152); within reach (+D744D0, ID 2233157: fActivatePickLength, 180) the same press is the
# player's own take. So the player stands STAND units off; command mode picks up to 2000 (fCommandRequestPickDistance).
# Console, said so: recruiting, the companion brought beside the player before each order, the stock, the third case, and the end of
# command mode after the order was carried out.
# Each line begins "LOOT: <step>". Exit 0: as it should be, 1: not, 2: VOID (the scene was never reached).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 900
STEP=${1:-}; BOX=${BOX:-00086214}; STAND=${STAND:-350}; BEYOND=${BEYOND:-230}
AMMO=${AMMO:-0001F278}; AMMO_N=${AMMO_N:-24}; AID=${AID:-00023736}; AID_N=${AID_N:-3}   # AID: Stimpak
HOSTS=${HOSTS:-00002F1F}     # Piper, the host's companion
FRIENDS=${FRIENDS:-0001CA7D} # Codsworth: nobody's companion in step npc, the friend's own in step friend
void() { say "LOOT: $STEP VOID: $*"; exit 2; }
bad() { say "LOOT: $STEP WRONG: $*"; exit 1; }
on_end dc host "pad unplug"; on_end dc vm "pad unplug"

# n_in <who> <ref> <item>: how many that reference holds in that game; nothing when the game gave no answer
n_in() {
	local c; c=$(dc "$1" "contents $2"); [[ $c == "$2:"* ]] || return 1
	c=$(grep -oE " $3x[0-9]+" <<<"$c" | head -1); echo "${c:+${c##*x}}${c:-0}" | sed 's/ .*//'
}
both_in() { echo "$(n_in "$1" "$2" $AMMO) $(n_in "$1" "$2" $AID)"; }   # "<ammo> <aid>"
box_is() { [ "$(both_in "$1" "$BOX")" = "$2" ]; }
grown() { awk -v a="$1" -v b="$2" 'BEGIN { split(a, p, " "); split(b, q, " "); print q[1] - p[1], q[2] - p[2] }'; }
takes() { field "$(dc "$1" 'net status')" companionTakes; }            # <told>/<not noted, the inbox full>
ours() { dc "$1" companions | grep -qE "=$2 '[^']*' owner=[0-9]+ ours=true"; }
mirrored() { dc "$1" "mirror $2" | grep -q 'mirror=true loaded=true'; }
commanded() { [ "$(field "$(dc "$1" wsmode)" assignCommanded)" = "$2" ]; }
aimed() { dc "$1" "crosshair $2" | grep -q 'ok crosshair='; }
far_off() { dist_xy "$(pos_of "$1")" "$(box_xy "$1")"; }
box_xy() { local r; r=$(dc "$1" "refinfo $BOX"); echo "$(field "$r" x) $(field "$r" y)"; }
ref_xy() { local r; r=$(dc "$1" "refinfo $2"); echo "$(field "$r" x) $(field "$r" y)"; }
plug() { dc "$1" 'pad stick l 0 0 300' >/dev/null; sleep 1.5; }        # the press a pad starts with is lost
awake() { local i; for i in 1 2 3; do dc "$1" controls | grep -q ' camera=1' || return 0; dc "$1" 'pad stick r 0.4 0 300' >/dev/null; sleep 1.5; done; }
FULL="$AMMO_N $AID_N"

stock() {   # the container emptied and stocked in each game by itself: from nothing, so neither tells the other
	local w
	for w in host vm; do dc $w "console $BOX.removeallitems" >/dev/null; done; sleep 2
	for w in host vm; do box_is $w "0 0" || void "the $w's container was not emptied: $(dc $w "contents $BOX" | cut -c1-160)"; done
	for w in host vm; do dc $w "console $BOX.additem $AMMO $AMMO_N" >/dev/null; dc $w "console $BOX.additem $AID $AID_N" >/dev/null; done; sleep 3
	for w in host vm; do box_is $w "$FULL" || void "the $w's container holds $(both_in $w $BOX), not $FULL"; done
	say "LOOT: $STEP: stocked by console in both games: $AMMO_N ammo, $AID_N aid"
}
recruit() {   # <who> <companion>
	local o; o=$(other_game "$1")
	dc "$1" "console $2.enable" >/dev/null; dc "$1" "console $2.moveto player" >/dev/null; sleep 4
	dc "$1" "console cqf Followers \"FollowersScript.SetCompanion\" $2 1 1 1" >/dev/null
	wait_for 20 ours "$1" "$2" || void "$2 is not the $1's companion: $(dc "$1" companions | cut -c1-200)"
	wait_for 40 mirrored "$o" "$2" || void "the $o's game does not mirror $2: $(dc "$o" "mirror $2" | cut -c1-160)"
	say "LOOT: $STEP: $2 is the $1's companion (console), mirrored in the other game"
}
# opened <who>: that player really opens the container; ROWS: how many rows with a name its side of the menu draws
opened() {
	ropen "$1" "$BOX" || void "the $1 could not open the container: $OPEN_WHY"
	sleep 1.5; ROWS=$(rrows "$1" ContainerMenu root.FilterHolder_mc.Menu_mc.ContainerList_mc | grep -cE '^[0-9A-Fa-f]{6} .*[^ ]')
	rkey "$1" "$VK_TAB" 100; wait_for 5 eval "! menu_open $1 ContainerMenu" || void "the $1's container menu did not close"
}
command_mode() {   # <who> <companion>: a real A on the companion, brought beside the player first (console), where the order is given from
	local i a
	commanded "$1" "$2" && return 0
	for i in 1 2 3; do
		dc "$1" "console $2.moveto player" >/dev/null; sleep 3; plug "$1"; awake "$1"
		for a in "aim 30" "aim 45" "aim 15" "aim" "aim 30 20" "aim 30 -20"; do   # above the middle of their 3D: a look down at that meets nothing
			dc "$1" "turnto $2 300 $a" >/dev/null; sleep 0.7
			aimed "$1" "$2" || continue
			dc "$1" "pad button a 100" >/dev/null; wait_for 4 commanded "$1" "$2" && return 0
			menu_open "$1" DialogueMenu && void "A on the companion opened a conversation, not command mode"
		done
	done
	void "the $1's A on $2 gave no command mode ($(dc "$1" "crosshair $2" | cut -c1-160))"
}
# in_sight <who> <companion>: the player out of the container's reach with the crosshair on it. Where they stand first, then on a
# circle of STAND units round it, the nearest bearing first.
in_sight() {
	local s a d spots; mapfile -t spots < <(echo here; awk -v b="$(box_xy "$1")" -v p="$(pos_of "$1")" -v r="$STAND" 'BEGIN {
		split(b, c, " "); split(p, q, " "); if (c[1] == "" || q[1] == "") exit; t = atan2(q[2] - c[2], q[1] - c[1])
		n = split("0 40 -40 80 -80 120 -120 180", o, " "); for (i = 1; i <= n; i++) { u = t + o[i] * 3.14159265 / 180; printf "%d %d\n", c[1] + r * cos(u), c[2] + r * sin(u) } }')
	for s in "${spots[@]}"; do
		# shellcheck disable=SC2086 # x y
		[ "$s" = here ] || rwalk "$1" $s 60
		d=$(far_off "$1"); is_int "$d" && [ "$d" -ge "$BEYOND" ] || continue
		commanded "$1" "$2" || void "command mode ended before the order, $d units from the container"
		plug "$1"; awake "$1"
		for a in aim "aim 15" "aim -15"; do dc "$1" "turnto $BOX 300 $a" >/dev/null; sleep 0.8; aimed "$1" "$BOX" && { OFF=$d; return 0; }; done
	done
	return 1
}
loots() {   # <who> <companion>: that player's companion is ordered to loot the container; the other player finds it empty
	local who=$1 comp=$2 other had0 own0 t0 t1 told ROWS OFF; other=$(other_game "$1")
	step_aside "$other" "$BOX" 500
	had0=$(both_in "$who" "$comp"); own0=$(both_in "$who" 00000014); t0=$(takes "$who")
	[[ $t0 =~ ^[0-9]+/[0-9]+$ ]] || void "net status has no companionTakes: is this the build with the fix?"
	local d; d=$(far_off "$who"); is_int "$d" && [ "$d" -ge "$BEYOND" ] && [ "$d" -le 700 ] || rwalk "$who" "$BOX" "$STAND"   # near enough to order from, before the companion comes
	command_mode "$who" "$comp"; say "LOOT: $STEP: the $who's A put $comp in command mode"
	in_sight "$who" "$comp" || void "the $who never had the crosshair on the container from out of reach: $(dc "$who" "crosshair $BOX" | cut -c1-160)"
	box_is "$who" "$FULL" && box_is "$other" "$FULL" || void "the container changed before the order: $(both_in "$who" $BOX), the other's $(both_in "$other" $BOX)"
	dc "$who" 'pad button a 100' >/dev/null; say "LOOT: $STEP: the $who's A on the container from $OFF units: the order"
	_looted() { TRACK="$TRACK $(dist_xy "$(ref_xy "$who" "$comp")" "$(box_xy "$who")")"; [ "$(grown "$had0" "$(both_in "$who" "$comp")")" = "$FULL" ]; }; TRACK=""
	wait_for 120 _looted || { say "LOOT: $STEP: $comp at the end: $(dc "$who" "refinfo $comp" | cut -c1-300); combat: $(dc "$who" "combat $comp" | cut -c1-200); $(dc "$who" companions | cut -c1-200)"
		void "way to the container, units off at each look:$TRACK; the companion took $(grown "$had0" "$(both_in "$who" "$comp")") of $FULL; the $who themself $(grown "$own0" "$(both_in "$who" 00000014)")"; }
	say "LOOT: $STEP: the way of $comp to the container, units off at each look:$TRACK"
	[ "$(both_in "$who" 00000014)" = "$own0" ] || void "the $who took something themself: $(grown "$own0" "$(both_in "$who" 00000014)")"
	box_is "$who" "0 0" || void "the $who's container still holds $(both_in "$who" $BOX)"
	commanded "$who" "$comp" && dc "$who" "console $comp.cf \"Actor.SetDoingFavor\" 0" >/dev/null
	wait_for 20 box_is "$other" "0 0"
	t1=$(takes "$who"); told=$((${t1%/*} - ${t0%/*}))
	say "LOOT: $STEP: the companion holds $FULL more; companionTakes $t0 -> $t1; the container has $(both_in "$who" $BOX) for the $who, $(both_in "$other" $BOX) for the $other"
	box_is "$other" "0 0" || bad "the $other's container still holds $(both_in "$other" $BOX)"
	[ "$told" = 2 ] || bad "2 stacks were taken, $told told"
	[ "${t1#*/}" = "${t0#*/}" ] || bad "takes were not noted: $t1"
	opened "$other"; [ "$ROWS" = 0 ] && box_is "$other" "0 0" || bad "the $other opened it and found $ROWS rows ($(both_in "$other" $BOX))"
	say "LOOT: $STEP: the $other opened it ($OPENED_BY): no rows"
}
dismiss() { ours "$1" "$2" && dc "$1" "console cqf Followers \"FollowersScript.DismissCompanion\" $2 0 1" >/dev/null; }

case $STEP in
setup)
	need_session
	recruit host "$HOSTS"; stock
	step_aside host "$BOX" 500; opened vm
	[ "$ROWS" -ge 2 ] || void "the friend opened the stocked container and $ROWS rows were read"
	say "LOOT: setup: the friend opened it ($OPENED_BY): $ROWS rows" ;;
host)
	ours host "$HOSTS" || void "$HOSTS is not the host's companion"
	stock; loots host "$HOSTS" ;;
npc)
	for w in host vm; do dc $w companions | grep -q "=$FRIENDS " && void "$FRIENDS is a companion already ($w)"; done
	stock; had=$(both_in host "$FRIENDS"); t0=$(takes host)
	[[ $t0 =~ ^[0-9]+/[0-9]+$ ]] || void "net status has no companionTakes"
	dc host "console $BOX.removeallitems $FRIENDS" >/dev/null; sleep 8
	got=$(grown "$had" "$(both_in host "$FRIENDS")"); t1=$(takes host)
	[ "$got" = "$FULL" ] && box_is host "0 0" || void "they took $got of $FULL"
	say "LOOT: npc: somebody who is nobody's companion holds $got more; companionTakes $t0 -> $t1; the friend's container has $(both_in vm $BOX)"
	[ "$t1" = "$t0" ] || bad "their takes were told"
	box_is vm "$FULL" || bad "the friend's container changed: $(both_in vm $BOX)" ;;
friend)
	recruit vm "$FRIENDS"; stock; loots vm "$FRIENDS" ;;
shut)
	ours vm "$FRIENDS" || recruit vm "$FRIENDS"
	stock; dc host "storage rule $BOX owner" >/dev/null; on_end dc host "storage rule $BOX everyone"
	_shut() { dc vm "storage rule $BOX" | grep -q ' access=shut'; }; wait_for 10 _shut || void "the container was not shut to the friend: $(dc vm "storage rule $BOX")"
	no() { dc vm 'net status' | grep -oE 'refused=[0-9]+[+][0-9]+ passed=' | grep -oE '[+][0-9]+' | tr -d +; }   # orders refused
	had=$(both_in vm "$FRIENDS"); n0=$(no); is_int "$n0" || void "net status has no guard: is this the build with it?"
	step_aside host "$BOX" 500; d=$(far_off vm); is_int "$d" && [ "$d" -ge "$BEYOND" ] && [ "$d" -le 700 ] || rwalk vm "$BOX" "$STAND"
	command_mode vm "$FRIENDS"; in_sight vm "$FRIENDS" || void "the friend never had the crosshair on the container from out of reach"
	dc vm 'pad button a 100' >/dev/null; _told() { [ "$(no)" != "$n0" ]; }
	wait_for 60 _told || void "the companion never got as far as the container (moved: $(grown "$had" "$(both_in vm "$FRIENDS")"))"
	sleep 20; n1=$(no); say "LOOT: shut: the companion holds $(grown "$had" "$(both_in vm "$FRIENDS")") more; orders refused $n0 -> $n1; the host's container has $(both_in host $BOX)"
	[ "$(both_in vm "$FRIENDS")" = "$had" ] && box_is host "$FULL" || bad "something was taken"
	[ "$n1" = $((n0 + 1)) ] || bad "the order was tried $((n1 - n0)) times" ;;
clean)
	dismiss host "$HOSTS"; dismiss vm "$FRIENDS"
	for w in host vm; do dc $w "console $BOX.removeallitems" >/dev/null; done
	say "LOOT: clean: companionTakes host $(takes host), friend $(takes vm)" ;;
*) echo "usage: companion-loot.sh setup|host|npc|friend|shut|clean"; exit 2 ;;
esac
exit 0
