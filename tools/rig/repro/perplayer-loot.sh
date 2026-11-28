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
#   always old-session (first), version (MANUAL: the rig runs one build at a time; how to do it by hand is printed)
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
# but one could not be set up (the rig's, not a verdict), NO when every step that ran passed.
#
# What the players do in a container step (trial): the box is stocked in each game's copy with STOCK 10mm rounds (console additem:
# a from-nothing add, never sent, so each copy starts with them whatever the game rolled), then, with real walks (the pad) and real
# keys (E on the box opens the container menu, R takes all, Tab closes it):
#   1. the checker (B) opens the box and reads its copy (dev count), closes it;
#   2. the taker (A) opens it, takes all with R, closes it;
#   3. SYNC s on, B opens it again and reads its copy (did A's take reach it?), and puts PUTN stimpaks in (dev `storage put`: the
#      menu's own transfer, as workshop-host-builds.sh uses; B is given them by console additem first), closes it;
#   4. SYNC s on, A opens it again and reads its copy (did B's put reach it?).
#   shared = both reached the other copy; own = neither did. A count is read while the box is open, so a friend at a box shared
#   storage keeps reads the host's copy as the menu shows it.
# Console set-up, said where it happens: coc (all scenes), god mode, carry weight +CARRY (put back at the end), additem (stock and the
# put's stimpaks), a container made the host's player's (setownership: a home's container in the host's save only), the host's
# settlement made nobody's and the host's again (WorkshopScript.SetOwnedByPlayer, as the rig's checks do; put back at the end), the
# built box placed as the rig's workshop checks do (wsreport place + wsfinish; scrapped at the end with wsscrap), and the host's
# workshop opened once by dev `workshop enter/exit` (a host that never opened it answers a build "hasn't opened that workshop yet").
# The rule is set the way a host sets it: the F1 menu's Session options switch (dev mpmenu presses its buttons by label), and hosting
# again by its Stop hosting / Host a session buttons. Leaving is dev `net leave`; joining is the Steam join link, as rig.sh join.
# The run never saves either game. A container made the host's stays so in the host's running game.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 9000
PHASES=${*:-${PHASES:-off on flip other}}
WORLD_CELL=${WORLD_CELL:-ConcordExt}; UNLOADED_CELL=${UNLOADED_CELL:-CorvegaAssemblyPlant01}
SETTLE_CELL=${SETTLE_CELL:-SanctuaryExt}; SETTLE_BENCH=${SETTLE_BENCH:-000250FE}
BUILT_BASE=${BUILT_BASE:-00059A9A}    # a toolbox, as containers-on-leave.sh builds
MK1=${MK1:-0001F276}                  # 10mm rounds: ammo, the kind of loot the session shares
MK2=${MK2:-00023736}                  # stimpaks: aid, shared too
STOCK=${STOCK:-9}; PUTN=${PUTN:-3}; SYNC=${SYNC:-10}; PICK_RADIUS=${PICK_RADIUS:-2500}; CARRY=${CARRY:-2000}
FRESH_SESSION=${FRESH_SESSION:-1}
PLAYER=00000014; VK_R=0x52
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
# the look nudged between); a console activate only when no real E opened it (said). OPENED_BY says which
box_open() {
	local who=$1 r=$2 i
	clear_menus "$who" >/dev/null
	rwalk "$who" "$r" 110 || say "  $who's walk to $r ended short ($WALKED)"
	for i in 1 2; do
		rpress_e "$who" "$r"
		if wait_for 4 menu_open "$who" ContainerMenu; then OPENED_BY="a real E on '$ROLLOVER'"; sleep 1.5; return 0; fi
		dc "$who" "mouse 0 120" >/dev/null; sleep 0.5
	done
	say "  $who: a real E on '$ROLLOVER' opened no container menu: opened by console activate instead"
	dc "$who" focus >/dev/null; dc "$who" "console $r.activate player" >/dev/null
	if wait_for 5 menu_open "$who" ContainerMenu; then OPENED_BY="console activate (no real E opened it)"; sleep 1.5; return 0; fi
	OPENED_BY="nothing (menus: $(menus "$who"))"; return 1
}
box_close() { menu_open "$1" ContainerMenu && { rkey "$1" $VK_TAB 80; sleep 1; }; clear_menus "$1" >/dev/null; }
# take_all <who> <ref> <before>: R (take all) in the open container menu, again once when nothing moved and the menu is still up
take_all() {
	local n
	rkey "$1" $VK_R 100; sleep 2; n=$(cnt "$1" "$2" $MK1)
	if is_int "$n" && [ "$n" -ge "$3" ] && menu_open "$1" ContainerMenu; then rkey "$1" $VK_R 100; sleep 2; fi
	return 0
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
	say "  the host's game is stopped (as a quit to the desktop) and started again, loads $1 by console coc and hosts"
	powershell -NoProfile -Command "Get-Process Fallout4 -ErrorAction SilentlyContinue | Stop-Process -Force -Confirm:\$false" >/dev/null 2>&1; sleep 6
	t0=$(date +%s)
	powershell -NoProfile -Command "Start-Process -FilePath '$(cygpath -w "$HOST_GAME")\\f4se_loader.exe' -WorkingDirectory '$(cygpath -w "$HOST_GAME")'"
	for i in $(seq 1 90); do sleep 2; [ "$(stat -c %Y "$HOST_F4SE/F4Multiplayer.log" 2>/dev/null || echo 0)" -ge "$t0" ] && grep -q 'Game data ready' "$HOST_F4SE/F4Multiplayer.log" && { ok=1; break; }; done
	[ -n "$ok" ] || return 1
	for i in $(seq 1 30); do dc host status | grep -q '^ingame=' && break; sleep 2; done
	dc host focus >/dev/null; sleep 1; dc host "console coc $1" >/dev/null
	for i in $(seq 1 60); do dc host focus >/dev/null; dc host status | grep -q 'ingame=true' && break; sleep 2; done
	dc host 'god on' >/dev/null; dc host "console player.modav carryweight $CARRY" >/dev/null; sleep 5
	if ! wait_for 40 _new_lobby ""; then _mp_fresh host; _mp_go host '^Host a session$'; dc host "mpmenu close" >/dev/null; wait_for 40 _new_lobby "" || return 1; fi
	vm_join
}
go_cell() { say "  set-up: the $1 to $2 (console coc)"; dc "$1" focus >/dev/null; dc "$1" "console coc $2" >/dev/null; sleep 12; wait_ingame "$1" 40; sleep 3; }
both_cell() {
	say "set-up: both games to $1 (console coc)"; enter_both "$1" 16; sleep 3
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
# trial <step> <shared|own> <taker> <host's ref> <friend's ref> [note]: the four parts of the header's "trial"
trial() {
	local st=$1 want=$2 A=$3 B w a0 a1 a2r a2b b0 b1 b2b b2a took=no put=no; B=$(other_game "$3")
	local -A R=([host]=$4 [vm]=$5)
	say "---- $st: ${6:+$6; }the $A takes, the $B checks and puts, the $A checks (the host's box $4, the friend's $5); expected: $want"
	for w in host vm; do
		case "$(ask "$w" "refinfo ${R[$w]}")" in ""|error*) step "$st" VOID "the $w's game has no ${R[$w]}"; return 1;; esac
		dc "$w" "console ${R[$w]}.additem $MK1 $STOCK" >/dev/null
	done
	sleep 1; clear_menus host >/dev/null; clear_menus vm >/dev/null
	say "  set-up: each game's copy stocked with $STOCK of $MK1 (console additem, a from-nothing add the mod never sends)"
	step_aside "$A" "${R[$A]}" 350 >/dev/null
	box_open "$B" "${R[$B]}" || { step "$st" VOID "the $B's E opened no container menu at ${R[$B]} ($OPENED_BY)"; return 1; }
	b0=$(cnt "$B" "${R[$B]}" $MK1); box_close "$B"
	say "  1. the $B opened it ($OPENED_BY): $b0 of $MK1 in its copy"
	step_aside "$B" "${R[$B]}" 350 >/dev/null
	box_open "$A" "${R[$A]}" || { step "$st" VOID "the $A's E opened no container menu at ${R[$A]} ($OPENED_BY)"; return 1; }
	a0=$(cnt "$A" "${R[$A]}" $MK1)
	{ is_int "$a0" && [ "$a0" -ge "$STOCK" ]; } || { box_close "$A"; step "$st" VOID "the stock is not in the $A's copy ($MK1: '$a0')"; return 1; }
	take_all "$A" "${R[$A]}" "$a0"
	a1=$(cnt "$A" "${R[$A]}" $MK1); a2r=$(cnt "$A" "${R[$A]}" $MK2); box_close "$A"
	say "  2. the $A opened it ($OPENED_BY), took all with a real R: $MK1 $a0 -> $a1 in its copy"
	{ is_int "$a1" && [ "$a1" -lt "$a0" ]; } || { step "$st" VOID "the $A's R took nothing ($MK1 $a0 -> '$a1')"; return 1; }
	sleep "$SYNC"
	step_aside "$A" "${R[$A]}" 350 >/dev/null
	dc "$B" "console player.additem $MK2 $PUTN" >/dev/null
	say "  set-up: the $B given $PUTN of $MK2 to put in (console additem)"
	box_open "$B" "${R[$B]}" || { step "$st" VOID "the $B's E opened no container menu the second time ($OPENED_BY)"; return 1; }
	b1=$(cnt "$B" "${R[$B]}" $MK1); b2b=$(cnt "$B" "${R[$B]}" $MK2)
	dc "$B" "storage put ${R[$B]} $MK2 $PUTN" >/dev/null; sleep 1.5
	b2a=$(cnt "$B" "${R[$B]}" $MK2); box_close "$B"
	say "  3. the $B opened it again ($OPENED_BY): $MK1 $b0 -> $b1; put $PUTN of $MK2 (dev storage put, the menu's transfer): $b2b -> $b2a"
	{ is_int "$b0" && is_int "$b1"; } || { step "$st" VOID "the $B's copy was not read ($MK1 '$b0' then '$b1')"; return 1; }
	{ is_int "$b2b" && is_int "$b2a" && [ "$b2a" -gt "$b2b" ]; } || { step "$st" VOID "the $B's put did not happen ($MK2 '$b2b' -> '$b2a')"; return 1; }
	sleep "$SYNC"
	step_aside "$B" "${R[$B]}" 350 >/dev/null
	box_open "$A" "${R[$A]}" || { step "$st" VOID "the $A's E opened no container menu the second time ($OPENED_BY)"; return 1; }
	a2b=$(cnt "$A" "${R[$A]}" $MK2); box_close "$A"
	say "  4. the $A opened it again ($OPENED_BY): $MK2 $a2r -> $a2b in its copy"
	{ is_int "$a2r" && is_int "$a2b"; } || { step "$st" VOID "the $A's copy was not read ($MK2 '$a2r' then '$a2b')"; return 1; }
	[ "$b1" -lt "$b0" ] && took=yes; [ "$a2b" -gt "$a2r" ] && put=yes
	judge "$st" "$want" $took $put "the $A's take reached the $B's copy: $took ($MK1 $b0 -> $b1); the $B's put reached the $A's copy: $put ($MK2 $a2r -> $a2b)"
}
# unloaded_trial <step> <shared|own>: the friend takes and puts at a container of UNLOADED_CELL while the host's game has that cell
# unloaded (the host at WORLD_CELL); then the host goes there and opens it. Both games at WORLD_CELL on entry and on return
unloaded_trial() {
	local st=$1 want=$2 U h0 h1 h2a h2b v0 v1 v2b v2a hc vc took=no put=no
	_uvoid() { step "$st" VOID "$1"; box_close host; box_close vm; go_cell host "$WORLD_CELL"; go_cell vm "$WORLD_CELL"; return 1; }
	say "---- $st: the friend loots a container in $UNLOADED_CELL while the host's game has that cell unloaded; expected: $want"
	go_cell host "$UNLOADED_CELL"
	PICK_BOTH=0 pick_box host '^not shared storage$' || { _uvoid "no container in $UNLOADED_CELL within $PICK_RADIUS u of the host (UNLOADED_CELL)"; return 1; }   # the friend's game has not loaded the cell
	U=$PICKED; say "  the box: $U '$PICKED_NAME'"
	dc host "console $U.additem $MK1 $STOCK" >/dev/null; sleep 1; clear_menus host >/dev/null
	say "  set-up: the host's copy stocked with $STOCK of $MK1 (console additem)"
	box_open host "$U" || { _uvoid "the host's E opened no container menu ($OPENED_BY)"; return 1; }
	h0=$(cnt host "$U" $MK1); h2a=$(cnt host "$U" $MK2); box_close host
	say "  the host opened it ($OPENED_BY): $MK1 $h0, $MK2 $h2a; the host leaves the cell"
	go_cell host "$WORLD_CELL"
	go_cell vm "$UNLOADED_CELL"
	hc=$(cell_of host); vc=$(cell_of vm)
	[ -n "$hc" ] && [ "$hc" != "$vc" ] || { _uvoid "the host's cell ($hc) is the friend's ($vc): the host's game has it loaded"; return 1; }
	dc vm "console $U.additem $MK1 $STOCK" >/dev/null; sleep 1; clear_menus vm >/dev/null
	say "  set-up: the friend's copy stocked with $STOCK of $MK1 (console additem); the host is in cell $hc, the friend in $vc"
	box_open vm "$U" || { _uvoid "the friend's E opened no container menu ($OPENED_BY)"; return 1; }
	v0=$(cnt vm "$U" $MK1)
	{ is_int "$v0" && [ "$v0" -ge "$STOCK" ]; } || { _uvoid "the stock is not in the friend's copy ($MK1 '$v0')"; return 1; }
	take_all vm "$U" "$v0"; v1=$(cnt vm "$U" $MK1); box_close vm
	{ is_int "$v1" && [ "$v1" -lt "$v0" ]; } || { _uvoid "the friend's R took nothing ($MK1 $v0 -> '$v1')"; return 1; }
	dc vm "console player.additem $MK2 $PUTN" >/dev/null
	box_open vm "$U" || { _uvoid "the friend's E opened no container menu the second time ($OPENED_BY)"; return 1; }
	v2b=$(cnt vm "$U" $MK2); dc vm "storage put $U $MK2 $PUTN" >/dev/null; sleep 1.5; v2a=$(cnt vm "$U" $MK2); box_close vm
	say "  the friend took all with a real R ($MK1 $v0 -> $v1) and put $PUTN of $MK2 (given by console; dev storage put): $v2b -> $v2a"
	{ is_int "$v2b" && is_int "$v2a" && [ "$v2a" -gt "$v2b" ]; } || { _uvoid "the friend's put did not happen ($MK2 '$v2b' -> '$v2a')"; return 1; }
	go_cell vm "$WORLD_CELL"; sleep "$SYNC"
	go_cell host "$UNLOADED_CELL"; sleep "$SYNC"
	box_open host "$U" || { _uvoid "the host's E opened no container menu after its return ($OPENED_BY)"; return 1; }
	h1=$(cnt host "$U" $MK1); h2b=$(cnt host "$U" $MK2); box_close host
	go_cell host "$WORLD_CELL"
	{ is_int "$h0" && is_int "$h1" && is_int "$h2a" && is_int "$h2b"; } || { step "$st" VOID "the host's copy was not read ($MK1 '$h0' '$h1', $MK2 '$h2a' '$h2b')"; return 1; }
	[ "$h1" -lt "$h0" ] && took=yes; [ "$h2b" -gt "$h2a" ] && put=yes
	judge "$st" "$want" $took $put "on the host's return to the cell: the friend's take is in its copy: $took ($MK1 $h0 -> $h1); the friend's put: $put ($MK2 $h2a -> $h2b)"
}
# rules_check <step> <true|false>: both games play by the host's rule (dev rules: the welcome's), not by the friend's own switch
rules_check() {
	local h v hi vi
	h=$(rule_of host); v=$(rule_of vm); hi=$(field "$(ask host rules)" inSession); vi=$(field "$(ask vm rules)" inSession)
	say "  rules: host perPlayerLoot=$h inSession=$hi | friend perPlayerLoot=$v inSession=$vi | the friend's own switch: ${VM_OWN:-?}; the friend's HUD: '$(rhud vm)'"
	if [ -z "$h$v" ]; then step "$1" FAIL "neither game's rules name perPlayerLoot (a build without the rule)"
	elif [ "$h" = "$2" ] && [ "$v" = "$2" ]; then step "$1" PASS "both games play by the host's perPlayerLoot=$2 (the friend's own switch: ${VM_OWN:-?})"
	else step "$1" FAIL "wanted perPlayerLoot=$2 in both: host '$h', friend '$v' (the friend's own switch: ${VM_OWN:-?})"; fi
}
# home_trial <step>: a world container made the host's player's (as a home's: in the host's save only) and looted
home_trial() {
	local st=$1 S; S=$(storage_rule)
	pick_box host '^not shared storage$' "$W" || { step "$st" VOID "no second container in $WORLD_CELL for a home's"; return 1; }
	HOME_BOX=$PICKED
	dc host "console $HOME_BOX.setownership" >/dev/null; sleep 2
	say "  set-up: $HOME_BOX '$PICKED_NAME' made the host's player's (console $HOME_BOX.setownership: a home's container, the host's save only); refOwner now $(field "$(ask host "storage keeper $HOME_BOX")" refOwner), in the friend's game $(field "$(ask vm "storage keeper $HOME_BOX")" refOwner)"
	if [ "$S" = true ]; then
		wait_for 75 _keeper_is host "$HOME_BOX" '^ours$' || { step "$st" VOID "shared storage on, but the host's scan never listed $HOME_BOX (keeper '$(keeper_of host "$HOME_BOX")')"; return 1; }
		say "  the host's scan listed it: keeper host '$(keeper_of host "$HOME_BOX")', friend '$(keeper_of vm "$HOME_BOX")'"
		trial "$st" shared vm "$HOME_BOX" "$HOME_BOX" "shared storage on: the host's game keeps it"
	else
		trial "$st" own vm "$HOME_BOX" "$HOME_BOX" "shared storage off: a home's container follows the rule"
	fi
}
# settle_steps <phase>: at SETTLE_CELL, a box of the host's settlement before and after the host's scan lists it (both games at
# WORLD_CELL on entry, at SETTLE_CELL after)
settle_steps() {
	local p=$1 S SB; S=$(storage_rule)
	both_cell "$SETTLE_CELL"
	if [ "$(owned_host)" = true ]; then say "  the host's settlement is the host's on arrival: its boxes may be listed already"; set_owned 0; fi
	if ! pick_box host '^not shared storage$'; then
		step "$p/settlement-before" VOID "no box near the host in $SETTLE_CELL that the session doesn't keep (all listed before: FRESH_SESSION=1, or another SETTLE_CELL/SETTLE_BENCH)"
		step "$p/settlement-after" VOID "no box (above)"; return 1
	fi
	SB=$PICKED; say "  the box: $SB '$PICKED_NAME' (the host's settlement nobody's: no game keeps it)"
	trial "$p/settlement-before" own vm "$SB" "$SB" "before the host's scan lists it"
	set_owned 1
	if [ "$S" = true ]; then
		if wait_for 75 _keeper_is host "$SB" '^ours$'; then
			say "  the host's scan listed it: keeper host '$(keeper_of host "$SB")', friend '$(keeper_of vm "$SB")'"
			trial "$p/settlement-after" shared vm "$SB" "$SB" "after the host's scan listed it (shared storage on)"
		else step "$p/settlement-after" VOID "the host's scan never listed $SB (keeper '$(keeper_of host "$SB")')"; fi
	else
		sleep 35; say "  shared storage off: nobody keeps it (keeper host '$(keeper_of host "$SB")')"
		trial "$p/settlement-after" own vm "$SB" "$SB" "the host's settlement again, shared storage off"
	fi
}
BUILT=""; WS_OPENED=""
# built_trial <step>: the host builds a toolbox at its settlement (both games at SETTLE_CELL), shared with any rule
built_trial() {
	local st=$1 out H C i
	_has_copy() { C=$(ws_copy_of vm "$H"); [ -n "$C" ]; }
	[ "$(owned_host)" = true ] || set_owned 1
	if [ -z "$WS_OPENED" ]; then
		dc host "workshop enter $SETTLE_BENCH" >/dev/null; sleep 5
		for i in 1 2 3 4 5 6; do
			menu_open host MessageBoxMenu && { rkey host $VK_ENTER 80; sleep 1.5; }
			dc host "workshop exit" >/dev/null; sleep 3
			[ "$(field "$(dc host workshop)" menu)" = true ] || break
		done
		WS_OPENED=1; say "  set-up: the host's workshop opened once and left (dev workshop enter / exit)"
	fi
	out=$(dc host "wsreport place $BUILT_BASE $SETTLE_BENCH"); H=$(grep -o "[0-9A-F]\{8\}" <<<"$out" | head -1)
	[ -n "$H" ] || { step "$st" VOID "the host's toolbox was not placed ($out)"; return 1; }
	sleep 2; dc host "wsfinish $H $SETTLE_BENCH" >/dev/null; sleep 3; BUILT="$BUILT $H"
	say "  set-up: the host built a toolbox $H at its settlement (console placement: wsreport place + wsfinish)"
	wait_for 20 _has_copy || { step "$st" VOID "the friend's game made no copy of the host's toolbox $H"; return 1; }
	trial "$st" shared host "$H" "$C" "a container the host built"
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
	for w in $BUILT; do say "end: the host's toolbox $w scrapped (wsscrap): $(dc host "wsscrap $w" | cut -c1-120)"; done
	[ -n "$SESSION_ASIDE" ] && say "end: the host's session file from before the run is in $REPRO_OUT/session-aside (backup.sh restore puts the backed-up one back)"
	return 0
}

