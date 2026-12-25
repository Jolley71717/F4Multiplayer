#pragma once

#include "Name.h"
#include "Protocol.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

// The name a player gave an NPC of theirs: a robot named at Automatron's robot workbench, or a companion a mod
// lets them name. The game keeps it on the reference (its text display data) and every place that shows the NPC's name
// reads it there, so a friend's copy needs only the text. The game that runs the NPC says it (Protocol::NpcName), the
// server cleans it, keeps the session's and passes it on.
//
// Free of the game, so the tests run all of it. The server and the receiving game clean the text the same way.
namespace NpcNames
{
	// The name field of the workbench sets no limit in the game's code (+A5E400, ID 2223002). Several texts the game builds
	// around a name go into 260 bytes (+AF3F00, ID 2224369, "%s-%u"), so a name from another game stays well below that.
	inline constexpr std::size_t MAX_CHARACTERS = 64;

	// a_text as another player's game may show it: Name::Sanitize (whole UTF-8 characters, no control or hidden ones, no
	// < or >, so neither HTML nor the game's <Alias=...> replacement is left), and besides
	// - no $: the game's text fields look a $KEY up in the translation files;
	// - no %: nothing says the game never puts such a text together with a format of its own;
	// - no & that a ; follows: an HTML entity (&lt;) would be read back into the character left out above.
	// At most MAX_CHARACTERS characters and Protocol::MAX_NPC_NAME_LENGTH bytes. "" when nothing is left.
	[[nodiscard]] inline std::string Clean(std::string_view a_text)
	{
		std::string kept;
		kept.reserve(a_text.size());
		for (std::size_t at = 0; at < a_text.size(); ++at) {
			const char c = a_text[at];
			if (c == '$' || c == '%' || (c == '&' && a_text.find(';', at) != std::string_view::npos)) {
				continue;
			}
			kept.push_back(c);
		}
		const auto name = Name::Sanitize(kept, MAX_CHARACTERS);
		return Name::Sanitize(Protocol::Utf8Prefix(name, Protocol::MAX_NPC_NAME_LENGTH), MAX_CHARACTERS);  // a cut may end in a space
	}

	// NPCs with a name kept, for the session's life and never saved: the games say theirs again after a restart.
	inline constexpr std::size_t MAX_NAMES = 1024;

	enum class Verdict : std::uint8_t
	{
		kSame,     // the session's name already: nobody is told
		kKept,     // the session's now, told to the others
		kCleared,  // it has no name of a player's any more, told to the others
		kRefused,  // another game's, and no change its player made: the session's goes back to the sender
		kFull,     // no room: dropped
	};

	// The session's names. As a robot's parts (SessionBuilds.h), the first game's name stands, so an NPC handed to a game
	// whose own copy has no name, or another one, doesn't lose it. It is replaced by the game that set it, by the player
	// whose companion the NPC is, or by a name changed while the sender's game ran it (Protocol::NpcName::changed).
	class Book
	{
	public:
		Verdict Judge(std::uint32_t a_playerId, bool a_companionOwner, const Protocol::NpcName& a_report)
		{
			const auto it = names.find(a_report.refId);
			if (it == names.end()) {
				if (a_report.name.empty()) {
					return Verdict::kSame;
				}
				if (names.size() >= MAX_NAMES) {
					return Verdict::kFull;
				}
				names.emplace(a_report.refId, Kept{ a_playerId, a_report.name });
				return Verdict::kKept;
			}
			if (it->second.name == a_report.name) {
				return Verdict::kSame;
			}
			if (it->second.playerId != a_playerId && !a_companionOwner && !a_report.changed) {
				return Verdict::kRefused;
			}
			if (a_report.name.empty()) {
				names.erase(it);
				return Verdict::kCleared;
			}
			it->second = { a_playerId, a_report.name };
			return Verdict::kKept;
		}

		struct Kept
		{
			std::uint32_t playerId = 0;  // whose game said it last
			std::string   name;
		};

		[[nodiscard]] const Kept* Find(std::uint32_t a_refId) const
		{
			const auto it = names.find(a_refId);
			return it != names.end() ? &it->second : nullptr;
		}

		// What a joiner is told.
		[[nodiscard]] const std::unordered_map<std::uint32_t, Kept>& All() const { return names; }

		// It died, or its spawn is over: the next NPC under its id is another.
		void Forget(std::uint32_t a_refId) { names.erase(a_refId); }

		void Clear() { names.clear(); }

	private:
		std::unordered_map<std::uint32_t, Kept> names;
	};
}
