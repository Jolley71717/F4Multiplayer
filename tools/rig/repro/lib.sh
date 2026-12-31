#!/bin/bash
# lib.sh: what the repro scripts in this folder share (sourced, never run). Each script reproduces one reported bug on the two-game
# rig (the host PC's game and the VM's, joined over Steam, both dev channels on) with real input where a player would use it, and
# ends in one line from the plugin logs and the dev channel: "REPRO: YES" (the bug happened), "REPRO: NO" (it did not: after a fix),
# or "REPRO: VOID" (the scene could not be reached: the rig's, not a verdict). Run it before and after a fix.
#
# Rig rules (AGENTS.md): take rig.lock first and back up the ini, session and save files (tools/rig/backup.sh); no -ExecutionPolicy flags.
# Sourcing this file turns the game's own autosaves off in each game that is up (repro_autosave_off, at its end).
# Console steps used to reach a scene (coc, setpos, a settlement's owner, a quest stage) are named in the output where they happen.
# Movement is real (tools/rig/walkto.sh: the virtual pad's stick); keys are real key presses into the game's window (dev `key`);
# turning is the dev channel's `turnto` (a look, as the rig's other steps aim) or a real mouse move. A container (a box, a corpse
# with loot) opens with R, Transfer, not E: with one under the crosshair the HUD shows its quick container, where E takes the
# highlighted item (ropen; rcross reads what the HUD shows).
#
# A run that tests nothing ends early, as VOID (never a pass), so it gives the rig back (see "runs that test nothing" at the end):
#   scene_live <label> <seconds> <check...>   what must happen early for the run to mean anything (an NPC in combat with the
#                                             stand-in, the friend hit, the cell changed after a door): VOID at once when the
#                                             check has not succeeded in that time, with the last log lines of both games
#   idle_watch <regex> <seconds>              opt-in: VOID (stalled) when neither game's plugin log has a line matching the regex
#                                             for that long; `idle_watch off` before a quiet stretch that is meant to be quiet
#   run_cap <seconds>                         the run's time cap (REPRO_CAP, 3600 s by default; every run has one): VOID past it
#   on_end <command...>                       an end step (god mode off, a log level back): run once however the run ends, a
#                                             verdict, a watchdog, a time cap, Ctrl-C or an error. Use it, not a trap of your own
# A run ended this way runs its end steps (and stops a walk it left going), and exits 2 like any VOID; rig.lock is never touched
# here, so its holder frees it as after any run.
RIG=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$RIG/env.sh"
REPRO_NAME=${REPRO_NAME:-$(basename "$0" .sh)}
REPRO_OUT=${REPRO_OUT:-$CHECKS/repro-$REPRO_NAME-$(date +%m%d-%H%M%S)}
mkdir -p "$REPRO_OUT"
VK_E=0x45; VK_R=0x52; VK_ENTER=0x0D; VK_TAB=0x09; VK_LEFT=0x25; VK_UP=0x26; VK_RIGHT=0x27; VK_DOWN=0x28; VK_SPACE=0x20

# say <text>: a line of the run's output, also kept in $REPRO_OUT/run.log
say() { echo "$(date +%T) $*" | tee -a "$REPRO_OUT/run.log"; }
# field <text> <name>: the value of name=value in a dev-channel reply (as assert.sh's)
field() { grep -oE "(^|[] [(;|,:])$2=[^] ;|,)]*" <<<"$1" | head -1 | sed 's/^[^=]*=//'; }
is_int() { [[ $1 =~ ^-?[0-9]+$ ]]; }
# wait_for <seconds> <command...>: until the command succeeds, every 0.5 s. Seconds with a fraction (2.5) are rounded up: bash's
# arithmetic takes whole numbers only, and a fraction there stopped the whole calling command with a syntax error
wait_for() {
	local s=${1%%.*} end; [[ $1 == *.* ]] && s=$((${s:-0} + 1)); is_int "$s" || s=0; end=$((SECONDS + s)); shift
	while :; do "$@" && return 0; [ $SECONDS -ge "$end" ] && return 1; sleep 0.5; done
}
wait_ingame() { local i; for i in $(seq 1 "${2:-60}"); do dc "$1" status | grep -q 'ingame=true' && return 0; sleep 2; done; return 1; }
other_game() { [ "$1" = host ] && echo vm || echo host; }

# ---- the plugin logs ------------------------------------------------------------------------------------------------------------
# rlog <who> [lines]: that game's plugin log (all of it, or its last lines), flushed first
rlog() {
	dc "$1" "log flush" >/dev/null
	if [ "$1" = host ]; then
		if [ -n "$2" ]; then tail -n "$2" "$HOST_F4SE/F4Multiplayer.log"; else cat "$HOST_F4SE/F4Multiplayer.log"; fi
	else
		vmssh "Get-Content \"\$env:USERPROFILE\\Documents\\My Games\\Fallout4\\F4SE\\F4Multiplayer.log\"${2:+ -Tail $2}"
	fi | tr -d '\r'
}
# rmark <who> [tag]: remember how long that game's log is now; rsince <who> [tag]: the lines written since (a log that got shorter
# is a new game's: all of it)
rmark() { rlog "$1" | wc -l > "$REPRO_OUT/mark-$1${2:+-$2}"; }
rsince() {
	local m; m=$(cat "$REPRO_OUT/mark-$1${2:+-$2}" 2>/dev/null || echo 0)
	rlog "$1" | awk -v m="$m" 'NR == 1 { all = $0 } { l[NR] = $0 } END { s = (NR < m) ? 1 : m + 1; for (i = s; i <= NR; i++) print l[i] }'
}
# rkeep <who> <name>: that game's whole log kept as $REPRO_OUT/<name>-<who>.log
rkeep() { rlog "$1" > "$REPRO_OUT/$2-$1.log"; }

