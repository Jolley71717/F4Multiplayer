#!/bin/bash
# hits.sh
#
# Health agreement between the two games (docs/HEALTH-SYNC.md: hits on a friend's enemy are numbered, answered, refused,
# rewound). Each player shoots NPCs the OTHER game runs, and what the two games say of each one's health is compared.
#
#   set up      Corvega's own raiders (the same form ID in both games). Who runs them is whoever entered the cell first, so
#               the check runs twice: the host enters first and the VM shoots, then the VM enters first and the host shoots.
#               Four raiders that both games say the runner runs are moved near the shooter (NPCs are moved, never the
#               players: they turn with turnto and fire real clicks) and held still in BOTH games, with their throwables taken
#               away in both (hold_both), each at a spot neither player stands in the other's line of fire to (spot_for). A
#               legendary raider is never a target (it mutates, heals, when hurt). Each player has a gun AND its ammo (counted
#               before shooting).
#               Both games leave Corvega before the preflight (leave_early), so the cell has been out of memory for at least
#               HITS_RESET_AWAY s when the first phase resets its interior (console pcb and resetinterior, set-up); the raiders
#               both phases can use are counted (pool_check). Too few for spares (the raiders earlier runs killed stay dead for the
#               session: its dead list is kept in the session file): both leave again, wait, reset again and enter with the host
#               first (pool_reset_again; a HEAL when that brought some back). Still too few stops the run (RIG). Raiders are never
#               raised by the console (resurrect): one raised in place crashed the host's game as it entered again (2026-12-03,
#               the engine's movement set-up of the raised raider).
#   what a hit does (HEALTH-SYNC.md, NpcClaims.h, Server.cpp handleHealth): a hit on a raider another game runs asks to take it
#               over (a claim, ahead of the damage on the same ordered connection). The server grants it unless the runner hit
#               it within its takeover cooldown (5 s); granted, the damage that follows is answered by the SERVER "you run it"
#               (the shooter's copyAnswers rises, nothing is given back, the runner's damageAnswered does not move). Refused,
#               the damage goes to the runner, which takes it off and answers it "applied" (the runner's damageAnswered rises).
#   copy hits   (round, round2) one shot at a raider nobody has hit: the takeover path. Health fell in both games and agrees,
#               the shooter now runs it in both games, its copyAnswers rose and copyAnswers' refunds did not.
#   pause       the runner shoots its raider (keeping it: its claim starts the cooldown), opens the pause menu, and the other
#               player shoots it at once (one pair_shot): the damage goes to the runner's game while it is in a menu (0.10.1: held and applied,
#               not lost). Health agrees after the menu closes, the runner still runs it in both games, and its damageAnswered
#               rose. It runs last: a menu open past 5 s hands the runner's NPCs to friends (PauseHandOff), the other targets too.
#               A pair whose shooter's shot never reached the raider (its copyHits did not rise), that came late, or whose menu
#               stayed open past T_MENU_MS tests nothing: it is fired again (up to 4 tries), and is a set-up fault if no try does.
#   kill        (before pause) runner and shooter fire in pairs (pair_shot: both aim, then the runner clicks and the shooter
#               within T_PAIR_GAP_MS, well inside the 5 s cooldown, so the runner keeps the raider and the shooter's hits go to it as
#               damage) until it dies: dead in both games, and the runner's damageAnswered rose.
#   before both the raider is checked alive, the runner's and at full health (restored if a fight hurt it: fresh_target), and
#               both players' shots must reach it (prove_lines: one of the runner's own, then the shooter's in a pair); a spot where
#               one does not is left for another (re_place), up to 3. No spot, or no fresh target, is a set-up fault and skips the
#               step. A kill whose raider the shooter takes over mid-way FAILS as that, not as missing damage. A raider its own
#               runner misses at 2 spots is dropped for the run and a spare takes its role; each miss, the runner's or the
#               shooter's, writes what both games say of the raider to targets.txt (miss_info), and a raider that is a ghost in
#               the game whose shot missed it FAILS as the mod's (a shooter's copy: if it still is one 3 s later; a copy is a
#               ghost by design while a friend's explosion goes off).
#   set-up faults  A step whose set-up could not be made was not run, and nothing of the mod was judged: too few raiders at a
#               clear spot, a target killed in both games or hurt before its step, a line of fire blocked at every spot, pairs
#               that came late on hitching games. Those are rig faults (RIG, "rig fault (setup)": assert.sh setup_fault, said
#               at each such place, never told by a check's name), not FAILs: a run with one and no FAIL ends VERDICT: RIG
#               (its steps were not made: run it again), with a non-zero exit.
#               What stays a FAIL: the games disagreeing (a target dead in one game only; too few targets when the games
#               disagreed on a raider's death, runner, health or place: "precondition:"), a target its runner's game says
#               another player runs before its step, a takeover inside the cooldown, a hit on a copy that was lost, a ghost.
#               And a shooter none of whose shots reached a copy in the whole run, while the runners' own shots landed, is
#               not a blocked line at every spot: its "the shooter's shot reaches" set-up faults are FAILs again at the end
#               (shot_fault, shot_faults_stand).
#   aim         every shot aims at the middle of the raider's 3D (turnto ... aim: its bound's centre, from the eye), not at a
#               standing raider's chest; a prove shot's second try uses the old pitch.
#   lines       The lobby's display cars, counter, rope stands and machines stand in some lines of fire (spot_for knows only of
#               bodies and the spots a prop was found on, hitslib.sh): a raider put into one is moved on (placed_ok), and every step proves its shots reach the raider before it
#               counts anything. A copy hit's shot is its own proof: one that meets something else changes nothing in either game
#               (no hit: no claim, no damage), so the raider is moved and shot again, or replaced by a spare, up to 3 tries; then
#               it is a set-up fault, naming the blocked line, and the step is not run. Each try is in targets.txt. A shot that hurt
#               the copy in the shooter's game, with no hit counted and no damage passed on, reached it: it FAILS as the mod's,
#               never retried.
#   end         no living NPC's health rose in a copy alone (a heal-back: the 0.10.1 bug); copyOwed = 0 on both games;
#               copyUnseen, the session's ignored hits and copyLost unchanged; give-backs and real heals are reported.
#   Targets must be alive in both games when the shooting starts (a raider the session has dead can read alive in `actors`).
#   A click that fires nothing (the game's own shots counter did not rise) FAILS once per game: its misses are not the mod's.
#   A step whose shot did not land (health unchanged in both games) is inconclusive and FAILS; the spots and positions are in
#   targets.txt. Health is the current value (hp=), never the base. damageHeld is not asserted: a menu does not hold damage
#   (WorldSync::InWorld is false only on a loading screen), so it moves only for a runner on a loading screen or an NPC not
#   loaded there (tests/DamageHoldTests.cpp).
#
#   Preflight: both machines run the same DLL, and with CHECK_DLL=<the F4Multiplayer.dll built for the run, or its md5> the one
#   given (dll_preflight in steps.sh; a mismatch stops the run). Each game's click must fire and its keys move its player, after
#   leftover menus are closed, the level-up prompt of a fresh game is waited out and the window is in front and on a screen (a
#   game minimised during its first load stays parked off every screen; the dev channel moves it back), and the host's cursor
#   is put on a point of its game no other window covers (assert.sh click_spot: a window kept on top takes the clicks; a game
#   covered or off every screen gets no click at all, a rig-broken input failure naming the covering window's process). A host
#   click that still fires nothing with all that is a dead mouse: the host's game is restarted once and both rejoin. Input that
#   still does nothing twice stops the run (assert.sh: rig_input_ready). rig.sh join loads each game with its window in front, and restarts
#   a game whose player does not move on a real key after its load: about one fresh game in three comes out of its first load
#   with its player's input dead for good (keys reach the game, the player never moves), a cause not found yet.
#
# Exit code = failed checks + set-up faults (steps never made) + rig faults not healed. About 11 minutes (two cell entries of about a minute each). Needs both games joined and the rig held (see guard.sh).
. "$(dirname "${BASH_SOURCE[0]}")/assert.sh"
. "$RIG/steps.sh"
. "$RIG/crashlib.sh"
. "$RIG/guard.sh"
. "$RIG/hitslib.sh"   # spot_for, LOBBY_BLOCKED, LOBBY_PROPS (bash hitslib.sh selftest)

