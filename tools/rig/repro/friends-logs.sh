#!/bin/bash
# friends-logs.sh: one bug report with the friends' logs (PR #1237), through both games' own menus, over Steam.
# CLAIM    The asker gets a friend's log only after that friend presses Send, whole, though the friend's game loads another place in the
#          middle of it. A friend who presses Don't send gives nothing.
# SCENE    1. The host asks (About, Write one with friends' logs); the friend waits, then presses Send and goes through a loading screen.
#          2. The friend asks; the host presses Don't send. The menus are driven by the dev channel's presses of their own buttons.
# HAPPENED `report status` in the asker's game: asked, sending, with bytes, before and after the load.
# PRIVACY  The friend's file is searched for Steam ids, addresses and Windows account names: counts only are printed, never a value.
# BACK     The report files this run made are taken out of both games' folders into the run's own (and from the VM deleted: they are its own).
# REPRO: YES a check failed, NO all held, VOID the scene could not be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1
run_cap 900; need_session
BAD=""; bad() { say "FAIL $*"; BAD="$BAD $1;"; }
labels() { dc "$1" mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
body() { dc "$1" mpmenu | tr '\n' ' ' | sed -nE "s/.* body='(.*)'.*/\1/p"; }
has() { local l IFS='|'; for l in $(labels "$1"); do [[ $l =~ $2 ]] && return 0; done; return 1; }
press() {  # press <who> <label regex>: that button of the page, once it is there
	local i=0 l IFS='|'; wait_for 8 has "$1" "$2" || { PAGE=$(labels "$1"); return 1; }
	for l in $(labels "$1"); do [[ $l =~ $2 ]] && { dc "$1" "mpmenu press $i" >/dev/null; sleep 1.2; return 0; }; i=$((i + 1)); done; return 1
}
fresh() { dc "$1" "mpmenu close" >/dev/null; sleep 1; dc "$1" focus >/dev/null; dc "$1" "mpmenu panel" >/dev/null; sleep 1.5; }
st() { dc "$1" "report status"; }
stage() { grep -oE "player$2=[a-z]+" <<<"$(st "$1")" | cut -d= -f2; }
VMDIR='$env:USERPROFILE\Documents\My Games\Fallout4\F4SE'
files() { if [ "$1" = host ]; then (cd "$HOST_F4SE" && ls F4Multiplayer-report-* 2>/dev/null); else vmssh "Get-ChildItem \"$VMDIR\" -Filter 'F4Multiplayer-report-*' | % Name" | tr -d '\r'; fi | sort; }
new() { comm -13 "$REPRO_OUT/files-$1" <(files "$1"); }
for w in host vm; do files $w > "$REPRO_OUT/files-$w"; dc $w 'log flush' >/dev/null; done
tidy() {
	local f; dc host "mpmenu close" >/dev/null; dc vm "mpmenu close" >/dev/null
	for f in $(new host); do mv -f "$HOST_F4SE/$f" "$REPRO_OUT/host-$f"; done
	for f in $(new vm); do scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:Documents/My Games/Fallout4/F4SE/$f" "$REPRO_OUT/vm-$f" && vmssh "Remove-Item -LiteralPath \"$VMDIR\\$f\"" >/dev/null; done
	say "end: the run's report files are in its own folder; left behind: host $(new host | grep -c .), vm $(new vm | grep -c .)"
}
on_end tidy
H=$(dc host 'net status' | grep -oE 'id=[0-9]+' | head -1 | cut -d= -f2); V=$(dc vm 'net status' | grep -oE 'id=[0-9]+' | head -1 | cut -d= -f2)
say "the host is player $H, the friend player $V"

# 1. the host asks, the friend sends
rmark vm ask; rmark host ask
( for i in $(seq 1 40); do rhud vm; sleep 0.4; done > "$REPRO_OUT/hud-vm.txt" ) & LOOKS=$!
fresh host; press host '^About$' || verdict VOID "no About in the host's menu ($PAGE)"; press host "friends. logs" || verdict VOID "no button for friends' logs ($PAGE)"
_asked() { [ "$(field "$(st vm)" asked)" = "$H" ]; }
wait_for 10 _asked || verdict VOID "the friend's game was never asked: $(st vm)"
say "the host's page: $(body host | cut -c1-330)"
[ "$(new host | grep -c .)" = 1 ] || bad "the host's own report was not written at once: $(new host | paste -sd' ' -)"
sleep 8; [ "$(stage host "$V")" = waiting ] && [ "$(new vm | grep -c .)" = 0 ] && [ "$(new host | grep -c .)" = 1 ] && say "8 s later nothing was sent: $(st host)" || bad "something went before the friend answered: $(st host); $(new vm | paste -sd' ' -)"
wait $LOOKS; grep -q 'asks for your log' "$REPRO_OUT/hud-vm.txt" && say "the friend reads: $(grep -oE 'Multiplayer: [^|]*asks for your log[^|]*' "$REPRO_OUT/hud-vm.txt" | head -1 | sed -E 's/: .* asks/: player asks/')" || bad "no note on the friend's screen"
fresh vm; press vm 'asks for your log' || verdict VOID "no such row in the friend's menu ($PAGE)"
P=$(body vm); for t in 'list of mods' 'taken out' 'publicly'; do grep -q "$t" <<<"$P" || bad "the friend's page does not say '$t'"; done
press vm '^Send$' || verdict VOID "no Send ($PAGE)"
_sending() { [ "$(stage host "$V")" = sending ]; }
wait_for 10 _sending || say "note: not seen sending: $(st host)"; S0=$(st host); dc vm "mpmenu close" >/dev/null
rmark vm load; dc vm "console coc ConcordExt" >/dev/null; sleep 1; M=$(st host); say "sending: $S0; as the friend's loading screen begins: $M"
wait_ingame vm 60 || verdict VOID "the friend's game did not come back from the load"; say "the friend is in the world again: $(st host)"
grep -q "player$V=sending" <<<"$M" || say "note: the load began when nothing was being sent"
_over() { case "$(stage host "$V")" in saved|failed|cant|stopped|noanswer) return 0;; esac; return 1; }
wait_for 150 _over; say "at its end: $(st host)"; [ "$(stage host "$V")" = saved ] || bad "the friend's log did not arrive: $(st host)"
F=$(new host | grep -- "-player$V.txt"); G=$(new vm | grep -- '-sent.txt')
if [ -n "$F" ] && [ -n "$G" ]; then
	cp "$HOST_F4SE/$F" "$REPRO_OUT/got.txt"; scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:Documents/My Games/Fallout4/F4SE/$G" "$REPRO_OUT/sent.txt"
	say "sent $(wc -c < "$REPRO_OUT/sent.txt") bytes, got $(wc -c < "$REPRO_OUT/got.txt"); lines that differ: $(diff <(tr -d '\r' < "$REPRO_OUT/sent.txt") <(tr -d '\r' < "$REPRO_OUT/got.txt") | grep -c '^[<>]')"
	diff -q <(tr -d '\r' < "$REPRO_OUT/sent.txt") <(tr -d '\r' < "$REPRO_OUT/got.txt") >/dev/null || bad "what came is not what was sent"
	U=$(vmssh '$env:USERNAME' | tr -d '\r\n'); C=$(vmssh '$env:COMPUTERNAME' | tr -d '\r\n')
	for q in "Steam ids:7656119[0-9]{10}" "addresses:(^|[^0-9.v])(192\.168|10|172\.(1[6-9]|2[0-9]|3[01]))(\.[0-9]{1,3}){2,3}([^0-9.]|\$)" "the friend's Windows name:Users.$U([^A-Za-z0-9]|\$)" "this PC's Windows name:Users.$USERNAME([^A-Za-z0-9]|\$)" "the friend's computer name:$C"; do
		n=$(grep -cE "${q#*:}" "$REPRO_OUT/got.txt"); say "lines with ${q%%:*}: $n"; [ "$n" = 0 ] || bad "${q%%:*} in the friend's log, $n lines"
	done
	grep -q 'Bug report mark' "$REPRO_OUT/got.txt" || say "note: the mark is not in the friend's log"
