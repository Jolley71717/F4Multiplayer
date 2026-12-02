#!/bin/bash
# kickout-replayed.sh: GitHub issue 761 (0.27.0): on the way to Call to Arms, Scribe Haylen died in one player's game; the players
# loaded saves from before her death, and "the moment they click Host Game" the HUD said the Brotherhood of Steel was hostile and
# the quest failed, every time they hosted again.
# Haylen (0005DE4B) is protected: only the player can kill her (anything else knocks her down). Her death by the player's hand runs
# BoSKickOutCustomScript.OnDying (akKiller == the player): BoSKickOut 30 (20 after joining), whose script makes the Brotherhood the
# player's enemy and fails its quests. The session shares BoSKickOut and keeps its stages, and sends them to every game that loads.
#   1. Both games joined at the Cambridge police station's exterior (console coc KO_CELL, said), god mode, BoSKickOut not done in
#      either (a throwaway world: a coc from the main menu). Rhys (0005DE4C, protected too, held by the same kick-out quest) killed
#      in the host's game by console with Danse (0005DE4D) as the killer, a non-player kill (said): neither game may run the
#      kick-out for it.
#   2. The host's player kills Haylen: a pistol and rounds by console additem (said), a real walk to her, real clicks aimed at her
#      (`turnto ... aim`) until she is dead in the host's game: a player's kill, which runs the game's own kick-out there. Asserted:
#      BoSKickOut 30 done in the host's game (else VOID: the scene's kick-out didn't run).
#   3. The host's game is stopped and started again into a fresh world from before the death (console coc KO_FAR from the main
#      menu: by default the police station again, Fire Support running and Haylen alive, as a load of a save from before), and
#      hosts the same session again. The VM's game rejoins.
#   4. REPRO: YES when the host's fresh world gets BoSKickOut 20 or 30 or Fire Support (0005DDAB, Call to Arms' quest before
#      it) 355 "Quest Failed" done, or held (the "turns ... on the player" line), or the HUD's "turned on your group" line,
#      within KO_WAIT s; NO when none of these. With sQuests = story (the default) BoSKickOut itself is not shared (SILENT) but
#      the story quests its script fails are, so Fire Support 355 is what reaches the fresh world (rig, 2026-12-02).
# A first try on 2026-12-02 met Haylen dead in the host's game with no kick-out: she was fighting the VM's ferals, and their
# damage, relayed from the VM's game, took her below 0 (not the player's kill). Step 2 reads her health on every click and
# VOIDs such a death. The games are throwaway worlds (coc from the main menu); nothing of a player's save is used.
# backup.sh save before, restore after.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
KO=0016FF04; FS=0005DDAB; HAYLEN=0005DE4B; RHYS=0005DE4C; DANSE=0005DE4D
KO_CELL=${KO_CELL:-CambridgePDExt}; KO_FAR=${KO_FAR:-CambridgePDExt}; KO_WAIT=${KO_WAIT:-90}; KO_NONPLAYER=${KO_NONPLAYER:-1}
PISTOL=00004822; AMMO=0001F276
run_cap 1800
need_session
. "$RIG/assert.sh" >/dev/null 2>&1   # rig_input_ready, click_spot
HOSTID=$(grep -oE 'joinlobby/377160/\$lobby/[0-9]+' "$STAGE/rig.sh" | grep -oE '[0-9]+$' | head -1)
done_in() { dc "$1" "stages ${2:-$KO}" | sed -nE 's/.* done\([0-9]+\)=([0-9,]+|none).*/\1/p'; }
has_ko() { case ",$(done_in "$1")," in *,20,*|*,30,*) return 0;; esac; case ",$(done_in "$1" $FS)," in *,355,*) return 0;; esac; return 1; }
both() { echo "BoSKickOut '$(done_in "$1")', Fire Support '$(done_in "$1" $FS)'"; }
dead_in() { field "$(dc "$1" "combat $2")" dead; }
health() { dc "$1" "combat $2" | grep -oE 'dead=[a-z]+ hp=[-0-9.]+'; }

