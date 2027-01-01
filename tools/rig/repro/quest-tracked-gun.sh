#!/bin/bash
# quest-tracked-gun.sh: a gun that a quest only keeps an eye on is dropped beside the friend, who sees it and takes it with its mods.
#   The Tesla cannon of its Creation (ccBGSFO4046) fills alias 6 of its quest, an alias that doesn't make it a quest item: the game
#   lets the player drop it, and our drop kept it from the friend.
#   0. Both games have the plugin (argument `plugin` ends here). Set-up by console and dev command, said so: the gun is made at the
#      host's feet (placeatme), put in alias 6 (radiantstart, or aliasforce when the quest runs already) and picked up (activate).
#      `itemmods` must then say quest=watched: none would prove nothing, held is kept by the rule.
#   1. The host opens the Pip-Boy by the pad (B), finds the gun by its name and drops it (X), then closes it.
#   2. The looks:
#        gone    it left the host's pockets
#        shown   the friend's game lists the drop and a copy lies there, drawn
#        take    the friend walks there and takes it with a real key
#        same    what the friend holds has the host's mods and name
#        once    neither game lists the drop any more, and the host has none
# REPRO: YES when a look fails (each one said), NO when all pass, VOID when the scene couldn't be made. Nothing is saved.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
PLUGIN=${PLUGIN:-ccBGSFO4046}; QUEST=${QUEST:-846}; ALIAS=${ALIAS:-6}; GUNS=${GUNS:-F99 03E}; GUN_NAME=${GUN_NAME:-'.*(Tesla|Cannon).*'}
PIP=${PIP:-root.Menu_mc.CurrentPage.List_mc}
run_cap 900; REPRO_YES_EXIT=1   # a plan's `expect exit 0` fails on a YES
need_session
FAILED=""
bad() { FAILED="$FAILED $1"; say "look $1: FAIL: $2"; }
# the plugin's quest in that game: its id has the plugin's place in that load order (FExxx for a light one)
quest_of() { dc "$1" "forms 80 $PLUGIN" | tr ' ' '\n' | grep -iE "^FE[0-9A-F]{3}$QUEST:" | head -1 | cut -d: -f1; }
for w in host vm; do q=$(quest_of $w); [ -n "$q" ] || verdict VOID "$w's game doesn't have the plugin $PLUGIN (no quest $QUEST of it): put the Creation in both games first"; eval "Q_$w=$q"; say "$w has $PLUGIN: its quest is $q"; done
[ "${1:-}" = plugin ] && verdict NO "both games have the plugin $PLUGIN"
pad() { dc "$1" "pad $2" >/dev/null; sleep 1.2; }
# gun <who>: the gun's id in that game's load order
gun() { local q=Q_$1; echo "${!q:0:5}$GUN"; }
held() { dc "$1" "itemmods $(gun "$1")"; }
have() { dc "$1" "count 00000014 $(gun "$1")"; }
# like <itemmods line>: its mods in a set order, each without its plugin's place (the two load orders may differ), and its name
like() {
	local m n; m=$(grep -oE 'mods=[0-9A-F,]*' <<<"$1" | head -1 | cut -d= -f2 | tr ',' '\n' | grep . | sed -E 's/^FE[0-9A-F]{3}/light:/' | sort | paste -sd,)
	n=$(grep -oE "name='[^']*'" <<<"$1" | head -1); echo "mods=${m:-none} ${n:-name=none}"
}
loose() { dc "$1" "items 600" | grep -oE "FF[0-9A-F]{6} '[^']*'" | cut -d" " -f1; }   # the loose things near them made at runtime
drop_ids() { dc "$1" drops | tr ';' '\n' | sed -nE "s/^ ?drop ([0-9]+) base=$(gun "$1") .*/\1/p"; }
copy_of() { dc "$1" drops | tr ';' '\n' | sed -nE "s/^ ?drop $2 base=$(gun "$1") .* copy=([0-9A-F]{8})$/\1/p"; }
row_now() { rrows "$1" PipboyMenu "$PIP" | sed -n 's/^000000 //p' | head -1; }
pip_rows() { rrows "$1" PipboyMenu "$PIP" | cut -d' ' -f2- | paste -sd'|' -; }
close_pip() { local i; for i in 1 2 3; do menu_open "$1" PipboyMenu || return 0; pad "$1" "button b 120"; sleep 1.5; done; ! menu_open "$1" PipboyMenu; }
# to_gun <who>: the inventory tab, then each category in turn until a row with the gun's name is there and selected
to_gun() {
	local who=$1 tab n
	for tab in 1 2 3; do
		pip_rows "$who" | grep -qE "$GUN_NAME" && break
		for n in 1 2 3 4 5 6 7 8; do pip_rows "$who" | grep -qE "$GUN_NAME" && break 2; pad "$who" "button right 120"; done
		pad "$who" "trigger r 1 150"
	done
	for n in $(seq 1 40); do row_now "$who" | grep -qE "$GUN_NAME" && return 0; pad "$who" "button down 120"; done
	return 1
}
clean() { local w; for w in host vm; do dc $w "console player.removeitem $(gun $w) 99" >/dev/null; done; }
on_end eval 'clean; dc host "pad unplug"; dc vm "pad unplug"'