# ---- the run ---------------------------------------------------------------------------------------------------------------------
need_session
say "perplayer-loot: phases '$PHASES'; out $REPRO_OUT"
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
H=$(rlog host); SF=$(grep -oE "its session is kept in [^ ]+\.session" <<<"$H" | head -1 | awk '{print $NF}')
LOADED=$(grep -m1 'server: loaded the saved session' <<<"$H"); UNREAD=$(grep -m1 "server: .*can't be read" <<<"$H"); NEWLO=$(grep -m1 'load order changed; starting a new session' <<<"$H")
if [ -n "$UNREAD" ]; then step old-session FAIL "the host's game could not read its session file: ${UNREAD:0:200}"
elif [ -z "$LOADED" ]; then step old-session VOID "no saved session was loaded at the host's hosting (${SF:-no session file named}${NEWLO:+; $NEWLO}): nothing to read"
elif [ -n "$OLD_SESSION_BACKUP" ] && [ ! -f "$STAGE/backup/$OLD_SESSION_BACKUP/host/$SF" ]; then step old-session VOID "$SF is not in backup $OLD_SESSION_BACKUP: not known to be a file main's build wrote"
else
	FROM=""; [ -n "$OLD_SESSION_BACKUP" ] && FROM=" ($SF is in backup $OLD_SESSION_BACKUP, saved before the PR's build was deployed)"
	step old-session PASS "${LOADED#*server: }$FROM${NEWLO:+; but: $NEWLO}"
