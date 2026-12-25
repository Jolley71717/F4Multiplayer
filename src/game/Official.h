#pragma once

#include "game/OfficialFiles.h"

#include <string>
#include <vector>

// Whether a form comes from the game's own files (Fallout4.esm, the official add-ons and Bethesda's Creations: the rule
// is OfficialFiles.h's, the game's own). Quest stages and spoken lines are shared only for those: a stage set on a quest
// from somebody's mod runs that mod's scripts in a game that never reached it (a report had two players with a story
// mod lose their Pip-Boy and weapons, and crash in its dialogue), and a mod's topic said aloud does the same. A Creation
// is the game's own as the official add-ons are: joining compares load orders, light plugins too, so both games have it
// (src/net/ModDiff.h), unless the host lets it differ (SetLetDiffer), and then it is not counted.
namespace Official
{
	// Whether the plugin is one of the game's own. Any thread.
	bool IsOfficialFile(const RE::TESFile* a_file);

	// The plugin that made the form is one of the game's own (a later plugin may have changed it).
	bool IsOfficialForm(const RE::TESForm* a_form);

	// The plugin that made the form and every plugin that changes it are the game's own: what the record says (an
	// enable parent, a flag) is the game's, as it is in every game with those files.
	bool IsOfficialThroughout(const RE::TESForm* a_form);

	// A form's id as the plugin a_file numbers it (OfficialFiles::LocalId: a light plugin's last 12 bits).
	std::uint32_t LocalId(const RE::TESFile* a_file, std::uint32_t a_formId);

	// The plugins the session's host lets differ (sIgnoredPlugins: our own as a host, the host's from kLoadOrder as a
	// joiner; none once we leave). A Creation among them is not the game's own here.
	void SetLetDiffer(std::vector<std::string> a_names);
}
