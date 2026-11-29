#!/bin/bash
# perplayer-loot.sh [phases]: the host's per-player loot rule (bPerPlayerLoot, 0.25.0) on the two-game rig. With it on, a container no
# game keeps for the session and nobody built holds its own loot in each game (a take or a put stays in the player's own game); with
# it off it is shared as before. Shared storage's containers and the containers a player built stay shared. The rule is the host's,
# in the welcome: a joiner's own switch is never used. <phases> (PHASES, the default "off on flip other") picks which parts run.
#
# THE RIG RUN (one user at a time: take rig.lock first; nothing below is run by this script)
#   1. bash tools/rig/backup.sh save perplayer-<mmdd>          both machines' ini and session files, while main's build wrote them
#   2. the PR's build (xmake build -y in its worktree), deployed: bash "$STAGE/rig.sh" deploy   (both dev channels on)
#   3. bash "$STAGE/rig.sh" join SanctuaryExt                    both games in Sanctuary, the VM joined
#   4. OLD_SESSION_BACKUP=perplayer-<mmdd> bash tools/rig/repro/perplayer-loot.sh       about 90-120 min with all four phases
#      (PHASES="off on other" skips the two host restarts of "flip": about 60 min)
#      STEPS="<step> ..." runs only those steps (their names below, as each STEP line names them; an unknown name ends the run
#      at once): a phase none of whose steps is chosen is skipped, and a chosen phase still does all its set-up (the switches,
#      hosting again, the flip's restarts; flip turns the host's switch on itself, as phase on leaves it). The other steps of a
#      chosen phase print "(<step> is not a chosen step ...)" where they would have run, or nothing when they would have cost
#      time. For example the six steps the first full run could not set up (about 45 min):
#        STEPS="off/built on/home on/built flip/home flip/settlement-after flip/built" bash tools/rig/repro/perplayer-loot.sh
#   5. stop both games, bash tools/rig/backup.sh restore perplayer-<mmdd> (this run moves the host's session file aside and the F1
#      menu writes both ini files: the restore puts every byte back), main's build back on both machines, free rig.lock.
#   The baseline: steps 1-5 again with main's build in step 2 (0.24.x: no rule, no switch; everything shared as before).
# Scenes: WORLD_CELL (ConcordExt: a town, no settlement, nothing built) for the world and home containers; UNLOADED_CELL
# (CorvegaAssemblyPlant01, an interior) for the unloaded cell; SETTLE_CELL / SETTLE_BENCH (SanctuaryExt, its workbench 000250FE) for
# the settlement box and the built one. Both games stay joined throughout except where a step leaves.
# Phases, in order (S = the host's bSharedStorage as the rig has it; flip runs the storage cases again with the other value):
#   off    the host's rule off, the friend's own switch on: off/welcome, off/world-host-takes, off/world-friend-takes, off/unloaded,
#          off/settlement, off/built
#   on     the host's rule on (F1 menu, Session options), the friend's own switch off, hosted again (the rules are fixed as hosting
#          starts) on a fresh session (FRESH_SESSION=1, the default: the host's session file moved aside, so no box of the session is
#          listed yet): on/welcome, on/world-host-takes, on/world-friend-takes, on/home, on/unloaded, on/rejoin, on/rejoin-loot,
#          on/settlement-before, on/settlement-after, on/built
#   flip   bSharedStorage turned the other way in the host's ini (a copy kept and put back), the host's game restarted twice (to the
#          other value and back): flip/welcome, flip/home, flip/settlement-before, flip/settlement-after, flip/built
#   other  the host hosts again with its rule off, the friend's own switch on: other/welcome, other/world-friend-takes
#   always old-session (first), version (MANUAL: the rig runs one build at a time; how to do it by hand is printed); with STEPS,
#          only when named there
# Expected verdicts                         main (0.24.x, the baseline)              the PR
#   old-session                             PASS                                     PASS (the file main's build wrote loads)
#   off/welcome, on/welcome, flip/welcome,  FAIL (no perPlayerLoot in either game's  PASS (both games play by the host's value,
#   other/welcome, on/rejoin                rules: main has no rule)                 never the friend's own switch)
#   off/* (world, unloaded, settlement,     PASS (shared)                            PASS (shared)
#   built), other/world-friend-takes
#   on/world-*, on/unloaded, on/rejoin-loot,FAIL (shared: main shares every chest)   PASS (each player's own)
#   on/settlement-before, flip/settlement-before
#   on|flip/home, on|flip/settlement-after  S on: PASS (shared storage keeps it)     PASS (S on: shared; S off: each player's own)
#                                           S off: FAIL (main shares it)
#   on/built, flip/built                    PASS (shared)                            PASS (shared: built containers always are)
#   version                                 MANUAL                                   MANUAL
#   the last line                           REPRO: YES (the rule-on steps fail)      REPRO: NO
# Each step ends in one line "STEP <name>: PASS|FAIL|VOID|MANUAL - <why>". REPRO: YES when any step FAILs, VOID when none failed
# but one could not be set up (the rig's, not a verdict), NO when every step that ran passed. A step's set-up is checked before
# anything is judged: a box no game has, a stock missing from a copy, a menu that didn't open (or a friend's view of shared
# storage whose contents never came), an R that took nothing: each is the step's VOID at once, with what was read.
#
# What the players do in a container step (trial): the box is stocked with STOCK 10mm rounds the way its loot reaches the copies
# (stock_box): an ordinary box in each game's copy by console additem (a from-nothing add, never sent, so each copy starts with
# them whatever the game rolled); a box the host's game keeps as shared storage, and a box a player built, by a player's put (the
# host given them by console additem, then dev storage put: the menu's transfer, reported as any put), since a friend's game
# shows the server's contents of the one and the session's book of the other, which no from-nothing add reaches. Each copy that
# can be read with its menu closed is checked for the stock straight away; a friend's view of shared storage as its menu opens.
# Then, with real walks (the pad) and real keys (E on the box opens the container menu, R takes all, Tab closes it):
#   1. the checker (B) opens the box and reads its copy (dev count; the stock must be there), closes it;
#   2. the taker (A) opens it (the stock must be there), takes all with R (it must take something), closes it;
#   3. SYNC s on, B opens it again and reads its copy (did A's take reach it?), and puts PUTN stimpaks in (dev `storage put`: the
#      menu's own transfer, as workshop-host-builds.sh uses; B is given them by console additem first), closes it;
#   4. SYNC s on, A opens it again and reads its copy (did B's put reach it?).
#   shared = both reached the other copy; own = neither did. A count is read while the box is open, so a friend at a box shared
#   storage keeps reads the host's copy as the menu shows it (once its view's contents have come: dev storage keeper's viewFrom).
# A home's box (on/home, flip/home) is a world box the trial opens once in each game first: one whose menu doesn't open (a trash
# can's lid script) is passed over for the next (PICK_TRIES). A built box is put down by the host the way a player builds one
# (workshop mode by a real E at the workbench, FURNITURE > CONTAINERS by the menu's keys, the ghost turned green by real mouse moves,
# Enter: no console placement, whose box comes stocked with its base's things and was never emptied as a build's is), and scrapped
# (dev wsscrap) once its step is done, both menus closed and the friend a step away, in the game and cell that built it: a piece
# the run built is never saved, so after a restart or a cell change there is no reference left to scrap.
# Console set-up, said where it happens: coc (all scenes), god mode, carry weight +CARRY (put back at the end), additem (stock and the
# put's stimpaks), a container made the host's player's (setownership: a home's container in the host's save only), the host's
# settlement made nobody's and the host's again (WorkshopScript.SetOwnedByPlayer, as the rig's checks do; put back at the end), a
# walk wedged on the way to the workbench brought back to the cell's start (coc, said), and a built box scrapped after its step
# (wsscrap: clean-up only).
# The rule is set the way a host sets it: the F1 menu's Session options switch (dev mpmenu presses its buttons by label), and hosting
# again by its Stop hosting / Host a session buttons. Leaving is dev `net leave`; joining is the Steam join link, as rig.sh join.
# The run never saves either game. A container made the host's stays so in the host's running game.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 9000
PHASES=${*:-${PHASES:-off on flip other}}
WORLD_CELL=${WORLD_CELL:-ConcordExt}; UNLOADED_CELL=${UNLOADED_CELL:-CorvegaAssemblyPlant01}
SETTLE_CELL=${SETTLE_CELL:-SanctuaryExt}; SETTLE_BENCH=${SETTLE_BENCH:-000250FE}
BUILT_BASE=${BUILT_BASE:-0009F42A}    # a box the workshop builds empty, the first container-contents.sh builds (00059A9A, the
                                      # toolbox, comes with things of its own: its friend's copy is emptied as the copy is made)
