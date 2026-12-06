#!/bin/bash
# encounter-same-spot.sh <step>: two games' runs of the SAME encounter at one trigger end as one run that both games show
# (src/game/Encounters.h, specs/tla/EncounterRuns.tla; the 4-player paths of #835). The same encounter quest is started at one
# RE trigger in both games by their consoles (dev `radiantstart`: the story manager's event at the trigger, what crossing it
# does; set-up, said so), in an order and a scene each step sets:
#   talk     the host's run first; the VM's player is in a conversation (E on a trader held and moved beside it by console, and
#            the AI's detection of it off, set-up; 2500 u from the trigger, as a fight beside a talk ends it) as its own
#            run starts, and stays in it TALK s, past the stop window (finding 2). Up to 0.29.3 the stop is held by the talk and,
#            past the window, never comes: both runs stand.
#   fight    both runs started in the same moment (dcfast both), both players' god mode off, the host's gunfire on the actors (dev
#            click, injected fire is fine for combat) (finding 4: a later run whose actors hurt its player first never gave way).
#   save     the VM quick saves with its run under way (a real F5) and its console loads a save from before it (S0); the host's
#            run starts; the VM quick loads (a real F9; a console load here once crashed the game): its run comes back settled
#            beside the host's earlier one (finding 10). Rig saves only (f4mpenc0 and a quick save).
#   rejoin   the VM's run first, its player hurt by it (god off); the VM's link dropped (dev `net drop`: the session ends and is
#            tried again in about 5 s); the host's run starts while it is out; the VM rejoins (finding 9, the same encounter).
# The scene: both games at ENC_CELL (console coc) and placed by console NEAR u from ENC_TRIGGER (set-up, said so); the quest
# is ENC_QUEST (REAssaultSC02 by default, an assault every game can start there). Before each step both games' consoles stop
# the quest, and both coc away and back, so no actor of an earlier run stands there.
# Read from both plugin logs since the step's mark: each game's "Encounters: our <quest> ... is stopped" (its run gave way) and
# the copies of the friend's actors it names (copies_n), and from both consoles whether the quest still runs.
# On a LAN the fight step's later run hears the earlier one in the frame it starts, before any of its actors can strike, so
# it gives way there on 0.29.3 too: it shows the normal path (one run, copies placed), not finding 4.
# REPRO: YES when both runs stand at the end (neither game's stopped, each still runs the quest): the bug. NO when exactly one
# game's run gave way and that game placed copies of the other's actors. VOID when the scene was not reached (a run never
# started, the talk never opened, the VM never rejoined, a load never finished).
# Usage: bash tools/rig/repro/encounter-same-spot.sh talk|fight|save|rejoin   (rig.lock held, both games joined)
cd "$(dirname "$0")" || exit 2
STEP=${1:-}; REPRO_NAME="encounter-same-spot-$STEP"
. ./lib.sh
case "$STEP" in talk|fight|save|rejoin) ;; *) verdict VOID "usage: encounter-same-spot.sh talk|fight|save|rejoin" ;; esac
ENC_CELL=${ENC_CELL:-CorvegaAssemblyPlantExt03}; ENC_TRIGGER=${ENC_TRIGGER:-00187334}; ENC_QUEST=${ENC_QUEST:-0002672B}
NEAR=${NEAR:-400}; case "$STEP" in save | talk) NEAR=${FAR_NEAR:-2500} ;; esac;   # talk: a fight beside a conversation ends it (4 s at 400 u, 2026-12-05)
 TALK=${TALK:-32}; SETTLE=${SETTLE:-20}; TALKER=${TALKER:-000DC939}   # Trashcan Carla: a trader, whose conversation opens anywhere (Codsworth's opens at home only)
S0=f4mpenc0; S1=f4mpenc1
run_cap 900
need_session

