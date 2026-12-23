#include "Test.h"

#include "PluginTalks.h"

#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>

namespace
{
	std::string U16(std::uint32_t a_v) { return { static_cast<char>(a_v), static_cast<char>(a_v >> 8) }; }
	std::string U32(std::uint32_t a_v) { return U16(a_v) + U16(a_v >> 16); }
	std::string Field(const std::string& a_type, const std::string& a_data) { return a_type + U16(static_cast<std::uint32_t>(a_data.size())) + a_data; }
	std::string Record(const std::string& a_type, std::uint32_t a_form, const std::string& a_data, std::uint32_t a_flags = 0)
	{
		return a_type + U32(static_cast<std::uint32_t>(a_data.size())) + U32(a_flags) + U32(a_form) + std::string(8, '\0') + a_data;
	}
	std::string Group(const std::string& a_label, std::uint32_t a_type, const std::string& a_data)
	{
		return "GRUP" + U32(static_cast<std::uint32_t>(a_data.size() + 24)) + a_label + U32(a_type) + std::string(8, '\0') + a_data;
	}
	std::string Scene(std::uint32_t a_form, std::uint32_t a_kind, std::uint32_t a_flags = 0)
	{
		return Record("SCEN", a_form, Field("EDID", "x") + Field("ANAM", U16(a_kind)) + Field("ANAM", ""), a_flags);
	}
	std::string Children(std::uint32_t a_quest, const std::string& a_data) { return Record("QUST", a_quest, Field("EDID", "q")) + Group(U32(a_quest), 10, a_data); }

	std::string Head() { return Record("TES4", 0, Field("MAST", "Fallout4.esm")); }  // one master: its own records are 01xxxxxx

	PluginTalks::Found Read(const std::string& a_bytes)
	{
		std::istringstream in{ a_bytes };
		return PluginTalks::Read(in);
	}
}

TEST("plugin talks: the quests whose scenes have the player pick a line, whatever the load order")
{
	const auto file = Head() + Group("GLOB", 0, Record("GLOB", 0x01000001, "SCEN")) +
	                  Group("QUST", 0,
						  Children(0x01000800, Scene(0x01000900, 0) + Group(U32(0x01000901), 7, Record("INFO", 0x01000902, "ANAM")) + Scene(0x01000903, 3)) +
							  Children(0x01000801, Scene(0x01000904, 5)) + Children(0x01000802, "") +
							  Children(0x00012345, Scene(0x01000905, 3)) +  // a quest of the master's
							  Children(0x01000803, Record("SCEN", 0x01000906, Field("XXXX", U32(4)) + "ANAM" + U16(0) + U32(3)))) +
	                  Group("WRLD", 0, "");
	const auto found = Read(file);
	CHECK(found.whole);
	CHECK((found.quests == std::set<std::uint32_t>{ 0x800, 0x803 }));
}

TEST("plugin talks: the quests with a scene that begins as they start")
{
	const auto scene = [](const std::string& a_fields, std::uint32_t a_flags = 0) { return Record("SCEN", 0x01000900, a_fields, a_flags); };
	const auto action = Field("ANAM", U16(0)) + Field("FNAM", U32(1)) + Field("ANAM", "");
	const auto file = Head() + Group("QUST", 0,
								   Children(0x01000800, scene(Field("FNAM", U32(1)))) + Children(0x01000801, scene(Field("FNAM", U32(2)) + action)) +
									   Children(0x01000802, scene(Field("HNAM", "") + Field("FNAM", U16(1)) + action)) +  // a phase's and an action's own flags
									   Children(0x01000803, scene("", 0x00040000)) +                                    // compressed: it may
									   Children(0x01000804, scene(Field("FNAM", U32(0x25)) + action)) + Children(0x00012345, scene(Field("FNAM", U32(1)))));
	const auto found = Read(file);
	CHECK(found.whole);
	CHECK((found.starts == std::set<std::uint32_t>{ 0x800, 0x803, 0x804 }));
}

TEST("plugin talks: a quest that another loaded plugin adds a scene to is told, by that file's masters or by the ID as it stands in it")
{
	using Forms = std::set<std::uint32_t>;
	const auto head = [](std::initializer_list<const char*> a_masters) {
		std::string masters;
		for (const auto* name : a_masters) {
			masters += Field("MAST", std::string{ name } + '\0');
		}
		return Record("TES4", 0, masters);
	};
	std::map<std::string, std::string> files;
	files["Big.esm"] = head({ "Fallout4.esm" }) + Group("QUST", 0, Children(0x01000800, Scene(0x01000900, 0)) + Children(0x01000801, "") + Children(0x01000802, ""));
	files["Patch.esp"] = head({ "Fallout4.esm", "BIG.esm" }) + Group("GLOB", 0, Record("GLOB", 0x02000001, "")) + Group("QUST", 0, Children(0x01000801, Scene(0x02000900, 0)));
	const PluginDoors::Open open = [&](const std::string& a_name) -> std::unique_ptr<std::istream> {
		const auto it = files.find(a_name);
		return it == files.end() ? nullptr : std::make_unique<std::istringstream>(it->second);
	};
	const std::map<std::uint32_t, PluginDoors::Key> quests{ { 0x05000800, { "big.esm", 0x800 } }, { 0x05000801, { "big.esm", 0x801 } }, { 0x05000802, { "big.esm", 0x802 } } };
	CHECK(PluginTalks::AddedTo(quests, { "Big.esm" }, open).empty());  // its own scenes are for its own file to tell
	CHECK((PluginTalks::AddedTo(quests, { "Big.esm", "Patch.esp" }, open) == Forms{ 0x05000801 }));
	files["Other.esp"] = head({ "Fallout4.esm" }) + Group("QUST", 0, Children(0x05000802, Scene(0x01000900, 0)));
	CHECK((PluginTalks::AddedTo(quests, { "Big.esm", "Patch.esp", "Other.esp" }, open) == Forms{ 0x05000801, 0x05000802 }));
	files["Other.esp"].pop_back();  // not whole: any of them may be
	CHECK(PluginTalks::AddedTo(quests, { "Other.esp" }, open).size() == 3);
	CHECK(PluginTalks::AddedTo(quests, { "Gone.esp" }, open).size() == 3);
}

TEST("plugin talks: a file with no quests is read whole; one that is no plugin, or is cut short, says it isn't")
{
	CHECK(Read(Head() + Group("GLOB", 0, "")).whole);
	CHECK(!Read("").whole);
	CHECK(!Read("not a plugin at all, by any means").whole);
	const auto file = Head() + Group("QUST", 0, Children(0x01000800, Scene(0x01000900, 3)) + Children(0x01000801, Scene(0x01000901, 3)));
	CHECK(Read(file).whole);
	for (std::size_t n = 0; n < file.size(); ++n) {
		const auto part = Read(file.substr(0, n));
		CHECK(!part.whole || n == Head().size());
		CHECK(part.quests.size() <= 2);
	}
	auto big = file;
	big[Head().size() + 4] = '\x7f';  // the group says it is longer than the file
	big[Head().size() + 5] = '\x7f';
	CHECK(!Read(big).whole);
}
