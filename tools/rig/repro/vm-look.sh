#!/bin/bash
# vm-look.sh <copy> <name> [<host's ref>]: how the friend's game (the VM's) draws a copy: `standin` in both games (culled, fade, children
# drawn, how far the 3D is from the reference), and a burst of pictures of the friend's screen, one a second for 25 s, while the friend's
# player is turned to the copy about once a second. For a person to look at: always exit 0. The burst runs by itself in the VM's desktop
# session, and the dev channel is asked one thing at a time: turning in a loop beside other questions held each picture back by 30 s, when
# the vertibird it was meant for had flown off (2026-12-21).
cd "$(dirname "$0")" || exit 0
. ../env.sh >/dev/null 2>&1
R=$1; N=$2; H=$3; O=${PLAN_OUT:-/tmp}/$N; mkdir -p "$O"
say() { echo "$(date +%T) $*"; }
cat > "$O/burst.ps1" <<'PS'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
$d = 'C:\F4MP\look'; New-Item -ItemType Directory -Force $d | Out-Null; Get-ChildItem $d -Filter *.jpg | Remove-Item
for ($i = 0; $i -lt 25; $i++) {
	$t = Get-Date; $b = New-Object System.Drawing.Bitmap 1280, 720; $g = [System.Drawing.Graphics]::FromImage($b)
	$g.CopyFromScreen(0, 0, 0, 0, $b.Size); $b.Save("$d\$($t.ToString('HHmmss')).jpg", [System.Drawing.Imaging.ImageFormat]::Jpeg); $g.Dispose(); $b.Dispose()
	$left = 1000 - ((Get-Date) - $t).TotalMilliseconds; if ($left -gt 0) { Start-Sleep -Milliseconds $left }
}
PS
scp -q -i "$VM_KEY" -o LogLevel=ERROR "$O/burst.ps1" "$VM_SSH:C:/F4MP/look-burst.ps1"
dc vm "draw off" >/dev/null; dc vm "turnto $R 200 aim 0" >/dev/null
vmssh "& C:\\F4MP\\in-vm-run.ps1 -Name F4MP-Look -Exe 'C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe' -Arguments '-WindowStyle Hidden -NoProfile -File C:\\F4MP\\look-burst.ps1'" >/dev/null &
end=$((SECONDS + 28)); n=0
while [ $SECONDS -lt $end ]; do
	t=$(dc vm "turnto $R 200 aim 0"); say "turned: $(grep -oE 'pitch [-0-9.]+|dist=[0-9]+' <<<"$t" | tr '\n' ' ')"; n=$((n + 1))
	[ $((n % 5)) != 1 ] || { say "friend: $(dc vm "standin $R")"; [ -z "$H" ] || say "host:   $(dc host "standin $H")"; }
	sleep 0.4
done; wait; sleep 1
scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/look/*.jpg" "$O/" 2>/dev/null
vmssh "Unregister-ScheduledTask -TaskName F4MP-Look -Confirm:\$false -EA 0; Remove-Item C:\\F4MP\\look -Recurse -EA 0; Remove-Item C:\\F4MP\\look-burst.ps1 -EA 0" >/dev/null
say "$(ls "$O"/*.jpg 2>/dev/null | wc -l) pictures in $O"
exit 0
