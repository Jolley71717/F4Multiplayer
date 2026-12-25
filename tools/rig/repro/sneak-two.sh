#!/bin/bash
# sneak-two.sh: two players crouch near one raider the host's game runs, and each is noticed by their own sneaking (PR #1250).
#
# CLAIM    The raider notices the friend by the friend's own perks and numbers, not their stand-in's. The friend's shot at it is a sneak attack while it has
#          not noticed them. A companion of the host's beside the crouched friend does not keep the friend's line from HIDDEN.
# COVERS   Sneaking.cpp's four hooks, SneakRules::Theirs/Watch/Words/Sights/Counts, Server.cpp's handleSneak.
# SCENE    Sanctuary, everybody else near switched off for the run (console disable, both games). A raider by dev spawnenemies in the host's game, held still
#          and without anger (console), so it only looks. Both players walk (pad) side by side and crouch (dev sneak on) before it is made. Perks and values
#          by console, on the friend, taken away again. The hidden shot is at a raider with its back to them.
# HAPPENED The host's game runs the raider (owner), both are crouched, the friend's numbers in the host's `sneaking` change with the perks, reckoned rises.
# CHECK    The raider's level for the friend with and without the perks, in the host's game; the friend's word of it; the friend's HUD; the attacks count.
# OTHER WAY Without the perks at the same spot the raider notices the friend much more.
# BREAK    0.37.0 reads the stand-in: the level is the same with and without the perks.
# BACK     Perks, values, the raider and the companion's flag; none of it is saved.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 600; need_session
RAIDER=${RAIDER:-001AE38D}; CODSWORTH=0001CA7D; PISTOL=00004822; AMMO=0001F276; PERKS="0004C935 000B9882 000B9883 000B9884 000B9881"; BAD=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
sn() { dc "$1" "sneaking $2"; }
level() { local v; v=$(field "$(sn host "$SID")" player2); is_int "$v" && echo "$v"; }
# steady <command>: the middle of five looks, half a second apart (the engine looks again in its own time)
steady() { local i; for i in 1 2 3 4 5; do "$@"; sleep 0.5; done | sort -n | sed -n 3p; }
eye() { dc vm "gfx HUDMenu root 3" >/dev/null; rlog vm 600 | grep -iE "gfx: [^ ]*(stealth|sneak)[^ ]* .*text='" | sed -E "s/.*text='([^']*)'.*/\1/" | grep . | tail -1; }
skilled() { local p; for p in $PERKS; do dc vm "console player.$1 $p" >/dev/null; done; dc vm "console player.setav agility $2" >/dev/null; sleep 2; }
crouch() { local w; for w in host vm; do dc $w "sneak on" >/dev/null; done; sleep 1.5; }
R=""
back() { dc host "sneak off" >/dev/null; dc vm "sneak off" >/dev/null; skilled removeperk 5; dc host "console $CODSWORTH.setplayerteammate 0" >/dev/null; [ -z "$R" ] || dc host "remove $R" >/dev/null; for w in host vm; do dc $w "pad unplug" >/dev/null; dc $w 'god on' >/dev/null; done; }
on_end back
hooks=$(sn vm | cut -c1-60); say "the friend's game: $hooks"; for w in host vm; do sn $w | grep -q 'hooks=sum:1,attack:1,eye:1' || bad "$w: not every hook is in"; dc $w 'god on' >/dev/null; done
for c in "additem $PISTOL 1" "additem $AMMO 100" "equipitem $PISTOL"; do dc vm "console player.$c" >/dev/null; done
sb=$(dc vm 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2); [ -n "$sb" ] || verdict VOID "the friend's game shows no body of the host"

# Nobody else about: a settler or a companion would notice, shoot or draw fire
CLEARED=""; hb=$(field "$(dc host 'net status')" puppet)
for w in host vm; do for a in $(dc $w 'actors 6000' | tr ';' '\n' | grep 'dead=false off=false' | grep -oE '^ *[0-9A-F]{8}'); do
	[ "$a" = "$hb" ] || [ "$a" = "$sb" ] || [ "$a" = 00000014 ] || { dc $w "console $a.disable" >/dev/null; CLEARED="$CLEARED $w:$a"; }
