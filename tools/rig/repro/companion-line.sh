#!/bin/bash
# companion-line.sh: PR #1250, the host's companion gives a sneaking friend away to nobody. In an open session, both in SanctuaryExt.
# He notices the friend as a stranger first (the friend's line DETECTED), is made the host's companion (HIDDEN, though both games
# still have him notice the friend), and is a stranger again (DETECTED). Set-up by console, said so: his place, the flag, the hour.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 600; need_session
C=0001CA7D; BAD=""; bad() { say "FAIL $1"; BAD="$BAD $1;"; }
eye() { dc vm "gfx HUDMenu root 3" >/dev/null; rlog vm 600 | grep -iE "gfx: [^ ]*(stealth|sneak)[^ ]* .*text='" | sed -E "s/.*text='([^']*)'.*/\1/" | grep . | tail -1; }
one() { local h v; h=$(dc host "sneaking $C"); v=$(dc vm "sneaking $C"); L=$(field "$h" player2); U=$(field "$v" us); W=$(field "$v" word); A=$(field "$v" asides); E=$(eye); say "$1: his level for the friend: host's game $L, friend's game $U, told $W, asides $A; the friend's line $E"; }
step() { dc vm "pad stick l $1 0 2500" >/dev/null; sleep 1.2; }
over() { is_int "$1" && [ "$1" -gt 0 ]; }
back() { dc vm "pad unplug" >/dev/null; dc host "console $C.setplayerteammate 0" >/dev/null; for w in host vm; do dc $w "sneak off" >/dev/null; done; }
on_end back
HB=$(dc host "net status" | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2); dc host "console set gamehour to 12" >/dev/null; dc host "console $C.setplayerteammate 0" >/dev/null; dc host "console $C.moveto $HB" >/dev/null; for w in host vm; do dc $w "sneak on" >/dev/null; done; sleep 8
pass() { local want=$1 what=$2 n=0 seen=0 i d; for i in 1 2 3 4 5 6 7 8 9 10; do d=1; [ $((i % 2)) = 0 ] && d=-1; step $d; one "$what $i"; if over "$L" && over "$U"; then seen=$((seen+1)); grep -qi "$want" <<<"$E" && n=$((n+1)); fi; [ $seen -ge 4 ] && break; sleep 1.3; done; say "$what: noticed in both games $seen times, the line said $want $n of them"; [ $seen -ge 2 ] || { bad "NOT SHOWN: $what: he noticed the friend only $seen times"; return; }; [ $n = $seen ] || bad "$what: the line was not $want each time"; }
pass DETECTED "a stranger"; dc host "console $C.setplayerteammate 1" >/dev/null; sleep 2
pass HIDDEN "the host's companion"; dc host "console $C.setplayerteammate 0" >/dev/null; sleep 2
pass DETECTED "a stranger again"
[ -z "$BAD" ] || verdict YES "$BAD"; verdict NO "the companion noticed the friend and did not count; as a stranger he did"
