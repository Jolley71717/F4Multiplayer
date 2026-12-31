#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The numbers that stand for weapons and armor in the shared pile (common/StoragePile.h, common/StorageBook.h), which counts
// items by a 32-bit id. Two guns of one base differ in their mods, name and condition, so a base's form ID is not enough: each
// distinct gun (a class) gets a number of its own, and the pile counts that.
//
// - What makes a class is what makes one for a gift (GiftBook::Class, src/game/GiftBook.h): the base, the mods' form IDs in any
//   order, the name and the condition to the percent. The object template the mods came from is carried for building the copy,
//   but two items that differ only in it are the same thing.
// - The first item seen of a class is the one kept, whole: every later one is handed out as that one.
// - A number is a place in the table, so it never changes and none is ever given back: the pile and the session's log hold it.
//   Numbers lie where the game puts what it makes at runtime (top byte 0xFF). No such base is ever shared, so a number is never
//   mistaken for a plugin's item.
//
// Kept free of the game, the server's loop and the wire so it can be tested (tests/GearTableTests.cpp).
namespace GearTable
{
	// The wire's, as its decoders need them (Protocol::GearNames, GearNumbers).
	inline constexpr std::uint32_t FIRST = Protocol::FIRST_GEAR_NUMBER;
	inline constexpr std::size_t   MAX_ENTRIES = Protocol::MAX_GEAR_NUMBERS;
	inline constexpr std::uint16_t NO_TEMPLATE = Protocol::NO_GEAR_TEMPLATE;

	// One class, as the first item of it was.
	using Entry = Protocol::GearEntry;

	// A condition of 0..1 as a class has it. The same rounding as GiftBook::Percent, or one gun would be two classes.
	[[nodiscard]] inline std::int16_t Percent(float a_health)
	{
		if (!std::isfinite(a_health) || a_health < 0.0f) {
			return -1;
		}
		return static_cast<std::int16_t>(std::lround(std::clamp(a_health, 0.0f, 1.0f) * 100.0f));
	}

	// What an item a player gave away is here: a gift that lies in a container of the pile goes into it as this.
	[[nodiscard]] inline Entry EntryOf(const Protocol::DroppedItem& a_item)
	{
		return { .base = a_item.base, .mods = a_item.mods, .templateIndex = a_item.templateIndex, .name = a_item.name, .percent = Percent(a_item.health) };
	}

	[[nodiscard]] constexpr bool IsNumber(std::uint32_t a_id)
	{
		return Protocol::IsGearNumber(a_id);
	}

	[[nodiscard]] inline bool Valid(const Entry& a_entry)
	{
		return Protocol::IsGearEntry(a_entry);
	}

	class Table
	{
	public:
		// The number of a_entry's class, a new one if it is new. 0: it is not valid, or it is new and the table is full or may not
		// grow (a_mayAdd).
		[[nodiscard]] std::uint32_t Number(const Entry& a_entry, bool a_mayAdd = true)
		{
			if (!Valid(a_entry)) {
				return 0;
			}
			auto       key = KeyOf(a_entry);
			const auto it = numbers.find(key);
			if (it != numbers.end()) {
				return it->second;
			}
			if (!a_mayAdd || entries.size() >= MAX_ENTRIES) {
				return 0;
			}
			const auto number = FIRST + static_cast<std::uint32_t>(entries.size());
			entries.push_back(a_entry);
			numbers.emplace(std::move(key), number);
			return number;
		}

		// The class a number stands for, or null. Good until the next Number: a new class may move them all.
		[[nodiscard]] const Entry* Find(std::uint32_t a_number) const
		{
			return a_number >= FIRST && a_number - FIRST < entries.size() ? &entries[a_number - FIRST] : nullptr;
		}

		[[nodiscard]] std::size_t Size() const { return entries.size(); }

		// In number order, for the session file.
		[[nodiscard]] const std::vector<Entry>& Entries() const { return entries; }

		// The table Entries came from. None if a_entries can't be one: leaving out a bad entry would move every number after it
		// to another gun.
		[[nodiscard]] static std::optional<Table> From(std::vector<Entry> a_entries)
		{
			if (a_entries.size() > MAX_ENTRIES) {
				return std::nullopt;
			}
			Table table;
			for (std::size_t i = 0; i < a_entries.size(); ++i) {
				if (!Valid(a_entries[i]) || !table.numbers.emplace(KeyOf(a_entries[i]), FIRST + static_cast<std::uint32_t>(i)).second) {
					return std::nullopt;
				}
			}
			table.entries = std::move(a_entries);
			return table;
		}

	private:
		// What tells classes apart.
		struct Key
		{
			std::uint32_t              base = 0;
			std::vector<std::uint32_t> mods;  // sorted; one that is there twice counts twice
			std::string                name;
			std::int16_t               percent = -1;

			auto operator<=>(const Key&) const = default;
			bool operator==(const Key&) const = default;
		};

		[[nodiscard]] static Key KeyOf(const Entry& a_entry)
		{
			Key key{ .base = a_entry.base, .mods = {}, .name = a_entry.name, .percent = a_entry.percent };
			key.mods.reserve(a_entry.mods.size());
			for (const auto& mod : a_entry.mods) {
				key.mods.push_back(mod.mod);
			}
			std::ranges::sort(key.mods);
			return key;
		}

		std::vector<Entry>           entries;  // number - FIRST is the place
		std::map<Key, std::uint32_t> numbers;  // each entry's class -> its number
	};

	// What one game calls the classes: 1, 2, 3 and so on, in the order it names them, so it can speak of a gun it just named
	// without waiting to hear the table's number for it. They hold from one hello to the next: a game that joins again starts at 1.
	class Names
	{
	public:
		// The next name stands for a_number, what the table gave for it. 0 (the table had none to give) is kept too: the game has
		// counted that name, so leaving it out would shift every later one. False: MAX_ENTRIES names are there already.
		[[nodiscard]] bool Add(std::uint32_t a_number)
		{
			if (numbers.size() >= MAX_ENTRIES) {
				return false;
			}
			numbers.push_back(a_number);
			return true;
		}

		// The table's number for the game's own, 0 if it never named it or the table had none.
		[[nodiscard]] std::uint32_t Of(std::uint32_t a_own) const
		{
			return a_own != 0 && a_own <= numbers.size() ? numbers[a_own - 1] : 0;
		}

		// How many it has named: the next is this and one.
		[[nodiscard]] std::size_t Size() const { return numbers.size(); }

		void Clear() { numbers.clear(); }

	private:
		std::vector<std::uint32_t> numbers;  // own number - 1 is the place
	};
}