fi
step version MANUAL "a 0.24.x game is refused (same major.minor joins only): the rig runs one build at a time. By hand: with the PR's build on the host, put a 0.24.x F4Multiplayer.dll (main's build, or the v0.24.0 zip's) in the VM's Data/F4SE/Plugins with its game stopped, start it, coc a cell and join the host's lobby (rig.sh join's link). Expected: the host's log says 'server: player N refused: a different mod version (they have F4Multiplayer 0.24.x; this server has 0.25.0)' and the VM never joins; the same the other way (a 0.24.x host, the PR's build joining). Then put the PR's build back on the VM (rig.sh deploy)"

W=""
need_world() {
	[ -n "$W" ] && return 0
	pick_box host '^not shared storage$' || verdict VOID "no container a player can loot within $PICK_RADIUS u of the host in $WORLD_CELL that no game keeps (WORLD_CELL, PICK_RADIUS)"
	W=$PICKED; say "the world box: $W '$PICKED_NAME' in $WORLD_CELL (a plugin's, nobody built it, nobody keeps it)"
}

for PH in $PHASES; do case $PH in
off)
	say "==== phase off: the host's rule off ===="
	switches off on
	[ "$(rule_of host)" = true ] && { rehost off || verdict VOID "phase off: the friend did not join again after the host hosted again"; }
	rules_check off/welcome false
	both_cell "$WORLD_CELL"; need_world
	trial off/world-host-takes shared host "$W" "$W"
	trial off/world-friend-takes shared vm "$W" "$W"
	unloaded_trial off/unloaded shared
	both_cell "$SETTLE_CELL"
	[ "$(owned_host)" = true ] || set_owned 1
	if pick_box host '.'; then
		SB=$PICKED; say "  the settlement box: $SB '$PICKED_NAME'"
		[ "$S0" = true ] && { wait_for 75 _keeper_is host "$SB" '^ours$' || say "  the host's scan has not listed $SB (keeper '$(keeper_of host "$SB")')"; }
		trial off/settlement shared vm "$SB" "$SB" "the host's settlement, shared storage $S0"
	else step off/settlement VOID "no box near the host in $SETTLE_CELL"; fi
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
	need_world
	trial on/world-host-takes own host "$W" "$W"
	trial on/world-friend-takes own vm "$W" "$W"
	home_trial on/home
	unloaded_trial on/unloaded own
	say "---- on/rejoin: the friend leaves (net leave) and joins again"
	dc vm 'net leave' >/dev/null; sleep 6
	say "  out of the session: the friend's rules inSession=$(field "$(ask vm rules)" inSession) perPlayerLoot=$(rule_of vm)"
	if vm_join; then
		sleep 5; rules_check on/rejoin true
		trial on/rejoin-loot own host "$W" "$W" "after the friend joined again"
	else step on/rejoin VOID "the friend did not join again"; step on/rejoin-loot VOID "the friend did not join again"; fi
	settle_steps on
	built_trial on/built
	;;
