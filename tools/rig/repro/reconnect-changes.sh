#!/bin/bash
# reconnect-changes.sh: what the friend's player does while their game is reconnecting reaches the host. A game's link drops (as a
# Steam timeout does; dev `net drop`: the session ends there and the connection is tried again in ~5 s, into the same session), and
# in those seconds the friend's player takes a stack from a container, or picks up a loose item. Each is in their own world at once
# and seen there only once: before the fix its report was dropped (Session::SendWorldEvents sent only while welcomed), so the host's
# world kept what the friend carries (a dupe). With the fix each is kept and sent after the next welcome into the same session
# (src/game/LinkOutbox.h). A quest stage set in the second drop (console setstage in the friend's game) went after the welcome
# before the fix too (the quests' own outbox): it is the control.
#   Scene: Concord (console coc ConcordExt, both games: console placement to reach the scene). The mailbox by the road (LOOT_BOX,
#   the smoke's loot step's: no settlement), its stack put in both copies by console additem (a from-nothing add the mod never
#   reports), and the nearest loose item of the plugins' (dev `items`) that the host's game has too.
#   Drop 1: the friend stands at the mailbox (real walks) looking at it; net drop; real E presses on its quick container (E takes
#   the highlighted stack) until the copy holds none; then the rejoin.
#   Drop 2: the friend walks to the loose item (real walk) and looks at it; net drop; a real E picks it up; the stage is set; the
#   rejoin.
#   A take or pickup made after the friend's game was welcomed again tests nothing: VOID for that part (said).
# Needs: both games joined (rig.sh join); the host's bPerPlayerLoot off (VOID otherwise: a take stays in its taker's world by
# design); for the control the host's sQuests = safe (skipped and said otherwise).
# REPRO: YES when the host's mailbox still holds the stack, or the host's loose item still lies there, after the friend is back;
# NO when both reached the host; VOID when neither could be made in the window.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 1200
LOOT_BOX=${LOOT_BOX:-000222D0}; LOOT_ITEM=${LOOT_ITEM:-0001F276}; LOOT_N=${LOOT_N:-7}
CONCORD_WAY1="-59700 72900"; CONCORD_WAY2="-60200 73600"
QUEST_SILENT=${QUEST_SILENT:-000423D5}; QUEST_STAGES=${QUEST_STAGES:-10 50 100 200}
need_session
r=$(dc host rules)
[ "$(field "$r" perPlayerLoot)" = true ] && verdict VOID "the host's bPerPlayerLoot is on: a take stays in its taker's world by design"

on_end dc vm "pad unplug"
on_end dc host "pad unplug"
_joined() { dc vm 'net status' | grep -q 'status=joined'; }
_look() { LOOK_DIST=$(field "$(dc vm "turnto $1 300 aim")" dist); sleep 0.6; }
_reach() { is_int "${LOOK_DIST%.*}" && [ "${LOOK_DIST%.*}" -le "$ACTIVATE_REACH" ]; }
_gone() { local x; x=$(dc "$1" "refinfo $2"); [ "$(field "$x" disabled)" = true ] || grep -q '^error' <<<"$x"; }
# drop: the friend's link drops now; T0 its time
drop() {
	rmark host "$1"; rmark vm "$1"
	say "STEP ($1): the friend's link drops (dev net drop)"
	local r; r=$(dc vm "net drop"); [ "$r" = dropped ] || verdict VOID "net drop said '$r'"
	T0=$SECONDS
}
# back <label>: the friend's game welcomed again; its log lines of the window said
back() {
	wait_for 40 _joined || verdict VOID "the friend's game did not rejoin within 40 s ($(dc vm 'net status' | grep -oE 'status=[a-z]+'))"
	say "($1) the friend's game is welcomed again, $((SECONDS - T0)) s after the drop"
	sleep 8
	rsince vm "$1" > "$REPRO_OUT/vm-$1.log"; rsince host "$1" > "$REPRO_OUT/host-$1.log"
	grep -E "Session: .*(kept while the link was down|wait for the next welcome|go again)|QuestSync: .*dropped" "$REPRO_OUT/vm-$1.log" | tail -4 | while read -r l; do say "($1) friend's log: $l"; done
}

