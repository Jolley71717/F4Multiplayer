#!/bin/bash
# steam-break.sh <seconds>: the friend's network goes off that long while the host drops a thing each second, over real Steam.
# Steam gives up on a connection after 10 s by itself and our side after 20 s. In between it made a new one and threw away what was
# on its way, and neither side said so: what the host dropped in those seconds was then missing in the friend's game.
# Good: the friend's game holds all that lies in the host's session afterwards, whether the connection came back or they joined again.
# The network is the test VM's own adapter, switched off and on by a task in it (steam-break.ps1). Dev channel: the drops.
# REPRO: YES something is missing or they never came back, NO all there, VOID the break never happened.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1
run_cap 300
SECS=${1:-15}; ITEM=${ITEM:-00059B1C}
numbers() { dc "$1" drops | grep -oE "drop [0-9]+ base=$ITEM" | cut -d' ' -f2 | sort -n; }
need_session
dc vm 'net status' | grep -q "server='steam'" || verdict VOID "the friend isn't connected over Steam"
scp -q -i "$VM_KEY" -o LogLevel=ERROR steam-break.ps1 "$VM_SSH:C:/F4MP/steam-break.ps1" || verdict VOID "the VM didn't take the script"
dc host "console player.additem $ITEM 60" >/dev/null; sleep 1; dc host "dropitem $ITEM" >/dev/null; sleep 5
rmark host break; rmark vm break
vmssh "\$a = New-ScheduledTaskAction -Execute powershell.exe -Argument '-NoProfile -ExecutionPolicy Bypass -File C:\\F4MP\\steam-break.ps1 -Seconds $SECS'; Register-ScheduledTask -TaskName F4MP-Break -Action \$a -User SYSTEM -RunLevel Highest -Force | Out-Null; Start-ScheduledTask -TaskName F4MP-Break" >/dev/null
t0=$SECONDS; before=$(numbers host | wc -l)
while [ $((SECONDS - t0)) -lt $((SECS + 4)) ]; do dc host "dropitem $ITEM" >/dev/null; sleep 1; done
say "the host's session held $before things, and $(numbers host | wc -l) after the break"
_back() { vmssh '"up"' | grep -q up; }
wait_for 60 _back || verdict VOID "the VM's network didn't come back"
say "the VM: $(vmssh "Get-Content C:\\F4MP\\steam-break.txt" | paste -sd' ')"
vmssh 'Unregister-ScheduledTask -TaskName F4MP-Break -Confirm:$false' >/dev/null; tunnel_restart >/dev/null 2>&1
vmssh "Get-Content C:\\F4MP\\steam-break.txt" | grep -q '^off' || verdict VOID "the network was never off"
_joined() { dc vm 'net status' | grep -q 'status=joined'; }
wait_for 60 _joined || verdict YES "the friend isn't in the session a minute later: $(dc vm 'net status' | cut -c1-120)"
sleep 20; _joined || { wait_for 40 _joined; sleep 10; }
for w in host vm; do rsince $w break | grep -E 'Steam(Server|Client)|Session: .*(joined|left|lost|disconnect)' | tail -8 | while read -r l; do say "$w: ${l:0:190}"; done; done
numbers host > "$REPRO_OUT/host.txt"; numbers vm > "$REPRO_OUT/vm.txt"
miss=$(comm -23 <(sort "$REPRO_OUT/host.txt") <(sort "$REPRO_OUT/vm.txt") | wc -l)
say "lying: host $(wc -l < "$REPRO_OUT/host.txt"), friend $(wc -l < "$REPRO_OUT/vm.txt"), missing at the friend's $miss"
[ "$miss" = 0 ] || verdict YES "$miss things dropped around the break are missing in the friend's game"
verdict NO "$SECS s without a network, and the friend has everything"
