# Puts a player's own mod files back after a lane ran on a test build, and only then lets the next run have the game.
#
#   & tools\fastlane-restore.ps1 -Backup <folder> -Plugins <...\Data\F4SE\Plugins>
#       [-GameId <id> -GameStarted <its StartTime>] [-OnRestored { ... }] [-TimeoutSeconds 1800] [-GameProcess Fallout4]
#
# For a script that deploys a build, starts the game and runs a lane: call it in the script's `finally`. The backup holds
# F4Multiplayer.dll, .pdb and .ini, and F4Multiplayer-dir, the mod's own folder.
#   1. stops the game the lane started, known by its process id and its start time (Windows uses ids again), and waits until
#      it is gone. One just stopped can take many seconds to go, and holds the dll until then: a script that waited 5 s
#      once left its test build installed for the next run. Without both values it stops nothing;
#   2. leaves any other running game alone, it may be the player's own with unsaved play. While one runs nothing is
#      copied. It says so once and waits, however long that takes: this wait does not count for -TimeoutSeconds;
#   3. copies the backup over the installed files, and compares every one of them with it by hash;
#   4. tries again until all match, for at most -TimeoutSeconds;
#   5. runs -OnRestored (where the script lets go of whatever keeps others off the game) only when they all match.
# Nothing is copied when the backup lacks one of the three files. Files the backup does not have are left alone.
#
# -OnRestored may call the caller's functions. A $script: variable in it is this script's, not the caller's.
#
# Exit code ($LASTEXITCODE): 0 restored, 1 not. After a 1, -OnRestored did not run: put the files back by hand.
[CmdletBinding(PositionalBinding = $false)]
param(
	[Parameter(Mandatory)][string]$Backup,
	[Parameter(Mandatory)][string]$Plugins,
	[int]$GameId,
	[datetime]$GameStarted = [datetime]::MinValue,
	[scriptblock]$OnRestored,
	[int]$TimeoutSeconds = 1800,
	[string]$GameProcess = 'Fallout4'
)
$ErrorActionPreference = 'Stop'

try {
	$from = (Resolve-Path -LiteralPath $Backup).ProviderPath.TrimEnd('\')
	$to = (Resolve-Path -LiteralPath $Plugins).ProviderPath.TrimEnd('\')
	$files = [ordered]@{}  # the backup's file -> where it goes
	foreach ($name in 'F4Multiplayer.dll', 'F4Multiplayer.pdb', 'F4Multiplayer.ini') {
		if (-not (Test-Path -LiteralPath "$from\$name" -PathType Leaf)) { throw "the backup has no $name" }
		$files["$from\$name"] = "$to\$name"
	}
	$dir = "$from\F4Multiplayer-dir"
	if (Test-Path -LiteralPath $dir) {
		foreach ($f in Get-ChildItem -LiteralPath $dir -Recurse -File -Force) { $files[$f.FullName] = "$to\F4Multiplayer" + $f.FullName.Substring($dir.Length) }
	}
} catch {
	Write-Host "NOT RESTORED: $_"
	exit 1
}

function Test-Same([string]$a, [string]$b) {
	(Test-Path -LiteralPath $b -PathType Leaf) -and (Get-FileHash -LiteralPath $a).Hash -eq (Get-FileHash -LiteralPath $b).Hash
}

# The lane's own game while it runs. The start time is compared to the second, so one passed as text still matches.
function Get-LaneGame {
	if (-not $GameId -or $GameStarted -eq [datetime]::MinValue) { return }
	Get-Process -Name $GameProcess -ErrorAction SilentlyContinue | Where-Object {
		$_.Id -eq $GameId -and $_.StartTime -and [Math]::Abs(($_.StartTime - $GameStarted).TotalSeconds) -lt 1
	}
}
function Get-Differing { @($files.Keys | Where-Object { -not (Test-Same $_ $files[$_]) }) }

if ([bool]$GameId -ne ($GameStarted -ne [datetime]::MinValue)) { Write-Host 'restore: -GameId and -GameStarted only count together, so no game is stopped' }
$deadline = (Get-Date).AddSeconds($TimeoutSeconds)
$why = ''
$restored = $false
$toldOther = $false
do {
	try {
		$lane = Get-LaneGame
		if ($lane) {
			$lane | Stop-Process -Force -ErrorAction SilentlyContinue
			for ($i = 0; $i -lt 30 -and (Get-LaneGame); $i++) { Start-Sleep -Seconds 1 }
			if (Get-LaneGame) { throw "the lane's $GameProcess is still running" }
		}
		foreach ($f in Get-Differing) {
			# Looked at before every file: a game can start between two of them.
			$waitFrom = Get-Date
			while ($other = @(Get-Process -Name $GameProcess -ErrorAction SilentlyContinue)) {
				if (-not $toldOther) {
					Write-Host "restore: a $GameProcess the lane did not start is running (id $($other.Id -join ', ')). It is left alone, and the files go back when it is closed"
					$toldOther = $true
				}
				Start-Sleep -Seconds 2
			}
			$deadline += (Get-Date) - $waitFrom
			[void](New-Item -ItemType Directory -Force (Split-Path $files[$f]))
			Copy-Item -LiteralPath $f -Destination $files[$f] -Force
		}
		$differ = @(Get-Differing)
		if ($differ) { throw "$($differ.Count) file(s) differ from the backup, first $($files[$differ[0]])" }
		$restored = $true
	} catch {
		if ("$_" -ne $why) { $why = "$_"; Write-Host "restore: $why (trying again)" }
		if ((Get-Date) -lt $deadline) { Start-Sleep -Seconds 2 }
	}
} while (-not $restored -and (Get-Date) -lt $deadline)

if (-not $restored) {
	Write-Host "NOT RESTORED after $TimeoutSeconds s: $why. Put $from back over $to by hand before anyone starts the game."
	exit 1
}
Write-Host "restored: $($files.Count) files, all as in the backup"
if ($OnRestored) { & $OnRestored }
exit 0