# ---- what the player sees (read from the menus' display objects: dev `gfx`, which writes them to the plugin log) ---------------
# rrows <who> <menu> <path of a list>: the rows that list draws now, one a line as "<text color> <name>" (color=000000: the selected
# one). Only this read's own log lines, and no row whose clip is hidden: a list that got shorter keeps its old rows' texts in hidden
# clips, which still say visible=true themselves ("Item": a row never used).
rrows() {
	rmark "$1" rrows; dc "$1" "gfx $2 $3 4" >/dev/null
	rsince "$1" rrows | tr -d '\r' | awk -v L="gfx: $3." '
		{ i = index($0, L); if (!i) next; s = substr($0, i + 5); p = s; sub(/ .*/, "", p) }
		s ~ /^[^ ]* x=.* visible=false/ { hid[p] = 1; next }
		p !~ /textField$/ || !match(s, / text=\047.*\047 color=[0-9A-Fa-f]+/) { next }
		{ q = p; while (sub(/\.[^.]*$/, "", q)) if (q in hid) next
		  t = substr(s, RSTART + 7, RLENGTH - 7); c = t; sub(/.*\047 color=/, "", c); sub(/\047 color=[0-9A-Fa-f]+$/, "", t); if (t != "Item") print c, t }'
}
# rgfx_text <who> <menu> <path> <depth> <regex on the object's path>: the texts of the matching display objects, one a line. The last
# dump alone: an empty list gives nothing, not the text it held before (2026-12-24)
rgfx_text() {
	dc "$1" "gfx $2 $3 $4" >/dev/null
	rlog "$1" 400 | grep "gfx: $3" | awk -v p="gfx: $3 " 'index($0, p) { b = "" } { b = b $0 "\n" } END { printf "%s", b }' | grep -E "gfx: [^ ]*$5[^ ]* " | grep -oE "visible=[a-z]+ .*text='.*' color=" | sed -E "s/visible=([a-z]+) .*text='/\1 /; s/' color=$//" | tail -40
}
# rhud <who>: the HUD's messages now (the notifications at the top left), visible ones only, "|"-joined
rhud() { rgfx_text "$1" HUDMenu root.HUDNotificationsGroup_mc.Messages_mc 4 MessageText_tf | awk '$1 == "true" { $1 = ""; print substr($0, 2) }' | sort -u | paste -sd'|' -; }
# rmsgbox <who>: the open message box's body text, or empty
rmsgbox() { menu_open "$1" MessageBoxMenu || return 0; rgfx_text "$1" MessageBoxMenu root.Menu_mc 1 Body_tf | tail -1 | cut -d' ' -f2-; }
# rcross <who>: what the HUD shows under the crosshair now (in this shell: not in $(...)). The HUD names a thing one of two ways:
#   rollover    the name and E's word under the crosshair (a door, an NPC, a workbench, furniture): RolloverWidget_mc
#   container   the quick container beside the crosshair (a box or a corpse with things in it): its name over the list of what it
#               holds, QuickContainerWidget_mc. The rollover stays hidden then. Here E takes the highlighted item and opens
#               nothing; R (Transfer) opens the container menu (ropen)
#   none        nothing in the activate pick's reach under the crosshair
# CROSS_KIND, CROSS_NAME, CROSS_ITEMS (the list's rows shown), CROSS_HINTS (the quick container's button hints, "|"-joined), CROSS
# (all of it in a line, for a report). Three `gfx` dumps (the centre group's widgets, the quick container's, the rollover's) read
# back from the plugin log
rcross() {
	local who=$1 r
	CROSS_KIND=none; CROSS_NAME=""; CROSS_ITEMS=0; CROSS_HINTS=""
	r=$(dc "$who" "gfx HUDMenu root.CenterGroup_mc 1")
	case "$r" in error*|"") CROSS="not read ('$r')"; return 1 ;; esac
	dc "$who" "gfx HUDMenu root.CenterGroup_mc.QuickContainerWidget_mc 3" >/dev/null
	dc "$who" "gfx HUDMenu root.CenterGroup_mc.RolloverWidget_mc 1" >/dev/null
	IFS=$'\037' read -r CROSS_KIND CROSS_NAME CROSS_ITEMS CROSS_HINTS r < <(rlog "$who" 600 | _cross_parse)
	CROSS_KIND=${CROSS_KIND:-none}; CROSS_ITEMS=${CROSS_ITEMS:-0}
	case "$CROSS_KIND" in
		container) CROSS="the quick container '$CROSS_NAME' ($CROSS_ITEMS row(s) shown${CROSS_HINTS:+; hints '$CROSS_HINTS'})" ;;
		rollover) CROSS="the rollover '$CROSS_NAME'" ;;
		*) CROSS="nothing (the crosshair itself ${r:-?})" ;;
	esac
}
# _cross_parse: (stdin: a plugin log's tail) the last centre-group dump, as kind, name, rows, hints, crosshair, split by \037 (a
# tab would merge empty fields in read). A widget shows when visible=true with alpha above 0 (the HUD fades them; the F4MP
# panel in the middle hides them by alpha)
_cross_parse() {
	awk '
		{ i = index($0, "gfx: "); if (!i) next; s = substr($0, i + 5); sp = index(s, " "); if (!sp) next; p = substr(s, 1, sp - 1); rest = substr(s, sp + 1) }
		rest ~ /^type=/ { if (p == "root.CenterGroup_mc") { q = 0; ro = 0; rv = 0; rn = ""; qn = ""; rows = 0; hints = ""; cross = "?" } next }   # a dump begins
		{
			v = (index(rest, "visible=true") > 0); j = index(rest, " alpha="); a = 0
			if (j) { a = substr(rest, j + 7); sub(/ .*/, "", a); a += 0 }
			t = ""; k = index(rest, " text=\047")
			if (k) { t = substr(rest, k + 7); if (match(t, /\047 color=[0-9A-Fa-f]+ embed=/)) t = substr(t, 1, RSTART - 1) }
		}
		p == "root.CenterGroup_mc.QuickContainerWidget_mc" { q = v && a > 0 }
		p == "root.CenterGroup_mc.RolloverWidget_mc" { ro = v && a > 0 }
		p == "root.CenterGroup_mc.HUDCrosshair_mc" { cross = (v && a > 0) ? "shown" : "hidden" }
		p == "root.CenterGroup_mc.RolloverWidget_mc.RolloverName_tf" { rv = v; rn = t }
		p ~ /QuickContainerWidget_mc\.ListHeaderAndBracket_mc\.ContainerName_mc\.textField_tf$/ { qn = t }
		p ~ /QuickContainerWidget_mc\.ListItems_mc\.ItemText[0-9]+$/ && v { rows++ }
		p ~ /QuickContainerWidget_mc\.ButtonHintBar_mc\./ && v && t ~ /[^ ]/ { hints = hints (hints == "" ? "" : "|") t }
		END {
			if (q) printf "container\037%s\037%d\037%s\037%s\n", qn, rows, hints, cross
			else if (ro && rv && rn ~ /[^ ]/) printf "rollover\037%s\0370\037\037%s\n", rn, cross
			else printf "none\037\0370\037\037%s\n", cross
		}'
}
# rrollover <who>: what the crosshair names: the rollover's name, or the quick container's (a box, a corpse with loot) when that is
# what the HUD shows ("" when it names nothing)
rrollover() { rcross "$1"; echo "$CROSS_NAME"; }
menu_open() { dc "$1" menus | grep -qE "open=([^ ]*,)?$2:"; }
menus() { dc "$1" menus | grep -oE 'open=[^ ]*' | sed 's/^open=//'; }

