# The test VM's network off for a while and on again (steam-break.sh). Runs there as a task of its own, since ssh ends with the network.
param([int]$Seconds = 15)
$log = 'C:\F4MP\steam-break.txt'
"start $(Get-Date -Format HH:mm:ss.fff)" | Out-File $log -Encoding ascii
Start-Sleep -Seconds 3
$names = @(Get-NetAdapter | Where-Object Status -eq 'Up' | ForEach-Object Name)
try {
	$names | ForEach-Object { Disable-NetAdapter -Name $_ -Confirm:$false }
	"off $(Get-Date -Format HH:mm:ss.fff)" | Out-File $log -Append -Encoding ascii
	Start-Sleep -Seconds $Seconds
} finally {
	1..5 | ForEach-Object { $names | ForEach-Object { Enable-NetAdapter -Name $_ -Confirm:$false }; Start-Sleep -Milliseconds 300 }
	"on $(Get-Date -Format HH:mm:ss.fff)" | Out-File $log -Append -Encoding ascii
}
