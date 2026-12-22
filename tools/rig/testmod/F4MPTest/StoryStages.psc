ScriptName F4MPTest:StoryStages extends Quest Hidden Const
; The stages of F4MPTestStory. Each does one thing (README.md).

ObjectReference Property PlaceA Auto Const
ObjectReference Property PlaceB Auto Const
Faction Property TestFoes Auto Const
Faction Property PlayerFaction Auto Const

Function Fragment_Stage_0010_Item_00()
	SetObjectiveDisplayed(10)
EndFunction

Function Fragment_Stage_0020_Item_00()
	Game.GetPlayer().MoveTo(PlaceA)
EndFunction

Function Fragment_Stage_0021_Item_00()
	Game.GetPlayer().MoveTo(PlaceB)
EndFunction

Function Fragment_Stage_0022_Item_00()
	Game.GetPlayer().MoveTo(PlaceA)
EndFunction

Function Fragment_Stage_0023_Item_00()
	Game.GetPlayer().MoveTo(PlaceB)
EndFunction

Function Fragment_Stage_0024_Item_00()
	Game.GetPlayer().MoveTo(PlaceA)
EndFunction

Function Fragment_Stage_0025_Item_00()
	Game.GetPlayer().MoveTo(PlaceB)
EndFunction

Function Fragment_Stage_0050_Item_00()
	((self as Quest) as F4MPTest:StoryQuest).PlaceFoe()
EndFunction

Function Fragment_Stage_0060_Item_00()
	TestFoes.SetEnemy(PlayerFaction)
EndFunction

Function Fragment_Stage_0070_Item_00()
	Game.GetPlayer().MoveTo(PlaceA)
EndFunction

Function Fragment_Stage_0080_Item_00()
	Game.GetPlayer().MoveTo(PlaceB)
EndFunction

Function Fragment_Stage_0090_Item_00()
	((self as Quest) as F4MPTest:StoryQuest).RunMission()
EndFunction

; The game refuses the first and the last by their conditions. One that ran all the same would be seen by its move.
Function Fragment_Stage_0096_Item_00()
	Game.GetPlayer().MoveTo(PlaceB)
EndFunction

Function Fragment_Stage_0096_Item_01()
	((self as Quest) as F4MPTest:StoryQuest).RunSecondMission()
EndFunction

Function Fragment_Stage_0096_Item_02()
	Game.GetPlayer().MoveTo(PlaceB)
EndFunction

Function Fragment_Stage_0097_Item_00()
	((self as Quest) as F4MPTest:StoryQuest).EndMission()
EndFunction

Function Fragment_Stage_0095_Item_00()
	((self as Quest) as F4MPTest:StoryQuest).EndMission()
EndFunction

Function Fragment_Stage_0098_Item_00()
	Game.GetPlayer().MoveTo(PlaceB)
EndFunction

Function Fragment_Stage_0100_Item_00()
	CompleteAllObjectives()
EndFunction