log_of() { rsince "$1" step; }
quest_runs() { dc "$1" "quests edid:$(dc "$1" "edid $ENC_QUEST" | sed -nE "s/^'([^']*)'.*/\1/p")" | tr ';' '\n' | grep -E "^ ?$ENC_QUEST " | grep -q 'running=true'; }
stopped_n() { grep -cE "Encounters: our $ENC_QUEST '[^']*' is stopped" <<<"$1"; }
shared_n() { grep -cE "Spawns: sharing [0-9A-F]{8} .* our encounter $ENC_QUEST " <<<"$1"; }
# copies_n: the friends' spawns this game shows a copy of, from its placed lines and, past their log cap (a game up a while
# stops logging them), the copies its CopyWatch and NpcSync lines name ("our copy X (spawn Y)")
copies_n() { { grep -oE "as our copy of player [0-9]+'s [0-9A-F]{8}" <<<"$1" | grep -oE '[0-9A-F]{8}$'; grep -oE "our copy [0-9A-F]{8} \(spawn [0-9A-F]{8}\)" <<<"$1" | grep -oE 'spawn [0-9A-F]{8}' | cut -c7-; } | sort -u | wc -l; }
withheld_n() { grep -ciE "ours stands for it|no copy is placed" <<<"$1"; }
start_run() { say "$1's console starts $ENC_QUEST at $ENC_TRIGGER (radiantstart, set-up): $(dc "$1" "radiantstart $ENC_QUEST $ENC_TRIGGER" | cut -c1-120)"; }
joined() { dc vm 'net status' | grep -q 'status=joined'; }
# bring_talker: the talker moved to the VM's player in the game that runs it (a copy elsewhere is put back where its runner has
# it): the host's console moves it to the VM's stand-in there, the VM's to its player
bring_talker() {
	local o p; o=$(field "$(dc vm "ghosts $TALKER")" owner)
	if [ "$o" = 1 ]; then p=$(dc host 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2); dc host "console $TALKER.moveto $p" >/dev/null
	else dc vm "console $TALKER.moveto player" >/dev/null; fi
	sleep 0.5   # E at once: the talker walks off after its own package
}
# every encounter of these kinds running in a game (dev `quests edid:`, 25 a call): a run an earlier load or roll left there
running_res() {
	local id e
	for id in $({ dc "$1" "quests running:6" | tr ';' '\n' | grep -oE '^ ?[0-9A-F]{8}'; for e in REAssault REChokepoint RECamp REScene REObject RETravel RECheckpoint; do dc "$1" "quests edid:$e" | tr ';' '\n' | grep -E ' running=true( |$)' | grep -oE '^ ?[0-9A-F]{8}'; done; } | tr -d ' ' | sort -u); do
		e=$(dc "$1" "edid $id" | sed -nE "s/^'([^']*)'.*/\1/p")
		[[ $e =~ ^(DLC0[0-9])?RE(Assault|Chokepoint|Camp|Scene|Object|Travel|Checkpoint) ]] && echo "$id"
	done
}

# ---- set-up: a clean spot --------------------------------------------------------------------------------------------------------
place_near() {
	local f tx ty tz
	f=$(dc host "refinfo $ENC_TRIGGER"); tx=$(field "$f" x); ty=$(field "$f" y); tz=$(field "$f" z)
	is_int "${tx%.*}" || verdict VOID "the trigger $ENC_TRIGGER could not be read in the host's game: '$(cut -c1-120 <<<"$f")'"
	place host "$(awk -v a="$tx" -v n="$NEAR" 'BEGIN{printf "%d", a + n}')" "${ty%.*}" "$(awk -v a="$tz" 'BEGIN{printf "%d", a + 300}')" 270
	place vm "$(awk -v a="$tx" -v n="$NEAR" 'BEGIN{printf "%d", a + n}')" "$(awk -v a="$ty" 'BEGIN{printf "%d", a + 80}')" "$(awk -v a="$tz" 'BEGIN{printf "%d", a + 300}')" 270
	sleep 5
}
say "set-up: both games' consoles stop $ENC_QUEST and every other encounter running there, both coc to SanctuaryExt and back to $ENC_CELL, both placed by console $NEAR u from $ENC_TRIGGER"
for w in host vm; do for q in $ENC_QUEST $(running_res "$w"); do dc "$w" "console stopquest $q" >/dev/null; done; dc "$w" 'god on' >/dev/null; done
enter_both SanctuaryExt 14; sleep 6; enter_both "$ENC_CELL" 14; sleep 4
place_near
sleep 6   # an encounter the trigger rolled as the players came is stopped too
for w in host vm; do for q in $(running_res "$w"); do say "set-up: the $w's encounter $q, rolled as its player came, stopped by its console"; dc "$w" "console stopquest $q" >/dev/null; done; done
sleep 3
quest_off() { ! quest_runs "$1" && return 0; dc "$1" "console stopquest $ENC_QUEST" >/dev/null; sleep 2; ! quest_runs "$1"; }
for w in host vm; do wait_for 20 quest_off "$w" || verdict VOID "$w still runs $ENC_QUEST after its console stopped it"; done
on_end dc host 'god on'
on_end dc vm 'god on'
rmark host step; rmark vm step

