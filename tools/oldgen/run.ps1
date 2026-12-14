<#
.SYNOPSIS
  Sorts the engine addresses the plugin uses into known, matched and by-hand for old-gen 1.10.163 (tools/oldgen/README.md).

.DESCRIPTION
  Builds Pe.cs and Match.cs with the Visual Studio Build Tools' C# compiler and runs them on your own copies of the two
  games and their Address Library files. Writes map.tsv, sites.tsv and report.txt to -Out: IDs, names and counts only.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools/oldgen/run.ps1 -OldExe D:\oldgen\Fallout4.decoded.exe -OldBin D:\oldgen\version-1-10-163-0.bin
#>
param(
	[Parameter(Mandatory)] [string]$OldExe,
	[Parameter(Mandatory)] [string]$OldBin,
	[string]$Game = 'C:\Program Files (x86)\Steam\steamapps\common\Fallout 4',
	[string]$Repo = '',
	[string]$Out = "$env:TEMP\f4mp-oldgen",
	[string]$Sites = ''
)
$ErrorActionPreference = 'Stop'
# Windows PowerShell has no $PSScriptRoot in param defaults.
if (-not $Repo) { $Repo = (Resolve-Path "$PSScriptRoot\..\..").Path }
$exe = Join-Path $Game 'Fallout4.exe'
$bin = Join-Path $Game 'Data\F4SE\Plugins\version-1-11-240-0.bin'
$dll = Join-Path $Repo 'build\windows\x64\releasedbg\F4Multiplayer.dll'
foreach ($p in @($OldExe, $OldBin, $exe, $bin)) { if (-not (Test-Path -LiteralPath $p)) { throw "not found: $p" } }
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$csc = & $vswhere -latest -products * -find 'MSBuild\**\Roslyn\csc.exe' | Select-Object -First 1
if (-not $csc) { throw 'no C# compiler: the Visual Studio Build Tools have one (MSBuild\Current\Bin\Roslyn)' }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$tool = Join-Path $Out 'oldgen-match.exe'
& $csc /nologo /optimize+ /platform:x64 "/out:$tool" (Join-Path $PSScriptRoot 'Pe.cs') (Join-Path $PSScriptRoot 'Match.cs')
if ($LASTEXITCODE -ne 0) { throw 'the matcher did not build' }
$arguments = @('-repo', $Repo, '-new-exe', $exe, '-old-exe', $OldExe, '-new-bin', $bin, '-old-bin', $OldBin, '-out', $Out)
if (Test-Path -LiteralPath $dll) { $arguments += @('-dll', $dll) } else { Write-Warning "no built plugin at ${dll}: CommonLibF4's IDs are left out" }
if ($Sites) { $arguments += @('-sites', $Sites) }
& $tool @arguments
exit $LASTEXITCODE