say "set-up: both games to Concord (console coc ConcordExt)"
enter_both ConcordExt 14
wait_for 30 _joined || verdict VOID "the friend's game is not joined after the coc ($(dc vm 'net status' | grep -oE 'status=[a-z]+'))"
lost=""; tested=""

# ---- drop 1: the container -------------------------------------------------------------------------------------------------------
say "set-up: the mailbox stocked in both games (console $LOOT_BOX.additem $LOOT_ITEM $LOOT_N)"
dc host "console $LOOT_BOX.additem $LOOT_ITEM $LOOT_N" >/dev/null; dc vm "console $LOOT_BOX.additem $LOOT_ITEM $LOOT_N" >/dev/null; sleep 2
HB=$(dc host "count $LOOT_BOX $LOOT_ITEM"); VB=$(dc vm "count $LOOT_BOX $LOOT_ITEM")
if is_int "$HB" && is_int "$VB" && [ "$HB" -ge "$LOOT_N" ] && [ "$VB" -ge "$LOOT_N" ]; then
	say "set-up: the mailbox holds $HB (host) and $VB (friend)"
	ok=1
	for p in "$CONCORD_WAY1" "$CONCORD_WAY2" "$LOOT_BOX"; do
		# shellcheck disable=SC2086
		rwalk vm $p 90 0.9 || { say "container: VOID - the friend's walk to the mailbox did not arrive ($WALKED)"; ok=""; break; }
	done
	if [ -n "$ok" ]; then _look "$LOOT_BOX"; _reach || { say "container: VOID - the friend is out of the mailbox's reach (${LOOK_DIST:-?} u from the eye)"; ok=""; }; fi
	if [ -n "$ok" ]; then rcross vm; [ "$CROSS_KIND" = container ] || { say "container: VOID - the crosshair shows no quick container on the mailbox: $CROSS"; ok=""; }; fi
	if [ -n "$ok" ]; then
		drop container
		took=""; for i in 1 2 3 4; do
			_joined && break
			rkey vm "$VK_E" 100; sleep 0.5
			[ "$(dc vm "count $LOOT_BOX $LOOT_ITEM")" = 0 ] && { took=yes; break; }
		done
		at=$((SECONDS - T0)); late=no; _joined && late=yes
		say "(container) the take: ${took:-none} at ${at}s after the drop; welcomed again by then: $late"
		back container
		if [ "$took" != yes ]; then say "CHECK container: VOID - the E presses took nothing before the welcome ($(press_facts vm))"
		elif [ "$late" = yes ]; then say "CHECK container: VOID - the take came after the friend's game was welcomed again"
		else
			tested="$tested container"
			HA=$(dc host "count $LOOT_BOX $LOOT_ITEM"); VA=$(dc vm "count $LOOT_BOX $LOOT_ITEM")
			if [ "$HA" = "$VA" ]; then say "CHECK container: PASS - the host's mailbox holds $HA, as the friend's ($VA): the take reached the host"
			else say "CHECK container: FAIL - the host's mailbox holds $HA, the friend's $VA: the take made while reconnecting never reached the host"; lost="$lost container"; fi
		fi
	fi
else say "container: VOID - the stack is not in both copies (host '$HB', friend '$VB')"; fi

# ---- drop 2: a loose item, and the stage (control) ----------------------------------------------------------------------------------
LOOSE=""; LOOSE_NAME=""; best=""
while read -r id name; do
	case "$id" in FF*|'') continue;; esac
	[ "$(field "$(dc host "refinfo $id")" disabled)" = false ] || continue
	d=$(field "$(dc vm "turnto $id 300 aim")" dist); is_int "${d%.*}" || continue
	if [ -z "$best" ] || [ "${d%.*}" -lt "$best" ]; then best=${d%.*}; LOOSE=$id; LOOSE_NAME=$name; fi
