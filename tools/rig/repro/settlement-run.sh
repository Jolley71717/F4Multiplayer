#!/bin/bash
# settlement-run.sh <part>: one part of the settlement run (tools/rig/plans/settlement-run.plan), for the friend whose own save owns
# a settlement the host owns too. Their settlers, robots, turrets and animals there are put away for the session and stay theirs.
#
# Parts, each of which makes what it needs when no part before it did (the set-up below), so any one runs alone:
#   population  The friend's own figures at the workbench (dev `wsres counted`) alone, in the session after a recount, and alone again:
#               the same three times, with settlersCounted up in the session.
#   daily       In the session, the friend's own daily updates (WorkshopScript.DailyUpdate by console). First below the cap, until one
#               brings a settler (the control: the update runs and the beacon works) and the population rises by it. Then with the
#               population at its cap (10 and the charisma) as many updates again, at least UPDATES: no settler is gained.
#   saved       The friend's quick save (a real F5) in the session with all of theirs put away. Alone again, then that save loaded (a
#               real F9): everyone stands, the figures are the session's, no copy of the host's came along, the robot takes a job,
#               the turret goes for a raider, and the defense is what it was before the first join.
#   robot       In the session: the friend's robot and turret are put away, one turret stands there and it is the host's copy, and the
#               defense in the friend's own world is what it is alone.
#   stimpaks    Up to TRIES times: the friend puts Stimpaks in a container the host built, one by one with the pad, while the host
#               scraps it. The friend's Stimpaks and those in the host's workbench add up each time, and the friend's menu closes by
#               itself. Whether a put came after the scrap (the host's builtLate) is said: "not hit" is no fault.
#   animals     A brahmin of each game: the host's is shared, the friend sees that one alone, and their own figures don't change by it.
#               Alone again their own stands and the copy is gone.
#
# Set-up, by console and the dev channel, said so: Sanctuary made both games' own; in the friend's world, out of the session, a
# generator, a recruitment beacon wired to it and on, two recruits and a brahmin (WorkshopParentScript.CreateActor, what the beacon
# calls), a robot (the base the robot workbench makes, never recruited) and a machinegun turret; the host's turret at the same spot.
# The recounts (ObjectReference.RecalculateResources), the updates and the settlers up to the cap are the console's too, and before each
# update the friend's days since the last attack there are set to 0 (setav WorkshopRatingLastAttackDaysSince), so no raid comes.
# Real: the friend's leaves and joins, the quick save and load, the container's menu and its keys.
# The host saves nothing. The friend's saves are put back by the plan's runner.
#
# Exit 0 when all held (REPRO: NO), 1 when something did not (REPRO: YES, each one named), 2 when the scene was not reached (VOID).
# What was made is kept in $PLAN_OUT/settlement-run.state for the next part.
cd "$(dirname "$0")" || exit 2
REPRO_NAME=settlement-run
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/settlement-run}}
. ./lib.sh
. "$RIG/rigops.sh" 2>/dev/null
REPRO_YES_EXIT=1
BENCH=000250FE; STIM=00023736; CHARISMA=000002C5
SETTLED=${SETTLED:-90}      # s, for the friend's own to be put away, or to stand again
GROW=${GROW:-20}            # daily updates tried below the cap until one brings a settler
UPDATES=${UPDATES:-6}       # daily updates at the cap, at least
TRIES=${TRIES:-10}          # scraps tried for a put that comes after one
TURRET=000B3036; GENERATOR=00030386; BEACON=0002A193; ROBOT=01001EED; GUN=0018863A   # GUN: an artillery piece, a job for the robot
CRATE=${CRATE:-0009F42A}    # a box the workshop builds empty
RAIDER=${RAIDER:-001AE38D}
STATE=${PLAN_OUT:-$REPRO_OUT}/settlement-run.state
PART=$1; touch "$STATE"

put() { grep -v "^$1 " "$STATE" > "$STATE.new"; echo "$*" >> "$STATE.new"; mv -f "$STATE.new" "$STATE"; }   # put <name> <value...>
get() { sed -n "s/^$1 //p" "$STATE" | tail -1; }
BAD=""
bad() { BAD="$BAD [$1]"; say "FAIL: $1"; }
is() { if [ "$2" = "$3" ]; then say "ok: $1: $2"; else bad "$1: $2, not $3"; fi; }   # is <what> <got> <wanted>
end() { [ -z "$BAD" ] || verdict YES "$PART:$BAD"; verdict NO "$PART: $1"; }

