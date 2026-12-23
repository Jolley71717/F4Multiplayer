ScriptName F4MPTest:LineMove extends TopicInfo Hidden Const
; A line of dialogue that moves the player by its own script. No stage says so.

ObjectReference Property Place Auto Const

Function Fragment_Begin(ObjectReference akSpeakerRef)
	Game.GetPlayer().MoveTo(Place)
EndFunction
