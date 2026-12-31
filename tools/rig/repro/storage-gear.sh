#!/bin/bash
# storage-gear.sh <step>: weapons and armor in shared storage, and a container its owner shuts. Every gun is counted in both games.
#   setup    the settlement made the host's (console), the rule on, weapons and armor on in both games (dev), the box emptied and seen
#   friend   the friend's modded gun goes in by the menu's transfer; the host sees that very gun, takes it, and has it as it was
#   takeall  guns and ammo in the box: the friend's X (Take all) takes the lot, then the host's does; shut to the friend, X takes none
#   quick    the friend's A on the quick list takes a gun; shut to them, A takes nothing and says so
#   npc      a raider with an empty hand, in a fight beside the box with a gun and its rounds in it, looks at that gun and takes none;
#            with one on the ground, takes it. (An NPC looks for a weapon with rounds within 384 units of it, so the box has both.)
#   off      shared storage off: a gun in the friend's box is only theirs, and Take all takes it
#   clean    the raiders, the guns and the rule gone
# The modded gun: placed at the friend's feet, given its mods by console and picked up. OWN=1: the friend already carries one of GUN,
# renamed at a workbench by hand, and that one is used, so its name is compared too.
# Real: every X and A, and the looks. By the dev channel: the friend's put and the host's take of the step friend, the rules, the stock.
# Each line begins "GEAR: <step>". Exit 0: as it should be, 1: not, 2: VOID (the scene was never reached).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 900
STEP=${1:-}; BOX=${BOX:-00086214}; BENCH=${BENCH:-000250FE}; GUN=${GUN:-00004822}; AMMO=${AMMO:-0001F276}; MODS=${MODS:-001CC2AB 001483E4}   # 10mm: its round, a legendary mod, a muzzle
RAIDER=${RAIDER:-001AE38D}; SETTLE=${SETTLE:-6}
void() { say "GEAR: $STEP VOID: $*"; exit 2; }
bad() { say "GEAR: $STEP WRONG: $*"; dc host "storage rule $BOX"; dc vm "storage rule $BOX"; exit 1; }
on_end dc host "pad unplug"; on_end dc vm "pad unplug"
n_box() { dc "$1" "storage count $BOX ${2:-$GUN}" | grep -oE 'holds [0-9]+' | cut -d' ' -f2; }
n_has() { dc "$1" "storage count $BOX ${2:-$GUN}" | grep -oE 'player [0-9]+' | cut -d' ' -f2; }
plug() { dc "$1" 'pad stick l 0 0 300' >/dev/null; sleep 1.5; }   # the press a pad starts with is lost
awake() { local i; for i in 1 2 3; do dc "$1" controls | grep -q ' camera=1' || return 0; dc "$1" 'pad stick r 0.4 0 300' >/dev/null; sleep 1.5; done; }
_on_box() { dc "$1" crosshair | grep -q "$BOX"; }
look() {
	local a; _ropen_look "$1" "$BOX" aim; _ropen_near || rwalk "$1" "$BOX" 110
	plug "$1"; awake "$1"
	for a in aim "aim 15" "aim -15" aim; do _ropen_look "$1" "$BOX" "$a"; wait_for 3 _on_box "$1" && return 0; done
	void "the $1 never had the crosshair on the box: $(dc "$1" crosshair | cut -c1-80)"
}
opened() { local i; for i in 1 2 3; do look "$1"; dc "$1" 'pad button x 100' >/dev/null; wait_for 4 menu_open "$1" ContainerMenu && { sleep 2; return 0; }; done; void "the $1 could not open the box: $(menus "$1")"; }
shut() { local i; for i in 1 2 3; do menu_open "$1" ContainerMenu || return 0; dc "$1" 'pad button b 100' >/dev/null; sleep 1.2; done; void "the $1's menu stayed open"; }
none_of() { local i; for i in $GUN $AMMO; do dc "$1" "console player.removeitem $i 9999" >/dev/null; done; sleep 0.5; }
_access() { dc "$1" "storage rule $BOX" | grep -q " access=$2"; }
rule() {   # rule everyone|owner: the host, the box's owner, says it
	dc host "storage rule $BOX $1" | grep -q asked || void "the host could not ask for the rule"
	if [ "$1" = owner ]; then wait_for 10 _access vm shut || void "the box was not shut to the friend: $(dc vm "storage rule $BOX")"
	else wait_for 10 eval "! _access vm shut" || void "the box stayed shut to the friend"; fi
}
_holds() { [ "$(n_box "$1" "${3:-$GUN}")" = "$2" ]; }
empty() { local i; for i in host vm; do shut $i; done; opened host; for i in $GUN $AMMO; do dc host "storage take $BOX $i 9999" >/dev/null; done; sleep 2; shut host; none_of host; none_of vm
	_holds host 0 && _holds host 0 "$AMMO" || void "the box was not emptied: $(dc host "contents $BOX" | cut -c1-160)"; }
