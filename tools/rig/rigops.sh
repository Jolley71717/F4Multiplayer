#!/bin/bash
# rigops.sh: put a build on both rig machines, start and stop the games, join them, and read the DLL's hashes. What a
# scripted run (runplan.sh) does before its steps and after them. Source it, or run it:
#
#   rigops.sh stop                 stop both games (taskkill on the host, Stop-Process on the VM) and wait until they're gone
#   rigops.sh install <dll> [pdb]  (a locked build only, below) stop both games, copy the DLL (and the PDB) into Data/F4SE/Plugins on both, check sha256
#   rigops.sh installdir <dir>     the same for an extracted release zip: <dir>/F4SE/Plugins and <dir>/Interface, every file
#                                  but an .ini (the player's F4Multiplayer.ini lives in Plugins: backup.sh puts it back)
#   rigops.sh hashes               the DLL's sha256 on both machines
#   rigops.sh start                start both games, wait for the host's "Game data ready", the tunnel, both dev channels
#   rigops.sh join [cell]          both games into a cell (default SanctuaryExt) with god mode on and real input checked,
#                                  then the VM joins the host's lobby through Steam
#   rigops.sh restartvm [cell]     the VM's game quit and started again, into a cell (a fresh world), and joined again
#
# Nothing here takes the rig: the caller holds rig.lock (rigq.sh take, guard.sh) and has backed up the ini and the session
# files (backup.sh save). Every copy is checked by sha256 on the machine it went to; a mismatch is exit 1, said.
#
# What may go on the rig: only a DLL (and PDB) this repository's own GitHub builds made, never a file from anywhere else.
# install and installdir refuse a file whose sha256 is in neither lock:
#   $STAGE/builds/dll.lock     a build.yml run's DLL and PDB, written by runplan.sh only once the downloaded files have the
#                              hashes that run printed in its own log ("BUILD-HASH", build.yml)
#   tools/rig/releases.lock    a release's zip, DLL and PDB, reviewed like any change; runplan.sh also checks the zip against
#                              GitHub's own digest of the release asset
# A second plugin beside F4Multiplayer (runplan.sh --extra, extra.sh) is held to the same rule: a build.yml run of a pull
# request the same owner opened in a repository $STAGE/extra-builds.conf names, its hashes as that run printed them, in dll.lock.
# The joiner's Steam link needs the host's Steam id: HOST_STEAMID64 in the stage's rig.conf (never in the repository).
# VM_STEAM in rig.conf overrides where Steam is on the VM.
# VM_JOIN=dev in rig.conf: the joiner enters the lobby by its game's own dev command (steam join <lobby>), so its Steam client is sent no
# link and HOST_STEAMID64 isn't needed. The game then does what it does for a link or an invite (Steam.cpp JoinLobby).
[ -n "$RIG" ] || . "$(dirname "${BASH_SOURCE[0]}")/env.sh"
VM_STEAM=${VM_STEAM:-C:\\Program Files (x86)\\Steam\\steam.exe}
VM_SCRIPTS=${VM_SCRIPTS:-C:\\F4MP}
HOST_PLUGINS="$HOST_GAME/Data/F4SE/Plugins"; VM_PLUGINS="$VM_GAME/Data/F4SE/Plugins"
HOST_INI="$HOST_PLUGINS/F4Multiplayer.ini"   # as backup.sh's

ops_say() { echo "rigops: $*"; }
declare -F field >/dev/null || field() { grep -oE "(^|[] [(;|,:])$2=[^] ;|,)]*" <<<"$1" | head -1 | sed 's/^[^=]*=//'; }   # as assert.sh's
# _menus_clear <who>: no menu open but the HUD's and the cursor's ("open=Name:...,Name:..." in `menus`)
_menus_clear() { local o; o=$(dc "$1" menus | grep -oE 'open=[^ ]*' | sed 's/^open=//'); [ -z "$(tr ',' '\n' <<<"$o" | cut -d: -f1 | grep -vxE 'HUDMenu|F4MPTalkHud|F4MPPingHud|F4MPDevHud|CursorMenu|')" ]; }
sha_host() { sha256sum "$1" 2>/dev/null | cut -d' ' -f1; }
# sha_vm <path on the VM>: lower case, empty when the file isn't there or ssh gave no answer
sha_vm() { vmssh "\$p = '$1'; if (Test-Path -LiteralPath \$p) { (Get-FileHash -Algorithm SHA256 -LiteralPath \$p).Hash.ToLower() }" | tail -1 | tr -d ' '; }
_vm_win() { printf '%s' "${1//\//\\}"; }   # a VM path in Windows form, for PowerShell
DLL_LOCK="$STAGE/builds/dll.lock"; REL_LOCK="$RIG/releases.lock"
# locked <file>: its sha256 is a build of ours (dll.lock: "<sha256> <dll|pdb> run=... commit=... pr=... <time>") or a
# release's (releases.lock: "<version> zip=<sha256> dll=<sha256> pdb=<sha256>")
locked() {
	local h; h=$(sha_host "$1"); [[ $h =~ ^[0-9a-f]{64}$ ]] || return 1
	# tr: a checkout may give the locks CRLF line ends
	tr -d '\r' < "$DLL_LOCK" 2>/dev/null | grep -qE "^$h " || tr -d '\r' < "$REL_LOCK" 2>/dev/null | grep -vE '^[[:blank:]]*#' | grep -qE "=$h( |$)"
}
_refuse_unlocked() { locked "$1" && return 0; ops_say "REFUSED $1: its sha256 $(sha_host "$1") is no build of ours (in neither $DLL_LOCK nor $REL_LOCK)"; return 1; }

