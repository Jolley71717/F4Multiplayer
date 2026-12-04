#!/bin/bash
# protected-down.sh: GitHub issue 761 (0.27.0): at Fire Support, by the Cambridge police station, Scribe Haylen (0005DE4B,
# protected: only the player may kill her) "was killed by feral ghouls" in one player's game, and the Brotherhood turned hostile.
# The ferals there are the joiner's spawns (the VM's game runs them; the host's game has copies), and their blows reach Haylen in
# the host's game as relayed damage that names no attacker. Read from the 1.11.240 disassembly: a kill naming no killer only knocks
# a protected NPC down (life state 7, essential-down); the engine's IsDead(false) calls that dead too, and the host's game took
# her for dead, let her go, and the VM's game took her over standing (owner 0 -> 2): the two games no longer agreed on her.
#   1. Both games joined at the Cambridge police station's exterior (rig.sh join CambridgePDExt: console coc from the main menu,
#      god mode), Fire Support fresh in both (stage 5, else VOID). Haylen is run by the host's game (else VOID).
#   2. Feral ghouls the VM's game runs: WAVE of them (001D4756) placed at Haylen by the VM's console (placeatme, said), a wave
#      every 12 s while she stands, WAVES at most (the scene's own ghouls are dead within a minute, and the host's Brotherhood
#      kills each wave in seconds). The host's player walks to her (real walk) and, armed by console additem (said), shoots her
#      with real clicks until her health is at most LOW, then stops: the ferals' blows (the VM's, relayed) are left to take the rest.
#   3. Read every 2 s, up to DOWN_WAIT s, until she is down or dead in the host's game: her life state there (dev `flags`), her
#      health, who runs her (refinfo owner) and the VM's copy of her.
#   4. Down (7): the host shoots her 4 more times with real clicks (her health and life state said: whether a player can finish
#      her while she is down), then HOLD s more of the same reads.
# REPRO: YES when she dies in the host's game (life state 1 or 2) with no player's kill (BoSKickOut 0016FF04 not at 20 or 30),
# or, down in the host's game, she is handed to the VM's game (its owner there becomes the VM's player), or her death there
# is reported as the VM's player's kill (a friend's blow, which only knocks her down, kept as the kill). NO when she is down
# and stays with the host's game till she gets up, or she gets up. VOID when the scene is not fresh, she never goes down in
# DOWN_WAIT s, or the host's own shot kills her (a player's kill, which the game allows: the kick-out runs).
# The games are throwaway worlds (a coc from the main menu); nothing of a player's save is used. backup.sh save before, restore after.
# COPY=1: the question is her copy in the game that does not run her instead (whichever runs her: refinfo owner), read every
# second after the shots: YES when she is down where she is run (7 or 8) and the copy stands (0) for 8 s, or she is up there and
# the copy stays down for 15 s, or she changes hands (refinfo owner) while the last read had her down where she was run (the
# server keeps her with her runner till she is up; nobody leaves in this run); NO when the copy lies down with her and gets
# up with her, three times, and she never changed hands while down; VOID when she is never down.
# FRESH=0: no Fire Support check (a second run in the same games). DOWN_WAIT=240 HOLD=40 LOW=12 WAVE=5 WAVES=12 bash tools/rig/repro/protected-down.sh
cd "$(dirname "$0")" || exit 2
. ./lib.sh
HAYLEN=0005DE4B; KO=0016FF04; FS=0005DDAB
PISTOL=00004822; AMMO=0001F276
DOWN_WAIT=${DOWN_WAIT:-240}; HOLD=${HOLD:-40}; LOW=${LOW:-12}; GHOUL=${GHOUL:-001D4756}; WAVE=${WAVE:-5}; WAVES=${WAVES:-12}; FRESH=${FRESH:-1}; COPY=${COPY:-0}
run_cap 1500
need_session
. "$RIG/assert.sh" >/dev/null 2>&1   # rig_input_ready, click_spot

flags_of() { dc "$1" "flags $HAYLEN"; }
life() { field "$(flags_of "$1")" lifeState; }
hp() { local h; h=$(field "$(flags_of "$1")" health); echo "${h%.*}"; }
owner() { field "$(dc "$1" "refinfo $HAYLEN")" owner; }
look() { local f; f=$(flags_of "$1"); echo "life=$(field "$f" lifeState) hp=$(field "$f" health) owner=$(owner "$1")"; }
stage_of() { field "$(dc "$1" "stages $2")" stage; }
waves=0; wave_at=0
wave() {   # a wave of the VM's ferals at Haylen, every 12 s at most, WAVES in all
	[ $waves -lt "$WAVES" ] && [ $((SECONDS - wave_at)) -ge 12 ] || return 0
	waves=$((waves + 1)); wave_at=$SECONDS
	dc vm "console $HAYLEN.placeatme $GHOUL $WAVE" >/dev/null
	[ $waves = 1 ] && say "set-up: $WAVE feral ghouls ($GHOUL) placed at Haylen by the VM's console (placeatme), a wave every 12 s while she stands, $WAVES at most"
	return 0
}
ko_done() { case ",$(dc host "stages $KO" | sed -nE 's/.* done\([0-9]+\)=([0-9,]+|none).*/\1/p')," in *,20,*|*,30,*) return 0;; esac; return 1; }
VM_ID=$(field "$(dc vm 'net status')" id)