else bad "a file is missing: host '$F', friend '$G'"; fi
say "marks: host $(rsince host ask | grep -oE 'Bug report mark.*' | paste -sd/ -), friend $(rsince vm ask | grep -oE 'Bug report mark.*' | paste -sd/ -)"

# 2. the friend asks, the host says no
N=$(new host | grep -c .); rmark host no
fresh vm; press vm '^About$' && press vm "friends. logs" || verdict VOID "the friend could not ask ($PAGE)"
_asked2() { [ "$(field "$(st host)" asked)" = "$V" ]; }
wait_for 10 _asked2 || verdict VOID "the host's game was never asked: $(st host) / $(st vm)"
fresh host; press host 'asks for your log' && press host "^Don.t send$" || verdict VOID "the host could not say no ($PAGE)"
_no() { [ "$(stage vm "$H")" = no ]; }
if wait_for 10 _no; then say "the friend's page: $(body vm | tr '\n' ' ' | grep -oE '[^ ]*: said no')"; else bad "the friend was not told no: $(st vm)"; fi
sleep 5; [ "$(new host | grep -c .)" = "$N" ] && [ "$(new vm | grep -c -- '-player')" = 0 ] || bad "a file was made though the answer was no"
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "the friend's log came whole after Send and through a loading screen, nothing before it and nothing after a no"
