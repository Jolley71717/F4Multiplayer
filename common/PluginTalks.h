#pragma once

#include <cstdint>
#include <cstring>
#include <istream>
#include <set>
#include <string_view>
#include <vector>

// Which of a plugin's own quests have a scene in which the player picks a line, read from the plugin's file.
//
// The game doesn't hold every quest's scenes and lines. As a file loads (+2E9FA0, ID 2192326) it leaves out the children
// group of a quest that doesn't start with the game or has a location, and reads it as the quest starts (+673430, ID
// 2207830, from +681C10; +672DE0 for the running ones of a save) and drops it again when the quest stops (+673900). It
// finds the quest by the ID written in the group, which it doesn't put through the load order: an add-on's 01xxxxxx is
// looked up in whatever plugin loads second. So whether a mod's scenes are there before its quests run hangs on the
// player's other mods, and what the host shares must not.
namespace PluginTalks
{
	struct Found
	{
		std::set<std::uint32_t> quests;         // by their ID within the plugin
		bool                    whole = false;  // the file was read to its end; else what was found until then
	};

	namespace Detail
	{
		constexpr std::size_t   HEADER = 24;
		constexpr std::uint32_t COMPRESSED = 0x40000;
		constexpr std::uint32_t MAX_RECORD = 16u << 20;
		constexpr std::uint32_t TOP = 0, QUEST_CHILDREN = 10;
		constexpr std::uint16_t PLAYER_DIALOGUE = 3;  // an action's ANAM (QuestFacts::ActionKind)

		struct Header
		{
			char          bytes[HEADER]{};
			std::uint32_t U32(std::size_t a_at) const
			{
				std::uint32_t v = 0;
				std::memcpy(&v, bytes + a_at, sizeof(v));
				return v;
			}
			bool Is(std::string_view a_type) const { return std::string_view{ bytes, 4 } == a_type; }
		};

		// a_visit(type, data, size) for each field; false: one runs past the record's end.
		template <class Visit>
		bool Fields(const std::vector<char>& a_data, Visit a_visit)
		{
			std::uint32_t longer = 0;
			for (std::size_t at = 0; at < a_data.size();) {
				if (a_data.size() - at < 6) {
					return false;
				}
				const std::string_view type{ a_data.data() + at, 4 };
				std::uint16_t          small = 0;
				std::memcpy(&small, a_data.data() + at + 4, sizeof(small));
				const std::size_t size = longer ? longer : small;
				longer = 0;
				at += 6;
				if (size > a_data.size() - at) {
					return false;
				}
				if (type == "XXXX" && size == 4) {  // the next field's size, too long for its own
					std::memcpy(&longer, a_data.data() + at, sizeof(longer));
				} else {
					a_visit(type, a_data.data() + at, size);
				}
				at += size;
			}
			return true;
		}
	}

	inline Found Read(std::istream& a_file)
	{
		using namespace Detail;
		Found             found;
		Header            header;
		std::vector<char> data;
		const auto        next = [&] { return static_cast<bool>(a_file.read(header.bytes, HEADER)); };
		const auto        body = [&](std::uint32_t a_size) {
            if (a_size > MAX_RECORD) {
                return false;
            }
            data.resize(a_size);
            return static_cast<bool>(a_file.read(data.data(), a_size));
		};
		if (!next() || !header.Is("TES4") || !body(header.U32(4))) {
			return found;
		}
		std::uint32_t masters = 0;
		if (!Fields(data, [&](std::string_view a_type, const char*, std::size_t) { masters += a_type == "MAST"; })) {
			return found;
		}
		while (next()) {
			const auto size = header.U32(4);
			if (!header.Is("GRUP") || size < HEADER) {
				return found;
			}
			if (header.U32(12) != TOP || std::string_view{ header.bytes + 8, 4 } != "QUST") {
				if (!a_file.seekg(size - HEADER, std::ios::cur)) {
					return found;
				}
				continue;
			}
			std::uint32_t quest = 0;
			for (std::uint64_t left = size - HEADER; left > 0;) {
				if (left < HEADER || !next()) {
					return found;
				}
				left -= HEADER;
				if (header.Is("GRUP") && header.U32(12) == QUEST_CHILDREN) {
					quest = header.U32(8);  // what follows is in it, until the next such group
					continue;
				}
				const std::uint64_t rest = header.Is("GRUP") ? std::uint64_t{ header.U32(4) } - HEADER : header.U32(4);
				if (rest > left) {
					return found;
				}
				left -= rest;
				if (!header.Is("SCEN") || quest >> 24 != masters || (header.U32(8) & COMPRESSED) != 0) {  // the game's own tools compress no scene
					if (!a_file.seekg(static_cast<std::streamoff>(rest), std::ios::cur)) {
						return found;
					}
					continue;
				}
				if (!body(static_cast<std::uint32_t>(rest)) || !Fields(data, [&](std::string_view a_type, const char* a_data, std::size_t a_size) {
						std::uint16_t kind = 0;
						if (a_type == "ANAM" && a_size >= sizeof(kind)) {  // an action's end is an ANAM of nothing
							std::memcpy(&kind, a_data, sizeof(kind));
							if (kind == PLAYER_DIALOGUE) {
								found.quests.insert(quest & 0xFFFFFF);
							}
						}
					})) {
					return found;
				}
			}
			found.whole = true;  // a file has one group of quests
			return found;
		}
		found.whole = a_file.eof() && a_file.gcount() == 0;  // no quests in it
		return found;
	}
}