MK1=${MK1:-0001F276}                  # 10mm rounds: ammo, the kind of loot the session shares
MK2=${MK2:-00023736}                  # stimpaks: aid, shared too
STOCK=${STOCK:-9}; PUTN=${PUTN:-3}; SYNC=${SYNC:-10}; PICK_RADIUS=${PICK_RADIUS:-2500}; CARRY=${CARRY:-2000}
FRESH_SESSION=${FRESH_SESSION:-1}
BUILT_SETTLE=${BUILT_SETTLE:-10}      # s between a built box's build and its stock (its placed event's scripts run first)
BUILT_SCRAP_SETTLE=${BUILT_SCRAP_SETTLE:-8}   # s between a built box's step (both menus closed) and its scrap
BUILT_SPOTS=${BUILT_SPOTS:--79750,89150 -79100,90250 -78950,89850 -79600,90300}   # open ground near the bench, tried in turn
VIEW_WAIT=${VIEW_WAIT:-15}            # s a friend's container menu waits for the server's contents of shared storage
PICK_TRIES=${PICK_TRIES:-4}           # boxes tried for a home's before the step is VOID
PLAYER=00000014; VK_R=0x52
ALL_STEPS="old-session version off/welcome off/world-host-takes off/world-friend-takes off/unloaded off/settlement off/built
	on/welcome on/world-host-takes on/world-friend-takes on/home on/unloaded on/rejoin on/rejoin-loot on/settlement-before
	on/settlement-after on/built flip/welcome flip/home flip/settlement-before flip/settlement-after flip/built other/welcome
	other/world-friend-takes"
ALL_STEPS=$(echo $ALL_STEPS)   # one line, single spaces
STEPS=$(echo ${STEPS:-})
for s in $STEPS; do
	[[ " $ALL_STEPS " == *" $s "* ]] || { say "perplayer-loot: unknown step '$s' in STEPS (the steps: $ALL_STEPS)"; exit 2; }
done
# want <step>: the step is to run (no STEPS: every step); want_phase <phase>: one of the phase's steps is
want() { [ -z "$STEPS" ] || [[ " $STEPS " == *" $1 "* ]]; }
want_phase() { [ -z "$STEPS" ] || [[ " $STEPS " == *" $1/"* ]]; }
HOST_INI="$HOST_GAME/Data/F4SE/Plugins/F4Multiplayer.ini"
HOSTID=$(grep -oE 'joinlobby/377160/\$lobby/[0-9]+' "$STAGE/rig.sh" 2>/dev/null | grep -oE '[0-9]+$' | head -1)   # never printed

# ---- reading the games ---------------------------------------------------------------------------------------------------------
# ask <who> <command>: a dev-channel answer, asked up to three times when none comes (a game busy loading)
ask() { local r i; for i in 1 2 3; do r=$(dc "$1" "$2" </dev/null); [ -n "$r" ] && break; sleep 1.5; done; echo "$r"; }
# cnt <who> <ref> <item>: how many of the item that game's copy of the reference holds (dev count), or empty when unread
cnt() { local n; n=$(ask "$1" "count $2 $3"); is_int "$n" && echo "$n"; }
joined() { dc vm 'net status' | grep -q 'status=joined'; }
rule_of() { field "$(ask "$1" rules)" perPlayerLoot; }
storage_rule() { field "$(ask host rules)" sharedStorage; }
# keeper_of <who> <ref>: who keeps the container for the session as that game knows it (dev storage keeper): ours, a friend's or
# not shared storage
keeper_of() { ask "$1" "storage keeper $2" | sed -nE 's/^[0-9A-F]{8}: (.*) \(owner .*/\1/p'; }
_keeper_is() { [[ $(keeper_of "$1" "$2") =~ $3 ]]; }
owned_host() { field "$(ask host "scriptvars $SETTLE_BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer; }
set_owned() {
	local whose="nobody's"; [ "$1" = 1 ] && whose="the host's"
	say "  set-up: the host's settlement made $whose (console $SETTLE_BENCH.cf WorkshopScript.SetOwnedByPlayer $1)"
	dc host "console $SETTLE_BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" $1" >/dev/null; sleep 3
}

# ---- the steps' results ----------------------------------------------------------------------------------------------------------
FAILS=""; VOIDS=""; MANUALS=""; PASSES=0; RESULTS=()
step() {
	local n=$1 v=$2; shift 2
	if ! want "$n"; then say "  ($n is not a chosen step: $v - $*)"; return 0; fi
	say "STEP $n: $v - $*"; RESULTS+=("$n: $v")
	case $v in PASS) PASSES=$((PASSES + 1));; FAIL) FAILS="$FAILS $n";; VOID) VOIDS="$VOIDS $n";; MANUAL) MANUALS="$MANUALS $n";; esac
}

# ---- menus and the container menu, by real keys ----------------------------------------------------------------------------------
clear_menus() {
	local i m
	for i in 1 2 3 4; do
		m=$(dc "$1" menus | grep -oE 'open=[^ ]*')
		if grep -q 'MessageBoxMenu:' <<<"$m"; then rkey "$1" $VK_ENTER 60
		elif grep -qE '(PipboyMenu|TerminalMenu|ContainerMenu):' <<<"$m"; then rkey "$1" $VK_TAB 60
		else return 0; fi
		sleep 1.2
	done
	return 1
}
# box_open <who> <ref>: that player walks to the box (the pad), looks at it and presses E until the container menu is open (twice,
# the look nudged between); a console activate only when no real E opened it (said). At a box another game keeps (shared storage:
# "a friend's"), the menu is ready only once the server's contents have come to the view (_view_came). OPENED_BY says how it
# opened, or why it is not ready (1)
box_open() {
	local who=$1 r=$2 i
	clear_menus "$who" >/dev/null
	rwalk "$who" "$r" 110 || say "  $who's walk to $r ended short ($WALKED)"
	for i in 1 2; do
		rpress_e "$who" "$r"
		if wait_for 4 menu_open "$who" ContainerMenu; then OPENED_BY="a real E on '$ROLLOVER'"; _view_came "$who" "$r"; return; fi
		dc "$who" "mouse 0 120" >/dev/null; sleep 0.5
	done
	say "  $who: a real E on '$ROLLOVER' opened no container menu: opened by console activate instead"
	dc "$who" focus >/dev/null; dc "$who" "console $r.activate player" >/dev/null
	if wait_for 5 menu_open "$who" ContainerMenu; then OPENED_BY="console activate (no real E opened it)"; _view_came "$who" "$r"; return; fi
	OPENED_BY="no container menu, by a real E or by console activate (menus: $(menus "$who"); $(_ref_line "$who" "$r"))"; return 1
}
# _ref_line <who> <ref>: what that game says of the box (distance, owner, lock) for a VOID's cause
_ref_line() {
	local ri; ri=$(ask "$1" "refinfo $2")
	echo "the player $(dist_xy "$(pos_of "$1")" "$(field "$ri" x) $(field "$ri" y)") u from it; refinfo: $(cut -c1-160 <<<"$ri"); keeper: $(ask "$1" "storage keeper $2" | cut -c1-120)"
}
_view_numbered() { local f; f=$(field "$(ask "$1" "storage keeper $2")" viewFrom); is_int "$f" && [ "$f" != 4294967295 ]; }
# _view_came <who> <ref>: the menu just opened. At a box another game keeps, the copy shows the server's contents only once they
# have come (dev storage keeper: viewFrom numbered, 4294967295 until then, "-" with no view): waited for up to VIEW_WAIT s
_view_came() {
	sleep 1.5
	[ "$(keeper_of "$1" "$2")" = "a friend's" ] || return 0
	if wait_for "$VIEW_WAIT" _view_numbered "$1" "$2"; then
		OPENED_BY="$OPENED_BY; the keeper's contents came to its view (viewFrom $(field "$(ask "$1" "storage keeper $2")" viewFrom))"; sleep 1; return 0
	fi
	OPENED_BY="$OPENED_BY, but the keeper's contents never came to its view in $VIEW_WAIT s (storage keeper: $(ask "$1" "storage keeper $2" | cut -c1-160))"
	return 1
}
box_close() { menu_open "$1" ContainerMenu && { rkey "$1" $VK_TAB 80; sleep 1; }; clear_menus "$1" >/dev/null; }
# take_all <who> <ref> <before>: R (take all) in the open container menu, again once (after a view's contents, if any, came) when
# nothing moved and the menu is still up. 1 when nothing moved; TAKE_WHY says what the menu was then (open or not, the window in
# front, the box's view), and the menu's display objects (which list has the focus) go to that game's plugin log
take_all() {
	local n
	TAKE_WHY=""
	menu_open "$1" ContainerMenu || { TAKE_WHY="its container menu was not open at the R (menus: $(menus "$1"))"; return 1; }
	rkey "$1" $VK_R 100; sleep 2; n=$(cnt "$1" "$2" $MK1)
	is_int "$n" && [ "$n" -lt "$3" ] && return 0
	if menu_open "$1" ContainerMenu; then
		_view_came "$1" "$2" >/dev/null
		rkey "$1" $VK_R 100; sleep 2; n=$(cnt "$1" "$2" $MK1)
		is_int "$n" && [ "$n" -lt "$3" ] && return 0
	fi
	dc "$1" "gfx ContainerMenu root 3" >/dev/null
	TAKE_WHY="the real R took nothing, twice where the menu stayed up ($MK1 $3 -> '$n'): the container menu $(menu_open "$1" ContainerMenu && echo 'was still open' || echo 'had closed'), menus: $(menus "$1"); in front: $(dc "$1" focus | cut -c1-80); storage keeper: $(ask "$1" "storage keeper $2" | cut -c1-160); the menu's display objects (which list had the focus) are in the $1's plugin log (dev gfx ContainerMenu root 3)"
	return 1
}

