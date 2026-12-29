#!/bin/bash
# dcfast.sh <host|vm> <command>: one dev-channel command over a raw socket (no PowerShell start-up).
# dcfast.sh both <command>: the same command to both games, written back to back (a few ms apart).
# dcfast.sh race <ms> "<host cmd>;<cmd>..." "<vm cmd>;<cmd>...": both games' commands sent on open connections, each side's in one write, the
#   host's <ms> after the friend's (before it when negative): two players acting at the same moment. Prints "host: " and "vm: "
#   with each reply. Nothing is sent twice. RACE_LATE="<ms>:<cmd>": one more for the VM, that long after both.
# dcfast.sh <host|vm> watch <stop file> <command>...: the commands asked again and again, every 0.2 s, one line a round
#   (<time> <reply> | <reply>), until the stop file is there or 120 s are over. One connection a round and no new process,
#   so another call gets in between; a round that finds the game busy is left out. For readings only: nothing is retried.
# dcfast.sh selftest: the answer / no answer cases against a listener of its own (needs perl; touches no game).
# The game's listener serves one client at a time (backlog 1), so a connect or auth can be refused
# while another call is in flight: every call is retried up to three times. A VM call that still gets no answer asks
# vm_reach_once (env.sh) to make the VM's tunnel and token again when the VM's game runs, and is tried once more.
#
# A game that takes the connection and then says nothing is not answering: its main thread is hung or stalled (the VM's
# game stood still 15 to 72 s sixteen times in the runs of 2026-11-08 to 11-14), and the empty reply made the check that
# read it fail as the mod's ("got '', want '1'"). The command is never sent twice (it may have run). Instead, when a run
# gave a place for it (F4MP_DC_STATE, set by assert.sh's a_init), the game's state is written there: <state>.<host|vm>
# holds what happened while that game's LAST command got no answer in time, and is removed by its next answer; <state>.seq grows by
# a byte with every call (h, v, b: the host's game, the VM's, both; x: not known), so its size is the count of the run's dev calls and
# each byte says which game a call read, and the state holds the count at the call that got no answer. assert.sh records
# a failing check that read that call as a rig fault (channel), not a FAIL, and a check made of later calls as the FAIL it
# is; a hang taken as the rig's sets aside only the checks that read the hung game. A game that can't be reached at all
# (nothing listens, the connection is closed) is not this: it may be down or have crashed, and that stays the caller's to say.
[ "$1" = selftest ] && : "${VM_SSH:=selftest-no-vm}"
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
who=$1; shift; cmd="$*"; RACE=("$@")
if [ "$1" = watch ]; then shift; WATCH_ARGS=("$@"); else unset WATCH_ARGS; fi
DC_T_AUTH=${DC_T_AUTH:-5}; DC_T_ANS=${DC_T_ANS:-20}   # seconds waited for the auth's reply and for the command's
# dc_count: this call is counted (DC_SEQ: the run's dev calls so far, this one among them), with the game it reads. The
# file is read whole with read -N (in blocks: about 8 ms for 200 000 calls on Git Bash) rather than sized with stat (a
# fork, about 90 ms there) or read -d '' (a byte at a time, 55 ms for 20 000).
dc_count() {
	local x="" g=x; DC_SEQ=0; [ -n "${F4MP_DC_STATE:-}" ] || return 0   # x: a game not known (a typo), which no hang sets aside
	case "$who" in host) g=h ;; vm) g=v ;; both) g=b ;; esac
	printf '%s' "$g" >> "$F4MP_DC_STATE.seq"; read -r -N 100000000 x < "$F4MP_DC_STATE.seq"; DC_SEQ=${#x}; return 0
}
na_set() { [ -n "${F4MP_DC_STATE:-}" ] && printf "%(%s)T\t%s\t%s (%(%T)T, '%s')\n" -1 "${DC_SEQ:-0}" "$2" -1 "${cmd:0:48}" > "$F4MP_DC_STATE.$1"; return 0; }   # na_set <host|vm> <what>: "<epoch><tab><the call's count><tab><what> (<time>, '<command>')"
na_clear() { [ -n "${F4MP_DC_STATE:-}" ] && [ -e "$F4MP_DC_STATE.$1" ] && rm -f "$F4MP_DC_STATE.$1"; return 0; }
one() {  # one <port> <token> <command> <host|vm>: prints the reply; fails if the connection or auth failed (NA: the auth timed out)
	local r; NA=""
	exec 3<>/dev/tcp/127.0.0.1/$1 2>/dev/null || return 1
	echo "auth $2" >&3; read -t "$DC_T_AUTH" -r reply <&3 2>/dev/null; r=$?
	[ "$reply" = "ok" ] || { [ $r -gt 128 ] && NA="took the connection and gave no answer to auth in $DC_T_AUTH s"; exec 3>&-; return 1; }
	echo "$3" >&3; read -t "$DC_T_ANS" -r out <&3; r=$?; echo "$out"; exec 3>&-
	if [ $r -gt 128 ]; then na_set "$4" "took the command and gave no answer in $DC_T_ANS s"; else na_clear "$4"; fi
	return 0
}
try() {
	local na=0
	for i in 1 2 3; do one "$@" && return 0; [ -n "$NA" ] && na=$((na + 1)); sleep 0.4; done
	if [ -n "$NA" ]; then na_set "$4" "$NA, in $na of three tries"; else na_clear "$4"; fi   # the last try is what the game does now
	echo "error: dev channel unreachable on port $1" >&2; return 1
}
watch_game() {  # watch_game <port> <token> <stop file> <command>...
	local port=$1 tok=$2 stop=$3 c r line t0=$SECONDS at now; shift 3
	while [ ! -e "$stop" ] && [ $((SECONDS - t0)) -lt "${DC_WATCH_MAX:-120}" ]; do
		at=${EPOCHREALTIME/./}; line=""
		if exec 3<>/dev/tcp/127.0.0.1/$port; then
			echo "auth $tok" >&3; read -t 2 -r r <&3
			if [ "$r" = ok ]; then
				for c in "$@"; do echo "$c" >&3; read -t 2 -r r <&3 || { line=""; break; }; line+=" | $r"; done
				[ -z "$line" ] || printf '%(%T)T.%s %s\n' "${at:0:10}" "${at:10:3}" "${line:3}"
			fi
			exec 3>&-
		fi
		now=${EPOCHREALTIME/./}; r=$((200000 - (now - at))); [ $r -gt 0 ] && { printf -v r '0.%06d' $r; sleep $r; }
	done 2>/dev/null
}
both() {  # both: 0 = both answered; 1 = the host's side failed; 2 = the VM's side did
	local a b ra rb f=1
	for i in 1 2 3; do
		f=1; exec 3<>/dev/tcp/127.0.0.1/7790 2>/dev/null || { sleep 0.4; continue; }
		f=2; exec 4<>/dev/tcp/127.0.0.1/7792 2>/dev/null || { exec 3>&-; sleep 0.4; continue; }
		echo "auth $tok_host" >&3; echo "auth $(tok_vm)" >&4; read -t "$DC_T_AUTH" -r a <&3 2>/dev/null; read -t "$DC_T_AUTH" -r b <&4 2>/dev/null
		if [ "$a" = "ok" ] && [ "$b" = "ok" ]; then
			echo "$cmd" >&3; echo "$cmd" >&4; read -t "$DC_T_ANS" -r a <&3; ra=$?; read -t "$DC_T_ANS" -r b <&4; rb=$?; exec 3>&- 4>&-; echo "host: $(host_locked "$a")"; echo "vm: $b"
			if [ $ra -gt 128 ]; then na_set host "took the command and gave no answer in $DC_T_ANS s"; else na_clear host; fi
			if [ $rb -gt 128 ]; then na_set vm "took the command and gave no answer in $DC_T_ANS s"; else na_clear vm; fi
			return 0
		fi
		f=1; [ "$a" = "ok" ] && f=2; exec 3>&- 4>&-; sleep 0.4
	done; return $f
}
race() {  # race <ms> <host cmds> <vm cmds>
	local a b h v i r=(); IFS=";" read -r -a h <<<"$2"; IFS=";" read -r -a v <<<"$3"
	exec 3<>/dev/tcp/127.0.0.1/7790 2>/dev/null && exec 4<>/dev/tcp/127.0.0.1/7792 2>/dev/null || return 1
	echo "auth $tok_host" >&3; echo "auth $(tok_vm)" >&4; read -t "$DC_T_AUTH" -r a <&3; read -t "$DC_T_AUTH" -r b <&4
	[ "$a" = ok ] && [ "$b" = ok ] || { exec 3>&- 4>&-; return 1; }
	printf -v a "%s\n" "${h[@]}"; printf -v b "%s\n" "${v[@]}"; printf -v i "0.%03d" "${1#-}"
	if [ "$1" -lt 0 ]; then printf %s "$a" >&3; sleep "$i"; printf %s "$b" >&4; else printf %s "$b" >&4; [ "$1" = 0 ] || sleep "$i"; printf %s "$a" >&3; fi
	[ -z "${RACE_LATE:-}" ] || { sleep "0.$(printf %03d "${RACE_LATE%%:*}")"; echo "${RACE_LATE#*:}" >&4; v+=("${RACE_LATE#*:}"); }
	for i in "${h[@]}"; do read -t "$DC_T_ANS" -r a <&3 || a="no answer"; echo "host: $a"; done
	for i in "${v[@]}"; do read -t "$DC_T_ANS" -r b <&4 || b="no answer"; echo "vm: $b"; done
	exec 3>&- 4>&-
}
# A locked PC: Windows gives real keys to no window behind the lock screen, but the game runs on and reads the plugin's virtual pad
# there. So for the host only, and only when the lock screen is what is in front, a key the game dropped is pressed on the pad
# instead, and `focus` says front=yes(locked). A key with no button of its own (Escape, a letter) stays dropped. Each stand-in is
# noted in <F4MP_DC_STATE>.locked, so a report can say that the pad stood in for the keyboard.
locked_reply() { case "$1" in *"front=no (LockApp"*|*"front=no (LogonUI"*) return 0 ;; *"front=no (none"*|*"front=no (no window"*) MSYS_NO_PATHCONV=1 tasklist /FI "IMAGENAME eq LogonUI.exe" 2>/dev/null | grep -q LogonUI ;; *) return 1 ;; esac; }
# pad_for "key <vkHex> <ms>": the pad command that stands in for that key, or nothing
pad_for() {
	local k vk ms; read -r k vk ms _ <<<"$1"
	# mouse <dx> <dy>: the right stick to that side for 150 ms per 400 units, at most 600 ms (a look turned about as far, not the same angle)
	if [ "$k" = mouse ]; then [[ $vk =~ ^-?[0-9]+$ && $ms =~ ^-?[0-9]+$ ]] || return 1; awk -v x="$vk" -v y="$ms" 'BEGIN { m=(x<0?-x:x); n=(y<0?-y:y); if (n>m) m=n; if (m==0) exit 1; t=int(150*m/400); if (t<80) t=80; if (t>600) t=600; printf "pad stick r %.2f %.2f %d", x/m, -y/m, t }'; return; fi
	# click <ms>: the right trigger, which fires as the mouse's left button does
	if [ "$k" = click ]; then vk=${vk:-60}; [[ $vk =~ ^[0-9]+$ ]] || return 1; echo "pad trigger r 1 $vk"; return; fi
	[ "$k" = key ] || return 1; vk=${vk#0[xX]}; vk=${vk^^}; case "$ms" in ""|*[!0-9]*) return 1 ;; esac
	case "$vk" in
	57) echo "pad stick l 0 1 $ms" ;; 53) echo "pad stick l 0 -1 $ms" ;; 41) echo "pad stick l -1 0 $ms" ;; 44) echo "pad stick l 1 0 $ms" ;;
	45|0D|D) echo "pad button a $ms" ;; 09|9) echo "pad button b $ms" ;; 52) echo "pad button x $ms" ;; 20) echo "pad button y $ms" ;;
	12) echo "pad button rb $ms" ;; 11) echo "pad button rs $ms" ;; 10) echo "pad button ls $ms" ;;   # a grenade (held) or a bash, sneak, sprint
	51) echo "pad button lb $ms" ;; 1B) echo "pad button start $ms" ;; 46) echo "pad button back $ms" ;;   # V.A.T.S., the pause menu, the view
	25) echo "pad button left $ms" ;; 26) echo "pad button up $ms" ;; 27) echo "pad button right $ms" ;; 28) echo "pad button down $ms" ;;
	*) return 1 ;;
	esac
}
# host_locked <reply>: what the caller is told of a host's key or focus: the reply itself unless the PC is locked
host_locked() {
	local p r; case "$cmd" in focus|key\ *|mouse\ *|click|click\ *) ;; *) echo "$1"; return 0 ;; esac
	locked_reply "$1" || { echo "$1"; return 0; }
	if [ "$cmd" = focus ]; then echo "${1/front=no/front=yes(locked)}"; return 0; fi
	p=$(pad_for "$cmd") || { echo "$1; the PC is locked and no pad button stands in"; return 0; }
	# the press a pad starts with is lost while the game takes it on as the controller (state.sh): plugged in first, with nothing pressed
	[[ "$(try 7790 "$tok_host" "pad status" host)" == *"plugged=true"* ]] || { try 7790 "$tok_host" "pad stick l 0 0 300" host >/dev/null; sleep 1.5; }
	r=$(try 7790 "$tok_host" "$p" host) || return 1
	[ -n "${F4MP_DC_STATE:-}" ] && printf "%(%T)T\t%s\t%s\n" -1 "$cmd" "$p" >> "$F4MP_DC_STATE.locked"
	echo "the PC is locked, on the pad instead: $r"
}
if [ "$who" = selftest ]; then
	command -v perl >/dev/null || { echo "selftest: skipped (no perl for the listener)"; exit 0; }
	bad=0; d=$(mktemp -d); export F4MP_DC_STATE=$d/na; DC_T_AUTH=1; DC_T_ANS=1; cmd="net status"
	# a listener of the test's own on a port of its own: <port> <mode>; it ends by itself (the token "quit", or 60 s)
	lis() {
		perl -e 'use IO::Socket::INET; my ($p, $m) = @ARGV; $SIG{ALRM} = sub { exit 0 }; alarm 60; my @held;
			my $s = IO::Socket::INET->new(Listen => 5, LocalAddr => "127.0.0.1", LocalPort => $p, ReuseAddr => 1) or exit 1;
			while (my $c = $s->accept) { $c->autoflush(1); my $l = <$c> // ""; exit 0 if $l =~ /^auth quit/;
				if ($m eq "mute") { my $q = <$c>; close $c; next }                 # no reply to auth
				print $c "ok\n"; if ($m eq "many") { while (my $q = <$c>) { print $c "re $q" } close $c; next }
				my $q = <$c> // "";
				if ($m eq "silent") { push @held, $c; next }   # held open, never answered: the next call is taken at once
				print $c "answer to $q" if $m ne "drop";
				close $c }' "$1" "$2" &
		sleep 1
	}
	okt() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got [$2], want [$3]"; bad=1; fi; }
	st() { if [ -s "$F4MP_DC_STATE.$1" ]; then sed "s/^[0-9]*\t[0-9]*\t//; s/ ([0-9:]*, / (T, /" "$F4MP_DC_STATE.$1"; else echo none; fi; }
	p=$((40000 + RANDOM % 20000))
	lis $p answer;         okt "an answer is printed" "$(one $p t "net status" host)" "answer to net status"; okt "... and leaves no state" "$(st host)" none
	lis $((p + 1)) silent; okt "no answer in time prints an empty reply, once (the command is not sent again)" "$(one $((p + 1)) t "net status" vm; echo "rc=$?")" $'\nrc=0'
	okt "... and the game's state says so, with the command" "$(st vm)" "took the command and gave no answer in 1 s (T, 'net status')"; okt "... the other game's is untouched" "$(st host)" none
	one $p t "net status" vm >/dev/null; okt "its next answer clears the state" "$(st vm)" none
	lis $((p + 2)) mute;   try $((p + 2)) t "net status" host >/dev/null 2>&1; okt "auth never answered: the call fails" $? 1
	okt "... and the state says the game took the connection and said nothing" "$(st host)" "took the connection and gave no answer to auth in 1 s, in 3 of three tries (T, 'net status')"
	lis $((p + 3)) drop;   na_set host "took the command and gave no answer in 1 s"; one $((p + 3)) t "net status" host >/dev/null; okt "a connection closed with no reply is not a hang: no state" "$(st host)" none
	na_set host "took the command and gave no answer in 1 s"; try $((p + 9)) t "net status" host >/dev/null 2>&1; okt "nothing listening: the call fails" $? 1
	okt "... and a game that can't be reached is not called hung (it may be down or have crashed)" "$(st host)" none
	( F4MP_DC_STATE=""; dc_count; one $((p + 1)) t "net status" vm >/dev/null ); okt "with no run to tell, nothing is written" "$(ls "$d" | wc -l | tr -d ' ')" 0
	lis $((p + 4)) many; ( DC_WATCH_MAX=3 watch_game $((p + 4)) t "$d/stop" pos "refinfo 14" > "$d/w" ) & sleep 2; touch "$d/stop"; wait $!
	okt "watch: a round a line, every answer in it, about 5 a second" "$(grep -cE '^[0-9:]{8}\.[0-9]{3} re pos \| re refinfo 14$' "$d/w" | awk '{ print ($1 >= 6 && $1 <= 12) ? "yes" : $1 }') $(grep -vc 're pos | re ref' "$d/w")" "yes 0"; rm -f "$d/w" "$d/stop"
	( DC_WATCH_MAX=1 watch_game $((p + 9)) t "$d/stop" pos > "$d/w" ); okt "... a game that isn't there gives no line, and it ends" "$(wc -l < "$d/w" | tr -d ' ')" 0; rm -f "$d/w"
	# every call is counted, and a no-answer holds the count of its call: assert.sh tells the check that read it from a later one
	dc_count; dc_count; okt "each call is counted" "$DC_SEQ" 2; ( dc_count ); dc_count; okt "... one made in another process too" "$DC_SEQ" 4
	one $((p + 1)) t "net status" vm >/dev/null; okt "a no-answer holds its call's count" "$(cut -f2 "$F4MP_DC_STATE.vm")" 4
	dc_count; one $p t "net status" host >/dev/null; okt "... and a later call to the other game leaves it there" "$(cut -f2 "$F4MP_DC_STATE.vm")" 4; rm -f "$F4MP_DC_STATE".*
	who=host; dc_count; who=vm; dc_count; who=both; dc_count; who=vn; dc_count; okt "each call says which game it read (a hang sets aside only the hung game's checks; a game not known: x, neither)" "$(cat "$F4MP_DC_STATE.seq")" hvbx
	okt "... and is still counted" "$DC_SEQ" 4; who=selftest; rm -f "$F4MP_DC_STATE".*
	okt "locked: a mouse move is the right stick" "$(pad_for "mouse 400 0")" "pad stick r 1.00 -0.00 150"; okt "... down is down" "$(pad_for "mouse 0 200")" "pad stick r 0.00 -1.00 80"; okt "... a click has none" "$(pad_for "mouse wheel 120"; echo "rc=$?")" "rc=1"
	okt "locked: E is the pad's A" "$(pad_for "key 45 150")" "pad button a 150"; okt "... W is the stick forward" "$(pad_for "key 0x57 800")" "pad stick l 0 1 800"; okt "... a click is the right trigger" "$(pad_for "click 700")" "pad trigger r 1 700"; okt "... with no time given too" "$(pad_for click)" "pad trigger r 1 60"; okt "... Alt (a grenade) is RB" "$(pad_for "key 0x12 400")" "pad button rb 400"; okt "... Escape is Start" "$(pad_for "key 1B 60")" "pad button start 60"; okt "... Q is LB" "$(pad_for "key 0x51 150")" "pad button lb 150"; okt "... F is Back" "$(pad_for "key 0x46 100")" "pad button back 100"; okt "... the console key has none" "$(pad_for "key 0xC0 60"; echo "rc=$?")" "rc=1"
	tok_host=t; cmd=focus; okt "locked: focus says front=yes(locked)" "$(host_locked "front=no (LockApp [x]) input: sent=0")" "front=yes(locked) (LockApp [x]) input: sent=0"
	okt "... another window in front stays front=no" "$(host_locked "front=no (chrome.exe [x]) input")" "front=no (chrome.exe [x]) input"; okt "... the game in front stays so" "$(host_locked "front=yes input")" "front=yes input"
	cmd="key 45 150"; okt "... with another window in front no pad stands in" "$(host_locked "pressing 45 for 150 ms front=no (chrome.exe [x])")" "pressing 45 for 150 ms front=no (chrome.exe [x])"; cmd="net status"
	for q in $p $((p + 1)) $((p + 2)) $((p + 3)) $((p + 4)); do one $q quit x host >/dev/null 2>&1; done; wait 2>/dev/null
	rm -rf "$d"; [ $bad -eq 0 ] && echo "selftest: all ok" || echo "selftest: FAILED"; exit $bad
