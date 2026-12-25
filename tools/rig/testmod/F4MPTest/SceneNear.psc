ScriptName F4MPTest:SceneNear extends Scene Hidden Const
; Two scenes that move the player to the spot StoryQuest.Mark took, in the open, and by the second then into a vertibird there.

Function Fragment_Begin()
	F4MPTest:StoryQuest story = GetOwningQuest() as F4MPTest:StoryQuest
	Game.GetPlayer().MoveTo(story.Spot)
	story.Board()
EndFunction
