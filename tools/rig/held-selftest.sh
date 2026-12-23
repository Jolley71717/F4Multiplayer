#!/bin/bash
# held-selftest.sh: runplan.sh itself, run from start to end with a bot and a changed ini, and stopped in every way a run can end
# (part of `runplan.sh selftest`; about three minutes, Windows only). No game, no VM and no GitHub: it runs in a copy of tools/rig
# in a temp folder, where the last file runplan.sh reads (rigops.sh) gives stand-ins for all that would touch one. The bots are a
# small program made here that takes the bot's place under its name, F4MPBot.exe.
# Each run must leave no bot of its own running, an ini that is the same byte for byte, and alone a second F4MPBot.exe that
# somebody else started.
SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
command -v powershell > /dev/null && command -v cygpath > /dev/null || { echo "held selftest: skipped (Windows only)"; echo "held selftest: 0 ok, 0 bad"; exit 0; }
. "$SRC/held.sh"
T=$(mktemp -d); ok=0; bad=0; PID=""; OTHER="$T/other"
R="$T/repo/tools/rig"; S="$T/stage"; G="$T/game"; INI="$G/Data/F4SE/Plugins/F4Multiplayer.ini"; B="$T/build"
mkdir -p "$R/plans" "$R/repro" "$S/releases/9.9.9" "$S/checks" "$S/builds" "$T/bin" "$G/Data/F4SE/Plugins" "$T/f4se" "$B" "$OTHER"
end() {   # a run still going is stopped before its folder goes, or its bot would be left with nobody who knows it
	local d; [ -z "$PID" ] || { kill "$PID" 2>/dev/null; wait "$PID" 2>/dev/null; }
	for d in "$T"/run-*/held "$OTHER"; do [ -d "$d" ] && held_bots_stop "$d"; done
	rm -rf "${T:?}"
}
trap end EXIT; trap "exit 130" INT TERM HUP
t() { if [ "$2" = "$3" ]; then ok=$((ok + 1)); else bad=$((bad + 1)); echo "held selftest BAD: $1: got '$2', want '$3'"; fi; }