fi
tok_host=$(tr -d '\r\n ' < "$HOST_F4SE/F4Multiplayer_dev.token")
tok_vm() { tr -d '\r\n ' < "$STAGE/vm-dev.token"; }   # read at each try: a heal can write a new one
if [ "${WATCH_ARGS+x}" ]; then
	case "$who" in host) p=7790; t=$tok_host ;; vm) p=7792; t=$(tok_vm) ;; *) exit 2 ;; esac
	watch_game $p "$t" "${WATCH_ARGS[@]}"; exit
fi
dc_count
case "$who" in
host) # a click the lock screen covers is refused and warned of in the game's log, so whether it is locked is asked first
	case "$cmd" in click|click\ *) out1=$(try 7790 "$tok_host" focus host) || exit 1; locked_reply "$out1" && { host_locked "$out1"; exit; } ;; esac
	out1=$(try 7790 "$tok_host" "$cmd" host) || exit 1; host_locked "$out1" ;;
vm)   try 7792 "$(tok_vm)" "$cmd" vm 2>/dev/null || { vm_reach_once && try 7792 "$(tok_vm)" "$cmd" vm; } || { echo "error: dev channel unreachable on port 7792" >&2; exit 1; } ;;
race) race "${RACE[@]}" || { echo "error: the race was not sent" >&2; exit 1; } ;;
both) both; r=$?
	[ $r = 2 ] && vm_reach_once && { both; r=$?; }
	[ $r = 0 ] || { echo "error: both failed" >&2; exit 1; } ;;
esac
