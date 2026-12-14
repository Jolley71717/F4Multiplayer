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

# judge <part> <made: yes|...> <what> <host's value> <friend's value>: the part's check. Different values: FAIL (a take or pickup
# made after the welcome would have reached the host, so the lost one was made in the window). The same: PASS only when the
# friend's log shows it was made before the welcome (the fix's "made while the link is down" or "kept ... go now"); main's build
# logs nothing then, so the same values there are a VOID (made after the welcome, nothing tested)
judge() {
	local part=$1 made=$2 what=$3 hv=$4 fv=$5 inwin=""
	grep -qE "Session: .*(made while the link is down wait for the next welcome|kept while the link was down go now)" "$REPRO_OUT/vm-$part.log" && inwin=1
	if [ "$made" != yes ]; then say "CHECK $part: VOID - the real E made nothing ($(press_facts vm))"; return; fi
	if [ "$hv" != "$fv" ]; then
		tested="$tested $part"; lost="$lost $part"
		say "CHECK $part: FAIL - $what: '$hv' in the host's game, '$fv' in the friend's: made while reconnecting and never reached the host"
	elif [ -n "$inwin" ]; then
		tested="$tested $part"
		say "CHECK $part: PASS - $what: '$hv' in both games; made while the link was down (the friend's log: kept for the welcome)"
	else say "CHECK $part: VOID - $what: '$hv' in both games, and nothing shows it was made before the welcome"; fi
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
		dc vm focus >/dev/null; sleep 0.3
		drop container
		dc vm "key $VK_E 100" >/dev/null   # at once: the rejoin takes 1.5-3 s, a dev call about 1 s
		took=""; [ "$(dc vm "count $LOOT_BOX $LOOT_ITEM")" = 0 ] && took=yes
		say "(container) the take: ${took:-none} by $((SECONDS - T0))s after the drop"
		back container
		judge container "$took" "the host's mailbox" "$(dc host "count $LOOT_BOX $LOOT_ITEM")" "$(dc vm "count $LOOT_BOX $LOOT_ITEM")"
	fi
else say "container: VOID - the stack is not in both copies (host '$HB', friend '$VB')"; fi

# ---- drop 2: a loose item, and the stage (control) ----------------------------------------------------------------------------------
CANDS=$(while read -r -u 3 id name; do   # fd 3: the dev calls (ssh) read stdin
	case "$id" in FF*|'') continue;; esac
	[ "$(field "$(dc host "refinfo $id")" disabled)" = false ] || continue
	d=$(field "$(dc vm "turnto $id 300 aim")" dist); is_int "${d%.*}" || continue
	echo "${d%.*} $id $name"
done 3< <(dc vm "items 4000" | tr ';' '\n' | sed -nE "s/^ ?([0-9A-F]{8}) '([^']*)'.*/\1 \2/p") | sort -n | head -12)
STAGE=""
q=$(dc host "stages $QUEST_SILENT")
if grep -q 'not shared' <<<"$q"; then say "set-up: the stage control is skipped: the host's sQuests isn't safe"
else
	hd=$(sed -nE 's/.* done\([0-9]+\)=([0-9,]+|none).*/\1/p' <<<"$q"); vd=$(dc vm "stages $QUEST_SILENT" | sed -nE 's/.* done\([0-9]+\)=([0-9,]+|none).*/\1/p')
	for s in $QUEST_STAGES; do case ",$hd,$vd," in *",$s,"*) ;; *) STAGE=$s; break;; esac; done
	if [ -n "$STAGE" ]; then say "set-up: stage $STAGE of $QUEST_SILENT is done in neither game"; else say "set-up: the stage control is skipped: every stage of $QUEST_SILENT ($QUEST_STAGES) is done already"; fi
fi
# The nearest loose items of the plugins' that the host's game has too, tried in turn: walked to, looked at, and taken only when
# the crosshair names that item, all of it (a bottle in a vending machine named the machine)
LOOSE=""; LOOSE_NAME=""; ok=""
while read -r -u 3 d id name; do
	[ -n "$id" ] || continue
	rwalk vm "$id" 90 0.6 || { say "loose: $id '$name': the walk did not arrive ($WALKED)"; continue; }
	_look "$id"; _reach || { say "loose: $id '$name': out of reach (${LOOK_DIST:-?} u from the eye)"; continue; }
	rcross vm
	# the whole name: 'Nuka-Cola' is in 'NUKA-COLA MACHINE' too
	if [ "$CROSS_KIND" = rollover ] && [ "${CROSS_NAME,,}" = "${name,,}" ]; then LOOSE=$id; LOOSE_NAME=$name; ok=1; break; fi
	say "loose: $id '$name': the crosshair shows $CROSS"
done 3<<<"$CANDS"
if [ -z "$LOOSE" ]; then say "loose: VOID - no loose item of the plugins' near the friend could be looked at with the crosshair naming it"
else
	say "set-up: the loose item $LOOSE '$LOOSE_NAME', in both games, under the friend's crosshair"
	if [ -n "$ok" ]; then
		dc vm focus >/dev/null; sleep 0.3
		drop loose
		dc vm "key $VK_E 100" >/dev/null   # at once, as for the container
		picked=""; _gone vm "$LOOSE" && picked=yes
		# the drop can take the crosshair's rollover with it (the friend's puppets go): E again while the link is still down
		[ -n "$picked" ] || _joined || { dc vm "key $VK_E 100" >/dev/null; _gone vm "$LOOSE" && picked=yes; }
		[ -n "$STAGE" ] && ! _joined && { say "STEP (loose): the friend's game sets stage $STAGE of $QUEST_SILENT (console setstage)"; dc vm "console setstage $QUEST_SILENT $STAGE" >/dev/null; }
		say "(loose) the pickup: ${picked:-none} by $((SECONDS - T0))s after the drop"
		back loose
		hl=present; _gone host "$LOOSE" && hl=gone
		judge loose "$picked" "the host's $LOOSE '$LOOSE_NAME'" "$hl" gone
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
