ScriptName F4MPTest:GoalsStages extends Quest Hidden Const
; The stages of F4MPTestGoals: 10 shows its goals at once, 20, 30 and 40 each do one of three, in any order.

Function Fragment_Stage_0010_Item_00()
	SetObjectiveDisplayed(12)
	SetObjectiveDisplayed(20)
	SetObjectiveDisplayed(30)
	SetObjectiveDisplayed(40)
EndFunction

; It takes something of the player's, so a game past it isn't given it late.
Function Fragment_Stage_0012_Item_00()
	SetObjectiveCompleted(12)
	Game.RemovePlayerCaps(1)
EndFunction

Function Fragment_Stage_0020_Item_00()
	SetObjectiveCompleted(20)
	((self as Quest) as F4MPTest:GoalsQuest).Placed()
EndFunction

Function Fragment_Stage_0030_Item_00()
	SetObjectiveCompleted(30)
	((self as Quest) as F4MPTest:GoalsQuest).Placed()
EndFunction

Function Fragment_Stage_0040_Item_00()
	SetObjectiveCompleted(40)
	((self as Quest) as F4MPTest:GoalsQuest).Placed()
EndFunction

Function Fragment_Stage_0050_Item_00()
EndFunction
