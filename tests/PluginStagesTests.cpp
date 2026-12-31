#include "Test.h"

#include "PluginStages.h"

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// The stages scenes and lines set, from the plugins' files (PluginStages.h). The plugins here are made up.

namespace
{
	using QuestFacts::Form;
	using Stages = std::vector<int>;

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
	std::string Pair(int a_begin, int a_end) { return U16(static_cast<std::uint16_t>(a_begin)) + U16(static_cast<std::uint16_t>(a_end)); }
	std::string Line(std::uint32_t a_form, int a_begin, int a_end, std::uint32_t a_flags = 0) { return Record("INFO", a_form, Field("TIQS", Pair(a_begin, a_end)) + Field("INTV", U32(77)), a_flags); }

	// Its phase sets 20 as it ends, its timer 30, itself 10 as it begins. An action that is no timer has no stage.
	std::string Scene(std::uint32_t a_form)
	{
		return Record("SCEN", a_form,
			Field("HNAM", "") + Field("NAM0", "x") + Field("NEXT", "") + Field("SCQS", Pair(-1, 20)) + Field("HNAM", "") +
				Field("ANAM", U16(0)) + Field("INAM", U32(1)) + Field("SCQS", U16(99)) + Field("ANAM", "") +
				Field("ANAM", U16(2)) + Field("INAM", U32(2)) + Field("SNAM", U32(5)) + Field("SCQS", U16(30)) + Field("ANAM", "") +
				Field("PNAM", U32(0x01000800)) + Field("SCQS", Pair(10, -1)));
	}

	struct Game
	{
		std::map<std::string, std::string>       files;
		std::map<std::string, std::vector<Form>> records;
		QuestFacts::World                        world;
		std::vector<std::string>                 unread;

		// Big.esm is loaded as 05, its master as 00, Fix.esp, which changes Big.esm, as 06.
		Game()
		{
			const auto master = Field("MAST", std::string{ "Fallout4.esm" } + '\0');
			files["Big.esm"] = Record("TES4", 0, master) + Group("GLOB", 0, Record("GLOB", 0x01000900, "SCQS")) +
			                   Group("QUST", 0, Record("QUST", 0x01000800, "") + Group(U32(0x01000800), 10, Scene(0x01000900) + Group(U32(0x01000A00), 7, Line(0x01000901, 40, 50) + Line(0x01000902, 60, 60) + Line(0x01000903, -1, -1))));
			files["Fix.esp"] = Record("TES4", 0, master + Field("MAST", std::string{ "Big.esm" } + '\0')) + Group("QUST", 0, Line(0x01000902, 65, -1));
			records["Big.esm"] = { 0x05000900, 0x05000901, 0x05000903 };
			records["Fix.esp"] = { 0x05000902 };
			world.scenes[0x05000900].form = 0x05000900;
			world.scenes[0x05000900].quest = 0x05000800;
			for (const Form line : { 0x05000901u, 0x05000902u, 0x05000903u }) {
				world.infos[line].form = line;
				world.infos[line].quest = 0x05000800;
			}
		}
		PluginStages::Result Note()
		{
			return PluginStages::Note(
				world, records,
				[](Form a_form) -> std::optional<PluginDoors::Key> {
					static const std::map<Form, std::string> names{ { 0, "fallout4.esm" }, { 5, "big.esm" }, { 6, "fix.esp" } };
					const auto it = names.find(a_form >> 24);
					return it == names.end() ? std::nullopt : std::optional{ PluginDoors::Key{ it->second, a_form & 0xFFFFFF } };
				},
				[&](const std::string& a_name) -> std::unique_ptr<std::istream> {
					const auto it = files.find(a_name);
					return it == files.end() ? nullptr : std::make_unique<std::istringstream>(it->second);
				},
				[&](const std::string& a_name) { unread.push_back(a_name); });
		}
	};
}

