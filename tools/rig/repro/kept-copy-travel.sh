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
# The map travel's autosave runs on the engine's save and load thread, not the main one (#810's logs and the rig): its end is told
# there and the flag's removal is posted to the main thread, whose next frame comes only after the loading screen.
# Each round: both players stand at Sanctuary (console coc SanctuaryExt, said so: set-up) and the VM's player is put OFFSET away
# (console setpos, set-up: hostile copies near the traveller stop the travel, "enemies nearby"); the VM's game places RAIDERS raiders
# round its player (dev spawnenemies, set-up, their health raised by console modav); once the host has copies, the host travels by
# the Pip-Boy's map (map_travel, below: the pad only, learned once from the VM's screen) to Red Rocket Truck Stop: its autosave,
# then the loading screen. After WAIT s (Puppets' idle refresh: 0.29.0 crashed 5 s after the save) a quick save (a real F5) sweeps the forms'
# map (SaveGuard's "the forms' map holds ... freed memory" names an entry left dangling). The raiders are removed.
# REPRO: YES when the host's game dies, or its log says the forms' map holds freed memory, after a round whose travel kept a copy
# through its save; NO when every such round left nothing dangling (on a build with the fix its log says "was let go of by the
# engine meanwhile" for each copy so let go of); VOID when no round's travel kept a copy through its save.
# Saves made: the host's quick save each round (a real F5; not a console save, lib.sh rquicksave), the travel's autosave.
# Known limit (2026-12-04, 0.29.1 and the fix): Red Rocket is close to Sanctuary; on the rig its travel kept 6 copies through the
# save with the flag on for the whole loading screen (7-12 s, as in #810), but their cell stayed loaded, so nothing was freed. A farther marker
# must be one the save has discovered (console tmm 1 shows markers but they could not be travelled to here).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
ROUNDS=${1:-3}; RAIDERS=${RAIDERS:-5}; RAIDER=${RAIDER:-001AE38D}; RADIUS=${RADIUS:-600}; WAIT=${WAIT:-15}

OFFSET=${OFFSET:-"-83900 91500 8600"}   # where the VM's player is put (x y z), ~4000 units north-west of SanctuaryExt
PAN=${PAN:-"0.6 -0.2 400"}   # the left stick push that puts the map's cursor on Red Rocket from SanctuaryExt
run_cap 2400
need_session
say "kept-copy-travel: $ROUNDS round(s): the VM's game places $RAIDERS raiders at Sanctuary (dev spawnenemies $RAIDER, console modav health: set-up); the host fast travels away to Red Rocket by the Pip-Boy's map (the pad)"
host_alive() { tasklist //FI "IMAGENAME eq Fallout4.exe" 2>/dev/null | grep -qi fallout4; }
counter() { field "$(dc host 'net status')" "$1"; }
copies_here() { dc host enemies 8000 | tr ';' '\n' | grep -c 'made=true'; }
# map_travel: the host's Pip-Boy opened with the pad's B, its MAP tab reached with the triggers (LT to the first tab, RT three
# times: STAT INV DATA MAP), the map's cursor (the middle of the map, which opens on the player) pushed onto Red Rocket Truck Stop
# with the left stick (PAN), A (FAST TRAVEL), then A again on the question's Yes (the question is part of the Pip-Boy, not a
# MessageBoxMenu). Learned once from the VM's screen (2026-12-04), from the spot console coc SanctuaryExt puts a player.
# 0 once the loading screen came or the host is in another cell.
map_travel() {
	local i cell0
	cell0=$(field "$(dc host status)" cell)
	dc host focus >/dev/null
	dc host "pad button b 120" >/dev/null
	wait_for 6 menu_open host PipboyMenu || { say "  map: no PipboyMenu after the pad's B ($(menus host))"; dc host "pad unplug" >/dev/null; return 1; }
	sleep 2
	for i in 1 2 3 4; do dc host "pad trigger l 1 150" >/dev/null; sleep 1; done
	for i in 1 2 3; do dc host "pad trigger r 1 150" >/dev/null; sleep 1.2; done
	sleep 1.5
	dc host "pad stick l $PAN" >/dev/null; sleep 1.5
	dc host "pad button a 120" >/dev/null; sleep 1.5
	dc host "pad button a 120" >/dev/null
	# the loading screen can come and go between two looks: a new cell counts as well
	_travelled() { menu_open host LoadingMenu || [ "$(field "$(dc host status)" cell)" != "$cell0" ]; }
	if wait_for 15 _travelled; then dc host "pad unplug" >/dev/null; return 0; fi
	say "  map: no loading screen after A, A ($(menus host))"
	for i in 1 2 3; do menu_open host PipboyMenu || break; dc host "pad button b 120" >/dev/null; sleep 1.5; done
	dc host "pad unplug" >/dev/null
	return 1
}
KEPT=0; BROKEN=0; LETGO=0; TRAVELS=0
say "host before: brokenForms=$(counter brokenForms) letGoWhileKept=$(counter letGoWhileKept)"
for round in $(seq 1 "$ROUNDS"); do
	say "round $round: both players to Sanctuary (console coc SanctuaryExt, set-up)"
	for w in host vm; do dc "$w" focus >/dev/null; dc "$w" "console coc SanctuaryExt" >/dev/null; done
	wait_ingame host 90; wait_ingame vm 90; sleep 4
	read -r ox oy oz <<<"$OFFSET"; for c in "x $ox" "y $oy" "z $oz"; do dc vm "console player.setpos $c" >/dev/null; done; sleep 6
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
	rquicksave host || say "round $round: the host's quick save (a real F5) was not written in 20 s"
	sleep 2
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