stock() {   # stock <guns> [ammo]: the host's own, through the menu
	dc host "console player.additem $GUN $1" >/dev/null; [ -z "${2:-}" ] || dc host "console player.additem $AMMO $2" >/dev/null; sleep 1
	opened host; dc host "storage put $BOX $GUN $1" >/dev/null; [ -z "${2:-}" ] || dc host "storage put $BOX $AMMO $2" >/dev/null; sleep 2; shut host
	_holds host "$1" || void "the box holds $(n_box host) guns, not $1"
}
like() { local m h n; m=$(grep -oE 'mods=[0-9A-F,]*' <<<"$1" | head -1 | cut -d= -f2 | tr ',' '\n' | grep . | sort | paste -sd,); h=$(grep -oE 'health=[0-9.]+' <<<"$1" | head -1 | cut -d= -f2); n=$(grep -oE "name='[^']*'" <<<"$1" | head -1); echo "mods=${m:-none} health=${h:-1.00} ${n:-name=none}"; }
loose() { dc "$1" "items 600" | grep -oE "FF[0-9A-F]{6} '[^']*'" | cut -d' ' -f1; }   # the loose things near them made at runtime
placed() {   # placed <who>: one of GUN on the ground at their feet; REF
	local before; before=$(loose "$1"); dc "$1" "console player.placeatme $GUN 1" >/dev/null; sleep 2
	REF=$(comm -13 <(sort <<<"$before") <(loose "$1" | sort) | grep . | head -1); [ -n "$REF" ] || void "no gun at the $1's feet after placeatme"
}
ai() { dc host "console $R.tai" >/dev/null; sleep 0.5; }   # off, or on again
_empty_hand() { dc host "equipped $R" | grep -q 'held: nothing'; }
raider() {   # one with nothing in their hand beside the box, their AI off; R
	R=$(dc host "spawnenemies $RAIDER 1 400" | grep -oE 'ids=[0-9A-F]{8}' | cut -d= -f2); [ -n "$R" ] || void "no raider was made"
	dc host "console $R.setav confidence 4" >/dev/null   # with their own they may never go for a gun
	ai; dc host "console $R.moveto $BOX 60 0 0" >/dev/null; dc host "console $R.removeallitems" >/dev/null; ai
	# the gun in their hand stays there after removeallitems, until something comes into their pockets
	dc host "console $R.additem 0001F276 1" >/dev/null; wait_for 8 _empty_hand || { gone; void "the raider still holds something: $(dc host "equipped $R" | cut -c1-160)"; }
	dc host "console $R.removeitem 0001F276 5" >/dev/null; ai
}
passed() { dc host 'net status' | grep -oE ' passed=[0-9]+ noted=' | grep -oE '[0-9]+'; }   # looks of a fighting NPC at a gun in shared storage
_looked() { [ "$(passed)" -gt "$1" ]; }
gone() { [ -z "${R:-}" ] || { dc host "console $R.kill" >/dev/null; dc host "console $R.disable" >/dev/null; }; }
has_gun() { [ "$(dc host "contents $R" | grep -oE " ${GUN}x[0-9]+" | cut -dx -f2)" -ge 1 ] 2>/dev/null; }

case $STEP in
setup)
	need_session
	dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; dc host 'rules set sharedStorage on' >/dev/null; sleep 6
	dc vm rules | grep -q 'sharedStorage=true' || void "the rule did not reach the friend"
	dc host 'rules set storageGear on' >/dev/null; sleep 2
	for w in host vm; do dc $w 'storage gear on' | grep -q 'gear=on' || void "the $w's game did not turn weapons and armor on: $(dc $w 'storage gear on')"; done
	sleep 4; rule everyone; empty; say "GEAR: setup ok: $(dc host "storage rule $BOX") | $(dc vm "storage rule $BOX")" ;;
friend)
	if [ "${OWN:-0}" = 1 ]; then [ "$(n_has vm)" = 1 ] || void "the friend carries $(n_has vm) of $GUN, not the one to test"; else
		empty; [ -n "$MODS" ] || void "MODS is not set (a legendary mod and one other that fit $GUN)"
		placed vm; for m in $MODS; do dc vm "console $REF.attachmod $m" >/dev/null; sleep 0.5; done; dc vm "activate $REF" >/dev/null; wait_for 6 eval '[ "$(n_has vm)" = 1 ]' || void "the friend did not pick it up"; fi
	want=$(like "$(dc vm "itemmods $GUN")"); for m in $MODS; do grep -q "$m" <<<"$want" || [ "${OWN:-0}" = 1 ] || void "the mod $m did not stay on: $want"; done
	was=$(n_box host); opened vm; dc vm "storage put $BOX $GUN 1" >/dev/null; sleep "$SETTLE"; shut vm
	_holds host $((was + 1)) && [ "$(n_has vm)" = 0 ] || bad "after the put the host's box holds $(n_box host), the friend $(n_has vm)"
	opened host; dc host "storage take $BOX $GUN 1" >/dev/null; sleep "$SETTLE"; shut host
	got=$(like "$(dc host "itemmods $GUN")"); say "GEAR: friend: put in as $want; the host has $got; box $(n_box host)/$(n_box vm), friend $(n_has vm)"
	[ "$got" = "$want" ] || bad "it is another gun"
	_holds host "$was" && [ "$(n_has host) $(n_has vm)" = "1 0" ] || bad "not one in all" ;;