TEST("plugin stages: what a scene, its phases and its timers set, and what a line sets, from the file the game took each from")
{
	Game       game;
	const auto result = game.Note();
	CHECK(result.told == 4 && result.untold == 0 && game.unread.empty());
	CHECK((game.world.scenes.at(0x05000900).stages == Stages{ 20, 30, 10 }));
	CHECK((game.world.infos.at(0x05000901).stages == Stages{ 40, 50 }));
	CHECK((game.world.infos.at(0x05000902).stages == Stages{ 65 }));  // the fix's, not the mod's own
	CHECK(game.world.infos.at(0x05000903).stages.empty());
	CHECK(game.world.scenesAway.empty());
}

TEST("plugin stages: the scene a line starts is the one its record names, by that file's own masters")
{
	const auto starts = [](std::uint32_t a_form, std::uint32_t a_scene) { return Record("INFO", a_form, Field("TSCE", U32(a_scene)) + Field("TIQS", Pair(65, -1))); };
	const auto fix = Record("TES4", 0, Field("MAST", std::string{ "Big.esm" } + '\0') + Field("MAST", std::string{ "Fallout4.esm" } + '\0'));
	Game       game;
	game.files["Fix.esp"] = fix + Group("QUST", 0, starts(0x00000902, 0x00000900));  // its masters the other way round
	CHECK(game.Note().untold == 0);
	CHECK(game.world.infos.at(0x05000902).scene == 0x05000900);
	CHECK(game.world.infos.at(0x05000902).stages == Stages{ 65 });
	CHECK(game.world.infos.at(0x05000901).scene == 0);
	Game other;
	other.files["Fix.esp"] = fix + Group("QUST", 0, starts(0x00000902, 0x01000900));  // another plugin's, not among the facts
	other.Note();
	CHECK(other.world.infos.at(0x05000902).scene == PluginStages::NOT_HERE);
}

TEST("plugin stages: a scene or line whose record can't be read is taken out and leaves its quest unsure, never without effect")
{
	const auto one = [](const auto& a_change) {
		Game game;
		a_change(game);
		const auto result = game.Note();
		CHECK(result.untold == 1 && result.told == 3);
		CHECK(!game.world.infos.contains(0x05000902));
		CHECK((game.world.scenesAway == std::set<Form>{ 0x05000800 }));
	};
	one([](Game& g) { g.files.erase("Fix.esp"); });
	one([](Game& g) { g.records.erase("Fix.esp"); });       // the game says no file
	one([](Game& g) { g.records["Fix.esp"] = { 0x09000902 }; });  // of a plugin nobody knows
	const auto head = Record("TES4", 0, Field("MAST", std::string{ "Fallout4.esm" } + '\0') + Field("MAST", std::string{ "Big.esm" } + '\0'));
	one([&](Game& g) { g.files["Fix.esp"] = head + Group("QUST", 0, Line(0x01000903, 1, 2)); });                                // not in it
	one([&](Game& g) { g.files["Fix.esp"] = head + Group("QUST", 0, Line(0x01000902, 65, -1, PluginFile::COMPRESSED)); });
	one([&](Game& g) { g.files["Fix.esp"] = head + Group("QUST", 0, Line(0x01000902, 65, -1, PluginStages::PARTIAL)); });
	one([&](Game& g) { g.files["Fix.esp"] = head + Group("QUST", 0, Record("INFO", 0x01000902, "TIQS" + U16(90) + "ab")); });  // a field past the record's end
	one([](Game& g) { g.files["Fix.esp"].pop_back(); });
}

TEST("plugin stages: a file cut anywhere tells some of its scenes and lines and none wrongly")
{
	Game       whole;
	const auto file = whole.files["Big.esm"];
	whole.Note();
	for (std::size_t n = 0; n < file.size(); n += 3) {
		Game game;
		game.files["Big.esm"] = file.substr(0, n);
		const auto result = game.Note();
		CHECK(result.told + result.untold == 4);
		CHECK((result.untold == 0) == game.world.scenesAway.empty());
		CHECK(result.untold > 0 || game.unread.size() == 1);
		for (const auto& [form, scene] : game.world.scenes) {
			CHECK(scene.stages == whole.world.scenes.at(form).stages);
		}
		for (const auto& [form, line] : game.world.infos) {
			CHECK(line.stages == whole.world.infos.at(form).stages);
		}
	}
}