# ---- the F1 menu: the Per-player loot switch (Session options) and hosting -------------------------------------------------------
_mp_labels() { dc "$1" mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }   # greedy: a label may hold an apostrophe
_mp_has() { local l; local IFS='|'; for l in $(_mp_labels "$1"); do [[ $l =~ $2 ]] && return 0; done; return 1; }
_mp_press() {
	local i=0 l; local IFS='|'
	for l in $(_mp_labels "$1"); do
		if [[ $l =~ $2 ]]; then dc "$1" "mpmenu press $i" >/dev/null; sleep 1.2; return 0; fi
		i=$((i + 1))
	done
	return 1
}
_mp_go() {
	local who=$1 re; shift
	for re in "$@"; do wait_for 8 _mp_has "$who" "$re" || return 1; _mp_press "$who" "$re"; done
}
_mp_fresh() { dc "$1" "mpmenu close" >/dev/null; sleep 1; dc "$1" focus >/dev/null; dc "$1" "mpmenu panel" >/dev/null; sleep 1.5; }
_SW_RE='^Per-player loot: (On|Off)$'
# loot_switch <who> [on|off]: that game's Per-player loot switch on its Session options page, turned to on or off when asked (the
# switch writes the game's ini). SWITCH: On, Off, or empty when the page has no such switch (a build without it: main's). 1 = no
# switch, or it did not turn
loot_switch() {
	local who=$1 want=$2 l
	SWITCH=""
	_mp_fresh "$who"
	_mp_go "$who" '^Settings$' '^Session options$' || { dc "$who" "mpmenu close" >/dev/null; return 1; }
	l=$(_mp_labels "$who" | tr '|' '\n' | grep -E "$_SW_RE" | head -1)
	[ -n "$l" ] || { dc "$who" "mpmenu close" >/dev/null; return 1; }
	SWITCH=${l##*: }
	if [ -n "$want" ] && [ "${SWITCH,,}" != "$want" ]; then
		_mp_press "$who" "$_SW_RE"; sleep 0.5
		l=$(_mp_labels "$who" | tr '|' '\n' | grep -E "$_SW_RE" | head -1); SWITCH=${l##*: }
	fi
	dc "$who" "mpmenu close" >/dev/null; sleep 0.5
	[ -z "$want" ] || [ "${SWITCH,,}" = "$want" ]
}
# switches <host's on|off> <friend's own on|off>: both games' switches set (the friend's always the other way from the host's, so a
# rule read from the friend's own ini would show)
switches() {
	if loot_switch host "$1"; then say "set-up: the host's Session options switch Per-player loot: $SWITCH (F1 menu)"
	else say "set-up: the host's F1 menu has no Per-player loot switch, or it did not turn ('$SWITCH'): a build without the rule"; fi
	if loot_switch vm "$2"; then say "set-up: the friend's own Session options switch Per-player loot: $SWITCH (F1 menu; never the session's rule)"
	else say "set-up: the friend's F1 menu has no Per-player loot switch, or it did not turn ('$SWITCH')"; fi
	VM_OWN=$2
}
_new_lobby() { LOBBY=$(dc host 'net status' | grep -o 'lobby=[0-9]*' | cut -d= -f2); [ -n "$LOBBY" ] && [ "$LOBBY" != 0 ] && [ "$LOBBY" != "$1" ]; }
# vm_join: the friend joins the host's lobby by the Steam join link (as rig.sh join); 0 = joined
vm_join() {
	joined && return 0
	[ -n "$HOSTID" ] || { say "the host's Steam id for the join link is not in \$STAGE/rig.sh"; return 1; }
	wait_for 60 _new_lobby "" || { say "the host shows no lobby ($(dc host 'net status' | grep -oE 'status=[a-z]+' | head -1))"; return 1; }
	say "the friend joins the host's lobby (the Steam join link)"
	vmssh "& C:\F4MP\in-vm-run.ps1 -Name \"F4MP-Join-\$(Get-Date -Format HHmmss)\" -Exe 'C:\Program Files (x86)\Steam\steam.exe' -Arguments 'steam://joinlobby/377160/$LOBBY/$HOSTID'" >/dev/null
	wait_for 90 joined
}
SESSION_ASIDE=""
# rehost <label> [fresh]: the friend leaves, the host stops hosting and hosts again from its F1 menu, the friend joins again. With
# fresh (and FRESH_SESSION=1, once a run) the host's session file goes aside between the two, so the new session is a new one
rehost() {
	local label=$1 old f x
	old=$(dc host 'net status' | grep -o 'lobby=[0-9]*' | cut -d= -f2)
	say "$label: the friend leaves (net leave); the host stops hosting and hosts again (F1 menu: Stop hosting, Host a session)"
	joined && { dc vm 'net leave' >/dev/null; sleep 4; }
	_mp_fresh host
	if ! _mp_go host '^Stop hosting$'; then
		say "$label: the host's menu has no Stop hosting ($(_mp_labels host | cut -c1-160)): dev net stophost instead"; dc host 'net stophost' >/dev/null
	fi
	dc host "mpmenu close" >/dev/null; sleep 5
	if [ "$2" = fresh ] && [ "$FRESH_SESSION" = 1 ] && [ -z "$SESSION_ASIDE" ]; then
		f=$(grep -oE "its session is kept in [^ ]+\.session" "$HOST_F4SE/F4Multiplayer.log" | tail -1 | awk '{print $NF}')
		if [ -n "$f" ] && [ -f "$HOST_F4SE/$f" ]; then
			mkdir -p "$REPRO_OUT/session-aside"
			for x in "$f" "$f.bak" "$f.tmp"; do [ -f "$HOST_F4SE/$x" ] && mv -f "$HOST_F4SE/$x" "$REPRO_OUT/session-aside/"; done
			SESSION_ASIDE=$f
			say "$label: FRESH_SESSION: the host's session file (and its .bak) moved aside to $REPRO_OUT/session-aside, never deleted (backup.sh restore puts the old one back): a new session, no box listed in it yet"
		else say "$label: FRESH_SESSION: the host's session file is not known ('$f'): the session goes on"; fi
	fi
	_mp_fresh host
	if ! _mp_go host '^Host a session$'; then
		say "$label: the host's menu has no Host a session ($(_mp_labels host | cut -c1-160)): dev net host instead"; dc host 'net host' >/dev/null
	fi
	dc host "mpmenu close" >/dev/null
	wait_for 60 _new_lobby "$old" || { say "$label: no new lobby"; return 1; }
	vm_join
}
# host_restart <cell>: the host's game stopped and started again (f4se_loader, no -ExecutionPolicy), <cell> loaded by console coc from
# its main menu (a fresh world, as rig.sh join gives), hosting (bHost); the friend joins again
host_restart() {
	local t0 i ok=""
	joined && { dc vm 'net leave' >/dev/null; sleep 3; }
	# the game's log so far kept first: the restarted game starts a new one, and the run's own host log (run-host.log) is that one
	RESTARTS=$((${RESTARTS:-0} + 1)); rkeep host "before-restart-$RESTARTS"
	say "  the host's game is stopped (as a quit to the desktop) and started again, loads $1 by console coc and hosts (its log so far kept as before-restart-$RESTARTS-host.log)"
	powershell -NoProfile -Command "Get-Process Fallout4 -ErrorAction SilentlyContinue | Stop-Process -Force -Confirm:\$false" >/dev/null 2>&1; sleep 6
	t0=$(date +%s)
	powershell -NoProfile -Command "Start-Process -FilePath '$(cygpath -w "$HOST_GAME")\\f4se_loader.exe' -WorkingDirectory '$(cygpath -w "$HOST_GAME")'"
	for i in $(seq 1 90); do sleep 2; [ "$(stat -c %Y "$HOST_F4SE/F4Multiplayer.log" 2>/dev/null || echo 0)" -ge "$t0" ] && grep -q 'Game data ready' "$HOST_F4SE/F4Multiplayer.log" && { ok=1; break; }; done
	[ -n "$ok" ] || return 1
	for i in $(seq 1 30); do dc host status | grep -q '^ingame=' && break; sleep 2; done
	dc host focus >/dev/null; sleep 1; dc host "console coc $1" >/dev/null; CELL_AT[host]=$1
	for i in $(seq 1 60); do dc host focus >/dev/null; dc host status | grep -q 'ingame=true' && break; sleep 2; done
	dc host 'god on' >/dev/null; dc host "console player.modav carryweight $CARRY" >/dev/null; sleep 5
	if ! wait_for 40 _new_lobby ""; then _mp_fresh host; _mp_go host '^Host a session$'; dc host "mpmenu close" >/dev/null; wait_for 40 _new_lobby "" || return 1; fi
	vm_join
}
# CELL_AT[who]: the cell this run last sent that game to (at_cell: both are there), so a step run alone (STEPS) gets its scene
declare -A CELL_AT=()
at_cell() { [ "${CELL_AT[host]}" = "$1" ] && [ "${CELL_AT[vm]}" = "$1" ]; }
go_cell() { say "  set-up: the $1 to $2 (console coc)"; dc "$1" focus >/dev/null; dc "$1" "console coc $2" >/dev/null; sleep 12; wait_ingame "$1" 40; sleep 3; CELL_AT[$1]=$2; }
both_cell() {
	say "set-up: both games to $1 (console coc)"; enter_both "$1" 16; sleep 3; CELL_AT[host]=$1; CELL_AT[vm]=$1
	joined || say "the friend is not in the session after the load ($(dc vm 'net status' | grep -oE 'status=[a-z]+' | head -1))"
}

# ---- containers ------------------------------------------------------------------------------------------------------------------
# pick_box <who> <keeper regex> [skip...]: the nearest container to that player (within PICK_RADIUS) a player can loot: a plugin's
# (never a game-made FF reference), not a workshop, rack or display, not locked or disabled, nobody's (refOwner 0: no theft), held
# by the other game too, whose keeper in that game matches. PICKED and PICKED_NAME; 1 when none
pick_box() {
	local who=$1 want=$2 skip=" ${*:3} " p d c name ri k
	PICKED=""; PICKED_NAME=""; p=$(pos_of "$who")
	while read -r d c name; do
		[ -n "$c" ] || continue
		case "$c" in FF*) continue;; esac
		case "$skip" in *" $c "*) continue;; esac
		case "$name" in ""|*Workshop*|*Workbench*|*Rack*|*Display*|*Mannequin*) continue;; esac
		ri=$(ask "$who" "refinfo $c")
		[ "$(field "$ri" locked)" = yes ] && continue
		[ "$(field "$ri" disabled)" = true ] && continue
		k=$(ask "$who" "storage keeper $c")
		[ "$(field "$k" refOwner)" = 00000000 ] || continue
		[[ $(sed -nE 's/^[0-9A-F]{8}: (.*) \(owner .*/\1/p' <<<"$k") =~ $want ]] || continue
		[ "${PICK_BOTH:-1}" = 1 ] && case "$(ask "$(other_game "$who")" "refinfo $c")" in ""|error*) continue;; esac
		PICKED=$c; PICKED_NAME=$name; return 0
	done < <(ask "$who" "refs 31 $PICK_RADIUS" | tr ';' '\n' \
		| sed -nE "s/^ *([0-9A-F]{8}) base=[0-9A-F]+ '([^']*)' .* at ([-0-9.]+) ([-0-9.]+) [-0-9.]+ *$/\3 \4 \1 \2/p" \
		| awk -v p="$p" '{ split(p, q, " "); x = $1; y = $2; id = $3; $1 = $2 = $3 = ""; printf "%d %s %s\n", (x - q[1]) ^ 2 + (y - q[2]) ^ 2, id, substr($0, 4) }' | sort -n)
	return 1
}
# judge <step> <shared|own> <took yes|no> <put yes|no> <what was read>
judge() {
	if [ "$2" = shared ]; then
		if [ "$3" = yes ] && [ "$4" = yes ]; then step "$1" PASS "shared, as expected: $5"; else step "$1" FAIL "expected shared: $5"; fi
	elif [ "$3" = no ] && [ "$4" = no ]; then step "$1" PASS "each player's own, as expected: $5"
	else step "$1" FAIL "expected each player's own: $5"; fi
}
# _enough <who> <ref>: that game's copy holds at least STOCK of MK1 (N: what it holds)
_enough() { N=$(cnt "$1" "$2" $MK1); is_int "$N" && [ "$N" -ge "$STOCK" ]; }
# stock_box <host's ref> <friend's ref>: STOCK of MK1 put in the box the way its loot reaches the copies (the header's "trial"):
# console additem in each copy for an ordinary box; a player's put (STOCK_BY=<who>; the host on its own for a box the host's game
# keeps as shared storage) for a box whose friend's copy shows something else than its own things. Then checked straight away:
# each copy that holds its own things with its menu closed (the console's both, the putter's, a friend's built copy) must hold
# STOCK; a friend's view of shared storage is checked as its menu opens. STOCK_NOTE: how it was stocked; STOCK_WHY: why not (1)
stock_box() {
	local -A R=([host]=$1 [vm]=$2)
	local by=${STOCK_BY:-} w o n out
	STOCK_WHY=""; STOCK_NOTE=""
	[ -z "$by" ] && [ "$(keeper_of host "$1")" = ours ] && by=host
	if [ -z "$by" ]; then
		for w in host vm; do dc "$w" "console ${R[$w]}.additem $MK1 $STOCK" >/dev/null; done
		sleep 1
		say "  set-up: each game's copy stocked with $STOCK of $MK1 (console additem, a from-nothing add the mod never sends)"
		for w in host vm; do
			_enough "$w" "${R[$w]}" || { STOCK_WHY="the $w's copy ${R[$w]} holds '$N' of $MK1 right after its console additem of $STOCK"; return 1; }
			n="$n $w $N"
		done
		STOCK_NOTE="stocked by console additem in each copy; then held:$n"
		say "  set-up check: the stock is in both copies (held:$n)"
		return 0
	fi
	o=$(other_game "$by")
	dc "$by" "console player.additem $MK1 $STOCK" >/dev/null; sleep 1
	out=$(dc "$by" "storage put ${R[$by]} $MK1 $STOCK"); sleep "$SYNC"
	say "  set-up: the $by given $STOCK of $MK1 (console additem) and put them in its copy ${R[$by]} (dev storage put, the menu's transfer, reported as a player's put: '$out')"
	_enough "$by" "${R[$by]}" || { STOCK_WHY="the $by's copy ${R[$by]} holds '$N' of $MK1 $SYNC s after its put ('$out')"; return 1; }
	n=$N
	if [ "$(keeper_of "$o" "${R[$o]}")" = "a friend's" ]; then
		STOCK_NOTE="put in by the $by ('$out'), which then held $n"
		say "  set-up check: the $by's copy holds $n; the $o's view of it is read as its menu opens"
		return 0
	fi
	wait_for 20 _enough "$o" "${R[$o]}" || { STOCK_WHY="the $by's put ($n in its copy) did not reach the $o's copy ${R[$o]} in 20 s ('$N' of $MK1)"; return 1; }
	STOCK_NOTE="put in by the $by ('$out'); then held: $by $n, $o $N"
	say "  set-up check: the stock is in both copies (the $by's $n, the $o's $N)"
}
# trial <step> <shared|own> <taker> <host's ref> <friend's ref> [note]: the four parts of the header's "trial". STOCK_BY=<who>
# before it: the box stocked by that player's put (stock_box)
trial() {
	local st=$1 want=$2 A=$3 B w a0 a1 a2r a2b b0 b1 b2b b2a pb pa took=no put=no; B=$(other_game "$3")
	local -A R=([host]=$4 [vm]=$5)
	want "$st" || return 0
	# a set-up that failed: the step's VOID at once, both menus closed
	_tvoid() { box_close host; box_close vm; step "$st" VOID "$1"; return 1; }
	# _tlost <who> <held before> <as the menu shows it>: a copy that held the stock right before its menu opened (dev count, menu
	# closed) and showed less with it open lost things as the menu opened: the step's FAIL, not its set-up's VOID (a friend's view of
	# a box another game keeps is not the copy's own things: left to the VOID)
	_tlost() {
		{ is_int "$2" && [ "$2" -ge "$STOCK" ]; } || return 1
		[ "$(keeper_of "$1" "${R[$1]}")" = "a friend's" ] && return 1
		box_close host; box_close vm
		step "$st" FAIL "the $1's copy ${R[$1]} held $2 of $MK1 right before its menu opened and showed '$3' with it open ($STOCK_NOTE)"
	}
	say "---- $st: ${6:+$6; }the $A takes, the $B checks and puts, the $A checks (the host's box $4, the friend's $5); expected: $want"
	for w in host vm; do
		case "$(ask "$w" "refinfo ${R[$w]}")" in ""|error*) _tvoid "set-up: the $w's game has no ${R[$w]}"; return 1;; esac
	done
	clear_menus host >/dev/null; clear_menus vm >/dev/null
	stock_box "${R[host]}" "${R[vm]}" || { _tvoid "set-up: the stock did not go in: $STOCK_WHY"; return 1; }
	step_aside "$A" "${R[$A]}" 350 >/dev/null
	pb=$(cnt "$B" "${R[$B]}" $MK1)
	box_open "$B" "${R[$B]}" || { _tvoid "set-up: the $B's container menu at ${R[$B]} was not ready: $OPENED_BY"; return 1; }
	b0=$(cnt "$B" "${R[$B]}" $MK1); box_close "$B"
	say "  1. the $B opened it ($OPENED_BY): $b0 of $MK1 in its copy ('$pb' right before the menu opened)"
	if ! { is_int "$b0" && [ "$b0" -ge "$STOCK" ]; }; then
		_tlost "$B" "$pb" "$b0" && return 1
		_tvoid "set-up: the stock is not in the $B's copy as its menu shows it ($MK1: '$b0', '$pb' right before; $STOCK_NOTE)"; return 1
	fi
	step_aside "$B" "${R[$B]}" 350 >/dev/null
	pa=$(cnt "$A" "${R[$A]}" $MK1)
	box_open "$A" "${R[$A]}" || { _tvoid "set-up: the $A's container menu at ${R[$A]} was not ready: $OPENED_BY"; return 1; }
	a0=$(cnt "$A" "${R[$A]}" $MK1)
	if ! { is_int "$a0" && [ "$a0" -ge "$STOCK" ]; }; then
		_tlost "$A" "$pa" "$a0" && return 1
		_tvoid "set-up: the stock is not in the $A's copy as its menu shows it ($MK1: '$a0', '$pa' right before; $STOCK_NOTE)"; return 1
	fi
	if ! take_all "$A" "${R[$A]}" "$a0"; then a1=$(cnt "$A" "${R[$A]}" $MK1); _tvoid "set-up: the $A's R took nothing ($MK1 $a0 -> '$a1'): $TAKE_WHY"; return 1; fi
	a1=$(cnt "$A" "${R[$A]}" $MK1); a2r=$(cnt "$A" "${R[$A]}" $MK2); box_close "$A"
	say "  2. the $A opened it ($OPENED_BY), took all with a real R: $MK1 $a0 -> $a1 in its copy"
	{ is_int "$a1" && [ "$a1" -lt "$a0" ]; } || { _tvoid "set-up: the $A's R took nothing ($MK1 $a0 -> '$a1')"; return 1; }
	sleep "$SYNC"
	step_aside "$A" "${R[$A]}" 350 >/dev/null
	dc "$B" "console player.additem $MK2 $PUTN" >/dev/null
	say "  set-up: the $B given $PUTN of $MK2 to put in (console additem)"
	box_open "$B" "${R[$B]}" || { _tvoid "set-up: the $B's container menu was not ready the second time: $OPENED_BY"; return 1; }
	b1=$(cnt "$B" "${R[$B]}" $MK1); b2b=$(cnt "$B" "${R[$B]}" $MK2)
	dc "$B" "storage put ${R[$B]} $MK2 $PUTN" >/dev/null; sleep 1.5
	b2a=$(cnt "$B" "${R[$B]}" $MK2); box_close "$B"
	say "  3. the $B opened it again ($OPENED_BY): $MK1 $b0 -> $b1; put $PUTN of $MK2 (dev storage put, the menu's transfer): $b2b -> $b2a"
	{ is_int "$b0" && is_int "$b1"; } || { _tvoid "set-up: the $B's copy was not read ($MK1 '$b0' then '$b1')"; return 1; }
	{ is_int "$b2b" && is_int "$b2a" && [ "$b2a" -gt "$b2b" ]; } || { _tvoid "set-up: the $B's put did not happen ($MK2 '$b2b' -> '$b2a')"; return 1; }
	sleep "$SYNC"
	step_aside "$B" "${R[$B]}" 350 >/dev/null
	box_open "$A" "${R[$A]}" || { _tvoid "set-up: the $A's container menu was not ready the second time: $OPENED_BY"; return 1; }
	a2b=$(cnt "$A" "${R[$A]}" $MK2); box_close "$A"
	say "  4. the $A opened it again ($OPENED_BY): $MK2 $a2r -> $a2b in its copy"
	{ is_int "$a2r" && is_int "$a2b"; } || { _tvoid "set-up: the $A's copy was not read ($MK2 '$a2r' then '$a2b')"; return 1; }
	[ "$b1" -lt "$b0" ] && took=yes; [ "$a2b" -gt "$a2r" ] && put=yes
	judge "$st" "$want" $took $put "the $A's take reached the $B's copy: $took ($MK1 $b0 -> $b1); the $B's put reached the $A's copy: $put ($MK2 $a2r -> $a2b)"
}
# unloaded_trial <step> <shared|own>: the friend takes and puts at a container of UNLOADED_CELL while the host's game has that cell
# unloaded (the host at WORLD_CELL); then the host goes there and opens it. Both games at WORLD_CELL on entry and on return
unloaded_trial() {
	local st=$1 want=$2 U h0 h1 h2a h2b v0 v1 v2b v2a hc vc took=no put=no
	want "$st" || return 0
	_uvoid() { step "$st" VOID "$1"; box_close host; box_close vm; go_cell host "$WORLD_CELL"; go_cell vm "$WORLD_CELL"; return 1; }
	say "---- $st: the friend loots a container in $UNLOADED_CELL while the host's game has that cell unloaded; expected: $want"
	at_cell "$WORLD_CELL" || both_cell "$WORLD_CELL"
	go_cell host "$UNLOADED_CELL"
	PICK_BOTH=0 pick_box host '^not shared storage$' || { _uvoid "set-up: no container in $UNLOADED_CELL within $PICK_RADIUS u of the host (UNLOADED_CELL)"; return 1; }   # the friend's game has not loaded the cell
	U=$PICKED; say "  the box: $U '$PICKED_NAME'"
	dc host "console $U.additem $MK1 $STOCK" >/dev/null; sleep 1; clear_menus host >/dev/null
	say "  set-up: the host's copy stocked with $STOCK of $MK1 (console additem)"
	box_open host "$U" || { _uvoid "set-up: the host's container menu was not ready: $OPENED_BY"; return 1; }
	h0=$(cnt host "$U" $MK1); h2a=$(cnt host "$U" $MK2); box_close host
	say "  the host opened it ($OPENED_BY): $MK1 $h0, $MK2 $h2a; the host leaves the cell"
	{ is_int "$h0" && [ "$h0" -ge "$STOCK" ] && is_int "$h2a"; } || { _uvoid "set-up: the stock is not in the host's copy as its menu shows it ($MK1 '$h0', $MK2 '$h2a')"; return 1; }
	go_cell host "$WORLD_CELL"
	go_cell vm "$UNLOADED_CELL"
	hc=$(cell_of host); vc=$(cell_of vm)
	[ -n "$hc" ] && [ "$hc" != "$vc" ] || { _uvoid "set-up: the host's cell ($hc) is the friend's ($vc): the host's game has it loaded"; return 1; }
	dc vm "console $U.additem $MK1 $STOCK" >/dev/null; sleep 1; clear_menus vm >/dev/null
	say "  set-up: the friend's copy stocked with $STOCK of $MK1 (console additem); the host is in cell $hc, the friend in $vc"
	box_open vm "$U" || { _uvoid "set-up: the friend's container menu was not ready: $OPENED_BY"; return 1; }
	v0=$(cnt vm "$U" $MK1)
	{ is_int "$v0" && [ "$v0" -ge "$STOCK" ]; } || { _uvoid "set-up: the stock is not in the friend's copy as its menu shows it ($MK1 '$v0')"; return 1; }
	if ! take_all vm "$U" "$v0"; then v1=$(cnt vm "$U" $MK1); _uvoid "set-up: the friend's R took nothing ($MK1 $v0 -> '$v1'): $TAKE_WHY"; return 1; fi
	v1=$(cnt vm "$U" $MK1); box_close vm
	dc vm "console player.additem $MK2 $PUTN" >/dev/null
	box_open vm "$U" || { _uvoid "set-up: the friend's container menu was not ready the second time: $OPENED_BY"; return 1; }
	v2b=$(cnt vm "$U" $MK2); dc vm "storage put $U $MK2 $PUTN" >/dev/null; sleep 1.5; v2a=$(cnt vm "$U" $MK2); box_close vm
	say "  the friend took all with a real R ($MK1 $v0 -> $v1) and put $PUTN of $MK2 (given by console; dev storage put): $v2b -> $v2a"
	{ is_int "$v2b" && is_int "$v2a" && [ "$v2a" -gt "$v2b" ]; } || { _uvoid "set-up: the friend's put did not happen ($MK2 '$v2b' -> '$v2a')"; return 1; }
	go_cell vm "$WORLD_CELL"; sleep "$SYNC"
	go_cell host "$UNLOADED_CELL"; sleep "$SYNC"
	box_open host "$U" || { _uvoid "set-up: the host's container menu was not ready after its return: $OPENED_BY"; return 1; }
	h1=$(cnt host "$U" $MK1); h2b=$(cnt host "$U" $MK2); box_close host
	go_cell host "$WORLD_CELL"
	{ is_int "$h0" && is_int "$h1" && is_int "$h2a" && is_int "$h2b"; } || { step "$st" VOID "set-up: the host's copy was not read ($MK1 '$h0' '$h1', $MK2 '$h2a' '$h2b')"; return 1; }
	[ "$h1" -lt "$h0" ] && took=yes; [ "$h2b" -gt "$h2a" ] && put=yes
	judge "$st" "$want" $took $put "on the host's return to the cell: the friend's take is in its copy: $took ($MK1 $h0 -> $h1); the friend's put: $put ($MK2 $h2a -> $h2b)"
}
# rules_check <step> <true|false>: both games play by the host's rule (dev rules: the welcome's), not by the friend's own switch.
# Read (and said) even when the step is not chosen: the steps after it play by that rule
rules_check() {
	local h v hi vi
	h=$(rule_of host); v=$(rule_of vm); hi=$(field "$(ask host rules)" inSession); vi=$(field "$(ask vm rules)" inSession)
	say "  rules: host perPlayerLoot=$h inSession=$hi | friend perPlayerLoot=$v inSession=$vi | the friend's own switch: ${VM_OWN:-?}; the friend's HUD: '$(rhud vm)'"
	if [ -z "$h$v" ]; then step "$1" FAIL "neither game's rules name perPlayerLoot (a build without the rule)"
	elif [ "$h" = "$2" ] && [ "$v" = "$2" ]; then step "$1" PASS "both games play by the host's perPlayerLoot=$2 (the friend's own switch: ${VM_OWN:-?})"
	else step "$1" FAIL "wanted perPlayerLoot=$2 in both: host '$h', friend '$v' (the friend's own switch: ${VM_OWN:-?})"; fi
}
# pick_openable <who> <keeper regex> [skip...]: pick_box, and the box opened once (box_open: a real E, else console activate) and
# closed in each game: one whose menu doesn't open in either (a trash can's lid script opens no container menu) is passed over
# for the next nearest, up to PICK_TRIES boxes. PICKED as pick_box; 1 when none opened in both
pick_openable() {
	local who=$1 re=$2 skip="${*:3}" i w ok
	for i in $(seq 1 "$PICK_TRIES"); do
		# shellcheck disable=SC2086
		pick_box "$who" "$re" $skip || { PICKED=""; return 1; }
		ok=1
		for w in host vm; do
			if ! box_open "$w" "$PICKED"; then
				ok=""; box_close "$w"
				say "  set-up check: $PICKED '$PICKED_NAME' is passed over: in the $w's game, $OPENED_BY"
				break
			fi
			box_close "$w"; step_aside "$w" "$PICKED" 350 >/dev/null
		done
		[ -n "$ok" ] && { say "  set-up check: $PICKED '$PICKED_NAME' opens a container menu in both games"; return 0; }
		skip="$skip $PICKED"
	done
	PICKED=""; return 1
}
# home_trial <step>: a world container made the host's player's (as a home's: in the host's save only) and looted. With shared
# storage on the host's game keeps it once its scan lists it, and the host stocks it by a put (stock_box)
home_trial() {
	local st=$1 S
	want "$st" || return 0
	at_cell "$WORLD_CELL" || both_cell "$WORLD_CELL"
	S=$(storage_rule)
	say "---- $st: a box in $WORLD_CELL that opens in both games, made the host's player's (shared storage $S)"
	pick_openable host '^not shared storage$' "$W" || { step "$st" VOID "set-up: no box near the host in $WORLD_CELL that nobody keeps yet and that opens a container menu in both games ($PICK_TRIES tried: PICK_TRIES, PICK_RADIUS)"; return 1; }
	HOME_BOX=$PICKED
	dc host "console $HOME_BOX.setownership" >/dev/null; sleep 2
	say "  set-up: $HOME_BOX '$PICKED_NAME' made the host's player's (console $HOME_BOX.setownership: a home's container, the host's save only); refOwner now $(field "$(ask host "storage keeper $HOME_BOX")" refOwner), in the friend's game $(field "$(ask vm "storage keeper $HOME_BOX")" refOwner)"
	if [ "$S" = true ]; then
		wait_for 75 _keeper_is host "$HOME_BOX" '^ours$' || { step "$st" VOID "set-up: shared storage on, but the host's scan never listed $HOME_BOX (keeper '$(keeper_of host "$HOME_BOX")')"; return 1; }
		say "  the host's scan listed it: keeper host '$(keeper_of host "$HOME_BOX")', friend '$(keeper_of vm "$HOME_BOX")'"
		trial "$st" shared vm "$HOME_BOX" "$HOME_BOX" "shared storage on: the host's game keeps it"
	else
		trial "$st" own vm "$HOME_BOX" "$HOME_BOX" "shared storage off: a home's container follows the rule"
	fi
}
# host_opens_once <ref>: the host opens the box and closes it (box_open: a real E). The host's scan lists only a box whose
# inventory its game has made, which a box nobody has opened or read does not have yet (the settlement-before trial opens it in
# both games; without that step nobody has): so the host opens it once first, as a player who looks in their own box does
host_opens_once() {
	if box_open host "$1"; then say "  set-up: the host opened $1 once ($OPENED_BY) and closed it, so its game has made the box's inventory before its scan"
	else say "  set-up: the host's menu at $1 did not open ($OPENED_BY): its scan may never list it"; fi
	box_close host; step_aside host "$1" 350 >/dev/null
}
# settle_steps <phase>: at SETTLE_CELL, a box of the host's settlement before and after the host's scan lists it (both games at
# SETTLE_CELL after). The box is picked, and the settlement made the host's, even when only the "after" step is chosen
settle_steps() {
	local p=$1 S SB
	want "$p/settlement-before" || want "$p/settlement-after" || return 0
	S=$(storage_rule)
	both_cell "$SETTLE_CELL"
	if [ "$(owned_host)" = true ]; then say "  the host's settlement is the host's on arrival: its boxes may be listed already"; set_owned 0; fi
	if ! pick_box host '^not shared storage$'; then
		step "$p/settlement-before" VOID "set-up: no box near the host in $SETTLE_CELL that the session doesn't keep (all listed before: FRESH_SESSION=1, or another SETTLE_CELL/SETTLE_BENCH)"
		step "$p/settlement-after" VOID "set-up: no box (above)"; return 1
	fi
	SB=$PICKED; say "  the box: $SB '$PICKED_NAME' (the host's settlement nobody's: no game keeps it)"
	trial "$p/settlement-before" own vm "$SB" "$SB" "before the host's scan lists it"
	set_owned 1
	want "$p/settlement-after" || return 0
	want "$p/settlement-before" || host_opens_once "$SB"
	if [ "$S" = true ]; then
		if wait_for 75 _keeper_is host "$SB" '^ours$'; then
			say "  the host's scan listed it: keeper host '$(keeper_of host "$SB")', friend '$(keeper_of vm "$SB")'"
			trial "$p/settlement-after" shared vm "$SB" "$SB" "after the host's scan listed it (shared storage on)"
		else step "$p/settlement-after" VOID "set-up: the host's scan never listed $SB (keeper '$(keeper_of host "$SB")')"; fi
	else
		sleep 35; say "  shared storage off: nobody keeps it (keeper host '$(keeper_of host "$SB")')"
		trial "$p/settlement-after" own vm "$SB" "$SB" "the host's settlement again, shared storage off"
	fi
}
BUILT=""
# scrap_built <ref>: the host's built box scrapped by dev wsscrap, which finds a reference by its ID in the host's running game: a
# piece the run built is never saved, so a restart of the host's game, or its cell unloaded, leaves no such reference (wsscrap's
# "usage" answer is that: no reference by that ID). So it is scrapped in the game and cell that built it, as its step ends
scrap_built() {
	local out
	case "$(ask host "refinfo $1")" in
	""|error*) say "  clean-up: the host's built box $1 is gone already (the host's game restarted, or its cell unloaded it): nothing to scrap"; BUILT=${BUILT/ $1/}; return 0;;
	esac
	out=$(dc host "wsscrap $1")
	say "  clean-up: the host's built box $1 scrapped (dev wsscrap): $(cut -c1-160 <<<"$out")"
	[[ $out == scrapped* ]] && BUILT=${BUILT/ $1/}
	return 0
}
# _host_in_ws: the host in workshop mode by its real E at SETTLE_BENCH; a walk wedged among Sanctuary's clutter brings the host
# to the cell's start by console (coc, said) and walks again, as workshop-host-builds.sh does
_host_in_ws() {
	_ws_in host && return 0
	ws_enter_real host "$SETTLE_BENCH" && { say "  set-up: the host in workshop mode by its real E ($ENTER_SAID)"; return 0; }
	say "  set-up: the host's walk to the workbench ended $BENCH_DIST u off (console coc $SETTLE_CELL, then the walk again)"
	dc host focus >/dev/null; dc host "console coc $SETTLE_CELL" >/dev/null; sleep 6; wait_ingame host 60
	ws_enter_real host "$SETTLE_BENCH" && { say "  set-up: the host in workshop mode by its real E ($ENTER_SAID)"; return 0; }
	BUILD_WHY="the host's real E opened no workshop mode ($ENTER_SAID; rollover '$ROLLOVER')"; return 1
}
# _host_pick: in workshop mode, FURNITURE > CONTAINERS by the menu's keys, then Right (and back with Left: the menu remembers
# where it was in the category) until the ghost held is BUILT_BASE. GHOST: the held ghost
_host_pick() {
	local i g; GHOST=""
	[ "$(field "$(ws_state host)" held)" != 00000000 ] && { rkey host $VK_TAB; sleep 1; }
	ws_top host || { BUILD_WHY="the build menu did not come to its top ($(ws_path host))"; return 1; }
	ws_nav host FURNITURE CONTAINERS || { BUILD_WHY="the build menu: $WS_NAV"; return 1; }
	for i in $(seq 1 30); do [ "$(field "$(ws_state host)" heldBase)" = "$BUILT_BASE" ] && break; rkey host $VK_RIGHT; sleep 0.7; done
	if [ "$(field "$(ws_state host)" heldBase)" != "$BUILT_BASE" ]; then for i in $(seq 1 30); do [ "$(field "$(ws_state host)" heldBase)" = "$BUILT_BASE" ] && break; rkey host $VK_LEFT; sleep 0.7; done; fi
	[ "$(field "$(ws_state host)" heldBase)" = "$BUILT_BASE" ] || { BUILD_WHY="FURNITURE > CONTAINERS never held base $BUILT_BASE"; return 1; }
	g=$(field "$(ws_state host)" held); [ -n "$g" ] && [ "$g" != 00000000 ] || { BUILD_WHY="no ghost held"; return 1; }
	GHOST=$g
}
# _host_put: the ghost turned green by real mouse moves (ws_green) and put down with Enter. PUT: the piece
_host_put() {
	local g=$GHOST; PUT=""
	ws_green host || { BUILD_WHY="the ghost never went green ($(ws_state host | grep -oE 'canPlace=[a-z]+ placeStatus=[0-9]+'))"; return 1; }
	rkey host $VK_ENTER; sleep 1.5
	if [ "$(field "$(ws_state host)" held)" = "$g" ] || [ "$(field "$(dc host "refinfo $g")" deleted)" != false ]; then BUILD_WHY="Enter put nothing down ($(ws_state host | cut -c1-140))"; return 1; fi
	PUT=$g
}
# host_builds: the host builds a BUILT_BASE at its settlement the way a player does: workshop mode by its real E at the workbench,
# a real walk to open ground, FURNITURE > CONTAINERS > the box by the menu's keys, the ghost turned green by real mouse moves,
# Enter, and out of workshop mode (ws_leave). A ghost that never goes green where the host stands: the host walks (a real walk)
# to the next stretch of open ground (BUILT_SPOTS). H: the piece; BUILD_WHY: why not (1)
host_builds() {
	local try spot; H=""; BUILD_WHY=""
	_host_in_ws || return 1
	dc host "pad unplug" >/dev/null
	for try in 0 1 2 3; do
		spot=$(cut -d' ' -f$((try + 1)) <<<"$BUILT_SPOTS" | tr ',' ' ')
		[ -n "$spot" ] && rwalk host $spot 60
		_host_pick || break
		_host_put && { H=$PUT; break; }
		say "  set-up: the host's build at $spot: $BUILD_WHY"
	done
	ws_leave host
	[ -n "$H" ] || return 1
	say "  set-up: the host built $H (base $BUILT_BASE) at $(field "$(dc host "refinfo $H")" x) $(field "$(dc host "refinfo $H")" y) through workshop mode's own menu (real E, keys, mouse, Enter); out of workshop mode $WS_LEFT"
}
# built_trial <step>: the host builds a box at its settlement (both games at SETTLE_CELL) the way a player does (host_builds),
# shared with any rule. The friend's copy shows the session's book of the piece, so the host stocks it by a put once the build has
# settled (BUILT_SETTLE). As the step ends, with both menus closed and the friend stepped away from its copy, the box is scrapped
# after BUILT_SCRAP_SETTLE s (dev wsscrap: the run's own clean-up, not part of what is judged)
built_trial() {
	local st=$1 C n0
	want "$st" || return 0
	_has_copy() { C=$(ws_copy_of vm "$H"); [ -n "$C" ]; }
	say "---- $st: the host builds a box ($BUILT_BASE) at its settlement"
	at_cell "$SETTLE_CELL" || both_cell "$SETTLE_CELL"
	[ "$(owned_host)" = true ] || set_owned 1
	if ! host_builds; then step "$st" VOID "set-up: the host's build through workshop mode did not put a box down: $BUILD_WHY"; return 1; fi
	BUILT="$BUILT $H"
	if ! wait_for 20 _has_copy; then step "$st" VOID "set-up: the friend's game made no copy of the host's box $H"; _built_done "$H" ""; return 1; fi
	sleep "$BUILT_SETTLE"; n0=$(cnt host "$H" $MK1)
	say "  set-up: the friend's copy is $C; $BUILT_SETTLE s after the build the host's box holds '$n0' of $MK1"
	STOCK_BY=host trial "$st" shared host "$H" "$C" "a container the host built"
	_built_done "$H" "$C"
}
# _built_done <host's piece> <friend's copy>: both menus closed, the friend a step away from its copy, BUILT_SCRAP_SETTLE s, then
# the scrap (a copy buried a moment after the friend's menu at it closed is the one case the rig saw a friend's next box not open)
_built_done() {
	box_close host; box_close vm
	[ -n "$2" ] && step_aside vm "$2" 350 >/dev/null
	sleep "$BUILT_SCRAP_SETTLE"
	scrap_built "$1"
}