flip)
	S1=true; [ "$S0" = true ] && S1=false
	say "==== phase flip: the host's bSharedStorage $S1 (the ini edited; a copy kept), the host's game restarted ===="
	FLIP_INI=$REPRO_OUT/host-ini-before-flip.ini; cp -p "$HOST_INI" "$FLIP_INI"
	if grep -qE '^[[:space:]]*bSharedStorage[[:space:]]*=' "$HOST_INI"; then sed -i -E "/^[[:space:]]*bSharedStorage[[:space:]]*=/s/(true|false|1|0)/$S1/" "$HOST_INI"
	else printf '\r\nbSharedStorage = %s\r\n' "$S1" >> "$HOST_INI"; fi
	say "set-up: the host's ini: $(grep -E '^[[:space:]]*bSharedStorage' "$HOST_INI" | tr -d '\r')"
	both_cell "$WORLD_CELL"
	if ! host_restart "$WORLD_CELL"; then
		cp -p "$FLIP_INI" "$HOST_INI"; FLIP_INI=""
		for s in welcome home settlement-before settlement-after built; do step "flip/$s" VOID "the host's game did not come back hosting, or the friend did not join it"; done
		continue
	fi
	OWN0=""   # a fresh world: the settlement's owner from the run's start is not this world's
	if [ "$(storage_rule)" != "$S1" ]; then step flip/welcome VOID "the restarted host's shared storage is '$(storage_rule)', not $S1"
	else rules_check flip/welcome true; fi
	need_world; home_trial flip/home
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
	need_world
	trial other/world-friend-takes shared vm "$W" "$W" "a session hosted with the other rule"
	;;
*) say "unknown phase '$PH' (off, on, flip, other)";;
esac; done

for w in host vm; do rsince "$w" > "$REPRO_OUT/run-$w.log"; done
say "steps: ${RESULTS[*]}"
[ -n "$FAILS" ] && verdict YES "steps that failed:$FAILS${VOIDS:+; not set up:$VOIDS}${MANUALS:+; by hand:$MANUALS}"
[ "$PASSES" -gt 0 ] || verdict VOID "no step ran to a verdict${VOIDS:+ (not set up:$VOIDS)}"
[ -n "$VOIDS" ] && verdict VOID "no step failed, but these were not set up:$VOIDS (passed: $PASSES)"
verdict NO "all $PASSES steps passed${MANUALS:+; by hand:$MANUALS}"