takeall)
	for who in vm host; do
		empty; stock 3 40; opened $who; wait_for 6 _holds $who 3 || bad "the $who's menu shows $(n_box $who) guns"
		dc $who 'pad button x 100' >/dev/null; sleep "$SETTLE"; shut $who; o=$(other_game $who)
		say "GEAR: takeall: the $who has $(n_has $who) guns and $(n_has $who "$AMMO") ammo; the box $(n_box host)/$(n_box vm)"
		[ "$(n_has $who) $(n_has $who "$AMMO")" = "3 40" ] && _holds host 0 && _holds vm 0 || bad "not all of it, or not once"
		[ "$(n_has "$o")" = 0 ] || bad "the $o has $(n_has "$o")"
	done
	empty; stock 3 40; rule owner; look vm; dc vm 'pad button x 100' >/dev/null
	if wait_for 4 menu_open vm ContainerMenu; then sleep 1; dc vm 'pad button x 100' >/dev/null; sleep "$SETTLE"; shut vm; fi
	say "GEAR: takeall shut: the friend has $(n_has vm) guns; the host's box holds $(n_box host) and $(n_box host "$AMMO") ammo"
	[ "$(n_has vm) $(n_has vm "$AMMO")" = "0 0" ] && _holds host 3 && _holds host 40 "$AMMO" || bad "something moved"; rule everyone ;;
quick)
	empty; stock 2; look vm; sleep 3; dc vm 'pad button a 100' >/dev/null; sleep "$SETTLE"
	say "GEAR: quick: the friend has $(n_has vm), the box $(n_box host)/$(n_box vm)"; [ "$(n_has vm)" = 1 ] && _holds host 1 || bad "not one taken once"
	rule owner; look vm; sleep 2; dc vm 'pad button a 100' >/dev/null; sleep "$SETTLE"
	say "GEAR: quick shut: the friend has $(n_has vm), the box $(n_box host); the HUD: $(rhud vm | cut -c1-120)"; [ "$(n_has vm)" = 1 ] && _holds host 1 || bad "something moved"; rule everyone ;;
npc)
	empty; raider; stock 1 30; step_aside host "$BOX" 550; p0=$(passed); is_int "$p0" || { gone; void "net status has no guard: is this the build with it?"; }
	ai; dc host "console $R.startcombat player" >/dev/null
	wait_for 15 eval "dc host 'combat $R' | grep -q 'inCombat=true'" || { gone; void "the raider is in no fight: $(dc host "combat $R")"; }
	wait_for "${FIGHT:-40}" eval "_looked $p0 || has_gun"; sleep 10
	if has_gun || ! _holds host 1; then n=$(n_box host); gone; bad "the raider took the gun out of the box ($n left)"; fi
	_looked "$p0" || { gone; void "the raider never looked at the gun in the box: $(dc host "combat $R")"; }
	say "GEAR: npc: in a fight beside the box they looked at its gun $(($(passed) - p0)) times and left it there"
	placed host; dc host "console $REF.moveto $BOX 60 0 0" >/dev/null; wait_for "${FIGHT:-40}" has_gun || { gone; void "the raider never picked the loose one up either, so the box proves nothing: $(dc host "combat $R")"; }
	n=$(n_box host); say "GEAR: npc: they picked the loose one up; the box holds $n"; gone; [ "$n" = 1 ] || bad "the box changed" ;;
off)
	empty; dc host 'rules set sharedStorage off' >/dev/null; sleep 8; dc vm rules | grep -q 'sharedStorage=false' || void "the rule did not reach the friend"
	h=$(n_box host); v=$(n_box vm); dc vm "console $BOX.additem $GUN 1" >/dev/null; sleep 2; opened vm; dc vm 'pad button x 100' >/dev/null; sleep "$SETTLE"; shut vm
	say "GEAR: off: the friend has $(n_has vm), boxes $(n_box host)/$(n_box vm)"; [ "$(n_has vm)" = $((v + 1)) ] && _holds vm 0 && _holds host "$h" || bad "the box is not as the game's own"
	none_of vm; dc host 'rules set sharedStorage on' >/dev/null; sleep 8 ;;
clean) rule everyone; empty; say "GEAR: clean: $(dc host "storage rule $BOX")" ;;
*) echo "usage: storage-gear.sh setup|friend|takeall|quick|npc|off|clean"; exit 2 ;;
esac
exit 0
