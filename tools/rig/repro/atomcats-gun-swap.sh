#!/bin/bash
# atomcats-gun-swap.sh: a friend's copy of an NPC kept another gun than its owner's NPC (Nexus, 0.28.0: an Atom Cat in power armor
# had a rifle in one player's game and a double-barrel shotgun in another's). Two causes, each its own: a copy in a power armor
# frame was never dressed (Equipment::MayDressRolled), and a gun the copy's first dressing matched (both games rolled it) was its
# own from then on and kept its hands for good, so no gun the owner's NPC drew after was given or put on (RolledGear::Make's kept
# slot; specs/tla NpcGear findings 1 and 2). In both, the friend's `gear` said match=yes.
#   1. Both games at the Atom Cats' garage, the host's game running Johnny D. (JOHNNY, in his T-60 frame there). When the host's
#      game doesn't run him yet: both games coc AtomCatsGarageExt01, the host's first (set-up, said). The players stand where the
#      coc put them; nothing is teleported after.
#   2. For each gun of GUNS (guns his leveled lists can roll: the friend's copy may be given them), in the host's game by console
#      (said): his gun now removed (removeitem), the new one given (additem) and drawn (equipitem). Up to WAIT s, the friend's
#      `gear JOHNNY` read every second: the copy's worn list, and match= against the owner's report.
#   3. A gun the friend's line names as unrolled= (its lists can't give it: by design never given) is skipped, said.
#   4. At the end the host's Johnny D. draws a plain pipe gun again (PIPE; the world is a throwaway coc, never saved).
# REPRO: YES when the friend's copy doesn't wear a gun the host's drew within WAIT s (with match=yes: the check missed it too),
# or match= stays no. NO when the copy wears every gun within WAIT s and says match=yes. VOID when the scene could not be made:
# not joined, the host's game doesn't run Johnny D. after the coc, the friend has no loaded copy of him, the host's Johnny D.
# would not draw a gun, or every gun was unrolled.
# Rig rules (AGENTS.md): take rig.lock and back up the ini and session files first (tools/rig/backup.sh); restore after.
#   GUNS="0014831B 000DF42E 00092217" WAIT=15 bash tools/rig/repro/atomcats-gun-swap.sh
cd "$(dirname "$0")" || exit 2
. ./lib.sh
JOHNNY=${JOHNNY:-001164F8}; PIPE=${PIPE:-00024F55}
# Pipe Revolver, Combat Rifle, Double-Barrel Shotgun, 10mm, Laser Gun: in his lists (his own raider list, his gunner template's)
GUNS=${GUNS:-0014831B 000DF42E 00092217 00004822 0009983B}
WAIT=${WAIT:-15}
CELL=AtomCatsGarageExt01
run_cap 900
need_session

# lst <line> <name>: a comma list's value (a field that stops at a space)
lst() { grep -oE "(^| )$2=[^ ]*" <<<"$1" | head -1 | sed 's/^ *[^=]*=//'; }
has() { tr ',' '\n' <<<"$1" | grep -qx "$2"; }
own_part() { sed 's/ | owner.s.*//' <<<"$1"; }
report_part() { grep -oE ' \| owner.s \(player [0-9]+\):.*' <<<"$1"; }
match_of() { grep -oE 'match=(yes|unloaded|no( \([^)]*\))?)' <<<"$1" | head -1 | sed 's/^match=//'; }
owns() { [ "$(field "$(dc host "mirror $JOHNNY")" owned)" = true ]; }
mirrored() { local m; m=$(dc vm "mirror $JOHNNY"); [ "$(field "$m" mirror)" = true ] && [ "$(field "$m" loaded)" = true ]; }
vm_gear() { dc vm "gear $JOHNNY"; }
host_worn() { lst "$(own_part "$(dc host "gear $JOHNNY")")" worn; }

# 1. the scene
if ! owns || ! mirrored; then
	say "set-up: both games coc $CELL, the host's first (console), so the host's game runs the Atom Cats"
	dc host "console coc $CELL" >/dev/null; sleep 8; wait_ingame host 60 || verdict VOID "the host's game is not in the game after its coc"; sleep 12
	dc vm "console coc $CELL" >/dev/null; sleep 8; wait_ingame vm 60 || verdict VOID "the VM's game is not in the game after its coc"; sleep 12
