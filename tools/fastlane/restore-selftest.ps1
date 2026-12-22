# tools\fastlane-restore.ps1 tried on folders of its own, with a stand-in for the game. About 45 s; touches no game.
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
function Invoke-Restore([int]$seconds, [hashtable]$lane = @{}) {
	$count.said = @(& $restore -Backup $b -Plugins $p -GameProcess $game -TimeoutSeconds $seconds @lane -OnRestored { Add-Release } 6>&1 | ForEach-Object { "$_" })
	$count.said
}
function Start-Game([int]$seconds) {  # the stand-in, which closes by itself after about that long
	Start-Process "$root\$game.exe" -ArgumentList '-n', ($seconds + 1), '127.0.0.1' -PassThru -WindowStyle Hidden
}
function Get-Told { @($count.said | Where-Object { $_ -like '*did not start*' }).Count }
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
	$run = Start-Game 120
	Invoke-Restore 60 @{ GameId = $run.Id; GameStarted = $run.StartTime }
	Assert "the lane's game, still running, is stopped first" ($LASTEXITCODE -eq 0 -and $run.HasExited -and $run.ExitCode -ne 0 -and (Test-Restored) -and $count.released -eq 1)

	# A stand-in that closes by itself ends with exit code 0, a stopped one with another. The time limit is shorter than the wait.
	Reset-Folders
	Copy-Item "$env:SystemRoot\System32\PING.EXE" "$root\$game.exe"
	$run = Start-Game 120; $own = Start-Game 10
	Invoke-Restore 4 @{ GameId = $run.Id; GameStarted = $run.StartTime }
	Assert "a second game is not the lane's: it lives on, and the restore waits for it, says so once, and finishes" ($LASTEXITCODE -eq 0 -and $run.ExitCode -ne 0 -and $own.HasExited -and $own.ExitCode -eq 0 -and (Get-Told) -eq 1 -and (Test-Restored) -and $count.released -eq 1)

	Reset-Folders
	Copy-Item "$env:SystemRoot\System32\PING.EXE" "$root\$game.exe"
	$own = Start-Game 8
	Invoke-Restore 4
	Assert 'without an id no game is stopped' ($LASTEXITCODE -eq 0 -and $own.HasExited -and $own.ExitCode -eq 0 -and (Get-Told) -eq 1 -and (Test-Restored))

	Reset-Folders
	Copy-Item "$env:SystemRoot\System32\PING.EXE" "$root\$game.exe"
	$own = Start-Game 8
	Invoke-Restore 4 @{ GameId = $own.Id; GameStarted = $own.StartTime.AddMinutes(-5) }
	Assert "the lane's id on a game started at another time: not stopped" ($LASTEXITCODE -eq 0 -and $own.HasExited -and $own.ExitCode -eq 0 -and (Get-Told) -eq 1 -and (Test-Restored))

	$own = Start-Game 120; $count.released = 0
	Invoke-Restore 4
	Assert 'files already as in the backup: done at once, with a game still running' ($LASTEXITCODE -eq 0 -and -not $own.HasExited -and $count.released -eq 1)
	$own.Kill(); $own.WaitForExit()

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