# ---- what the run changes, put back however it ends ----------------------------------------------------------------------------
FLIP_INI=""; HSW0=""; VSW0=""; OWN0=""; declare -A MK0
end_restore() {
	local w m n
	if [ -n "$FLIP_INI" ]; then cp -p "$FLIP_INI" "$HOST_INI" && say "end: the host's ini from before the flip put back (the running game keeps its value until it restarts)"; fi
	[ -n "$HSW0" ] && { loot_switch host "${HSW0,,}"; say "end: the host's Per-player loot switch back to $SWITCH (applies from the next session hosted)"; }
	[ -n "$VSW0" ] && { loot_switch vm "${VSW0,,}"; say "end: the friend's own Per-player loot switch back to $SWITCH"; }
	for w in host vm; do
		clear_menus "$w" >/dev/null
		for m in $MK1 $MK2; do
			n=$(cnt "$w" $PLAYER "$m"); is_int "$n" && is_int "${MK0[$w:$m]}" && [ "$n" -gt "${MK0[$w:$m]}" ] && dc "$w" "console player.removeitem $m $((n - ${MK0[$w:$m]}))" >/dev/null
		done
		dc "$w" "console player.modav carryweight -$CARRY" >/dev/null
	done
	say "end: the 10mm rounds and stimpaks the run gave or took away from each player's pockets, and the carry weight, put back"
	if [ -n "$OWN0" ] && [ "$(owned_host)" != "$OWN0" ]; then
		if [ "$OWN0" = true ]; then set_owned 1; else set_owned 0; fi
	fi
	# only a built box whose step was cut short is left (each is scrapped as its step ends)
	for w in $BUILT; do scrap_built "$w"; done
	[ -n "$SESSION_ASIDE" ] && say "end: the host's session file from before the run is in $REPRO_OUT/session-aside (backup.sh restore puts the backed-up one back)"
	return 0
}

