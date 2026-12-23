#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

// The aliases of quests that take a reference by its type in one location (the Creation Kit's "find in alias location by
// ref type", with a location the plugin names): Swan's Pond's quest takes the Boss of Swan's Pond, not Swan by name. The
// engine goes through the location's own list of typed references (TESQuest's alias fill, 1.11.240 +675D60, ID 2207851,
// fill type 2; the list, BGSLocation::specialRefs, by +67AD80, ID 2207884) and takes any one of them that the alias's flags
// let it have. So with several of the type there, a quest can start while one of them is left. Kept free of the game so
// it can be tested.
namespace LocTypeAliases
{
	// BGSRefAlias's fill of that kind (BGSRefAlias::FILL_TYPE::kFromAlias), and BGSLocAlias's of one named location.
	inline constexpr std::uint16_t REF_BY_LOC_TYPE = 2;
	inline constexpr std::uint16_t LOC_SPECIFIC = 1;

	struct Row
	{
		std::uint32_t quest = 0;
		std::uint32_t flags = 0;  // the alias's (RemoteEdits::ALIAS_OPTIONAL ...)
		std::size_t   group = 0;  // its type's references in its location (Group)
		std::uint32_t alias = 0;  // its ID in the quest
	};

	class Index
	{
	public:
		// One alias, and the references of its type in its location.
		void Add(std::uint32_t a_quest, std::uint32_t a_flags, std::vector<std::uint32_t> a_refs, std::uint32_t a_alias = 0)
		{
			if (a_refs.empty()) {
				return;
			}
			const Row row{ a_quest, a_flags, groups.size(), a_alias };
			for (const auto ref : a_refs) {
				byRef[ref].push_back(row);
			}
			groups.push_back(std::move(a_refs));
		}

		[[nodiscard]] std::span<const Row> Of(std::uint32_t a_ref) const
		{
			const auto it = byRef.find(a_ref);
			return it != byRef.end() ? std::span<const Row>{ it->second } : std::span<const Row>{};
		}

		// Whether the alias has no other reference to take than a_ref: a_canFill(ref) says one is left it could.
		template <class CanFill>
		[[nodiscard]] bool OnlyOne(const Row& a_row, std::uint32_t a_ref, CanFill&& a_canFill) const
		{
			for (const auto ref : groups.at(a_row.group)) {
				if (ref != a_ref && a_canFill(ref)) {
					return false;
				}
			}
			return true;
		}

		// Whether the alias needs a_ref: no other is left, or it is the one everybody's run of the quest has there (a_theirs, if known:
		// HandOver.h). Our run is started with that very one, so the others of its type are no help.
		template <class CanFill>
		[[nodiscard]] bool Needs(const Row& a_row, std::uint32_t a_ref, std::optional<std::uint32_t> a_theirs, CanFill&& a_canFill) const
		{
			return a_theirs == a_ref || OnlyOne(a_row, a_ref, a_canFill);
		}

		[[nodiscard]] std::size_t Refs() const { return byRef.size(); }
		[[nodiscard]] std::size_t Aliases() const { return groups.size(); }

	private:
		std::unordered_map<std::uint32_t, std::vector<Row>> byRef;
		std::vector<std::vector<std::uint32_t>>             groups;
	};
}
