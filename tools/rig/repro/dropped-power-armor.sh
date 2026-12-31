#!/bin/bash
# dropped-power-armor.sh: a power armor piece dropped from the Pip-Boy reaches a friend as it was: its mods, its paint and its damage.
#   For each GIVER (host, vm) and each KIND:
#     plain    a T-45 helmet as the game makes it
#     modded   with a lining, a headlamp, a sensor and the Minutemen's paint
#     damaged  the modded one at a condition below 100 %
#   0. Set-up by console, said so: the helmet is made at the giver's feet (placeatme), given its mods (attachmod) and its condition
#      (SetItemHealthPercent), and picked up (activate). Both stand near each other.
#   1. The giver opens the Pip-Boy by the pad (B), finds the helmet in the apparel list by its name and drops it (X: Drop), then closes it.
#   2. The looks:
#        gone    it left the giver's pockets
#        shown   the taker's game lists the drop and a copy lies there, drawn
#        take    the taker walks there and takes it with a real key
#        same    what the taker holds has the giver's mods, paint, condition and name
#        once    neither game lists the drop any more, and the giver has none
# REPRO: YES when a look fails (each one said), NO when all pass, VOID when the scene couldn't be made. Nothing is saved.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
HELM=${HELM:-00154ABF}; HELM_NAME=${HELM_NAME:-'.*(T-45|Helm).*'}; GIVERS=${1:-${GIVERS:-host vm}}; KINDS=${2:-${KINDS:-plain modded damaged}}   # or as its two arguments
MODS=${MODS:-00182D1D 001A5D1E 001CFEAF 0023AB90}   # PA_T45: Helmet_Lining_F, Helmet_Headlamp_Blue, Helmet_Misc_Sensor, Material_Minuteman
PIP=${PIP:-root.Menu_mc.CurrentPage.List_mc}
run_cap 1500; REPRO_YES_EXIT=1   # a plan's `expect exit 0` fails on a YES
need_session
FAILED=""
bad() { FAILED="$FAILED $1($FROM,$KIND)"; say "look $1: FAIL: $2"; }
pad() { dc "$1" "pad $2" >/dev/null; sleep 1.2; }
held() { dc "$1" "itemmods $HELM"; }
have() { dc "$1" "count 00000014 $HELM"; }
# like <itemmods line>: its mods in a set order, its condition (1.00 when none is written) and its name, to compare two games' stacks
like() {
	local m h n; m=$(grep -oE 'mods=[0-9A-F,]*' <<<"$1" | head -1 | cut -d= -f2 | tr ',' '\n' | grep . | sort | paste -sd,); h=$(grep -oE 'health=[0-9.]+' <<<"$1" | head -1 | cut -d= -f2)
	n=$(grep -oE "name='[^']*'" <<<"$1" | head -1); echo "mods=${m:-none} health=${h:-1.00} ${n:-name=none}"
}
loose() { dc "$1" "items 600" | grep -oE "FF[0-9A-F]{6} '[^']*'" | cut -d" " -f1; }   # the loose things near them made at runtime
drop_ids() { dc "$1" drops | tr ';' '\n' | sed -nE "s/^ ?drop ([0-9]+) base=$HELM .*/\1/p"; }
copy_of() { dc "$1" drops | tr ';' '\n' | sed -nE "s/^ ?drop $2 base=$HELM .* copy=([0-9A-F]{8})$/\1/p"; }
row_now() { rrows "$1" PipboyMenu "$PIP" | sed -n 's/^000000 //p' | head -1; }
pip_rows() { rrows "$1" PipboyMenu "$PIP" | cut -d' ' -f2- | paste -sd'|' -; }
close_pip() { local i; for i in 1 2 3; do menu_open "$1" PipboyMenu || return 0; pad "$1" "button b 120"; sleep 1.5; done; ! menu_open "$1" PipboyMenu; }
# to_helmet <who>: the inventory tab, then each category in turn until a row with the helmet's name is there and selected
to_helmet() {
	local who=$1 tab n
	for tab in 1 2 3; do
		pip_rows "$who" | grep -qE "$HELM_NAME" && break
		for n in 1 2 3 4 5 6 7 8; do pip_rows "$who" | grep -qE "$HELM_NAME" && break 2; pad "$who" "button right 120"; done
		pad "$who" "trigger r 1 150"
	done
	for n in $(seq 1 40); do row_now "$who" | grep -qE "$HELM_NAME" && return 0; pad "$who" "button down 120"; done
	return 1
}
make_piece() {   # set-up: the piece at the giver's feet as KIND, then in their pockets
	local before ref m
	dc "$FROM" "console player.removeitem $HELM 99" >/dev/null; dc "$TO" "console player.removeitem $HELM 99" >/dev/null; sleep 1
	before=$(loose "$FROM"); dc "$FROM" "console player.placeatme $HELM 1" >/dev/null; sleep 2
	ref=$(comm -13 <(sort <<<"$before") <(loose "$FROM" | sort) | grep . | head -1); [ -n "$ref" ] || verdict VOID "no helmet at $FROM's feet after placeatme"
	if [ "$KIND" != plain ]; then for m in $MODS; do dc "$FROM" "console $ref.attachmod $m" >/dev/null; sleep 0.5; done; fi
	[ "$KIND" = damaged ] && { dc "$FROM" "console $ref.cf \"ObjectReference.SetItemHealthPercent\" 0.4" >/dev/null; sleep 0.5; }
	dc "$FROM" "activate $ref" >/dev/null
	wait_for 6 eval "[ \"\$(have $FROM)\" = 1 ]" || verdict VOID "$FROM did not get the helmet ($(have "$FROM") held)"
	WANT=$(like "$(held "$FROM")"); say "set-up: $FROM holds one: $WANT"
	if [ "$KIND" != plain ]; then for m in $MODS; do grep -q "$m" <<<"$WANT" || verdict VOID "attachmod $m did not stay on the helmet: $WANT"; done; fi
	[ "$KIND" != damaged ] || grep -qE 'health=0\.' <<<"$WANT" || verdict VOID "the helmet's condition was not set: $WANT"   # the game rolls a condition of its own for a dropped-in helmet: any below 1 will do
}
on_end eval 'dc host "pad unplug"; dc vm "pad unplug"'