# ---- the stand-ins ------------------------------------------------------------------------------------------------------------------
cp "$SRC"/*.sh "$SRC"/*.awk "$R/"; mkdir -p "$T/repo/bot"; cp "$SRC/../../bot/main.cpp" "$T/repo/bot/"   # its flags are read from there
# the bot: says its flags, is welcomed once it was let in (the file `in` beside it), and ends by itself with --shoot DEAD
cat > "$T/bot.cs" <<'CS'
using System; using System.IO; using System.Threading;
public class P { public static int Main(string[] a) {
	string line = string.Join(" ", a); Console.WriteLine("flags: " + line);
	string dir = AppDomain.CurrentDomain.BaseDirectory;
	while (!File.Exists(Path.Combine(dir, "in"))) Thread.Sleep(200);
	Console.WriteLine("welcomed as player 3 in session 1");
	if (line.Contains("--shoot DEAD")) { Thread.Sleep(1500); Console.WriteLine("disconnected"); return 4; }
	Thread.Sleep(600000); return 0; } }
CS
_ps "Add-Type -Path $(_psq "$(cygpath -w "$T/bot.cs")") -OutputAssembly $(_psq "$(cygpath -w "$B/F4MPBot.exe")") -OutputType ConsoleApplication" > /dev/null
[ -f "$B/F4MPBot.exe" ] || { echo "held selftest BAD: the stand-in bot could not be made"; echo "held selftest: 0 ok, 1 bad"; exit 1; }
sha() { sha256sum < "$1" | cut -c1-64; }
echo tested > "$B/F4Multiplayer.dll"; echo tested-pdb > "$B/F4Multiplayer.pdb"
build_txt() { printf 'F4Multiplayer.pdb %s\r\nF4MPBot.exe %s\r\n' "$(sha "$B/F4Multiplayer.pdb")" "${1:-$(sha "$B/F4MPBot.exe")}" > "$B/BUILD.txt"; }
build_txt
echo release > "$G/Data/F4SE/Plugins/F4Multiplayer.dll"; echo zip > "$S/releases/9.9.9/F4Multiplayer-9.9.9.zip"
printf '9.9.9 zip=%s dll=%s\n' "$(sha "$S/releases/9.9.9/F4Multiplayer-9.9.9.zip")" "$(sha "$G/Data/F4SE/Plugins/F4Multiplayer.dll")" > "$R/releases.lock"
printf 'VM_SSH=selftest-no-vm\nHOST_GAME="%s"\nHOST_F4SE="%s"\n' "$G" "$T/f4se/F4SE" > "$S/rig.conf"; mkdir -p "$T/f4se/F4SE"
printf '#!/bin/bash\nexit 0\n' | tee "$S/rigq.sh" > "$R/backup.sh"
printf '#!/bin/bash\ncp "%s" "%s"\n' "$INI" "$T/ini.seen" > "$R/repro/snap.sh"
# gh: the owner, the PR of any commit, the release's digest. taskkill: by process id only, so no game on this PC can be hit
cat > "$T/bin/gh" <<GH
#!/bin/bash
case "\$*" in "repo view"*) echo me;; *commits/*) echo 1;; *releases/tags*) echo "sha256:$(sha "$S/releases/9.9.9/F4Multiplayer-9.9.9.zip")";; *) exit 1;; esac
GH
cat > "$T/bin/taskkill" <<'TK'
#!/bin/bash
[[ "$*" =~ ^//F\ //T\ //PID\ [0-9]+$ ]] || { echo "refused: $*" >> "$(dirname "$0")/refused"; exit 1; }
exec /c/Windows/System32/taskkill.exe "$@"
TK
printf '#!/bin/bash\nexit 255\n' | tee "$T/bin/ssh" "$T/bin/scp" "$T/bin/sftp" > /dev/null
chmod +x "$T"/bin/*
cat >> "$R/rigops.sh" <<OPS
# ---- held-selftest.sh's stand-ins
MENU="$T/menu"; BOTDIR="$B"
sha_vm() { echo $(sha "$G/Data/F4SE/Plugins/F4Multiplayer.dll"); }
OPS
cat >> "$R/rigops.sh" <<'OPS'
vmssh() { :; }; crash_list_host() { :; }; crash_list_vm() { :; }; rig_start() { :; }; timelines() { :; }
ops_install() { :; }; ops_installdir() { :; }; ops_start() { :; }; ops_join() { :; }; ops_stop() { :; }; _put() { :; }
log_mark() { :; }; log_check() { :; }; log_delta_file() { : > "$A_OUT/logdelta-$1.txt"; echo "$A_OUT/logdelta-$1.txt"; }
# the host's game: hosting, two waiting by address, one of them the bot. The page of its menu is kept in a file
dc() {
	shift
	local page; page=$(cat "$MENU" 2>/dev/null)
	case "$*" in
	"net status") echo "status=joined id=1 hosting=true direct=false server='own' hash=1A2B3C4D reject=''" ;;
	hostctl) echo "hostctl: locked=false password=${SELFTEST_PASSWORD:-false} bans=0 [] result=0 action=0 serial=1" ;;
	status) echo "ingame=true interior=false cell=0 worldspace=0000003C" ;;
	pos) echo "x=-80352.5 y=89600.0 z=7790.2" ;;
	"mpmenu panel") echo main > "$MENU" ;;
	"mpmenu press "*) case "$page ${*##* }" in "main 1") echo controls > "$MENU";; "controls 1") echo waiting > "$MENU";; "waiting 2") echo ask > "$MENU";; "ask 1") touch "$BOTDIR/in";; *) echo "$page ${*##* }" >> "$MENU.wrong";; esac ;;
	mpmenu) case "$page" in main) l='Close|Host controls';; controls) l='Back|Waiting to join: 2|Players: 1';; waiting) l='Back|Rig2|Rig';; ask) l='Back|Let Rig in|Turn Rig away';; esac; echo "open=yes buttons='$l' body=''" ;;
	*) echo ok ;;
	esac
}
OPS
printf 'sTransport = auto\r\niPort = 7781\r\nbSharedWorkshop = true\r\nbDevChannel = false\r\n# the last line has no end' > "$INI"; cp -p "$INI" "$T/ini.want"
HEAD="$(printf 'title a run\ncell SanctuaryExt\nrestore 9.9.9\nhostini bSharedWorkshop false\nstep one\nrun repro/snap.sh\nbot start Rig --quest 00022A02:410 --x 5')"
plan() { printf '%s\n%s\n' "$HEAD" "$2" > "$R/plans/$1.plan"; }
go() {  # go <plan>: runplan.sh with it, in the background: PID; its output in $T/<plan>.out
	rm -f "$B/in" "$T/ini.seen" "$T/menu"*; : > "$T/$1.out"; F4MP_STAGE="$S" PATH="$T/bin:$PATH" bash "$R/runplan.sh" "$1" --out "$T/run-$1" --partner "$B" \
		--commit "$(printf 'a%.0s' {1..40})" --sha256 "$(sha "$B/F4Multiplayer.dll")" > "$T/$1.out" 2>&1 &
	PID=$!
}
said() { grep -cE "$2" "$T/$1.out"; }
wait_said() { local i; for i in $(seq 1 60); do [ "$(said "$1" "$2")" -gt 0 ] && return 0; sleep 1; done; echo "held selftest: '$2' never came in $1:"; tail -5 "$T/$1.out"; return 1; }
ours() { _ps "@(Get-Process F4MPBot -ErrorAction SilentlyContinue | Where-Object { \$_.Path -eq $(_psq "$(cygpath -w "$B/F4MPBot.exe")") }).Count"; }
left() {  # left <plan>: what the run left behind
	t "$1: no bot of the run runs" "$(ours)" 0
	t "$1: the ini is as it was, byte for byte" "$(cmp -s "$INI" "$T/ini.want" && echo same || echo differs)" same
	t "$1: somebody else's F4MPBot runs on" "$(bot_alive "$OTHER" Other && echo yes || echo no)" yes
	t "$1: nothing held any more" "$([ -f "$T/run-$1/held/open" ] && echo open || echo closed)" closed
}
cp "$B/F4MPBot.exe" "$OTHER/F4MPBot.exe"; bot_spawn "$OTHER" Other "$OTHER/F4MPBot.exe" "$OTHER/log" --name Other

# ---- the ways a run ends ---------------------------------------------------------------------------------------------------------------
plan ends "$(printf "expect bot:Rig has '^flags: .*--quest 00022A02:410'\nbot stop Rig\nbot start Rig --quest 00022A02:310\nexpect bot:Rig has '00022A02:310'\nexpect bot:Rig none '00022A02:410'")"
go ends; wait $PID; rc=$?
t "ends: passes" "$rc $(said ends 'FAIL|RIG ')" "0 0"
[ $rc = 0 ] || tail -30 "$T/ends.out"
f=$(cat "$T/run-ends/bot-Rig-1.log" 2>/dev/null | tr -d '\r' | head -1)
t "ends: the bot joins this PC only, at the ini's port, with the game's own hash" "$(grep -cE -- '--server 127\.0\.0\.1:7781 --name Rig --content-hash 1A2B3C4D ' <<<"$f")" 1
t "ends: a flag of the plan's is in place of ours" "$(grep -oE -- '--x [^ ]+' <<<"$f")" "--x 5"
t "ends: the two starts are the same player" "$(cat "$T"/run-ends/bot-Rig-*.log | grep -oE -- '--identity [0-9a-f]{16}' | sort -u | wc -l)" 1
t "ends: the games had the plan's setting" "$(tr -d '\r' < "$T/ini.seen" | grep -c 'bSharedWorkshop = false')" 1
t "ends: only the bot's own row was pressed" "$(cat "$T/menu.wrong" 2>/dev/null)" ""
left ends
plan fails "expect reply 'never said'"
go fails; wait $PID; t "fails: exit code" "$?" 1; left fails
plan dies "$(printf "bot stop Rig\nbot start Rig --shoot DEAD\nwait 3")"
go dies; wait $PID; t "dies: a bot that ends by itself is the rig's fault, never a pass" "$? $(said dies 'it ended by itself')" "3 $(said dies 'it ended by itself')"; left dies
LONG=$(printf 'repeat 90\nwait 1\nendrepeat')
plan stopped "$LONG"
go stopped; wait_said stopped 'wait 1 s'; t "stopped: a bot ran" "$(ours)" 1; kill -TERM $PID; wait $PID; t "stopped: exit code" "$?" 1; left stopped
plan killed "$LONG"
go killed; wait_said killed 'wait 1 s'; t "killed: a bot ran" "$(ours)" 1
t "killed: the ini was changed" "$(cmp -s "$INI" "$T/ini.want" && echo same || echo differs)" differs
kill -9 $PID; wait $PID 2>/dev/null
for i in $(seq 1 40); do [ -f "$T/run-killed/held/open" ] || break; sleep 1; done
left killed
t "killed: the keeper says what it did" "$(grep -c 'its bots are stopped and the ini is as it was' "$T/run-killed/held/keeper.txt")" 1
# ---- refused ----------------------------------------------------------------------------------------------------------------------------
SELFTEST_PASSWORD=true; export SELFTEST_PASSWORD; plan pass "wait 1"; go pass; wait $PID; t "a session with a password: no bot" "$? $(said pass 'has a password')" "3 $(said pass 'has a password')"; unset SELFTEST_PASSWORD; left pass
t "a session with a password: said" "$([ "$(said pass 'has a password')" -gt 0 ] && echo yes)" yes
build_txt "$(printf 'b%.0s' {1..64})"; go ends; wait $PID; t "a bot BUILD.txt doesn't name" "$? $(said ends 'REFUSED: BUILD.txt names no F4MPBot.exe')" "2 1"
t "no game was ever stopped by name" "$(cat "$T/bin/refused" 2>/dev/null)" ""
echo "held selftest: $ok ok, $bad bad"; [ $bad = 0 ]
