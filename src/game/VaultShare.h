#pragma once

// Vault 88's workbench and build areas for every player of a session that shares its quests (VaultRules.h says when). The
// press that puts a control board in opens them in that player's game alone; the others' games make the same call once the
// quest's stage is done there too. What is given stays the player's, in their own save. Main thread only.
namespace VaultShare
{
	// Each frame, in a session (a_inSession: welcomed) or out of one.
	void Frame(bool a_inSession);

	// A save was loaded, or a new game begun.
	void OnGameLoaded();
}
