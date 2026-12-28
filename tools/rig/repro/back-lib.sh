#!/bin/bash
# back-lib.sh: read by session-back.sh and back-locks.sh after lib.sh. The host saves with a copy of the session, stops hosting, loads
# that save, hosts and takes the shared session back to it. The script that reads it names the save (S1) and its kept logs (KEEP).
host_saves() {   # host_saves <name>: a console save, and the session's copy with it
	rmark host "$1"; dc host "console save $1" >/dev/null
	wait_for 25 eval "rsince host $1 | grep -q 'a copy of the session is kept with the save'" || return 1
	say "the host saved $1: $(rsince host "$1" | grep -oE 'a copy of the session is kept.*' | tail -1)"; wait_ingame host 30
}
asking() { [ "$(field "$(dc host 'net back')" shown)" = true ]; }
hosts() { dc host "net status" | grep -q 'hosting=true'; }
# stops_hosting: by the menu's own button. (net stophost alone leaves bHost on: with it the game hosts again at once.)
labels() { dc "$1" mpmenu | grep -oE "buttons='[^']*'" | cut -d"'" -f2 | tr '|' '\n'; }
not_hosting() { ! hosts; }
stops_hosting() {
	local n; hosts || return 0
	dc host "mpmenu close" >/dev/null; sleep 1; dc host "mpmenu panel" >/dev/null; sleep 1.5
	n=$(labels host | grep -nx 'Stop hosting' | cut -d: -f1); [ -n "$n" ] || return 1
	dc host "mpmenu press $((n - 1))" >/dev/null; wait_for 8 not_hosting; dc host "mpmenu close" >/dev/null; sleep 5; not_hosting
}
# host_loads <name>: hosting stopped, the save loaded. The engine's own box ("Creations are currently loaded ... continue loading this
# save?") comes before the load and is answered with Enter while ours is not up.
host_loads() {
	local k; stops_hosting || verdict VOID "the host's Stop hosting did not stop it: $(dc host 'net status' | cut -c1-120)"
	rmark host load; dc host focus >/dev/null; dc host "console load $1" >/dev/null
	for k in $(seq 1 60); do
		sleep 2; asking && return 0
		if menu_open host MessageBoxMenu; then asking || rkey host $VK_ENTER; continue; fi
		rsince host load | grep -q 'Save: loading ' && dc host status | grep -q 'ingame=true' && return 0
	done
	return 1
}
FAILED=""
is() {   # is <what> <got> <wanted>
	if [ "$2" = "$3" ]; then say "ok: $1: $2"; else FAILED="$FAILED [$1: $2, not $3]"; say "FAIL: $1: $2, not $3"; fi
}
finish() {
	rkeep host "$KEEP-$1"; rkeep vm "$KEEP-$1"
	[ -z "$FAILED" ] || verdict YES "$FAILED"
	verdict NO "$2"
}

goes_back() {   # goes_back <phase>: hosting stopped, S1 loaded, hosted, the question answered with its second button
	rmark host back; host_loads $S1 || verdict YES "the host's load of $S1 did not come back"
	asking || dc host "net host" >/dev/null
	wait_for 40 asking || verdict YES "no question came: $(dc host 'net back')"
	hosts && verdict YES "the session is shared behind the question"
	say "the question: $(rmsgbox host | cut -c1-300)"
	rkey host $VK_DOWN; sleep 0.5; rkey host $VK_ENTER
	wait_for 30 hosts || verdict YES "the host is stuck: $(dc host 'net back'), $(dc host 'net status' | cut -c1-200)"
	rsince host back | grep -E "Session: .*(earlier|set aside|is back at|carries on)" | cut -c1-300 | while read -r l; do say "  host: $l"; done
	rsince host back | grep -q "the session is back at the save's copy" || verdict YES "hosting started without going back"
	finish "$1" "asked, gone back, hosting"
}