fi
wait_for 30 owns || verdict VOID "the host's game does not run Johnny D. ($JOHNNY): $(dc host "mirror $JOHNNY" | cut -c1-160)"
wait_for 40 mirrored || verdict VOID "the VM's game has no loaded copy of Johnny D.: $(dc vm "mirror $JOHNNY" | cut -c1-160)"
say "Johnny D. ($JOHNNY) run by the host's game; npcpa host: $(dc host "npcpa $JOHNNY" | cut -c1-120)"
say "npcpa vm: $(dc vm "npcpa $JOHNNY" | cut -c1-120)"
G=$(vm_gear)
say "before: host worn=$(host_worn); vm worn=$(lst "$(own_part "$G")" worn) match=$(match_of "$G") gearRolled=$(field "$(dc vm 'net status')" gearRolled)"
rmark vm run; rmark host run

# the gun the host's Johnny D. holds now: the first weapon of his worn list that GUNS or PIPE names, else PIPE
CUR=$PIPE
for g in $PIPE $GUNS; do has "$(host_worn)" "$g" && { CUR=$g; break; }; done
restore() {
	dc host "console $JOHNNY.removeitem $CUR 1" >/dev/null; sleep 0.3
	dc host "console $JOHNNY.additem $PIPE 1" >/dev/null; sleep 0.3
	dc host "console $JOHNNY.equipitem $PIPE 1" >/dev/null
	say "end: the host's Johnny D. given a plain pipe gun again and made to draw it (console)"
}
on_end restore

FAILS=(); PASSES=(); SKIPS=()
for g in $GUNS; do
	[ "$g" = "$CUR" ] && continue
	say "the host's Johnny D.: removeitem $CUR, additem $g, equipitem $g (console)"
	dc host "console $JOHNNY.removeitem $CUR 1" >/dev/null; sleep 0.3
	dc host "console $JOHNNY.additem $g 1" >/dev/null; sleep 0.3
	dc host "console $JOHNNY.equipitem $g 1" >/dev/null
	CUR=$g
	_drawn() { has "$(host_worn)" "$g"; }
	wait_for 10 _drawn || { say "  the host's Johnny D. did not draw $g (worn=$(host_worn)); next"; SKIPS+=("$g:not drawn"); continue; }
	T0=$SECONDS; G=""; worn=""; m=""
	while [ $((SECONDS - T0)) -lt "$WAIT" ]; do
		G=$(vm_gear); worn=$(lst "$(own_part "$G")" worn); m=$(match_of "$G")
		has "$worn" "$g" && [ "$m" = yes ] && break
		sleep 1
	done
	unrolled=$(lst "$(report_part "$G")" unrolled)
	if has "$unrolled" "$g"; then
		say "  $g is unrolled= in the VM's line (its lists can't give it: never given, by design); next"
		SKIPS+=("$g:unrolled")
		continue
	fi
	if has "$worn" "$g" && [ "$m" = yes ]; then
		say "  vm copy wears $g after $((SECONDS - T0)) s, match=yes"
		PASSES+=("$g")
	else
		say "  vm copy worn=$worn after ${WAIT} s, match=$m (owner's worn=$(lst "$(report_part "$G")" worn))"
		FAILS+=("$g:vm worn=$worn match=$m")
	fi
done
say "VM gearRolled=$(field "$(dc vm 'net status')" gearRolled) dressEquips=$(field "$(dc vm 'net status')" dressEquips)"
rsince vm run | grep -E "Equipment: $JOHNNY dressed|$JOHNNY.*(no longer matches|given up on|keeps its own)" | tail -10 | cut -c1-240 | while read -r l; do say "  vm log: $l"; done
rkeep vm atomcats-gun-swap; rkeep host atomcats-gun-swap
[ ${#FAILS[@]} -gt 0 ] && verdict YES "the VM's copy of Johnny D. did not follow the host's gun: ${FAILS[*]} (followed: ${PASSES[*]:-none}; skipped: ${SKIPS[*]:-none})"
[ ${#PASSES[@]} -gt 0 ] || verdict VOID "no gun could be tried (skipped: ${SKIPS[*]:-none})"
verdict NO "the VM's copy wore each gun the host's Johnny D. drew, match=yes: ${PASSES[*]} (skipped: ${SKIPS[*]:-none})"
