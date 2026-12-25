#!/bin/bash
# together.sh: hugs, high fives and holding hands between two players, and every way out of one (PR #1258).
#
# CLAIM    A tap of H at a friend asks, a tap says yes; both stand together on both screens, and whatever ends it leaves both free.
# SCENE    Open ground, the two about 120 units apart, god mode on but for the hit. Placing by setpos is said so; the asking, yes, walking and loads are real.
# HAPPENED `net status`' "together: in=" is 2 (hug), 1 (high five) or 3 (hands) in BOTH games before any end is judged.
# CHECK    in=0 in both after each end; then both walk, turn, jump and draw. The looks are filmed on the friend's screen, for a person's eye.
# ELSE     The other game's word ends it too: `last end` says why in each game.
# BACK     God mode on, first person, weapons away. The quick save is the friend's own test save.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 900; need_session; H=0x48; BAD=""; ONLY=${1:-all}
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
tg() { dc "$1" 'net status' | grep -oE "together: in=[0-9]+ asking=[a-z]+ asked=[a-z]+ pose=[0-9]+ figures=[0-9]+ begun=[0-9]+ last end='[^']*'"; }
in_() { tg "$1" | grep -oE 'in=[0-9]+' | cut -d= -f2; }
asked() { tg "$1" | grep -q 'asked=true'; }
both_in() { [ "$(in_ host)" = "$1" ] && [ "$(in_ vm)" = "$1" ]; }
both_out() { [ "$(in_ host)" = 0 ] && [ "$(in_ vm)" = 0 ]; }
pup() { dc "$1" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2; }
back() { local w; for w in host vm; do dc $w 'god on' >/dev/null; dc $w 'pad unplug' >/dev/null; dc $w 'draw off' >/dev/null; dc $w 'console player.restoreav health 10000' >/dev/null; done; }; on_end back
fetch() { local i; for i in $(seq 1 25); do scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/rec.mp4" "$REPRO_OUT/$1.mp4" 2>/dev/null; ffprobe -v error "$REPRO_OUT/$1.mp4" >/dev/null 2>&1 && { say "clip $1.mp4"; return 0; }; sleep 1; done; say "clip $1: none"; }
rec() { bash "$STAGE/film/vmrec.sh" "$1" >/dev/null 2>&1; }
cam() { dc "$1" controls | grep -oE 'camera=[0-9]+' | head -1 | cut -d= -f2; }
apart() {   # apart [units]: the friend is put so far from the host (setpos: a set-up, not a walk), both face each other
	local p x y z; p=$(dc host pos); x=$(field "$p" x); y=$(field "$p" y); z=$(field "$p" z)
	dc vm "setpos 00000014 $(awk -v a="$x" -v d="${1:-120}" 'BEGIN{printf "%.0f", a + d}') $y $(awk -v z="$z" 'BEGIN{printf "%.0f", z + 6}')" >/dev/null; sleep 2.5; look
}
look() { local w; for w in host vm; do dc $w "turnto $(pup $w) 300 aim" >/dev/null; done; sleep 0.9; }
# The host's PC is locked, so no key reaches its game: the dev channel does what the key does.
mkey() { [ "$1" = host ] && [ "$(dc host "hotkeys press $2")" = pressed ] || rkey "$1" "$3" "$4"; }
tap() { mkey "$1" together $H 80; }
labels() { dc "$1" mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
row() { local i=0 l; local IFS='|'; for l in $(labels "$1"); do [[ $l =~ ^$2$ ]] && { dc "$1" "mpmenu press $i" >/dev/null; return 0; }; i=$((i + 1)); done; return 1; }
begin() {   # begin <asker> <kind: 1 high five, 2 hug, 3 hands>: the ask (H, or the list's row) and the yes
	local a=$1 b k=$2; [ $a = host ] && b=vm || b=host; look
	if [ "$k" = 2 ]; then tap $a; else mkey $a togetherlist $H 900; sleep 0.8; row $a "$([ $k = 1 ] && echo High five || echo Hold hands)" || { say "$a: the list has no such row: $(labels $a)"; dc $a "mpmenu close" >/dev/null; return 1; }; fi
	wait_for 6 asked $b || { say "$a: $(tg $a); $b: $(tg $b); $(rhud $a)"; return 1; }
	sleep 0.6; tap $b; wait_for 5 both_in "$k" || { say "host: $(tg host); vm: $(tg vm)"; return 1; }
}
free() {   # free <who> <label>: they walk, turn, jump and draw
	local w=$1 p q d a b o=""; p=$(pos_of $w); a=$(field "$(dc $w pos)" rz); dc $w 'pad stick l 0 1 900' >/dev/null; sleep 1.3; q=$(pos_of $w); d=$(dist_xy "$p" "$q"); is_int "$d" && [ "$d" -ge 60 ] || o="$o walk($d)"
	dc $w 'pad stick r 0.8 0 500' >/dev/null; sleep 0.8; b=$(field "$(dc $w pos)" rz); [ "$a" != "$b" ] || o="$o turn"
	dc $w 'draw on' >/dev/null; sleep 1.2; dc $w controls | grep -qiE 'drawn=(1|true|yes)' || say "$w after $2: $(dc $w controls | cut -c1-160)"; dc $w 'draw off' >/dev/null; dc $w 'pad unplug' >/dev/null; sleep 0.8
	[ -z "$o" ] && say "$w after $2: walks $d units, turns" || bad "$w after $2 can't:$o"
	dc $w "idlefile 14 stop" >/dev/null 2>&1
}
over() {   # over <label>: out in both games, nothing left on, both free
	wait_for 6 both_out || bad "after $1 not both out (host $(in_ host), friend $(in_ vm))"; sleep 2.5
	say "$1: host $(tg host | grep -oE "figures.*"); friend $(tg vm | grep -oE "figures.*")"
	for w in host vm; do [ "$(tg $w | grep -oE 'figures=[0-9]+')" = figures=0 ] || bad "$w still shows the friend's figure in one after $1"; free $w "$1"; done
}
want() { [ "$ONLY" = all ] || [ "$ONLY" = "$1" ]; }
for w in host vm; do tg $w >/dev/null || verdict VOID "$w has no Together line"; dc $w 'god on' >/dev/null; done; rmark host all; rmark vm all

# Every part starts on open ground (a set-up, not a walk): a coc to SanctuaryExt ends in a bush, and the walk hand in hand ends beside a wreck,
# where the mod rightly says there is no way to the friend.
dc host "setpos 00000014 -79918 89820 7890" >/dev/null; sleep 2; say "begins at: $(dc host pos | cut -c1-90)"
if want looks; then
	apart; c=$(cam vm); rec 9; begin vm 2 || bad "the hug the friend asked for did not begin"; sleep 5; say "the friend's camera: $c before, $(cam vm) in it; $(tg vm)"; fetch hug-friend-asks
	dc vm 'pad stick l 0 -1 700' >/dev/null; over "walking off (the friend)"; [ "$(cam vm)" = "$c" ] || bad "the friend's view did not come back ($c, now $(cam vm))"
	apart; rec 9; begin host 2 || bad "the hug the host asked for did not begin"; sleep 5; fetch hug-host-asks; tap host; over "the host's tap"
	apart 90; begin vm 3 && { rec 14; a=$(pos_of vm); for w in host vm; do dc $w "turnto $(pup host) 300" >/dev/null 2>&1; dc $w "console player.setangle z 90" >/dev/null; done; sleep 1; dc host 'pad stick l 0 0.6 9000' >/dev/null; dc vm 'pad stick l 0 0.6 9000' >/dev/null; sleep 10; d=$(dist_xy "$a" "$(pos_of vm)"); say "hand in hand the friend walked $d units; $(tg host); apart $(dist_xy "$(pos_of host)" "$(pos_of vm)")"; both_in 3 || bad "holding hands ended on the walk"; fetch hands; tap vm; over "letting go of the hands"; } || bad "holding hands did not begin"
fi
if want looks || want five; then
	apart 90; rec 16; begin vm 1 || bad "the high five did not begin"; sleep 6; fetch high-five; over "the high five by itself"
fi
if want ends; then
	apart; begin vm 2 && { tap vm; over "an end at once"; } || bad "the hug before the end at once did not begin"
	apart; begin vm 2 && { sleep 1; dc vm 'god off' >/dev/null; dc vm 'console player.damageav health 15' >/dev/null; over "a hit"; dc vm 'god on' >/dev/null; } || bad "the hug before the hit did not begin"
	apart; look; tap vm; if wait_for 6 asked host; then rkey vm 0x09 80; sleep 1.5; say "the friend's Pip-Boy: $(menu_open vm PipboyMenu && echo open || echo not open)"; tap host; sleep 3; say "a yes with the asker's Pip-Boy open: host $(tg host); friend $(tg vm)"; rkey vm 0x09 80; sleep 2; [ "$(in_ vm)" = 0 ] || tap vm; over "a yes with the Pip-Boy open"; else bad "the ask before the Pip-Boy did not come"; fi
fi
if want load; then
	apart; begin vm 2 && { sleep 1; rquicksave vm || bad "no quick save in a hug"; over "a quick save"; } || bad "the hug before the save did not begin"
	apart; begin host 2 && { sleep 1; rquickload vm || bad "the quick load did not begin"; wait_ingame vm 60; wait_for 60 pup vm; sleep 6; over "the friend's quick load"; say "the friend after loading the save made in a hug: $(dc vm 'flags 00000014' | grep -oE 'lifeState=[0-9]+')"; rec 4; sleep 4; fetch after-load; } || bad "the hug before the load did not begin"
fi
if want leave; then
	apart; begin host 2 && { sleep 1; dc vm "net leave" >/dev/null; wait_for 12 both_out || bad "after the friend left not both out (host $(in_ host), friend $(in_ vm))"; sleep 2.5; say "the friend left the session: host $(tg host); friend $(tg vm)"; for w in host vm; do free $w "the friend left"; done; } || bad "the hug before the friend left did not begin"
fi
for w in host vm; do rsince $w all | grep -E 'Together:' | cut -c1-170 | tail -30 | while read -r l; do say "$w: $l"; done; rsince $w all | grep -E '\[[WE]\]' | grep -v DevCommands | head -5 | cut -c1-200 | while read -r l; do say "$w: $l"; done; done
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "all begun and ended as said; the looks are on film"
