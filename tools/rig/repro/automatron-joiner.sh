#!/bin/bash
# automatron-joiner.sh: Automatron's caravan at its campsite in the JOINER's game (the VM's). A Nexus report on 0.29.6: Ada and her
# caravan's robots were gone at the campsite, the dead caravan hands and the Mechanist's robots there; the reporter was the joiner.
# automatron-caravan.sh had both games freshly at the stage and never saw it; this one varies what the joiner's game goes through:
#   TRIGGER=host|vm       whose game sets DLC01MQ01 10 and 2100 by console (said: it stands for the distress signal heard)
#   VM_SPOT=far|site      where the joiner's player stands as 2100 reaches its game: far (Sanctuary) or at the campsite (placed there
#                         by console, said: its marker 3D-loaded, so 2100's fragment leaves DLC01MQ01Caravan 10 alone there)
#   LATE=0|1              1: the joiner leaves the session before the stage and joins again after it (and after the host's visit):
#                         2100 reaches it by the join's catch-up, not live
#   HOST_VISIT=0|1|leave  1: the host's player walks to the campsite (real walk) before the joiner comes, and stays there; leave: and
#                         goes back to Sanctuary by console after HOST_SETTLE s there, so the joiner's game runs them alone
#   VM_AWAY=0|1           with VM_SPOT=site: after SETTLE s there, the joiner's player is put three cells west by console and walks
#                         back (real walk), as a player who walked off and came back
# The joiner's player walks to the campsite from three cells west (placed there by console, said) when it was far. After SETTLE s at
# the campsite, in each game whose player is there: Ada (0100FF12), Porter (0100FF83), Hurtz (0100FF0F), Turing (0100FF0B) must exist,
# be enabled, not deleted, have 3D and stand within NEAR of the marker. Any missing in the joiner's game: REPRO: YES. Both games'
# QuestWatch lines (DLC01MQ01, DLC01MQ01Caravan, the actors) are kept as questwatch-<who>.log and said.
# Run on the fresh characters of rig.sh join with a fresh session file (both games freshly started), never a player's own save.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
ROBOT=${ROBOT:-01}
TRIGGER=${TRIGGER:-host}
VM_SPOT=${VM_SPOT:-far}
LATE=${LATE:-0}
HOST_VISIT=${HOST_VISIT:-0}
VM_AWAY=${VM_AWAY:-0}
SETTLE=${SETTLE:-25}
HOST_SETTLE=${HOST_SETTLE:-45}
NEAR=${NEAR:-5000}
START_CELL=${START_CELL:-"-4 5"}
WAYPOINTS=${WAYPOINTS:-"-5611,22560 -5611,24500 -4400,24300 -3000,23500"}
run_cap 1800
MQ01=${ROBOT}000806; CARAVAN=${ROBOT}00FF87; MARKER=${ROBOT}00FF89
ADA=${ROBOT}00FF12; PORTER=${ROBOT}00FF83; HURTZ=${ROBOT}00FF0F; TURING=${ROBOT}00FF0B; HAND=${ROBOT}00FF09
WANT="$ADA:Ada $PORTER:Porter $HURTZ:Hurtz $TURING:Turing"
say "trigger=$TRIGGER vm_spot=$VM_SPOT late=$LATE host_visit=$HOST_VISIT vm_away=$VM_AWAY; host's sQuests: $(grep -E '^sQuests' "$HOST_GAME/Data/F4SE/Plugins/F4Multiplayer.ini" || echo 'none (the default)')"

stages_done() { dc "$1" "stages $2" | grep -oE 'done\([0-9]+\)=[0-9,]*' | cut -d= -f2; }
has_stage() { tr ',' '\n' <<<"$(stages_done "$1" "$2")" | grep -qx "$3"; }
ref_line() { dc "$1" "refinfo $2"; }
joined() { dc vm 'net status' | grep -q 'status=joined'; }
quests_of() { say "$1: DLC01MQ01 done $(stages_done "$1" "$MQ01"); DLC01MQ01Caravan done $(stages_done "$1" "$CARAVAN"); Ada $(ref_line "$1" "$ADA" | grep -oE '(disabled|3d)=[a-z]+' | tr '\n' ' ')"; }
marker_xy() { dc "$1" "refinfo $MARKER" | grep -oE 'x=[-0-9.]+ y=[-0-9.]+' | sed 's/[xy]=//g'; }
_there() { local d; d=$(dist_xy "$(pos_of "$1")" "$(marker_xy "$1")"); is_int "$d" && [ "$d" -le 1200 ]; }

