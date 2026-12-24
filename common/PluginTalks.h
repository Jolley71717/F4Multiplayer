#pragma once

#include "PluginDoors.h"
#include "PluginFile.h"

#include <cstdint>
#include <cstring>
#include <istream>
#include <map>
#include <set>
#include <string>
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
		std::set<std::uint32_t> starts;         // of them all, those with a scene that begins as the quest starts, or one that can't be read
		bool                    whole = false;  // the file was read to its end; else what was found until then
	};

	inline Found Read(std::istream& a_file)
	{
		using namespace PluginFile;
		constexpr std::uint16_t PLAYER_DIALOGUE = 3;  // an action's ANAM (QuestFacts::ActionKind)
		constexpr std::uint32_t BEGINS_ON_START = 1;  // a scene's FNAM (BGSScene::FLAG::kBeginOnQuestStart)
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
				if (!Skip(a_file, size - HEADER)) {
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
				const bool scene = header.Is("SCEN") && quest >> 24 == masters;
				if (scene && (header.U32(8) & COMPRESSED) != 0) {  // the game's own tools compress no scene
					found.starts.insert(quest & 0xFFFFFF);
				}
				if (!scene || (header.U32(8) & COMPRESSED) != 0) {
					if (!Skip(a_file, rest)) {
						return found;
					}
					continue;
				}
				bool ownFlags = true;  // the scene's FNAM comes before its actions (ANAM), which have their own; a phase's is two bytes
				if (!body(static_cast<std::uint32_t>(rest)) || !Fields(data, [&](std::string_view a_type, const char* a_data, std::size_t a_size) {
						std::uint16_t kind = 0;
						if (ownFlags && a_type == "FNAM" && a_size >= sizeof(std::uint32_t)) {
							std::uint32_t flags = 0;
							std::memcpy(&flags, a_data, sizeof(flags));
							if ((flags & BEGINS_ON_START) != 0) {
								found.starts.insert(quest & 0xFFFFFF);
							}
						}
						ownFlags = ownFlags && a_type != "ANAM";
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

	// The quests a file has a children group for, its own and others', as their IDs stand in it.
	struct Groups
	{
		std::vector<std::string> masters;  // in small letters
		std::set<std::uint32_t>  quests;
		bool                     whole = false;
	};

	inline Groups GroupsOf(std::istream& a_file)
	{
		using namespace PluginFile;
		Groups            groups;
		Header            header;
		std::vector<char> data;
		const auto        next = [&] { return static_cast<bool>(a_file.read(header.bytes, HEADER)); };
		if (!next() || !header.Is("TES4") || header.U32(4) > MAX_RECORD) {
			return groups;
		}
		data.resize(header.U32(4));
		if (!a_file.read(data.data(), static_cast<std::streamsize>(data.size())) || !Fields(data, [&](std::string_view a_type, const char* a_bytes, std::size_t a_size) {
				if (a_type == "MAST") {
					std::string name{ a_bytes, a_size };
					name.resize(std::strlen(name.c_str()));
					groups.masters.push_back(PluginDoors::Detail::Lower(name));
				}
			})) {
			return groups;
		}
		while (next()) {
			const auto size = header.U32(4);
			if (!header.Is("GRUP") || size < HEADER) {
				return groups;
			}
			std::uint64_t left = size - HEADER;
			if (header.U32(12) != TOP || std::string_view{ header.bytes + 8, 4 } != "QUST") {
				if (!Skip(a_file, left)) {
					return groups;
				}
				continue;
			}
			while (left > 0) {
				if (left < HEADER || !next()) {
					return groups;
				}
				left -= HEADER;
				const bool group = header.Is("GRUP");
				if (group && header.U32(4) < HEADER) {
					return groups;
				}
				if (group && header.U32(12) == QUEST_CHILDREN) {
					groups.quests.insert(header.U32(8));
				}
				const std::uint64_t rest = group ? header.U32(4) - HEADER : header.U32(4);
				if (rest > left || !Skip(a_file, rest)) {
					return groups;
				}
				left -= rest;
			}
			groups.whole = true;  // a file has one group of quests
			return groups;
		}
		groups.whole = a_file.eof() && a_file.gcount() == 0;
		return groups;
	}

	// Of a_quests (a quest's form in this game -> as the files have it), those that another of a_plugins adds scenes or lines to, or
	// may: its file can't be read whole. By the file's own masters, and by the ID as it stands in the file, since the game looks
	// for the quest by that one (see above).
	inline std::set<std::uint32_t> AddedTo(const std::map<std::uint32_t, PluginDoors::Key>& a_quests, const std::vector<std::string>& a_plugins, const PluginDoors::Open& a_open)
	{
		std::set<std::uint32_t> added;
		for (const auto& plugin : a_plugins) {
			if (a_quests.empty()) {
				break;
			}
			const auto file = a_open(plugin);
			const auto groups = file ? GroupsOf(*file) : Groups{};
			const auto name = PluginDoors::Detail::Lower(plugin);
			for (const auto& [form, key] : a_quests) {
				if (key.plugin == name) {
					continue;
				}
				if (!groups.whole || groups.quests.contains(form)) {
					added.insert(form);
					continue;
				}
				for (std::size_t k = 0; k < groups.masters.size() && k < 0xFF; ++k) {
					if (groups.masters[k] == key.plugin && groups.quests.contains(static_cast<std::uint32_t>(k << 24) | key.local)) {
						added.insert(form);
					}
				}
			}
		}
		return added;
	}
}