while [ $# -gt 0 ]; do case "$1" in *) echo "unknown option $1"; exit 2;; esac; done
rig_guard || exit 2
a_init hits; tunnel
trap a_interrupted INT TERM
trap put_back EXIT   # an exit part-way (interrupt, circuit breaker) still lets the raiders go and puts their health back
SERIES=$A_OUT/hp-series.txt; : > "$SERIES"
# setup_fault <check name> <reason> (assert.sh): a step's set-up could not be made (see "set-up faults" above): the step was
# not run and nothing of the mod was judged. A rig fault (signal setup), under the name its PASS has: the summary lists it as
# a check the rig never made (VERDICT: RIG unless a FAIL says more), and it never trips the circuit breaker (a lobby with no
# clear spot for one raider does not make the other steps' results worthless).
# shot_fault, shot_faults_stand (hitslib.sh): a shooter's shot that reached its target at no spot is a set-up fault, and a FAIL
# again when no shot of that shooter's reached a copy in the whole run while the runners' own shots landed.
# setup_le <check name> <got> <most> <what a larger one means>: a timing of the run's own (the gap between two clicks, how long a
# menu stayed open): a PASS within the limit, a set-up fault past it
setup_le() { if is_num "$2" && [ "$2" -le "$3" ]; then pass "$1" "$2 (at most $3)"; else setup_fault "$1" "$2, want at most $3 ($4)"; fi; }

# --- targets: "<owner>:<ref in the owner's game>:<ref in the other game>:<role>" -----------------------------------------------------
declare -a TG; declare -A MYID FLIPPED
other_of() { [ "$1" = host ] && echo vm || echo host; }
# one refinfo call: current health (hp=, not baseHp), who runs the NPC (owner=, a player number) and whether it is dead
rinfo() { dc "$1" "refinfo $2"; }
hpv() { field "$(rinfo "$1" "$2")" hp; }
runner() { field "$(rinfo "$1" "$2")" owner; }
deadv() { field "$(rinfo "$1" "$2")" dead; }
# legendary <runner> <ref>: either game's roll for the raider (dev `rolls show`) made it legendary. A legendary raider mutates
# (heals to full) when hurt, so a step's health numbers and a kill's shot count are not what the step meant: never a target.
# Corvega's raiders are leveled (LvlRaider_Male, LvlRaiderAuto, LvlRaiderBoltAction), so which one rolls legendary changes.
legendary() { local g; for g in "$1" "$(other_of "$1")"; do [ "$(field "$(dc "$g" "rolls show $2")" legendary)" = true ] && return 0; done; return 1; }
# hold_both <ref>: a placed raider held still in BOTH games (setrestrained 1) and its throwables taken in both (console
# removeitem of what it holds at the grenade slot, equip index 2: dev `equipped` held:, read up to 3 times as the next stack is
# equipped). Up to 2026-12-03 only its runner's game held it: a copy hit hands the raider to the shooter's game, where nothing
# held it, and in the 6 s before the step's own hold there it threw a grenade twice in one run (02:49:02, 02:50:37), which
# killed that phase's kill and pause targets and a round target before their steps (rig faults, the steps not run). Each game's
# hold and throwables are its own (a console setting, an item taken): what a step reads of the raider is unchanged. put_back
# lets it go in both; the throwables come back with the cell's reset. HITS_DISARM=0 leaves the throwables.
HITS_DISARM=${HITS_DISARM:-1}
declare -A DISARMED HELD_BOTH
hold_both() {
	local a=$1 g k f x out=""
	for g in host vm; do dc $g "console $a.setrestrained 1" >/dev/null; done
	case " ${HELD[*]} " in *" $a "*) ;; *) HELD+=("$a");; esac; HELD_BOTH[$a]=1
	[ "$HITS_DISARM" = 0 ] || [ -n "${DISARMED[$a]}" ] && return 0
	DISARMED[$a]=1
	for g in host vm; do
		for k in 1 2 3; do
			f=$(dc $g "equipped $a" | grep -oE '[0-9A-F]{8}@2([( ]|$)' | cut -c1-8 | sort -u)
			[ -z "$f" ] && break
			for x in $f; do dc $g "console $a.removeitem $x 100" >/dev/null; out="$out $g:$x"; done
			sleep 0.5
		done
		[ -n "$f" ] && out="$out $g:still-held($(tr '\n' ' ' <<<"$f"))"
	done
	echo "raider $a held in both games${out:+; throwables taken:$out}" >> "$A_OUT/targets.txt"
}
ammo_of() {   # rounds of the 10mm the pistol uses; asked up to 3 times (2026-11-10: a VM hitching under the host's load gave no number once)
	local n i; for i in 1 2 3; do n=$(dc "$1" "count 00000014 0001F276" | grep -oE -- '-?[0-9]+' | tail -1); [ -n "$n" ] && break; sleep 1; done; echo "$n"
}
# Corvega's own raiders, the same form ID in both games. Who runs them depends on who entered the cell first, so the check goes in
# twice: the host enters first (it runs them, the VM shoots), then the VM enters first (it runs them, the host shoots). One raider
# per step: a takeover or a kill uses it up.
ROLES=(kill pause round round2)   # placed in this order: the two both players shoot get the clearest spots
# enter_with_runner <runner>: both games leave to Sanctuary, then the runner enters Corvega, and 25 s later the other. With
# RESET_POOL set (the first phase), Corvega's interior is reset in both games while they are out of it (reset_pool), once it
# has been out of memory HITS_RESET_AWAY s (counted from LEFT_AT, the leave before the preflight: leave_early).
HITS_AWAY_CELL=${HITS_AWAY_CELL:-SanctuaryExt}
HITS_RESET_AWAY=${HITS_RESET_AWAY:-60}
LEFT_AT=0
leave_corvega() {   # both games coc to HITS_AWAY_CELL; LEFT_AT is when
	bash "$RIG/dcfast.sh" both "console coc $HITS_AWAY_CELL" >/dev/null 2>&1; LEFT_AT=$(date +%s); sleep 15; wait_ingame host 30; wait_ingame vm 30
}
away_long_enough() {   # waits until both games have been out of Corvega HITS_RESET_AWAY s (since LEFT_AT)
	local w=$(( LEFT_AT + HITS_RESET_AWAY - $(date +%s) ))
	[ "$w" -gt 0 ] && { echo "set-up: Corvega has been out of memory $(( $(date +%s) - LEFT_AT )) s; waiting $w s more before its reset (HITS_RESET_AWAY=$HITS_RESET_AWAY)" >> "$A_OUT/targets.txt"; sleep "$w"; }
	return 0
}
# leave_early: before the preflight both games leave Corvega (a run before this one ended in it), so the preflight's minute counts
# towards HITS_RESET_AWAY. 2026-12-03: the second of two runs reset the cell 16 s after leaving it and brought none of the first
# run's 5 dead back; the first, 30 min after the cell was last loaded, brought back 3.
leave_early() { [ -n "$RESET_POOL" ] || return 0; leave_corvega; }
enter_with_runner() {
	local r=$1 o; o=$(other_of "$r")
	if [ -n "$RESET_POOL" ]; then
		RESET_POOL=""
		# both still at HITS_AWAY_CELL since leave_early (a preflight that restarted the host's game left again after its rejoin)
		bash "$RIG/dcfast.sh" both "console coc $HITS_AWAY_CELL" >/dev/null 2>&1; sleep 15; wait_ingame host 30; wait_ingame vm 30
		away_long_enough; reset_pool
	else
		leave_corvega
	fi
	dc "$r" "console coc CorvegaAssemblyPlant01" >/dev/null; sleep 25; wait_ingame "$r" 30
	dc "$o" "console coc CorvegaAssemblyPlant01" >/dev/null; sleep 25; wait_ingame "$o" 30
}
# Corvega's raider pool. Each run kills one raider per phase and takes others over, and the session keeps its deaths: the
# server's dead list is part of the session file, which lives through a rejoin and a restart of both games (a fresh game is
# told the list in its welcome and kills those raiders again), so the pool shrank run after run until a phase found 3
# raiders, want 4 (2026-11-02 to 11-05). Two things bring them back:
#   reset_pool  before the first phase both games purge their cell buffers and reset Corvega's interior (console pcb, then
#               resetinterior, while both are at Sanctuary). resetinterior alone answered ok and brought nobody back in three
#               runs of 2026-11-14 (dead in both games 3, 6, 8): the cell left a moment ago is still in the game's buffer.
#               HITS_PCB=0 leaves the purge out; HITS_RESET=0 skips the early leave, the reset and the count. The reset is made
#               once the cell has been out of memory HITS_RESET_AWAY s (leave_early, away_long_enough).
#   pool_reset_again  when pool_check still finds fewer than HITS_POOL_WANT with raiders dead in both games: both leave again,
#               wait HITS_RESET_AWAY2 s, purge and reset again, and enter with the host first. docs/DESIGN.md "Deaths that end
#               (cell resets)": the host's game loading a session-dead NPC alive is the revival ("WorldSync: <ref> is alive again
#               here (its cell reset)", then the server's "<ref> is alive again in the host's world (its cell reset); no longer
#               dead in the session"), and the VM's game raises its corpse copies of what the host's game now runs (CopyRevive).
#               A joiner's game that offered first would be told they are dead again: so the host enters first here and in phase 1.
#               Up to 2026-12-03 this was pool_raise, a console resurrect of each dead raider in the host's game and both entering
#               again: in 1 of its 3 runs on record the host's game crashed on that entry (Fallout4.exe+1E8FE85, the engine's
#               movement set-up of an actor as the cell loads, MovementControllerNPC::Init; a raised raider among the stack's
#               objects), and the pool could not be read after it. No raider is raised in place any more.
# HITS_POOL_MIN: below it after the second reset the run stops as a rig fault (two phases take 4 each); still under
# HITS_POOL_WANT (with spares) a WARN. Each run kills 2 (one per phase): with the targets held and disarmed in both games
# (hold_both) no others die of the fight.
HITS_RESET=${HITS_RESET:-1}
HITS_PCB=${HITS_PCB:-1}
HITS_POOL_MIN=${HITS_POOL_MIN:-8}
HITS_POOL_WANT=${HITS_POOL_WANT:-10}
RESET_POOL=""; POOL_CHECK=""
reset_pool() {
	local g out
	for g in host vm; do
		[ "$HITS_PCB" = 0 ] || { out=$(dc $g "console pcb"); echo "set-up: $g's game purges its cell buffers (console pcb, from Sanctuary): '$out'" | tee -a "$A_OUT/targets.txt"; }
		out=$(dc $g "console resetinterior CorvegaAssemblyPlant01")
		echo "set-up: $g's game resets Corvega's interior (console resetinterior CorvegaAssemblyPlant01, from Sanctuary): '$out'" | tee -a "$A_OUT/targets.txt"
	done
	sleep 2
}
# pool_count <runner> [when]: Corvega's raiders within 3000 u (either game's actors list), read in both games: POOL is how many
# are alive in both and the runner's in both (what pick_targets can use; it heals hurt ones). The others are listed by what
# is wrong with them, naming the game (P_DEADB, P_DEADH, P_DEADV, and P_WHY, the text of it all), and written to targets.txt.
pool_count() {
	local r=$1 a ih iv dh dv oh ov ids other=""; POOL=0; P_DEADB=""; P_DEADH=""; P_DEADV=""; P_WHY=""
	ids=$( { host 'actors 3000'; vm 'actors 3000'; } | tr ';' '\n' | grep "Raider' dead=" | grep -o "[0-9A-F]\{8\}" | sort -u)
	for a in $ids; do
		ih=$(rinfo host "$a"); iv=$(rinfo vm "$a"); dh=$(field "$ih" dead); dv=$(field "$iv" dead); oh=$(field "$ih" owner); ov=$(field "$iv" owner)
		if [ "$dh" = false ] && [ "$dv" = false ]; then
			if [ "$oh" = "${MYID[$r]}" ] && [ "$ov" = "${MYID[$r]}" ]; then
				if legendary "$r" "$a"; then other="$other $a(legendary)"; else POOL=$((POOL + 1)); fi
			else other="$other $a(runner: host says '$oh', vm '$ov')"; fi
		elif [ "$dh" = true ] && [ "$dv" = true ]; then P_DEADB="$P_DEADB $a"
		elif [ "$dh" = true ] && [ "$dv" = false ]; then P_DEADH="$P_DEADH $a"
		elif [ "$dh" = false ] && [ "$dv" = true ]; then P_DEADV="$P_DEADV $a"
		else other="$other $a(unread: dead host '$dh' vm '$dv')"; fi
	done
	[ -n "$P_DEADB" ] && P_WHY="$P_WHY; dead in both games:$P_DEADB"
	[ -n "$P_DEADH" ] && P_WHY="$P_WHY; dead in the host's game only:$P_DEADH"
	[ -n "$P_DEADV" ] && P_WHY="$P_WHY; dead in the VM's game only:$P_DEADV"
	[ -n "$other" ] && P_WHY="$P_WHY; not usable:$other"
	echo "pool ($r runs${2:+, $2}): $POOL usable of $(wc -w <<<"$ids") raiders${P_WHY}" >> "$A_OUT/targets.txt"
}
# pool_reset_again: both games leave Corvega again, wait HITS_RESET_AWAY2 s, purge and reset it again, and enter with the host
# first (see above). Set-up by the console, of the cell only (no NPC is raised by hand); what the two games then say of the
# raiders is the engine's own reset and the mod's own revival, counted again by pool_check.
HITS_RESET_AWAY2=${HITS_RESET_AWAY2:-90}
POOL_REVIVE_WAIT=${POOL_REVIVE_WAIT:-15}
pool_reset_again() {
	echo "set-up: the pool is short with raiders dead in both games ($P_DEADB): both leave Corvega, wait ${HITS_RESET_AWAY2} s, reset it again and enter with the host first" | tee -a "$A_OUT/targets.txt"
	leave_corvega
	HITS_RESET_AWAY=$HITS_RESET_AWAY2 away_long_enough
	reset_pool
	dc host "console coc CorvegaAssemblyPlant01" >/dev/null; sleep 25; wait_ingame host 30
	dc vm "console coc CorvegaAssemblyPlant01" >/dev/null; sleep 25; wait_ingame vm 30
	sleep "$POOL_REVIVE_WAIT"   # the VM's copies: raised once they have lain dead 3 s with their runner's states heard (CopyRevive)
}
# pool_check <runner>: counts the pool (pool_count). Fewer than HITS_POOL_WANT, with raiders dead in both games or the host's and
# the host the runner (the first phase): the cell is reset once more (pool_reset_again) and the pool counted again (a HEAL line
# if that brought any back). One alive in the host's game and dead in the VM's after that is a session revival the copy did not
# follow (DESIGN.md: the host's game brings it back for everyone): a WARN naming them, to be looked into as the mod's. 0: enough
# for both phases; 1: the run is stopped (a rig fault: neither reset brought them back).
pool_check() {
	local r=$1 again="" was="" was_n=0 rw="" rf=""
	pool_count "$r"
	if [ "$POOL" -lt "$HITS_POOL_WANT" ] && [ "$r" = host ] && [ -n "$P_DEADB$P_DEADH" ]; then
		[ -n "$P_DEADH" ] && warn "set-up: Corvega's raiders alive in the VM's game are alive in the host's too (after the first reset)" "dead in the host's game only:$P_DEADH (the two games disagree on them: look into it as the mod's)"
		was="$POOL usable${P_WHY}"; was_n=$POOL; pool_reset_again; again=1; pool_count "$r" "after the second reset"
		rw="a second reset and "; rf="the cell was reset a second time after ${HITS_RESET_AWAY2} s away and both entered again, and "
	fi
	[ -n "$P_DEADH" ] && warn "set-up: Corvega's raiders alive in the VM's game are alive in the host's too (after ${rw}both reset the cell)" "dead in the host's game only:$P_DEADH (the two games disagree on them: look into it as the mod's)"
	[ -n "$P_DEADV" ] && warn "set-up: Corvega's raiders alive in the host's game are alive in the VM's too (after ${rw}both reset the cell)" "dead in the VM's game only:$P_DEADV (the host's game revived them for the session; the VM's copies stayed corpses: look into it as the mod's)"
	if [ "$POOL" -lt "$HITS_POOL_MIN" ]; then
		rig_unhealed state "set up: Corvega's raider pool ($r runs): alive in both games and $r's" "$POOL, want $HITS_POOL_MIN (4 per phase)${P_WHY} (${rf}the reset did not bring enough back. A restart of the games does not either: the session file keeps the dead list. Read both plugin logs and the server's for 'alive again' lines, run again after a while away from Corvega, or run with a fresh session)"
		[ -z "$A_RIG_STOPPED" ] && _rig_stop state
		return 1
	fi
	[ -n "$again" ] && [ "$POOL" -gt "$was_n" ] && healed "set-up: Corvega's raider pool ($r runs)" "it was short ($was; want $HITS_POOL_WANT): the cell was reset again after ${HITS_RESET_AWAY2} s away, both entered again with the host first, and the pool is $POOL"
	if [ "$POOL" -lt "$HITS_POOL_WANT" ]; then warn "set-up: Corvega's raider pool ($r runs): spares for both phases" "$POOL alive in both games and $r's, want $HITS_POOL_WANT (4 per phase and spares)${P_WHY}"
	else pass "set-up: Corvega's raider pool ($r runs): alive in both games and $r's" "$POOL"; fi
	return 0
}
# spot_for (hitslib.sh): where a raider may be put, from the two players' positions, the spots taken and the spots to avoid.
# put_at <runner> <ref> <x> <y> <z>: the runner's console moves the NPC there (never a player) and holds it still
put_at() {
	case " ${HELD[*]} " in *" $2 "*) ;; *) HELD+=("$2");; esac
	dc "$1" "console $2.setrestrained 1" >/dev/null
	# its copy, held by an earlier spot's hold_both, let go while it follows the move (held again once placed_ok)
	[ -n "${HELD_BOTH[$2]}" ] && dc "$(other_of "$1")" "console $2.setrestrained 0" >/dev/null
	dc "$1" "console $2.setpos x $3" >/dev/null; dc "$1" "console $2.setpos y $4" >/dev/null; dc "$1" "console $2.setpos z $5" >/dev/null
}
# placed_ok <ref> <x> <y> <z>: the raider stands where it was put, in both games (within 30 u across and 30 u up or down: the
# lobby's west side is a step 16 u up, where raiders stand just where they were put). One put into a prop is pushed out of it
# (2026-11-01: 63 u off and 48 u up at one spot, 43 u off at another): the spot is not used. Prints what was read, for targets.txt,
# with "[off]" after the game it stood elsewhere in.
placed_ok() {
	local g i bad=0 out=""
	for g in host vm; do
		i=$(rinfo $g "$1")
		out="$out $g=($(field "$i" x),$(field "$i" y),$(field "$i" z))"
		awk -v x="$(field "$i" x)" -v y="$(field "$i" y)" -v z="$(field "$i" z)" -v px="$2" -v py="$3" -v pz="$4" \
			'BEGIN{ if (x == "" || z == "") exit 1; dz = z - pz; if (dz < 0) dz = -dz; exit !(sqrt((x - px) ^ 2 + (y - py) ^ 2) <= 30 && dz <= 30) }' || { bad=1; out="$out[off]"; }
	done
	echo "$out"; return $bad
}
# Where the phase's targets stand: SPOT[<ref>]="x,y" for each raider placed; AVOID the spots found bad, kept for the whole run
# (the players stand within 15 u of where they stood the phase before; the killed raider's body is added) (a raider pushed off,
# hurt or killed there, or a line that the shots proved blocked). PS_PH and PO_PH are the shooter's and the runner's pos lines,
# read once per phase (spot_for).
# AVOID starts with the lobby's far row straight ahead, where shots almost never reach a raider, and the spots a prop stands
# on, where a raider put there is pushed off (hitslib.sh: LOBBY_BLOCKED, LOBBY_PROPS).
declare -A SPOT; AVOID="$LOBBY_BLOCKED $LOBBY_PROPS"; PS_PH=""; PO_PH=""
taken_but() { local r out=""; for r in "${!SPOT[@]}"; do [ "$r" = "$1" ] || out="$out ${SPOT[$r]}"; done; echo "$out"; }
# place_raider <runner> <ref> <both 1|0>: the raider put at the first good spot for it (spot_for, then placed_ok and unhurt), up
# to 8 spots (a spot costs about 2 s). 0: placed (SPOT set, PLACED="x y z degrees"); 1: no good spot left for any raider; 2: hurt
# or killed at a spot (not usable); 3: this raider stood elsewhere at each of its 8 spots (the next raider gets other spots: each
# bad one is avoided from then on). Up to 2026-11-14 a raider got 4 spots and its 4 misses read as "no spot left": one raider put
# on four props in a row ended the picking, and two phases had 2 targets, want 4.
place_raider() {
	local r=$1 a=$2 sp x y z off k got o
	for k in 1 2 3 4 5 6 7 8; do
		sp=$(spot_for "$PS_PH" "$PO_PH" "$(taken_but "$a")" "$3" "$AVOID"); [ -z "$sp" ] && return 1
		read -r x y z off <<<"$sp"; put_at "$r" "$a" "$x" "$y" "$z"; sleep 1.5
		# a spot can be inside something that kills it (2026-10-31: one placed raider died there at once)
		if ! unhurt host "$a" || ! unhurt vm "$a"; then echo "raider $a died or was hurt at $x $y: spot avoided" >> "$A_OUT/targets.txt"; AVOID="$AVOID $x,$y"; return 2; fi
		if got=$(placed_ok "$a" "$x" "$y" "$z"); then SPOT[$a]="$x,$y"; PLACED="$x $y $z $off"; hold_both "$a"; return 0; fi
		echo "raider $a put at $x $y $z ($off degrees) stood elsewhere:$got (on or in a prop): spot avoided" >> "$A_OUT/targets.txt"; AVOID="$AVOID $x,$y"
		# at its spot in its runner's game and elsewhere in the other's: the copy did not follow (pick_targets says so)
		o=$(other_of "$r"); [[ $got =~ $o=\([^\)]*\)\[off\] ]] && ! [[ $got =~ $r=\([^\)]*\)\[off\] ]] && PICK_DIS="$PICK_DIS $a(put at $x,$y by $r's console: there in $r's game, elsewhere in $o's)"
	done
	echo "raider $a stood elsewhere at each of its 8 spots: not used" >> "$A_OUT/targets.txt"; return 3
}
# swap_spare <target>: a target's raider replaced by a spare (one pick_targets left unplaced: still alive, unhurt and the
# runner's), put at a good spot; the old one stays held where it stands. For a kill or pause target (prove_lines drops a raider
# its own runner missed at 2 spots) the spot must give both players a line and the spare is made tough (make_tough). SWAPPED is
# the new target. 1: no spare could be used.
SPARE=(); DROPPED=""
swap_spare() {
	local t=$1 r a i role both=0; r=$(tg_o "$t"); role=$(tg_role "$t"); case "$role" in kill|pause) both=1;; esac
	while [ ${#SPARE[@]} -gt 0 ]; do
		a=${SPARE[0]}; SPARE=("${SPARE[@]:1}")
		unhurt host "$a" && unhurt vm "$a" && [ "$(runner host "$a")" = "${MYID[$r]}" ] && [ "$(runner vm "$a")" = "${MYID[$r]}" ] || continue
		place_raider "$r" "$a" "$both" || continue
		[ $both = 1 ] && { make_tough "$a" || continue; }
		SWAPPED="$r:$a:$a:$role"
		for i in "${!TG[@]}"; do [ "${TG[$i]}" = "$t" ] && TG[$i]=$SWAPPED; done
		echo "$role $(tg_ro "$t") swapped for spare $a at $PLACED (x y z degrees)" >> "$A_OUT/targets.txt"
		sleep 1; sample "$SWAPPED" start; return 0
	done
	return 1
}
# alive_or_spare <label> <target>: before a step, its raider is alive in both games, or a spare takes its role (swap_spare: placed,
# held and, for kill and pause, made tough). A raider dead in both games before its step tests nothing (2026-12-03: a grenade of
# a raider just taken over killed that phase's kill and pause targets, and both steps were set-up faults); a WARN says it, since
# with the targets held and disarmed in both games (hold_both) none should die. Dead in one game only is the games disagreeing,
# left to the step's own checks. With no spare the step's own set-up check says it (fresh_target). ALIVE_T: the target to go on with.
alive_or_spare() {
	local t=$2 ro dh dv; ALIVE_T=$t; ro=$(tg_ro "$t")
	dh=$(deadv host "$ro"); dv=$(deadv vm "$ro")
	{ [ "$dh" = true ] && [ "$dv" = true ]; } || return 0
	if swap_spare "$t"; then
		ALIVE_T=$SWAPPED
		warn "$1: set-up: the target is alive in both games as the step starts" "$(tg_role "$t") $ro died before its step (dead in both games); spare $(tg_ro "$SWAPPED") took its role (targets.txt)"
	else
		echo "$1: $(tg_role "$t") $ro is dead in both games before its step, and no spare could take its role" >> "$A_OUT/targets.txt"
	fi
	return 0
}
# re_place <target> <why>: its raider moved to another good spot (after a shot that did not reach it there). 1: none left.
re_place() {
	local t=$1 a r both; a=$(tg_ro "$t"); r=$(tg_o "$t"); both=0; case "$(tg_role "$t")" in kill|pause) both=1;; esac
	echo "$(tg_role "$t") $a at ${SPOT[$a]}: $2: spot avoided, moving it" >> "$A_OUT/targets.txt"
	AVOID="$AVOID ${SPOT[$a]}"; unset "SPOT[$a]"
	place_raider "$r" "$a" "$both" || { echo "$(tg_role "$t") $a: no other spot" >> "$A_OUT/targets.txt"; return 1; }
	echo "$(tg_role "$t") $a now at $PLACED (x y z degrees)" >> "$A_OUT/targets.txt"; sleep 1
}
# pick_targets <runner>: four living raiders that both games say the runner runs, each put at its own clear spot near the shooter
# unhurt <who> <ref>: alive in that game, with at least T_TARGET_HP health (a raider an earlier run hurt can die of the copy hit:
# a kill leaves no runner and no "you run it" answer to check)
T_TARGET_HP=${T_TARGET_HP:-25}
T_TOUGH_HP=${T_TOUGH_HP:-120}   # kill and pause targets get this much health in both games (pick_targets)
declare -A TOUGH_BASE   # "<game>:<ref>" -> that game's base health before it was raised, put back by put_back
HELD=()                 # raiders put_at holds still (setrestrained 1), let go by put_back
PAUSE_WHO=""            # the game whose pause menu the pause step has open
unhurt() { local i; i=$(rinfo "$1" "$2"); [ "$(field "$i" dead)" = false ] && is_num "$(field "$i" hp)" && awk -v h="$(field "$i" hp)" -v m="$T_TARGET_HP" 'BEGIN{exit !(h >= m)}'; }
# make_tough <ref>: a kill or pause raider gets T_TOUGH_HP in both games (each game's base health kept for put_back). 1 (and a
# targets.txt line) if a base health is unread or the health did not rise: not usable.
make_tough() {
	local a=$1 g
	for g in host vm; do TOUGH_BASE[$g:$a]=$(field "$(rinfo $g "$a")" baseHp); done
	if ! is_num "${TOUGH_BASE[host:$a]}" || ! is_num "${TOUGH_BASE[vm:$a]}"; then echo "raider $a: base health unread (host '${TOUGH_BASE[host:$a]}' vm '${TOUGH_BASE[vm:$a]}'), not raised, skipped" >> "$A_OUT/targets.txt"; unset "TOUGH_BASE[host:$a]" "TOUGH_BASE[vm:$a]"; return 1; fi
	dc host "console $a.setav health $T_TOUGH_HP" >/dev/null; dc vm "console $a.setav health $T_TOUGH_HP" >/dev/null; sleep 1
	echo "raider $a health: host $(field "$(rinfo host "$a")" hp), vm $(field "$(rinfo vm "$a")" hp)" >> "$A_OUT/targets.txt"
	if ! T_TARGET_HP=$((T_TOUGH_HP - 1)) unhurt host "$a" || ! T_TARGET_HP=$((T_TOUGH_HP - 1)) unhurt vm "$a"; then echo "raider $a: health not raised, skipped" >> "$A_OUT/targets.txt"; return 1; fi
}
pick_targets() {
	local r=$1 s a g k=0 ro rv x y z off rc dh dv uh uv; s=$(other_of "$r"); TG=(); SPOT=(); SPARE=(); PS_PH=$(dc "$s" pos); PO_PH=$(dc "$r" pos); PICK_DIS=""
	echo "phase $r runs: shooter $s at $(cut -d' ' -f2-5 <<<"$PS_PH"), $r at $(cut -d' ' -f2-5 <<<"$PO_PH")" >> "$A_OUT/targets.txt"
	for a in $(host 'actors 3000' | tr ';' '\n' | grep "Raider' dead=false" | grep -o "[0-9A-F]\{8\}"); do
		case " ${ALL_TG[*]} " in *":$a:"*) continue;; esac   # not one an earlier phase already shot
		case " $DROPPED " in *" $a "*) continue;; esac       # nor one its own runner's shots missed at 2 spots (prove_lines)
		dh=$(deadv host "$a"); dv=$(deadv vm "$a")   # the actors list can call one alive that a game has dead
		case "$dh$dv" in falsefalse) ;; truefalse|falsetrue) PICK_DIS="$PICK_DIS $a(dead: host '$dh', vm '$dv')"; continue;; *) continue;; esac
		ro=$(runner host "$a"); rv=$(runner vm "$a")
		if [ "$ro" != "${MYID[$r]}" ] || [ "$rv" != "${MYID[$r]}" ]; then
			[ -n "$ro" ] && [ -n "$rv" ] && [ "$ro" != "$rv" ] && PICK_DIS="$PICK_DIS $a(runner: host says player '$ro', vm player '$rv')"
			continue
		fi
		# never a legendary one (legendary: it heals to full when hurt), as target or spare
		if legendary "$r" "$a"; then echo "raider $a: legendary in its roll: not used" >> "$A_OUT/targets.txt"; continue; fi
		# A hurt one can die of one hit. Earlier runs' hits leave raiders hurt, and the pool shrank with each run (2026-11-01: one
		# raider left for a phase): its runner heals it (a console restoreav, as top_up does; the copy follows).
		if ! unhurt host "$a" || ! unhurt vm "$a"; then
			dc "$r" "console $a.restoreav health 1000" >/dev/null; sleep 1
			uh=1; uv=1; unhurt host "$a" || uh=0; unhurt vm "$a" || uv=0
			if [ "$uh$uv" != 11 ]; then
				echo "raider $a: hurt, and still under $T_TARGET_HP after its runner healed it (unhurt: host $uh, vm $uv): skipped" >> "$A_OUT/targets.txt"
				[ "$uh" != "$uv" ] && PICK_DIS="$PICK_DIS $a(health after its runner healed it: under $T_TARGET_HP in $([ "$uh" = 0 ] && echo "the host's" || echo "the VM's") game only)"
				continue
			fi
			echo "raider $a was hurt (earlier hits): healed by its runner" >> "$A_OUT/targets.txt"
		fi
		if [ $k -ge 4 ]; then SPARE+=("$a"); [ ${#SPARE[@]} -ge 3 ] && break; continue; fi   # spares for a copy hit whose raider no spot suits
		place_raider "$r" "$a" "$([ $k -lt 2 ] && echo 1 || echo 0)"; rc=$?
		[ $rc = 1 ] && break; [ $rc != 0 ] && continue
		read -r x y z off <<<"$PLACED"
		# kill and pause are shot by both players: a raider of 30 hp died of the pair's first two hits (2026-10-31), and a hit
		# that kills a copy goes the death path, never routed damage, so neither step saw damageAnswered. Both games give
		# them T_TOUGH_HP (health syncs as a fraction of the most, so both must agree on the most).
		if [ $k -lt 2 ]; then make_tough "$a" || continue; fi
		TG+=("$r:$a:$a:${ROLES[$k]}"); echo "target $r:$a role ${ROLES[$k]} at $x $y ($off degrees off the shooter's heading)" >> "$A_OUT/targets.txt"; k=$((k + 1))
		# Corvega's raiders are leveled (LvlRaider_Male, LvlRaiderAuto, LvlRaiderBoltAction): each run's level, gear and legendary
		# roll can differ, and a legendary one mutates (heals) when hurt. Written down so a run shows what it shot (dev `rolls show`).
		echo "  rolled $a: host $(dc host "rolls show $a" | cut -c10-260); vm $(dc vm "rolls show $a" | cut -c10-260)" >> "$A_OUT/targets.txt"
	done
	sleep 3
	# fewer than 4: the roles without a raider (the last of kill, pause, round, round2) are not run. With every raider left out
	# for what both games agree on (dead in both, another player's in both, no clear spot, hurt in both) nothing of the mod is
	# judged by that: a set-up fault (up to 2026-11-14 a FAIL: 3 of the 7 FAILs of that day's three runs). With one left out
	# because the two games disagreed on it (PICK_DIS: its death, its runner, its health after a heal, where it stands) the
	# shortage may be the mod's: a FAIL, naming them.
	if [ "${#TG[@]}" -ge 4 ]; then pass "set up ($r runs, $s shoots): raiders both games say $r runs, each at a clear spot" "${#TG[@]}"
	elif [ -n "$PICK_DIS" ]; then fail "targets ($r runs, $s shoots): precondition: four raiders the two games agree on (alive, $r's, unhurt, where they were put)" "${#TG[@]}, want 4, and the two games disagreed on:$PICK_DIS: no step is run for$(local i; for i in 0 1 2 3; do [ $i -ge ${#TG[@]} ] && printf ' %s' "${ROLES[$i]}"; done) (targets.txt has each raider and spot tried)"
	else setup_fault "set up ($r runs, $s shoots): raiders both games say $r runs, each at a clear spot" "${#TG[@]}, want 4: no step is run for$(local i; for i in 0 1 2 3; do [ $i -ge ${#TG[@]} ] && printf ' %s' "${ROLES[$i]}"; done) (targets.txt has each raider and spot tried)"; fi
	for t in "${TG[@]}"; do sample "$t" start; done
	# dead in both games: killed during the set-up (the raiders fight; a spot can kill), the games agree: a set-up fault. Dead
	# in one game only is the games disagreeing: the mod's, a FAIL
	local dead="" dead1="" dh dv
	for t in "${TG[@]}"; do
		dh=$(deadv host "$(tg_ro "$t")"); dv=$(deadv vm "$(tg_ro "$t")")
		[ "$dh" = false ] && [ "$dv" = false ] && continue
		if [ "$dh" = true ] && [ "$dv" = true ]; then dead="$dead $(tg_ro "$t")($(tg_role "$t"))"; else dead1="$dead1 $(tg_ro "$t")($(tg_role "$t"): host dead='$dh', vm dead='$dv')"; fi
	done
	[ -n "$dead1" ] && fail "targets ($r runs, $s shoots): no target is dead in one game only when the shooting starts" "$dead1 (the two games disagree; their steps prove nothing)"
	if [ -n "$dead" ]; then setup_fault "set up ($r runs, $s shoots): the targets are alive in both games when the shooting starts" "dead in both games:$dead (killed during the set-up; their steps are not run)"
	elif [ -z "$dead1" ]; then pass "set up ($r runs, $s shoots): the targets are alive in both games when the shooting starts" "${#TG[@]}"; fi
}
tg_o() { cut -d: -f1 <<<"$1"; }; tg_ro() { cut -d: -f2 <<<"$1"; }; tg_rp() { cut -d: -f3 <<<"$1"; }; tg_role() { cut -d: -f4 <<<"$1"; }
tg_by() { local t; for t in "${TG[@]}"; do [ "$(tg_o "$t")" = "$1" ] && [ "$(tg_role "$t")" = "$2" ] && { echo "$t"; return; }; done; }   # tg_by <runner> <role>
tg_ref() { [ "$2" = "$(tg_o "$1")" ] && tg_ro "$1" || tg_rp "$1"; }   # tg_ref <target> <game>: that game's ref

# sample <target> <label>: both games' health for the target into the series file
sample() {
	local t=$1 o p ri pi; o=$(tg_o "$t"); p=$(other_of "$o"); ri=$(rinfo "$o" "$(tg_ro "$t")"); pi=$(rinfo "$p" "$(tg_rp "$t")")
	echo "$(tg_ro "$t") $o $(field "$ri" hp) $(field "$ri" dead) $p $(field "$pi" hp) $(field "$pi" dead) $2 $(date +%T.%3N)" >> "$SERIES"
}
# armed <who>: tops up the 10mm rounds when low; FAILS (returns 1) when the player still has none (clicks would fire nothing)
armed() {
	local am; am=$(ammo_of "$1"); if ! is_num "$am" || [ "$am" -lt 5 ]; then dc "$1" "console player.additem 0001F276 400" >/dev/null; sleep 1; am=$(ammo_of "$1"); fi
	is_num "$am" && [ "$am" -ge 5 ] && return 0
	fail "$1 has ammo for the shot" "10mm count '$am': clicks would fire nothing"; return 1
}
# fire <who> <target>: one real shot (turn to the NPC, that game's own ref for it, and click), then both games' health sampled.
# The game's own count of its player's attacks (net status shots=, from the player's animation graph) must rise: a click that
# never reaches the game (on 2026-10-31 the host's mouse input stopped reaching its game while keys still did) fires nothing,
# and every check after it would read as a miss. That is said once per game, as what it is.
declare -A NOFIRE
shots_of() { dc "$1" "net status" | grep -oE ' shots=[0-9]+' | head -1 | cut -d= -f2; }
fired() {  # fired <who> <shots before> <shots after>
	if is_num "$2" && is_num "$3" && [ "$3" -le "$2" ] && [ -z "${NOFIRE[$1]}" ]; then
		NOFIRE[$1]=1; rig_broken input "$1's click fired its gun (its player's shots counter rose)" "shots=$2 before and $3 after: the click did not reach the game (its later misses are this, not the mod)$(mouse_why "$1")"
	fi
}
# Aim: at the middle of the raider's 3D (`turnto <ref> 300 aim`: its world bound's centre, from the eye), not at origin+60 (a
# plain turnto's pitch, measured for a standing raider). A raider crouched in combat, kneeling or seated, or whose body stands off
# its moved reference, was aimed over: the runner's own shots missed one raider (0007BCE9) at 3 spots in four runs while the same
# players hit the kill raiders (2026-11-03 to 11-10). aim_at <who> <ref> [plain]: plain is the old pitch (runner_reaches' second
# try); AIM[<who>] keeps the reply (pitch, what it aimed at, its radius and distance) for miss_info.
declare -A AIM
aim_at() {
	if [ "$3" = plain ]; then AIM[$1]="plain: $(dc "$1" "turnto $2 300")"; else AIM[$1]=$(dc "$1" "turnto $2 300 aim"); fi
}
fire() {  # fire <who> <target> [plain]
	local r a b; r=$(tg_ref "$2" "$1"); a=$(shots_of "$1")
	aim_at "$1" "$r" "$3"; sleep 0.5; dc "$1" "click 80" >/dev/null; sleep 0.6; sample "$2" "shot-$1"
	b=$(shots_of "$1"); fired "$1" "$a" "$b"
}
# miss_info <target> <why> [the game whose shot missed; the runner's if not given]: a shot missed the raider: what both games say
# of it into targets.txt (refinfo: where it stands, ghost=, formFlags, extraFlags; its 3D's root node from `nodes`: the bound's
# centre and radius against its origin; and the aim each game last took at it). A raider that is a ghost in the game whose shot
# missed lets that game's shots pass through: that is the mod's (GhostLedger), FAILED once per raider and game, and the miss is
# not the aim's or the spot's. The runner's own raider is never made a ghost by the mod. A copy is one, by design, while a
# friend's explosion goes off (BlastShield), so the shooter's copy is read again 3 s later and FAILS only if it still is one.
declare -A GHOSTED
miss_info() {
	local t=$1 o ro g i w gi=""
	o=$(tg_o "$t"); ro=$(tg_ro "$t"); w=${3:-$o}
	{
		echo "miss $(tg_role "$t") $ro ($o runs it; $w's shot): $2"
		for g in host vm; do
			i=$(rinfo $g "$(tg_ref "$t" $g)")
			echo "  $g refinfo: $i"
			echo "  $g nodes: $(dc $g "nodes $(tg_ref "$t" $g)" | cut -d';' -f1-2)"
			[ -n "${AIM[$g]}" ] && echo "  $g last aim: ${AIM[$g]}"
			[ $g = "$w" ] && gi=$i
		done
	} >> "$A_OUT/targets.txt"
	[ "$(field "$gi" ghost)" = on ] && [ -z "${GHOSTED[$w:$ro]}" ] || return 0
	if [ "$w" = "$o" ]; then
		GHOSTED[$w:$ro]=1
		fail "$(tg_role "$t") $ro: the runner's raider is not a ghost in its own game (shots pass through a ghost)" "$w: $gi (the runner's own shot missed it: $2)"
		return 0
	fi
	sleep 3; gi=$(rinfo "$w" "$(tg_ref "$t" "$w")")
	if [ "$(field "$gi" ghost)" = on ]; then
		GHOSTED[$w:$ro]=1
		fail "$(tg_role "$t") $ro: the shooter's copy of the raider is not a ghost in its game (shots pass through a ghost)" "$w, 3 s after its shot missed: $gi ($2)"
	else echo "  $w's copy was a ghost when its shot missed and is none 3 s later (a blast shield's, by design): $gi" >> "$A_OUT/targets.txt"; fi
	return 0
}
# pair_shot <runner> <shooter> <target> [esc]: the runner's shot and the shooter's, close together: both aim first, then the
# runner clicks and the shooter right after (with esc, the runner opens the pause menu in between). A whole fire() takes 7-9 s
# on this rig (turnto, click and the health reads go through the dev channel of a slow host game), longer than the server's 5 s
# takeover cooldown: a shooter's hit a whole fire() after the runner's takes the raider over, as designed (2026-10-31 runs). The
# gap between the two clicks is left in PAIR_GAP (ms) for the step to check against T_PAIR_GAP_MS.
# A dev command runs on its game's main thread, and its answer comes back as soon as it has run (DevChannel RunOnMainThread):
# the runner's click is pressed just before its answer, so the gap is counted from that answer to the shooter's. It used to be
# counted from before the runner's call, so the time that call waited for a hitching game's main thread counted too (2026-11-01:
# 4448 ms with the host game's frames at 45 ms and hitches of several seconds). Before the pair both games must answer a call
# within T_READY_MS (ready): one in a hitch would press its click late. Each pair's timings go to targets.txt.
T_PAIR_GAP_MS=${T_PAIR_GAP_MS:-4000}   # gaps up to 3.5 s were seen on the rig (2026-10-31); still inside the 5 s cooldown
T_MENU_MS=${T_MENU_MS:-4500}           # the pause step's menu closed by then: PauseHandOff hands a stopped game's NPCs to friends at 5 s
T_READY_MS=${T_READY_MS:-1000}
call_ms() { local a; a=$(date +%s%3N); dc "$1" "$2" >/dev/null; echo $(( $(date +%s%3N) - a )); }
ready() {  # ready <who> <who>: both games answer `status` within T_READY_MS, up to 4 tries 1.5 s apart; READY_MS says what they took
	local k a b; for k in 1 2 3 4; do
		a=$(call_ms "$1" status); b=$(call_ms "$2" status); READY_MS="$1 $a ms, $2 $b ms"
		[ "$a" -le "$T_READY_MS" ] && [ "$b" -le "$T_READY_MS" ] && return 0; sleep 1.5
	done; return 1
}
pair_shot() {
	local o=$1 p=$2 t=$3 a b c0 so sp rd ro hr0 hr1
	so=$(shots_of "$o"); sp=$(shots_of "$p"); ro=$(tg_ro "$t"); hr0=$(hpv "$o" "$ro"); PAIR_MISS=""
	aim_at "$o" "$(tg_ref "$t" "$o")"; aim_at "$p" "$(tg_ref "$t" "$p")"
	dc "$o" focus >/dev/null; dc "$p" focus >/dev/null; ready "$o" "$p" && rd=ready || rd="NOT ready"; sleep 0.3
	c0=$(date +%s%3N); dc "$o" "click 80" >/dev/null; a=$(date +%s%3N)
	# The runner's own hit has to land first: its claim is what starts the takeover cooldown. A hip-fired 10mm misses now and
	# then at 450 u (2026-11-01: a pause pair's runner shot missed, the shooter's hit took the raider over, as designed, and the
	# step read it as the mod's). One health read in the runner's game (it takes the place of a 0.4 s wait): unchanged, the pair
	# stops here, before the menu or the shooter's click, and returns 2 (PAIR_MISS says why); the caller fires it again.
	hr1=$(hpv "$o" "$ro"); is_num "$hr0" && is_num "$hr1" && ! _cmp "$hr1" '<' "$hr0" && { sleep 0.3; hr1=$(hpv "$o" "$ro"); }   # a hit a frame late
	if is_num "$hr0" && is_num "$hr1" && ! _cmp "$hr1" '<' "$hr0"; then
		PAIR_MISS="the runner's own shot did not land (its hp $hr0 -> $hr1 after its click): the shooter held its fire"
		echo "pair $o then $p at $ro ($(tg_role "$t"))${4:+ with $4}: $PAIR_MISS" >> "$A_OUT/targets.txt"
		miss_info "$t" "a pair: $PAIR_MISS"
		sleep 0.6; fired "$o" "$so" "$(shots_of "$o")"; return 2
	fi
	RUNNER_HITS=$((RUNNER_HITS + 1))
	[ "$4" = esc ] && { dc "$o" "key 0x1B 100" >/dev/null; PAIR_ESC=$(date +%s%3N); }
	dc "$p" "click 80" >/dev/null; b=$(date +%s%3N)
	PAIR_GAP=$((b - a))
	echo "pair $o then $p at $ro ($(tg_role "$t"))${4:+ with $4}: before it $rd ($READY_MS); the runner's click answered in $((a - c0)) ms and landed (hp $hr0 -> $hr1), the shooter's $PAIR_GAP ms after that" >> "$A_OUT/targets.txt"
	# with esc the menu is open from here: every read waits for after it closes (PAIR_SHOTS), or the runner sits in it past
	# PauseHandOff's 5 s and hands the raider over (2026-11-01: closed 5-6 s after it opened, the shooter ran the raider after)
	if [ "$4" = esc ]; then PAIR_SHOTS="$so $sp"; return 0; fi
	sleep 0.6; sample "$t" "pair-$o-$p"
	fired "$o" "$so" "$(shots_of "$o")"; fired "$p" "$sp" "$(shots_of "$p")"
	return 0
}
# fresh_target <label> <target>: before a kill or pause step, its raider is alive, still the runner's, and at its tough health in
# the runner's game (restored there if it was hurt; the copy follows): the raiders fight back while the other steps shoot, and
# a grenade or a fire before the step (2026-11-01: a pause target dead of a raider's grenade, a kill target burnt from 120 to
# 42 hp) made the step test nothing while it read as the mod's failure. A set-up fault, and the step is not run, if it can't be.
fresh_target() {
	local l=$1 t=$2 o ro i h k
	o=$(tg_o "$t"); ro=$(tg_ro "$t")
	i=$(rinfo "$o" "$ro"); h=$(field "$i" hp)
	if [ "$(field "$i" dead)" = false ] && is_num "$h" && _cmp "$h" '<' "$T_TOUGH_HP"; then
		dc "$o" "console $ro.restoreav health 1000" >/dev/null
		for k in 1 2 3 4; do sleep 1; i=$(rinfo "$o" "$ro"); h=$(field "$i" hp); is_num "$h" && _cmp "$h" '>=' "$T_TOUGH_HP" && break; done
		healed_sample "$t"
	fi
	if [ "$(field "$i" dead)" = false ] && [ "$(field "$i" owner)" = "${MYID[$o]}" ] && is_num "$h" && _cmp "$h" '>=' "$((T_TOUGH_HP * 9 / 10))"; then
		pass "$l: set-up: the target is alive, $o's and at full health as the step starts" "hp $h, player $(field "$i" owner)"; return 0
	fi
	# alive in its runner's game and another player's there: a hand-over. A stray shot of the shooter's takes a raider over as
	# designed, and a hand-over with no shot behind it would be the mod's; nothing read here tells which, so it is a FAIL
	if [ "$(field "$i" dead)" = false ] && [ -n "$(field "$i" owner)" ] && [ "$(field "$i" owner)" != "${MYID[$o]}" ]; then
		fail "$l: precondition: the target is still $o's as the step starts" "$o's game says player '$(field "$i" owner)' runs it (hp=$h): taken over before its step. A stray shot of the other player's takes it over as designed; with none behind it the hand-over is the mod's (both plugin logs say which): the step is not run"; return 1
	fi
	setup_fault "$l: set-up: the target is alive, $o's and at full health as the step starts" "dead=$(field "$i" dead) runner=player '$(field "$i" owner)' hp=$h (hurt or killed before its step; the raiders fight back): the step is not run"; return 1
}
# top_up <target>: its raider's health put back to T_TOUGH_HP in the runner's game (the copy follows), quietly, between the line
# proofs' tries. 1 if it is dead or not the runner's any more.
top_up() {
	local o ro i h k; o=$(tg_o "$1"); ro=$(tg_ro "$1")
	dc "$o" "console $ro.restoreav health 1000" >/dev/null
	for k in 1 2 3 4; do sleep 1; i=$(rinfo "$o" "$ro"); h=$(field "$i" hp); is_num "$h" && _cmp "$h" '>=' "$T_TOUGH_HP" && break; done
	healed_sample "$1"
	[ "$(field "$i" dead)" = false ] && [ "$(field "$i" owner)" = "${MYID[$o]}" ]
}
# runner_reaches <target>: one of two shots of the runner's own reaches its raider (health falls in the runner's game). RL says what was seen.
# The kill and pause steps lean on the runner's hit landing just before the shooter's: one that hit furniture instead
# (2026-11-01: a desk fan in front of a seated raider) let the shooter's hit take the raider over, as designed, and the step
# read that as routed damage that never came.
runner_reaches() {
	local o ro h0 h1 k
	o=$(tg_o "$1"); ro=$(tg_ro "$1")
	for k in 1 2 3; do
		# the second shot at the old pitch (origin+60), in case the bound's middle is what misses
		h0=$(hpv "$o" "$ro"); fire "$o" "$1" "$([ $k = 2 ] && echo plain)"; sleep 1; h1=$(hpv "$o" "$ro")
		if is_num "$h0" && is_num "$h1" && _cmp "$h1" '<' "$h0"; then RUNNER_HITS=$((RUNNER_HITS + 1)); RL="the runner's hp $h0 -> $h1 (shot $k, $([ $k = 2 ] && echo "at the old pitch" || echo "aimed at its 3D's middle"))"; return 0; fi
	done
	RL="the runner's own 3 shots did not reach it (hp $h0 -> $h1)"; miss_info "$1" "$RL"; return 1
}
# reached <shooter> <runner> <ref> <shooter's copyHits before> <runner's hp before> <the copy's hp before, in the shooter's game>:
# 0 when the shooter's shot reached the raider: the shooter's game took a hit on its copy (copyHits rose), or the raider's health
# fell in the runner's game. 1 when neither, and the copy's health is unchanged: the bullet met something else and changed nothing
# in either game (no hit, so no claim and no damage): the spot is the cause, not the mod. 2 when neither, but the copy was hurt
# in the shooter's game: the bullet hit it, and the mod neither counted a hit on a copy nor passed the damage on (the shooter's
# game took it for an NPC of its own, or lost it): the mod's failure, which a new spot must never retry away. REACH says what was read.
reached() {
	local c1 h1 p1; sleep 1.5; c1=$(field "$(dc "$1" 'net status')" copyHits); h1=$(hpv "$2" "$3"); p1=$(hpv "$1" "$3")
	REACH="the shooter's copyHits $4 -> $c1, the runner's hp $5 -> $h1, the copy's hp in the shooter's game $6 -> $p1"
	{ is_num "$4" && is_num "$c1" && [ "$c1" -gt "$4" ]; } && return 0
	{ is_num "$5" && is_num "$h1" && _cmp "$h1" '<' "$5"; } && return 0
	{ is_num "$6" && is_num "$p1" && _cmp "$p1" '<' "$6"; } && return 2
	return 1
}
# prove_lines <label> <target>: before a kill or pause step, both players' shots must reach its raider: the runner's own
# (runner_reaches), then the shooter's in one pair_shot (its copyHits rises; the runner keeps the raider, the pair being inside
# the takeover cooldown). Where a shot meets something else (2026-11-01: the VM's and the host's shots at raiders 450 u off
# across the lobby never reached them, while the same raiders took the other player's), the raider is moved to another spot
# (re_place) and the proof starts again, up to 3 spots. Nothing is counted until it passes. A set-up fault, and the step is not
# run, if no spot gives both lines (a shooter's miss is looked at as the runner's is: miss_info); a pair that hands the raider
# over inside the cooldown FAILS as that (as the kill step's would).
# A raider its own runner's shots missed at 2 spots (runner_reaches, or 3 pairs whose runner shot missed) is dropped for the run
# (DROPPED: no later phase picks it) and a spare takes its role (swap_spare), with 2 spots of its own, instead of a third spot and
# a set-up fault (2026-11-03 to 11-10: 0007BCE9 missed at all 3 spots in four runs, by whichever game ran it). miss_info has
# logged what both games said of it. PROVED is the target the step goes on with (the spare's when one was swapped in).
declare -A OWN_MISS
prove_lines() {
	local l=$1 t=$2 o p ro k m c0 c1 why="" own max=3 swapped=""
	alive_or_spare "$l" "$t"; t=$ALIVE_T
	o=$(tg_o "$t"); p=$(other_of "$o"); ro=$(tg_ro "$t"); PROVED=$t
	fresh_target "$l" "$t" || return 1
	for ((k = 1; k <= max; k++)); do
		own=0
		if [ $k -gt 1 ] && ! top_up "$t"; then
			if [ "$(deadv "$o" "$ro")" = true ]; then setup_fault "$l: set-up: both players' shots reach the target" "its raider died while the lines were proved ($why): the step is not run"
			else fail "$l: precondition: the target is still $o's while its lines are proved" "$o's game says player '$(runner "$o" "$ro")' runs it, dead='$(deadv "$o" "$ro")' ($why). A stray shot of the other player's takes it over as designed; with none behind it the hand-over is the mod's (both plugin logs say which): the step is not run"; fi
			return 1
		fi
		if ! runner_reaches "$t"; then why=$RL; own=1
		else
			c0=$(field "$(dc "$p" 'net status')" copyHits)
			for m in 1 2 3; do pair_shot "$o" "$p" "$t" && break; sleep 1; done   # a runner shot that missed: the pair again
			sleep 1.5; c1=$(field "$(dc "$p" 'net status')" copyHits)
			if [ -n "$PAIR_MISS" ]; then why="the runner's own shot missed in 3 pairs in a row (the last: $PAIR_MISS)"; own=1
			elif [ "$(runner "$o" "$ro")" = "${MYID[$p]}" ]; then
				if [ "$PAIR_GAP" -gt 5000 ]; then setup_fault "$l: set-up: both players' shots reach the target" "the line proof's pair came $PAIR_GAP ms apart, past the 5 s cooldown, and the shooter took it over (as designed): the step is not run"
				else fail "$l: the runner kept it through the line proof's pair (inside the takeover cooldown)" "the shooter took it over (pair gap $PAIR_GAP ms; $RL): see both plugin logs for that pair's hits; the step is not run"; fi
				return 1
			fi
			# the pair's runner shot alone drops the health: the shooter's game must have taken the hit on its copy
			if [ -z "$PAIR_MISS" ] && is_num "$c0" && is_num "$c1" && [ "$c1" -gt "$c0" ]; then
				pass "$l: set-up: both players' shots reach the target" "spot $k: $RL; the shooter's copyHits $c0 -> $c1 in a pair $PAIR_GAP ms apart"; return 0
			fi
			[ -z "$PAIR_MISS" ] && { why="the shooter's shot in the pair did not reach it (its copyHits $c0 -> $c1)"; miss_info "$t" "$l, spot $k: $why" "$p"; }
		fi
		echo "$l: spot $k: $why" >> "$A_OUT/targets.txt"
		if [ $own = 1 ]; then
			OWN_MISS[$ro]=$(( ${OWN_MISS[$ro]:-0} + 1 ))
			if [ "${OWN_MISS[$ro]}" -ge 2 ] && [ -z "$swapped" ] && swap_spare "$t"; then
				echo "$l: $(tg_role "$t") $ro dropped for the run (its runner's own shots missed it at ${OWN_MISS[$ro]} spots); spare $(tg_ro "$SWAPPED") takes its role" >> "$A_OUT/targets.txt"
				DROPPED="$DROPPED $ro"; t=$SWAPPED; ro=$(tg_ro "$t"); PROVED=$t; max=$((k + 2)); swapped=1; why="$why; swapped for spare $ro"
				continue
			fi
		fi
		[ $k -lt $max ] && { re_place "$t" "$why" || break; }
	done
	# the last miss the shooter's (its game counted no hit on a copy): kept for the whole run's count (shot_fault)
	if [[ $why == "the shooter's shot in the pair did not reach it"* ]]; then shot_fault "$p" "$l: set-up: both players' shots reach the target" "at none of $(( k > max ? max : k )) spot(s)${swapped:+ (a spare swapped in for a raider its runner missed at 2)}; the last: $why (targets.txt): the step is not run"
	else setup_fault "$l: set-up: both players' shots reach the target" "at none of $(( k > max ? max : k )) spot(s)${swapped:+ (a spare swapped in for a raider its runner missed at 2)}; the last: $why (targets.txt): the step is not run"; fi
	return 1
}
# copy_shot <shooter> <target>: one shot at an NPC the OTHER game runs (read in the shooter's game first: one it runs already is
# no copy hit, and is skipped with a FAIL)
copy_shot() {
	local s=$1 t=$2 run; armed "$s" || return 1; dc "$s" focus >/dev/null; sleep 0.3
	run=$(runner "$s" "$(tg_ref "$t" "$s")")
	if [ "$run" = "${MYID[$s]}" ]; then fail "copy hit on $(tg_o "$t")'s $(tg_ro "$t")" "the shooter ($s) already runs it before the shot: not a copy hit"; FLIPPED[$(tg_ro "$t")]=1; return 1; fi
	fire "$s" "$t"
}
settle() { local t=$1 i; for i in 1 2 3 4 5 6 7 8; do sleep 0.8; sample "$t" settle; done; }
# A "healed" sample (healed_sample, after a restoreav of the run's own) starts the count afresh: the check's own heal is no heal of
# the raider's, and counted as one it would offset a copy-only rise anywhere in that raider's series.
series_rises() {  # series_rises <ref>: "<rises in the owner's game> <rises in the other's>", while neither game has it dead
	awk -v r="$1" '$1==r && $4!="true" && $7!="true" && $3!="" && $6!="" { if (n && $8!="healed" && $3>po+0.5) ro++; if (n && $8!="healed" && $6>pp+0.5) rp++; po=$3; pp=$6; n=1 } END{print ro+0, rp+0}' "$SERIES"
}
# healed_sample <target>: after a restoreav of the run's own in the runner's game, waits (up to about 5 s) for the copy to follow,
# then samples both games as "healed" (series_rises counts neither rise into it). A copy that has not followed by then rises in a
# later sample alone, and the heal-back check FAILS on it.
healed_sample() {
	local o p k a b; o=$(tg_o "$1"); p=$(other_of "$o")
	for k in 1 2 3 4 5 6; do
		a=$(hpv "$o" "$(tg_ro "$1")"); b=$(hpv "$p" "$(tg_rp "$1")")
		is_num "$a" && is_num "$b" && awk -v a="$a" -v b="$b" -v d="$T_HP_DIFF" 'BEGIN{exit !(b >= a - d)}' && break
		sleep 0.8
	done
	sample "$1" healed
}
last_hp() { awk -v r="$1" '$1==r {o=$3; p=$6; od=$4; pd=$7} END{print o, p, od, pd}' "$SERIES"; }
start_hp() { awk -v r="$1" '$1==r && $8=="start" {print $3, $6; exit}' "$SERIES"; }
# agree <label> <target>: health in both games after a settle. Both dead is agreement (a dead actor's number means nothing).
agree() {
	local ro ho hp_ dO dP; ro=$(tg_ro "$2"); read -r ho hp_ dO dP <<<"$(last_hp "$ro")"
	if [ "$dO" = true ] && [ "$dP" = true ]; then pass "$1: dead in both games" "hp now $ho/$hp_ (not compared)"; return; fi
	if [ "$dO" = true ] || [ "$dP" = true ]; then fail "$1: dead in both games or neither" "owner dead=$dO ($ho) other dead=$dP ($hp_)"; return; fi
	if ! is_num "$ho" || ! is_num "$hp_"; then fail "$1: health read in both games" "owner '$ho' other '$hp_'"; return; fi
	if awk -v a="$ho" -v b="$hp_" -v t="$T_HP_DIFF" 'BEGIN{d=a-b; if(d<0)d=-d; exit !(d<=t)}'; then pass "$1: health agrees (within $T_HP_DIFF hp)" "owner $ho other $hp_"; else fail "$1: health agrees (within $T_HP_DIFF hp)" "owner $ho other $hp_"; fi
}
# landed <label> <target>: health fell from the start in both games (or it died). A step whose shots did not land proves nothing: FAIL.
landed() {
	local ro so sp eo ep dO dP; ro=$(tg_ro "$2"); read -r so sp <<<"$(start_hp "$ro")"; read -r eo ep dO dP <<<"$(last_hp "$ro")"
	if is_num "$so" && is_num "$eo" && is_num "$ep" && { [ "$dO" = true ] || awk -v a="$so" -v b="$eo" -v c="$sp" -v d="$ep" 'BEGIN{exit !(b<a && d<c)}'; }; then pass "$1: the shots landed (health fell in both games)" "runner $so -> $eo, copy $sp -> $ep"
	else fail "$1: the shots landed (health fell in both games)" "runner $so -> $eo, copy $sp -> $ep: inconclusive, no shot hit it (aim or line of fire: targets.txt) or one game did not follow"; fi
}

# --- counters -----------------------------------------------------------------------------------------------------------------------
snap() {  # snap <tag>: the health counters of both games
	local g; for g in host vm; do ns $g; eval "C_${1}_$g=\"\${NS[$g]}\""; done
}
cget() { local v="C_${1}_$2"; field "${!v}" "$3"; }   # cget <tag> <game> <key>
delta() { local a b; a=$(cget "$2" "$1" "$3"); b=$(cget "$4" "$1" "$3"); a=$(part "$a" "${5:-1}"); b=$(part "$b" "${5:-1}"); [ -n "$a" ] && [ -n "$b" ] && echo $((b - a)) || echo ""; }
# answered <label> <runner> <shooter> <tag before> <tag after>: the shooter heard an answer to its hit (copyAnswers=<answers>/<refunds>/<hp>)
# and got nothing back (refunds unchanged: neither a takeover's "you run it" nor an "applied" gives health back)
answered() {
	expect_ge "$1: the shooter's hit was answered ($3's copyAnswers)" "$(delta "$3" "$4" copyAnswers "$5" 1)" 1
	expect_zero "$1: nothing given back for it ($3's copyAnswers refunds)" "$(delta "$3" "$4" copyAnswers "$5" 2)"
}

# run_phase <runner>: the runner runs the NPCs, the other player shoots them
run_phase() {
	local o=$1 p t ro rl ow op n before
	p=$(other_of "$o")
	section "$o runs the NPCs, $p shoots: set up"
	enter_with_runner "$o"
	if [ -n "$POOL_CHECK" ]; then POOL_CHECK=""; pool_check "$o" || return; fi
	pick_targets "$o"
	# the host's cursor on a free point of its game for this phase's clicks (assert.sh click_spot); a game another window covers gets
	# none of them: a rig-broken input failure naming that window, and the phase is not run. Looked at again before the kill and
	# pause steps (a window can come up mid-run: the compiler's error box of 2026-11-10 did).
	spot_or_broken host "$o runs the NPCs, $p shoots: set-up: the host's clicks reach its game" || return
	[ "${#TG[@]}" -lt 1 ] && return

	section "$o runs the NPCs, $p shoots: copy hits take the raider over"
	for rl in round round2; do
		t=$(tg_by $o $rl); [ -z "$t" ] && continue
		alive_or_spare "$rl ($o runs the NPC)" "$t"; t=$ALIVE_T
		# The copy hit's own shot proves the shooter's line: one that meets something else changes nothing in either game, so
		# the raider is moved (re_place) or, the third time, another raider is put in (swap_spare), and it is shot again. Nothing
		# is counted until a shot reaches it; at none of 3 tries it is a set-up fault and the step is not run. Each miss is
		# looked at in both games (miss_info: a copy that is a ghost in the shooter's game is the mod's).
		# A shot that hurt the copy in the shooter's game with no hit counted and no damage passed on reached it: that is the
		# mod's failure (reached 2), FAILED as such and never retried at another spot.
		local k c0 h0 p0 rc ok=0
		for k in 1 2 3; do
			ro=$(tg_ro "$t"); snap "${rl}0"; c0=$(cget "${rl}0" "$p" copyHits); h0=$(hpv "$o" "$ro"); p0=$(hpv "$p" "$(tg_rp "$t")")
			copy_shot "$p" "$t" || { ok=skip; break; }
			reached "$p" "$o" "$ro" "$c0" "$h0" "$p0"; rc=$?
			[ $rc = 0 ] && { ok=1; break; }
			[ $rc = 2 ] && { ok=lost; break; }
			echo "$rl $ro: try $k: the shooter's shot did not reach it ($REACH)" >> "$A_OUT/targets.txt"
			miss_info "$t" "$rl, try $k: the shooter's shot did not reach it ($REACH)" "$p"
			[ $k = 3 ] && break
			if [ $k = 2 ] && swap_spare "$t"; then t=$SWAPPED; else re_place "$t" "the shooter's shot did not reach it" || { swap_spare "$t" && t=$SWAPPED; } || break; fi
		done
		[ "$ok" = skip ] && continue
		ro=$(tg_ro "$t")
		if [ "$ok" = lost ]; then fail "$rl, $o's $ro: the shooter's hit on the copy was counted, or its damage passed on" "try $k: $REACH: the shot hurt the copy, so its line was clear, and the mod lost the hit (the shooter's game took the raider for its own, or dropped the hit): the step is not run"; continue; fi
		if [ "$ok" != 1 ]; then shot_fault "$p" "$rl, $o's $ro: set-up: the shooter's shot reaches the target" "not in $k tries ($REACH after the last): its line was blocked at each spot (targets.txt): the step is not run"; continue; fi
		pass "$rl, $o's $ro: set-up: the shooter's shot reaches the target" "try $k: $REACH"
		settle "$t"; snap "${rl}1"
		agree "$rl, $o's $ro" "$t"; landed "$rl, $o's $ro" "$t"
		# the claim went ahead of the damage: granted (nobody hit it lately), the shooter runs it now, in both games
		ow=$(runner "$o" "$ro"); op=$(runner "$p" "$ro")
		if [ "$ow" = "${MYID[$p]}" ] && [ "$op" = "${MYID[$p]}" ]; then pass "$rl, $o's $ro: the hit took it over (the shooter runs it in both games)" "player ${MYID[$p]}"
			# its new runner's game holds it still: hold_both held it there from its placing (a round raider let loose threw a
			# grenade that killed the pause raider before its step: 2026-11-01, and twice on 2026-12-03 in the 6 s before this
			# hold, when it was the only one). Said again here in case that game's hold did not take. put_back lets it go in both.
			dc "$p" "console $(tg_rp "$t").setrestrained 1" >/dev/null
		else fail "$rl, $o's $ro: the hit took it over (the shooter runs it in both games)" "runner says player '$ow', shooter says '$op', shooter is ${MYID[$p]}"; fi
		answered "$rl, $o's $ro" "$o" "$p" "${rl}0" "${rl}1"
		expect_zero "$rl, $o's $ro: the old runner was not sent the damage ($o's damageAnswered)" "$(delta "$o" "${rl}0" damageAnswered "${rl}1" 1)"
	done

	section "$o runs the NPCs, $p shoots: kill (the runner keeps it, the shooter's hits go to it as damage)"
	t=$(tg_by $o kill)
	if [ -n "$t" ] && armed "$o" && armed "$p" && spot_or_broken host "kill ($o runs the NPC): set-up: the host's clicks reach its game" && ro=$(tg_ro "$t") && prove_lines "kill ($o's NPC $ro)" "$t" && t=$PROVED && ro=$(tg_ro "$t"); then
		# A pair whose shooter click came over T_PAIR_GAP_MS after the runner's (a game's main thread hitched in between) is
		# late: its hits still count while the runner keeps the raider, the gap check covers the pairs in time, and the late
		# ones are reported; more than 2 late pairs, or a late pair past the 5 s cooldown that let the shooter take it over (as
		# designed), are set-up faults (the games' main threads hitched: the rig's). A pair whose runner shot missed stops before the shooter's click (pair_shot): one shot, no
		# pair, counted in misses (a WARN).
		local gap=0 inTime=0 late="" handed="" hb ha misses=0; n=0; snap K0
		while [ $n -lt 30 ]; do   # a T_TOUGH_HP raider takes several hits
			[ "$(deadv "$o" "$ro")" = true ] && break
			hb=$(hpv "$o" "$ro"); if ! pair_shot "$o" "$p" "$t"; then n=$((n + 1)); misses=$((misses + 1)); sleep 1; continue; fi; n=$((n + 2))
			if [ "$PAIR_GAP" -gt "$T_PAIR_GAP_MS" ]; then late="$late $PAIR_GAP"; else inTime=$((inTime + 1)); [ "$PAIR_GAP" -gt "$gap" ] && gap=$PAIR_GAP; fi
			# the shooter running it now: that pair's hit took it over, so the runner's own claim had not come first
			[ "$(runner "$o" "$ro")" = "${MYID[$p]}" ] && { ha=$(hpv "$o" "$ro"); handed="after $n shots (pair gap $PAIR_GAP ms; health in the runner's game $hb -> $ha over that pair)"; break; }
		done
		sleep 4; sample "$t" killed; snap K1; AVOID="$AVOID ${SPOT[$ro]}"   # its body lies there: the next phase puts no raider on it
		[ $misses -gt 0 ] && warn "kill ($o's NPC $ro): pairs stopped before the shooter fired (the runner's own shot missed)" "$misses (targets.txt)"
		if [ $inTime -gt 0 ]; then expect_le "kill ($o's NPC $ro): each shooter's click came soon after the runner's (ms, the most of $inTime pair(s) in time; the takeover cooldown is 5000)" "$gap" "$T_PAIR_GAP_MS"
		else setup_fault "kill ($o's NPC $ro): set-up: pairs in time (the shooter's click at most $T_PAIR_GAP_MS ms after the runner's)" "none:$late ms (the games' main threads hitched; targets.txt has each pair's timings)"; fi
		if [ -n "$late" ]; then
			if [ "$(wc -w <<<"$late")" -gt 2 ]; then setup_fault "kill ($o's NPC $ro): set-up: at most 2 late pairs" "$(wc -w <<<"$late") pairs late:$late ms (the games' main threads hitched; targets.txt)"
			else warn "kill ($o's NPC $ro): late pairs (over $T_PAIR_GAP_MS ms; their hits counted, the runner kept it)" "$late ms"; fi
		fi
		if [ -n "$handed" ] && [ "$PAIR_GAP" -gt 5000 ]; then
			setup_fault "kill ($o's NPC $ro): set-up: the pairs inside the takeover cooldown" "the shooter took it over $handed: its click came past the 5 s cooldown, so the takeover was right; the damage checks are not run"
		elif [ -n "$handed" ]; then
			# no routed damage to look for once the shooter runs it. The runner's line was shown clear (prove_lines), so this is
			# either that pair's runner shot missing after all or the claim not holding: the log has which
			fail "kill ($o's NPC $ro): the runner kept it while both shot (each pair inside the takeover cooldown)" "the shooter took it over $handed: see both plugin logs for that pair's hits; the damage checks are not run"
		else
			landed "kill ($o's NPC $ro)" "$t"
			expect_eq "kill ($o's NPC $ro): dead in the runner's game after $n shots" "$(deadv "$o" "$ro")" true
			expect_eq "kill ($o's NPC $ro): dead in the other game" "$(deadv "$p" "$ro")" true
			expect_ge "kill ($o's NPC $ro): the runner applied the shooter's hits ($o's damageAnswered)" "$(delta "$o" K0 damageAnswered K1 1)" 1
			expect_zero "kill ($o's NPC $ro): nothing given back to the shooter ($p's copyAnswers refunds)" "$(delta "$p" K0 copyAnswers K1 2)"
		fi
	fi

	section "$o runs the NPCs, $p shoots: a hit while the runner is in the pause menu"
	t=$(tg_by $o pause)
	if [ -n "$t" ] && armed "$o" && armed "$p" && spot_or_broken host "pause ($o runs the NPC): set-up: the host's clicks reach its game" && ro=$(tg_ro "$t") && prove_lines "pause ($o runs the NPC)" "$t" && t=$PROVED && ro=$(tg_ro "$t"); then
		local menu_ms try paired=0 why="" redos="" c0 c1
		# The runner's own shot keeps the raider (its claim starts the server's 5 s takeover cooldown), the menu opens, and the
		# shooter fires at once: well inside the cooldown. The menu closes about 1 s later, well before the paused game's hand-off
		# (PauseHandOff::AFTER, 5 s): nothing is read while it is open (the reads took it past 5 s, 2026-11-01; a pauseMenu read
		# there took it to 5.7 s, 2026-11-02: the in-pause count of damageAnswered is the proof the menu was up). A pair whose
		# runner shot missed stops before the menu and the shooter's click (pair_shot) and is fired again. A pair that tests
		# nothing is fired again too, the raider's health put back first, while the runner still has it: the shooter's shot did
		# not reach the raider (its copyHits did not rise: 2026-11-02, a hip-fired 10mm at 450 u missed, and the step read the
		# missing hit as the mod's), the pair came late (a game's main thread hitched), or the menu stayed open past T_MENU_MS.
		for try in 1 2 3 4; do
			snap P0; c0=$(cget P0 "$p" copyHits)
			if ! pair_shot "$o" "$p" "$t" esc; then sleep 1.5; continue; fi
			paired=1
			PAUSE_WHO=$o   # put_back closes it if the run stops before this step does
			sleep 0.5; dc "$o" "key 0x1B 100" >/dev/null; menu_ms=$(( $(date +%s%3N) - PAIR_ESC )); sleep 1.5
			[ "$(field "$(dc "$o" paused)" pauseMenu)" = true ] && { dc "$o" "key 0x1B 100" >/dev/null; menu_ms=$(( $(date +%s%3N) - PAIR_ESC )); sleep 1; }
			PAUSE_WHO=""
			c1=$(field "$(dc "$p" 'net status')" copyHits); why=""
			if ! { is_num "$c0" && is_num "$c1" && [ "$c1" -gt "$c0" ]; }; then why="the shooter's shot did not reach it (its copyHits $c0 -> $c1)"
			elif [ "$PAIR_GAP" -gt "$T_PAIR_GAP_MS" ]; then why="the pair came $PAIR_GAP ms apart (over $T_PAIR_GAP_MS)"
			elif [ "$menu_ms" -gt "$T_MENU_MS" ]; then why="the menu was open $menu_ms ms (over $T_MENU_MS)"; fi
			[ -z "$why" ] && break
			echo "pause $ro: try $try: $why" >> "$A_OUT/targets.txt"
			[[ $why == "the shooter's shot did not reach it"* ]] && miss_info "$t" "pause, try $try: $why" "$p"
			[ $try -lt 4 ] && [ "$(runner "$o" "$ro")" = "${MYID[$o]}" ] && top_up "$t" || break
			paired=0; redos="$redos; try $try: $why"; sleep 2
		done
		[ -n "$redos" ] && warn "pause ($o runs the NPC): pairs that tested nothing, fired again" "${redos#; } (their counts are not used; targets.txt)"
		if [ $paired = 0 ]; then
			setup_fault "pause ($o runs the NPC): set-up: a pair whose runner shot landed" "none in $try tries (the last: ${PAIR_MISS:-$why}; targets.txt): the step is not run"
		elif [[ $why == "the shooter's shot did not reach it"* ]]; then
			shot_fault "$p" "pause ($o runs the NPC): set-up: the shooter's shot reached the raider in a paused pair" "none in $try tries (the last: $why; targets.txt): the step is not run"
		elif [ "$PAIR_GAP" -gt 5000 ] || [ "$menu_ms" -gt 5000 ]; then
			# past either limit the shooter's takeover, or the paused game's hand-off, is as designed: the checks below would
			# FAIL on the run's own timing
			setup_fault "pause ($o runs the NPC): set-up: a pair inside the takeover cooldown, its menu closed before the hand-off" "none in $try tries (the last: the clicks $PAIR_GAP ms apart, the menu open $menu_ms ms; past 5000 the takeover or the hand-off is as designed; a game's main thread hitched: targets.txt): the step is not run"
		else
			setup_le "pause ($o runs the NPC): the shooter's click came soon after the runner's (ms; the takeover cooldown is 5000)" "$PAIR_GAP" "$T_PAIR_GAP_MS" "the last of $try tries; a game's main thread hitched between the clicks; still inside the cooldown, so the checks below are made"
			setup_le "pause ($o runs the NPC): the menu was closed before the paused game's hand-off (ms open; PauseHandOff is 5000)" "$menu_ms" "$T_MENU_MS" "the last of $try tries; the key that closes it came late; still before the hand-off, so the checks below are made"
			fired "$o" "$(cut -d' ' -f1 <<<"$PAIR_SHOTS")" "$(shots_of "$o")"; fired "$p" "$(cut -d' ' -f2 <<<"$PAIR_SHOTS")" "$(shots_of "$p")"
			settle "$t"; sleep 3; sample "$t" afterpause; snap P1
			# the runner's game counts a friend's hit it applied with the pause menu open (damageAnswered=<applied>/<refused>/<in pause>):
			# the proof the hit landed while the menu was up. Read from P1: it used to be read before P1 was taken (2026-11-01:
			# against no P1 at all, "no number to compare (got '')")
			expect_ge "pause ($o runs the NPC): the shooter's hit was applied while the runner's pause menu was open ($o's damageAnswered in pause)" "$(delta "$o" P0 damageAnswered P1 3)" 1
			agree "pause ($o runs the NPC): after the menu closes" "$t"; landed "pause ($o runs the NPC)" "$t"
			local k1 k2; k1=$(runner "$o" "$ro"); k2=$(runner "$p" "$(tg_rp "$t")")
			if [ "$k1" = "${MYID[$o]}" ] && [ "$k2" = "${MYID[$o]}" ]; then pass "pause ($o runs the NPC): the runner kept it (its own hit just before was within the takeover cooldown)" "player $k1"; else fail "pause ($o runs the NPC): the runner kept it (its own hit just before was within the takeover cooldown)" "runner says player '$k1', shooter says '$k2', runner is ${MYID[$o]}"; fi
			expect_ge "pause ($o runs the NPC): the runner applied the shooter's hit sent while it was in the menu ($o's damageAnswered)" "$(delta "$o" P0 damageAnswered P1 1)" 1
			answered "pause ($o runs the NPC)" "$o" "$p" P0 P1
		fi
	fi

	put_back
	ALL_TG+=("${TG[@]}")
}
# put_back: what the run changed in the running games is undone: the pause menu closed if the pause step left it open, the held
# raiders let go, and the raised health put back. At the end of each phase, and on every exit (the EXIT trap: an interrupt, the
# circuit breaker, a normal end), so a run that stops part-way leaves no raider held or at T_TOUGH_HP. The raised health stays in
# both running games (a console setav, nobody's session state): left, a later run on the same games (smoke's health compare,
# 2026-11-01) finds 120 in one and 30 in a game that restarted since. The damage is taken off first: a raider left at 1 of 120
# put back to a base of 30 sits at -89, and the copy died of it in one game while the runner's stayed up (2026-11-01: smoke then
# found it dead in the VM only). Each game gets its own base back (baseHp, read before the raise; hp would set a hurt raider's
# base to what it had left). Each change is undone once; a game that does not answer is skipped (a broken rig: each call would
# wait out its timeouts).
put_back() {
	local r k g up=""
	[ -n "$PAUSE_WHO${HELD[*]}${!TOUGH_BASE[*]}" ] || return 0
	for g in host vm; do [ -n "$(dc $g status)" ] && up="$up $g"; done
	sender() { case " $up " in *" $1 "*) dc "$@";; esac; }
	for g in host vm; do case " $up " in *" $g "*) ;; *) echo "put_back: $g did not answer: what this run held or raised there is left (restart that game)";; esac; done
	if [ -n "$PAUSE_WHO" ]; then [ "$(field "$(sender "$PAUSE_WHO" paused)" pauseMenu)" = true ] && sender "$PAUSE_WHO" "key 0x1B 100" >/dev/null; PAUSE_WHO=""; fi
	for r in "${HELD[@]}"; do sender host "console $r.setrestrained 0" >/dev/null; sender vm "console $r.setrestrained 0" >/dev/null; done; HELD=(); HELD_BOTH=()
	[ "${#TOUGH_BASE[@]}" -gt 0 ] || return 0
	for k in "${!TOUGH_BASE[@]}"; do sender "${k%%:*}" "console ${k#*:}.restoreav health 1000" >/dev/null; done
	sleep 1
	for k in "${!TOUGH_BASE[@]}"; do
		g=${k%%:*}; r=${k#*:}
		is_num "${TOUGH_BASE[$k]}" && sender "$g" "console $r.setav health ${TOUGH_BASE[$k]}" >/dev/null
	done
	TOUGH_BASE=()
}