ops_stop() {
	local i h v
	taskkill //IM Fallout4.exe //F >/dev/null 2>&1; taskkill //IM f4se_loader.exe //F >/dev/null 2>&1
	vmssh 'Stop-Process -Name Fallout4,f4se_loader -Force -ErrorAction SilentlyContinue' >/dev/null
	for i in $(seq 1 30); do
		h=$(tasklist //FI "IMAGENAME eq Fallout4.exe" 2>/dev/null | grep -c Fallout4.exe)
		v=$(vmssh 'if (Get-Process Fallout4 -ErrorAction SilentlyContinue) { "up" } else { "down" }')
		[ "$h" = 0 ] && [ "$v" = down ] && { sleep 4; ops_say "games stopped"; return 0; }
		sleep 1
	done
	ops_say "the games did not stop (host Fallout4.exe x$h, VM $v)"; return 1
}

# _put <local file> <file name in the plugin folder, or a path under Data> : to both machines, 5 tries for the VM; checks sha256
_put() {
	local src=$1 rel=$2 want h v i
	want=$(sha_host "$src"); [ -n "$want" ] || { ops_say "no such file: $src"; return 1; }
	mkdir -p "$(dirname "$HOST_GAME/Data/$rel")"; cp -f "$src" "$HOST_GAME/Data/$rel" || { ops_say "copy to the host failed: $rel"; return 1; }
	vmssh "New-Item -ItemType Directory -Force -Path '$(_vm_win "$(dirname "$VM_GAME/Data/$rel")")' | Out-Null" >/dev/null   # a folder the release has and the VM not yet
	for i in 1 2 3 4 5; do scp -q -i "$VM_KEY" -o LogLevel=ERROR -o ConnectTimeout=20 "$src" "$VM_SSH:$VM_GAME/Data/$rel" 2>/dev/null && break; sleep 3; done
	h=$(sha_host "$HOST_GAME/Data/$rel"); v=$(sha_vm "$(_vm_win "$VM_GAME/Data/$rel")")
	if [ "$h" = "$want" ] && [ "$v" = "$want" ]; then return 0; fi
	ops_say "HASH MISMATCH $rel: want $want host ${h:-none} vm ${v:-none}"; return 1
}
ops_install() {  # ops_install <dll> [pdb]
	_refuse_unlocked "$1" || return 1; [ -z "$2" ] || _refuse_unlocked "$2" || return 1
	local bad=0; ops_stop || return 1
	_put "$1" F4SE/Plugins/F4Multiplayer.dll || bad=1
	[ -n "$2" ] && { _put "$2" F4SE/Plugins/F4Multiplayer.pdb || bad=1; }
	ops_hashes
	[ $bad = 0 ] && ops_say "installed on both (want $(sha_host "$1"))"; return $bad
}
ops_installdir() {  # ops_installdir <extracted zip>: the zip's DLL decides what is wanted
	local d=$1 f rel bad=0 n=0
	[ -f "$d/F4SE/Plugins/F4Multiplayer.dll" ] || { ops_say "$d has no F4SE/Plugins/F4Multiplayer.dll"; return 1; }
	_refuse_unlocked "$d/F4SE/Plugins/F4Multiplayer.dll" || return 1   # a release's, in releases.lock
	ops_stop || return 1
	while IFS= read -r f <&3; do   # fd 3: the ssh in _put reads stdin, which took the rest of the list (0.29.10 was never put back, 2026-12-12)
		rel=${f#"$d"/}; case "$rel" in *.ini) continue;; esac
		_put "$f" "$rel" || bad=1; n=$((n + 1))
	done 3< <(find "$d/F4SE/Plugins" "$d/Interface" -type f 2>/dev/null)
	ops_hashes
	[ $bad = 0 ] && ops_say "installed $n files on both (DLL $(sha_host "$d/F4SE/Plugins/F4Multiplayer.dll"))"; return $bad
}
ops_hashes() { echo "host $(sha_host "$HOST_PLUGINS/F4Multiplayer.dll")"; echo "vm   $(sha_vm "$(_vm_win "$VM_PLUGINS/F4Multiplayer.dll")")"; }

# The VM's game is started from the folder C:\F4MP\game-path.txt names; everything else here goes by VM_GAME. Two folders (a second
# game version beside the first) and only one of them changed: the plugin would go into one game and the other would run.
ops_vm_folder() {
	local at want; want=$(_vm_win "$VM_GAME")
	at=$(vmssh "Get-Content C:\\F4MP\\game-path.txt -ErrorAction SilentlyContinue | Select-Object -First 1" | tr -d '\r\n'); at=${at%\\}
	[ -n "$at" ] || { ops_say "the VM did not say which folder its game starts from (C:\\F4MP\\game-path.txt)"; return 1; }
	[ "${at,,}" = "${want,,}" ] && return 0
	ops_say "the VM starts its game from $at, but VM_GAME is $want: make them the same"; return 1
}

ops_start() {
	ops_vm_folder || return 1
	local t0 i lg="$HOST_F4SE/F4Multiplayer.log" g
	t0=$(date +%s); g=$(cygpath -w "$HOST_GAME" 2>/dev/null || echo "$HOST_GAME")
	powershell -NoProfile -Command "Start-Process -FilePath '$g\\f4se_loader.exe' -WorkingDirectory '$g'" || { ops_say "the host's game did not start"; return 1; }
	vmssh "powershell -NoProfile -ExecutionPolicy Bypass -File $VM_SCRIPTS\\in-vm-3-game.ps1 -WaitSeconds 150" > "${OPS_OUT:-/dev/null}" &
	_ops_both_up "$lg" "$t0" || return 1
	# The game's own autosaves off at once, before the join's travel (a travel autosaves): a setini lasts as long as the process
	rig_autosave_off both || { ops_say "the game's own autosaves could not be turned off (above)"; return 1; }
}
# _ops_both_up <host log> <start time>: the host's game has said 'Game data ready' since then, the VM's start script is done, and
# both dev channels answer
_ops_both_up() {
	local i
	for i in $(seq 1 90); do
		[ "$(stat -c %Y "$1" 2>/dev/null || echo 0)" -ge "$2" ] && grep -q 'Game data ready' "$1" 2>/dev/null && break
		sleep 2
	done
	grep -q 'Game data ready' "$1" 2>/dev/null || { ops_say "the host's game never said 'Game data ready' (180 s)"; return 1; }
	wait
	vm_token_fetch >/dev/null 2>&1; tunnel_restart >/dev/null 2>&1 || tunnel
	for i in $(seq 1 60); do
		[ -n "$(dc host status)" ] && [ -n "$(dc vm status)" ] && { ops_say "both games answer: host $(dc host status | cut -c1-80) | vm $(dc vm status | cut -c1-80)"; return 0; }
		sleep 2
	done
	ops_say "a game's dev channel never answered (host '$(dc host status)', vm '$(dc vm status)')"; return 1
}

# _front <who>: its window in front (real keys go to the window in front)
_front() { local i; for i in 1 2 3 4 5; do dc "$1" focus | grep -q 'front=yes' && return 0; sleep 1; done; return 1; }
# _moves <who>: a real W then S moves the player at least 20 units (a fresh game comes up with dead input about one time in three)
_moves() {
	local try i a b d
	for try in 1 2; do
		for i in $(seq 1 15); do _menus_clear "$1" && break; sleep 1; done
		_front "$1"; a=$(dc "$1" pos); dc "$1" "key 0x57 800" >/dev/null; sleep 1.2; b=$(dc "$1" pos); dc "$1" "key 0x53 800" >/dev/null; sleep 1
		d=$(awk -v a="$(field "$a" x) $(field "$a" y)" -v b="$(field "$b" x) $(field "$b" y)" 'BEGIN{split(a,p," "); split(b,q," "); if (p[1]=="" || q[1]=="") {print 0; exit} printf "%d", sqrt((q[1]-p[1])^2+(q[2]-p[2])^2)}')
		[ "${d:-0}" -ge 20 ] && return 0
	done
	return 1
}
_wait_front_ingame() {  # in the game within 120 s, its window brought to the front all through the load (a load in the back can stall)
	local i; for i in $(seq 1 60); do dc "$1" focus >/dev/null; dc "$1" status | grep -q 'ingame=true' && return 0; sleep 2; done; return 1
}
_load() {  # _load <who> <cell>: coc, in the game, god on, real input moves the player
	_front "$1" || return 1
	dc "$1" "console coc $2" >/dev/null
	_wait_front_ingame "$1" || return 1
	_front "$1"; dc "$1" "god on" >/dev/null
	_moves "$1"
}
_restart_one() {  # one game again, after dead input
	if [ "$1" = host ]; then taskkill //IM Fallout4.exe //F >/dev/null 2>&1; sleep 4
		local g; g=$(cygpath -w "$HOST_GAME" 2>/dev/null || echo "$HOST_GAME")
		powershell -NoProfile -Command "Start-Process -FilePath '$g\\f4se_loader.exe' -WorkingDirectory '$g'"
	else vmssh 'Stop-Process -Name Fallout4 -Force -ErrorAction SilentlyContinue' >/dev/null; sleep 4
		vmssh "powershell -NoProfile -ExecutionPolicy Bypass -File $VM_SCRIPTS\\in-vm-3-game.ps1 -WaitSeconds 150" >/dev/null; tunnel_restart >/dev/null 2>&1
	fi
	local i; for i in $(seq 1 90); do dc "$1" status | grep -q . && break; sleep 2; done
	rig_autosave_off "$1"   # the game's own autosaves off in the game just started (fails when it never answered)
}
ops_vm_join() {  # the VM joins the host's lobby by Steam; tried twice: Steam sometimes answers one entry with a plain error (response 5)
	_vm_join_once || { ops_say "asking Steam once more"; sleep 5; _vm_join_once; }
}
_vm_join_once() {  # waits for status=joined
	local lobby i
	[ "$VM_JOIN" = dev ] || [ -n "$HOST_STEAMID64" ] || { ops_say "HOST_STEAMID64 is not set in rig.conf: the VM can't be sent the host's lobby"; return 1; }
	lobby=$(field "$(dc host 'net status')" lobby); [ -n "$lobby" ] || { ops_say "the host's net status has no lobby="; return 1; }
	if [ "$VM_JOIN" = dev ]; then dc vm "steam join $lobby" >/dev/null
	else vmssh "powershell -NoProfile -ExecutionPolicy Bypass -File $VM_SCRIPTS\\in-vm-run.ps1 -Name F4MP-Join-$(date +%H%M%S) -Exe '$VM_STEAM' -Arguments steam://joinlobby/377160/$lobby/$HOST_STEAMID64" >/dev/null
	fi
	for i in $(seq 1 20); do dc vm 'net status' | grep -q 'status=joined' && { ops_say "the VM joined"; return 0; }; sleep 3; done
	ops_say "the VM did not join (its net status: $(dc vm 'net status' | cut -c1-120))"; return 1
}
_load_moving() {  # _load_moving <who> <cell>: _load, its game started again after dead input, up to 5 starts
	local n
	for n in 1 2 3 4 5; do
		_load "$1" "$2" && { ops_say "$1 in $2, god on, moves on a real key"; return 0; }
		[ $n = 5 ] && { ops_say "$1 never came up with working input after 5 starts"; return 1; }
		ops_say "$1: no movement on a real key (try $n); its game again"; _restart_one "$1" || return 1
	done
}
ops_join() {  # ops_join [cell]: both worlds load at the same time (two machines), then the VM joins
	local cell=${1:-SanctuaryExt} vm_load host_bad=0 vm_bad=0
	_load_moving vm "$cell" & vm_load=$!
	_load_moving host "$cell" || host_bad=1
	wait "$vm_load" || vm_bad=1
	[ $host_bad = 0 ] && [ $vm_bad = 0 ] || return 1
	ops_vm_join
}

# ops_restart_vm [cell]: the VM's game quit to the desktop and started again (its autosaves off), into a cell by coc from its
# main menu (a fresh world, as a friend's game that starts again and joins), and joined to the host's lobby again. For a plan's
# `run rigops.sh restartvm <cell>`; the `need vm 'net status' 'status=joined'` after it says whether it worked. A start whose
# input is dead is started again, as for ops_join (_load_moving).
ops_restart_vm() {
	local cell=${1:-SanctuaryExt}
	_restart_one vm || { ops_say "vm: its game did not answer after the restart"; return 1; }
	_load_moving vm "$cell" || return 1
	ops_say "vm in $cell again, a fresh world"
	ops_vm_join
}

if [ "${BASH_SOURCE[0]}" = "$0" ]; then
	case "$1" in
	stop) ops_stop;; install) shift; ops_install "$@";; installdir) ops_installdir "$2";; hashes) ops_hashes;;
	start) ops_start;; join) ops_join "$2";; restartvm) ops_restart_vm "$2";;
	*) sed -n '2,20p' "$0"; exit 2;;
	esac
fi
