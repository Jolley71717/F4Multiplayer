#!/bin/bash
# story-choice.sh <part> <who>: two players choose against each other in the same second; the first to ask the server must have it
# for both (docs/DESIGN.md "Story choices that shut each other out"; common/StoryChoices.h).
#
# Parts:
#   cabot <who>    The Secret of Cabot House: <who> presses the last of the four generator buttons (kill Lorenzo, 1210) as the other
#                  presses the button of the cell's door (let him out, 1260).
#   fusion <who>   Mass Fusion: <who> says yes in the Institute's relay box (InstMassFusion 30) as the other says yes in the Brotherhood's
#                  boarding box at the vertibird (BoS303 30 comes as it leaves).
#
# Set-up by console, said so: god mode, the quests started and put at the stage before the choice in both games, the players placed.
# Real: every button, the walk into the relay's trigger, E on the vertibird, both answers.
# The host never saves. Each part uses its quest up: one run of a part for a game's start.
#
# Exit 0 when one side stands in both games and the other in neither (REPRO: NO), 1 when not (REPRO: YES, each miss named), 2 when the
# scene was not reached (VOID), which includes a game that never asked: the other's choice had reached it first, so nothing was tested.
cd "$(dirname "$0")" || exit 2
REPRO_NAME=story-choice
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/story-choice-$1}}
. ./lib.sh
REPRO_YES_EXIT=1
run_cap 1200
PART=$1; A=$2
case $A in host | vm) ;; *) verdict VOID "usage: story-choice.sh cabot|fusion host|vm" ;; esac
B=$(other_game "$A")
MS09=00022A00; BUTTONS="00077ED3 00077ED4 00077ED5"; LAST=00077ED6; CELL_BUTTON=00078A12; COUNT=000F4986
INST=0015BD39; BOS=000FDC8C; TRIGGER=001886D3; TRIGGER_X=-3260; TRIGGER_Y=-7; TRIGGER_Z=4452; VERTIBIRD_ALIAS=18
AIRSHIP=001851A0; DECK=00156916   # BoSEnable, whose stage 15 puts the Prydwen in the sky, and the game's own marker beside the vertibird

BAD=""
bad() { BAD="$BAD [$1]"; say "FAIL: $1"; }
stages() { dc "$1" "stages $2"; }
is_done() { stages "$1" "$2" | grep -qE "done\([0-9]+\)=([0-9]+,)*$3(,| |$)"; }
yes_no() { if is_done "$@"; then echo yes; else echo no; fi; }
# had <who> <quest> <stage>: that game has the stage, or what the mod runs in its place: one that moves the player is offered to a player
# elsewhere, and not taken up (90 s) only the kick-out it stands for is run
had() { is_done "$@" || rlog "$1" | grep -qE "not setting $2 '.*' stage $3: it moves the player.*the kick-out it stands for is run here"; }
took() { if had "$@"; then echo yes; else echo no; fi; }
both_done() { had host "$1" "$2" && had vm "$1" "$2"; }
god_off() { dc host 'god off' >/dev/null; dc vm 'god off' >/dev/null; }

need_session
on_end god_off
dc host 'god on' >/dev/null; dc vm 'god on' >/dev/null
rmark host choice; rmark vm choice