# ---- who is there and what is counted --------------------------------------------------------------------------------------------
# rows <who>: the game's own runtime actors linked to the workbench, one a line; own <who> [regex]: their ids
rows() { dc "$1" "wsres people $BENCH" | tr ';' '\n' | sed 's/^ //' | grep -E '^FF' | grep 'copy=false .*deleted=false .*dead=false'; }
own() { rows "$1" | grep -E "${2:-.}" | cut -c1-8 | sort; }
number() { own "$1" "$2" | grep -c .; }
row() { rows vm | grep "^$1 "; }
# standing <who> <name>: the actors of that name that are switched on there, one a line (a copy on its way out is off)
# (actors looks in the player's own cell alone: that game's own are taken from the workbench's list too)
standing() { { dc "$1" 'actors 12000' | tr ';' '\n' | sed 's/^ //' | grep -E "^[0-9A-F]{8} '[^']*$2" | grep 'dead=false off=false' | cut -c1-8; own "$1" "disabled=false .*3d=true '[^']*$2"; } | sort -u; }
runtime() { dc "$1" 'actors 12000' | tr ';' '\n' | grep -oE '^ ?FF[0-9A-F]{6}' | tr -d ' ' | sort; }
newest() { comm -13 <(echo "$1") <(echo "$2") | head -1; }   # newest <before> <after>: the first id only the second list has
counter() { local n; n=$(field "$(dc vm wsputaway)" "$1"); echo "${n:-?}"; }
more() { is_int "$2" && is_int "$3" && [ "$3" -gt "$2" ] || { bad "$1 did not go up ($2, then $3)"; return 1; }; say "ok: $1 went up: $2, then $3"; }

recount() { dc vm "console $BENCH.cf \"ObjectReference.RecalculateResources\"" >/dev/null; sleep 2; }
_counted() { dc vm "wsres counted $BENCH" | cut -d: -f2- | tr ' ' '\n' | grep -E '=' | sort; }
# value <name>: one figure's whole number, from the last figures read (FIGS_ALL)
value() { grep -E "^$1\[" <<<"$FIGS_ALL" | sed 's/.*=//; s/\..*//' | head -1; }
# figures <label>: recounted, and read until two reads 6 s apart agree (settlers take their beds and jobs meanwhile). FIGS: what is
# compared; FIGS_ALL has the happiness and the unassigned too, which a daily update or a settler's new job moves by itself
figures() {
	local i last=""
	for i in $(seq 1 12); do
		recount; FIGS_ALL=$(_counted); FIGS=$(grep -viE 'happiness|unassigned' <<<"$FIGS_ALL")
		[ -n "$FIGS" ] && [ "$FIGS" = "$last" ] && break
		last=$FIGS; FIGS=""; sleep 4
	done
	[ -n "$FIGS_ALL" ] || verdict VOID "no figures at the workbench ($(dc vm "wsres counted $BENCH" | cut -c1-200))"
	[ -n "$FIGS" ] || { FIGS=$last; say "the figures never settled ($1)"; }
	POP=$(value WorkshopRatingPopulation); POP=${POP:-0}
	SAFETY=$(dc vm "wsres av $BENCH" | grep -oE 'safety\[[^]]*\]=[0-9.-]+' | sed 's/.*=//')
	say "figures, $1: $(paste -sd' ' - <<<"$FIGS_ALL")"
}
same_figures() {   # same_figures <what> <wanted>: FIGS are those
	[ "$FIGS" = "$2" ] && { say "ok: $1"; return; }
	bad "$1: no: wanted '$(paste -sd' ' - <<<"$2")', got '$(paste -sd' ' - <<<"$FIGS")'"
}