# ---- set-up: the gun in the quest's alias, then in the host's pockets
REF=""; WHY=""
for GUN in $GUNS; do
	GUN=$(printf '%03X' "0x$GUN"); clean; sleep 1
	before=$(loose host); dc host "console player.placeatme $(gun host) 1" >/dev/null; sleep 2
	REF=$(comm -13 <(sort <<<"$before") <(loose host | sort) | grep . | head -1); [ -n "$REF" ] && break; WHY="$WHY $(gun host)"
done
[ -n "$REF" ] || verdict VOID "no gun at the host's feet after placeatme (tried$WHY)"
R=$(dc host "radiantstart $Q_host - - $ALIAS=$REF"); say "set-up: the quest started with the gun in alias $ALIAS: $(cut -c1-200 <<<"$R")"
in_alias() { dc host "aliases $Q_host" | tr '|' '\n' | grep -E " $ALIAS [^ ]* flags=" | grep -q "here=$REF"; }
if ! in_alias; then R=$(dc host "aliasforce $Q_host $ALIAS $REF"); say "set-up: the gun put in alias $ALIAS: $R"; fi
wait_for 5 in_alias || verdict VOID "alias $ALIAS of $Q_host does not hold the gun $REF: $(dc host "aliases $Q_host" | tr '|' '\n' | grep -E " $ALIAS [^ ]* flags=" | cut -c1-200)"
dc host "activate $REF" >/dev/null
wait_for 6 eval '[ "$(have host)" = 1 ]' || verdict VOID "the host did not get the gun ($(have host) held)"
H=$(held host); say "set-up: the host holds: $H"
case $(grep -oE 'quest=[a-z]+' <<<"$H" | head -1) in
	quest=watched) ;;
	quest=held) verdict VOID "an open objective of the quest points at the gun now, so it is kept from a friend as it should be: another stage of the quest is needed";;
	*) verdict VOID "the gun in the host's pockets is in no quest's alias any more: its drop would prove nothing";;
esac
WANT=$(like "$H"); grep -q 'mods=none' <<<"$WANT" && verdict VOID "the gun was made without a mod: $H"

# ---- the drop and the looks
OLD=" $(drop_ids vm | paste -sd' ' -) "; rmark host gun; rmark vm gun
dc host focus >/dev/null; dc host "pad" >/dev/null; sleep 1
for n in 1 2 3; do pad host "button b 120"; wait_for 5 menu_open host PipboyMenu && break; done   # the first press may only switch the game over to the pad
sleep 1.5
if menu_open host PipboyMenu && to_gun host; then
	say "the row: '$(row_now host)'"; pad host "button x 120"
	if wait_for 5 eval '[ "$(have host)" = 0 ]'; then say "look gone: dropped by the pad's X"; else close_pip host; verdict VOID "X did not drop it ($(have host) held)"; fi
	close_pip host || verdict VOID "the host's Pip-Boy did not close"
else
	say "the Pip-Boy by the pad: $(menu_open host PipboyMenu && echo "open, no row of the gun: $(pip_rows host | cut -c1-300)" || echo "didn't open")"; close_pip host
	dc host "dropitem $(gun host)" >/dev/null; wait_for 5 eval '[ "$(have host)" = 0 ]' || verdict VOID "the dev drop did not drop it ($(have host) held)"
	say "look gone: dropped by the dev drop, which the mod takes as the Pip-Boy's"
fi
dc host "pad unplug" >/dev/null
ID=""; COPY=""; DRAWN=""
for n in $(seq 1 15); do
	for i in $(drop_ids vm); do [[ $OLD == *" $i "* ]] || ID=$i; done
	[ -n "$ID" ] && COPY=$(copy_of vm "$ID"); [ -n "$COPY" ] && [ "$(field "$(dc vm "refinfo $COPY")" 3d)" = true ] && { DRAWN=1; break; }; sleep 1
done
if [ -z "$DRAWN" ]; then
	bad shown "15 s after the drop: drop '${ID:-none}', copy '${COPY:-none}', not drawn"
	for w in host vm; do say "  $w: $(rsince $w gun | grep -E 'Drops' | tail -4 | cut -c1-260 | paste -sd'~' -)"; done
else
	say "look shown: drop $ID, copy $COPY"
	rwalk vm "$COPY" 90 || say "the friend's walk: $WALKED"
	for n in 1 2 3; do rpress_e vm "$COPY"; wait_for 4 eval '[ "$(have vm)" = 1 ]' && break; done
	if [ "$(have vm)" != 1 ]; then bad take "the friend did not get it in 3 presses (under the crosshair: '$ROLLOVER'; $PRESS_DIST u away)"
	else
		GOT=$(like "$(held vm)"); if [ "$GOT" = "$WANT" ]; then say "look same: $GOT"; else bad same "the friend holds $GOT, the host dropped $WANT"; fi
		sleep 2; for w in host vm; do drop_ids $w | grep -qx "$ID" && bad once "$w's game still lists drop $ID"; done
		[ "$(have host)" = 0 ] || bad once "the host holds $(have host) again"
	fi
fi
rkeep host quest-tracked-gun; rkeep vm quest-tracked-gun
[ -n "$FAILED" ] && verdict YES "looks that failed:$FAILED"
verdict NO "the gun of the quest's alias reached the friend as it was dropped, once"
