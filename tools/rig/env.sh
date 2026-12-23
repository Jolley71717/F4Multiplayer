#!/bin/bash
# env.sh: where things are on the rig. Sourced by every script in tools/rig; nothing in this repository names a
# person or a machine. What differs per rig lives in the rig's own folder ($STAGE):
#   rig.conf         shell assignments, read if present:  VM_SSH=<user>@<vm host name>  (required)
#                    and optionally HOST_F4SE, HOST_GAME, VM_F4SE (see below)
#   vm_ssh_key       the key for that ssh login
#   vm-dev.token     the VM game's dev-channel token (rig.sh deploy/join writes it; vm_reach below reads it again)
#   vm-reach.log     each time vm_reach made the VM's channel reachable again (a run records them as HEAL lines)
#   rig.sh           deploy / join / status for the two games (tools/rig does not replace it)
# Everything else is a default that follows $HOME.
RIG=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$RIG/../.." && pwd)
STAGE=${F4MP_STAGE:-$HOME/F4MP-VM/stage}
[ -f "$STAGE/rig.conf" ] && . "$STAGE/rig.conf"
: "${VM_SSH:?set VM_SSH=<user>@<host> in $STAGE/rig.conf}"
HOST_F4SE=${HOST_F4SE:-$HOME/Documents/My Games/Fallout4/F4SE}       # the host game's F4SE folder: logs, ini, sessions
HOST_GAME=${HOST_GAME:-F:/SteamLibrary/steamapps/common/Fallout 4}   # the host game's install folder
VM_F4SE=${VM_F4SE:-Documents/My Games/Fallout4/F4SE}                 # the same folder on the VM, relative to its user profile (scp form)
HOST_SAVES=${HOST_SAVES:-$(dirname "$HOST_F4SE")/Saves}              # the host game's Saves folder: the user's own saves (backup.sh only copies from it)
VM_SAVES=${VM_SAVES:-$(dirname "$VM_F4SE")/Saves}                    # the VM game's Saves folder (scp form, as VM_F4SE)
VM_KEY=${VM_KEY:-$STAGE/vm_ssh_key}
CHECKS=${F4MP_CHECKS:-$STAGE/checks}                                 # where runs write their logs and results
INPUT_PS1=$REPO/tools/input.ps1                                      # real mouse and keyboard on the host game's window