# ---- real input ------------------------------------------------------------------------------------------------------------------
# rkey <who> <vk> [ms]: a real key press into that game's window (brought to the front first). KEY_SAID: the dev channel's answer
# ("pressing 45 for 100 ms front=yes"; a key sent with another window in front is dropped: front=no names that window)
# With the host's PC locked no key reaches its game (front=no): the pad's button for that key is pressed instead, where there is one.
rkey() {
	local b=""; dc "$1" focus >/dev/null; sleep 0.3; KEY_SAID=$(dc "$1" "key $2 ${3:-80}")
	[ "$1" = host ] && [[ $KEY_SAID == *front=no* ]] || return 0
	case $2 in "$VK_E" | "$VK_ENTER") b=a ;; "$VK_R") b=x ;; "$VK_TAB") b=b ;; "$VK_UP") b=up ;; "$VK_DOWN") b=down ;; "$VK_LEFT") b=left ;; "$VK_RIGHT") b=right ;; esac
	[ -z "$b" ] || KEY_SAID="$KEY_SAID; the pad's $b instead: $(dc "$1" "pad button $b ${3:-80}")"
}
# rquicksave <who>, rquickload <who>: the game's quick save (a real F5) and quick load (a real F9), as a player saves and loads;
# 0 when that game's plugin log says the save was written (QUICK_SAVED: its line) or the load began (QUICK_LOADED: its line),
# within 20 s (a load then waits for the game to be back in play). A quick load loads the newest save: make it right after the
# quick save it is meant to load. Not the console's `save` or `load` mid-run: those run inside the console's queued command, and
# a console command the mod queues during them (an evp as a mirrored NPC is let go of for the save) can make the engine move its
# queue and free the command it is still running. The VM's game crashed so three times on 2026-12-05 (OutputInfoStream::Seek
# under Console::ExecuteQueuedCommand, right after a console save or load).
VK_F5=0x74; VK_F9=0x78
_rlog_line() { rsince "$1" "$2" | grep -E "$3" | tail -1 | cut -c1-200; }
rquicksave() {
	local k; QUICK_SAVED=""; rmark "$1" quicksave; rkey "$1" $VK_F5 80
	for k in $(seq 1 10); do sleep 2; QUICK_SAVED=$(_rlog_line "$1" quicksave 'Save: .* written \(') && [ -n "$QUICK_SAVED" ] && return 0; done
	return 1
}
rquickload() {
	local k; QUICK_LOADED=""; rmark "$1" quickload; rkey "$1" $VK_F9 80
	for k in $(seq 1 10); do sleep 2; QUICK_LOADED=$(_rlog_line "$1" quickload 'Save: loading ') && [ -n "$QUICK_LOADED" ] && break; done
	[ -n "$QUICK_LOADED" ] && sleep 10 && wait_ingame "$1" 60
}
# rwalk <who> <ref | x y> [radius] [speed]: that player walks there (the pad's stick); 0 = arrived (or as near as the walk got: WALKED).
# A ref is 8 hex digits (one of only decimal digits, 00057280, is a ref, never a coordinate). A walk stuck on a wall hundreds of
# units off also gives 0: before a key at the ref, check the reach (ropen does; rpress_e's PRESS_DIST)
rwalk() {
	local who=$1 r s; shift
	_REPRO_WALKING="$_REPRO_WALKING $who"   # a run ended mid-walk stops this walk (_repro_end_steps)
	if [ $# -ge 2 ] && ! [[ $1 =~ ^[0-9A-Fa-f]{8}$ ]] && is_int "${1%.*}" && is_int "${2%.*}"; then WALKED=$(bash "$RIG/walkto.sh" "$who" "$1" "$2" "${4:-0.8}" "${3:-120}" 40 2>&1 | tail -1); else WALKED=$(bash "$RIG/walkto.sh" "$who" "$1" "${3:-0.8}" "${2:-120}" 40 2>&1 | tail -1); fi
	dc "$who" "pad unplug" >/dev/null; _REPRO_WALKING=${_REPRO_WALKING/ $who/}
	grep -qE ': (arrived|stuck) ' <<<"$WALKED"
}
# rpress_e <who> <ref>: that player looks at the reference (from the eye to the middle of its 3D) and presses E (a door, an NPC, a
# workbench, furniture: for a container use ropen, E there takes an item). ROLLOVER: what the crosshair named before the press;
# PRESS_DIST: the eye's distance to the aim point (E reaches ACTIVATE_REACH); CROSS: what the HUD showed; press_facts says more
rpress_e() {
	PRESS_DIST=$(field "$(dc "$1" "turnto $2 300 aim")" dist); sleep 0.8
	rcross "$1"; ROLLOVER=$CROSS_NAME
	rkey "$1" "$VK_E" 100
}
# press_facts <who>: why a real key may have done nothing, in a line: the menus open, the input layers with Activate off (a
# script's DisablePlayerControls, a menu's), the player controls' block, the input contexts, and whether the last key went to the
# game's window
press_facts() {
	local c l n u v off="" front
	c=$(dc "$1" controls)
	while IFS= read -r l; do
		[ -n "$l" ] || continue
		n=${l#*\'}; n=${n%%\'*}; u=${l##*\'=}; u=${u%%/*}
		if [ "${u:0:1}" = - ]; then v=$((-16#${u:1})); else v=$((16#$u)); fi
		(( (v & 4) == 0 )) && off="$off${off:+,}'$n'"   # USER_EVENT_FLAG::kActivate
	done < <(grep -oE "[0-9]+'[^']*'=-?[0-9A-Fa-f]+/" <<<"$c")
	front=$(grep -oE 'front=(yes|no.*)' <<<"$KEY_SAID")
	# the control map's input contexts, the last on top (0 the world's; 19 the quick container's, 1B the workbench's rollover): a
	# menu's left on top takes the keys as its own
	echo "menus '$(menus "$1")'; activate ${off:+off by layers }${off:-on}; input $(grep -oE 'block=[a-z]+' <<<"$c" | head -1); contexts $(grep -oE 'stack=[^ ]*' <<<"$c" | cut -d= -f2); last key ${front:-not sent}"
}
# ropen <who> <ref> [name]: that player opens a container (a box, a workbench's store, a corpse) with a real key, as a player does.
# The player looks at its middle (turnto aim); when the eye is past ACTIVATE_REACH from it, walks closer (the pad: to the ref, then
# to OPEN_SPOTS spots OPEN_STAND units round it, nearest first) and looks again. Then the key the HUD offers for it: on the quick
# container (a box or corpse with things in it) R, Transfer (E would take the highlighted item and open nothing); on a rollover
# (one the HUD names alone: an empty box) E; under nothing no key: the look a little higher, then lower (and after all three one R
# at its middle anyway). With a name, a crosshair on something else (the friend's stand-in in front of it) gets no key.
# 0 = the container menu is open. OPENED_BY: by which key on what; OPEN_WHY (1): why no real key opened it, each look's distance
# and what the HUD showed, the box's state (locked, its activation blocked) and press_facts. Never a console activate: a script
# that falls back to one says so with OPEN_WHY
ACTIVATE_REACH=${ACTIVATE_REACH:-170}   # the eye's distance to a thing's middle that E reaches (fActivatePickLength 180 in 1.11.240)
OPEN_WAIT=${OPEN_WAIT:-2.5}             # s a key is given to open the container menu
OPEN_STAND=${OPEN_STAND:-80}            # u from the ref's middle to the spots walked to when the straight walk ends out of reach
OPEN_SPOTS=${OPEN_SPOTS:-2}             # how many of those spots
ropen() {
	local who=$1 ref=$2 want=${3:-} a spots=() s i=0 tried="" box f
	OPENED_BY=""; OPEN_WHY=""
	menu_open "$who" ContainerMenu && { OPENED_BY="none (its container menu was open already)"; return 0; }
	_ropen_look "$who" "$ref" aim
	if ! _ropen_near; then
		rwalk "$who" "$ref" 110; _ropen_look "$who" "$ref" aim
		if ! _ropen_near; then
			mapfile -t spots < <(_ropen_spots "$who" "$ref")
			for s in "${spots[@]}"; do
				[ $i -ge "$OPEN_SPOTS" ] && break; i=$((i + 1))
				# shellcheck disable=SC2086
				rwalk "$who" $s 20 0.5; _ropen_look "$who" "$ref" aim; _ropen_near && break
			done
		fi
	fi
	if ! _ropen_near; then
		box=$(dc "$who" "refinfo $ref")
		OPEN_WHY="out of reach: the eye ${LOOK_DIST:-?} from its middle (E reaches $ACTIVATE_REACH) after the walks (the last: $WALKED); the player $(_ropen_where "$who" "$box")"
		return 1
	fi
	for a in aim "aim 15" "aim -15"; do   # its middle, then a little higher and lower
		# a menu that opened after the last key's wait: another key now would be the menu's (E takes an item there)
		[ "$a" = aim ] || ! menu_open "$who" ContainerMenu || { OPENED_BY="the last key, late (tries:$tried)"; return 0; }
		[ "$a" = aim ] || _ropen_look "$who" "$ref" "$a"
		rcross "$who"
		tried="$tried $a at ${LOOK_DIST:-?} from the eye: $CROSS"
		if [ "$CROSS_KIND" = none ]; then tried="$tried, no key;"; continue; fi
		if [ -n "$want" ] && ! grep -qiF -- "$want" <<<"$CROSS_NAME" && ! grep -qiF -- "$CROSS_NAME" <<<"$want"; then tried="$tried, not '$want': no key;"; continue; fi
		if [ "$CROSS_KIND" = container ]; then
			rkey "$who" "$VK_R" 100
			wait_for "$OPEN_WAIT" menu_open "$who" ContainerMenu && { OPENED_BY="a real R (Transfer) on $CROSS"; return 0; }
			tried="$tried, R opened nothing"
			[ "$CROSS_ITEMS" -gt 0 ] && { tried="$tried;"; continue; }   # E would take the highlighted item
		fi
		rkey "$who" "$VK_E" 100
		wait_for "$OPEN_WAIT" menu_open "$who" ContainerMenu && { OPENED_BY="a real E on $CROSS"; return 0; }
		tried="$tried, E opened nothing;"
	done
	# The HUD read nothing at every look, yet the eye is in reach: one R anyway (no E: on a quick container rcross misread it would
	# take an item), so a misread HUD shows up as such and not as a box that never opens
	if ! grep -q 'R opened\|E opened' <<<"$tried"; then
		_ropen_look "$who" "$ref" aim; rkey "$who" "$VK_R" 100
		wait_for "$OPEN_WAIT" menu_open "$who" ContainerMenu && { OPENED_BY="a real R with the HUD read as naming nothing (rcross misread it?): $tried"; return 0; }
		tried="$tried then R at its middle anyway: nothing;"
	fi
	box=$(dc "$who" "refinfo $ref"); f=$(field "$box" extraFlags)
	if [[ $f =~ ^[0-9A-Fa-f]+$ ]] && (( 16#$f & 1 )); then f="blocked (BlockActivation: neither E nor console activate opens it)"; else f=free; fi
	OPEN_WHY="no real key opened it:$tried the box: locked=$(field "$box" locked) disabled=$(field "$box" disabled) activation $f; $(press_facts "$who")"
	return 1
}
# _ropen_look <who> <ref> <aim...>: turnto with that aim; LOOK_DIST: the eye's distance to the aim point
_ropen_look() { LOOK_DIST=$(field "$(dc "$1" "turnto $2 300 $3")" dist); sleep 0.8; }
_ropen_near() { is_int "${LOOK_DIST%.*}" && [ "${LOOK_DIST%.*}" -le "$ACTIVATE_REACH" ]; }
# _ropen_spots <who> <ref>: 8 spots OPEN_STAND units round the ref's 3D (its place without one), the nearest the player first
_ropen_spots() {
	local ri cx cy; ri=$(dc "$1" "refinfo $2")
	cx=$(field "$ri" 3dx); cy=$(field "$ri" 3dy); [ -n "$cx" ] || { cx=$(field "$ri" x); cy=$(field "$ri" y); }
	[ -n "$cx" ] || return 0
	awk -v c="$cx $cy" -v d="$OPEN_STAND" -v f="$(pos_of "$1")" 'BEGIN{split(c,p," "); split(f,q," "); for (i=0;i<8;i++) {a=i*3.14159265/4; x=p[1]+cos(a)*d; y=p[2]+sin(a)*d; printf "%d %d %d\n", (x-q[1])^2+(y-q[2])^2, x, y}}' | sort -n | awk '{print $2" "$3}'
}
# _ropen_where <who> <refinfo>: how far the player stands from the box on the ground and above or below it
_ropen_where() {
	local p bz pz; p=$(dc "$1" pos); bz=$(field "$2" 3dz); bz=${bz:-$(field "$2" z)}; pz=$(field "$p" z)
	echo "stands $(dist_xy "$(field "$p" x) $(field "$p" y)" "$(field "$2" x) $(field "$2" y)") u from it on the ground, its feet $(awk -v a="$pz" -v b="$bz" 'BEGIN{if (a=="" || b=="") {print "?"; exit} d=a-b; printf "%d u %s", (d<0?-d:d), (d<0?"below it":"above it")}')"
}
pos_of() { local p; p=$(dc "$1" pos); echo "$(field "$p" x) $(field "$p" y)"; }
dist_xy() { awk -v a="$1" -v b="$2" 'BEGIN{split(a,p," "); split(b,q," "); if (p[1]=="" || q[1]=="") {print ""; exit} printf "%d", sqrt((q[1]-p[1])^2+(q[2]-p[2])^2)}'; }
# step_aside <who> <ref> [dist]: that player walks (the pad) dist units (400) further from the reference, straight away from it,
# so their stand-in in the other game is out of the way of a walk to it and of an E pressed at it
step_aside() {
	local ri to; ri=$(dc "$1" "refinfo $2")
	to=$(awk -v a="$(pos_of "$1")" -v b="$(field "$ri" x) $(field "$ri" y)" -v d="${3:-400}" 'BEGIN{split(a,p," "); split(b,q," "); if (p[1]=="" || q[1]=="") exit; dx=p[1]-q[1]; dy=p[2]-q[2]; l=sqrt(dx*dx+dy*dy); if (l<1) {dx=1; dy=0; l=1} printf "%d %d", p[1]+dx/l*d, p[2]+dy/l*d}')
	[ -n "$to" ] || return 1
	# shellcheck disable=SC2086
	rwalk "$1" $to 80
}
# doors_near <who>: the doors (dev refs 32) within 4000 units of that player, nearest first
doors_near() {
	local p; p=$(pos_of "$1")
	dc "$1" "refs 32 4000" | tr ';' '\n' | awk -v p="$p" '{ split(p, q, " "); n = split($0, w, " "); for (i = 1; i <= n; i++) if (w[i] == "at") { id = $1; gsub(/[^0-9A-F]/, "", id); printf "%d %s\n", (w[i+1]-q[1])^2 + (w[i+2]-q[2])^2, id } }' | sort -n | awk '{ print $2 }'
}
cell_of() { field "$(dc "$1" status)" cell; }
# go_through <who> <label> [door...]: that player walks (the pad) to each door given, else the 4 nearest, and opens it (E) until
# their cell changes: a load door gone through. WENT: that door. 1 when none took the player elsewhere.
go_through() {
	local who=$1 label=$2 c0 d; shift 2
	c0=$(cell_of "$who"); WENT=""
	for d in ${*:-$(doors_near "$who" | head -4)}; do
		say "$label: $who walks to door $d (the pad) and opens it (E)"
		rwalk "$who" "$d" 150 || say "$label: the walk ended short ($WALKED)"
		rpress_e "$who" "$d"
		say "$label: $who pressed E on '$ROLLOVER' (the eye ${PRESS_DIST:-?} from its middle; E reaches $ACTIVATE_REACH)"
		sleep 8; wait_ingame "$who" 60
		[ "$(cell_of "$who")" != "$c0" ] && { WENT=$d; return 0; }
		say "$label: $who is still in cell $c0 (not a load door, or it did not open)"
	done
	return 1
}

# ---- workshop mode's own menu, by its keys ---------------------------------------------------------------------------------------
# The build menu's path ("STRUCTURES >  WOOD >  FLOORS") and the item named, read from WorkshopMenu's display objects; the held
# ghost from dev `workshop`. Right/Left move along a level, Enter goes down a level (on a leaf level it hands the first item's
# ghost), Tab goes up, but Tab with a placed piece highlighted asks to store it: so the player looks up at the sky first.
ws_state() { dc "$1" workshop; }
ws_path() { rgfx_text "$1" WorkshopMenu root.WorkshopBase_mc.DisplayPathBase_mc 1 DisplayPath_tf | tail -1 | cut -d' ' -f2- | sed 's/  */ /g'; }
ws_last() { ws_path "$1" | awk -F'>' '{print $NF}' | sed 's/^ *//; s/ *$//'; }
# ws_nav <who> <name>...: from the level the menu is at, each name in turn: Left to the level's start, Right until it is the
# highlighted one, Enter. 1 (WS_NAV says where) when a name is not found
ws_nav() {
	local who=$1 name i last p seen ms; shift
	for name in "$@"; do
		seen=""
		last=$(ws_last "$who")
		# a press held too long counts as two on a fast PC and steps over a name (the host, 2026-12-31): each new walk along the level is by shorter ones
		for ms in 80 40 25 15; do
			if [ "$last" != "$name" ]; then for i in $(seq 1 30); do dc "$who" "key $VK_LEFT $((ms < 60 ? ms : 60))" >/dev/null; sleep 0.25; done; sleep 0.4; fi
			for i in $(seq 1 25); do last=$(ws_last "$who"); case "$seen" in *"|$last|"*) ;; *) seen="$seen|$last|" ;; esac; [ "$last" = "$name" ] && break; dc "$who" "key $VK_RIGHT $ms" >/dev/null; sleep 0.6; done
			[ "$last" = "$name" ] && break
		done
		if [ "$last" != "$name" ]; then WS_NAV="'$name' not found (at '$(ws_path "$who")'; the names on that level: $seen)"; return 1; fi
		p=$(ws_path "$who"); dc "$who" "key $VK_ENTER 80" >/dev/null; sleep 1
		# a press can be lost (the first a pad sends is): a row of the menu that did not open is pressed once more, but never the last name, which may be a piece
		[ "$name" = "${!#}" ] || [ "$(ws_path "$who")" != "$p" ] || { dc "$who" "key $VK_ENTER 80" >/dev/null; sleep 1; }
	done
	WS_NAV="at '$(ws_path "$who")'"
}
# ws_top <who>: the player looks up (a real mouse move) and Tabs up to the menu's top level. A placed piece still highlighted (the
# highlight stays on the last piece the crosshair passed, even with the look in the sky) would take the Tab as "Store it in the
# workshop?": the player turns (mouse 400 px) until nothing is highlighted first, and a Store box that opens anyway is answered No
ws_top() {
	local who=$1 i s; dc "$who" focus >/dev/null
	menu_open "$who" MessageBoxMenu && { dc "$who" "key $VK_DOWN 80" >/dev/null; sleep 0.4; dc "$who" "key $VK_ENTER 80" >/dev/null; sleep 1; }
	dc "$who" "mouse 0 -1500" >/dev/null; sleep 0.8
	for i in 1 2 3 4 5 6 7 8 9 10; do
		case "$(ws_path "$who")" in *">"*) ;; *) return 0;; esac
		s=$(ws_state "$who")
		if [ "$(field "$s" held)" = 00000000 ] && [ "$(field "$s" selected)" != 00000000 ]; then dc "$who" "mouse 400 0" >/dev/null; sleep 0.8; continue; fi
		dc "$who" "key $VK_TAB 80" >/dev/null; sleep 1
		menu_open "$who" MessageBoxMenu && { dc "$who" "key $VK_DOWN 80" >/dev/null; sleep 0.4; dc "$who" "key $VK_ENTER 80" >/dev/null; sleep 1; }
	done
	case "$(ws_path "$who")" in *">"*) return 1;; esac
}
# pitch_down <who> <degrees>: real mouse moves (up or down, 150 px a time) until the look is about that many degrees down
# look_by <who> <dx> <dy>: a turn by the mouse; by the controller's stick when that moved nothing (a locked PC sends no mouse)
look_by() {
	local who=$1 dx=$2 dy=$3 a b x=0 y=0
	a=$(dc "$who" "refinfo 00000014" | grep -oE " r[xz]=[^ ]*"); dc "$who" "mouse $dx $dy" >/dev/null; sleep 0.4
	b=$(dc "$who" "refinfo 00000014" | grep -oE " r[xz]=[^ ]*"); [ "$a" = "$b" ] || return 0
	[ "$dx" -eq 0 ] || { [ "$dx" -gt 0 ] && x=0.5 || x=-0.5; }
	[ "$dy" -eq 0 ] || { [ "$dy" -gt 0 ] && y=-0.4 || y=0.4; }   # the stick's down is minus
	dc "$who" "pad stick r $x $y $([ "$dx" -eq 0 ] && echo 130 || echo 250)" >/dev/null; sleep 0.3
}
pitch_down() {
	local who=$1 want=$2 i rx; dc "$who" focus >/dev/null
	for i in $(seq 1 40); do
		rx=$(field "$(dc "$who" 'refinfo 00000014')" rx); rx=${rx%.*}; is_int "$rx" || return 1
		[ "$rx" -ge $((want - 6)) ] && [ "$rx" -le $((want + 6)) ] && return 0
		if [ "$rx" -lt "$want" ]; then look_by "$who" 0 150; else look_by "$who" 0 -150; fi
	done
}
# ws_green <who>: the held ghost brought to a spot where it may be put down: at a look of 25, then 35, then 15 degrees down, the
# player turns (real mouse moves, 400 px = about 45 degrees a time, up to 9: a full turn) until the game says it may (canPlace).
# 0 = green
ws_green() {
	local who=$1 p i; dc "$who" focus >/dev/null
	for p in 25 35 15; do
		pitch_down "$who" "$p"
		for i in $(seq 1 9); do [ "$(field "$(ws_state "$who")" canPlace)" = true ] && return 0; look_by "$who" 400 0; sleep 0.5; done
	done
	[ "$(field "$(ws_state "$who")" canPlace)" = true ]
}
# rwalk_bench <who> <bench>: that player walks (real walk) to within reach of the workbench; when the straight line is blocked
# (Sanctuary's houses, and the pieces earlier runs put down west of the bench), by way of the open ground north of it. 0 = in reach
# (130 u). BENCH_DIST: how far it ended
rwalk_bench() {
	local who=$1 b=$2 bx by route wp wps
	read -r bx by <<<"$(field "$(dc "$who" "refinfo $b")" x) $(field "$(dc "$who" "refinfo $b")" y)"
	for route in "" "-78950 89850" "-79100 90250,-78950 89850" "-79600 90300,-79100 90250,-78950 89850"; do
		IFS=, read -ra wps <<<"$route"
		for wp in "${wps[@]}"; do rwalk "$who" $wp 80; done
		rwalk "$who" "$b" 95 0.6
		BENCH_DIST=$(dist_xy "$(pos_of "$who")" "${bx%.*} ${by%.*}")
		[ "${BENCH_DIST:-9999}" -le 130 ] && return 0
	done
	return 1
}
# ws_enter_real <who> <bench>: that player walks to the workbench and presses E; any message box over workshop mode (the first
# visit's tutorial) closed with Enter. 0 = in workshop mode. ENTER_SAID: the HUD's messages and the box's text after the E
ws_enter_real() {
	local who=$1 b=$2 i box
	rwalk_bench "$who" "$b"
	for i in 1 2 3; do
		rpress_e "$who" "$b"; sleep 1
		ENTER_SAID="hud='$(rhud "$who")'"
		if wait_for 6 _ws_in "$who"; then
			sleep 1.5; box=$(rmsgbox "$who"); [ -n "$box" ] && { ENTER_SAID="$ENTER_SAID box='$box'"; rkey "$who" $VK_ENTER; sleep 1; }
			return 0
		fi
		dc "$who" "mouse 0 200" >/dev/null; sleep 0.5
	done
	return 1
}
_ws_in() { [ "$(field "$(ws_state "$1")" menu)" = true ]; }
# ws_leave <who>: out of workshop mode: looks up, Tab to the menu's top, Tab once more (a player's way); when that leaves it up (on
# the rig a sent Tab at the top level does not end workshop mode), the dev channel's `workshop exit` (the game's own request to
# leave it, as the rig's checks use). WS_LEFT says which
ws_leave() {
	WS_LEFT="not in it"; _ws_in "$1" || return 0
	ws_top "$1"; rkey "$1" $VK_TAB; WS_LEFT="by a real Tab"
	wait_for 5 _ws_in_not "$1" && return 0
	dc "$1" "workshop exit" >/dev/null; WS_LEFT="by the dev channel's workshop exit (a real Tab at the top did not end it)"
	wait_for 10 _ws_in_not "$1"
}
_ws_in_not() { ! _ws_in "$1"; }
# ws_copy_of <who> <other game's ref>: that game's copy of the other game's piece (dev `wspower copies`), or empty
ws_copy_of() { dc "$1" "wspower copies" | grep -oE "[0-9A-F]{8}(\s\(not loaded\))?=[0-9]+:$2" | grep -oE '^[0-9A-F]{8}' | head -1; }
# The second look: a piece that stood when it was put down can be gone a little later (a player's report on 0.40.2).
# ws_note <who> <ref> <label>: the piece as it stands now in that game, to be looked at again by ws_look_again
_ws_stand() { local s; s=$(dc "$1" "refinfo $2"); echo "3d=$(field "$s" 3d) deleted=$(field "$s" deleted) disabled=$(field "$s" disabled) $(field "$s" x) $(field "$s" y) $(field "$s" z)"; }
WS_NOTED=()
ws_note() {
	local s; [ -n "$2" ] || return 0
	s=$(_ws_stand "$1" "$2"); [[ $s == *deleted=[tf]* ]] || { sleep 1; s=$(_ws_stand "$1" "$2"); }
	WS_NOTED+=("$1|$2|$3|$s")
}
# _ws_same <noted> <now>: the same state, and within 5 u of the same place
_ws_same() { awk -v a="$1" -v b="$2" 'BEGIN { if (split(a, p, " ") != 6 || split(b, q, " ") != 6) exit 1; for (i = 1; i <= 3; i++) if (p[i] != q[i]) exit 1; for (i = 4; i <= 6; i++) { d = q[i] - p[i]; if (d > 5 || d < -5) exit 1 } exit 0 }'; }
# ws_look_again [seconds...]: every noted piece looked at so many seconds from now (default 30 and 60). WS_LOOKED: how many
# pieces, WS_LOST: how many were gone, hidden or moved at any of the looks. The notes are dropped
ws_look_again() {
	local t0=$SECONDS at n who ref label was now lost=" "
	WS_LOOKED=${#WS_NOTED[@]}; WS_LOST=0
	[ "$WS_LOOKED" -gt 0 ] || return 0
	for at in ${*:-30 60}; do
		while [ $((SECONDS - t0)) -lt "$at" ]; do sleep 1; done
		for n in "${WS_NOTED[@]}"; do
			IFS='|' read -r who ref label was <<<"$n"
			[[ $lost == *" $who:$ref "* ]] && continue
			now=$(_ws_stand "$who" "$ref"); _ws_same "$was" "$now" && continue
			sleep 1; now=$(_ws_stand "$who" "$ref"); _ws_same "$was" "$now" && continue   # one answer that didn't come is not a lost piece
			lost="$lost$who:$ref "; WS_LOST=$((WS_LOST + 1)); say "second look, $at s: $label $ref in $who's game: was '$was', is '$now'"
		done
		say "second look, $at s: $((WS_LOOKED - WS_LOST)) of $WS_LOOKED stand as they were put down"
	done
	WS_NOTED=()
}

# ---- the verdict -----------------------------------------------------------------------------------------------------------------
# verdict YES|NO|VOID <why>: the last line of every repro script. The run's end steps (on_end) run first and its watchers stop
verdict() { _repro_finish; say "REPRO: $1 - $2"; say "logs and notes: $REPRO_OUT"; [ "$1" = VOID ] && exit 2; [ "$1" = YES ] && exit "${REPRO_YES_EXIT:-0}"; exit 0; }   # REPRO_YES_EXIT=1: a plan's `expect exit 0` fails on YES
# need_session: both games answer and are joined; VOID otherwise
need_session() {
	local h v; h=$(dc host 'net status'); v=$(dc vm 'net status')
	grep -q 'status=joined' <<<"$v" && grep -q 'status=' <<<"$h" || verdict VOID "both games in one session first (rig.sh join): host '$(grep -oE 'status=[a-z]+' <<<"$h")' vm '$(grep -oE 'status=[a-z]+' <<<"$v")'"
}

# ---- runs that test nothing end early: the scene gate, the idle watch, the time cap --------------------------------------------
# On 2026-11-21 a hits repro ran three times, minutes each, and tested nothing: the raiders fought the host's player instead of
# the friend's stand-in; a `tdetect` had switched every NPC's AI off; the players and a raider stood idle. A door case "passed"
# through a door that was no load door. So a run says what must happen for it to mean anything, and ends as VOID the moment it
# can't: VOID is the rig's, never a pass, and the rig goes back to the queue minutes earlier.
#   scene_live <label> <seconds> <check...>   the check (any command; 0 = yes) tried every 0.5 s (wait_for) for that long. When it
#                                             succeeds: "scene live: <label>" and the run goes on. When it never does: VOID
#                                             "scene not live: <label>", with the last log lines of both games (repro_tails).
#                                             Put it right after what should start the scene, before the run measures anything:
#                                               _fights() { [ "$(field "$(dc vm "combat $RAIDER")" target)" = "$PUPPET" ]; }
#                                               scene_live "the raider is in combat with the friend's stand-in" 20 _fights
#                                               scene_live "the player's cell changed after the door" 30 _cell_changed
#   idle_watch <regex> <seconds>              opt-in, in the background: VOID "stalled" when no line matching the extended
#                                             regex came into either game's plugin log for that long, e.g.
#                                               idle_watch 'CopyWatch: hit on|took .* damage|PlayerHit' 120
#                                             Calling it again replaces it; `idle_watch off` stops it (a load or a long walk that
#                                             is meant to log nothing). The logs are read as they are, never through the dev
#                                             channel (a game's channel serves one client: the watch must not take it from the
#                                             script): the host's file, the VM's over ssh, the last 400 lines every REPRO_POLL s.
#   run_cap <seconds>                         the run's time cap, counted from its start: VOID "time cap" past it. Every run has
#                                             one (3600 s by default; a script that runs longer sets its own, about twice its longest good run).
#                                             An exported REPRO_CAP wins over both. No script holds the rig for ever.
#   on_end <command...>                       an end step, run once however the run ends; the last one given runs first.
# A watcher that fires leaves its reason in $REPRO_OUT/.watch, signals the script (USR1) and stops what the script is running (a
# sleep, a dev command, a walk), so the script's trap gives the VOID at once: the end steps run (a walk left going is stopped and
# its pad unplugged first), the tails are said, and the script exits 2. The watchers die with the script however it ends. rig.lock
# is not touched: its holder frees it as after any run. Test: bash tools/rig/repro/watch-selftest.sh (no game, no VM).
REPRO_PID=$$
_REPRO_CAP_SET=${REPRO_CAP:+1}              # a cap the caller exported wins over the script's own run_cap
REPRO_CAP=${REPRO_CAP:-3600}                # the run's time cap, s (run_cap sets the script's own)
REPRO_POLL=${REPRO_POLL:-10}                # how often the watchers look, s
REPRO_TAIL=${REPRO_TAIL:-20}                # log lines of each game said with a VOID of these
REPRO_TAIL_RE=${REPRO_TAIL_RE:-}            # scene_live's tail: only the lines matching this (empty: any) ...
REPRO_TAIL_SKIP=${REPRO_TAIL_SKIP:-'gfx: '} # ... and never these (rgfx_text's display-object dumps)
_RW=$REPRO_OUT/.watch; mkdir -p "$_RW"; rm -rf "${_RW:?}/fired" "${_RW:?}/ending" "${_RW:?}"/*.pid
printf '%(%s)T\n' -1 > "$_RW/start"; echo "$REPRO_CAP" > "$_RW/cap"

# _rtail <who> <lines>: the last lines of that game's plugin log, read as they are (no dev command). REPRO_LOG_HOST / REPRO_LOG_VM:
# other files to read instead (the self-test's)
_rtail() {
	if [ "$1" = host ]; then tail -n "$2" "${REPRO_LOG_HOST:-$HOST_F4SE/F4Multiplayer.log}" 2>/dev/null
	elif [ -n "${REPRO_LOG_VM:-}" ]; then tail -n "$2" "$REPRO_LOG_VM" 2>/dev/null
	else vmssh "Get-Content \"\$env:USERPROFILE\\Documents\\My Games\\Fallout4\\F4SE\\F4Multiplayer.log\" -Tail $2"; fi | tr -d '\r'
}
# repro_tails [regex]: the last REPRO_TAIL lines of both games' plugin logs (those matching the regex, else REPRO_TAIL_RE; never
# REPRO_TAIL_SKIP's), said and kept as $REPRO_OUT/void-<who>.log
repro_tails() {
	local w f l re=${1:-$REPRO_TAIL_RE}
	for w in host vm; do
		f=$REPRO_OUT/void-$w.log
		_rtail "$w" 1000 | SKIP=$REPRO_TAIL_SKIP RE=$re N=$REPRO_TAIL awk '
			(ENVIRON["SKIP"] == "" || $0 !~ ENVIRON["SKIP"]) && (ENVIRON["RE"] == "" || $0 ~ ENVIRON["RE"]) { l[++n] = $0 }
			END { for (i = (n > ENVIRON["N"] + 0 ? n - ENVIRON["N"] + 1 : 1); i <= n; i++) print l[i] }' > "$f"
		mapfile -t l < "$f"
		say "the last ${#l[@]} line(s) of the $w's plugin log${re:+ matching '$re'}:"
		[ ${#l[@]} -gt 0 ] && printf "    $w| %s\n" "${l[@]}" | tee -a "$REPRO_OUT/run.log"
	done
	return 0
}

scene_live() {
	local label=$1 secs=$2 t0=$SECONDS; shift 2
	{ is_int "$secs" && [ $# -gt 0 ]; } || verdict VOID "usage: scene_live <label> <seconds> <check command...> (got '$label' '$secs')"
	if wait_for "$secs" "$@"; then say "scene live: $label (after $((SECONDS - t0)) s)"; return 0; fi
	say "scene not live: $label: the check ($*) did not succeed in $secs s"
	repro_tails
	verdict VOID "scene not live: $label (not within $secs s), so the run tested nothing"
}

run_cap() {
	{ is_int "$1" && [ "$1" -gt 0 ]; } || { say "run_cap: '$1' is not a number of seconds; the cap stays $(cat "$_RW/cap") s"; return 1; }
	[ -n "$_REPRO_CAP_SET" ] && { say "time cap: REPRO_CAP=$REPRO_CAP from the caller, not the script's $1 s"; return 0; }
	echo "$1" > "$_RW/cap"; say "time cap: $1 s from the run's start"
}

idle_watch() {
	if [ "$1" = off ]; then _watch_stop idle; say "idle watch off"; return 0; fi
	{ [ -n "$1" ] && is_int "$2" && [ "$2" -gt 0 ]; } || { say "usage: idle_watch <regex> <seconds> | idle_watch off"; return 1; }
	say "idle watch: VOID (stalled) when neither game's plugin log has a line matching '$1' for $2 s"
	_watch_start idle _idle_watch "$1" "$2"
}

# on_end <command...>: an end step; _repro_end_steps runs them once (a walk left going first, then the last given first)
_REPRO_END=(); _REPRO_WALKING=""
on_end() { local q; printf -v q '%q ' "$@"; _REPRO_END+=("$q"); }
_repro_end_steps() {
	local w i
	for w in $(tr ' ' '\n' <<<"$_REPRO_WALKING" | sort -u); do
		dc "$w" "walkto stop" >/dev/null; dc "$w" "pad unplug" >/dev/null; say "end: $w's walk stopped and its pad unplugged (the run ended mid-walk)"
	done
	for ((i = ${#_REPRO_END[@]} - 1; i >= 0; i--)); do
		say "end step: ${_REPRO_END[i]}"; eval "${_REPRO_END[i]}" || say "end step failed: ${_REPRO_END[i]}"
	done
}
# _repro_finish: once, in the script's own shell (a verdict in a subshell only ends that subshell, as it always did)
_repro_finish() {
	{ [ "$BASHPID" = "$REPRO_PID" ] && [ -z "$_REPRO_ENDING" ]; } || return 0
	_REPRO_ENDING=1; : > "$_RW/ending"
	_watch_stop_all
	_repro_end_steps
}

# ---- the watchers (background subshells; their pids in $_RW/<name>.pid) ----
_watch_start() { local n=$1; shift; _watch_stop "$n"; "$@" & echo $! > "$_RW/$n.pid"; }
_watch_stop() { local p; p=$(cat "$_RW/$1.pid" 2>/dev/null) || return 0; rm -f "${_RW:?}/$1.pid"; _kill_tree "$p"; }
_watch_stop_all() { local f; for f in "$_RW"/*.pid; do [ -e "$f" ] && _watch_stop "$(basename "$f" .pid)"; done; return 0; }
# _ps_pairs: "pid ppid" of every process (procps' ps, or Git Bash's, whose first column can be a state letter)
_ps_pairs() { ps -e -o pid= -o ppid= 2>/dev/null || ps -e 2>/dev/null | awk 'NR > 1 { i = ($1 ~ /^[0-9]+$/) ? 1 : 2; print $i, $(i + 1) }'; }
# _descendants <pid> [pid...]: the processes under that one, one a line; the other pids given (and what is under them) left out
_descendants() {
	local root=$1; shift
	_ps_pairs | awk -v root="$root" -v skip=" $* " '
		{ kids[$2] = kids[$2] " " $1 }
		END { q[1] = root; n = 1
			for (i = 1; i <= n; i++) { c = split(kids[q[i]], k, " ")
				for (j = 1; j <= c; j++) if (index(skip, " " k[j] " ") == 0 && !(k[j] in seen) && k[j] != root) { seen[k[j]] = 1; q[++n] = k[j]; print k[j] } } }'
}
_kill_tree() { local p; for p in $(_descendants "$1") "$1"; do kill "$p" 2>/dev/null; done; return 0; }
# _watch_fire <why> [tail regex]: (in a watcher) the run ends: the reason left for the script, the script signalled, what it runs
# now stopped (the watchers left out) so its trap runs at once. The first watcher to fire wins; none fires once the script ends
_watch_fire() {
	[ -e "$_RW/ending" ] && exit 0
	mkdir "$_RW/fired" 2>/dev/null || exit 0
	printf '%s\n' "$1" > "$_RW/fired/why"; printf '%s\n' "${2:-}" > "$_RW/fired/re"
	local f skip="" kids
	for f in "$_RW"/*.pid; do [ -e "$f" ] && skip="$skip $(cat "$f")"; done
	kids=$(_descendants "$REPRO_PID" $skip)
	# the walk above can take tens of seconds on Git Bash: a script that reached its own verdict meanwhile is running its end steps
	# now, and those must not be killed
	[ -e "$_RW/ending" ] && exit 0
	kill -USR1 "$REPRO_PID" 2>/dev/null
	for f in $kids; do kill "$f" 2>/dev/null; done
	exit 0
}
_cap_watch() {
	trap - EXIT INT TERM USR1
	local t0 cap now; read -r t0 < "$_RW/start"
	while kill -0 "$REPRO_PID" 2>/dev/null; do
		cap=""; read -r cap < "$_RW/cap"; printf -v now '%(%s)T' -1
		is_int "$cap" && [ $((now - t0)) -ge "$cap" ] && _watch_fire "time cap: the run took $((now - t0)) s, past its cap of $cap s (run_cap, REPRO_CAP)"
		sleep "$REPRO_POLL"
	done
}
# _idle_watch <regex> <seconds>: each look, the lines each log got since the last look (those after the last look's last line; all
# 400 when it is gone: a new log, or more than 400 lines) are searched for the regex (awk's extended regex, as grep -E's). Few forks a
# look: the rig's host is the maintainer's PC, often busy with builds
_idle_watch() {
	trap - EXIT INT TERM USR1
	local re=$1 secs=$2 w t m now last seen="" miss=0 looks=0 quiet
	local -A prev
	printf -v last '%(%s)T' -1; for w in host vm; do prev[$w]=$(_rtail "$w" 1); done
	while kill -0 "$REPRO_PID" 2>/dev/null; do
		sleep "$REPRO_POLL"; looks=$((looks + 1))
		for w in host vm; do
			t=$(_rtail "$w" 400)
			[ -n "$t" ] || { miss=$((miss + 1)); continue; }
			# the last new line that matches, or nothing
			m=$(P=${prev[$w]} RE=$re awk '{ l[NR] = $0; if ($0 == ENVIRON["P"]) at = NR } END { for (i = NR; i > at; i--) if (l[i] ~ ENVIRON["RE"]) { print l[i]; exit } }' <<<"$t")
			prev[$w]=${t##*$'\n'}
			[ -n "$m" ] && { printf -v last '%(%s)T' -1; seen="$w: $m"; }
		done
		printf -v now '%(%s)T' -1; quiet=$((now - last))
		if [ "$quiet" -ge "$secs" ]; then
			[ "$miss" -gt 0 ] && miss="; a log could not be read $miss time(s) in $looks looks" || miss=""
			_watch_fire "stalled: no line matching '$re' in either game's plugin log for $quiet s (the limit: $secs s)$miss; the last: ${seen:-none since the watch began}"
		fi
	done
}

_repro_fired() {
	[ -n "$_REPRO_ENDING" ] && return 0
	local why re; why=$(cat "$_RW/fired/why" 2>/dev/null); re=$(cat "$_RW/fired/re" 2>/dev/null); why=${why:-a watcher ended the run}
	say "watchdog: $why"
	repro_tails "$re"
	verdict VOID "$why"
}
_repro_sig() { [ -n "$_REPRO_ENDING" ] && exit 2; verdict VOID "the run was stopped (SIG$1) before its verdict"; }
trap _repro_fired USR1
trap '_repro_sig INT' INT
trap '_repro_sig TERM' TERM
trap _repro_finish EXIT
_watch_start cap _cap_watch

# ---- the game's own autosaves off (env.sh rig_autosave_off) -----------------------------------------------------------------------
# repro_autosave_off <host|vm|both|up>: the game's own autosaves off in that game's memory, said in the run's output; VOID when a
# game's dev channel refused a setting (a run with them on can write over a save). Every repro script gets it for each game that is
# up when it sources this file (below). A script that starts a game again (a restart, or rig.sh join, which can restart one: a
# setini lasts as long as the game's process) calls it for that game once it answers, before it opens any menu (steps.sh does the
# same in its start helpers, _autosave_off_after).
repro_autosave_off() {
	local o rc l; o=$(rig_autosave_off "$1"); rc=$?
	while IFS= read -r l; do [ -n "$l" ] && say "$l"; done <<<"$o"
	[ $rc = 0 ] || verdict VOID "the game's own autosaves could not be turned off (above): a run with them on can write over a save"
}
# The self-test (watch-selftest.sh: no game, no VM, VM_SSH=selftest-no-vm) has no game to set them in
[ "$VM_SSH" = selftest-no-vm ] || repro_autosave_off up
