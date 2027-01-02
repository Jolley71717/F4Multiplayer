#!/bin/bash
# two-friends.sh <step>: this rig's two games as two friends in the session of a host on another PC (four real games in one session).
#   up <build folder> <password file>  both games with that build, neither hosting, both in Sanctuary (their own worlds)
#   join <lobby>                       both enter that Steam lobby; waits until both are joined
#   facts                              one block a game: the session, who is there, where they stand
#   again <host|vm> <lobby>            that game's world loaded afresh (coc, a fresh character) and joined again
#   down                               both leave and both games end
# `host` is the game on this PC and `vm` the one in its VM, as everywhere here: neither hosts in this.
# The turn is taken before and given back after, as for any run (the inis changed here are put back with it). The DLL must be in
# the lock (runplan --partner puts it there after its checks). The password is for this one session and is never printed.
cd "$(dirname "$0")" || exit 2
. ./env.sh; . ./rigops.sh
fail() { echo "two-friends: $*"; exit 1; }
setini() { [ "$(grep -cE "^$2[[:blank:]]*=" "$1")" = 1 ] || fail "$2 is not once in the ini"; sed -b -i -E "s/^($2[[:blank:]]*=[[:blank:]]*)[^\r]*/\1$3/" "$1"; }
joined() { dc "$1" 'net status' | grep -q 'status=joined'; }
enter() {   # enter <who> <lobby>: twice, as Steam sometimes answers one entry with a plain error
	local i n; for n in 1 2; do dc "$1" "steam join $2" >/dev/null; for i in $(seq 1 25); do joined "$1" && { echo "$1 joined"; return 0; }; sleep 2; done; done
	echo "$1 did NOT join: $(dc "$1" 'net status' | cut -c1-160)"; dc "$1" steam | grep -oE '^.{0,200}' | sed -E 's/[0-9]{15,}/<id>/g'; return 1
}
case "$1" in
up)
	d=$2; [ -f "$d/F4Multiplayer.dll" ] && [ -s "$3" ] || fail "up <build folder> <password file>"
	pw=$(tr -d '\r\n' < "$3"); [[ $pw =~ ^[A-Za-z0-9]+$ ]] || fail "the password may hold letters and digits only"
	i="$HOST_PLUGINS/F4Multiplayer.ini"; [ -f "$i" ] || fail "no ini at the plugin"
	setini "$i" bHost false; setini "$i" sPassword "$pw"; setini "$i" bDevChannel true
	t=$(mktemp); cp "$i" "$t"; setini "$t" sPlayerName Friend; scp -q -i "$VM_KEY" "$t" "$VM_SSH:$VM_PLUGINS/F4Multiplayer.ini" || fail "the VM's ini"; rm -f "$t"
	ops_install "$d/F4Multiplayer.dll" "$d/F4Multiplayer.pdb" && ops_start || fail "not started"
	_load_moving vm SanctuaryExt & v=$!; _load_moving host SanctuaryExt; h=$?; wait $v && [ $h = 0 ] || fail "a world did not load"
	for w in host vm; do echo "$w: $(dc $w 'net status' | grep -oE 'status=[a-z]+ id=[0-9]+ hosting=[a-z]+')"; done ;;
join) [[ $2 =~ ^[0-9]+$ ]] || fail "join <lobby>"; enter host "$2"; a=$?; enter vm "$2" && [ $a = 0 ] ;;
facts) for w in host vm; do echo "== $w: $(dc $w 'net status' | grep -oE 'status=[a-z]+ id=[0-9]+|players: .{0,400}|steamWaits=\[[^]]*\]' | paste -sd' ')"; dc $w status | cut -c1-200; dc $w pos | cut -c1-120; done ;;
again) joined "$2" && { dc "$2" 'net leave' >/dev/null; sleep 5; }; _load_moving "$2" SanctuaryExt && enter "$2" "$3" ;;
down) for w in host vm; do dc $w 'net leave' >/dev/null; done; sleep 4; ops_stop ;;
*) sed -n 2,8p "$0"; exit 2 ;;
esac
