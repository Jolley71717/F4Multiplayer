# Builds the test plugin (README.md) into build\testmod: F4MPTest.esp and "F4MPTest - Main.ba2". Needs the Creation Kit's
# Papyrus compiler and the game's own script sources (Data\Scripts\Source\Base, or -Sources). Changes nothing in the game.
#   tools\rig\testmod\build.ps1 [-GamePath <Fallout 4>] [-Sources <the Base folder>]
param([string]$GamePath = 'C:\Program Files (x86)\Steam\steamapps\common\Fallout 4', [string]$Sources = '')
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$compiler = Join-Path $GamePath 'Papyrus Compiler\PapyrusCompiler.exe'
if (-not (Test-Path $compiler)) { throw 'The Papyrus compiler is not there: install the Creation Kit, or bring build\testmod from a PC that has it' }
if (-not $Sources) { $Sources = Join-Path $GamePath 'Data\Scripts\Source\Base' }
$flags = Join-Path $Sources 'Institute_Papyrus_Flags.flg'
if (-not (Test-Path $flags)) { throw "The game's script sources are not in $Sources (-Sources)" }
$out = Join-Path $root 'build\testmod'
$scripts = Join-Path $out 'scripts'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory -Force $scripts | Out-Null
foreach ($name in 'StoryQuest', 'StoryStages', 'SceneMove', 'SceneNear', 'LineMove', 'ChoiceStages', 'GoalsQuest', 'GoalsStages', 'PicksStages') {
	$said = & $compiler "F4MPTest:$name" "-f=$flags" "-i=$PSScriptRoot;$Sources" "-o=$scripts" -op -r -final 2>&1 | Out-String
	if (-not (Test-Path (Join-Path $scripts "F4MPTest\$name.pex"))) { throw "$name did not compile:`n$said" }
}
Add-Type -TypeDefinition ([IO.File]::ReadAllText((Join-Path $PSScriptRoot 'make.cs')))
[TestMod]::Write((Join-Path $scripts 'F4MPTest'), $out)
foreach ($f in 'F4MPTest.esp', 'F4MPTest - Main.ba2') { '{0}  {1}' -f (Get-FileHash (Join-Path $out $f)).Hash.ToLower(), $f }
