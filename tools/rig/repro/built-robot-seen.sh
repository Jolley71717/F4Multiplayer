#!/bin/bash
# built-robot-seen.sh <host|vm>: a robot built at Automatron's robot workbench stood in its builder's game alone (GitHub #927,
# seen on the rig with 0.32.0). <host|vm> builds, the other is the friend. The vanilla equivalent: a player builds a robot, takes it
# along, changes a part, sends it home, and the friend watches, talks to it, shoots it, saves and comes back.
# Set-up by console, said: the robot is placeatme of BOT (the base the workbench's recipe 01001156 makes; the workbench's menu is
# not driven), recruited and dismissed by FollowersScript, its part changed by attachmod. Real: the walk, the E, the shots.
# Steps, each PASS or FAIL: 1 built, calm; 2 recruited; 3 it follows; 4 the friend's E; 5 the friend's shots; 6 a fight; 7 a part
# changed; 8 dismissed; 9 a second one, recruited at once; 10 the friend builds one too; 11 the builder away and back; 12 the
# friend leaves the session, comes back; 13 the friend's own save, loaded, holds no copy; 14 a crowd of ten.
# "One" below: exactly one new actor with the robot's name in the friend's game for each of the builder's.
# 13 only when the VM is the friend (the host's saves are never touched).
# REPRO: YES when a step failed, NO when all passed. The VM's quick save stays where the game keeps it.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. ../rigops.sh
O=${1:?host or vm}; W=$(other_game "$O"); BOT=${BOT:-01001EED}; OMODS=${OMODS:-"01011133 010111A9 01011136 01011048"}; RAIDER=${RAIDER:-001AE38D}
PISTOL=00004822; AMMO=0001F276; FAILS=""
run_cap 2600; need_session
on_end dc host "pad unplug"; on_end dc vm "pad unplug"
ids() { dc "$1" "actors 4000" | tr ';' '\n' | grep -v 'off=true' | grep -E "'(Automatron|${BOTNAME:-Automatron})'" | grep -oE '[0-9A-F]{8} ' | tr -d ' ' | sort -u; }
new() { ids "$1" | comm -13 "$REPRO_OUT/before-$1" -; }
count() { new "$1" | wc -l; }
ok() { say "PASS $*"; }
bad() { say "FAIL $*"; FAILS="$FAILS; $1"; }
made() { dc "$1" "net status" | grep -oE 'madeOurs=.*madeBlocked=[0-9]+'; }
xy() { local r; r=$(dc "$1" "refinfo $2"); echo "$(field "$r" x) $(field "$r" y)"; }
is_one() { [ "$(count "$W")" = "${1:-1}" ]; }
one() { # <step> <how many>: the friend's game has that many within 20 s, and still 5 s on
	if wait_for 20 is_one "$2" && sleep 5 && is_one "$2"; then ok "$1: $W's game has $2 ($(new "$W" | paste -sd' ')); $O $(made "$O"); $W $(made "$W")"
	else bad "$1: $W's game has $(count "$W"), not $2 ($(new "$W" | paste -sd' ')); $O $(made "$O"); sharewhy $(dc "$O" "sharewhy $B1" | cut -c1-500)"; fi
}
near() { # <step> <units> <secs>: the friend's copy within that of the original
	local d="" i c; c=$(new "$W" | head -1)
	for i in $(seq 1 "$3"); do d=$(dist_xy "$(xy "$O" "$B1")" "$(xy "$W" "$c")"); [ -n "$d" ] && [ "$d" -le "$2" ] && { ok "$1: copy $c is $d units from $B1"; return; }; sleep 1; done
	bad "$1: copy $c is ${d:-?} units from $B1"
}
build() { # <who>: BUILT
	local b; b=$(new "$1"); dc "$1" "console player.placeatme $BOT 1" >/dev/null
	_got() { BUILT=$(comm -13 <(echo "$b") <(new "$1") | head -1); [ -n "$BUILT" ]; }
	wait_for 15 _got "$1" || verdict VOID "no new robot in $1's game after placeatme $BOT"
	say "$1's game made $BUILT from $BOT (console)"
}
recruit() { dc "$1" "console cqf Followers \"FollowersScript.SetCompanion\" $2 1 1 1" >/dev/null; }
current() { dc "$1" "infaction $2 00023C01"; }