# ============================================================ run ============================================================
section "preflight"
ALL_TG=()
rig_up "both games up"
rig_host_load "preflight: the host is not building or testing"
crash_snapshot; log_mark host; log_mark vm
dll_preflight
# the first phase resets Corvega in both games and counts its raiders (reset_pool, pool_check); both leave it now, so it has been
# out of memory the preflight's minute when it is reset (leave_early)
[ "$HITS_RESET" = 0 ] || { RESET_POOL=1; POOL_CHECK=1; }
[ -z "$A_RIG_STOPPED" ] && leave_early
# arm: each player gets the pistol and its ammo, drawn; the baseline counters (snap A) and each game's session id read after.
# The pistol is the plain 10mm every run, one round a click (steps.sh _plain_10mm: every 10mm copy out, then rolled until it has
# the plain mods, which are printed). It used to be a fresh `additem` copy, its receiver rolled from the gun's object templates
# (automatic and two-round among them: this check's own equipped read showed the automatic receiver 00100E2E once), and
# `equipitem` took any of the copies every run had added: a pair_shot's "one click" was one to three rounds, and the damage
# that kills a T_TOUGH_HP raider changed with it.
arm() {
	for g in host vm; do _plain_10mm $g hits 400; dc $g "draw on" >/dev/null; done
	sleep 2; snap A
	for g in host vm; do ns $g; MYID[$g]=$(nsf $g id); done
}
arm
for g in host vm; do
	rig_setup expect_ge "set up: $g has 10mm ammo for the pistol (count read before shooting)" "$(ammo_of $g)" 20
	rig_setup expect_match "set up: $g has the pistol equipped" "$(dc $g 'equipped 00000014' | cut -c1-80)" '00004822'
