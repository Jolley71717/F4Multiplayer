#!/bin/bash
# recruit-seen.sh <who recruits: host|friend>: Sheffield sent to a settlement by one player. Reported: the friend still sees him in
# Diamond City wanting his Nuka-Cola, and at the settlement the player who sent him says "come to work for me" each time.
# He says that line while WorkshopNPCFaction (000337F3) does not hold him and his quest's 100 is done (INFO 0005E1E7's conditions).
# Read in both games before, after, and once each player has been where he was and where he went: the faction, the
# quest's stage, his place, and who runs him. The recruiting is his scene's own script call with the settlement named (the menu's
# answer), and his quest's 100 is set by console in the recruiter's game: both said so.
# Exit 0: he is a settler in both games and in one place, 1: not, 2: VOID.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 900
case "${1:-host}" in host) R=host ;; friend) R=vm ;; *) echo "recruit-seen.sh host|friend"; exit 2 ;; esac
O=$(other_game "$R"); HIM=00002F07; QUEST=000502AC; FACTION=000337F3; BENCH=000250FE
WRONG=""
void() { say "RECRUIT: $1 VOID"; exit 2; }
settler() { dc "$1" "infaction $HIM $FACTION" | grep -q ': true$'; }
beside() { dc $R "refinfo $HIM" | grep -q " 3d=true"; }
look() {   # <when>
	local w i
	for w in host vm; do
		i=$(dc $w "refinfo $HIM")
		say "RECRUIT: $1, $w: settler=$(settler $w && echo yes || echo no) stages $(dc $w "stages $QUEST" | grep -oE 'done\([0-9]+\)=[0-9,]*') at $(field "$i" x) $(field "$i" y) cell=$(field "$i" cell) 3d=$(field "$i" 3d) owner=$(field "$i" owner)"
	done
}
need_session
for w in host vm; do dc $w "god on" >/dev/null; done
look "before"
dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; [ $R = vm ] && dc vm "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null
sleep 3
dc $R "console startquest $QUEST" >/dev/null; sleep 2; dc $R "console setstage $QUEST 100" >/dev/null; sleep 3
ID=$(field "$(dc $R "scriptvars $BENCH WorkshopScript WorkshopID")" WorkshopID); is_int "$ID" || void "the settlement has no number: $(dc $R "scriptvars $BENCH WorkshopScript WorkshopID" | cut -c1-160)"
# Beside the player first: he is far off in an unloaded cell, and the script call does nothing for him there.
dc $R "console $HIM.moveto player" >/dev/null; wait_for 30 beside || void "he did not come to the recruiter: $(dc $R "refinfo $HIM" | cut -c1-160)"
dc $R "console cqf WorkshopParent \"WorkshopParentScript.AddPermanentActorToWorkshopPUBLIC\" $HIM $ID 1" >/dev/null
wait_for 30 settler $R || say "RECRUIT: he is no settler in the $R's own game 30 s after"
look "sent to settlement $ID"
sleep 20
look "with both players at the settlement"
settler $R || WRONG="$WRONG not a settler for the player who sent him;"
settler $O || WRONG="$WRONG not a settler in the other game;"
[ -z "$WRONG" ] || { say "RECRUIT: WRONG:$WRONG"; exit 1; }
say "RECRUIT: RIGHT: a settler in both games"; exit 0