for w in host vm; do dc $w focus >/dev/null; dc $w "god on" >/dev/null; done
place host -80560 89240 7790 45; place vm -80240 89560 7790 225; sleep 6
# A fresh start: built robots left by an earlier run (a round with the other builder, in the same session) are dismissed and
# removed in both games first, and their copies must be gone, or the counts and the eight shared places would hold them too.
mine() { local r; for r in $(ids "$1"); do dc "$1" "sharewhy $r" | grep -q "copy of a friend" || echo "$r"; done; }
copies() { local r; for r in $(ids "$1"); do dc "$1" "sharewhy $r" | grep -q "copy of a friend" && echo "$r"; done; }
none_left() { [ -z "$(copies host)$(copies vm)$(mine host)$(mine vm)" ]; }
for w in host vm; do for x in $(mine $w); do
	dc $w "console cqf Followers \"FollowersScript.DismissCompanion\" $x 0 1" >/dev/null; dc $w "console $x.disable" >/dev/null; dc $w "console $x.markfordelete" >/dev/null
	say "set-up: $w removed its robot $x, left by an earlier run (console)"; done; done
wait_for 30 none_left || { say "RIG set-up: robots still there after the clean-up: host $(ids host | paste -sd" "), vm $(ids vm | paste -sd" ")"; verdict VOID "the earlier robots would not go"; }
for w in host vm; do : > "$REPRO_OUT/before-$w"; ids $w > "$REPRO_OUT/before-$w.tmp"; mv -f "$REPRO_OUT/before-$w.tmp" "$REPRO_OUT/before-$w"; rmark $w run; done

build "$O"; B1=$BUILT
one "1 built, calm" 1; near "1 built, calm" 200 10
C=$(new "$W" | head -1); [ -n "$C" ] || verdict YES "the friend's game has no copy to look at$FAILS"
say "  parts: $O $(dc "$O" "gear $B1" | cut -c1-420)"; say "  parts: $W $(dc "$W" "gear $C" | cut -c1-420)"
recruit "$O" "$B1"; sleep 4
say "$O recruited it (console SetCompanion): $(current "$O" "$B1"); the copy in $W: $(current "$W" "$C")"
one "2 recruited" 1

say "3 $O walks off (the pad)"; rwalk "$O" -81300 88700 150; sleep 8; near "3 it follows" 400 20

dc "$W" focus >/dev/null; rwalk "$W" "$C" 130
rpress_e "$W" "$C"; sleep 3
say "4 $W's E at the copy: the eye $PRESS_DIST off, the HUD named '$ROLLOVER'; text $(dc "$W" "activatetext $C"); $(press_facts "$W")"
if menu_open "$W" DialogueMenu || current "$W" "$C" | grep -q ': true'; then bad "4 the friend's E: a talk opened or it was recruited ($(menus "$W"); $(current "$W" "$C"))"; dc "$W" "input Cancel" >/dev/null; sleep 2
else ok "4 the friend's E: nothing opened ($(current "$W" "$C"))"; fi