# stand_at <who> <ref>: placed beside it by console, on the first of four sides from which the crosshair takes it
stand_at() {
	local o
	for o in "70 0" "0 70" "-70 0" "0 -70"; do
		dc "$1" "console player.moveto $2 $o 0" >/dev/null; sleep 3; wait_ingame "$1" 60
		dc "$1" "turnto $2 300 aim" >/dev/null; sleep 1
		dc "$1" "crosshair $2" | grep -q 'ok crosshair=' && { say "set-up: the $1 stands at $2 ($o)"; return 0; }
	done
	return 1
}
# to_stage <quest> <stage>: in both games by console, running first
to_stage() {
	local g
	for g in host vm; do
		dc "$g" "queststart $1" >/dev/null; sleep 1
		dc "$g" "console setstage $1 $2" >/dev/null
	done
	say "set-up: $1 at stage $2 in both games (console)"
	wait_for 20 both_done "$1" "$2" || verdict VOID "$1 stage $2 is not done in both games: host '$(stages host "$1" | cut -c1-120)', vm '$(stages vm "$1" | cut -c1-120)'"
}
# both_press <vk>: the same key in both games in the same second
both_press() { local h v; rkey host "$1" 100 & h=$!; rkey vm "$1" 100 & v=$!; wait $h $v; }  # these two: a bare wait waits for the time cap too
# on_button <who> <its text>: that button of the open box highlighted. The stick that walked the player into the trigger also moves the
# box's highlight
on_button() {
	local k r
	for k in 1 2 3 4; do
		r=$(rrows "$1" MessageBoxMenu root.Menu_mc.List_mc | grep -i '^000000 ' | cut -d' ' -f2- | head -1)
		[ "${r,,}" = "${2,,}" ] && { say "the $1's box: '$r' is highlighted"; return 0; }
		rkey "$1" "$VK_UP" 80; sleep 0.6
	done
	# its rows can't be read at all: the highlight was sent up four times, and what the answer sets off says the rest
	rrows "$1" MessageBoxMenu root.Menu_mc.List_mc | grep -q . || { say "the $1's box: its rows can't be read, the highlight sent up"; dc "$1" "gfx MessageBoxMenu root.Menu_mc.List_mc 5" >/dev/null; rlog "$1" 40 | grep 'gfx: root.Menu_mc.List' | cut -c1-200 >> "$REPRO_OUT/rows.txt"; return 0; }
	verdict VOID "the $1's box: '$2' can't be highlighted (now '$r'; $(rrows "$1" MessageBoxMenu root.Menu_mc.List_mc | tr '\n' ';'))"
}
# away <who> <quest> <console words>: that player, refused and among the people the quest's stage 30 makes enemies, has it waiting; then out
away() {
	sleep 5; say "the $1, still there: $(dc "$1" "stages $2" | cut -c1-200)"
	[ "$(yes_no "$1" "$2" 30)" = no ] || bad "the $1 was made an enemy with those people around"
	dc "$1" "console $3" >/dev/null; sleep 12; wait_ingame "$1" 90; say "the $1 is away from there"
}
# told_who_chose: the line the refused player gets, read while it is up (a few seconds)
told_who_chose() {
	local i o t
	for i in 1 2 3 4 5 6; do
		for o in "$A" "$B"; do t=$(rhud "$o"); case "$t" in *"chose first"*) say "the $o's HUD: $t"; return 0 ;; esac; done
		sleep 0.5
	done
	say "note: no line 'chose first' was read on either HUD"
}
# asked: what each game's log says of the choice. Both must have asked
asked() {
	local g q
	say "what the HUD says: host '$(rhud host)', friend '$(rhud vm)'"
	for g in host vm; do
		rsince "$g" choice | grep 'ChoiceAsk: ' > "$REPRO_OUT/ask-$g.txt"
		while read -r l; do say "  $g: $(cut -c1-220 <<<"$l")"; done < "$REPRO_OUT/ask-$g.txt"
		grep -q 'asks (#' "$REPRO_OUT/ask-$g.txt" || {
			for q in $MS09 $INST $BOS; do say "  $g: $q $(stages "$g" "$q" | cut -c1-200)"; done
			verdict VOID "the $g's game never asked ($(press_facts "$g"))"
		}
	done
	grep -q 'no answer in' "$REPRO_OUT"/ask-*.txt && bad "a game had no answer from the server and went ahead"
	return 0
}
# one_side <first side: quest stage> <second side: quest stage> <seconds>: one of the two in both games within that time, the other in neither
one_side() {
	local q1=$1 s1=$2 q2=$3 s2=$4 i h1 v1 h2 v2
	for i in $(seq 1 $(($5 / 5))); do
		sleep 5; { both_done "$q1" "$s1" || both_done "$q2" "$s2"; } && break
	done
	sleep 15   # what the stage sets off, and a late one of the other side
	h1=$(took host "$q1" "$s1"); v1=$(took vm "$q1" "$s1"); h2=$(took host "$q2" "$s2"); v2=$(took vm "$q2" "$s2")
	say "$q1 $s1: host $h1, friend $v1; $q2 $s2: host $h2, friend $v2"
	case "$h1$v1$h2$v2" in
		yesyesnono) WON="$q1 $s1" ;;
		nonoyesyes) WON="$q2 $s2" ;;
		*) WON=none; bad "not one side in both games and the other in neither" ;;
	esac
}

cabot() {
	local b n
	to_stage $MS09 1000
	# the first three buttons, real. The count goes up with each
	for b in $BUTTONS; do
		n=$(dc "$A" "global $COUNT" | awk '{ print int($2) }')
		stand_at "$A" "$b" || verdict VOID "the $A can't reach the button $b"
		counted() { [ "$(dc "$A" "global $COUNT" | awk '{ print int($2) }')" -gt "$n" ]; }
		# a key in the first seconds after the move can be lost: pressed again only while nothing was counted
		for _ in 1 2 3; do rpress_e "$A" "$b"; wait_for 4 counted && break; done
		counted || verdict VOID "the $A's E on $b was not counted ($(press_facts "$A"))"
	done
	stand_at "$A" $LAST || verdict VOID "the $A can't reach the last button"
	stand_at "$B" $CELL_BUTTON || verdict VOID "the $B can't reach the cell door's button"
	to_stage $MS09 1200   # last: it begins the hour of game time after which he frees himself
	{ is_done host $MS09 1210 || is_done host $MS09 1250 || is_done vm $MS09 1210 || is_done vm $MS09 1250; } && verdict VOID "the choice was made before the players did"
	say "both press: the $A the last generator, the $B the cell door"
	both_press "$VK_E"; sleep 3
	asked
	one_side $MS09 1210 $MS09 1250 30
}