say "before: Fire Support host $(stage_of host $FS) vm $(stage_of vm $FS); Haylen host $(look host); vm $(look vm); the VM's player id ${VM_ID:-unknown}"
[ "$FRESH" = 1 ] && for g in host vm; do [ "$(stage_of $g $FS)" = 5 ] || verdict VOID "$g's Fire Support is at $(stage_of $g $FS), not 5: a fresh world is needed (rig.sh join CambridgePDExt after a restart)"; done
[ "$(life host)" = 0 ] || verdict VOID "Haylen is not standing in the host's game ($(look host))"
rmark host a; rmark vm a

# 2. the host's player brings her low with real shots
say "set-up: the host armed by console (pistol, rounds)"
dc host "console player.additem $PISTOL 1" >/dev/null; dc host "console player.additem $AMMO 300" >/dev/null; dc host "console player.equipitem $PISTOL" >/dev/null
sleep 2; dc host "draw on" >/dev/null; sleep 1
rig_input_ready host; click_spot host || verdict VOID "a click would not reach the host's game: $CLICK_SPOT"
wave
rwalk host $HAYLEN 300 || say "the walk to Haylen: $WALKED"
[ "$(owner host)" != "$VM_ID" ] || say "NOTE: Haylen is run by the VM's game before any shot"
shots=""
for i in $(seq 1 30); do
	h=$(hp host); l=$(life host); shots="$shots $h"
	[ "$l" != 0 ] && break
	wave
	is_int "$h" && [ "$h" -le "$LOW" ] && break
	dc host "turnto $HAYLEN 200 aim" | grep -q 'inPick=true' || { rwalk host $HAYLEN 250 >/dev/null; dc host "turnto $HAYLEN 200 aim" >/dev/null; }
	sleep 0.3; dc host "click 120" >/dev/null; sleep 0.9
done
say "the host's shots ($i looks): Haylen's health look by look:$shots; now host $(look host); vm $(look vm)"
if [ "$COPY" = 1 ]; then
	# Her copy in the game that does not run her, read every second while the ferals' waves come: whichever game runs her
	# (refinfo owner), its copy should lie down while she is down there (life state 7 or 8) and get up with her.
	stood=""; downs=0; upwait=""; t0=$SECONDS; was_r=""; was_rl=""
	while [ $((SECONDS - t0)) -lt "$DOWN_WAIT" ]; do
		wave
		o=$(owner host); [ -n "$VM_ID" ] && [ "$o" = "$VM_ID" ] && { r=vm; c=host; } || { r=host; c=vm; }
		rl=$(life $r); cl=$(life $c); now=$((SECONDS - t0))
		# Handed over while down: the last read had her down in the game that ran her, and another game runs her now.
		if [ -n "$was_r" ] && [ "$r" != "$was_r" ]; then
			case $was_rl in 7|8)
				for g in host vm; do rsince $g a | grep -E "$HAYLEN" | grep -E "is down here|changed hands|takeover of|stays down as it is|lay down of its own" | tail -3 | while read -r l; do say "$g: ${l:0:260}"; done; done
				verdict YES "t=$now she changed hands from the $was_r's game to the $r's while down there (life state $was_rl a second ago): host $(look host); vm $(look vm)";;
			esac
			say "t=$now she changed hands from the $was_r's game to the $r's, standing there (life state ${was_rl:-unknown}): host $(look host); vm $(look vm)"
		fi
		was_r=$r; was_rl=$rl
		case $rl in
		1|2) say "t=$now she is dead in the $r's game (life state $rl): host $(look host); vm $(look vm)"; break;;
		7|8) upwait=""
			if [ "$cl" = 0 ]; then
				[ -n "$stood" ] || { stood=$SECONDS; say "t=$now down in the $r's game, which runs her; its copy in the $c's stands: host $(look host); vm $(look vm)"; }
				[ $((SECONDS - stood)) -ge 8 ] && { rsince $r a | grep -E "$HAYLEN" | grep -E "knocks it down|is down" | head -3 | while read -r l; do say "$r: ${l:0:260}"; done
					verdict YES "down in the $r's game (life state $rl), which runs her, Haylen's copy in the $c's game stood on for $((SECONDS - stood)) s: host $(look host); vm $(look vm)"; }
			else
				stood=""; downs=$((downs + 1))
				[ $downs = 1 ] && say "t=$now down in the $r's game, which runs her, and its copy in the $c's lies down with her: host $(look host); vm $(look vm)"
			fi;;
		0) stood=""
			case $cl in 7|8)
				[ -n "$upwait" ] || upwait=$SECONDS
				[ $((SECONDS - upwait)) -ge 15 ] && verdict YES "up in the $r's game, which runs her, Haylen's copy in the $c's game stayed down for 15 s: host $(look host); vm $(look vm)";;
			*) [ -n "$upwait" ] && say "t=$now up in the $r's game, and its copy got up with her $((SECONDS - upwait)) s later: host $(look host); vm $(look vm)"; upwait=""
				[ $downs -ge 3 ] && break;;
			esac;;
		esac
		[ $((now % 10)) = 0 ] && say "t=$now runner $r: host $(look host); vm $(look vm) (waves $waves)"
		sleep 1
	done
	rsince host a > "$REPRO_OUT/host.log"; rsince vm a > "$REPRO_OUT/vm.log"
	for g in host vm; do grep -E "$HAYLEN" "$REPRO_OUT/$g.log" | grep -E "is down in player|gets up|knocks it down" | head -4 | while read -r l; do say "$g: ${l:0:260}"; done; done
	# The server's refusals of a takeover while she was down (the host's log has the server's lines).
	grep -E "takeover of $HAYLEN refused" "$REPRO_OUT/host.log" | head -2 | while read -r l; do say "server: ${l:0:260}"; done
	[ $downs -gt 0 ] && verdict NO "each time she was down in the game that ran her, her copy in the other lay down with her ($downs reads), and stood up with her"
	verdict VOID "she was never down in the game that ran her in $DOWN_WAIT s: host $(look host); vm $(look vm)"
