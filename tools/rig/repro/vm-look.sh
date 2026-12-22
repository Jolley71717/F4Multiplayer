#!/bin/bash
# vm-look.sh <ref> <name>: the friend's game (the VM's) turned to face the reference and a picture of its screen kept in the run folder,
# for a person to look at. Nothing is judged by it: always exit 0. The holster keeps the weapon out of the picture.
cd "$(dirname "$0")" || exit 0
. ../env.sh >/dev/null 2>&1
O=${PLAN_OUT:-/tmp}; P='C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe'
dc vm "draw off" >/dev/null; echo "$(dc vm "turnto $1 300 aim 0")"; sleep 0.6; echo "$(dc vm "refinfo $1" | cut -c1-200)"
vmssh "& C:\\F4MP\\in-vm-run.ps1 -Name F4MP-LookShot -Exe '$P' -Arguments '-WindowStyle Hidden -NoProfile -File C:\\F4MP\\vmshot.ps1 -Out C:\\F4MP\\look-shot.png'" >/dev/null; sleep 2
scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/look-shot.png" "$O/$2.png" 2>/dev/null
vmssh "Remove-Item C:\\F4MP\\look-shot.png -EA 0; Unregister-ScheduledTask -TaskName F4MP-LookShot -Confirm:\$false -EA 0" >/dev/null
[ -s "$O/$2.png" ] && echo "picture: $O/$2.png" || echo "no picture"
exit 0
