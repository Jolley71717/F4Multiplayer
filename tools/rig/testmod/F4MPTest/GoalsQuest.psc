ScriptName F4MPTest:GoalsQuest extends Quest
; Counts the goals of F4MPTestGoals: at the third the quest goes on. A game that misses one, or counts one twice, shows it here.

int placed = 0

Function Placed()
	placed += 1
	If placed == 3
		SetStage(50)
	EndIf
EndFunction