fi
if [ "$(life host)" = 1 ] || [ "$(life host)" = 2 ]; then
	sleep 5; ko_done && verdict VOID "the host's own shot killed her (a player's kill: the kick-out ran, as the game does)"
	verdict YES "Haylen died in the host's game with no player's kill (life state $(life host), BoSKickOut not run)"
fi

# 3. the ferals' blows take the rest
down=""; t=0
while [ $t -lt "$DOWN_WAIT" ]; do
	l=$(life host)
	case $l in 1|2) sleep 5; ko_done && verdict VOID "a player's kill (the kick-out ran)"; verdict YES "Haylen died in the host's game with no player's kill (life state $l; $(look host))";; 7|8) down=$l; break;; esac
	[ $((t % 10)) = 0 ] && say "t=$t host $(look host); vm $(look vm) (waves $waves)"
	wave
	sleep 2; t=$((t + 2))
done
[ -n "$down" ] || verdict VOID "Haylen never went down in the host's game in $DOWN_WAIT s ($(look host))"
say "Haylen is down in the host's game (life state $down) after $t s: host $(look host); vm $(look vm)"
handed=""; [ -n "$VM_ID" ] && [ "$(owner host)" = "$VM_ID" ] && handed="as she went down: host $(look host); vm $(look vm)"
rsince host a | grep -E "0005DE4B|$HAYLEN" | grep -E "knocks it down|dying here|is down here|refused|changed hands|released|claims" | head -8 | while read -r l; do say "host: ${l:0:260}"; done

# 4. a player's shots while she is down, then the hold
before=$(look host)
for n in 1 2 3 4; do dc host "turnto $HAYLEN 200 aim" >/dev/null; sleep 0.3; dc host "click 120" >/dev/null; sleep 0.9; done
sleep 3
say "4 real shots of the host's player at her while down: before $before; after $(look host)"
t=0
while [ -z "$handed" ] && [ $t -lt "$HOLD" ]; do
	l=$(life host); o=$(owner host)
	case $l in 1|2) sleep 5; ko_done && say "she died to the host's shots while down (a player's kill: the kick-out ran)" || verdict YES "Haylen died in the host's game while down, with no player's kill ($(look host))"; break;; 0) say "she got up in the host's game after $t s: host $(look host); vm $(look vm)"; break;; esac
	[ -n "$VM_ID" ] && [ "$o" = "$VM_ID" ] && { handed="t=$t host $(look host); vm $(look vm)"; break; }
	[ $((t % 10)) = 0 ] && say "hold t=$t host $(look host); vm $(look vm)"
	sleep 2; t=$((t + 2))
done
rsince host a > "$REPRO_OUT/host.log"; rsince vm a > "$REPRO_OUT/vm.log"
grep -E "$HAYLEN" "$REPRO_OUT/host.log" | grep -E "knocks it down|dying here|is down here|refused|changed hands|DeathDrops" | head -12 | while read -r l; do say "host: ${l:0:260}"; done
grep -E "$HAYLEN" "$REPRO_OUT/vm.log" | grep -E "knocks it down|dying here|is down here|changed hands|DeathDrops" | head -8 | while read -r l; do say "vm: ${l:0:260}"; done
say "end: host $(look host); vm $(look vm)"
credit=$(grep -E "$HAYLEN died of player [0-9]+'s blow here" "$REPRO_OUT/host.log" | head -1)
[ -n "$handed" ] && verdict YES "down in the host's game, Haylen was handed to the VM's game ($handed)"
[ -n "$credit" ] && verdict YES "Haylen's death in the host's game was reported as a friend's kill, from a blow that only knocked her down: ${credit:0:200}"
verdict NO "down in the host's game, Haylen stayed with it (no hand-off, no death with no player's kill): host $(look host)"
