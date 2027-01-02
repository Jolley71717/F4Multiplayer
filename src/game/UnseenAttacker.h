#pragma once

#include "Protocol.h"
#include "game/SpawnBook.h"
#include "net/PlayerHitRules.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

// Why the NPC that hit our stand-in in a friend's game is not to be seen here, for the log: "something I can't see hits me"
// has several causes that looked alike in it. Session has the hit and what of the friends' NPCs our game lacks, Spawns what
// became of a shared one (Spawns::CopyState); the words, and how often they are said, are here. Pure.
namespace UnseenAttacker
{
	enum class Why : std::uint8_t
	{
		kNoPlugin,   // it is of a plugin our game lacks, or stands in a place of one
		kTooFar,     // past SpawnBook::PLACE_RANGE of our player, or in another place: no copy yet
		kWaits,      // a copy is about to be placed
		kTwin,       // held back for the twin of it our own game made
		kNotPlaced,  // no copy for another reason of SpawnBook's
		kNoBody,     // our copy is there, and has nothing to see
		kNeverTold,  // no game told ours of it
		kNotLoaded,  // a plugin's own reference, which our game has not loaded
		kSeenWrong,  // here, but dead, in another cell, or past a weapon's range
	};

	// What became of a friend's shared NPC here (Spawns::CopyState). why: kUnknown when our book has none under its id.
	struct Copy
	{
		SpawnBook::Theirs::Why why = SpawnBook::Theirs::Why::kUnknown;
		float                  fromUs = 0.0f;  // how far from our player its owner's game has it: NaN in another place
	};

	struct Facts
	{
		std::uint32_t         attacker = 0;  // by the friend's word of it: an id of the session when our game lacks its plugin
		PlayerHits::Attacker  state = PlayerHits::Attacker::kNotHere;
		std::string_view      lacked;  // the plugin it, its base or its place is of, when our game lacks that one
		Copy                  copy;    // of a spawn
	};

	constexpr Why Of(const Facts& a_facts)
	{
		using State = PlayerHits::Attacker;
		using Book = SpawnBook::Theirs::Why;
		if (a_facts.state == State::kDead || a_facts.state == State::kElsewhere || a_facts.state == State::kFar) {
			return Why::kSeenWrong;
		}
		if (!a_facts.lacked.empty() || a_facts.state == State::kUnnamed) {
			return Why::kNoPlugin;
		}
		if (a_facts.copy.why == Book::kUnknown) {
			return Protocol::IsSpawnRef(a_facts.attacker) ? Why::kNeverTold : Why::kNotLoaded;
		}
		switch (a_facts.copy.why) {
		case Book::kFarFromUs:
			return Why::kTooFar;
		case Book::kPlace:
		case Book::kRollWait:
		case Book::kRetryWait:
			return Why::kWaits;
		case Book::kTwinHeld:
			return Why::kTwin;
		case Book::kHasCopy:
			return Why::kNoBody;
		default:
			return Why::kNotPlaced;
		}
	}

	// The same in words, to follow "here: ".
	inline std::string Text(const Facts& a_facts)
	{
		switch (Of(a_facts)) {
		case Why::kNoPlugin:
			return a_facts.lacked.empty() ? std::string{ "it is of a plugin our game lacks" } : std::format("our game lacks its plugin {}", a_facts.lacked);
		case Why::kTooFar:
			return std::isfinite(a_facts.copy.fromUs) ?
			           std::format("it is too far off for a copy, {:.0f} units from our player (copies are placed within {:.0f})", a_facts.copy.fromUs, SpawnBook::PLACE_RANGE) :
			           std::string{ "their game has it in another place than our player" };
		case Why::kWaits:
			return std::format("its copy waits to be placed ({})", SpawnBook::Theirs::WhyName(a_facts.copy.why));
		case Why::kTwin:
			return "it is held back for its twin, which our own game made";
		case Why::kNotPlaced:
			return std::format("it has no copy: {}", SpawnBook::Theirs::WhyName(a_facts.copy.why));
		case Why::kNoBody:
			return "our copy of it is not loaded";
		case Why::kNeverTold:
			return "our game was never told of it";
		case Why::kNotLoaded:
			return "our game has not loaded it";
		case Why::kSeenWrong:
			return PlayerHits::Name(a_facts.state);
		}
		return "?";
	}

	// Which lines were said: one for each NPC and reason, MOST in all while the game runs.
	class Said
	{
	public:
		static constexpr std::size_t MOST = 40;

		bool First(std::uint32_t a_attacker, Why a_why) { return said.size() < MOST && said.emplace(a_attacker, a_why).second; }

	private:
		std::set<std::pair<std::uint32_t, Why>> said;
	};

	// Friends' spawns whose news never reached our book, as our game lacks a plugin of theirs: by spawn id, its name.
	class Lacked
	{
	public:
		static constexpr std::size_t MOST = 512;

		void Dropped(std::uint32_t a_id, std::string a_plugin)
		{
			if (plugins.size() >= MOST && !plugins.contains(a_id)) {
				plugins.clear();
			}
			plugins.insert_or_assign(a_id, std::move(a_plugin));
		}

		// Another is shared under that id, or the one that was is over.
		void Forget(std::uint32_t a_id) { plugins.erase(a_id); }
		void Clear() { plugins.clear(); }

		[[nodiscard]] std::string_view PluginOf(std::uint32_t a_id) const
		{
			const auto it = plugins.find(a_id);
			return it != plugins.end() ? std::string_view{ it->second } : std::string_view{};
		}

	private:
		std::unordered_map<std::uint32_t, std::string> plugins;
	};
}