# One dev-channel command; the reply's last line. host() and vm() are the two games.
dc() { local w=$1; shift; bash "$RIG/dcfast.sh" "$w" "$@" 2>/dev/null | tail -1; }
host() { dc host "$@"; }
vm() { dc vm "$@"; }
vmssh() { ssh -n -i "$VM_KEY" -o LogLevel=ERROR -o ConnectTimeout=20 "$VM_SSH" "$@" 2>/dev/null | tr -d '\r'; }
# the VM's dev channel is reached through an ssh tunnel on 7792 (this PC) to the game's 7790 (the VM). The tunnel lives as
# long as its ssh, and nothing made it again: on 2026-11-09 (the 0.16.1-rc1 soak) the VM stalled for about 36 s in its graphics
# driver, the tunnel's ssh ended with it, and every VM call after was "Connection refused" on 7792 though the VM's game
# answered again on its own; the soak read the VM as DOWN and stopped. dcfast.sh now calls vm_reach (below) when the VM's
# channel gives no answer.
# tunnel_pid: the Windows pid that listens on 127.0.0.1:7792 (empty when nothing does)
tunnel_pid() { netstat -ano 2>/dev/null | tr -d '\r' | awk '$2 == "127.0.0.1:7792" && $4 == "LISTENING" {print $5; exit}'; }
# tunnel: made when nothing listens on 7792; 0 once something does. ExitOnForwardFailure: an ssh that can't take the port
# ends instead of staying as a session that forwards nothing; BatchMode: never a prompt.
tunnel() {
	local i; [ -n "$(tunnel_pid)" ] && return 0
	(ssh -n -i "$VM_KEY" -N -L 7792:127.0.0.1:7790 -o ServerAliveInterval=30 -o ExitOnForwardFailure=yes -o BatchMode=yes -o ConnectTimeout=20 "$VM_SSH" >/dev/null 2>&1 &)
	for i in $(seq 1 20); do sleep 0.5; [ -n "$(tunnel_pid)" ] && return 0; done; return 1
}
# tunnel_restart: the ssh that holds 7792 is ended (only an ssh.exe: anything else on the port is left alone, and fails) and
# a new tunnel made
tunnel_restart() {
	local p i; p=$(tunnel_pid)
	if [ -n "$p" ]; then
		tasklist //FI "PID eq $p" //NH 2>/dev/null | grep -qi '^ssh\.exe' || { echo "7792 is held by pid $p, which is not an ssh: left alone"; return 1; }
		taskkill //PID "$p" //F >/dev/null 2>&1
		for i in $(seq 1 20); do [ -z "$(tunnel_pid)" ] && break; sleep 0.25; done
	fi
	tunnel
}
# vm_token_fetch: the VM game's dev-channel token read again into $STAGE/vm-dev.token (the game writes a new one each start).
# Prints unchanged, changed or unread (1: no token read, the file is left as it was).
vm_token_fetch() {
	local t; t=$(vmssh 'Get-Content "$env:USERPROFILE\Documents\My Games\Fallout4\F4SE\F4Multiplayer_dev.token" -Raw' | tr -d '[:space:]')
	[[ $t =~ ^[0-9a-f]{64}$ ]] || { echo unread; return 1; }
	[ "$t" = "$(tr -d '[:space:]' < "$STAGE/vm-dev.token" 2>/dev/null)" ] && { echo unchanged; return 0; }
	printf '%s' "$t" > "$STAGE/vm-dev.token"; echo changed
}
# vm_reach: the VM's dev channel gave no answer (dcfast.sh tried three times): when the VM's Fallout4 runs, its token is read
# again and the tunnel made again, and the channel asked once more. Prints one line saying what it found and did; 0 = the
# VM's game answers now. A heal that worked is appended to $STAGE/vm-reach.log ("<epoch> TAB <time> TAB <what>"), which a run
# in progress records as a HEAL (assert.sh). Never a heal while the game is not running (a restart, a crash: not the tunnel's)
# or ssh to the VM does not answer (the VM itself is down or stalled: the caller's own wait goes on).
vm_reach() {
	local why s tok r a i
	if [ -n "$(tunnel_pid)" ]; then why="the tunnel on 7792 was up but the VM's game gave no answer through it (no reply, or its token refused)"
	else why="nothing listened on 7792 (the tunnel's ssh had ended)"; fi
	s=$(vmssh '"up " + ((Get-Process Fallout4 -ErrorAction SilentlyContinue | Select-Object -First 1).Id)' | tr -d '\r' | tail -1)
	case "$s" in
	"up "[0-9]*) ;;
	up*) echo "$why; the VM's Fallout4 is not running: not healed"; return 1 ;;
	*) echo "$why; ssh to the VM gives no answer either: not healed"; return 1 ;;
	esac
	tok=$(vm_token_fetch)
	r=$(tunnel_restart) || { echo "$why; the VM's Fallout4 runs (pid ${s#up }); the tunnel could not be made again: $r"; return 1; }
	for i in 1 2 3 4 5; do a=$(F4MP_NO_REACH=1 bash "$RIG/dcfast.sh" vm status 2>/dev/null | tail -1); [ -n "$a" ] && break; sleep 2; done
	if [ -z "$a" ]; then echo "$why; the VM's Fallout4 runs (pid ${s#up }), token $tok, tunnel made again: still no answer"; return 1; fi
	r="$why; the VM's Fallout4 runs (pid ${s#up }): token $tok, tunnel made again; it answers: $(cut -c1-60 <<<"$a")"
	printf '%s\t%s\t%s\n' "$(date +%s)" "$(date +%T)" "$r" >> "$STAGE/vm-reach.log"
	echo "$r"; return 0
}
# vm_reach_once: vm_reach for dcfast.sh, one at a time and not more often than every 30 s (a game that is down for good isn't
# asked over ssh on every call). 0 = the caller should try again: a heal worked, or another call's heal finished meanwhile.
vm_reach_once() {
	local lk=$STAGE/vm-reach.lock st=$STAGE/vm-reach.stamp i
	[ "$F4MP_NO_REACH" = 1 ] && return 1
	# a lock left by a call that was killed mid-heal goes after 2 minutes
	[ -d "$lk" ] && [ $(( $(date +%s) - $(stat -c %Y "$lk" 2>/dev/null || echo 0) )) -gt 120 ] && rmdir "$lk" 2>/dev/null
	if ! mkdir "$lk" 2>/dev/null; then
		for i in $(seq 1 120); do [ -d "$lk" ] || return 0; sleep 0.5; done; return 1
	fi
	if [ -f "$st" ] && [ $(( $(date +%s) - $(stat -c %Y "$st" 2>/dev/null || echo 0) )) -lt 30 ]; then rmdir "$lk"; return 1; fi
	touch "$st"; vm_reach >&2; i=$?; rmdir "$lk"; return $i
}
# place <who> <x> <y> <z> <angle>: console placement (allowed by the rig rules when said; never used to stand in for movement)
# A far jump goes one axis at a time, each given its load: a second jump sent while the first one's cells still loaded crashed the
# game on its own grass thread (AddCellGrass, +33AC17, 2026-12-23). So the next jump goes out only after a position was read again.
# The game can also put the old position back as it loads (both gates of 2026-12-23: 8 s after the x, before any y): an axis is sent
# once more, and then the player goes by the console's cow. Each far try is written to $A_OUT/place.txt. Returns 1, with the height and
# the angle left alone, when the player isn't near the place at the end.
place() {
	local w=$1 x=$2 y=$3
	_place_read "$w" || { _place_note "$w" "no position read, nothing sent"; return 1; }
	if ! _place_near "$x" "$y"; then
		_place_axis "$w" x "$x" && _place_axis "$w" y "$y"
		[ $? = 2 ] && return 1
		_place_near "$x" "$y" || _place_cow "$w" "$x" "$y" || return 1
	fi
	dc "$w" "console player.setpos x $x" >/dev/null; dc "$w" "console player.setpos y $y" >/dev/null
	dc "$w" "console player.setpos z $4" >/dev/null; dc "$w" "console player.setangle z $5" >/dev/null; dc "$w" "console player.setangle x 0" >/dev/null
}
# _place_axis <who> <axis> <to>: that axis set, and after a jump of two cells or more its load waited for. 1: put back twice; 2: the game
# gave no position after the jump, so nothing more may be sent
_place_axis() {
	local w=$1 a=$2 to=$3 from try
	from=$(_place_at "$a")
	for try in 1 2; do
		dc "$w" "console player.setpos $a $to" >/dev/null
		_place_far "$from" "$to" || return 0
		sleep 10; _place_read "$w" || { _place_note "$w" "$a: from $from to $to, try $try: no position read, given up"; return 2; }
		_place_note "$w" "$a: from $from to $to, try $try: at $(_place_at "$a")"
		_place_far "$(_place_at "$a")" "$to" || return 0
	done
	return 1
}
# _place_cow <who> <x> <y>: in the Commonwealth, the console's cow (the game's own move to a cell, as coc) and its load. True once the player is near
_place_cow() {
	local w=$1 c; dc "$w" status | grep -q "worldspace=0000003C" || { _place_note "$w" "put back, and not in the Commonwealth: no cow"; return 1; }
	c=$(awk -v x="$2" -v y="$3" 'function f(v) { v /= 4096; return v < 0 && v != int(v) ? int(v) - 1 : int(v) } BEGIN { print f(x), f(y) }')
	dc "$w" "console cow Commonwealth $c" >/dev/null; sleep 12
	_place_read "$w" || { _place_note "$w" "cow Commonwealth $c: no position read, given up"; return 1; }
	_place_note "$w" "cow Commonwealth $c: at $(_place_at x) $(_place_at y)"
	_place_near "$2" "$3"
}
# _place_read <who>: that game's position into PLACE_POS, asked for up to about two minutes while it loads; false when it gives none
_place_read() {
	local i; for i in 1 2 3; do
		wait_ingame "$1" 20 && PLACE_POS=$(dc "$1" pos) && [ -n "$(_place_at x)" ] && [ -n "$(_place_at y)" ] && return 0; sleep 1
	done; PLACE_POS=""; return 1
}
_place_note() { [ -d "${A_OUT:-}" ] && echo "$(date +%T) $1 $2" >> "$A_OUT/place.txt"; return 0; }
_place_at() { grep -oE "(^| )$1=[-0-9.]+" <<<"$PLACE_POS" | head -1 | sed 's/.*=//'; }
_place_near() { ! _place_far "$(_place_at x)" "$1" && ! _place_far "$(_place_at y)" "$2"; }
_place_far() { awk -v a="$1" -v b="$2" 'BEGIN { d = a - b; if (d < 0) d = -d; exit !(a == "" || d >= 8192) }'; }
# alive: both games answer `status`; a loading screen can outlast one call. Prints "host=ingame=true vm=ingame=true".
alive() { local t h v; for t in 1 2 3 4; do h=$(host status | grep -o 'ingame=[a-z]*'); v=$(vm status | grep -o 'ingame=[a-z]*'); [ -n "$h" ] && [ -n "$v" ] && break; sleep 5; done; echo "host=${h:-DOWN} vm=${v:-DOWN}"; }
# wait_ingame <who> [tries]: until that game says ingame=true (2 s apart)
wait_ingame() { local i; for i in $(seq 1 "${2:-60}"); do dc "$1" status | grep -q 'ingame=true' && return 0; sleep 2; done; return 1; }
# enter_both <cell>: both games load the cell (console coc) and wait for it
enter_both() { bash "$RIG/dcfast.sh" both "console coc $1" >/dev/null 2>&1; sleep "${2:-14}"; wait_ingame host 30; wait_ingame vm 30; }

