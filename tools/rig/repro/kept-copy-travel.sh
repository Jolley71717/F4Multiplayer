#!/bin/bash
# kept-copy-travel.sh [rounds]: the host's game crashed a few seconds after a fast travel's autosave in a session (GitHub #810,
# 0.29.0 and once 0.27.0): F4Multiplayer.dll's Puppets::Tick called IsDead on its copy of a friend's spawn, freed memory still in
# the forms' map; a later load crashed in the engine on such entries. The copies are kept in the world through the save with the
# engine's temporary flag (SaveGuard::KeepThroughSave), and the travel's loading screen unloads their cell before the flag comes
# off (the travel's autosave told no end: "with no end of the save told"): the engine's let-go of a reference with the flag leaves
# its map entry for good (ThroughSave.h).
# Only the Pip-Boy map's own fast travel does that here. Found on the rig (2026-12-04, 0.29.0): a console fast travel (cgf
# "Game.FastTravel") makes no autosave; one asked for by console (Game.RequestAutoSave) or a quicksave is written whole, its end
# told, before anything unloads; a load door's autosave comes after the old cell has detached, so the copies are taken out for it
# (SaveFlush), not kept.
# Each round: both players stand in the Corvega plant's yard (console moveto, said so: set-up); the VM's game places RAIDERS
# raiders round its player (dev spawnenemies, set-up, their health raised by console modav so the plant's own raiders don't kill
# them: made at runtime as an encounter's are, so the host's game places its copies); once the host has copies, the host opens the
# Pip-Boy (Tab, a real key), moves its cursor away with the pad's left stick (PAN: x y ms) and picks the marker there (the
# pad's A), then answers the game's "Fast travel to ...?" with A: its autosave, then the loading screen. After WAIT s (Puppets' idle
# refresh: 0.29.0 crashed 5 s after the save) a console save sweeps the forms' map (SaveGuard's "the forms' map holds ... freed
# memory" names an entry left dangling). The raiders are removed.
# REPRO: YES when the host's game dies, or its log says the forms' map holds freed memory, after a round whose travel kept a copy
# through its save; NO when every such round left nothing dangling (on a build with the fix its log says "was let go of by the
# engine meanwhile" for each copy so let go of); VOID when no round's travel kept a copy through its save.
# Saves made: kc810_<round> in the host's own saves (console save), the travel's autosave.
# Not yet driven on the rig (2026-12-04): F4 opens no Pip-Boy there (Tab does), and which tab and map the pad's LB/RB and stick
# reach is unknown without a look at the screen; also "Game.FastTravel" then "Game.RequestAutoSave" by console saves after the old
# cell detached (nothing kept). Until the map is driven, a player's own map travel with friends' spawns near is the repro.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
ROUNDS=${1:-3}; RAIDERS=${RAIDERS:-5}; RAIDER=${RAIDER:-001AE38D}; RADIUS=${RADIUS:-600}; WAIT=${WAIT:-15}
YARD=${YARD:-000250FE}                       # the Corvega plant's yard
PANS=${PANS:-"0 1 1500;1 0 1500;0 -1 1500;-1 0 1500"}   # left-stick pushes tried in turn to move the map's cursor off the yard
run_cap 2400
need_session
say "kept-copy-travel: $ROUNDS round(s): the VM's game places $RAIDERS raiders in the Corvega yard (dev spawnenemies $RAIDER, console modav health: set-up); the host fast travels away by the Pip-Boy's map (real keys and pad)"
host_alive() { tasklist //FI "IMAGENAME eq Fallout4.exe" 2>/dev/null | grep -qi fallout4; }
counter() { field "$(dc host 'net status')" "$1"; }
copies_here() { dc host enemies | tr ';' '\n' | grep -c 'made=true'; }
# map_travel: the host's map opened, its cursor pushed off by one PANS entry after another until the game asks to travel, then
# answered; 0 once the loading screen came
map_travel() {
	local pan x y ms
	IFS=';' read -ra pans <<<"$PANS"
	for pan in "${pans[@]}"; do
		read -r x y ms <<<"$pan"
		rkey host 0x09 80
		wait_for 6 menu_open host PipboyMenu || { say "  map: no PipboyMenu after Tab ($(menus host))"; dc host "pad unplug" >/dev/null; return 1; }
		sleep 2.5
		dc host "pad stick l $x $y $ms" >/dev/null; sleep "$(awk -v m="$ms" 'BEGIN{print m/1000 + 0.6}')"
		dc host "pad button a" >/dev/null
		if wait_for 4 menu_open host MessageBoxMenu; then
			say "  map: the game asks to travel (cursor pushed $x,$y for $ms ms)"
			dc host "pad button a" >/dev/null
			wait_for 10 menu_open host LoadingMenu && { dc host "pad unplug" >/dev/null; return 0; }
			say "  map: no loading screen after the answer ($(menus host))"
		else
			say "  map: no question after the cursor was pushed $x,$y ($(menus host))"
		fi
		menu_open host MessageBoxMenu && { dc host "pad button b" >/dev/null; sleep 1; }
		menu_open host PipboyMenu && { rkey host 0x09 60; sleep 2.5; }
	done
	dc host "pad unplug" >/dev/null
	return 1
}
KEPT=0; BROKEN=0; LETGO=0; TRAVELS=0
say "host before: brokenForms=$(counter brokenForms) letGoWhileKept=$(counter letGoWhileKept)"
for round in $(seq 1 "$ROUNDS"); do
	say "round $round: both players to the Corvega yard $YARD (console moveto, set-up)"
	for w in host vm; do dc "$w" "console player.moveto $YARD" >/dev/null; done
	sleep 10
	ids=$(dc vm "spawnenemies $RAIDER $RAIDERS $RADIUS" | grep -oE 'ids=[^ ]*' | cut -d= -f2 | tr ',' ' ')
	[ -n "$ids" ] || { say "round $round: the VM's game placed no raider"; continue; }
	for r in $ids; do dc vm "console $r.modav health 50000" >/dev/null; done
	say "round $round: the VM placed $(wc -w <<<"$ids") raider(s): $ids (health raised by console)"
	_copies() { [ "$(copies_here)" -ge 1 ]; }
	wait_for 30 _copies || { say "round $round: the host has no copy of them in 30 s"; for r in $ids; do dc vm "remove $r" >/dev/null; done; continue; }
	sleep 3
	say "round $round: the host has $(copies_here) copy(ies) here; it travels by the map"
	rmark host tr$round
	map_travel || { say "round $round: the map's travel could not be driven"; for r in $ids; do dc vm "remove $r" >/dev/null; done; continue; }
	TRAVELS=$((TRAVELS + 1))
	for s in $(seq 1 $((WAIT + 20))); do host_alive || break; dc host status | grep -q 'ingame=true' && [ "$s" -ge "$WAIT" ] && break; sleep 1; done
	t=$(rsince host tr$round 2>/dev/null)
	if ! host_alive; then
		KEPT=$((KEPT + 1)); say "round $round: the host's game DIED, $s s after the travel began"
		grep -E 'SaveGuard|gone from under us|Save: a save' <<<"$t" | cut -c1-220 | tail -10 | while read -r l; do say "  host: $l"; done
		rkeep host kept-copy-travel; rkeep vm kept-copy-travel
		verdict YES "round $round: the host's game died after the map travel's autosave"
	fi
	k=$(grep -cE 'SaveGuard: .*stays in the world through the save, kept out of it' <<<"$t")
	g=$(grep -cE 'is gone from under us' <<<"$t")
	lg=$(grep -cE 'kept through the save, was let go of by the engine meanwhile' <<<"$t")
	ne=$(grep -cE 'with no end of the save told' <<<"$t")
	say "round $round: through the travel, $k reference(s) kept through its save, $ne flag-off(s) with no end of the save told, $g gone from under us, $lg let go of while kept (the fix's line)"
	grep -E 'SaveGuard: .*(no end of the save told|let go of by the engine|freed memory)|gone from under us|Save: a save' <<<"$t" | cut -c1-220 | head -8 | while read -r l; do say "  host: $l"; done
	[ "$k" -ge 1 ] && KEPT=$((KEPT + 1))
	LETGO=$((LETGO + lg))
	rmark host sv$round
	dc host "console save kc810_$round" >/dev/null
	sleep 6
	host_alive || { rkeep host kept-copy-travel; rkeep vm kept-copy-travel; verdict YES "round $round: the host's game died at the save after the travel (its sweep of the forms' map)"; }
	bk=$(rsince host sv$round | grep -cE "SaveGuard: the forms' map holds [0-9A-F]{8} at [0-9A-F]+, freed memory")
	[ "$bk" -gt 0 ] && { BROKEN=$((BROKEN + bk)); rsince host sv$round | grep -E "freed memory" | cut -c1-260 | head -4 | while read -r l; do say "  host: $l"; done; }
	for r in $ids; do dc vm "remove $r" >/dev/null; done
	say "round $round: dangling entries the next save's sweep found: $bk"
	[ "$BROKEN" -gt 0 ] && break
done
rkeep host kept-copy-travel; rkeep vm kept-copy-travel
say "host after: brokenForms=$(counter brokenForms) letGoWhileKept=$(counter letGoWhileKept); map travels: $TRAVELS, rounds whose travel kept copies through its save: $KEPT, let go of while kept: $LETGO"
[ "$BROKEN" -gt 0 ] && verdict YES "the forms' map held $BROKEN freed entr(ies) after a map travel's autosave (the sweep's 'freed memory' lines)"
[ "$KEPT" -gt 0 ] || verdict VOID "no round's travel kept a copy through its save ($TRAVELS map travel(s))"
verdict NO "$KEPT round(s) kept copies through the travel's save; no entry was left dangling ($LETGO let go of while kept)"