dc "$W" "console player.additem $PISTOL 1" >/dev/null; dc "$W" "console player.additem $AMMO 200" >/dev/null; dc "$W" "console player.equipitem $PISTOL" >/dev/null; sleep 2; dc "$W" "draw on" >/dev/null; sleep 1
h0=$(dc "$W" "combat $C")
for i in $(seq 1 8); do dc "$W" "turnto $C 200 aim" >/dev/null; sleep 0.3; dc "$W" "click 120" >/dev/null; sleep 1; done; sleep 4
say "5 $W's 8 clicks at the copy: before $h0; now copy $(dc "$W" "combat $C"); original $(dc "$O" "combat $B1")"
if dc "$O" "combat $B1" | grep -q 'dead=false' && [ "$(count "$W")" = 1 ]; then ok "5 the friend's shots: alive, still one copy"; else bad "5 the friend's shots: $(count "$W") in $W, $(dc "$O" "combat $B1")"; fi
sleep 12; say "  12 s on: copy $(dc "$W" "combat $C"); original $(dc "$O" "combat $B1")"; dc "$W" "draw off" >/dev/null

r=$(dc "$O" "spawnenemies $RAIDER 1 700"); R=$(grep -oE 'ids=[0-9A-F]+' <<<"$r" | cut -d= -f2); say "6 a raider in $O's game (dev spawnenemies, set-up): $R"
sleep 12; say "  original $(dc "$O" "combat $B1"); copy $(dc "$W" "combat $C")"; one "6 a fight" 1
[ -n "$R" ] && dc "$O" "remove $R" >/dev/null; sleep 4

# the parts: the friend's log says when the copy has them all ("<id> has its owner's <n> mods now"); the first of OMODS that the
# robot takes (its slot there) changes the build
fits() { rsince "$W" parts | grep -qE "NpcSync: $B1 has its owner's [0-9]+ mods now"; }
PART=""
for m in $OMODS; do
	rmark "$W" parts; dc "$O" "console $B1.attachmod $m" >/dev/null
	wait_for 12 fits && { PART=$m; break; }
done
if [ -n "$PART" ]; then ok "7 a part changed: $PART (console attachmod): $(rsince "$W" parts | grep -E "NpcSync: $B1 has" | tail -1 | cut -c1-160)"
else bad "7 a part changed: none of $OMODS reached the copy ($(rsince "$W" run | grep -E "NpcSync: $B1 " | tail -2 | cut -c1-200 | paste -sd' '))"; fi
one "7 a part changed" 1

dc "$O" "console cqf Followers \"FollowersScript.DismissCompanion\" $B1 0 1" >/dev/null; sleep 5
say "$O dismissed it (console): $(current "$O" "$B1")"; one "8 dismissed" 1; near "8 dismissed" 400 15

build "$O"; B2=$BUILT; recruit "$O" "$B2"; one "9 a second one, recruited at once" 2
build "$W"; B3=$BUILT; recruit "$W" "$B3"; sleep 10
c=$(count "$O"); [ "$c" = 3 ] && ok "10 the friend's robot: $O's game has its 2 and the friend's" || bad "10 the friend's robot: $O's game has $c, not 3 ($(new "$O" | paste -sd' '))"
c=$(count "$W"); [ "$c" = 3 ] && ok "10 the friend's robot: $W's game has its own and the 2" || bad "10 the friend's robot: $W's game has $c, not 3"

say "11 $O goes to Diamond City and back (console coc, set-up)"
dc "$O" "console coc DiamondCityExt" >/dev/null; sleep 12; wait_ingame "$O" 60; sleep 12
say "  while away: $W has $(count "$W") ($(new "$W" | paste -sd' ')); $O $(made "$O")"
dc "$O" "console coc SanctuaryExt" >/dev/null; sleep 12; wait_ingame "$O" 60; sleep 5
for w in host vm; do place $w $([ $w = host ] && echo -80560 89240 7790 45 || echo -80240 89560 7790 225); done; sleep 15
# coc brings no follower along: the recruited one walks back from Diamond City, so give it up to 90 s
both3() { [ "$(count "$O")" = 3 ] && [ "$(count "$W")" = 3 ]; }
wait_for 90 both3
a=$(count "$O"); b=$(count "$W"); say "  back: $O has $a ($(new "$O" | paste -sd' ')), $W has $b ($(new "$W" | paste -sd' ')); $O $(made "$O"); $W $(made "$W")"
[ "$a" = 3 ] && [ "$b" = 3 ] && ok "11 away and back: three in both" || bad "11 away and back: $O $a, $W $b, not three"

