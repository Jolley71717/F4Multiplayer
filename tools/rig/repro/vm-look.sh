#!/bin/bash
# vm-look.sh <ref> <name> [pictures]: pictures of the friend's game (the VM's) while its player keeps turning to the reference, kept in the
# run folder for a person to look at. Nothing is judged by it: always exit 0. The turning goes on through each picture: one taken 3 s
# after a single turn showed empty sky where a flying vertibird had been (2026-12-21). Each picture's lines say how far the reference is,
# whether it has its 3D, and where it stands.
cd "$(dirname "$0")" || exit 0
. ../env.sh >/dev/null 2>&1
R=$1; N=$2; C=${3:-4}; O=${PLAN_OUT:-/tmp}; P='C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe'
dc vm "draw off" >/dev/null
follow() { while [ -e "$O/.vm-look" ]; do dc vm "turnto $R 150 aim 0" >/dev/null; sleep 0.1; done; }
for i in $(seq 1 "$C"); do
	: > "$O/.vm-look"; follow & sleep 1
	echo "$(date +%T) $i before: $(dc vm "refinfo $R" | cut -c1-230)"
	vmssh "& C:\\F4MP\\in-vm-run.ps1 -Name F4MP-LookShot -Exe '$P' -Arguments '-WindowStyle Hidden -NoProfile -File C:\\F4MP\\vmshot.ps1 -Out C:\\F4MP\\look-shot.png'" >/dev/null; sleep 1.5
	echo "$(date +%T) $i after:  $(dc vm "turnto $R 150 aim 0" | cut -c1-160)"
	rm -f "$O/.vm-look"; wait
	scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/look-shot.png" "$O/$N-$i.png" 2>/dev/null
	vmssh "Remove-Item C:\\F4MP\\look-shot.png -EA 0; Unregister-ScheduledTask -TaskName F4MP-LookShot -Confirm:\$false -EA 0" >/dev/null
	[ -s "$O/$N-$i.png" ] && echo "picture: $O/$N-$i.png" || echo "no picture $i"
done
exit 0
