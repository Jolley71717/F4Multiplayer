#!/bin/bash
# vm-look.sh <copy> <name> [<host's ref>] [pictures]: how the friend's game (the VM's) draws a copy, beside how the host's game draws the
# original: `standin` in both games (culled, fade, children drawn, how far the 3D is from the reference) and a picture of the friend's
# screen, some times over, the friend's player turning to the copy the whole time; `nodes` once in each; one picture of the host's
# screen turned to its own. For a person to read: always exit 0. The turning goes on through each picture: one taken 3 s after a single
# turn showed empty sky, and could not say whether a flying vertibird had left the frame or was not drawn (2026-12-21).
cd "$(dirname "$0")" || exit 0
. ../env.sh >/dev/null 2>&1
R=$1; N=$2; H=$3; C=${4:-4}; O=${PLAN_OUT:-/tmp}; P='C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe'
say() { echo "$(date +%T) $*"; }
follow() { while [ -e "$O/.look-$1" ]; do dc "$1" "turnto $2 150 aim 0" >/dev/null; sleep 0.1; done; }
dc vm "draw off" >/dev/null; [ -z "$H" ] || dc host "draw off" >/dev/null
for i in $(seq 1 "$C"); do
	dc vm "turnto $R 300 aim 0" >/dev/null; sleep 0.4
	say "$i friend: $(dc vm "standin $R")"; [ -z "$H" ] || say "$i host:   $(dc host "standin $H")"
	say "$i friend at: $(dc vm "refinfo $R" | cut -c1-230)"
	[ "$i" != 1 ] || { say "nodes friend: $(dc vm "nodes $R")"; [ -z "$H" ] || say "nodes host: $(dc host "nodes $H")"; }
	: > "$O/.look-vm"; follow vm "$R" & sleep 0.6
	vmssh "& C:\\F4MP\\in-vm-run.ps1 -Name F4MP-LookShot -Exe '$P' -Arguments '-WindowStyle Hidden -NoProfile -File C:\\F4MP\\vmshot.ps1 -Out C:\\F4MP\\look-shot.png'" >/dev/null; sleep 1.5
	rm -f "$O/.look-vm"; wait; say "$i friend, after the picture: $(dc vm "turnto $R 150 aim 0" | cut -c1-160)"
	scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/look-shot.png" "$O/$N-$i.png" 2>/dev/null
	vmssh "Remove-Item C:\\F4MP\\look-shot.png -EA 0; Unregister-ScheduledTask -TaskName F4MP-LookShot -Confirm:\$false -EA 0" >/dev/null
	[ -s "$O/$N-$i.png" ] && echo "picture: $O/$N-$i.png" || echo "no picture $i"
	[ "$i" = 1 ] && [ -n "$H" ] || continue
	: > "$O/.look-host"; follow host "$H" & sleep 1
	powershell -NoProfile -Command "Add-Type -AssemblyName System.Windows.Forms,System.Drawing; \$b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds; \$m=New-Object System.Drawing.Bitmap \$b.Width,\$b.Height; \$g=[System.Drawing.Graphics]::FromImage(\$m); \$g.CopyFromScreen(\$b.Location,[System.Drawing.Point]::Empty,\$b.Size); \$m.Save('$(cygpath -w "$O/$N-host.png")')" >/dev/null 2>&1
	rm -f "$O/.look-host"; wait; [ -s "$O/$N-host.png" ] && echo "picture: $O/$N-host.png" || echo "no picture of the host's"
done
exit 0