for FROM in $GIVERS; do TO=$(other_game "$FROM"); for KIND in $KINDS; do
	say "---- $FROM drops a $KIND helmet, $TO takes it"
	make_piece; OLD=" $(drop_ids "$TO" | paste -sd' ' -) "; rmark host "$FROM-$KIND"; rmark vm "$FROM-$KIND"
	pad "$FROM" "button b 120"; wait_for 6 menu_open "$FROM" PipboyMenu || verdict VOID "$FROM's Pip-Boy did not open by the pad's B"
	sleep 1.5; to_helmet "$FROM" || { R=$(pip_rows "$FROM" | cut -c1-300); close_pip "$FROM"; verdict VOID "no row of the helmet in $FROM's Pip-Boy (it draws '$R')"; }
	say "the row: '$(row_now "$FROM")'"; pad "$FROM" "button x 120"
	if wait_for 5 eval "[ \"\$(have $FROM)\" = 0 ]"; then say "look gone: dropped by the pad's X"; else close_pip "$FROM"; verdict VOID "X did not drop it ($(have "$FROM") held)"; fi
	close_pip "$FROM" || verdict VOID "$FROM's Pip-Boy did not close"; dc "$FROM" "pad unplug" >/dev/null
	ID=""; COPY=""; DRAWN=""; for n in $(seq 1 15); do
		for i in $(drop_ids "$TO"); do [[ $OLD == *" $i "* ]] || ID=$i; done
		[ -n "$ID" ] && COPY=$(copy_of "$TO" "$ID"); [ -n "$COPY" ] && [ "$(field "$(dc "$TO" "refinfo $COPY")" 3d)" = true ] && { DRAWN=1; break; }; sleep 1
	done
	if [ -z "$COPY" ]; then bad shown "15 s after the drop $TO's game has no copy (drop '${ID:-none}'): $(dc "$TO" drops | cut -c1-300)"
		for w in host vm; do say "  $w: $(rsince $w "$FROM-$KIND" | grep -E 'Drops' | tail -4 | cut -c1-260 | paste -sd'~' -)"; done; continue; fi
	[ -n "$DRAWN" ] || { bad shown "15 s after the drop $TO has the copy $COPY but it is not drawn: $(dc "$TO" "refinfo $COPY" | cut -c1-300)"; continue; }
	say "look shown: drop $ID, copy $COPY"
	rwalk "$TO" "$COPY" 90 || say "$TO's walk: $WALKED"
	for n in 1 2 3; do rpress_e "$TO" "$COPY"; wait_for 4 eval "[ \"\$(have $TO)\" = 1 ]" && break; done
	if [ "$(have "$TO")" != 1 ]; then bad take "$TO did not get it in 3 presses (under the crosshair: '$ROLLOVER'; $PRESS_DIST u away)"; continue; fi
	GOT=$(like "$(held "$TO")")
	if [ "$GOT" = "$WANT" ]; then say "look same: $GOT"; else bad same "$TO holds $GOT, $FROM dropped $WANT"; fi
	sleep 2; for w in host vm; do drop_ids $w | grep -qx "$ID" && bad once "$w's game still lists drop $ID"; done
	[ "$(have "$FROM")" = 0 ] || bad once "$FROM holds $(have "$FROM") again"
done; done
for w in host vm; do dc $w "console player.removeitem $HELM 99" >/dev/null; done
rkeep host dropped-power-armor; rkeep vm dropped-power-armor
[ -n "$FAILED" ] && verdict YES "looks that failed:$FAILED"
verdict NO "each helmet reached the other player as it was dropped: $KINDS, from: $GIVERS"