# only the VM saves: the host's saves are the player's own
QUICK_SAVED=""; [ "$W" = vm ] && { rquicksave "$W" && say "13 (first half) $W quick saved (F5): $QUICK_SAVED" || say "13 no quick save was seen"; }
dc vm "net leave" >/dev/null; sleep 10
a=$(count host); b=$(count vm); say "12 the VM left: host has $a, VM has $b"
own() { [ "$1" = "$O" ] && echo 2 || echo 1; }
[ "$a" = "$(own host)" ] && [ "$b" = "$(own vm)" ] && ok "12 left: each game has its own only" || bad "12 left: host $a (own $(own host)), VM $b (own $(own vm))"
if [ "$W" = vm ] && [ -n "$QUICK_SAVED" ]; then
	if rquickload vm; then sleep 10; b=$(count vm); [ "$b" -le 1 ] && ok "13 the friend's save, loaded alone: $b of its own, no copy" || bad "13 the friend's save, loaded alone, holds $b ($(new vm | paste -sd' '))"
	else say "13 VOID: the quick save did not load"; fi
fi
ops_vm_join || verdict VOID "the VM did not join again$FAILS"
sleep 5; place host -80560 89240 7790 45; place vm -80240 89560 7790 225; sleep 20
a=$(count host); b=$(count vm); say "12 the VM is back: host has $a ($(new host | paste -sd' ')), VM has $b ($(new vm | paste -sd' '))"
[ "$a" = 3 ] && [ "$b" = 3 ] && ok "12 back in the session: three in both" || bad "12 back in the session: host $a, VM $b, not three"

# 14 a crowd: 8 more at once makes ten of the builder's. MAX_SHARED (8) are shared calm, the rest wait, and one that waits is
# shared once it is recruited (over the 8: the companion never waits)
OWN=$(count "$W"); OWN=$((OWN - 2))
dc "$O" "console player.placeatme $BOT 8" >/dev/null; sleep 20
waiting() { local r; for r in $(new "$O"); do dc "$O" "sharewhy $r" | grep -q "waiting for a place" && echo "$r"; done; }
crowd() { [ "$(($(count "$W") - OWN))" = "$1" ]; }
WAIT=$(waiting); NW=$(wc -w <<<"$WAIT")
if wait_for 20 crowd 8 && [ "$NW" = 2 ]; then ok "14 ten robots: $W's game has 8 of them, 2 wait ($(paste -sd' ' <<<"$WAIT")); $O $(made "$O")"
else bad "14 ten robots: $W's game has $(($(count "$W") - OWN)), $NW wait, not 8 and 2; $O $(made "$O")"; fi
B4=$(head -1 <<<"$WAIT")
if [ -n "$B4" ]; then
	recruit "$O" "$B4"; sleep 4; say "  $O recruited the waiting $B4 (console): $(current "$O" "$B4")"
	if wait_for 20 crowd 9 && ! waiting | grep -q "$B4"; then ok "14 a waiting one recruited: $W's game has 9 of them"
	else bad "14 a waiting one recruited: $W's game has $(($(count "$W") - OWN)), not 9; $(dc "$O" "sharewhy $B4" | cut -c1-300)"; fi
fi

for g in host vm; do say "$g's log:"; rsince $g run | grep -E "Spawns:.*(sharing|shares|placed|companion|ended|gone|waits)|NpcSync:.*(gear|mods)" | cut -c1-240 | head -40; done
for w in host vm; do for x in $(new $w); do dc $w "sharewhy $x" | grep -q "copy of a friend" || dc $w "console $x.disable" >/dev/null; done; done; sleep 8
[ -z "$FAILS" ] && verdict NO "every step passed"
verdict YES "failed:${FAILS#;}"
