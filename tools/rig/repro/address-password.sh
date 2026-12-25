#!/bin/bash
# address-password.sh [vmhosts]: a join by address with a password, between the rig's two games. The host PC's game serves and the VM's joins;
# with `vmhosts` the VM's serves and the host PC's joins (the VM has a firewall rule of its own for that). Every step of the friend is the in-game menu's (mpmenu).
#   wrong    a wrong password: the player is told, and isn't in
#   right    the right one: in (let in from the host's controls when they ask), and both see each other
#   none     the friend's game still has a password for that address, but the host took theirs off: the player is told, and isn't in
# The password is made up here for the run. Neither it nor an address is printed, and no plugin log may hold either.
# Set-up by dev channel, said here: `net direct on|off` (the host's Join by address) and `net leave`. At the end the password and Join
# by address are off again, and the VM is back in the session through Steam. The inis are the run's backup's to put back.
# REPRO: YES when a check fails, NO when all held, VOID when the VM gets no answer at that address (a firewall, most likely: allow the
# UDP port by hand; this script changes no firewall).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. "$RIG/rigops.sh"
REPRO_YES_EXIT=1
run_cap 780
need_session
BAD=""; bad() { say "FAIL $*"; BAD="$BAD $1;"; }
made() { head -c 64 /dev/urandom | sha256sum | cut -c1-10; }
PW=r$(made); WRONG=w$(made)
H=host; F=vm; [ "${1:-}" = vmhosts ] && { H=vm; F=host; }   # who serves, who joins by address