done
pass "baseline counters taken" "copyHits host $(cget A host copyHits) vm $(cget A vm copyHits); copyUnseen $(cget A host copyUnseen)/$(cget A vm copyUnseen)"
# Every step needs both games' clicks: a game whose mouse never came up (2026-11-01: the VM, started by in-vm-3-game.ps1, fired
# nothing for the whole run, 18 failures that proved nothing) is stopped here, before ten minutes of misses.
# (assert.sh's circuit breaker: two rig-broken failures end the run; one game that can't fire ruins every step, so it ends here)
# Each probe first closes what a player would (a message box, the Pip-Boy, the pause menu, the console), waits out a loading
# screen or the level-up prompt a fresh game shows once, brings the window to the front and onto a screen (rig_input_ready),
# puts the cursor on a point of the game's window no other window covers (click_spot: on 2026-11-10 a compiler's error box, kept
# on top in the middle of the host's screen, took every host click), and tries twice. (2026-11-01: every run right after a deploy
# and join failed here: the host game, minimised during its first load, sat in front but off every screen, and its clicks landed
# on the window under the cursor.)
# A host click that still fires nothing with its window in front and a free point under the cursor is a dead mouse
# (click_dead_why: dead): the host's game is restarted once, both games rejoin (rig.sh join), the players are armed again, and
# the click is tried again (a HEAL when it fires). A covered or off-screen game gets no click at all and is not restarted (that
# would not help: the failure names the covering window's process), and neither is a second dead mouse. A restart that fails is
# said in the output (steps.sh _host_restart_rejoin). Input that still does nothing trips the breaker as before.
if [ -z "$A_RIG_STOPPED" ] && ! _click_fires_ok host; then
	click_dead_why host
	if [ "$CLICK_DEAD" = dead ]; then
		echo "preflight: the host's click fired nothing, twice, with its window in front and nothing over the click spot (a dead mouse): restarting the host's game once and rejoining (logs: $A_OUT/preflight-host-restart-*.log)"
		_host_restart_rejoin preflight-host-restart || echo "preflight: the host's restart or the rejoin failed (above): the click is tried once more anyway"
		leave_early   # the rejoined game loads its save's cell, which may be Corvega
		arm
		if _click_fires_ok host; then healed "preflight: host's click fires its gun" "its click fired nothing, twice, with its window in front and nothing over the click spot (a dead mouse); the host's game was restarted and both rejoined, and its click fires again (shots $CLICK_S0 -> $CLICK_S1)"
		else click_dead_why host; echo "preflight: after the restart the host's click still fails ($CLICK_DEAD): not restarting it again"; fi
	fi
