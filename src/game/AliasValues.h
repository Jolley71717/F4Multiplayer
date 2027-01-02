#pragma once

#include "AliasPieces.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string_view>

// The value a script sets beside an alias as the player's built piece goes into it: that the desk is built, that the machine
// is ready. In a friend's game no script sets it, as the piece there is only a copy, put in by us (AliasFills.h). So we set it
// while the alias holds our copy, and take it back with it.
//
// - Taken back before every save, also when the alias itself can't be emptied just then: no save ever holds one of ours.
// - Left alone once something else is in the alias: a script of this game put it there, and its value too.
// - A machine is ready once the stage its script sets as it is built is done here. That the host's loses its power later
//   isn't told.
//
// Kept free of the game so it can be tested: tests/AliasValuesTests.cpp.
namespace AliasValues
{
	using AliasPieces::Alias;

	// The names in a script of the quest that holds the alias.
	struct Row
	{
		std::string_view alias;  // the property with the alias
		std::string_view value;  // a bool of the script's, or a property with a global
		std::string_view stage;  // the property with the stage; empty: none
	};

	inline constexpr std::array ROWS{
		Row{ "Alias_OverseerDesk", "DLC06OverseerDeskBuilt", "" },                            // DLC06WorkshopParent
		Row{ "Alias_ExperimentObject", "bExperimentObjectReady", "objectiveBuiltStage" },  // DLC06ExperimentQuestScript
	};

	// An Engine is what the game answers and does:
	//   bool Ready(const Alias&)        a row names the alias, and its stage, if any, is done
	//   bool Set(const Alias&, bool)    false: not taken now
	//   bool Others(const Alias&, std::uint32_t)   the alias holds something that isn't that copy of ours
	class Book
	{
	public:
		// a_ours: our copy in each alias now (AliasFills::Keeper::Ours).
		template <class Engine>
		void Look(Engine& a_engine, const std::map<Alias, std::uint32_t>& a_ours)
		{
			std::erase_if(_on, [&](const auto& a_on) { return !a_ours.contains(a_on.first) && Back(a_engine, a_on.first, a_on.second); });
			for (const auto& [alias, copy] : a_ours) {
				if (const auto on = _on.find(alias); on != _on.end()) {
					on->second = copy;
				} else if (a_engine.Ready(alias) && a_engine.Set(alias, true)) {
					_on.emplace(alias, copy);
				}
			}
		}

		// Every value taken back: on again by the next look.
		template <class Engine>
		void BeforeSave(Engine& a_engine)
		{
			std::erase_if(_on, [&](const auto& a_on) { return Back(a_engine, a_on.first, a_on.second); });
		}

		// Another world, whose save holds none of ours.
		void Loaded() { _on.clear(); }

		[[nodiscard]] bool        Idle() const { return _on.empty(); }
		[[nodiscard]] std::size_t Count() const { return _on.size(); }

	private:
		// Whether nothing of ours is left there.
		template <class Engine>
		bool Back(Engine& a_engine, const Alias& a_alias, std::uint32_t a_copy)
		{
			return a_engine.Others(a_alias, a_copy) || a_engine.Set(a_alias, false);
		}

		std::map<Alias, std::uint32_t> _on;  // our copy in the alias whose value we set
	};
}
