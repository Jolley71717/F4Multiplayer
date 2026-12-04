#!/bin/bash
# friend-npc-kill.sh: a kill by a friend's NPC (their ghoul, their settler, their companion) was reported as the friend's player's
# kill. A hit on a copy goes to the game that runs the NPC as relayed damage (kReportDamage), and up to 0.28 every relayed blow was
# the friend's player's: the blow that took the last of the health was kept as theirs (NpcHold::FriendsBlows) and the death was
# reported as their kill ("died of player N's blow here: reported as their kill"), though no player fired. From 0.29.0 the damage
# says whose blow it was (Protocol::BlowBy), the runner's game kills the NPC naming its copy of the friend's NPC, and a death by an
# NPC's blow is nobody's kill.
#   1. Both games joined in one cell (rig.sh join, SanctuaryExt by default), god mode, neither player armed or firing.
#   2. Raiders (001AE388) placed at the host's player by the host's console and feral ghouls (001D4756) at the VM's player by the
#      VM's console (placeatme, said), WAVE of each every 20 s, WAVES at most: the host's game runs the raiders, the VM's the ghouls,
#      and each game holds copies of the other's. Their fight's blows on copies are relayed both ways.
#   3. Up to WAIT s, both plugin logs are read every 10 s for deaths by a friend's relayed blow.
# REPRO: YES when either game reports a death as a friend's kill (neither player fired a shot, so every such report is an NPC's
# blow taken for a player's). NO when deaths by a friend's NPC's relayed blow happen (the new "player N's NPC ... took the last of
# ...: killed naming" lines, at least MIN of them) and none is reported as a friend's kill. VOID when no such death happens in
# WAIT s (the main build logs none of its own: then YES or VOID).
# The games are throwaway worlds (a coc from the main menu); nothing of a player's save is used. backup.sh save before, restore after.
# WAIT=240 WAVE=3 WAVES=6 MIN=2 bash tools/rig/repro/friend-npc-kill.sh
cd "$(dirname "$0")" || exit 2
. ./lib.sh
RAIDER=${RAIDER:-001AE388}; GHOUL=${GHOUL:-001D4756}
WAIT=${WAIT:-240}; WAVE=${WAVE:-3}; WAVES=${WAVES:-6}; MIN=${MIN:-2}
run_cap 900
need_session

CREDIT_RE="died of player [0-9]+'s blow here: reported as their kill"
NPCKILL_RE="player [0-9]+'s (NPC|companion) [0-9A-F]{8} took the last of [0-9A-F]{8}'s health here"
NPCDOWN_RE="player [0-9]+'s (NPC|companion) blow took the last of"
VM_ID=$(field "$(dc vm 'net status')" id); HOST_ID=$(field "$(dc host 'net status')" id)
say "before: host player id ${HOST_ID:-unknown}, the VM's ${VM_ID:-unknown}; host $(dc host 'net status' | grep -oE 'npcs: owned=[0-9]+ fast=[0-9]+ mirrored=[0-9]+'); vm $(dc vm 'net status' | grep -oE 'npcs: owned=[0-9]+ fast=[0-9]+ mirrored=[0-9]+')"
for g in host vm; do dc $g "draw off" >/dev/null; done
rmark host a; rmark vm a

waves=0; wave_at=-100
wave() {
	[ $waves -lt "$WAVES" ] && [ $((SECONDS - wave_at)) -ge 20 ] || return 0
	waves=$((waves + 1)); wave_at=$SECONDS
	dc host "console player.placeatme $RAIDER $WAVE" >/dev/null
	dc vm "console player.placeatme $GHOUL $WAVE" >/dev/null
	[ $waves = 1 ] && say "set-up: $WAVE raiders ($RAIDER) placed at the host's player by the host's console and $WAVE feral ghouls ($GHOUL) at the VM's player by the VM's console (placeatme), a wave of each every 20 s, $WAVES at most"
	return 0
}
count() { grep -cE "$2" "$REPRO_OUT/$1.log"; }
read_logs() { rsince host a > "$REPRO_OUT/host.log"; rsince vm a > "$REPRO_OUT/vm.log"; }

t0=$SECONDS
while [ $((SECONDS - t0)) -lt "$WAIT" ]; do
	wave
	sleep 10
	read_logs
	c=$(( $(count host "$CREDIT_RE") + $(count vm "$CREDIT_RE") )); k=$(( $(count host "$NPCKILL_RE") + $(count vm "$NPCKILL_RE") ))
	say "t=$((SECONDS - t0)) waves $waves: deaths reported as a friend's kill $c, deaths by a friend's NPC's blow (the fix's line) $k"
	[ "$c" -gt 0 ] && [ $((SECONDS - t0)) -ge 60 ] && break
	[ "$k" -ge "$MIN" ] && [ $waves -ge "$WAVES" ] && break
done
sleep 5; read_logs
for g in host vm; do
	grep -E "$CREDIT_RE|$NPCKILL_RE|$NPCDOWN_RE" "$REPRO_OUT/$g.log" | head -8 | while read -r l; do say "$g: ${l:0:260}"; done
done
say "net status: host $(dc host 'net status' | grep -oE 'friendsKills=[0-9]+'); vm $(dc vm 'net status' | grep -oE 'friendsKills=[0-9]+')"
c=$(( $(count host "$CREDIT_RE") + $(count vm "$CREDIT_RE") )); k=$(( $(count host "$NPCKILL_RE") + $(count vm "$NPCKILL_RE") ))
first=$(grep -hE "$CREDIT_RE" "$REPRO_OUT/host.log" "$REPRO_OUT/vm.log" | head -1)
[ "$c" -gt 0 ] && verdict YES "$c death(s) reported as a friend's kill though neither player fired (an NPC's relayed blow taken for the player's): ${first:0:200}"
[ "$k" -ge "$MIN" ] && verdict NO "$k death(s) by a friend's NPC's relayed blow, each killed naming that NPC's copy, none reported as a friend's kill"
verdict VOID "only $k death(s) by a friend's NPC's relayed blow and none reported as a friend's kill in $WAIT s (fewer than $MIN): the fight did not reach the relay"
