#pragma once

#include <cstdint>
#include <optional>

// What belongs to a quest of the host's plan (StoryShare.h) counts as the game's own: its lines, the enemies it makes, the
// people it still needs. What belongs to any other quest of a mod counts as it always did, which is not at all. Game-free.
namespace PlannedQuests
{
	// A quest: made by the game's own files (Official.h), or in the plan and the same here (StoryShare::Shares).
	constexpr bool Counts(bool a_official, bool a_shared)
	{
		return a_official || a_shared;
	}

	struct LineFacts
	{
		bool official = false;      // the line was made by the game's own files
		bool made = false;          // made as the game ran (FF......): no recording of its own
		bool questKnown = false;    // our game has the line in memory, and with it its quest
		bool questShared = false;   // that quest is in the plan and the same here
		bool pluginShared = false;  // ... or one of the plugin's quests is
	};

	// Whether a friend's spoken line is heard here. A quest's lines are in memory as the quest needs them, so a line we
	// don't have can't be asked for its quest. It goes by its plugin then: all that comes of it is a sound.
	constexpr bool LineCounts(const LineFacts& a_line)
	{
		if (a_line.official) {
			return true;
		}
		return !a_line.made && (a_line.questKnown ? a_line.questShared : a_line.pluginShared);
	}

	// The voice it is said in: a mod's voice only for a line that counts by the plan. The game's own lines keep to the
	// game's own voices, as ever.
	constexpr bool VoiceCounts(const LineFacts& a_line, bool a_voiceOfficial, bool a_voiceMade)
	{
		return a_voiceOfficial || (!a_line.official && !a_voiceMade && LineCounts(a_line));
	}

	// Something read once from every quest that counts, and again when the plan is another (StoryShare::Revision).
	class ReadFor
	{
	public:
		bool Stale(std::uint32_t a_revision) const { return !revision || *revision != a_revision; }
		void Read(std::uint32_t a_revision) { revision = a_revision; }

	private:
		std::optional<std::uint32_t> revision;
	};
}
