ScriptName F4MPTest:StoryQuest extends Quest
; F4Multiplayer's test quest: a foe beside the player for 40 s, so a stage that turns its faction on the player has to wait,
; and the scene and the line that move the player, called from the console (cqf F4MPTestStory RunScene) so no stage is in it.

Faction Property TestFoes Auto Const
ActorBase Property Foe Auto Const
Scene Property MovingScene Auto Const
Topic Property MovingLine Auto Const
Scene Property NearScene Auto Const
Scene Property BoardingScene Auto Const
ObjectReference Property PlaceA Auto Const
ImageSpaceModifier Property HeldBlack Auto Const

InputEnableLayer layer

ObjectReference placed

; Where the player stood at Mark, and the vertibird RunBoarding puts beside it
ObjectReference Property Spot Auto Hidden
Actor bird

Function RunScene()
	MovingScene.Start()
EndFunction

Function RunLine()
	Game.GetPlayer().Say(MovingLine, None, True)
EndFunction

; The three below are for a move within the loaded cells (rig plan ride-moves). An XMarker is left where the player stands.
Function Mark()
	Spot = Game.GetPlayer().PlaceAtMe(Game.GetFormFromFile(0x0000003B, "Fallout4.esm"), 1, True)
EndFunction

Function RunNear()
	bird = None
	NearScene.Start()
EndFunction

; The scene's script moves the player and has them board in the same go. The bird is there and loaded before.
Function RunBoarding()
	bird = Spot.PlaceActorAtMe(Game.GetFormFromFile(0x00109488, "Fallout4.esm") as ActorBase)
	bird.SetPosition(Spot.GetPositionX(), Spot.GetPositionY() + 900.0, Spot.GetPositionZ())
	int tries = 0
	While !bird.Is3DLoaded() && tries < 40
		Utility.Wait(0.5)
		tries += 1
	EndWhile
	Utility.Wait(4.0)
	BoardingScene.Start()
EndFunction

Function Board()
	If bird
		bird.Activate(Game.GetPlayer())
	EndIf
EndFunction

; The shape missions have: a wait nobody can read off the script, the controls, a black screen, the move, a loop until the place
; is there, and a later stage that gives it all back. Someone who joins late is not moved, so for them the place never loads.
Function RunMission()
	TakeAlong()
	SetStage(95)
EndFunction

; The same, by the one entry of a stage that the game runs of three.
Function RunSecondMission()
	TakeAlong()
	SetStage(97)
EndFunction

Function TakeAlong()
	Utility.Wait(Utility.RandomFloat(12.0, 14.0))
	layer = InputEnableLayer.Create()
	layer.DisablePlayerControls()
	HeldBlack.Apply()
	Game.GetPlayer().MoveTo(PlaceA)
	While !PlaceA.Is3DLoaded()
		Utility.Wait(0.5)
	EndWhile
EndFunction

Function EndMission()
	HeldBlack.Remove()
	If layer
		layer.EnablePlayerControls()
		layer.Delete()
		layer = None
	EndIf
EndFunction

; A script's start of another plugin's quest that picks by chance: DLC06MQ04 of the Vault-Tec Workshop, where it is there
; (cqf F4MPTestStory StartVaultQuest).
Function StartVaultQuest()
	Quest vault = Game.GetFormFromFile(0x00004F65, "DLCworkshop03.esm") as Quest
	If vault
		vault.Start()
	EndIf
EndFunction

; A script's start of our own quest that picks by chance (cqf F4MPTestStory StartPicksQuest).
Function StartPicksQuest()
	(Game.GetFormFromFile(0x00000807, "F4MPTest.esp") as Quest).Start()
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
