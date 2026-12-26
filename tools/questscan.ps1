# questscan.ps1 [-Data <game Data folder>] [-SetsOther | -Moves | -Rules [-Files 2,3] | -PerGame | -Globals [-Quests <regex>] | -DisabledParents | -Companion | -Hostile | -HostileActors |
# -Quickstarts | -NeverSet [-Show <regex>] | -StoryEvents [-Quests <regex>] | -Own | -Harms | -Holds | -HoldRows | -GoesBack | -Goals | -WorkshopObjectives | -Imods | -Placements] [-Safe]: reads the game's own files (Fallout4.esm, DLCCoast.esm, DLCRobot.esm, DLCNukaWorld.esm and their script
# archives; nothing is written there) and lists every quest stage whose own fragment takes something from the player,
# unequips them or empties their inventory by a direct call on Game.GetPlayer() or a PlayerRef property, with whether a
# session shares the quest (what it does not see, such as calls through kmyQuest or a player alias, is listed in
# src/game/StageRules.h). src/game/StageRules.h's kPays rules (stages a friend's game never sets here) were checked
# against it; tests/StageRulesTests.cpp and QuestFilterTests.cpp hold what it found. With -SetsOther: the shared quests'
# stages whose fragment sets a stage of another quest, what src/game/StageRules.h's SETS_ANOTHER was made from. With -Targets too:
# src/game/StageTargets.h's rows, what each of those sets (made with -Safe). With
# -Moves: the shared quests' stages that move the player, by their own fragment, a script it calls or a stage of any
# quest it sets or starts (MQ202 300 sets MQ203 10, Kellogg's memories) or a scene it starts (the scene's fragments and
# the stages its phases set; MQ302Min 1600's charge-planted scene), what src/game/StageRules.h's kMoves is checked
# against. With -Rules: src/game/StageRules.h's RULES rows for the masters given by their File index (0 Fallout4.esm,
# 1 DLCCoast.esm, 2 DLCRobot.esm, 3 DLCNukaWorld.esm; the Automatron and Nuka-World rows were made so; a developer's
# quickstart, DEBUG in tools/questscan.cs, gets kDebug: never shared, and neither is what it sets, -Quickstarts; a stage
# that is each player's own, OWN there, gets kOwn, and -Own prints src/game/StageRules.h's OWN_STAGES rows, the same
# stages, by which the plugin tells an own stage from a payment). With -Harms: every stage
# that places something at the player (an explosion, creatures), kills or hurts them or casts on them, as -Moves walks
# them, tab-separated, for the stages OWN names (HarmScan's header says what each column is). With -Holds: what every quest
# stage takes from the player (controls, sight, a spell) and gives back, and with -HoldRows: src/game/StageRules.h's HOLDS. With -PerGame:
# the quests shared by their type that the story manager starts with targets each game picks itself,
# src/game/QuestFilter.h's PER_GAME. With -Safe: src/game/QuestFilter.h's SAFE (the quests the host's sQuests = safe
# shares, by the rule there; the quests in ALLOW_OUTCOMES in tools/questscan.cs pass it with stages that turn a faction
# on the player or give a settlement, by the maintainer's choice, ALLOW_STARTS lets some of them start a quest each
# game runs its own way and ALLOW_KICKOUTS lets a kick-out turn a companion on the player too), and what was left out
# and why; with -Safe -Rules, src/game/StageRules.h's RULES rows for
# those quests alone (-Files 0,1,2,3; a stage that makes the player a faction's enemy is no RULES row but -Hostile's;
# its stage 0 that is a developer's quickstart, kDebug); with -Safe -SetsOther or -Safe -Moves,
# those scans with them taken for shared.
# -Safe also lists src/game/QuestFilter.h's SILENT after SAFE (the quests the rule passes but for their objectives,
# less the ones denied by name, DENY_PATTERNS in tools/questscan.cs, or by hand, DENY_SILENT, each listed with why;
# -Rules and -SetsOther take them for shared too), and ends with the payments reached through a stage of any quest a
# friend's stage is set on, SAFE's, SILENT's or the story's, the dialogue quests' and the radiants' (a stage it sets
# that has a kPays row in src/game/StageRules.h, caps taken or the inventory emptied on the way, or any item taken by a
# stage of a quest no friend's stage is set on, whose rows were never read by hand; its
# SHARED_REACHES_PAYS is that count, which tests/StageRulesTests.cpp checks is 0).
# With -Globals: the globals each shared quest's stages read (GetValue/GetValueInt on a global property), itself or
# through the functions it calls and the stages it sets or starts, walked as -Moves walks them: per stage the chain to
# the first read, then every global the whole walk reads, each with the function that reads it; -Quests <regex> picks
# quests by editor ID whether shared or not. What src/game/StageRules.h's CARRIES (the globals a stage carries to the
# other players, Nuka-World's gang choice) was made from, and is checked complete against: -Globals -Quests
# '^DLC04MQ0[45]$'.
# The index of each master is src/game/StageRules.h's File. With -DisabledParents: writes src/game/DisabledParents.h (or
# -Out), the enable parents that a script of the game's own turns off somewhere, read from Fallout4.esm and every
# official add-on installed and their script archives (named in it: COVERED; ParentScan in tools/questscan.cs says how),
# and prints what it read; tests/EnableChainTests.cpp checks the table against what this scan found. With -Safe
# -Achievements: src/game/AchievementStages.h's rows, the shared quests' stages that award a Steam achievement
# (Game.AddAchievement) in their own fragment or reach one by stage sets alone (AchievementScan in tools/questscan.cs says
# how), with the stages left out because they reach an award only through a script function. Windows PowerShell
# 5.1 compiles the reader (tools/questscan.cs) on the fly. With -Companion: the companions' quests a session shares as side
# quests (src/game/QuestFilter.h's COMPANION_QUESTS), every quest with a kEach row in src/game/StageRules.h's RULES, and any
# given with -Quests file:hex (0:0229FE), every stage of theirs with what its fragment does and whether it is its companion
# owner's (kEach), its aliases and the stages that complete it, and RULES rows for them; its EACH rows are written by hand
# from the calls it lists (CompanionScan in tools/questscan.cs). -Function Script.Function (FollowersScript.AllowCompanion)
# prints a game script function's code, for reading what a call does by hand; -Actors base,base (NickValentine) prints the
# placed actors of those NPC bases from Fallout4.esm, for the references StageRules.h's DRIVERS name.
# With -Hostile: src/game/StageRules.h's HOSTILE rows, every shared quest's stage (SAFE's and SILENT's taken for shared)
# that turns a faction on the player, with that faction's form ID (HostileScan in tools/questscan.cs says how it is
# found); a friend's such stage waits in this game until none of that faction is near. After them, its DISMISSES rows:
# the HOSTILE stages that dismiss the faction's own companion too (the kick-outs; SafeScan.StageDismisses), with the companion
# (its quest and alias), so the player is warned once before such a stage takes the one following them, as in the game;
# a row's last column says whether the game dismisses only on a condition (CONDITIONAL in tools/questscan.cs: a function
# on the way that tests the story's state first), and such a row warns nobody.
# With -HostileActors: src/game/StageRules.h's HOSTILE_ACTORS rows, every shared quest's stage that turns one actor on
# the player with no faction's change (StartCombat on the player, the actor's Aggression set to 2 or more, the actor
# put into a PlayerEnemy faction), with the quest and the alias that hold the actor (ActorScan in tools/questscan.cs
# says how it is followed, and lists what it cannot follow), and what the alias is filled from when that is one actor in
# every game (a forced or placed reference, a unique actor), looked for while the alias is empty here, with the rows
# that have none listed; a friend's such stage waits until that actor is not near.
# With -Quickstarts: src/game/StageRules.h's QUICKSTART_SETS rows, every stage of a quest a friend's stage is set on that a
# developer's quickstart sets in the game it is typed in (DEBUG in tools/questscan.cs: the kDebug rows), as deep as its
# script goes (QuickstartScan and MoveScan.Sets there say how, and what they cannot follow, listed after the rows): a
# game where such a quickstart is done reports none of them.
# With -NeverSet: every stage with a fragment, of a quest a friend's stage is set on, that nothing the scan can see sets
# from play (no start-up stage, no dialogue's or scene's record, no script an attached record reaches, no other stage
# but one of the list itself: ParentScan's -NeverSet in tools/questscan.cs says how), with the designer's note on it and
# what its fragment does (moves the player, turns a faction, dismisses a companion, sets shared stages): what the
# developers' quickstarts (DEBUG, by hand) are checked against; its last lines say whether every kDebug stage is in the
# list and how many calls the scan could not name. -Show <regex on a quest's editor ID> lists each stage of the matching
# quests with what sets it instead.
# With -StoryEvents: the OnStory* event handlers (OnStoryScript and the like) in the scripts of the quests a friend's game
# starts with no story event (src/game/RadiantRules.h's radiants, common/AttackBook.h's attacks, the encounters shared by
# their run) or that a friend's stage reaches although an event starts them, and what each handler does with the event's
# values, what it sets and calls and what else reads that: a handler never runs in the friend's game (StoryEventScan in
# tools/questscan.cs says how). -Quests <regex on a quest's editor ID> adds quests to it.
# With -GoesBack: src/game/StageRules.h's GOES_BACK rows, where a quest whose stages are steps in order goes on from a
# lower stage after a higher one (a stage whose script sets a lower stage of its own quest that leaves an objective
# open: MS07 99 sets its 5; OrderScan in tools/questscan.cs says how), one row for each stage between the two that the
# quest goes on to afterwards (read by hand there, NEXT): a friend's such stage is then taken although it is below the
# quest's current stage.
# With -Goals (and -Safe): src/game/StageRules.h's OPEN_GOALS rows, the stages of goals that one stage shows together and
# that can be done in any order, each asking the same count or next stage (GoalScan in tools/questscan.cs says which): a
# friend's such stage is taken below the quest's current stage while its objective is still open.
# With -WorkshopObjectives: every quest's settlement objectives (WorkshopParentScript's workshopObjectives), which each
# game counts on its own workbench, with whether its count takes a completion back (rollbackObjective) and whether the
# done stage completes the objective itself, and src/game/WorkshopObjectives.h's KEPT rows (WorkshopObjectiveScan in
# tools/questscan.cs says which): in a session, where such a done stage is done, its objective is kept completed.
# With -Imods: the shared quests' stages that put an image-space effect on the screen (an ImageSpaceModifier applied, or
# the HUD put in memory mode), by their fragment, a script they call, a stage they set or a scene they start (ImodScan in
# tools/questscan.cs says how): what src/game/StageRules.h's SOLO rows were checked against (Kellogg's memory's
# PausedImod, MQ203 100 and 120, stays on in a friend's game that never runs the memory's way out).
# With -Placements: writes src/game/QuestPlacements.h (or -Out), every stage of a shared quest that moves an NPC to a marker in
# an interior and restrains it there, with the later stages that move or free it (PlaceScan in tools/questscan.cs says
# how); prints the rows, what else handles the same NPC (to be read by hand) and the stages left out with why.
# With -Facts -Quests 'Edid:stage,stage;Edid' (or all): for those stages (every stage of a quest named alone; with all, of
# every quest shared by its type, a finale or a dialogue quest), the facts the plugin's classifier (common/QuestClassifier.h)
# walks and this scan's verdicts on them (-Moves' walk, -Rules' wait, -Hostile's rows with no hand input), what
# tests/QuestClassifierTests.cpp checks the C++ walk against. They hold the game's script code as the walk reads it, so they
# are written outside the repository: to %TEMP%\F4MP-QuestFacts.txt (or -Out, which may not be in the repository but for its
# build folder); -PexOut <folder> copies the recorded scripts' .pex there too. With -Verdicts as well, only each stage's
# decision inputs and verdicts (the calls it reaches with the forms they touch, unordered; the verdicts), written to
# tests/data/QuestVerdicts.txt (or -Out). FactScan in tools/questscan.cs says what is recorded.
param([switch]$Companion, [string[]]$Quests, [string]$Function, [string[]]$Actors, [string]$Data = 'F:\SteamLibrary\steamapps\common\Fallout 4\Data', [switch]$SetsOther, [switch]$Targets, [switch]$Moves, [switch]$Rules,
	[string[]]$Files = @(2, 3), [switch]$PerGame, [switch]$Safe, [switch]$Holds, [switch]$HoldRows, [switch]$Harms, [switch]$Globals, [switch]$Achievements, [switch]$DisabledParents, [switch]$Hostile, [switch]$HostileActors, [switch]$Quickstarts, [switch]$NeverSet, [string]$Show = '', [switch]$StoryEvents, [switch]$Own, [switch]$GoesBack, [switch]$Goals, [switch]$WorkshopObjectives, [switch]$Imods, [switch]$Placements,
	[switch]$Facts, [switch]$Verdicts, [string]$PexOut = '',
	[string]$Out = (Join-Path $PSScriptRoot '..\src\game\DisabledParents.h'))
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition (Get-Content -Raw (Join-Path $PSScriptRoot 'questscan.cs')) -ReferencedAssemblies System.Core -Language CSharp
if ($DisabledParents) {
	$result = [ParentScan]::Run($Data)
	[IO.File]::WriteAllText([IO.Path]::GetFullPath($Out), $result.Header)  # ASCII, LF, as the repository keeps it
	$result.Report
	"# wrote $($result.Count) entries to $([IO.Path]::GetFullPath($Out))"
	return
}
$filter = Join-Path $PSScriptRoot '..\src\game\QuestFilter.h'
$radiants = Join-Path $PSScriptRoot '..\src\game\RadiantRules.h'
$stageRules = Join-Path $PSScriptRoot '..\src\game\StageRules.h'
if ($Facts) {
	$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..')).TrimEnd('\') + '\'
	if (-not $PSBoundParameters.ContainsKey('Out')) {
		$Out = if ($Verdicts) { Join-Path $repo 'tests\data\QuestVerdicts.txt' } else { Join-Path ([IO.Path]::GetTempPath()) 'F4MP-QuestFacts.txt' }
	}
	$Out = [IO.Path]::GetFullPath($Out)
	foreach ($path in @($Out, $(if ($PexOut) { [IO.Path]::GetFullPath($PexOut) + '\' }))) {
		if (-not $Verdicts -and $path -and $path.StartsWith($repo, [StringComparison]::OrdinalIgnoreCase) -and -not $path.StartsWith($repo + 'build\', [StringComparison]::OrdinalIgnoreCase)) {
			throw "-Facts writes the game's script code: $path is in the repository (write it outside it, or under build)"
		}
	}
	$text = [FactScan]::Run($Data, [string[]]$Quests, $(if ($Verdicts) { '' } else { $PexOut }), -not $Verdicts)
	[IO.File]::WriteAllText($Out, $text)  # ASCII, CRLF
	"# wrote $Out ($($text.Length) bytes)"
	return
}
if ($WorkshopObjectives) { [WorkshopObjectiveScan]::Run($Data); return }
if ($Imods) { [ImodScan]::Run($Data); return }
if ($Function) { [MoveScan]::Dump($Data, $Function); return }
if ($Actors) { [ParentScan]::Actors($Data, [string[]]$Actors); return }
if ($Companion) { [CompanionScan]::Run($Data, $filter, $stageRules, [string[]]$Quests); return }
if ($Globals) { [void][SafeScan]::Load($Data, $filter, $radiants, $stageRules); [GlobalScan]::Run(($Quests -join '|')); return }  # one -Quests for both scans: a list here is alternatives
if ($StoryEvents) { [void][SafeScan]::Load($Data, $filter, $radiants, $stageRules); [StoryEventScan]::Run($radiants, (Join-Path $PSScriptRoot '..\common\AttackBook.h'), ($Quests -join '|')); return }
if ($Safe -and -not ($Rules -or $SetsOther -or $Moves -or $Achievements -or $Hostile -or $Quickstarts -or $NeverSet -or $Own -or $GoesBack -or $Goals -or $HostileActors)) { [SafeScan]::Run($Data, $filter, $radiants, $stageRules); return }
if ($Safe -or $Hostile -or $Quickstarts -or $NeverSet -or $Own -or $GoesBack -or $Goals -or $HostileActors) { [void][SafeScan]::Load($Data, $filter, $radiants, $stageRules) }
if ($Placements) {
	[void][SafeScan]::Load($Data, $filter, $radiants, $stageRules)
	if (-not $PSBoundParameters.ContainsKey('Out')) { $Out = Join-Path $PSScriptRoot '..\src\game\QuestPlacements.h' }
	$result = [PlaceScan]::Run($Data)
	[IO.File]::WriteAllText([IO.Path]::GetFullPath($Out), $result.Header)  # ASCII, LF, as the repository keeps it
	$result.Report
	"# wrote $($result.Count) rows to $([IO.Path]::GetFullPath($Out))"
	return
}
if ($Holds) { [HoldScan]::Run($Data); return }
if ($HoldRows) { [HoldScan]::Rows($Data); return }
if ($Harms) { [HarmScan]::Run($Data); return }
if ($Own) { [RuleScan]::OwnStages($Data); return }
if ($Hostile) { [HostileScan]::Run($Data); return }
if ($HostileActors) { [ActorScan]::Run($Data); return }
if ($Quickstarts) { [QuickstartScan]::Run($Data); return }
if ($GoesBack) { [OrderScan]::Run($Data); return }
if ($Goals) { [GoalScan]::Run($Data); return }
if ($NeverSet) { [ParentScan]::NeverSet($Data, $Show); return }
if ($Moves) { [MoveScan]::Run($Data) }
elseif ($SetsOther) { [CrossScan]::Run($Data, [bool]$Targets) }
elseif ($Rules) { [RuleScan]::Run($Data, [int[]]($Files -split ','), [bool]$Safe) }  # split: under powershell -File, -Files 0,1,2,3 is one string (as int[] it reads 123)
elseif ($PerGame) { [PerGameScan]::Run($Data, $radiants) }
elseif ($Achievements) { [AchievementScan]::Run($Data) }
else { [QuestScan]::Run($Data) }
