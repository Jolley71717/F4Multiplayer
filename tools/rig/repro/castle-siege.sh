#!/bin/bash
# castle-siege.sh: the Castle's siege (MinDefendCastle, 000BDB04) is the session host's, as its settlement attacks are
# (common/AttackBook.h, SIEGES; src/game/SettlementAttacks.cpp). Before, each game ran its own siege at the Castle: two sets of waves
# (each game's own, and the copies of the other's), each game's end stage set by its own waves' deaths, and a friend's own siege could
# begin while the host's was not on. Now the host's waves are the only ones, a friend's own fight is held back (its 150 marked done
# without its script), and the host's end stage (200, the waves dead) sets the friend's own 200 once.
#   1. Both games at the Castle (console coc $CASTLE_CELL when far, said), MinDefendCastle running in both with its 70 done (the player
#      arrived) and 150 not: a save after Taking Independence with the siege started. `castle-siege.sh setup` (or CASTLE_SETUP=1)
#      makes that by console, in this order: the Castle's workbench made the player's; what a player who took the Castle has cleared
#      already taken out of both games (its mirelurks and its hatching eggs disabled, any other enemy near killed); nobody an
#      enemy near in either game for 5 s; then the quest (startquest, setstage 70), the host's first. In that order because a
#      settler in a fight is never put away: started among the mirelurks, the friend's defenders fight them and the host's
#      game gets a second garrison (rig, 2026-12-21). With no such set-up a game not at its 70 is VOID.
#      Before the fight, the friend's own defenders put away (dev wsputaway: at least $AWAY_MIN more than before the quest, none
#      temporary) and none of them shared with the host. One found in a fight (settlersWaits) is the set-up's, VOID.
#   `castle-siege.sh garrison` is a run of its own for that fight: the Castle made the player's, nothing cleared, the quest
#      started among the mirelurks. Whatever the friend's defenders do, none may stay shared with the host, and all must be put away
#      by the fight's end. REPRO: YES when one stays shared or stands. VOID when none of them was ever in a fight.
#   2. The host's fight begins: console setstage 000BDB04 150 on the host (it stands for the 2 game-hour timer that its 70 started).
#      Within $SETTLE s the VM's game must hold its own (its log: "our siege 000BDB04 ... is held"), its 150 done with no fight of its
#      own (its log has no "began before the host's word"), and the first wave reaches it: enemies of its player near the Castle's
#      workbench (the waves are placed actors that both games have, not copies). Objective 30, the defend marker, is shown within
#      $SETTLE s of them.
#   3. The marker follows the attackers: every 3 s the VM's `enemies` near the workbench beside its log's last word on objective
#      30. First $LOOK s of the fight, the VM's player shooting at the wave (real clicks, its kills said): the marker shown once and
#      never hidden while an attacker lives. Then each wave killed as it comes (console kill on the host, said) until the marker
#      was seen hidden with nobody left, which it must be within 15 s of the last one (the look lingers 10 s).
#      Then console setstage 000BDB04 200 on the host (it stands for DoBattleEnd, 98% dead; said).
#   4. The end stage once in each game: the host's 200 done and reported once (its log: one "phase 2" report of 000BDB04); the VM's
#      200 done, set once (its log: one "sets stage 200 (its end, once)"), still once $SETTLE s later, and no fight of its own
#      begun all the while.
#   5. The Castle stays owned: its workbench's owner the player in both games after the siege.
# REPRO: YES when any of 2-5 fails (named); NO when all hold. VOID when the scene can't be made (no session, the quest not at its
# 70, the Castle not owned, enemies left at the Castle, no wave reaching the VM). It changes both saves (the siege won): throwaway saves only.
# Rig 2026-11-28: steps 2 and 4 held (the friend held its siege at once, the host's 200 set the friend's once); step 3 got no kills;
# a friend's siege started by console after the host's was booked had its own defenders (its 10) beside the copies of the host's.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1                     # a plan reads the verdict as the exit code: 0 NO, 1 YES, 2 VOID
QUEST=000BDB04                       # MinDefendCastle
CASTLE_CELL=${CASTLE_CELL:-TheCastleExt}
CASTLE_SETUP=${CASTLE_SETUP:-0}; [ "$1" = setup ] && CASTLE_SETUP=1
SETTLE=${SETTLE:-30}                 # s, for a phase to reach the other game and its look to take a step (looks every 0.5 s)
LOOK=${LOOK:-90}                     # s, the first part of the fight, nobody killed by console
AWAY_MIN=${AWAY_MIN:-5}              # the friend's own defenders to be put away before the fight (rig, 2026-12-21: its 10 made 6)
NEAR=7800; FAR=8600                  # units from the workbench: surely in the marker's reach (8192), and surely out of it
CASTLE_BENCH=00066EB6
SIEGE_RAIDER=${SIEGE_RAIDER:-001AE38D}  # a plain raider
# The Castle's own creatures, which Taking Independence has the player clear, its queen among them
MIRELURKS="0012BAB8 0012BABA 0012BABB 0012BAC2 0012BAC3 0012BAC8 0012BAD1 0012BAD2 0012BADA 0012BAED 0012BAF3 0012BAF5 001184F1"
# and the egg clutches that hatch when someone comes near (base 0016579B)
EGGS="001741F5 001741F8 001741FA 00174200 00174201 00174202 00174206 00174209 0017420B 0017420F 00174212 00174214 0017421A 0017421B
0017421C 00174220 00174223 00174225 00174229 0017422C 0017422E 00174234 00174235 00174236 0017423C 0017423D 0017423E 00174242
00174245 00174247 0017424D 0017424E 0017424F 00174253 00174256 00174258 0017425E 0017425F 00174260 00174264 00174267 00174269
0017426F 00174270 00174271 00174277 00174278 00174279 0017427C 0017427E 00174280 00174282 00174283 0017428B 0017428C 0017428D
00174291 00174294 00174296"
run_cap 1800
need_session