done; done; say "set-up: switched off for the run:${CLEARED:- nobody}"
# raider <distance> [back]: one that stands still and only looks. R
raider() {
	local r z; rmark host made; r=$(dc host "spawnenemies $RAIDER 1 $1"); R=$(grep -oE 'ids=[0-9A-F]+' <<<"$r" | cut -d= -f2); [ -n "$R" ] || verdict VOID "no raider was made: $r"
	dc host "console $R.setav aggression 0" >/dev/null; dc host "console $R.setrestrained 1" >/dev/null; dc host "console $R.setav health 5000" >/dev/null
	[ "$2" = back ] && { z=$(field "$(dc host "refinfo $R")" rz); z=${z%.*}; dc host "console $R.setangle z $(( (${z:-0} + 180) % 360 ))" >/dev/null; }; sleep 5
	SID=$(rsince host made | grep -oE "sharing $R .* as FF[0-9A-F]{6}" | tail -1 | grep -oE "[0-9A-F]{8}$"); [ -n "$SID" ] || verdict VOID "$BAD the session has no number for the raider $R"
	i=$(dc host "refinfo $R"); AT="$(field "$i" x) $(field "$i" y)"; say "raider $R (session $SID)${2:+ (its back to them)}: $(dist_xy "$(pos_of host)" "$AT") u from the host, $(dist_xy "$(pos_of vm)" "$AT") from the friend; $(grep -oE 'rz=[^ ]*' <<<"$i")"
}
off() { [ -z "$R" ] || dc host "remove $R" >/dev/null; R=""; sleep 2; }
p=$(pos_of host); rwalk vm $(awk -v p="$p" 'BEGIN { split(p, a, " "); printf "%.0f %.0f", a[1] + 130, a[2] }') 50; dc vm "draw off" >/dev/null; crouch

# The same raider's place twice: the friend without the perks, then with them
for D in ${DISTANCES:-900 1400}; do
	n0=$(field "$(sn host)" reckoned); skilled removeperk 1; crouch; raider $D; U=$(steady level); UH=$(field "$(sn host "$SID")" us)
	say "$D u, no perks: the raider's level for the friend ${U:-?}, for the host ${UH:-?}; the friend's game was told $(field "$(sn vm "$SID")" word), its line says '$(eye)' | $(sn host "$SID" | grep -oE 'player=2 [^|]*')"; off
	skilled addperk 10; crouch; raider $D; S=$(steady level); SH=$(field "$(sn host "$SID")" us)
	say "$D u, every sneak perk: ${S:-?}, for the host ${SH:-?}; the friend's game was told $(field "$(sn vm "$SID")" word), its line says '$(eye)' | $(sn host "$SID" | grep -oE 'player=2 [^|]*')"; off
	n1=$(field "$(sn host)" reckoned); [ "${n1:-0}" -gt "${n0:-0}" ] || bad "the raider's looks at the friend did not use the friend's numbers ($n0 to $n1)"
	is_int "$S" && is_int "$U" || verdict VOID "the host's game has no level of the raider for the friend (${U:-none}, ${S:-none})"
	[ "$U" -ge $((S + 10)) ] || bad "$D u: the raider notices the friend no more without the perks ($U) than with them ($S)"
done

# The hidden shot, at one that runs in the host's game and looks away
raider 500 back; S=$(steady level); say "the friend is noticed at ${S:-?} before the shot; its line says '$(eye)'"
if is_int "$S" && [ "$S" -le 0 ]; then
	a0=$(field "$(sn vm)" attacks); dc vm "draw on" >/dev/null; sleep 1.5; rmark host shot; t=""
	dc vm "turnto $R 300 aim" >/dev/null; sleep 0.6; dc vm "pad trigger l 1 2500" >/dev/null; sleep 1; dc vm "turnto $R 200 aim" >/dev/null; sleep 0.4; dc vm "click 120" >/dev/null
	for i in 1 2 3 4 5; do t="$t|$(rhud vm)"; sleep 0.4; done; t=$(tr '|' '\n' <<<"$t" | sort -u | grep . | paste -sd/ -)
	a1=$(field "$(sn vm)" attacks); say "the hidden shot: attacks told $a0 to $a1; the friend's screen: $t; $(rsince host shot | grep "$R" | head -2 | cut -c20-200 | paste -sd/ -)"
	[ "${a1:-0}" -gt "${a0:-0}" ] || bad "the shot was not judged by the raider's own notice (or missed)"
	grep -qi 'sneak attack' <<<"$t" || bad "the friend's screen said no sneak attack"
else bad "a raider with its back to them noticed the friend with every sneak perk ($S)"; fi
dc vm "draw off" >/dev/null; off

# The host's companion beside the friend: a stranger may be told of, a companion never, and the line says HIDDEN
for w in host vm; do dc $w "console $CODSWORTH.enable" >/dev/null; done; dc host "console $CODSWORTH.setplayerteammate 1" >/dev/null; dc host "console $CODSWORTH.moveto $hb" >/dev/null; crouch; sleep 9
C=$(field "$(sn vm "$CODSWORTH")" word); E2=$(eye); say "the host's companion Codsworth beside the friend: his level for them in the host's game $(field "$(sn host "$CODSWORTH")" player2), told $C; the friend's line says '$E2'"
[ "$C" = none ] || bad "the host's companion still counts for the friend's line ($C)"
grep -qi hidden <<<"$E2" || bad "the friend's line does not say HIDDEN beside the host's companion ('$E2')"
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "the raider noticed the friend by the friend's own sneaking, the hidden shot was a sneak attack, and the companion did not count"