# 1. the scene
for w in host vm; do say "set-up: $w console coc $KO_CELL"; dc $w focus >/dev/null; dc $w "console coc $KO_CELL" >/dev/null; done
sleep 15; wait_ingame host 60; wait_ingame vm 60; dc host "god on" >/dev/null; dc vm "god on" >/dev/null; sleep 8
wait_for 30 eval 'dc vm "net status" | grep -q status=joined' || verdict VOID "the joiner left the session at the cell's load"
dh=$(done_in host); dv=$(done_in vm)
say "before: host $(both host); vm $(both vm); Haylen host $(health host $HAYLEN) vm $(health vm $HAYLEN); Rhys host $(health host $RHYS)"
[ -n "$dh" ] && [ -n "$dv" ] || verdict VOID "a game gave no answer for BoSKickOut's stages"
has_ko host || has_ko vm && verdict VOID "the kick-out is done already (host $(both host); vm $(both vm)): a world and a session from before it are needed"
[ "$(dead_in host $HAYLEN)" = false ] || verdict VOID "Haylen is not alive in the host's game ($(health host $HAYLEN))"
rmark host a; rmark vm a

if [ "$KO_NONPLAYER" = 1 ]; then
	say "non-player kill: host console $RHYS.kill $DANSE (Rhys killed with Danse as the killer)"
	dc host focus >/dev/null; dc host "console $RHYS.kill $DANSE" >/dev/null; sleep 15
	say "after it: Rhys host $(health host $RHYS) vm $(health vm $RHYS); BoSKickOut done host '$(done_in host)' vm '$(done_in vm)'"
	NONPLAYER_KO=""; has_ko host && NONPLAYER_KO="host"; has_ko vm && NONPLAYER_KO="$NONPLAYER_KO vm"
	[ -n "$NONPLAYER_KO" ] && say "NOTE: a non-player's kill ran the kick-out in:$NONPLAYER_KO"
	rsince host a | grep -E "$RHYS|QuestSync: .*$KO" | head -8 | while read -r l; do say "host: ${l:0:240}"; done
	rsince vm a | grep -E "$RHYS|QuestSync: .*$KO" | head -8 | while read -r l; do say "vm: ${l:0:240}"; done
fi

# 2. the host's player kills Haylen, real clicks
say "set-up: the host armed by console (pistol, rounds)"
dc host "console player.additem $PISTOL 1" >/dev/null; dc host "console player.additem $AMMO 300" >/dev/null; dc host "console player.equipitem $PISTOL" >/dev/null
sleep 2; dc host "draw on" >/dev/null; sleep 1
rig_input_ready host; click_spot host || verdict VOID "a click would not reach the host's game: $CLICK_SPOT"
if [ "${KO_AGGRO:-1}" = 1 ]; then
	# Twice (2026-12-02, main and the fix) Haylen, friendly and fighting the VM's ferals, died in the host's game under its
	# shots with no kick-out; the run where one real shot had hit Rhys first (the Brotherhood then fighting the player) got
	# the game's own kick-out from the same shots. KO_AGGRO=1 (default) fires that shot at Rhys first; KO_AGGRO=0 skips it.
	rwalk host $RHYS 400 >/dev/null; dc host "turnto $RHYS 200 aim" >/dev/null; sleep 0.3; dc host "click 120" >/dev/null; sleep 1.5
	say "a real shot at Rhys first: Rhys host $(health host $RHYS); Haylen's target $(dc host "combat $HAYLEN" | grep -oE 'target=[0-9A-F]+')"
fi
rwalk host $HAYLEN 300 || say "the walk to Haylen: $WALKED"
shots=""
for i in $(seq 1 40); do
	h=$(health host $HAYLEN); shots="$shots ${h#*hp=}"
	[ "$(dead_in host $HAYLEN)" = true ] && break
	dc host "turnto $HAYLEN 200 aim" | grep -q 'inPick=true' || { rwalk host $HAYLEN 250 >/dev/null; dc host "turnto $HAYLEN 200 aim" >/dev/null; }
	sleep 0.3; dc host "click 120" >/dev/null; sleep 0.9
done
say "after the host's shots ($i clicks, $(field "$(dc host 'net status')" shots) shots in all): Haylen's health click by click:$shots; now host $(health host $HAYLEN) vm $(health vm $HAYLEN)"
[ "$(dead_in host $HAYLEN)" = true ] || verdict VOID "the host's shots did not kill Haylen ($(health host $HAYLEN))"
wait_for 15 has_ko host || verdict VOID "Haylen died in the host's game and its kick-out didn't run there ($(both host)): not the player's kill (the VM's relayed blows?)"
sleep 5
say "the host's own kick-out ran: host $(both host); the VM's game: $(both vm)"
rsince host a | grep -E "QuestSync: .*($KO|$FS)|turned on your group" | head -6 | while read -r l; do say "host: ${l:0:240}"; done
rsince vm a | grep -E "QuestSync: .*($KO|$FS)|turned on your group" | head -6 | while read -r l; do say "vm: ${l:0:240}"; done
sleep 20   # the server's session file written