# ---- the run ---------------------------------------------------------------------------------------------------------------------
need_session
say "perplayer-loot: phases '$PHASES'; steps '${STEPS:-all}'; out $REPRO_OUT"
rmark host; rmark vm
S0=$(storage_rule)
say "the host's rules now: $(ask host rules | cut -c1-400)"
loot_switch host && HSW0=$SWITCH; loot_switch vm && VSW0=$SWITCH
OWN0=$(owned_host)
for w in host vm; do for m in $MK1 $MK2; do MK0[$w:$m]=$(cnt "$w" $PLAYER "$m"); done; done
on_end end_restore
for w in host vm; do dc "$w" 'god on' >/dev/null; dc "$w" "console player.modav carryweight $CARRY" >/dev/null; clear_menus "$w" >/dev/null; done
say "set-up: god mode on in both games; carry weight +$CARRY (console modav, put back at the end); shared storage: $S0; switches: host '${HSW0:-none}', friend '${VSW0:-none}'"

# old-session: the host's first hosting in this game run loaded the session file it found (the layout is unchanged)
if want old-session; then
	H=$(rlog host); SF=$(grep -oE "its session is kept in [^ ]+\.session" <<<"$H" | head -1 | awk '{print $NF}')
	LOADED=$(grep -m1 'server: loaded the saved session' <<<"$H"); UNREAD=$(grep -m1 "server: .*can't be read" <<<"$H"); NEWLO=$(grep -m1 'load order changed; starting a new session' <<<"$H")
	if [ -n "$UNREAD" ]; then step old-session FAIL "the host's game could not read its session file: ${UNREAD:0:200}"
	elif [ -z "$LOADED" ]; then step old-session VOID "no saved session was loaded at the host's hosting (${SF:-no session file named}${NEWLO:+; $NEWLO}): nothing to read"
	elif [ -n "$OLD_SESSION_BACKUP" ] && [ ! -f "$STAGE/backup/$OLD_SESSION_BACKUP/host/$SF" ]; then step old-session VOID "$SF is not in backup $OLD_SESSION_BACKUP: not known to be a file main's build wrote"
	else
		FROM=""; [ -n "$OLD_SESSION_BACKUP" ] && FROM=" ($SF is in backup $OLD_SESSION_BACKUP, saved before the PR's build was deployed)"
		step old-session PASS "${LOADED#*server: }$FROM${NEWLO:+; but: $NEWLO}"
	fi