# ---- the step ----------------------------------------------------------------------------------------------------------------------
case "$STEP" in
talk)
	# The conversation first: an NPC near a fight runs off to it (Codsworth did, 2026-12-05), so the runs start once it holds him.
	say "set-up: $TALKER held (setrestrained) and moved to the VM's player by the console of the game that runs it (moveto); the VM's player walks to it (real movement) and presses E"
	# Held where the moveto puts her (setrestrained, set-up): she walks off after her own package before the E otherwise
	for w in host vm; do dc "$w" "console $TALKER.setrestrained 1" >/dev/null; on_end dc "$w" "console $TALKER.setrestrained 0"; done
	# Feral ghouls an earlier roll left alive here attack the talker (she ran and fell to 20 health, 2026-12-05): killed first
	# by console in both games (set-up), every living spawned actor (FF) within 6000 u but the players' stand-ins.
	for w in host vm; do
		si=$(dc "$w" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | cut -d= -f2 | paste -sd'|')
		for r in $(dc "$w" "actors 6000" | grep -oE "FF[0-9A-F]{6} '[^']*' dead=false" | cut -c1-8 | grep -vE "^(${si:-none})$"); do dc "$w" "console $r.kill" >/dev/null; done
	done
	for w in host vm; do dc "$w" "console $TALKER.stopcombat" >/dev/null; dc "$w" "console $TALKER.restoreav health 500" >/dev/null; done
	sleep 2
	for i in 1 2 3 4 5; do
		bring_talker
		for k in 1 2 3; do   # an E on her can open nothing (a line of her own under way); the next one does (2026-12-05)
			rwalk vm "$TALKER" 60 0.5; rpress_e vm "$TALKER"; sleep 2; menu_open vm DialogueMenu && break 2
		done
	done
	menu_open vm DialogueMenu || verdict VOID "the VM's player could not open a conversation with $TALKER (crosshair: $ROLLOVER, $PRESS_DIST u; walk: $WALKED)"
	say "the VM's player is in a conversation with $TALKER (E, a real key)"
	# The run's mutants found the VM's player in the conversation 2500 u off and hit it (the talk ended, and the hurt run stood
	# for that instead, 2026-12-05): the VM's AI does not see its player while it talks (console tdetect, set-up)
	say "set-up: the VM's AI does not detect its player during the talk (console tdetect)"
	dc vm 'console tdetect' >/dev/null; on_end dc vm 'console tdetect'
	T0=$SECONDS
	start_run host
	sleep 4
	start_run vm
	open=0
	while [ $((SECONDS - T0)) -lt "$TALK" ]; do sleep 2; menu_open vm DialogueMenu && open=$((open + 2)); done
	say "the conversation was open about $open of $TALK s; it is closed now (Tab, then dev 'dialogue reset' when it stays)"
	[ "$open" -ge 18 ] || verdict VOID "the conversation closed early (open about $open s): the window was not talked through"
	rkey vm "$VK_TAB" 100; sleep 1.5
	for n in 1 2 3; do menu_open vm DialogueMenu || break; dc vm "dialogue reset" >/dev/null; sleep 3; done
	;;
fight)
	for w in host vm; do dc "$w" 'console player.modav health 2000' >/dev/null; dc "$w" 'god off' >/dev/null; done
	on_end dc host 'console player.modav health -2000'
	on_end dc vm 'console player.modav health -2000'
	say "both games' consoles start $ENC_QUEST at $ENC_TRIGGER in the same moment (radiantstart through dcfast both, set-up); both players' god mode off"
	bash "$RIG/dcfast.sh" both "radiantstart $ENC_QUEST $ENC_TRIGGER" 2>&1 | tail -2 | cut -c1-140 | while read -r l; do say "  $l"; done
	sleep 3
	A=$(sed -nE "s/.*Spawns: sharing ([0-9A-F]{8}) .* our encounter $ENC_QUEST .*/\1/p" < <(rsince host step) | head -1)
	[ -n "$A" ] && { say "the host fires at its actor $A (dev turnto and click: injected gunfire)"; for i in 1 2 3 4; do dc host "turnto $A 300 12" >/dev/null; sleep 0.4; dc host "click 200" >/dev/null; sleep 1; done; }
	sleep 12
	;;