# ---- in the session and out of it ------------------------------------------------------------------------------------------------
joined() { dc vm 'net status' | grep -q 'status=joined'; }
not_joined() { ! joined; }
all_stand() { [ "$(number vm 'disabled=true')" = 0 ] && [ "$(number vm)" -gt 0 ]; }
all_away() { [ "$(number vm 'disabled=false')" = 0 ] && [ "$(number vm)" -gt 0 ]; }
alone() {   # the friend out of the session, all of their own standing
	if joined; then dc vm 'net leave' >/dev/null; wait_for 20 not_joined || verdict VOID "the friend did not leave"; sleep 5; fi
	wait_ingame vm 30 || verdict VOID "the friend's game is not in play"
	[ "$1" = bare ] || wait_for "$SETTLED" all_stand || bad "alone, $(number vm 'disabled=true') of the friend's own do not stand: $(rows vm | grep 'disabled=true' | paste -sd, - | cut -c1-300)"
}
session() {   # the friend in the session, all of their own put away
	joined || ops_vm_join >/dev/null || verdict VOID "the friend did not join"
	wait_ingame vm 30; dc vm 'god on' >/dev/null
	[ "$(field "$(dc vm wsputaway)" switch)" = true ] || verdict VOID "bPutAwayOwnSettlements is off in the friend's game"
	wait_for "$SETTLED" all_away || bad "in the session $(number vm 'disabled=false') of the friend's own still stand: $(rows vm | grep 'disabled=false' | paste -sd, - | cut -c1-300)"
	say "put away: $(dc vm wsputaway | grep -oE '(settlersPutAway|robotsPutAway|turretsPutAway|animalsPutAway|settlersCounted|settlersRecounted|settlersHeld|settlersRefused|settlersGuarded)=[0-9]+' | paste -sd' ' -)"
}

