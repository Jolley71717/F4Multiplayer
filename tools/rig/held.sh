#!/bin/bash
# held.sh: what a plan's run holds on this PC beyond the game's files, and how it is let go of: the bots it started (runplan.sh's
# `bot` lines) and the host's F4Multiplayer.ini it changed (its `hostini` lines). runplan.sh sources it. All of it is in one
# folder, the run's `held`:
#   open            there while the run holds something
#   ini.before      the ini as it was, byte for byte; ini.path says where it goes
#   bot-<name>.pid  a bot this run started: its process id and when that process started
#
# held.sh keeper <pid> <windows pid> <folder>: watches the run from a process of its own. A run that ends, fails, or is stopped by
# Ctrl-C or a plain kill lets go of everything itself. One killed outright (kill -9, the task manager, its window closed) can't:
# the keeper then stops its bots and puts the ini back. It touches nothing else: the game, the build and the rig's lock stay as
# the killed run left them, as before there was a keeper.
#
# A bot is stopped by its process id, and only while that id is still the process this run started (its start time says so).
# Never by its name: another F4MPBot on this PC is somebody else's.

_ps() { powershell -NoProfile -NonInteractive -Command "$1" 2>/dev/null </dev/null | tr -d '\r'; }
# _ps_start <command>: one that starts a process which outlives it. No pipe on it: what it starts would hold the pipe open, and this
# shell would wait for as long as that runs
_ps_start() { powershell -NoProfile -NonInteractive -Command "$1" > /dev/null 2>&1 < /dev/null; }
_psq() { printf "'%s'" "${1//\'/\'\'}"; }   # a PowerShell '...' string
# proc_started <windows pid>: when that process started, in ticks; empty when there is none
proc_started() { [[ $1 =~ ^[0-9]+$ ]] && _ps "\$p = Get-Process -Id $1 -ErrorAction SilentlyContinue; if (\$p) { \$p.StartTime.Ticks }"; }

held_open() { mkdir -p "$1" && : > "$1/open"; }   # held_open <folder>
# held_ini <folder> <ini>: keeps it as it is now, before the first change
held_ini() { cp -p "$2" "$1/ini.before" && printf '%s' "$2" > "$1/ini.path" && cmp -s "$2" "$1/ini.before"; }
# held_ini_back <folder>: the ini as it was; 0 when it is
held_ini_back() {
	local f; [ -f "$1/ini.path" ] || return 0
	f=$(cat "$1/ini.path")
	cmp -s "$1/ini.before" "$f" || cp -p "$1/ini.before" "$f"
	cmp -s "$1/ini.before" "$f"
}
# ini_set <ini> <key> <value>: that key's one line; 1 when the file has none, or more than one
ini_set() {
	[ "$(grep -ciE "^[[:blank:]]*$2[[:blank:]]*=" "$1")" = 1 ] || return 1
	sed -i -E "s/^([[:blank:]]*$2[[:blank:]]*=[[:blank:]]*)[^[:space:]]*/\1$3/I" "$1"
}
# bot_spawn <folder> <name> <exe> <log> <args...>: starts it with no window. The process that starts it writes the pid file, so a
# run killed that moment leaves no bot nobody knows of.
bot_spawn() {
	local d=$1 n=$2 exe=$3 log=$4 i; shift 4
	rm -f "$d/bot-$n.pid"
	_ps_start "\$p = Start-Process -FilePath $(_psq "$(cygpath -w "$exe")") -ArgumentList $(_psq "$*") -WindowStyle Hidden -RedirectStandardOutput $(_psq "$(cygpath -w "$log")") -RedirectStandardError $(_psq "$(cygpath -w "$log.err")") -PassThru; '{0} {1}' -f \$p.Id, \$p.StartTime.Ticks | Out-File -Encoding ascii $(_psq "$(cygpath -w "$d")\\bot-$n.pid")"
	[ -s "$d/bot-$n.pid" ]
}
# bot_alive <folder> <name>: the process this run started as that bot still runs
bot_alive() {
	local pid t; [ -s "$1/bot-$2.pid" ] || return 1
	read -r pid t < <(tr -d '\r' < "$1/bot-$2.pid")
	[ -n "$t" ] && [ "$(proc_started "$pid")" = "$t" ]
}
# bot_kill <folder> <name>: stopped, if it still runs; 0 when it is gone
bot_kill() {
	local pid t i; [ -s "$1/bot-$2.pid" ] || return 0
	if bot_alive "$1" "$2"; then
		read -r pid t < <(tr -d '\r' < "$1/bot-$2.pid")
		taskkill //F //T //PID "$pid" > /dev/null 2>&1
		for i in 1 2 3 4 5; do bot_alive "$1" "$2" || break; sleep 1; done
		bot_alive "$1" "$2" && return 1
	fi
	rm -f "$1/bot-$2.pid"
}
held_bots_stop() {  # held_bots_stop <folder>: every bot this run started; 0 when none is left
	local f n rc=0
	for f in "$1"/bot-*.pid; do [ -e "$f" ] || continue; n=$(basename "$f" .pid); bot_kill "$1" "${n#bot-}" || rc=1; done
	return $rc
}
# held_close <folder>: everything let go of; `open` goes only when it all is, so what failed here the keeper tries again
held_close() {
	local rc=0
	held_bots_stop "$1" || rc=1
	held_ini_back "$1" || rc=1
	[ $rc = 0 ] && rm -f "$1/open"
	return $rc
}
# keeper_start <folder>: the keeper of this shell's run, in a process and a console of its own; 0 once it watches
keeper_start() {
	local me i; me="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/held.sh"
	_ps_start "Start-Process -FilePath $(_psq "$(cygpath -w "$BASH")") -ArgumentList $(_psq "\"$me\" keeper $$ $(cat /proc/$$/winpid) \"$1\"") -WindowStyle Hidden"
	for i in $(seq 1 20); do [ -f "$1/keeper.txt" ] && return 0; sleep 0.5; done
	return 1
}

