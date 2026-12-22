# tools\fastlane-restore.ps1 tried on folders of its own, with a stand-in for the game. About 25 s; touches no game.
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\fastlane\restore-selftest.ps1
$ErrorActionPreference = 'Stop'
$restore = Join-Path (Split-Path $PSScriptRoot) 'fastlane-restore.ps1'
$root = Join-Path ([IO.Path]::GetTempPath()) "fastlane-restore-$PID"
$b = "$root\backup"; $p = "$root\Plugins"; $game = "FastLaneGame$PID"
$script:failed = 0; $count = @{ released = 0 }
function Add-Release { $count.released++ }  # as a lane's script lets go of the game, by a function of its own

function Reset-Folders {
	Remove-Item $root -Recurse -Force -ErrorAction SilentlyContinue
	foreach ($d in "$b\F4Multiplayer-dir\sub", "$p\F4Multiplayer") { [void](New-Item -ItemType Directory -Force $d) }
	foreach ($e in 'dll', 'pdb', 'ini') { Set-Content "$b\F4Multiplayer.$e" "player's $e"; Set-Content "$p\F4Multiplayer.$e" "test build's $e" }
	Set-Content "$b\F4Multiplayer-dir\sub\a.txt" "player's a"
	Set-Content "$p\Other.dll" 'another mod'
	$count.released = 0
}
function Invoke-Restore([int]$seconds) {
	& $restore -Backup $b -Plugins $p -GameProcess $game -TimeoutSeconds $seconds -OnRestored { Add-Release }
}
function Test-Restored {
	$same = 'dll', 'pdb', 'ini' | Where-Object { (Get-Content "$p\F4Multiplayer.$_") -eq "player's $_" }
	@($same).Count -eq 3 -and (Get-Content "$p\F4Multiplayer\sub\a.txt" -ErrorAction SilentlyContinue) -eq "player's a"
}
function Assert([string]$what, [bool]$ok) { if ($ok) { "ok     $what" } else { "FAILED $what"; $script:failed++ } }

try {
	Reset-Folders
	Invoke-Restore 10
	Assert 'the files are back, and only then is the game let go' ($LASTEXITCODE -eq 0 -and (Test-Restored) -and $count.released -eq 1)
	Assert "another mod's file is left alone" ((Get-Content "$p\Other.dll") -eq 'another mod')

	Reset-Folders
	$held = [IO.File]::Open("$p\F4Multiplayer.dll", 'Open', 'Read', 'Read')
	try { Invoke-Restore 4 } finally { $held.Close() }
	Assert 'a dll still in use to the end: not restored, the game not let go' ($LASTEXITCODE -eq 1 -and $count.released -eq 0)

	Reset-Folders
	$holder = Start-Process powershell -PassThru -WindowStyle Hidden -ArgumentList '-NoProfile', '-Command', "`$f = [IO.File]::Open('$p\F4Multiplayer.dll', 'Open', 'Read', 'Read'); Set-Content '$root\held' 1; Start-Sleep 6; `$f.Close()"
	while (-not (Test-Path "$root\held")) { Start-Sleep -Milliseconds 100 }
	Invoke-Restore 60
	Assert 'a dll in use for a while: tried again until it is back' ($LASTEXITCODE -eq 0 -and (Test-Restored) -and $count.released -eq 1)
	$holder.WaitForExit()

	Reset-Folders
	Copy-Item "$env:SystemRoot\System32\PING.EXE" "$root\$game.exe"
	$run = Start-Process "$root\$game.exe" -ArgumentList '-n', '120', '127.0.0.1' -PassThru -WindowStyle Hidden
	Invoke-Restore 60
	Assert 'a game still running is stopped first' ($LASTEXITCODE -eq 0 -and $run.HasExited -and (Test-Restored) -and $count.released -eq 1)

	Reset-Folders
	Remove-Item "$b\F4Multiplayer.ini"
	Invoke-Restore 4
	Assert 'a backup without the ini: nothing is copied, the game not let go' ($LASTEXITCODE -eq 1 -and $count.released -eq 0 -and (Get-Content "$p\F4Multiplayer.dll") -eq "test build's dll")
} finally {
	Get-Process -Name $game -ErrorAction SilentlyContinue | Stop-Process -Force
	Start-Sleep -Milliseconds 500
	Remove-Item $root -Recurse -Force -ErrorAction SilentlyContinue
}
"$script:failed failed"
exit $(if ($script:failed) { 1 } else { 0 })