# 3. the host's game restarts into a world from before the death and hosts again
SESSION_FILE=$(grep -oE "its session is kept in [^ ]+\.session" "$HOST_F4SE/F4Multiplayer.log" | tail -1 | awk '{print $NF}')
say "the host's game is stopped (a quit to the desktop) and started again; its session file: ${SESSION_FILE:-unknown}"
rkeep host before-restart
powershell -NoProfile -Command "Get-Process Fallout4 -ErrorAction SilentlyContinue | Stop-Process -Force -Confirm:\$false" >/dev/null 2>&1; sleep 6
t0=$(date +%s)
powershell -NoProfile -Command "Start-Process -FilePath '$(cygpath -w "$HOST_GAME")\\f4se_loader.exe' -WorkingDirectory '$(cygpath -w "$HOST_GAME")'"
ok=""; for i in $(seq 1 90); do sleep 2; [ "$(stat -c %Y "$HOST_F4SE/F4Multiplayer.log" 2>/dev/null || echo 0)" -ge "$t0" ] && grep -q 'Game data ready' "$HOST_F4SE/F4Multiplayer.log" && { ok=1; break; }; done
[ -n "$ok" ] || verdict VOID "the host's game reached no main menu in 180 s"
for i in $(seq 1 30); do dc host status | grep -q '^ingame=' && break; sleep 2; done
say "set-up: the restarted host console coc $KO_FAR from its main menu (a fresh world from before Haylen's death)"
dc host focus >/dev/null; sleep 1; dc host "console coc $KO_FAR" >/dev/null
for i in $(seq 1 60); do dc host focus >/dev/null; dc host status | grep -q 'ingame=true' && break; sleep 2; done
dc host "god on" >/dev/null; rmark host b; sleep 3
say "the restarted host's world: $(both host); Haylen $(health host $HAYLEN); net $(dc host 'net status' | grep -oE 'status=[a-z]+' | head -1)"
if [ -n "$HOSTID" ]; then
	lobby=$(dc host "net status" | grep -o 'lobby=[0-9]*' | cut -d= -f2)
	[ -n "$lobby" ] && vmssh "& C:\F4MP\in-vm-run.ps1 -Name \"F4MP-Join-\$(Get-Date -Format HHmmss)\" -Exe 'C:\Program Files (x86)\Steam\steam.exe' -Arguments 'steam://joinlobby/377160/$lobby/$HOSTID'" >/dev/null
	wait_for 90 eval 'dc vm "net status" | grep -q status=joined' && say "the joiner rejoined" || say "the joiner did not rejoin ($(dc vm 'net status' | grep -oE 'status=[a-z]+' | head -1)): the host's own load is what is tested"
fi

# 4. what the fresh world got from the session
_landed() { has_ko host || rsince host b | grep -qE "QuestSync: .*$KO.* stage (20|30) turns|turned on your group"; }
wait_for "$KO_WAIT" _landed; sleep 5
hud=$(rhud host)
rsince host b > "$REPRO_OUT/after-restart-host.log"
grep -E "QuestSync: .*($KO|$FS)|kick-out|turned on your group" "$REPRO_OUT/after-restart-host.log" | head -12 | while read -r l; do say "host after: ${l:0:260}"; done
say "after the restart: host $(both host); vm $(both vm); Haylen $(health host $HAYLEN); HUD '$hud'"
if has_ko host; then verdict YES "the host's fresh world, from before Haylen's death, got the kick-out from the session: $(both host)"; fi
if grep -qE "QuestSync: .*$KO.* stage (20|30) turns|turned on your group" "$REPRO_OUT/after-restart-host.log"; then verdict YES "the host's fresh world holds the session's kick-out (the hold line), not yet set"; fi
verdict NO "the host's fresh world has no kick-out after ${KO_WAIT} s ($(both host); Haylen $(health host $HAYLEN))"
