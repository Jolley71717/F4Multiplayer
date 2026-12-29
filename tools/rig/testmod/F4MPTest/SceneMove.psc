ScriptName F4MPTest:SceneMove extends Scene Hidden Const
; A scene that moves the player by its own script. No stage says so.

ObjectReference Property Place Auto Const

Function Fragment_Begin()
	Game.GetPlayer().MoveTo(Place)
EndFunction
