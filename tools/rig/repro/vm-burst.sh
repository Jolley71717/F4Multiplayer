#!/bin/bash
# vm-burst.sh start <seconds> | fetch <name>: pictures of the friend's screen (the VM's), one a second, taken by a task of the VM's own while
# the plan goes on. start returns once the first picture is there (it took 30 s with a game running, 2026-12-21); fetch waits for the end,
# copies them into the run folder as <name>/HHMMSS.jpg (the VM's clock) and clears up. For a person to look at: always exit 0.
cd "$(dirname "$0")" || exit 0
. ../env.sh >/dev/null 2>&1
O=${PLAN_OUT:-/tmp}
case "$1" in
start)
	cat > "$O/vm-burst.ps1" <<PS
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
\$d = 'C:\F4MP\look'; New-Item -ItemType Directory -Force \$d | Out-Null; Get-ChildItem \$d | Remove-Item
for (\$i = 0; \$i -lt ${2:-60}; \$i++) {
	\$t = Get-Date; \$b = New-Object System.Drawing.Bitmap 1280, 720; \$g = [System.Drawing.Graphics]::FromImage(\$b)
	\$g.CopyFromScreen(0, 0, 0, 0, \$b.Size); \$b.Save("\$d\\\$(\$t.ToString('HHmmss')).jpg", [System.Drawing.Imaging.ImageFormat]::Jpeg); \$g.Dispose(); \$b.Dispose()
	\$left = 1000 - ((Get-Date) - \$t).TotalMilliseconds; if (\$left -gt 0) { Start-Sleep -Milliseconds \$left }
}
'done' | Out-File "\$d\done.txt"
PS
	scp -q -i "$VM_KEY" -o LogLevel=ERROR "$O/vm-burst.ps1" "$VM_SSH:C:/F4MP/look-burst.ps1"
	vmssh "Remove-Item C:\\F4MP\\look -Recurse -Force -EA 0; & C:\\F4MP\\in-vm-run.ps1 -Name F4MP-Look -Exe 'C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe' -Arguments '-WindowStyle Hidden -NoProfile -File C:\\F4MP\\look-burst.ps1'" >/dev/null
	for i in $(seq 1 30); do n=$(vmssh "@(Get-ChildItem C:\\F4MP\\look -Filter *.jpg -EA 0).Count"); [ "${n:-0}" -ge 1 ] 2>/dev/null && { echo "$(date +%T) the burst runs"; exit 0; }; sleep 1; done; echo "no picture in 30 s" ;;
fetch)
	for i in $(seq 1 60); do [ "$(vmssh "Test-Path C:\\F4MP\\look\\done.txt")" = True ] && break; sleep 2; done
	mkdir -p "$O/${2:-pictures}"; scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/look/*.jpg" "$O/${2:-pictures}/" 2>/dev/null
	vmssh "Unregister-ScheduledTask -TaskName F4MP-Look -Confirm:\$false -EA 0; Remove-Item C:\\F4MP\\look -Recurse -Force -EA 0; Remove-Item C:\\F4MP\\look-burst.ps1 -EA 0" >/dev/null
	echo "$(date +%T) $(ls "$O/${2:-pictures}"/*.jpg 2>/dev/null | wc -l) pictures in $O/${2:-pictures}" ;;
esac
exit 0