done < <(dc vm "items 1500" | tr ';' '\n' | sed -nE "s/^ ?([0-9A-F]{8}) '([^']*)'.*/\1 \2/p")
STAGE=""
q=$(dc host "stages $QUEST_SILENT")
if grep -q 'not shared' <<<"$q"; then say "set-up: the stage control is skipped: the host's sQuests isn't safe"
else
	hd=$(sed -nE 's/.* done\([0-9]+\)=([0-9,]+|none).*/\1/p' <<<"$q"); vd=$(dc vm "stages $QUEST_SILENT" | sed -nE 's/.* done\([0-9]+\)=([0-9,]+|none).*/\1/p')
	for s in $QUEST_STAGES; do case ",$hd,$vd," in *",$s,"*) ;; *) STAGE=$s; break;; esac; done
	if [ -n "$STAGE" ]; then say "set-up: stage $STAGE of $QUEST_SILENT is done in neither game"; else say "set-up: the stage control is skipped: every stage of $QUEST_SILENT ($QUEST_STAGES) is done already"; fi
fi
if [ -z "$LOOSE" ]; then say "loose: VOID - no loose item of the plugins' within 1500 u of the friend that the host's game has too"
else
	say "set-up: the loose item $LOOSE '$LOOSE_NAME', ${best} u from the friend's eye, in both games"
	ok=1
	rwalk vm "$LOOSE" 90 0.6 || { say "loose: VOID - the walk to it did not arrive ($WALKED)"; ok=""; }
	if [ -n "$ok" ]; then _look "$LOOSE"; _reach || { say "loose: VOID - the friend is out of its reach (${LOOK_DIST:-?} u from the eye)"; ok=""; }; fi
	if [ -n "$ok" ]; then
		drop loose
		picked=""
		if ! _joined; then rpress_e vm "$LOOSE"; wait_for 2 _gone vm "$LOOSE" && picked=yes; fi
		at=$((SECONDS - T0)); late=no; _joined && late=yes
		[ -n "$STAGE" ] && ! _joined && { say "STEP (loose): the friend's game sets stage $STAGE of $QUEST_SILENT (console setstage)"; dc vm "console setstage $QUEST_SILENT $STAGE" >/dev/null; }
		say "(loose) the pickup: ${picked:-none} at ${at}s after the drop (the crosshair named '$ROLLOVER'); welcomed again by then: $late"
		back loose
		if [ "$picked" != yes ]; then say "CHECK loose: VOID - the E press picked nothing up before the welcome ($(press_facts vm))"
		elif [ "$late" = yes ]; then say "CHECK loose: VOID - the pickup came after the friend's game was welcomed again"
		else
			tested="$tested loose"
			if _gone host "$LOOSE"; then say "CHECK loose: PASS - the host's $LOOSE '$LOOSE_NAME' is gone, as in the friend's world"
			else say "CHECK loose: FAIL - the host's $LOOSE '$LOOSE_NAME' still lies there while the friend carries it"; lost="$lost loose"; fi
		fi
		if [ -n "$STAGE" ]; then
			_hstage() { case ",$(dc host "stages $QUEST_SILENT" | sed -nE 's/.* done\([0-9]+\)=([0-9,]+|none).*/\1/p')," in *",$STAGE,"*) return 0;; esac; return 1; }
			if wait_for 10 _hstage; then say "CHECK stage (control): PASS - stage $STAGE is done in the host's game"
			else say "CHECK stage (control): FAIL - stage $STAGE is not done in the host's game ($(dc host "stages $QUEST_SILENT" | cut -c1-160))"; fi
		fi
	fi
fi
rkeep host after; rkeep vm after
[ -n "$tested" ] || verdict VOID "neither the take nor the pickup could be made while the friend's game reconnected"
[ -n "$lost" ] && verdict YES "made while the friend's game reconnected and lost to the host:$lost (tested:$tested)"
verdict NO "what the friend did while reconnecting reached the host (tested:$tested)"