fi
want version && step version MANUAL "a 0.24.x game is refused (same major.minor joins only): the rig runs one build at a time. By hand: with the PR's build on the host, put a 0.24.x F4Multiplayer.dll (main's build, or the v0.24.0 zip's) in the VM's Data/F4SE/Plugins with its game stopped, start it, coc a cell and join the host's lobby (rig.sh join's link). Expected: the host's log says 'server: player N refused: a different mod version (they have F4Multiplayer 0.24.x; this server has 0.25.0)' and the VM never joins; the same the other way (a 0.24.x host, the PR's build joining). Then put the PR's build back on the VM (rig.sh deploy)"

W=""
# need_world: the world box at WORLD_CELL (both games sent there first when they aren't)
need_world() {
	[ -n "$W" ] && return 0
	at_cell "$WORLD_CELL" || both_cell "$WORLD_CELL"
	pick_box host '^not shared storage$' || verdict VOID "no container a player can loot within $PICK_RADIUS u of the host in $WORLD_CELL that no game keeps (WORLD_CELL, PICK_RADIUS)"
	W=$PICKED; say "the world box: $W '$PICKED_NAME' in $WORLD_CELL (a plugin's, nobody built it, nobody keeps it)"
}
# world_trial <step> <args of trial...>: a trial at the world box, picked first when the step is chosen
world_trial() { want "$1" || return 0; need_world; trial "$1" "$2" "$3" "$W" "$W" "${@:4}"; }

