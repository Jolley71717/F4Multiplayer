#!/bin/bash
# overboss-reload.sh: both players save and load during Overboss Colter's fight, then he dies in the game that runs him (issue 586).
# CLAIM    He is dead in both games after that, and stays dead when the game that had the copy loads its save from before his death.
# SCENE    Both in the arena, the fight on. Set-up by the console, said so: the host's save and load (its PC is mostly locked: no key), the shield
#          put down and the last blow. The friend saves and loads by its own F5 and F9.
# LEAVES   One save each. The host's has a name as the game itself gives, number 9001, to be moved aside; the friend's is the VM's quick save.
# REPRO: NO he is dead in both, twice (exit 0). YES he lives in one (exit 1). VOID no fight, or no save or load (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 600; need_session; P=${P:-04}; B=${P}00A52F; BAD=""; HOSTSAVE=Save9001_00000000M_Gauntlet_000001_$(date +%Y%m%d%H%M%S)_2_2
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
id_of() { dc $1 'net status' | grep -oE ' id=[0-9]+' | head -1 | cut -d= -f2; }
runs() { local o; o=$(field "$(dc host "refinfo $B")" owner); [ -n "$o" ] || o=$(field "$(dc vm "refinfo $B")" owner); [ "$o" = "$(id_of host)" ] && { R=host; C=vm; return 0; }; [ "$o" = "$(id_of vm)" ] && { R=vm; C=host; return 0; }; R=""; return 1; }
isdown() { dc $1 "av $B ${P}00A469" | grep -qE '^(1|0\.[0-9]*[1-9])'; }
isup() { dc $1 "av $B ${P}00A469" | grep -qE '^0(\.0+)?$'; }
dead() { dc $1 "combat $B" | grep -q 'dead=true'; }
now() { local w; for w in host vm; do say "  $w: $(dc $w "combat $B" | cut -c1-150) | shield $(dc $w "av $B ${P}00A469")"; done; }
load_of() { # load_of <host|vm>
	if [ $1 = vm ]; then rquickload vm; else rmark host load; dc host "console load $HOSTSAVE" >/dev/null; wait_for 25 eval 'rsince host load | grep -q "\] Save: loading"' && sleep 10 && wait_ingame host 90; fi
	wait_for 60 eval "dc $1 'net status' | grep -q status=joined"
}
runs || verdict VOID "nobody runs him"; say "before: he is run by the $R's game"; dead $R && verdict VOID "he is dead already"
rmark host save; dc host "console save $HOSTSAVE" >/dev/null; wait_for 25 eval 'rsince host save | grep -qE "Save: .* (written|begins)"' || verdict VOID "the host made no save"
rquicksave vm || verdict VOID "the friend's F5 made no save"; sleep 3
for w in host vm; do load_of $w || verdict VOID "$w did not load its save and come back into the session"; say "$w loaded its save and is back"; done
sleep 10; wait_for 40 runs || verdict VOID "nobody runs him after the loads"; say "after the loads: he is run by the $R's game"; now
for w in host vm; do dead $w && bad "he is dead in the $w's game after the loads, before the last blow"; done
wait_for 90 eval 'isup $R && isup $C' && say "his shield is up in both" || say "note: his shield was not up in both within 90 s"
dc $R "console cqf DLC04MQ01Gauntlet \"DLC04:DLC04MQ01GauntletQuestScript.SetRaiderOverbossResistanceMult\" 1" >/dev/null
for i in $(seq 1 20); do isdown $R && break; done; dc $R "console $B.kill" >/dev/null; say "the last blow in the $R's game; the copy's shield then: $(dc $C "av $B ${P}00A469")"
for w in host vm; do wait_for 40 dead $w && say "dead in the $w's game" || bad "he lives in the $w's game"; done; now
D=$C; load_of $D || verdict VOID "the $D did not load again"; say "the $D loaded its save from before his death"; sleep 5
wait_for 60 dead $D && say "dead in the $D's game after that load too" || bad "he lives in the $D's game after its load"; sleep 10; now; for w in host vm; do dead $w || bad "he lives in the $w's game at the end"; done
[ -z "$BAD" ] || verdict YES "$BAD"; verdict NO "he is dead in both games after the loads"
