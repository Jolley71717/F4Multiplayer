#!/bin/bash
# sneak-two.sh: two players crouch near one raider the host's game runs, and each is noticed by their own sneaking (PR #1250).
#
# CLAIM    The raider notices the friend by the friend's own perks and numbers, not their stand-in's. The friend's shot at it is a sneak attack while it has
#          not noticed them. A companion of the host's beside the crouched friend does not keep the friend's line from HIDDEN.
# COVERS   Sneaking.cpp's four hooks, SneakRules::Theirs/Watch/Words/Sights/Counts, Server.cpp's handleSneak.
# SCENE    Sanctuary. A raider by dev spawnenemies in the host's game. Both players walk (pad) to
#          the same distance and crouch (dev sneak on). Perks and values by console, on the friend, taken away again: the same two spots each time.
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
level() { local v; v=$(field "$(sn host "$R")" player2); is_int "$v" && echo "$v"; }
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

# The host's companion beside the friend, first as a stranger, then as a companion
crouch; skilled addperk 10
dc host "console $CODSWORTH.setplayerteammate 0" >/dev/null
fb=$(field "$(dc host 'net status')" puppet); dc host "console $CODSWORTH.moveto $fb" >/dev/null; sleep 5
word() { local v; v=$(field "$(sn vm "$CODSWORTH")" word); echo "$v"; }
A=$(word); E1=$(eye); say "Codsworth (put there by console), no companion: he has noticed the friend $A; the friend's line says '$E1'"
dc host "console $CODSWORTH.setplayerteammate 1" >/dev/null; sleep 7
C=$(word); E2=$(eye); say "the same, as the host's companion: $C; the friend's line says '$E2'"
is_int "$A" && [ "$A" -gt 0 ] || say "note: he did not notice the friend as a stranger, so his part shows only that his word goes"
[ "$C" = none ] || bad "the host's companion still counts for the friend's line ($C)"

# One raider, two players at the same distance
p=$(pos_of host); r=$(dc host "spawnenemies $RAIDER 1 900"); R=$(grep -oE 'ids=[0-9A-F]+' <<<"$r" | cut -d= -f2); [ -n "$R" ] || verdict VOID "no raider was made: $r"
dc host "console $R.setav health 5000" >/dev/null
rwalk vm $(awk -v p="$p" 'BEGIN { split(p, a, " "); printf "%.0f %.0f", a[1] + 130, a[2] }') 50; crouch; sleep 4
say "the raider $R (dev spawnenemies) is $(dist_xy "$(pos_of host)" "$(dc host "refinfo $R" | sed -nE 's/.* x=([-0-9.]+).* y=([-0-9.]+).*/\1 \2/p')") from the host and $(dist_xy "$(pos_of vm)" "$(dc host "refinfo $R" | sed -nE 's/.* x=([-0-9.]+).* y=([-0-9.]+).*/\1 \2/p')") from the friend"
n0=$(field "$(sn host)" reckoned)
S=$(steady level); say "with the perks: the raider's level for the friend ${S:-?}, for the host $(field "$(sn host "$R")" us) | $(sn host "$R" | grep -oE 'player=2 [^|]*')"
W=$(field "$(sn vm "$R")" word); E3=$(eye); say "the friend's game was told $W; the friend's line says '$E3'"
n1=$(field "$(sn host)" reckoned); [ "${n1:-0}" -gt "${n0:-0}" ] || bad "the raider's looks at the friend did not use the friend's numbers ($n0 to $n1)"
is_int "$S" || verdict VOID "the host's game has no level of the raider for the friend"
# The hidden shot, from the same spot: the enemy runs in the other game
if [ "$S" -le 0 ]; then
	a0=$(field "$(sn vm)" attacks); dc vm "draw on" >/dev/null; sleep 1.5; rmark vm shot; t=""
	dc vm "turnto $R 300 aim" >/dev/null; sleep 0.5; dc vm "click 120" >/dev/null; for i in 1 2 3 4 5; do t="$t|$(rhud vm)"; sleep 0.4; done; t=$(tr '|' '\n' <<<"$t" | sort -u | grep . | paste -sd/ -)
	a1=$(field "$(sn vm)" attacks); say "the hidden shot: attacks told $a0 to $a1; the friend's screen: $t"
	[ "${a1:-0}" -gt "${a0:-0}" ] || bad "the shot was not judged by the raider's own notice (or missed)"
	grep -qi 'sneak attack' <<<"$t" || bad "the friend's screen said no sneak attack"
else bad "the raider noticed the friend with every sneak perk ($S)"; fi
# The other way: a new raider at the same place, the friend without the perks
dc host "remove $R" >/dev/null; sleep 2; skilled removeperk 1; r=$(dc host "spawnenemies $RAIDER 1 900"); R=$(grep -oE 'ids=[0-9A-F]+' <<<"$r" | cut -d= -f2); dc host "console $R.setav health 5000" >/dev/null; crouch; sleep 5
U=$(steady level); say "without them, from the same spot: the raider's level for the friend ${U:-?}, for the host $(field "$(sn host "$R")" us) | $(sn host "$R" | grep -oE 'player=2 [^|]*'); the friend's line says '$(eye)'"
is_int "$U" && [ "$U" -ge $((S + 10)) ] || bad "the raider notices the friend no more without the perks (${U:-none}) than with them ($S)"
is_int "$U" && [ "$U" -gt 0 ] || say "note: the unskilled friend was not noticed either at this distance"
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "the raider noticed the friend by the friend's own sneaking, the hidden shot was a sneak attack, and the companion did not count"