# done_has <who> <stage>: the stage is done in that game (dev `stages`: done(<n>)=<a,b,...>)
done_has() { dc "$1" "stages $QUEST" | grep -oE 'done\([0-9]+\)=[0-9,a-z]+' | cut -d= -f2 | tr ',' '\n' | grep -qx "$2"; }
running() { [ $(( 0x$(field "$(dc "$1" "stages $QUEST")" flags) & 1 )) -ne 0 ]; }
siege_entry() { dc "$1" attacks | tr ';' '\n' | grep -E "^ ?$QUEST .* siege " | head -1; }
bench_of() { field "$(siege_entry "$1")" workshop; }
# refinfo shows no owner for a workbench: its script's OwnedByPlayer does (as workbench-not-owned.sh reads it)
owned() { [ "$(field "$(dc "$1" "scriptvars $2 WorkshopScript OwnedByPlayer")" OwnedByPlayer)" = true ]; }
count_since() { rsince "$1" "$2" | grep -cE "$3"; }
info() { dc "$1" "refinfo $2"; }
dead() { [ "$(field "$(info "$1" "$2")" dead)" = true ]; }

# seen <who>: that game's living enemies near its player, one a line (dev `enemies`)
seen() { dc "$1" 'enemies 14000' | sed 's/; /\n/g' | grep -E '^[0-9A-F]{8} .* hostile=true '; }
# reach <who> <units>: the ids of those within that far of the Castle's workbench
reach() {
	seen "$1" | awk -v r="$2" -v bx="$BX" -v by="$BY" -v bz="$BZ" '{
		x = $0; sub(/.* x=/, "", x); y = $0; sub(/.* y=/, "", y); z = $0; sub(/.* z=/, "", z)
		if ((x - bx) ^ 2 + (y - by) ^ 2 + (z - bz) ^ 2 <= r * r) print $1 }'
}
bench_at() { local i; i=$(info host "$1"); BX=$(field "$i" x); BY=$(field "$i" y); BZ=$(field "$i" z); }
# marker: the VM's defend marker as its log last said it: shown, hidden or none
marker() { local l; l=$(rsince vm run | grep -E 'SettlementAttacks: .*objective 30 ' | tail -1); case $l in *"is shown"*) echo shown ;; *"is hidden"*) echo hidden ;; *) echo none ;; esac; }
at_castle() {
	[ "$(field "$(info "$1" "$2")" 3d)" = true ] && return 0
	say "set-up: $1 is not at the Castle: console coc $CASTLE_CELL"
	dc "$1" focus >/dev/null; dc "$1" "console coc $CASTLE_CELL" >/dev/null; sleep 12; wait_ingame "$1" 60
}
away() { field "$(dc vm wsputaway)" "$1"; }
own_castle() { dc "$1" "console $CASTLE_BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; }
god_on() { dc "$1" status | grep -q "god=true" || { on_end dc "$1" "console tgm"; dc "$1" "console tgm" >/dev/null; }; }   # off again at the end
start_siege() {
	running "$1" || { dc "$1" "console startquest $QUEST" >/dev/null; sleep 3; }
	dc "$1" "console setstage $QUEST 70" >/dev/null; sleep 2
}
# calm_castle: every enemy near either player killed by console, until none was seen for 5 looks
calm_castle() {
	local i w a left calm=0
	for i in $(seq 1 40); do
		left=0
		for w in host vm; do for a in $(seen $w | cut -c1-8); do left=1; say "set-up: $w's enemy $a killed (console kill): $(seen $w | grep "^$a" | cut -c1-90)"; dc $w "console $a.kill" >/dev/null; done; done
		[ $left = 0 ] && calm=$((calm + 1)) || calm=0
		[ $calm -ge 5 ] && return 0
		sleep 1
	done
	return 1
}

# garrison: the siege started among the mirelurks, so the friend's own defenders are in a fight as they appear. Judged on them alone.
if [ "$1" = garrison ]; then
	for w in host vm; do running $w && verdict VOID "$w's MinDefendCastle runs already ($(dc $w "stages $QUEST" | cut -c1-120)): the set-up is for a save without it"; done
	for w in host vm; do at_castle $w $CASTLE_BENCH; god_on $w; own_castle $w; done
	bench_at $CASTLE_BENCH
	[ -n "$BX" ] && [ -n "$BZ" ] || verdict VOID "the Castle's workbench $CASTLE_BENCH has no place in the host's game: $(info host $CASTLE_BENCH | cut -c1-160)"
	[ "$(away settlersReady)" = true ] || verdict VOID "the VM's game can't put settlers away: $(dc vm wsputaway | cut -c1-300)"
	_lurks() { [ -n "$(reach vm $NEAR)" ]; }
	scene_live "enemies at the Castle in the VM's game before the quest starts" 30 _lurks
	say "set-up: both games own the Castle (console SetOwnedByPlayer), nothing cleared: $(reach host $NEAR | wc -l) enemies near the workbench on the host, $(reach vm $NEAR | wc -l) on the VM"
	AWAY0=$(away settlersPutAway); WAITS0=$(away settlersWaits); TEMP0=$(away settlersTemporary)
	THEIRS0=$(field "$(dc host 'net status')" settlersTheirs)
	rmark host quest; rmark vm quest
	start_siege host
	# The garrison appears out of the mirelurks' sight, so its men are calm and put away within seconds (rig, 2026-12-22, two runs).
	# The friend stands there among raiders when its own men appear: seen from near and in a fight, they have to wait.
	D=""
	_garrison() { D=$(rsince host quest | grep -E "Spawns: sharing [0-9A-F]{8} .*our settler of workbench $CASTLE_BENCH" | sed -E 's/.*sharing ([0-9A-F]{8}).*/\1/' | tail -1); [ -n "$D" ] && [ -n "$(field "$(info host "$D")" z)" ]; }
	scene_live "the host has its own garrison" 60 _garrison
	at=$(info host "$D")
	for a in x y z; do dc vm "console player.setpos $a $(field "$at" $a)" >/dev/null; done; sleep 3
	foes=$(dc vm "spawnenemies $SIEGE_RAIDER 5 400" | grep -oE 'ids=[^ ]*' | cut -d= -f2 | tr ',' ' ')
	[ -n "$foes" ] || verdict VOID "no raider could be made beside the VM's player"
	for a in $foes; do dc vm "console $a.modav health 3000" >/dev/null; done
	say "set-up: the VM put where the host's garrison is ($D, now $(pos_of vm), console setpos), $(wc -w <<<"$foes") raiders made round it (dev spawnenemies, 3000 health more by console)"
	start_siege vm
	say "set-up: the siege started by console (startquest $QUEST, setstage 70) in both, the host's first"
	# The VM's own defenders by its log, whatever became of each: put away, waiting for it, or shared as a settler of the Castle
	went() { rsince vm quest | sed -nE "s/.*our settler ([0-9A-F]{8}) .*at workbench $CASTLE_BENCH is put away for the session.*/\1/p" | sort -u; }
	waited() { rsince vm quest | sed -nE "s/.*Spawns: ([0-9A-F]{8}), our own settler at the host's settlement, waits to be put away.*/\1/p" | sort -u; }
	fought() { rsince vm quest | sed -nE "s/.*Spawns: ([0-9A-F]{8}), our own settler at the host's settlement, waits to be put away, in a fight.*/\1/p" | sort -u; }
	let_go() { rsince vm quest | sed -nE 's/.*waits to be put away.*let go of, shared as ([0-9A-F]{8}) before.*/\1/p' | sort -u; }
	# shares: "<its id> <the session's id>" of each defender shared
	shares() {
		{ went; waited; } | sort -u > "$REPRO_OUT/defenders"
		rsince vm quest | grep -E 'Spawns: sharing [0-9A-F]{8} ' | sed -E 's/.*sharing ([0-9A-F]{8}) \(base [0-9A-F]+\) as ([0-9A-F]{8})(.*)/\1 \2 \3/' |
			awk -v f="$REPRO_OUT/defenders" -v b="our settler of workbench $CASTLE_BENCH" 'BEGIN { while ((getline l < f) > 0) d[l] = 1 } ($1 in d) || index($0, b) { print $1, $2 }' | sort -u
	}
	busy() { echo $(($(away settlersWaits) - WAITS0)); }
	sleep "$SETTLE"   # the fight as it is, nobody touched
	say "[garrison] $SETTLE s into the fight: $(went | wc -l) of the VM's defenders put away, $(waited | wc -l) kept from the session while they waited ($(fought | wc -l) of them in a fight), $(busy) looks found one busy, $(shares | wc -l) shared"
	calm_castle || verdict VOID "enemies are still at the Castle after 40 looks: host $(seen host | head -2 | cut -c1-90), vm $(seen vm | head -2 | cut -c1-90)"
	# A defender the raiders killed while it waited is no longer one of a garrison: dead by the game, or by its log once the body is gone
	fell() { local r; for r in $(comm -23 <(waited) <(went)); do { dead vm "$r" || rsince vm quest | grep -qE "DeathDrops: $r dropped .* as it died"; } && echo "$r"; done; }
	stays() { comm -23 <(comm -23 <(waited) <(went)) <(fell); }
	_gone() { [ $(($(away settlersPutAway) - AWAY0 + $(fell | wc -l))) -ge "$AWAY_MIN" ] && [ -z "$(stays)" ]; }
	wait_for "$((SETTLE * 2))" _gone
	got=$(($(away settlersPutAway) - AWAY0)); temp=$(($(away settlersTemporary) - TEMP0)); left=$(stays | wc -l); lost=$(fell | wc -l); looks=$(busy); kept=$(waited | wc -l); fights=$(fought | wc -l)
	kept_shared=$(shares | awk 'NR == FNR { g[$1] = 1; next } !($2 in g)' <(let_go; echo -) -); theirs=$(field "$(dc host 'net status')" settlersTheirs)
	n=$(grep -c . <<<"$kept_shared"); on_host=0
	for id in $(awk '{ print $2 }' <<<"$kept_shared"); do [ "$(count_since host quest "Spawns: player [0-9]+ shares $id ")" != 0 ] && on_host=$((on_host + 1)); done
	say "[garrison] the fight over: $got of the VM's defenders put away, $lost killed while they waited, $left still waiting, $temp temporary; $kept kept from the session, $fights of them seen in a fight, $(let_go | wc -l) shared and let go again, $n left shared ($on_host of them told to the host); the host's book holds ${theirs:-?} settlers of the VM's"
	rkeep host castle-garrison; rkeep vm castle-garrison
	[ "$n" = 0 ] || verdict YES "the friend's own defenders were shared while they fought, a second garrison in the host's game: $(paste -sd, - <<<"$kept_shared")"
	[ "$looks" -gt 0 ] || [ "$fights" -gt 0 ] || verdict VOID "none of the VM's defenders was seen in a fight ($kept waited, all calm), so the run says nothing about one that is"
	[ -n "$theirs" ] && [ "$theirs" -le "${THEIRS0:-0}" ] || verdict YES "the host's book holds ${theirs:-no count of} settlers of the VM's game, ${THEIRS0:-0} before the siege"
	[ "$got" -gt 0 ] && [ $((got + lost)) -ge "$AWAY_MIN" ] && [ "$left" = 0 ] && [ "$temp" = 0 ] ||
		verdict YES "the friend's own garrison still stands after the fight: $got put away and $lost killed (at least $AWAY_MIN together wanted), $left waiting, $temp temporary"
	verdict NO "the friend's own defenders fought and none stayed shared; all left alive were put away, and the host has its own garrison alone"
fi

# 0. the set-up: the Castle taken and cleared in both games before any quest of it starts
AWAY0=""
if [ "$CASTLE_SETUP" = 1 ]; then
	for w in host vm; do running $w && verdict VOID "$w's MinDefendCastle runs already ($(dc $w "stages $QUEST" | cut -c1-120)): the set-up is for a save without it"; done
	for w in host vm; do
		at_castle $w $CASTLE_BENCH
		own_castle $w
		for r in $MIRELURKS $EGGS; do dc $w "console $r.disable" >/dev/null; done
		say "set-up: $w has the Castle (console SetOwnedByPlayer), its $(wc -w <<<"$MIRELURKS") mirelurks and $(wc -w <<<"$EGGS") hatching eggs taken out (console disable)"
	done
	bench_at $CASTLE_BENCH
	[ -n "$BX" ] && [ -n "$BZ" ] || verdict VOID "the Castle's workbench $CASTLE_BENCH has no place in the host's game: $(info host $CASTLE_BENCH | cut -c1-160)"
	calm_castle || verdict VOID "enemies are still at the Castle after 40 looks: host $(seen host | head -2 | cut -c1-90), vm $(seen vm | head -2 | cut -c1-90)"
	say "set-up: no enemy near either player for 5 looks"
	AWAY0=$(away settlersPutAway); WAITS0=$(away settlersWaits); TEMP0=$(away settlersTemporary)
	[ "$(away settlersReady)" = true ] || verdict VOID "the VM's game can't put settlers away: $(dc vm wsputaway | cut -c1-300)"
	rmark vm quest
fi

# 1. both at the Castle, the siege waiting at its 70
for w in host vm; do
	if ! running $w || ! done_has $w 70; then
		[ "$CASTLE_SETUP" = 1 ] || verdict VOID "$w's MinDefendCastle isn't running at its 70 ($(dc $w "stages $QUEST" | cut -c1-120)): load a save with the siege started (or CASTLE_SETUP=1)"
		say "set-up: $w's siege started by console (startquest $QUEST, setstage $QUEST 70)"
		start_siege $w
	fi
	# The friend's 150 is marked done at once when the host's run is already booked: that is the hold, not a fight
	if done_has $w 150 && ! { [ $w = vm ] && field "$(siege_entry vm)" held | grep -qx true; }; then
		verdict VOID "$w's siege has its 150 done already: start before its fight"
	fi
done
BENCH=$(bench_of host)
[ -n "$BENCH" ] || verdict VOID "the host's dev 'attacks' lists no siege entry with a workbench: $(dc host attacks | cut -c1-160)"
for w in host vm; do
	b=$(bench_of $w); [ "$b" = "$BENCH" ] || verdict VOID "$w's siege is at workbench '$b', the host's at $BENCH"
	owned $w "$BENCH" || verdict VOID "the Castle's workbench $BENCH isn't the player's in $w's game ($(field "$(info $w "$BENCH")" owner))"
	at_castle $w "$BENCH"
	dc $w "console player.additem 00004822 1" >/dev/null; dc $w "console player.additem 0001F276 300" >/dev/null
	dc $w "console player.equipitem 00004822" >/dev/null; dc $w "draw on" >/dev/null
	say "set-up: $w at $(pos_of $w), a 10mm and 300 rounds (console additem); its siege: $(dc $w "stages $QUEST" | cut -c1-140)"
done
bench_at "$BENCH"
for w in host vm; do god_on $w; done   # both players survive the waves
if [ -n "$AWAY0" ]; then
	_away() { [ $(($(away settlersPutAway) - AWAY0)) -ge "$AWAY_MIN" ]; }
	wait_for "$SETTLE" _away; got=$(($(away settlersPutAway) - AWAY0)); waits=$(($(away settlersWaits) - WAITS0)); temp=$(($(away settlersTemporary) - TEMP0))
	shared=$(rsince vm quest | grep -cE 'Spawns: sharing [0-9A-F]{8}')
	say "[garrison] before the fight the VM put away $got of its own defenders ($waits looks found one busy, $temp temporary), and shared $shared"
	[ "$waits" = 0 ] || verdict VOID "a defender of the VM's was in a fight before the siege's ($waits looks): the Castle wasn't calm"
	[ "$got" -ge "$AWAY_MIN" ] && [ "$temp" = 0 ] && [ "$shared" = 0 ] ||
		verdict YES "the friend's own garrison stands beside the host's before the fight: $got put away (at least $AWAY_MIN wanted), $temp temporary, $shared shared"
fi
BAD=""
rmark host run; rmark vm run

# 2. the host's fight begins; the VM's held, the host's attackers reach it
say "the host's fight begins: console setstage $QUEST 150 on the host (standing for its timer)"
dc host "console setstage $QUEST 150" >/dev/null
_held() { [ "$(field "$(siege_entry vm)" held)" = true ]; }   # its hold can come before the fight, as soon as the host's run is booked
scene_live "the VM's game holds its own siege for the host's" "$SETTLE" _held
done_has vm 150 || BAD="$BAD the VM's 150 isn't done though held;"
[ "$(count_since vm run 'began before the host.s word')" = 0 ] || BAD="$BAD the VM's own fight began;"
_wave() { [ -n "$(reach vm $NEAR)" ]; }
scene_live "the first wave is near the workbench in the VM's game" 240 _wave
say "[wave] vm: $(seen vm | head -3 | cut -c1-110 | paste -sd'|' -)"
_shown() { [ "$(marker)" = shown ]; }
wait_for "$SETTLE" _shown || BAD="$BAD the VM's defend marker isn't shown $SETTLE s after the wave came;"
say "[wave] host: $(dc host 'net status' | grep -oE 'attacks: [^|]*' | cut -c1-200)"
say "[wave] vm: $(dc vm 'net status' | grep -oE 'attacks: [^|]*' | cut -c1-200)"

# 3. the marker beside the attackers, look by look
wrong=0; EMPTY_AT=""; empties=0; seen_hidden=0; late=0
look() {
	local m near far; near=$(reach vm $NEAR | wc -l); far=$(reach vm $FAR | wc -l); m=$(marker)
	if [ "$near" -gt 0 ]; then
		EMPTY_AT=""
		if [ "$m" != shown ]; then wrong=$((wrong + 1)); else wrong=0; fi
		[ $wrong = 2 ] && { say "[marker] $m with $near attackers near"; BAD="$BAD the defend marker is $m while $near attackers are at the Castle;"; }
	elif [ "$far" = 0 ]; then
		wrong=0
		[ -n "$EMPTY_AT" ] || { EMPTY_AT=$SECONDS; empties=$((empties + 1)); }
		if [ "$m" = hidden ]; then seen_hidden=1
		elif [ $((SECONDS - EMPTY_AT)) -gt 15 ] && [ $late = 0 ]; then late=1; BAD="$BAD the defend marker is still $m $((SECONDS - EMPTY_AT)) s after the last attacker;"; fi
	fi
}
kills=0; shot=0; end=$((SECONDS + LOOK))
while [ $SECONDS -lt $end ]; do
	look
	target=$(seen vm | grep ' los=true ' | head -1 | cut -c1-8)
	if [ -n "$target" ] && [ $shot -lt "$SHOTS" ]; then
		shot=$((shot + 1)); dc vm "turnto $target 300 aim" >/dev/null; sleep 0.5; dc vm "click 80" >/dev/null; sleep 1.2
		if dead vm "$target"; then kills=$((kills + 1)); say "[wave] the VM killed the attacker $target"; fi
	fi
	sleep 1
done
first=$(count_since vm run "objective 30 is shown")
[ "$first" = 1 ] || [ $empties -gt 0 ] || BAD="$BAD the marker was shown $first times in the first $LOOK s, the attackers there all along;"
say "[wave] $LOOK s: the VM's player killed $kills of the attackers in $shot shots, the marker shown $first time(s), $empties look(s) with nobody left"
say "the waves: each attacker killed as it comes (console kill on the host), until the marker is seen hidden with nobody left"
end=$((SECONDS + 180))
while [ $SECONDS -lt $end ] && [ $seen_hidden = 0 ] && [ $late = 0 ] && ! done_has host 200; do
	for a in $(seen host | cut -c1-8); do dc host "console $a.kill" >/dev/null; done
	look; sleep 1
done
hidden=$(count_since vm run "objective 30 at .* is hidden")
[ "$hidden" -le $empties ] || BAD="$BAD the marker was hidden $hidden times, the Castle seen empty $empties times;"
[ $seen_hidden = 1 ] || say "note: the marker was never seen hidden with nobody left (each wave followed the last at once, or the fight ended): that check isn't judged"
say "[marker] shown $(count_since vm run 'objective 30 is shown') time(s), hidden $hidden, the Castle seen empty $empties time(s)"

# 4. the end stage once in each game
say "the rest of the wave: console setstage $QUEST 200 on the host (standing for DoBattleEnd)"
dc host "console setstage $QUEST 200" >/dev/null
_vm_end() { done_has vm 200; }
wait_for "$SETTLE" _vm_end || BAD="$BAD the VM's 200 wasn't set within $SETTLE s of the host's;"
sleep "$SETTLE"
hr=$(count_since host run "our attack $QUEST .* phase 2")
ve=$(count_since vm run "sets stage 200 \(its end, once\)")
[ "$hr" = 1 ] || BAD="$BAD the host reported its 200 $hr times;"
[ "$ve" = 1 ] || BAD="$BAD the VM set its 200 $ve times;"
done_has host 200 || BAD="$BAD the host's 200 isn't done;"
[ "$(count_since vm run 'began before the host.s word')" = 0 ] || BAD="$BAD the VM's own fight began;"
say "end: host 200 reported $hr time(s); the VM set its 200 $ve time(s); host $(dc host "stages $QUEST" | cut -c1-120); vm $(dc vm "stages $QUEST" | cut -c1-120)"

# 5. the Castle stays owned in both
for w in host vm; do owned $w "$BENCH" || BAD="$BAD the Castle's workbench isn't the player's in $w's game after ($(field "$(info $w "$BENCH")" owner));"; done
rsince vm run | grep -E 'SettlementAttacks:' | tail -12 | sed 's/^/  vm| /' | tee -a "$REPRO_OUT/run.log"
rkeep host castle-siege; rkeep vm castle-siege
[ -n "$BAD" ] && verdict YES "the Castle's siege isn't one in both games:$BAD"
verdict NO "one garrison and one set of waves (the host's), the VM's siege held; the defend marker there as long as the attackers; the end stage once in each game; the Castle owned in both"
