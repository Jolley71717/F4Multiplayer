#!/bin/bash
# companion-aim.sh [seconds]: a companion's gun in the friend's game points where it points in the game that runs her (PR #1267).
# CLAIM    An NPC that shoots to its side aims to its side in the other game too: ownerTurn there is the turn of her aim from her body here.
# SCENE    Set-up by the console, said so: Piper the host's companion with a combat shotgun, enemies placed round the host's player. The fight is her own AI's.
# RESULT   Pairs of dev `aim` readings, the friend's between two of the host's; the friend's screen filmed, her tracers to be judged by eye.
# REPRO: NO the friend's turn lies between the host's two (SLACK degrees off at most) in nine of ten pairs, some of them turned (exit 0).
#        YES it does not (exit 1). VOID no fight, or she never aimed to a side (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 600; need_session; PIPER=00002F1F; GUN=0014831C; RAIDER=${RAIDER:-001AE38D}; N=${1:-90}; SLACK=${SLACK:-15}; TURNED=${TURNED:-15}
turn_of() { awk '{ for (i = 1; i <= NF; i++) { split($i, p, "="); v[p[1]] = p[2] } if (v["aimHeading"] == "") exit; d = v["aimHeading"] - v["angleZ"]; while (d > 180) d -= 360; while (d < -180) d += 360; printf "%.0f", d }' <<<"$1"; }
place() { dc host "spawnenemies $RAIDER $1 ${2:-700}" | cut -c1-120; }
for w in host vm; do dc $w "god on" >/dev/null; done
dc host "console $PIPER.enable" >/dev/null; dc host "console $PIPER.moveto player" >/dev/null; sleep 4
dc host "console cqf Followers \"FollowersScript.SetCompanion\" $PIPER 1 1 1" >/dev/null
wait_for 20 eval '[ "$(field "$(dc host companions)" ours)" = true ]' || verdict VOID "Piper is not the host's companion"
wait_for 40 eval 'dc vm "mirror $PIPER" | grep -q "mirror=true loaded=true"' || verdict VOID "the friend's game does not mirror Piper"
dc host "console $PIPER.additem $GUN 1" >/dev/null; dc host "console $PIPER.additem 0001F673 300" >/dev/null; dc host "console $PIPER.equipitem $GUN" >/dev/null; dc host "console $PIPER.setessential 1" >/dev/null; sleep 3
place 3; sleep 3; say "Piper: $(dc host "combat $PIPER")"
dc vm "turnto $PIPER 300 aim" >/dev/null; bash "$STAGE/film/vmrec.sh" 60 >/dev/null 2>&1
: > "$REPRO_OUT/aim.tsv"; ok=0; off=0; side=0
for i in $(seq 1 "$N"); do
	a=$(dc host "aim $PIPER"); f=$(dc vm "aim $PIPER"); b=$(dc host "aim $PIPER")
	ha=$(turn_of "$a"); hb=$(turn_of "$b"); v=$(grep -oE 'ownerTurn=-?[0-9]+' <<<"$f" | cut -d= -f2); printf '%s\t%s\t%s\t%s\t%s\n' "$(date +%T)" "${ha:-none}" "${v:-none}" "${hb:-none}" "$(grep -oE 'bAimActive=[a-z]+' <<<"$a")" >> "$REPRO_OUT/aim.tsv"
	if [ -n "$ha" ] && [ -n "$hb" ] && [ -n "$v" ]; then
		r=$(awk -v a="$ha" -v b="$hb" -v v="$v" -v s="$SLACK" 'function w(x) { while (x > 180) x -= 360; while (x < -180) x += 360; return x } BEGIN { d = w(b - a); e = w(v - a); lo = (d < 0 ? d : 0) - s; hi = (d > 0 ? d : 0) + s; print (e >= lo && e <= hi) ? "ok" : "off" }')
		[ $r = ok ] && ok=$((ok + 1)) || { off=$((off + 1)); say "pair $i: the host's turn $ha then $hb, the friend's $v"; }
		[ "${ha#-}" -ge "$TURNED" ] && [ "${hb#-}" -ge "$TURNED" ] && side=$((side + 1))
	fi
	[ $((i % 6)) = 0 ] && { dc vm "turnto $PIPER 300 aim" >/dev/null; grep -q 'inCombat=true' <<<"$(dc host "combat $PIPER")" || { [ $i -lt $((N - 15)) ] && place 2; }; }
done
for i in $(seq 1 25); do scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/rec.mp4" "$REPRO_OUT/companion.mp4" 2>/dev/null; ffprobe -v error "$REPRO_OUT/companion.mp4" >/dev/null 2>&1 && break; sleep 2; done
say "$ok pairs agree, $off do not, $side with her aim $TURNED degrees or more to a side; all in aim.tsv, the film in companion.mp4"
[ $((ok + off)) -ge 20 ] && [ $side -ge 5 ] || verdict VOID "too few readings of her aiming, or none to a side"
[ $((off * 10)) -le $((ok + off)) ] && verdict NO "the friend's copy aims where she does"
verdict YES "$off of $((ok + off)) pairs differ by more than $SLACK degrees"