# ---- the menu, by its labels (as steps.sh's)
labels() { dc "$1" mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
has() { local l; local IFS='|'; for l in $(labels "$1"); do [[ $l =~ $2 ]] && return 0; done; return 1; }
press() {
	local i=0 l; local IFS='|'
	for l in $(labels "$1"); do
		if [[ $l =~ $2 ]]; then dc "$1" "mpmenu press $i" >/dev/null; sleep 1.2; return 0; fi
		i=$((i + 1))
	done
	return 1
}
go() { local who=$1 re; shift; for re in "$@"; do wait_for 8 has "$who" "$re" && press "$who" "$re" || { say "no button '$re' on that page of $who's menu"; return 1; }; done; }
fresh() { dc "$1" "mpmenu close" >/dev/null; sleep 1; dc "$1" focus >/dev/null; dc "$1" "mpmenu panel" >/dev/null; sleep 1.5; }
shut() { dc "$1" "mpmenu close" >/dev/null; }
typed() { dc "$1" "mpmenu type $2" >/dev/null; sleep 0.8; }

status() { field "$(dc $F 'net status')" status; }
joined() { [ "$(status)" = joined ]; }
out() { ! joined; }
_vm_out() { [ "$(field "$(dc vm 'net status')" status)" != joined ]; }
refused() { [[ $(dc $F 'net status') == *"reject='Wrong password'"* ]]; }
logged() { rsince "$1" "$2" | grep -qE "$3"; }
sees() { dc "$1" 'net status' | grep -qE 'puppet=FF[0-9A-F]+'; }
stays_out() { local i; for i in 1 2 3 4 5 6 7 8; do joined && return 1; sleep 1; done; }
host_password() {   # host_password [<password>]: set, or taken off, on the host's own password page
	fresh $H; go $H '^Settings$' '^Password$' || return 1
	if [ -n "$1" ]; then go $H '^(Set a|Change) password$' || return 1; typed $H "$1"; go $H '^Save password$' || return 1
	elif has $H '^Remove password$'; then go $H '^Remove password$' '^Remove password$' || return 1; fi
	sleep 2; shut $H
}
join_address() { fresh $F; go $F '^Join a friend$' '^Join by address$' '^Type an address$' || return 1; typed $F "$ADDR"; go $F '^Join$' || return 1; shut $F; }
type_password() { fresh $F; go $F '^Type the host' || return 1; typed $F "$1"; go $F '^Save password$' || return 1; shut $F; }

back() {
	shut $F; dc $F "net leave" >/dev/null; sleep 2
	host_password || say "the host's password could not be taken off by its menu"
	dc $H "net direct off" >/dev/null; shut $H; sleep 3
	if [ $H = vm ]; then
		fresh vm; go vm '^Stop hosting$' || dc vm "net stophost" >/dev/null; shut vm; sleep 3
		say "back: this PC hosts again: $(dc host 'net host')"; sleep 8
	fi
	ops_vm_join
}
on_end back

# ---- set-up: the hosting machine's address as the other one reaches it, its port, a password, Join by address on
rmark $H all; rmark $F all
if [ $H = host ]; then IP=$(vmssh '($env:SSH_CLIENT -split " ")[0]' | tr -d '[:space:]'); IP=${IP#::ffff:}; INI=$(cat "$HOST_INI")
else IP=$(ping -n 1 -4 "${VM_SSH#*@}" | tr -d '\r' | grep -oE '[0-9]{1,3}(\.[0-9]{1,3}){3}' | head -1); INI=$(vmssh "Get-Content -LiteralPath '$VM_GAME/Data/F4SE/Plugins/F4Multiplayer.ini' | Where-Object { \$_ -match '^\s*iPort' }"); fi
[[ $IP =~ ^[0-9]{1,3}(\.[0-9]{1,3}){3}$ ]] || verdict VOID "the hosting machine has no IPv4 address the other one reaches"
PORT=$(tr -d '\r' <<<"$INI" | sed -nE 's/^[[:blank:]]*iPort[[:blank:]]*=[[:blank:]]*([0-9]+).*/\1/Ip' | head -1); INI=""
ADDR="$IP:${PORT:-7779}"
dc vm "net leave" >/dev/null
wait_for 15 _vm_out || verdict VOID "the VM did not leave the Steam session"
if [ $H = vm ]; then   # the menu's own Stop hosting, which also turns bHost off: the game would host again by itself otherwise
	fresh host; go host '^Stop hosting$' || verdict VOID "this PC's menu did not stop hosting"; shut host; sleep 3
	r=$(dc vm "net host"); [ "$r" = hosting ] || verdict VOID "the VM does not host: ${r:0:120}"; sleep 8
	say "set-up: the VM hosts, this PC will join by address"
fi
host_password "$PW" || verdict VOID "the hosting menu did not take a password"
logged $H all 'server: the password was changed by' || verdict VOID "the host's server has no new password"
r=$(dc $H "net direct on"); [ "$r" = "direct=on" ] || verdict VOID "Join by address did not open: ${r:0:120}"

# ---- no password typed yet: refused, and the menu asks for it
join_address || verdict VOID "the friend's menu did not reach the address box"
wait_for 40 refused || verdict VOID "no answer at the host's address (is its UDP port allowed in the host's firewall?): the friend is '$(status)'"
say "PASS asked: with nothing typed the host's password is asked for"

# ---- wrong
rmark $H wrong; rmark $F wrong
type_password "$WRONG" || verdict VOID "the friend's menu did not offer to type the host's password"
wait_for 30 logged $H wrong 'server: wrong password from' || bad "wrong: the host's server did not turn the wrong password away"
wait_for 10 logged $F wrong 'Session: Multiplayer: Wrong password' || bad "wrong: the player was not told"
say "wrong: the HUD says '$(rhud $F)'"
stays_out || bad "wrong: the friend is in"
[ -n "$BAD" ] || say "PASS wrong: refused, told, not in"

# ---- right
B=$BAD; rmark $H right; rmark $F right
type_password "$PW" || verdict VOID "the friend's menu did not offer to type the password again"
_asked_or_in() { joined || logged $H right 'server: a joiner by address waits for the host to let them in'; }
wait_for 40 _asked_or_in || bad "right: neither in nor waiting for the host's word"
if ! joined && logged $H right 'waits for the host to let them in'; then
	fresh $H; go $H 'Host controls' '^Waiting to join: 1$'; sleep 0.5
	dc $H "mpmenu press 1" >/dev/null; sleep 1.2   # button 0 is Back, 1 the one waiting
	go $H '^Let .* in$' || bad "right: the hosting menu has no button to let them in"
	shut $H
else say "right: in without asking (a player who was in this run already is let back in)"; fi
if wait_for 40 joined; then
	wait_for 40 sees $H && wait_for 40 sees $F || bad "right: in, but the two don't see each other"
else bad "right: the friend isn't in: '$(status)'"; fi
[ "$BAD" != "$B" ] || say "PASS right: in, and both see each other"

# ---- none: the friend's game keeps what was typed for that address, the host has no password any more
if joined; then
	B=$BAD
	dc $F "net leave" >/dev/null; wait_for 15 out; sleep 3
	rmark $H none; rmark $F none
	host_password || verdict VOID "the hosting menu did not take the password off"
	logged $H none 'server: the password was removed by' || verdict VOID "the host's server still has its password"
	join_address || verdict VOID "the friend's menu did not reach the address box again"
	wait_for 40 logged $F none "Session: Multiplayer: the server didn't prove it has the host's password" || bad "none: the player was not told"
	say "none: the HUD says '$(rhud $F)'"
	stays_out || bad "none: the friend is in"
	logged $F none 'left, not reconnecting' || bad "none: the friend's game did not leave"
	[ "$BAD" != "$B" ] || say "PASS none: told, not in, not tried again"
fi

# ---- the logs
for w in host vm; do
	L=$(rsince $w all)
	if grep -qF -e "$PW" -e "$WRONG" <<<"$L"; then bad "logs: $w's holds a password"; fi
	if [ $w = "$F" ] && grep -qF "$IP" <<<"$L"; then bad "logs: the friend's holds the address"; fi
done
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "in with the right password; told and not in with a wrong one, and with one for a host that has none"
