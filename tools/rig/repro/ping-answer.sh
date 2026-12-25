#!/bin/bash
# ping-answer.sh: a tap on a friend's mark answers it (PR #1251).
#
# CLAIM    A tap with the crosshair on a friend's mark says "on my way" in both games and counts under the mark; it makes no ping. A double tap
#          there still pings "enemy here", and a tap on one's own mark still takes it away.
# SCENE    Both players stand near each other. The host pings the ground some steps ahead (party ping), the friend aims at that mark (setangle).
# HAPPENED The friend's log says "Party: on our way to player".
# BREAK    0.37.0: the tap makes a ping of the friend's own, and party has no coming=.
# Not covered: the real key (the same path as party ping since #1235's test), three players.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 420; need_session; BAD=""
MODE=${1:-}   # own: only the tap on one's own mark
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
mark() { dc "$1" party | grep -oE "\[ping $2 [^]]*\]"; }   # mark <who> <pinger>: that player's ping as that game has it
has() { mark "$1" "$2" | grep -qE "$3"; }
none() { [ -z "$(mark "$1" "$2")" ]; }
says() { local i t=""; for i in 1 2 3 4 5 6 7 8; do t="$t|$(rhud "$1")"; sleep 0.3; done; tr '|' '\n' <<<"$t" | sort -u | grep . | paste -sd/ -; }
aim_mark() {   # aim_mark <who> <pinger>: the crosshair on that mark, 25 units over its spot
	dc "$1" "pad stick r 0.2 0 100" >/dev/null; sleep 0.6; dc "$1" "pad unplug" >/dev/null; sleep 0.4   # two minutes without input and the idle camera looks elsewhere than the body
	local mx my mz p ax az; read -r mx my mz <<<"$(mark "$1" "$2" | grep -oE 'at=[-0-9,]+' | cut -d= -f2 | tr ',' ' ')"; [ -n "$mz" ] || return 1; p=$(dc "$1" pos)
	read -r ax az <<<"$(awk -v x="$(field "$p" x)" -v y="$(field "$p" y)" -v z="$(field "$p" z)" -v a="$mx" -v b="$my" -v c="$mz" 'BEGIN { p = 57.29578; dx = a - x; dy = b - y; dz = c + 25 - z - 120; printf "%.2f %.2f", -atan2(dz, sqrt(dx * dx + dy * dy)) * p, atan2(dx, dy) * p }')"
	dc "$1" "console player.setangle x $ax" >/dev/null; dc "$1" "console player.setangle z $az" >/dev/null; sleep 0.8
}
_shot_there() { vmssh 'Test-Path C:\F4MP\shot.png' | grep -q True; }
shot() {
	vmssh 'Remove-Item C:\F4MP\shot.png -ErrorAction SilentlyContinue' >/dev/null
	vmssh "& C:\\F4MP\\in-vm-run.ps1 -Name F4MP-Shot -Exe 'C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe' -Arguments '-NoProfile -WindowStyle Hidden -File C:\\F4MP\\vmshot.ps1'" >/dev/null
	wait_for 15 _shot_there && sleep 0.5 && scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/shot.png" "$REPRO_OUT/$1.png" 2>/dev/null; [ -s "$REPRO_OUT/$1.png" ] && say "picture: $REPRO_OUT/$1.png" || say "no picture $1"
}
H=$(field "$(dc host 'net status')" id); V=$(field "$(dc vm 'net status')" id); is_int "$H" && is_int "$V" || verdict VOID "no player numbers ($H, $V)"
for w in host vm; do _ws_in $w && ws_leave $w; dc $w "sneak off" >/dev/null; dc $w "draw off" >/dev/null; for i in $H $V; do wait_for 17 none $w $i || verdict VOID "a ping of before never ran out"; done; done
# A tap on one's own mark takes it away. The mark lies 200 units off or more: at a wall right before the eyes no aim worked out from the feet holds
own_mark() {
	local yaw p far=0 w; wait_for 20 none host $H; p=$(dc host pos)
	for yaw in 0 60 120 180 240 300; do
		dc host "pad stick r 0.2 0 100" >/dev/null; sleep 0.6; dc host "pad unplug" >/dev/null; sleep 0.4
		dc host "console player.setangle x 10" >/dev/null; dc host "console player.setangle z $yaw" >/dev/null; sleep 2.2; dc host 'party ping' >/dev/null; wait_for 4 has vm $H 'coming=0' || continue
		far=$(mark host $H | grep -oE 'at=[-0-9,]+' | cut -d= -f2 | awk -F, -v x="$(field "$p" x)" -v y="$(field "$p" y)" '{ printf "%d", sqrt(($1 - x) ^ 2 + ($2 - y) ^ 2) }'); [ "${far:-0}" -ge 200 ] && [ "$far" -le 3000 ] && break; wait_for 20 none vm $H; far=0
	done
	[ "${far:-0}" -ge 200 ] || { bad "no open ground to put the own mark on"; return; }
	aim_mark host $H; dc host 'party ping' >/dev/null; for w in host vm; do wait_for 3 none $w $H || bad "a tap on the own mark, $far units off, did not take it away in $w: $(mark $w $H)"; done; say "the own mark was $far units off; after the tap: host '$(mark host $H)', friend '$(mark vm $H)'"
}
# fetch <name>: the VM's recording once it is whole (the recorder starts some seconds late, so when it ends isn't known)
fetch() { local i; for i in $(seq 1 25); do scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/rec.mp4" "$REPRO_OUT/$1.mp4" 2>/dev/null; ffprobe -v error "$REPRO_OUT/$1.mp4" >/dev/null 2>&1 && { say "clip $1: $REPRO_OUT/$1.mp4"; return 0; }; sleep 2; done; bad "no clip $1"; }
# The mark with its longer text, filmed on the friend's screen from before the ping to after the answer
film_answer() {
	local t0=$SECONDS; bash "$STAGE/film/vmrec.sh" 25 >/dev/null 2>&1
	sleep 1; dc host "pad stick r 0.2 0 100" >/dev/null; sleep 0.6; dc host "pad unplug" >/dev/null; sleep 0.4; dc host "console player.setangle x 8" >/dev/null; sleep 0.8; dc host 'party ping' >/dev/null; wait_for 4 has vm $H 'coming=0'; aim_mark vm $H; say "filmed: $(mark vm $H)"; dc vm 'party ping' >/dev/null; wait_for 4 has vm $H 'coming=1'; say "filmed: $(mark vm $H) $(dc vm 'net status' | grep -oE 'pinghud: [^;]*' | cut -c1-90)"
	while [ $((SECONDS - t0)) -lt 25 ]; do sleep 1; done; fetch answer
}
if [ "$MODE" = own ]; then film_answer; own_mark; [ -z "$BAD" ] || verdict YES "$BAD"; verdict NO "a tap on one's own mark takes it away in both games"; fi


p=$(pos_of host); rwalk vm $(awk -v p="$p" 'BEGIN { split(p, a, " "); printf "%.0f %.0f", a[1] + 160, a[2] }') 60

dc host "console player.setangle x 12" >/dev/null; sleep 0.8; dc host 'party ping' >/dev/null; wait_for 4 has vm $H 'coming=0' || verdict VOID "the host's ping did not reach the friend: $(mark host $H) / $(dc vm party | cut -c1-300)"
aim_mark vm $H; rmark vm answer; dc vm 'party ping' >/dev/null; { says host > "$REPRO_OUT/host.txt" & }; W1=$!; { says vm > "$REPRO_OUT/vm.txt" & }; W2=$!
wait_for 4 has host $H "coming=1"; mh=$(mark host $H); wait_for 3 has vm $H "coming=1"; mv=$(mark vm $H); oh=$(mark host $V); ov=$(mark vm $V); wait $W1 $W2; hs=$(cat "$REPRO_OUT/host.txt"); vs=$(cat "$REPRO_OUT/vm.txt")
rsince vm answer | grep -q 'Party: on our way to player' || verdict VOID "the tap did not find the host's mark: $(rsince vm answer | grep 'Party: ' | tail -2 | cut -c20-200 | paste -sd/ -)"
for m in "$mh" "$mv"; do grep -q "coming=1" <<<"$m" || bad "nobody counted as coming: host $mh, friend $mv"; done; [ -z "$oh$ov" ] || bad "a ping of the friend's own is up: $oh $ov"
grep -qi 'on my way to your mark' <<<"$hs" || bad "the host's screen did not say it: $hs"; grep -qi 'on your way to' <<<"$vs" || bad "the friend's screen did not say it: $vs"
say "answered. the host reads: $hs | the friend reads: $vs | $mh $mv"

wait_for 20 none vm $H || bad "the host's ping never ran out"; dc host 'party ping' >/dev/null; wait_for 4 has vm $H 'coming=0' || verdict VOID "$BAD the host's second ping did not reach the friend, or came with an answer already"
aim_mark vm $H; dc vm 'party enemy' >/dev/null; wait_for 4 has host $V 'means=1 ' || bad "a double tap on the mark made no enemy ping: $(dc host party | cut -c1-300)"
say "enemy: the friend's ping in the host's game: $(mark host $V); the host's own mark: $(mark host $H)"
film_answer; own_mark
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "a tap on a friend's mark answers it in both games, an enemy ping there and the own mark work as before"