for PH in $PHASES; do
	case $PH in off|on|flip|other) want_phase "$PH" || { say "==== phase $PH: none of its steps is chosen (STEPS): skipped"; continue; };; esac
	case $PH in
	off)
		say "==== phase off: the host's rule off ===="
		switches off on
		[ "$(rule_of host)" = true ] && { rehost off || verdict VOID "phase off: the friend did not join again after the host hosted again"; }
		rules_check off/welcome false
		world_trial off/world-host-takes shared host
		world_trial off/world-friend-takes shared vm
		unloaded_trial off/unloaded shared
		if want off/settlement; then
			both_cell "$SETTLE_CELL"
			[ "$(owned_host)" = true ] || set_owned 1
			if pick_box host '.'; then
				SB=$PICKED; say "  the settlement box: $SB '$PICKED_NAME'"
				[ "$S0" = true ] && host_opens_once "$SB"
				[ "$S0" = true ] && { wait_for 75 _keeper_is host "$SB" '^ours$' || say "  the host's scan has not listed $SB (keeper '$(keeper_of host "$SB")')"; }
				trial off/settlement shared vm "$SB" "$SB" "the host's settlement, shared storage $S0"
			else step off/settlement VOID "set-up: no box near the host in $SETTLE_CELL"; fi
		fi
		built_trial off/built
		;;
	on)
		say "==== phase on: the host's rule on ===="
		# the host's settlement made nobody's at its workbench before the new session starts, so the new session lists none of its boxes
		# until settle_steps makes it the host's again
		go_cell host "$SETTLE_CELL"; [ "$(owned_host)" = true ] && set_owned 0
		both_cell "$WORLD_CELL"
		switches on off
		rehost on fresh || verdict VOID "phase on: the friend did not join again after the host hosted again"
		rules_check on/welcome true
		world_trial on/world-host-takes own host
		world_trial on/world-friend-takes own vm
		home_trial on/home
		unloaded_trial on/unloaded own
		if want on/rejoin || want on/rejoin-loot; then
			want on/rejoin-loot && need_world
			say "---- on/rejoin: the friend leaves (net leave) and joins again"
			dc vm 'net leave' >/dev/null; sleep 6
			say "  out of the session: the friend's rules inSession=$(field "$(ask vm rules)" inSession) perPlayerLoot=$(rule_of vm)"
			if vm_join; then
				sleep 5; rules_check on/rejoin true
				world_trial on/rejoin-loot own host "after the friend joined again"
			else step on/rejoin VOID "set-up: the friend did not join again"; step on/rejoin-loot VOID "set-up: the friend did not join again"; fi
		fi
		settle_steps on
		built_trial on/built
		;;
	flip)
		S1=true; [ "$S0" = true ] && S1=false
		say "==== phase flip: the host's bSharedStorage $S1 (the ini edited; a copy kept), the host's game restarted ===="
		switches on off   # the host's rule on, as phase on leaves it (it turns nothing then): so flip run alone plays by it too
		FLIP_INI=$REPRO_OUT/host-ini-before-flip.ini; cp -p "$HOST_INI" "$FLIP_INI"
		if grep -qE '^[[:space:]]*bSharedStorage[[:space:]]*=' "$HOST_INI"; then sed -i -E "/^[[:space:]]*bSharedStorage[[:space:]]*=/s/(true|false|1|0)/$S1/" "$HOST_INI"
		else printf '\r\nbSharedStorage = %s\r\n' "$S1" >> "$HOST_INI"; fi
		say "set-up: the host's ini: $(grep -E '^[[:space:]]*bSharedStorage' "$HOST_INI" | tr -d '\r')"
		both_cell "$WORLD_CELL"
		if ! host_restart "$WORLD_CELL"; then
			cp -p "$FLIP_INI" "$HOST_INI"; FLIP_INI=""
			for s in welcome home settlement-before settlement-after built; do step "flip/$s" VOID "set-up: the host's game did not come back hosting, or the friend did not join it"; done
			continue
		fi
		OWN0=""   # a fresh world: the settlement's owner from the run's start is not this world's
		if [ "$(storage_rule)" != "$S1" ]; then step flip/welcome VOID "set-up: the restarted host's shared storage is '$(storage_rule)', not $S1"
		else rules_check flip/welcome true; fi
		home_trial flip/home
		settle_steps flip
		built_trial flip/built
		cp -p "$FLIP_INI" "$HOST_INI"; FLIP_INI=""; say "the host's ini put back (bSharedStorage $S0); the host's game restarted again"
		both_cell "$WORLD_CELL"
		host_restart "$WORLD_CELL" || verdict VOID "phase flip: the host's game did not come back hosting after the ini was put back, or the friend did not join"
		say "the host's shared storage: $(storage_rule)"
		;;
	other)
		say "==== phase other: the host hosts again with its rule off ===="
		both_cell "$WORLD_CELL"
		switches off on
		rehost other || verdict VOID "phase other: the friend did not join again after the host hosted again"
		rules_check other/welcome false
		world_trial other/world-friend-takes shared vm "a session hosted with the other rule"
		;;
	*) say "unknown phase '$PH' (off, on, flip, other)";;
	esac
done

for w in host vm; do rsince "$w" > "$REPRO_OUT/run-$w.log"; done
say "steps: ${RESULTS[*]}"
if [ -n "$STEPS" ]; then
	for s in $STEPS; do [[ " ${RESULTS[*]} " == *" $s: "* ]] || { say "chosen step $s never ran (its phase not in PHASES '$PHASES', or the run left it)"; VOIDS="$VOIDS $s"; }; done
fi
[ -n "$FAILS" ] && verdict YES "steps that failed:$FAILS${VOIDS:+; not set up:$VOIDS}${MANUALS:+; by hand:$MANUALS}"
[ "$PASSES" -gt 0 ] || verdict VOID "no step ran to a verdict${VOIDS:+ (not set up:$VOIDS)}"
[ -n "$VOIDS" ] && verdict VOID "no step failed, but these were not set up:$VOIDS (passed: $PASSES)"
verdict NO "all $PASSES steps passed${MANUALS:+; by hand:$MANUALS}"