# The game's own autosaves, off for a run. A rig run lost a VM save twice in a week: a fast-travel autosave, then the timed one
# (the game makes it when the Pip-Boy opens once fAutosaveEveryXMins has passed) took the Autosave slot of an older save, and no
# copy existed (backup.sh now copies the Autosave and Quicksave slots). AUTOSAVE_OFF: what rig_autosave_off sets, "setting=value".
# Each is also sent by its bare name (no ":Section"): the plugin found that the game's Prefs collection keys bSaveOnTravel with no
# section at all (src/game/AutoSaveRules.h), and a console setini of "bSaveOnTravel:MAIN" did not stop the fast-travel autosave on
# the VM. Whichever name the console finds is set; the other is a no-op ("not found" in the console).
# bDisableAutoSave is the game's own switch over them all: both places that make an autosave (+BFB1F0, +BFED40 in 1.11.240) ask it first.
AUTOSAVE_OFF="fAutosaveEveryXMins:SaveGame=99999 bSaveOnTravel:MAIN=0 bSaveOnWait:MAIN=0 bSaveOnRest:MAIN=0 bSaveOnPause:MAIN=0 bDisableAutoSave:SaveGame=1"
# rig_autosave_off <host|vm|both|up>: AUTOSAVE_OFF by console setini (dev `console`) in that game, or both (up: each game that
# answers `status`; one that doesn't is said and left). In the game's memory only: setini writes no ini file, and a setting lasts
# as long as the game's process, so a game started again needs it again (the start helpers call it: guard.sh rig_start, steps.sh
# _autosave_off_after, repro/lib.sh repro_autosave_off). Call it right after a game is up, before any menu opens. Says what it set
# in each game; a setting the dev channel refused (any answer but "ok", or none) is a "RIG: autosaves" line, and returns 1.
# Nothing reads an ini setting back over the dev channel: the plugin logs what it reads for bSaveOnTravel at each teleport ("Save:
# the game's travel autosave setting is off, from ..."), and backup.sh check is the proof that no save changed.
rig_autosave_off() {
	local ws w kv k v n r set bad=0
	case "${1:-both}" in both|up) ws="host vm" ;; host|vm) ws=$1 ;; *) echo "rig_autosave_off: host, vm, both or up, not '$1'"; return 2 ;; esac
	for w in $ws; do
		if [ "$1" = up ] && [ -z "$(dc "$w" status)" ]; then echo "autosaves: the $w game gives no answer (not running?): nothing set in it"; continue; fi
		set=""
		for kv in $AUTOSAVE_OFF; do
			k=${kv%=*}; v=${kv#*=}
			for n in "$k" "${k%%:*}"; do
				r=$(dc "$w" "console setini \"$n\" $v")
				if [ "$r" = ok ]; then set="$set $n=$v"; else echo "RIG: autosaves: the $w game's dev channel refused 'console setini \"$n\" $v' (its answer: '${r:-none}')"; bad=1; fi
			done
		done
		[ -n "$set" ] && echo "autosaves off in the $w game's memory (console setini, no ini file written):$set"
	done
	return $bad
}
VM_GAME=${VM_GAME:-C:/Program Files (x86)/Steam/steamapps/common/Fallout 4}   # the VM game's install folder (scp form)
