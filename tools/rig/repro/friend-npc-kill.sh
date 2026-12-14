#!/bin/bash
# friend-npc-kill.sh: a kill by a friend's NPC (their ghoul, their settler, their companion) was reported as the friend's player's
# kill. A hit on a copy goes to the game that runs the NPC as relayed damage (kReportDamage), and up to 0.28 every relayed blow was
# the friend's player's: the blow that took the last of the health was kept as theirs (NpcHold::FriendsBlows) and the death was
# reported as their kill ("died of player N's blow here: reported as their kill", "Party: player N killed"), though no player
# fired. From 0.29.0 the damage says whose blow it was (Protocol::BlowBy), the runner's game kills the NPC naming its copy of the
# friend's NPC ("player N's NPC ... took the last of ...: killed naming our copy"), and a death by an NPC's blow is nobody's kill.
#   1. Both games joined at the Cambridge police station's exterior (rig.sh join CambridgePDExt), god mode, neither player armed
#      or firing. The Brotherhood there (Scribe Haylen TARGET and her squad) is run by the host's game (refinfo owner).
#   2. Feral ghouls (001D4756) placed at TARGET by the VM's console (placeatme, said), WAVE every 12 s, WAVES at most: the VM's game
#      runs them, the host's holds copies, and the Brotherhood's shots on those copies are relayed to the VM's game.
#   3. Up to WAIT s, both plugin logs are read every 10 s for deaths by a friend's relayed blow.
# (A raider-against-ghoul fight in open ground was tried first: its kills mostly land in the game that runs the victim, never
# relayed, so it reproduced by chance alone.)
# REPRO: YES when either game reports a death as a friend's kill (neither player fires, so every such report is an NPC's blow
# taken for a player's). NO when deaths by a friend's NPC's relayed blow happen (at least MIN of the fix's lines) and none is
# reported as a friend's kill. VOID when neither happens in WAIT s, or the Brotherhood is not the host's game's.
# The games are throwaway worlds (a coc from the main menu); nothing of a player's save is used. backup.sh save before, restore after.
# WAIT=180 WAVE=5 WAVES=10 MIN=3 bash tools/rig/repro/friend-npc-kill.sh
cd "$(dirname "$0")" || exit 2
. ./lib.sh
TARGET=${TARGET:-0005DE4B}; GHOUL=${GHOUL:-001D4756}
WAIT=${WAIT:-180}; WAVE=${WAVE:-5}; WAVES=${WAVES:-10}; MIN=${MIN:-3}
run_cap 600
need_session

CREDIT_RE="died of player [0-9]+'s blow here: reported as their kill"
NPCKILL_RE="player [0-9]+'s (NPC|companion) [0-9A-F]{8} took the last of [0-9A-F]{8}'s health here"
VM_ID=$(field "$(dc vm 'net status')" id); HOST_ID=$(field "$(dc host 'net status')" id)
owner=$(field "$(dc host "refinfo $TARGET")" owner)
say "before: host player id ${HOST_ID:-unknown}, the VM's ${VM_ID:-unknown}; $TARGET in the host's game: $(dc host "flags $TARGET" | grep -oE 'lifeState=[0-9]+') owner=$owner"
[ -n "$owner" ] && [ "$owner" = "$HOST_ID" ] || verdict VOID "$TARGET is not run by the host's game (owner '$owner'): the Brotherhood must be the host's (rig.sh join CambridgePDExt)"
for g in host vm; do dc $g "draw off" >/dev/null; done
rmark host a; rmark vm a
fk() { field "$(dc $1 'net status')" friendsKills; }
fh0=$(fk host); fv0=$(fk vm)

waves=0; wave_at=-100
wave() {
	[ $waves -lt "$WAVES" ] && [ $((SECONDS - wave_at)) -ge 12 ] || return 0
	waves=$((waves + 1)); wave_at=$SECONDS
	dc vm "console $TARGET.placeatme $GHOUL $WAVE" >/dev/null
	[ $waves = 1 ] && say "set-up: $WAVE feral ghouls ($GHOUL) placed at $TARGET by the VM's console (placeatme), a wave every 12 s, $WAVES at most"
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
	[ "$c" -ge "$MIN" ] && break
	[ "$k" -ge "$MIN" ] && [ $((SECONDS - t0)) -ge 60 ] && break
done
sleep 5; read_logs
for g in host vm; do
	grep -E "$CREDIT_RE|$NPCKILL_RE|Party: player [0-9]+ killed" "$REPRO_OUT/$g.log" | head -6 | while read -r l; do say "$g: ${l:0:240}"; done
	grep -E "fell to a blow of ours" "$REPRO_OUT/$g.log" | head -2 | while read -r l; do say "$g: ${l:0:240}"; done
done
fh=$(( $(fk host) - fh0 )); fv=$(( $(fk vm) - fv0 ))
say "deaths each game reported as a friend's kill in the run (net status friendsKills, past the log's first 20): host $fh, vm $fv"
c=$(( $(count host "$CREDIT_RE") + $(count vm "$CREDIT_RE") )); k=$(( $(count host "$NPCKILL_RE") + $(count vm "$NPCKILL_RE") ))
first=$(grep -hE "$CREDIT_RE" "$REPRO_OUT/host.log" "$REPRO_OUT/vm.log" | head -1)
[ "$c" -gt 0 ] || [ "$fh" -gt 0 ] || [ "$fv" -gt 0 ] && verdict YES "$((fh + fv)) death(s) reported as a friend's kill ($c in the log) though neither player fired (an NPC's relayed blow taken for the player's): ${first:0:200}"
[ "$k" -ge "$MIN" ] && verdict NO "$k death(s) by a friend's NPC's relayed blow, each killed naming that NPC's copy, none reported as a friend's kill"
verdict VOID "only $k death(s) by a friend's NPC's relayed blow and none reported as a friend's kill in $WAIT s (fewer than $MIN): the fight did not reach the relay"
