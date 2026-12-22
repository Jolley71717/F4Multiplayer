ScriptName F4MPTest:StoryQuest extends Quest
; F4Multiplayer's test quest: a foe beside the player for 40 s, so a stage that turns its faction on the player has to wait,
; and the scene and the line that move the player, called from the console (cqf F4MPTestStory RunScene) so no stage is in it.

Faction Property TestFoes Auto Const
ActorBase Property Foe Auto Const
Scene Property MovingScene Auto Const
Topic Property MovingLine Auto Const

ObjectReference placed

Function RunScene()
	MovingScene.Start()
EndFunction

Function RunLine()
	Game.GetPlayer().Say(MovingLine, None, True)
EndFunction

Function PlaceFoe()
	placed = Game.GetPlayer().PlaceAtMe(Foe)
	Actor who = placed as Actor
	If who
		who.AddToFaction(TestFoes)
		StartTimer(40.0, 1)
	EndIf
EndFunction

Event OnTimer(int aiTimerID)
	If placed
		placed.Disable()
		placed.Delete()
		placed = None
	EndIf
EndEvent