# ---- the set-up ------------------------------------------------------------------------------------------------------------------
owned() { [ "$(field "$(dc "$1" "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)" = true ]; }
own_it() { owned "$1" && return; say "set-up: Sanctuary made $1's own (console WorkshopScript.SetOwnedByPlayer)"; dc "$1" "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; wait_for 15 owned "$1" || verdict VOID "Sanctuary is not $1's own"; }
_has3d() { [ "$(field "$(dc "$1" "refinfo $2")" 3d)" = true ]; }
_finish() { dc "$1" "wsfinish $2 $BENCH" | grep -q '^finished'; }
# build <who> <base> <x> <y> <z>: MADE, a piece of that game's own there, put down with the engine's own steps
build() {
	MADE=$(dc "$1" "wsreport place $2 $BENCH quiet" | grep -oE 'placed [0-9A-F]{8}' | cut -d' ' -f2)
	[ -n "$MADE" ] || verdict VOID "$1 could not make a piece of base $2"
	dc "$1" "setpos $MADE $3 $4 $5" >/dev/null; wait_for 15 _has3d "$1" "$MADE"
	wait_for 15 _finish "$1" "$MADE" || verdict VOID "$1's piece $MADE of base $2 was not finished"
}
_more_than() { [ "$(number "$1")" -gt "$2" ]; }
# person <who> [1]: a settler (1: a brahmin) as the beacon makes one; NEW: its id
person() {
	local was; was=$(own "$1")
	dc "$1" "console cqf WorkshopParent \"WorkshopParentScript.CreateActor\" $BENCH${2:+ $2}" >/dev/null
	wait_for 15 _more_than "$1" "$(grep -c . <<<"$was")"; NEW=$(newest "$was" "$(own "$1")")
}
# open_once <who>: that game's own workshop opened and left again (dev workshop enter, exit; a box in the way answered by a real
# Enter): a workbench has its workshop data, which a wire goes into, only once its workshop was opened in that game.
open_once() {
	local i; dc "$1" "workshop enter $BENCH" >/dev/null; sleep 5
	[ "$(field "$(dc "$1" workshop)" menu)" = true ] || verdict VOID "$1's workshop did not open ($(dc "$1" workshop | cut -c1-160))"
	for i in 1 2 3 4 5 6; do
		dc "$1" "workshop exit" >/dev/null; sleep 3
		[ "$(field "$(dc "$1" workshop)" menu)" = true ] || return 0
		menu_open "$1" MessageBoxMenu && { dc "$1" focus >/dev/null; sleep 0.3; dc "$1" "key 0x0D 80" >/dev/null; sleep 1.5; }
	done
	verdict VOID "$1's workshop did not close"
}
_powered() { dc vm "wsinfo $1" | grep -q 'powered=yes'; }
set_up() {
	local p x y z g was kept_off
	[ "$(get made)" = yes ] && return
	[ -z "$(get begun)" ] || verdict VOID "the set-up ended half-way in an earlier step: a second one would double it"
	put begun yes
	need_session
	for g in host vm; do dc "$g" 'god on' >/dev/null; done
	# the settlement goes to the first game that tells the server it owns it, and stays there while anybody is around: the host first, as
	# in a session where the host owns it before the friend joins
	rmark host owns; own_it host
	_host_told() { rsince host owns | grep -q 'the settlements our player owns, told to the server: [1-9]'; }
	wait_for 20 _host_told || say "set-up: no word that the host told the server of its settlement (it owned it before?)"; sleep 1
	own_it vm
	rwalk vm ${FRIEND_SPOT:--79900 89350} 100; rwalk host ${HOST_SPOT:--79750 89150} 100
	alone bare
	p=$(dc vm pos); x=$(field "$p" x); y=$(field "$p" y); z=$(field "$p" z); x=${x%.*}; y=${y%.*}; z=${z%.*}
	is_int "$x" && is_int "$y" && is_int "$z" || verdict VOID "the friend's place is not known ($p)"
	say "set-up, the friend alone: a generator, a beacon, a turret, a robot, two recruits and a brahmin round $x $y $z"
	open_once vm
	# a settlement's first beacon brings one to three settlers a little later, once (WorkshopRadioBeaconRecruitScript): marked as done
	dc vm "console $BENCH.setpv RadioBeaconFirstRecruit 1" >/dev/null; sleep 1
	_first_done() { [ "$(field "$(dc vm "scriptvars $BENCH WorkshopScript RadioBeaconFirstRecruit")" RadioBeaconFirstRecruit)" = true ]; }
	kept_off=yes; _first_done || kept_off=no
	build vm $GENERATOR $((x + 300)) $((y + 300)) "$z"; g=$MADE
	build vm $BEACON "$x" $((y + 350)) "$z"; put beacon "$MADE"
	dc vm "wswire $g $MADE" | grep -q '^wire' || verdict VOID "the beacon was not wired"
	wait_for 20 _powered "$MADE" || verdict VOID "the beacon has no power ($(dc vm "wsinfo $MADE" | cut -c1-200))"
	[ "$(field "$(dc vm "scriptvars $MADE WorkshopObjectScript bRadioOn")" bRadioOn)" = true ] || verdict VOID "the beacon is not on"
	build vm $TURRET $((x + 300)) "$y" "$z"; put turret "$MADE"; put spot "$((x + 300)) $y $z"
	person vm; [ -n "$NEW" ] || verdict VOID "no recruit came"
	person vm; [ -n "$NEW" ] || verdict VOID "no second recruit came"
	person vm 1; [ -n "$NEW" ] || verdict VOID "no brahmin came"
	put brahmin "$NEW"
	was=$(runtime vm); dc vm "console player.cf \"ObjectReference.PlaceAtMe\" $ROBOT 1 1 0 0" >/dev/null; sleep 5
	NEW=$(newest "$was" "$(runtime vm)")
	if [ -n "$NEW" ]; then
		dc vm "console $NEW.moveto player 0 -1500 0" >/dev/null; sleep 3   # out of greeting distance: one spoken to waits, rightly
		dc vm "console cqf WorkshopParent \"WorkshopParentScript.AddActorToWorkshopPUBLIC\" $NEW $BENCH" >/dev/null
		wait_for 15 row "$NEW" >/dev/null && put robot "$NEW"
	fi
	[ -n "$(get robot)" ] || say "set-up: no robot was made (base $ROBOT; is Automatron there?): the robot's checks fail"
	rows vm | while read -r p; do say "  the friend's: $p"; done
	[ "$(number vm 'persistent=false')" = 0 ] || say "some are temporary references, which are never put away"
	# shellcheck disable=SC2046
	build host $TURRET $(get spot); put host_turret "$MADE"
	say "set-up: the host's turret $MADE at the friend's turret's spot"
	# a robot's first words to the one who made it are a scene of the game's own, wherever it stands: ended before the join
	if [ -n "$(get robot)" ]; then
		_hailed() { menu_open vm DialogueMenu; }; wait_for 30 _hailed && { sleep 2; dc vm 'dialogue reset' >/dev/null; sleep 3; say "set-up: the robot's first talk ended by the dev command dialogue reset"; }
	fi
	menu_open vm DialogueMenu && verdict VOID "the friend is spoken to before the join"
	if [ "$kept_off" = no ]; then   # not kept away by that: waited for, half a game hour at the most (90 s), before any figure
		was=$(number vm); sleep 100; say "the first beacon's own settlers: the friend's own were $was and are $(number vm)"
	fi
	put made yes
}

# ---- the parts -------------------------------------------------------------------------------------------------------------------
population() {
	local before count turrets
	alone; figures "alone before the join"; before=$FIGS; put safety "$SAFETY"
	is "the population alone holds the two recruits at least" "$([ "$POP" -ge 2 ] && echo yes || echo "no ($POP)")" yes
	count=$(counter settlersCounted); turrets=$(counter turretsPutAway); session; sleep 3; figures "in the session"; sleep 20
	is "the friend's turret was put away once, and stayed so" "$(($(counter turretsPutAway) - turrets))" 1
	is "none refused, none let go by the guard" "$(counter settlersRefused) $(counter settlersGuarded)" "0 0"
	say "held while put away: $(counter settlersHeld)"
	is "the friend's own turret, 20 s later: disabled" "$(field "$(row "$(get turret)")" disabled)" true
	is "the turrets that stand in the friend's game: the host's copy alone" "$(standing vm Turret | grep -vc "$(get turret)")" 1
	same_figures "in the session the friend's own figures are those from before it" "$before"
	more settlersCounted "$count" "$(counter settlersCounted)"
	alone; is "none held after leaving" "$(counter settlersHeld)" 0; is "the friend's turret stands again" "$(field "$(row "$(get turret)")" disabled)" false
	figures "alone after leaving"; same_figures "alone after leaving they are the same again" "$before"
	end "the same figures three times (population $POP, defense $SAFETY)"
}

# The scripts' one lock for a daily update, the quest WorkshopParent's: another settlement's update can show in it too
_updating() { [ "$(field "$(dc vm "scriptvars 0002058E WorkshopParentScript DailyUpdateInProgress")" DailyUpdateInProgress)" = "$1" ]; }
RAN=0
# update: one real daily update of the friend's own settlement, waited for. An update also counts a day since the last attack and
# rolls for a raid from the seventh on, which would change the defense and the settlers: the days are set to 0 before each
update() {
	dc vm "console $BENCH.setav WorkshopRatingLastAttackDaysSince 0" >/dev/null
	# (WorkshopScript.DailyUpdate sends nobody either while five have no job: that figure, which it reads first and its recount
	# writes again, is set to 0, so that the cap alone decides)
	dc vm "console $BENCH.setav WorkshopRatingPopulationUnassigned 0" >/dev/null
	dc vm "console $BENCH.cf \"WorkshopScript.DailyUpdate\" 1" >/dev/null
	wait_for 6 _updating true && RAN=$((RAN + 1)); wait_for 60 _updating false; sleep 3
}
daily() {
	local i first now pop tries="" cha cap n there
	session; figures "in the session, before any update"; first=$(number vm); pop=$POP
	for i in $(seq 1 "$GROW"); do update; now=$(number vm); [ "$now" -gt "$first" ] && { tries=$i; break; }; done
	[ -n "$tries" ] || verdict VOID "no daily update of $GROW brought a settler below the cap ($RAN seen running, population $pop, $(grep -i radio <<<"$FIGS_ALL" | paste -sd' ' -)): what one does at the cap would say nothing"
	say "the control: update $tries brought a settler ($first of the friend's own, now $now; $RAN updates seen running)"
	wait_for "$SETTLED" all_away || bad "the newcomer was not put away"
	there=$((pop + now - first))   # as many as there are, whatever the figure says: with the fault it never rises
	figures "after that update"; is "the population rose by the newcomers, put away as they are (a brahmin that came with one would count here too, but none comes while the set-up's is counted)" "$POP" "$there"
	cha=$(dc vm "av 00000014 $CHARISMA"); cha=${cha%%.*}
	is_int "$cha" && [ "$cha" -ge 1 ] && [ "$cha" -le 30 ] || verdict VOID "the friend's charisma is not known ($cha)"
	cap=$((10 + cha)); say "the cap: $cap (10 and a charisma of $cha); settlers made by console up to it"
	for i in $(seq 1 $((cap + 5))); do
		[ "$there" -ge "$cap" ] && break
		person vm; [ -n "$NEW" ] && there=$((there + 1))
	done
	[ "$there" -ge "$cap" ] || verdict VOID "only $there settlers of $cap came"
	wait_for "$SETTLED" all_away || bad "not all of the $there are put away"
	figures "filled to the cap"; [ "$POP" -ge "$cap" ] || bad "the population reads $POP with $there of the friend's own there"
	n=$(value WorkshopRatingPopulationUnassigned)
	say "without a job: ${n:-0} (the update also asks for fewer than 5 of these)"
	first=$(own vm); pop=$POP; RAN=0; [ "$tries" -gt "$UPDATES" ] && UPDATES=$tries
	for i in $(seq 1 "$UPDATES"); do update; done
	[ "$RAN" -gt 0 ] || say "no update was seen running at the cap (a short one can slip between two looks)"
	now=$(own vm); figures "at the cap, after $UPDATES updates"
	is "settlers gained at the cap in $UPDATES daily updates" "$(comm -13 <(echo "$first") <(echo "$now") | grep -c .)" 0
	is "the population at the cap" "$POP" "$pop"
	end "no settler gained at the cap of $cap in $UPDATES updates, where one came within $tries below it"
}

_job() { dc vm "wsinfo $1" | grep -oE ' owner=[0-9A-F]+' | cut -d= -f2; }
_has_job() { [ "$(_job "$1")" = "$2" ]; }   # (a piece just built is the player's faction's; then its owner is the actor's base)
_at_foe() { [ "$(field "$(dc vm "combat $1")" target)" = "$2" ]; }
saved() {
	local ids figs i foe robot turret p x y z
	set_up; session; figures "in the session, as it is saved"; figs=$FIGS; ids=$(own vm); robot=$(get robot); turret=$(get turret)
	rquicksave vm || verdict VOID "the friend's quick save was not written"
	say "saved in the session with $(number vm 'disabled=true') of the friend's own put away: $QUICK_SAVED"
	is "still all put away after the save" "$(number vm 'disabled=false')" 0
	alone; figures "alone after leaving"; same_figures "alone after leaving the figures are the session's" "$figs"
	rquickload vm || verdict VOID "the friend's quick load did not come back (${QUICK_LOADED:-no load began})"
	say "loaded alone: $QUICK_LOADED"; sleep 8; dc vm 'god on' >/dev/null
	joined && verdict VOID "the friend is in the session after the load"
	wait_for "$SETTLED" all_stand
	is "in the save loaded alone, the friend's own that don't stand" "$(number vm 'disabled=true')" 0
	is "the friend's own in the save are those that were put away" "$(own vm | paste -sd, -)" "$(paste -sd, - <<<"$ids")"
	is "the brahmins that stand (the friend's own, no copy)" "$(standing vm Brahmin | paste -sd, -)" "$(get brahmin)"
	is "the turrets that stand (the friend's own, no copy)" "$(standing vm Turret | paste -sd, -)" "$turret"
	figures "in the save, loaded alone"; same_figures "the figures in the save are the session's" "$figs"
	[ -z "$(get safety)" ] || is "the settlement's defense, as before the first join" "$SAFETY" "$(get safety)"
	p=$(dc vm "refinfo $turret"); x=$(field "$p" x); y=$(field "$p" y); z=$(field "$p" z)
	if [ -n "$robot" ]; then
		build vm $GUN $((${x%.*} - 500)) $((${y%.*} - 500)) "${z%.*}"
		dc vm "console cqf WorkshopParent \"WorkshopParentScript.AssignActorToObjectPUBLIC\" $robot $MADE" >/dev/null
		p=$(row "$robot" | grep -oE 'base=[0-9A-F]+' | cut -d= -f2)
		wait_for 20 _has_job "$MADE" "$p"; is "the robot takes a job (a gun's owner, its base)" "$(_job "$MADE")" "$p"
	else bad "there was no robot"; fi
	for i in 1 2 3; do   # one raider can fall to the settlers before the turret turns to it
		foe=$(dc vm "spawnenemies $RAIDER 1 600" | grep -oE 'ids=[0-9A-F]+' | cut -d= -f2); [ -n "$foe" ] || break
		wait_for 25 _at_foe "$turret" "$foe" && break
		dc vm "console $foe.kill" >/dev/null; foe=""
	done
	is "the turret goes for a raider" "$([ -n "$foe" ] && echo yes || echo no)" yes
	[ -n "$foe" ] && { say "look: the turret $(dc vm "combat $turret"); the raider $(dc vm "combat $foe")"; sleep 5; say "look: 5 s later the raider $(dc vm "combat $foe")"; dc vm "console $foe.kill" >/dev/null; }
	end "$(grep -c . <<<"$ids") of the friend's own came back with the save, the figures the same"
}

_one_turret() { [ "$(standing vm Turret | grep -c .)" = 1 ]; }
robot() {
	local r t safe copy
	alone; figures "alone"; safe=$SAFETY; session
	r=$(get robot); t=$(get turret)
	is "the friend's robot is put away" "$(field "$(row "${r:-none}")" disabled)" true
	is "the friend's turret is put away" "$(field "$(row "$t")" disabled)" true
	wait_for 20 _one_turret; copy=$(ws_copy_of vm "$(get host_turret)")
	is "the turrets that stand in the friend's game (the host's copy)" "$(standing vm Turret | paste -sd, -)" "$copy"
	say "the counters: $(dc vm wsputaway | grep -oE '(robotsPutAway|turretsPutAway)=[0-9]+' | paste -sd' ' -)"
	figures "in the session"; is "the defense in the friend's own world, as alone" "$SAFETY" "$safe"
	end "the robot and the turret put away, one turret, the host's, and a defense of $safe"
}

# ---- the Stimpaks ----------------------------------------------------------------------------------------------------------------
MINE=root.FilterHolder_mc.Menu_mc.PlayerInventory_mc.PlayerList_mc   # the player's side of the container menu
carried() { dc vm "count 00000014 $STIM"; }
at_bench() { dc host "count $BENCH $STIM"; }
sum() { local a b; a=$(carried); b=$(at_bench); is_int "$a" && is_int "$b" && echo $((a + b)); }
adds_up() { [ "$(sum)" = "$1" ]; }
late() { field "$(dc host 'net status')" builtLate; }
closed() { ! menu_open vm ContainerMenu; }
to_stimpak() {
	local n key
	for key in down up; do for n in $(seq 1 30); do
		rrows vm ContainerMenu $MINE | sed -n 's/^000000 //p' | head -1 | grep -q '^Stimpak' && return 0
		dc vm "pad button $key 80" >/dev/null; sleep 0.8
	done; done
	return 1
}
_copy() { COPY=$(ws_copy_of vm "$1"); [ -n "$COPY" ] && _has3d vm "$COPY"; }
stimpaks() {
	local try crate spot="" p was l0 l1 hit="" said out puts left
	session; l0=$(late); is_int "$l0" || verdict VOID "the host's net status has no builtLate="
	on_end eval 'dc vm "pad unplug"'
	rwalk host ${CRATE_SPOT:--79300 90100} 100
	for try in $(seq 1 "$TRIES"); do
		if [ -z "$spot" ]; then p=$(dc host pos); spot="$(field "$p" x) $(field "$p" y) $(field "$p" z)"; step_aside host $BENCH 350; fi
		# shellcheck disable=SC2086
		build host $CRATE $spot; crate=$MADE
		wait_for 30 _copy "$crate" || verdict VOID "the friend has no copy of the host's container $crate"
		dc vm "console player.removeitem $STIM 9999" >/dev/null; sleep 1; dc vm "console player.additem $STIM 4" >/dev/null; sleep 2   # 4: no quantity box comes up
		[ "$try" = 1 ] && { dc vm "console player.moveto $COPY 0 -300 10" >/dev/null; sleep 4; say "set-up: the friend put 300 units from the container by console; the way to it and the E are real"; }
		dc vm 'pad unplug' >/dev/null; sleep 1   # the container is opened with a real key, which the game leaves alone while a pad is in use
		ropen vm "$COPY" || verdict VOID "try $try: the friend did not open the container: $OPEN_WHY"
		was=$(sum); is_int "$was" && [ "$(carried)" = 4 ] || verdict VOID "try $try: the friend carries $(carried) Stimpaks, not 4"
		dc vm 'pad trigger l 1 150' >/dev/null; sleep 1.2
		to_stimpak || verdict VOID "try $try: no Stimpak row on the friend's side ($(rrows vm ContainerMenu $MINE | head -5 | paste -sd, -))"
		out=$REPRO_OUT/scrap-$try.txt; l1=$(late)
		( sleep "$(awk -v t="$try" 'BEGIN { print 0.1 + (t % 5) * 0.15 }')"; dc host "wsscrap $crate engine" > "$out" ) & said=$!
		for puts in 1 2 3 4; do dc vm 'pad button a 60' >/dev/null; sleep 0.15; done
		wait "$said"; grep -q '^scrapped' "$out" || verdict VOID "try $try: the host's scrap did not go through: $(cut -c1-200 "$out")"
		if ! wait_for 10 closed; then bad "try $try: the friend's menu did not close by itself"; dc vm 'pad button b 100' >/dev/null; sleep 2; fi
		sleep 4; wait_for 15 adds_up "$was"; left=$(carried)
		is "try $try: the friend's Stimpaks ($left) and the host's workbench's ($(at_bench)) add up" "$(sum)" "$was"
		say "try $try: $((4 - left)) went in; builtLate $l1, now $(late)"
		[ "$(late)" -gt "$l1" ] && { hit=$try; break; }
	done
	if [ -n "$hit" ]; then end "a put came after the scrap on try $hit, and it adds up"
	else say "not hit: no put came after the scrap in $TRIES tries (no fault, but that case is not shown)"; end "not hit in $TRIES tries; every try adds up"; fi
}

animals() {
	local mine theirs copy before p x y
	mine=$(get brahmin); session; figures "before the host's brahmin"; before=$FIGS
	is "the friend's own brahmin is put away" "$(field "$(row "$mine")" disabled)" true
	rmark host animals; person host 1; theirs=$NEW; [ -n "$theirs" ] || verdict VOID "the host's brahmin did not come"
	is "the host's brahmin is kept (persistent)" "$(field "$(rows host | grep "^$theirs ")" persistent)" true
	is "the friend's too" "$(field "$(row "$mine")" persistent)" true
	_one_brahmin() { copy=$(standing vm Brahmin); [ "$(grep -c . <<<"$copy")" = 1 ]; }
	# the copy comes once it is near the friend: both games' brahmins start where settlers arrive
	wait_for 60 _one_brahmin || {
		p=$(dc host "refinfo $theirs"); x=$(field "$p" x); y=$(field "$p" y); rwalk vm "${x%.*}" "${y%.*}" 400; wait_for 30 _one_brahmin; }
	say "the host's log: $(rsince host animals | grep "$theirs" | grep -E 'our animal of workbench' | tail -1 | cut -c1-240)"
	rsince host animals | grep -q "our animal of workbench" || bad "the host's log has no line that shares its animal"
	is "the brahmins that stand in the friend's game" "$(grep -c . <<<"$copy")" 1
	[ "$copy" != "$mine" ] || bad "the brahmin that stands is the friend's own"
	figures "with the host's brahmin's copy"; same_figures "the copy changes none of the friend's own figures" "$before"
	alone; sleep 3
	is "alone again, the brahmins that stand (the friend's own)" "$(standing vm Brahmin | paste -sd, -)" "$mine"
	# last of all: a robot spoken to counts as one that has been a companion, and those are left standing in a session
	robot=$(get robot)
	if [ -n "$robot" ]; then
		rwalk vm "$robot" 110; rpress_e vm "$robot"; sleep 3
		say "look: the robot spoken to with a real E: the crosshair named '$ROLLOVER' at $PRESS_DIST; menus open: $(menus vm)"
		dc vm 'pad button b 100' >/dev/null; sleep 1; step_aside vm "$robot" 400   # out of the talk before the next join
	fi
	end "one brahmin in the session, the host's, and the friend's own after it"
}

case $PART in
population | daily | saved | robot | stimpaks | animals) run_cap "${CAP:-2400}"; set_up; "$PART" ;;
*) sed -n '2,40p' settlement-run.sh; exit 2 ;;
esac
