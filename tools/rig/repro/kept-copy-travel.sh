#!/bin/bash
# kept-copy-travel.sh [rounds]: the host's game crashed a few seconds after a fast travel's autosave in a session (GitHub #810,
# 0.29.0 and once 0.27.0): F4Multiplayer.dll's Puppets::Tick called IsDead on its copy of a friend's spawn, freed memory still in
# the forms' map; a later load crashed in the engine on such entries. The copies are kept in the world through the save with the
# engine's temporary flag (SaveGuard::KeepThroughSave), and the travel's loading screen unloads their cell before the flag comes off:
# the engine's let-go of a reference with the flag leaves its map entry for good (ThroughSave.h).
# Each round: both players stand together at A (console moveto, said so: set-up); the VM's game places RAIDERS raiders round its
# player (dev spawnenemies, set-up: made at runtime as an encounter's are, so the host's game places its copies); once the host has
# copies, the host's player fast travels to B by the game's own fast travel (console cgf "Game.FastTravel" B: the travel's loading
# screen and its autosave, as the map's; said so) and the VM's player stays: the copies' cell unloads in the host's game. Then the
# host travels back to A (its autosave sweeps the forms' map: SaveGuard's "the forms' map holds ... freed memory" names a dangling
# entry), and the raiders are removed.
# REPRO: YES when the host's game dies, or its log says the forms' map holds freed memory (brokenForms), after a round whose travel
# kept a copy through its save and lost it with its cell; NO when every round did so and no entry was left dangling (on a build with
# the fix its log says "was let go of by the engine meanwhile" for each such copy); VOID when no round kept a copy through the
# travel's save and lost it (the scene was not reached).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
ROUNDS=${1:-4}; A=${A:-000250FE}; B=${B:-00054BAE}   # Sanctuary's workshop, Red Rocket's workshop
RAIDERS=${RAIDERS:-6}; RAIDER=${RAIDER:-001AE38D}; RADIUS=${RADIUS:-900}
run_cap 2400
need_session
say "kept-copy-travel: $ROUNDS round(s): the VM's game places $RAIDERS raiders (dev spawnenemies $RAIDER, set-up), the host fast travels away from them and back (console cgf \"Game.FastTravel\", said so)"
host_alive() { tasklist //FI "IMAGENAME eq Fallout4.exe" 2>/dev/null | grep -qi fallout4; }
counter() { field "$(dc host 'net status')" "$1"; }
copies_since() { rsince host "$1" | grep -cE 'Spawns: placed .* as our copy of player'; }
KEPT=0; LOST=0; BROKEN=0; LETGO=0
b0=$(counter brokenForms); l0=$(counter letGoWhileKept)
say "host before: brokenForms=${b0:-?} letGoWhileKept=${l0:-n/a (a build without the fix)}"
for round in $(seq 1 "$ROUNDS"); do
	say "round $round: both players to $A (console moveto, set-up)"
	for w in host vm; do dc "$w" "console player.moveto $A" >/dev/null; done
	sleep 8
	rmark host r$round
	ids=$(dc vm "spawnenemies $RAIDER $RAIDERS $RADIUS" | grep -oE 'ids=[^ ]*' | cut -d= -f2 | tr ',' ' ')
	[ -n "$ids" ] || { say "round $round: the VM's game placed no raider"; continue; }
	say "round $round: the VM placed $(wc -w <<<"$ids") raider(s): $ids"
	_copies() { [ "$(copies_since r$round)" -ge 1 ]; }
	if ! wait_for 30 _copies; then say "round $round: the host placed no copy of them in 30 s"; for r in $ids; do dc vm "remove $r" >/dev/null; done; continue; fi
	sleep 3
	say "round $round: the host has $(copies_since r$round) copy(ies); the host travels to $B (console cgf, its autosave)"
	rmark host t$round
	dc host "console cgf \"Game.FastTravel\" $B" >/dev/null
	sleep 6
	if ! host_alive; then KEPT=$((KEPT + 1)); verdict YES "round $round: the host's game died after the travel's autosave (crash logs: the host's F4SE folder)"; fi
	wait_ingame host 90 || { host_alive || verdict YES "round $round: the host's game died after the travel"; verdict VOID "round $round: the host is not back in the game after the travel"; }
	sleep 10   # Puppets::Tick's idle refresh comes every few seconds: the 0.29.0 crash came 5 s after the save
	host_alive || verdict YES "round $round: the host's game died after the travel's autosave"
	t=$(rsince host t$round)
	k=$(grep -cE 'SaveGuard: .*stays in the world through the save, kept out of it' <<<"$t")
	g=$(grep -cE "Spawns: [0-9A-F]{8}, our copy of spawn [0-9A-F]{8}, is gone from under us" <<<"$t")
	lg=$(grep -cE 'kept through the save, was let go of by the engine meanwhile' <<<"$t")
	say "round $round: in the travel, $k reference(s) kept through its save, $g copy(ies) gone with their cell, $lg let go of while kept (the fix's line)"
	grep -E 'SaveGuard: .*(kept through a save still had|let go of by the engine|freed memory)|gone from under us' <<<"$t" | cut -c1-220 | head -6 | while read -r l; do say "  host: $l"; done
	[ "$k" -ge 1 ] && [ "$g" -ge 1 ] && { KEPT=$((KEPT + 1)); LOST=$((LOST + g)); }
	LETGO=$((LETGO + lg))
	say "round $round: the host travels back to $A (console cgf, its autosave sweeps the forms' map)"
	rmark host back$round
	dc host "console cgf \"Game.FastTravel\" $A" >/dev/null
	sleep 6
	host_alive || verdict YES "round $round: the host's game died on the way back (the autosave's sweep or a load)"
	wait_ingame host 90 || { host_alive || verdict YES "round $round: the host's game died on the way back"; verdict VOID "round $round: the host is not back in the game"; }
	sleep 6
	host_alive || verdict YES "round $round: the host's game died after travelling back"
	bk=$(rsince host back$round | grep -cE "SaveGuard: the forms' map holds [0-9A-F]{8} at [0-9A-F]+, freed memory")
	[ "$bk" -gt 0 ] && { BROKEN=$((BROKEN + bk)); rsince host back$round | grep -E "freed memory" | cut -c1-260 | head -4 | while read -r l; do say "  host: $l"; done; }
	for r in $ids; do dc vm "remove $r" >/dev/null; done
	say "round $round: dangling entries found by the sweep: $bk"
	[ "$BROKEN" -gt 0 ] && break
done
rkeep host kept-copy-travel; rkeep vm kept-copy-travel
b1=$(counter brokenForms); l1=$(counter letGoWhileKept)
say "host after: brokenForms=${b1:-?} letGoWhileKept=${l1:-n/a}; rounds that kept a copy through the travel's save and lost it: $KEPT ($LOST copies), let go of while kept: $LETGO"
[ "$BROKEN" -gt 0 ] && verdict YES "the forms' map held $BROKEN freed entr(ies) after a travel's autosave (the sweep's 'freed memory' lines)"
[ "$KEPT" -gt 0 ] || verdict VOID "no round kept a copy through the travel's save and then lost it with its cell"
verdict NO "$KEPT round(s) kept copies through the travel's save and lost $LOST with their cell; no entry was left dangling"