save)
	say "set-up: the VM's console saves $S0 (no run there yet)"
	dc vm "console save $S0" >/dev/null; sleep 6
	start_run vm
	sleep 6
	say "set-up: the VM's player quick saves (a real F5: its run under way) and its console loads $S0 (before it)"
	rkey vm 0x74 80; sleep 6
	dc vm "console load $S0" >/dev/null; sleep 12; wait_ingame vm 60 || verdict VOID "the VM never came back from loading $S0"
	wait_for 60 joined || verdict VOID "the VM's session did not come back after loading $S0"
	sleep 6; quest_runs vm && say "note: the VM still runs $ENC_QUEST after loading $S0"
	start_run host
	sleep 6
	rmark vm load
	say "the VM's player quick loads (a real F9: the quick save made with its run under way), beside the host's earlier run"
	rkey vm 0x78 80; sleep 12; wait_ingame vm 60 || verdict VOID "the VM never came back from its quick load"
	wait_for 60 joined || verdict VOID "the VM's session did not come back after its quick load"
	;;
rejoin)
	dc vm 'console player.modav health 2000' >/dev/null; dc vm 'god off' >/dev/null
	on_end dc vm 'console player.modav health -2000'
	start_run vm
	sleep "${AHEAD:-20}"
	say "the VM's link is dropped (dev 'net drop': its session ends and is tried again in about 5 s)"
	dc vm 'net drop' >/dev/null
	start_run host
	wait_for 60 joined || verdict VOID "the VM did not rejoin within 60 s of the drop"
	say "the VM rejoined"
	;;
esac

say "waiting $SETTLE s for the games to settle"
sleep "$SETTLE"
HL=$(log_of host); VL=$(log_of vm)
printf '%s\n' "$HL" > "$REPRO_OUT/step-host.log"; printf '%s\n' "$VL" > "$REPRO_OUT/step-vm.log"
hs=$(stopped_n "$HL"); vs=$(stopped_n "$VL"); hc=$(copies_n "$HL"); vc=$(copies_n "$VL")
hr=no; quest_runs host && hr=yes; vr=no; quest_runs vm && vr=yes
say "host: shared $(shared_n "$HL") actors of its run, its run stopped $hs time(s), placed $hc copies, copies withheld $(withheld_n "$HL"), runs $ENC_QUEST now: $hr"
say "vm:   shared $(shared_n "$VL") actors of its run, its run stopped $vs time(s), placed $vc copies, copies withheld $(withheld_n "$VL"), runs $ENC_QUEST now: $vr"
for w in host vm; do grep -E "Encounters: our $ENC_QUEST '[^']*' (is stopped|hurt|stands)|EncounterRuns: .*$ENC_QUEST" "$REPRO_OUT/step-$w.log" | tail -3 | cut -c1-260 | while read -r l; do say "  $w: $l"; done; done
OTHER=$(cat "$REPRO_OUT/step-host.log" "$REPRO_OUT/step-vm.log" | sed -nE "s/.*(our encounter|player [0-9]+'s encounter) ([0-9A-F]{8}) .*/\2/p" | grep -v "^$ENC_QUEST$" | sort -u | paste -sd, -)
[ -z "$OTHER" ] || verdict VOID "another encounter ($OTHER) rolled at the spot in the step: not the scene meant"
[ "$(shared_n "$HL")" -gt 0 ] || [ "$STEP" = save ] || verdict VOID "the host's run never shared an actor: no run there"
[ "$(shared_n "$VL")" -gt 0 ] || verdict VOID "the VM's run never shared an actor: no run there"
if [ "$hs" -eq 0 ] && [ "$vs" -eq 0 ]; then
	verdict YES "both games' runs of $ENC_QUEST stand at the spot (neither gave way; host runs it: $hr, vm: $vr)"
fi
if [ "$((hs + vs))" -ge 1 ] && { [ "$hs" -eq 0 ] || [ "$vs" -eq 0 ]; }; then
	g=host; c=$hc; [ "$vs" -gt 0 ] && { g=vm; c=$vc; }
	[ "$c" -gt 0 ] && verdict NO "one run: the $g's gave way and it placed $c copies of the other's actors"
	verdict YES "the $g's run gave way but it placed no copy of the other's actors: its player sees none"
fi
verdict YES "both games' runs gave way (host $hs, vm $vs): the spot may be empty"