# 1. preflight
for w in host vm; do wait_ingame "$w" 5 || verdict VOID "$w is not in the game"; done
need_session
for w in host vm; do
	has_stage "$w" "$MQ01" 2100 && verdict VOID "$w has DLC01MQ01 2100 done already: fresh characters and session files first"
	[ "$(field "$(ref_line "$w" "$ADA")" disabled)" = true ] || verdict VOID "$w's Ada ($ADA) is not a disabled reference here"
	rmark "$w" run
done
on_end dc host "pad unplug"
on_end dc vm "pad unplug"

walk_leg() {
	local w=$1 r t; shift
	for t in 1 2 3; do
		r=$(bash "$RIG/walkto.sh" "$w" "$@" 2>&1 | tail -1); echo "$r"
		grep -q ': arrived ' <<<"$r" && return 0
		dc "$w" "key 0x53 700" >/dev/null; dc "$w" "key 0x41 900" >/dev/null; sleep 0.5
	done
	return 1
}
walk_route() {
	local w=$1 p
	for p in $WAYPOINTS; do walk_leg "$w" "${p%,*}" "${p#*,}" 1 250 90; done
	walk_leg "$w" "$MARKER" 1 400 90
	dc "$w" "pad unplug" >/dev/null
}
# walk_there <who>: placed three cells west by console (said), then the real walk to the campsite; VOID when it doesn't get there
walk_there() {
	local w=$1
	say "set-up: $w placed at Commonwealth $START_CELL by console (cow): outside the campsite's loaded grid"
	dc "$w" "console cow Commonwealth $START_CELL" >/dev/null; sleep 4
	wait_ingame "$w" 60 || verdict VOID "$w did not come out of the cow's load"; sleep 3
	walk_route "$w" > "$REPRO_OUT/walk-$w-$2.txt"
	say "$w walk: $(tail -1 "$REPRO_OUT/walk-$w-$2.txt")"
	scene_live "$w's player walked to the campsite" 10 _there "$w"
}
# look <who> <label>: Ada and the robots as that game has them; adds to MISSING_<who>
look() {
	local w=$1 mpos h l id name d bad miss=""
	mpos=$(marker_xy "$w")
	h=$(ref_line "$w" "$HAND")
	say "$w ($2) control: dead hand $HAND disabled=$(field "$h" disabled) 3d=$(field "$h" 3d) dead=$(field "$h" dead)"
	for e in $WANT; do
		id=${e%%:*}; name=${e#*:}
		l=$(ref_line "$w" "$id")
		if grep -q 'no such reference' <<<"$l" || [ -z "$(field "$l" ref)" ]; then miss="$miss $name(no-reference)"; say "$w: $name ($id) MISSING: no such reference"; continue; fi
		d=$(dist_xy "$(field "$l" x) $(field "$l" y)" "$mpos")
		bad=""
		[ "$(field "$l" disabled)" = false ] || bad="$bad disabled"
		[ "$(field "$l" deleted)" = false ] || bad="$bad deleted"
		[ "$(field "$l" 3d)" = true ] || bad="$bad no-3d"
		{ is_int "$d" && [ "$d" -le "$NEAR" ]; } || bad="$bad ${d:-?}u-away"
		say "$w ($2): $name ($id) disabled=$(field "$l" disabled) deleted=$(field "$l" deleted) 3d=$(field "$l" 3d) dead=$(field "$l" dead) ${d}u from the marker${bad:+ ->$bad}"
		[ -n "$bad" ] && miss="$miss $name($(echo $bad | tr ' ' ','))"
	done
	LOOKED=$miss
}

# 2. the joiner's place, and out of the session for a late join
if [ "$VM_SPOT" = site ]; then
	say "set-up: the joiner's player placed at the campsite by console (cow Commonwealth -1 5, then moveto the campsite's marker)"
	dc vm "console cow Commonwealth -1 5" >/dev/null; sleep 4; wait_ingame vm 60 || verdict VOID "vm did not come out of the cow's load"; sleep 2
	dc vm "console player.moveto $MARKER" >/dev/null; sleep 6
	scene_live "the joiner's player is at the campsite" 20 _there vm
fi
if [ "$LATE" = 1 ]; then
	say "the joiner leaves the session (net leave): the stage reaches it later by the join's catch-up"
	dc vm "net leave" >/dev/null; sleep 4
	joined && verdict VOID "the VM is still in the session after net leave"
fi

# 3. the distress signal (console, said)
say "set-up: $TRIGGER sets DLC01MQ01 ($MQ01) 10 and 2100 by console: the distress signal heard"
dc "$TRIGGER" "console setstage $MQ01 10" >/dev/null; sleep 2
dc "$TRIGGER" "console setstage $MQ01 2100" >/dev/null; sleep 3
scene_live "$TRIGGER set DLC01MQ01 2100" 20 has_stage "$TRIGGER" "$MQ01" 2100
quests_of "$TRIGGER"
if [ "$LATE" = 0 ] && [ "$TRIGGER" = host ]; then
	scene_live "the joiner took the host's DLC01MQ01 2100 live" 60 has_stage vm "$MQ01" 2100
	sleep 3; quests_of vm
elif [ "$LATE" = 0 ]; then
	scene_live "the host took the joiner's DLC01MQ01 2100 live" 60 has_stage host "$MQ01" 2100
	sleep 3; quests_of host
fi

# 4. the host's visit first
if [ "$HOST_VISIT" != 0 ]; then
	walk_there host visit
	sleep "$HOST_SETTLE"
	look host "the host's visit"; say "host's visit: missing in the host's game:${LOOKED:- none}"
	if [ "$HOST_VISIT" = leave ]; then
		say "set-up: the host goes back to Sanctuary by console (coc SanctuaryExt)"
		dc host "console coc SanctuaryExt" >/dev/null; sleep 4; wait_ingame host 60 || verdict VOID "the host did not come out of the coc"
		quests_of host
	fi
fi

# 5. the late join
if [ "$LATE" = 1 ]; then
	lobby=$(field "$(dc host 'net status')" lobby)
	{ is_int "$lobby" && [ "$lobby" != 0 ]; } || verdict VOID "the host hosts no lobby ('$lobby')"
	say "the joiner joins again (steam join): $(dc vm "steam join $lobby")"
	scene_live "the joiner is in the session again" 90 joined
	scene_live "the joiner caught up DLC01MQ01 2100" 90 has_stage vm "$MQ01" 2100
	sleep 5; quests_of vm
fi

# 6. the joiner at the campsite
if [ "$VM_SPOT" = far ]; then
	walk_there vm arrive
elif [ "$VM_AWAY" = 1 ]; then
	sleep "$SETTLE"; look vm "before walking off"; say "before walking off: missing in the joiner's game:${LOOKED:- none}"
	quests_of vm
	walk_there vm back
fi
sleep "$SETTLE"
quests_of vm
look vm "the joiner at the campsite"; MISSING=$LOOKED
if _there host; then look host "the host there too"; say "host: missing:${LOOKED:- none}"; fi

# 7. the logs
for w in host vm; do
	rsince "$w" run > "$REPRO_OUT/plugin-$w.log"
	grep -E 'QuestWatch|PlacedScenes|DLC01MQ01|0100FF12|0100FF83|0100FF0F|0100FF0B|0100FF8A|0100FF87|01000806' "$REPRO_OUT/plugin-$w.log" > "$REPRO_OUT/questwatch-$w.log"
	say "$w: $(grep -c QuestWatch "$REPRO_OUT/questwatch-$w.log") QuestWatch line(s); the warnings:"
	grep -E 'QuestWatch' "$REPRO_OUT/questwatch-$w.log" | grep -E '\[W\]' | cut -c1-300 | head -12 | while read -r x; do say "  $x"; done
done
[ -n "$MISSING" ] && verdict YES "missing at the campsite in the joiner's game:$MISSING"
verdict NO "Ada, Porter, Hurtz and Turing are at the campsite in the joiner's game"