fi
dead=""; for g in host vm; do rig_click_fires $g "preflight: $g's click fires its gun" || dead="$dead $g"; done
for g in host vm; do rig_keys_move $g "preflight: $g's keys move its player"; done
[ -n "$dead" ] && [ -z "$A_RIG_STOPPED" ] && _rig_stop input

run_phase host
run_phase vm

section "no heals, counters settled"
sleep 4; snap C
# A rise in the runner's game is a real heal there (a raider drinks a stimpak at 1 hp: the design allows it, HEALTH-SYNC.md) and is
# reported; a rise only in a copy is the heal-back bug (the 0.10.1 fix) and fails.
copyonly=0; healed=""; copyshown=""
for t in "${ALL_TG[@]}"; do
	ro=$(tg_ro "$t"); read -r a b <<<"$(series_rises "$ro")"
	[ "$a" -gt 0 ] && healed="$healed $ro(x$a)"
	if [ "$b" -gt "$a" ]; then copyonly=$((copyonly + b - a)); copyshown="$copyshown $ro"; fi
done
expect_zero "no copy's health rose without the runner's rising (a heal-back)" "$copyonly"; [ -n "$copyshown" ] && echo "copy-only rises:$copyshown"
[ -n "$healed" ] && warn "NPCs healed in the runner's game (real heals, both games followed)" "$healed"
for g in host vm; do
	expect_zero "copyOwed settled ($g)" "$(cget C $g copyOwed)"
	expect_zero "copyUnseen unchanged ($g)" "$(delta $g A copyUnseen C)"
	expect_zero "session's ignored hits unchanged ($g)" "$(delta $g A ignored C)"
	expect_zero "copyLost unchanged ($g)" "$(delta $g A copyLost C)"
	expect_ge "copy hits taken ($g shot the other game's NPCs)" "$(delta $g A copyHits C)" 1
	shot_faults_stand "$g" "$(delta $g A copyHits C)"   # none in the whole run: its "shot reaches" set-up faults are FAILs again
	rr=$(delta $g A copyRestores C 1); [ -n "$rr" ] && [ "$rr" -gt 0 ] && warn "give-backs of a copy's health ($g)" "copyRestores rose by $rr (a drop with no hit of ours behind it given back: see the log for the last hit)"
done
[ "${#FLIPPED[@]}" -gt 0 ] && echo "NPCs the shooter ran before its copy shot: ${!FLIPPED[*]}"

section "end checks"
rig_up "both games up"
crash_verdict "hits"
for g in host vm; do log_check $g "$g"; log_privacy $g "$g"; done
a_summary