# ---- a plan's `bot` lines (runplan.sh: they use its dc, field, rig_fault, HOST_INI, A_OUT, HELD_DIR and BOT_EXE) --------------------------------
# bot_named <dir> <exe>: the build's BUILD.txt has a line with the bot's name and this file's sha256
bot_named() {
	local t; t=$(find "$1" -name BUILD.txt | head -1); [ -n "$t" ] || return 1
	tr -d '\r' < "$t" | grep -i 'F4MPBot' | grep -qi "$(sha_host "$2")"
}
declare -A BOT_LOG BOT_RUNS
BOT_ON=" "
# _bot_labels, _bot_press: the host's menu by its buttons' labels, as steps.sh's _mp_ ones
_bot_labels() { dc host mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
_bot_press() {  # _bot_press <label regex>: the button with that label, waited for up to 8 s; 1 when it never comes
	local try i l IFS
	for try in 1 2 3 4 5 6 7 8; do
		i=0; IFS='|'
		for l in $(_bot_labels); do [[ $l =~ $1 ]] && { dc host "mpmenu press $i" > /dev/null; sleep 1.2; return 0; }; i=$((i + 1)); done
		unset IFS; sleep 1
	done
	return 1
}
# bot_let_in <name>: the host's player lets the one of that name in, by the menu's own buttons (Host controls, Waiting to join).
# Only the row with exactly that name is pressed: anyone else who waits goes on waiting
bot_let_in() {
	dc host "mpmenu close" > /dev/null; sleep 1; dc host focus > /dev/null; dc host "mpmenu panel" > /dev/null; sleep 1.5
	_bot_press 'Host controls' && _bot_press '^Waiting to join: [0-9]+$' && _bot_press "^$1\$" && _bot_press "^Let $1 in\$"
	local rc=$?; dc host "mpmenu close" > /dev/null; return $rc
}
_bot_in() { grep -q '^welcomed as player ' "${BOT_LOG[$1]}" 2>/dev/null; }
# bot_args <name>: BOT_ARGS, what every bot gets: this PC's own game on its loopback address, that game's content hash as its net
# status says it, and the host player's place. BOT_WHY and 1 when the game doesn't say. The same name is the same player when it
# comes back (its identity is made from the name), and none runs for more than eight hours whatever happens
bot_args() {
	local ns st pos hash port in cell ws
	ns=$(dc host 'net status'); hash=$(field "$ns" hash)
	[ "$(field "$ns" status)" = joined ] && [ "$(field "$ns" hosting)" = true ] || { BOT_WHY="the host's game hosts no session (${ns:0:80})"; return 1; }
	[[ $hash =~ ^[0-9A-Fa-f]{8}$ ]] || { BOT_WHY="the host's net status gives no content hash"; return 1; }
	[ "$(field "$(dc host hostctl)" password)" != true ] || { BOT_WHY="the host's session has a password, which a run never handles"; return 1; }
	port=$(tr -d '\r' < "$HOST_INI" | sed -nE 's/^[[:blank:]]*iPort[[:blank:]]*=[[:blank:]]*([0-9]+).*/\1/Ip' | head -1)
	st=$(dc host status); pos=$(dc host pos); in=$(field "$st" interior)
	if [ "$in" = true ]; then cell=$(field "$st" cell); ws=0; else cell=0; ws=$(field "$st" worldspace); fi
	BOT_ARGS=(--server "127.0.0.1:${port:-7779}" --name "$1" --content-hash "$hash" --identity "$(printf 'rigbot-%s' "$1" | sha256sum | cut -c1-16)" --seconds 28800
		--cell "${cell:-0}" --worldspace "${ws:-0}" --x "$(field "$pos" x)" --y "$(field "$pos" y)" --z "$(field "$pos" z)" --radius 60)
}
# bot_start <name> <flags...>: 0 once it is in the session; else BOT_WHY. One of that name that runs is stopped first
bot_start() {
	local n=$1 i a; shift
	bot_args "$n" || return 1
	bot_kill "$HELD_DIR" "$n" || { BOT_WHY="the $n started before could not be stopped"; return 1; }
	# a flag of the plan's in place of ours
	for ((i = 0; i < ${#BOT_ARGS[@]}; i += 2)); do for a in "$@"; do [ "$a" = "${BOT_ARGS[i]}" ] && { BOT_ARGS[i]=""; BOT_ARGS[i+1]=""; break; }; done; done
	BOT_RUNS[$n]=$((${BOT_RUNS[$n]:-0} + 1)); BOT_LOG[$n]="$A_OUT/bot-$n-${BOT_RUNS[$n]}.log"
	# shellcheck disable=SC2086
	a=$(echo ${BOT_ARGS[*]} "$@")
	bot_spawn "$HELD_DIR" "$n" "$BOT_EXE" "${BOT_LOG[$n]}" $a || { BOT_WHY="F4MPBot.exe did not start"; return 1; }
	BOT_ON="${BOT_ON/ $n / }$n "
	echo "  bot $n: $a"
	for i in $(seq 1 45); do
		_bot_in "$n" && return 0
		if grep -q '^rejected: ' "${BOT_LOG[$n]}"; then BOT_WHY="the session turned it away: $(grep -m1 '^rejected: ' "${BOT_LOG[$n]}" | cut -c1-120)"; return 1; fi
		# not in after a few seconds: it waits for the host's word (once a session for each name)
		case $i in 4 | 16 | 28) bot_let_in "$n" || echo "  bot $n: the host's menu shows nobody of that name waiting" ;; esac
		sleep 1
	done
	if bot_alive "$HELD_DIR" "$n"; then BOT_WHY="not in the session after 45 tries"; else BOT_WHY="it ended by itself: $(tail -1 "${BOT_LOG[$n]}" | cut -c1-120)"; fi
	return 1
}
bots_check() {  # each bot that should be in the session still runs: a plan for three players never passes with two
	local n; for n in $BOT_ON; do bot_alive "$HELD_DIR" "$n" || { rig_fault setup "bot $n is still in the session" "it ended by itself: $(tail -1 "${BOT_LOG[$n]}" | cut -c1-120)"; BOT_ON="${BOT_ON/ $n / }"; }; done
}

if [ "${BASH_SOURCE[0]}" = "$0" ] && [ "$1" = keeper ]; then
	[ $# = 4 ] && [ -d "$4" ] || { echo "held.sh keeper wants <pid> <windows pid> <folder>" >&2; exit 2; }
	trap '' HUP INT
	echo "$(date +%T) watching the run $2 ($3)" > "$4/keeper.txt"
	while [ -f "$4/open" ]; do
		if [ "$(cat "/proc/$2/winpid" 2>/dev/null)" != "$3" ]; then
			sleep 3   # a bot being started that moment has its pid file by then
			[ -f "$4/open" ] || break
			if held_close "$4"; then echo "$(date +%T) the run ended without letting go: its bots are stopped and the ini is as it was" >> "$4/keeper.txt"; exit 0; fi
			echo "$(date +%T) the run ended without letting go, and not all could be put back: trying again" >> "$4/keeper.txt"
			tries=$((tries + 1)); [ "$tries" -lt 20 ] || exit 1
		fi
		sleep 2
	done
	echo "$(date +%T) the run let go of everything itself" >> "$4/keeper.txt"
fi