fusion() {
	local o bird x y
	to_stage $AIRSHIP 15   # without the Prydwen there is no deck under the vertibird
	to_stage $INST 20; to_stage $BOS 20
	bird=$(dc "$B" "aliases $BOS" | tr '|' '\n' | grep -E "^ Ref $VERTIBIRD_ALIAS " | grep -oE 'here=[0-9A-F]{8}' | cut -d= -f2)
	[ -n "$bird" ] && [ "$bird" != 00000000 ] || verdict VOID "the $B's BoS303 holds no vertibird"
	# the vertibird's box
	dc "$B" "console player.moveto $DECK" >/dev/null; sleep 12; wait_ingame "$B" 90
	say "the $B on the deck: $(dc "$B" status | cut -c1-200); the vertibird: $(dc "$B" "refinfo $bird" | cut -c1-200)"
	near_bird() { local d; d=$(field "$(dc "$B" "turnto $bird 300 aim")" dist); d=${d%.*}; is_int "$d" && [ "$d" -lt 1500 ]; }
	wait_for 90 near_bird || verdict VOID "the vertibird $bird is not at the deck: $(dc "$B" "refinfo $bird" | cut -c1-200)"
	for o in 1 2 3; do
		rpress_e "$B" "$bird"; wait_for 5 menu_open "$B" MessageBoxMenu && break
		rwalk "$B" "$bird" 200 || say "the $B's walk: $WALKED"
	done
	menu_open "$B" MessageBoxMenu || verdict VOID "no box at the vertibird $bird (crosshair '$ROLLOVER', distance $PRESS_DIST; $(press_facts "$B"))"
	rsince "$B" choice | grep -q 'boarding box is shown' || bad "the boarding box was shown and not held for the server"
	say "the $B's box: $(rmsgbox "$B" | cut -c1-160)"
	# the relay's box: into the trigger on foot, from the first side with room to stand
	dc "$A" 'console coc InstituteConcourse' >/dev/null; sleep 12; wait_ingame "$A" 90
	for o in "450 0" "-450 0" "0 450" "0 -450"; do
		read -r x y <<<"$o"
		dc "$A" "console player.setpos x $((TRIGGER_X + x))" >/dev/null; dc "$A" "console player.setpos y $((TRIGGER_Y + y))" >/dev/null
		dc "$A" "console player.setpos z $TRIGGER_Z" >/dev/null; sleep 3
		rwalk "$A" $TRIGGER_X $TRIGGER_Y 60 || say "the $A's walk: $WALKED"
		wait_for 4 menu_open "$A" MessageBoxMenu && break
	done
	menu_open "$A" MessageBoxMenu || verdict VOID "no box in the relay's trigger $TRIGGER ($WALKED)"
	say "the $A's box: $(rmsgbox "$A" | cut -c1-160)"
	menu_open "$B" MessageBoxMenu || verdict VOID "the $B's box is gone before the answers"
	on_button "$A" 'Use the Relay'; on_button "$B" 'Board the Vertibird'
	say "both answer the first button: the $A 'Use the Relay', the $B boards"
	both_press "$VK_ENTER"
	told_who_chose
	# a key that went nowhere leaves the box up (the host's window not in front, and its pad only just plugged in): pressed again
	for _ in 1 2 3; do
		sleep 1.5; menu_open "$A" MessageBoxMenu || menu_open "$B" MessageBoxMenu || break
		for o in "$A" "$B"; do menu_open "$o" MessageBoxMenu && { say "the $o's box is still up: pressed again ($KEY_SAID)"; rkey "$o" "$VK_ENTER" 100; }; done
	done
	sleep 3
	asked
	# either side makes an enemy of the other's people, and the mod holds such a stage back while they stand near the player: the one who
	# was refused is among them, so the stage must wait there, and comes once they are out
	if [ "$(yes_no "$B" $BOS 30)" = yes ]; then away "$A" $BOS "player.moveto $DECK"; else away "$B" $INST "coc SanctuaryExt"; fi
	one_side $INST 30 $BOS 30 240   # the vertibird takes its time to leave
	# a refused boarding leaves the player on the deck, and the box can be used again
	if [ "$WON" = "$INST 30" ]; then say "the $B, refused at the box: $(dc "$B" status | cut -c1-200)"; fi
}

case $PART in
	cabot | fusion) $PART ;;
	*) verdict VOID "usage: story-choice.sh cabot|fusion host|vm" ;;
esac
[ -z "$BAD" ] || verdict YES "$PART $A:$BAD"
verdict NO "$PART $A: $WON stands in both games, the other side in neither"
