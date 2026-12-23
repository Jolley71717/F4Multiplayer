ScriptName F4MPTest:ChoiceStages extends Quest Hidden Const
; The stages of F4MPTestChoice: 20 and 30 are the two answers.

Function Fragment_Stage_0010_Item_00()
	SetObjectiveDisplayed(10)
EndFunction

Function Fragment_Stage_0020_Item_00()
	SetObjectiveCompleted(10)
EndFunction

Function Fragment_Stage_0030_Item_00()
	SetObjectiveFailed(10)
EndFunction
