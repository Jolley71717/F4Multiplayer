// The dev channel's part of shared storage: who may use a container (`storage rule`, src/game/StorageDev.h), and weapons and armor
// turned on as the session runs (`rules set storageGear on`, Server::DevRule), against a real server. Neither is for players: only a
// command of the dev channel gets there, which is off unless the ini says otherwise.

#include "Config.h"
#include "SourceTree.h"
#include "StorageGearGame.h"
#include "game/StorageDev.h"

#include <initializer_list>
#include <string_view>
#include <vector>

using namespace GearTest;

namespace
{
	using Protocol::AccessRule;

	std::optional<Protocol::SetStorageAccess> Read(std::initializer_list<std::string_view> a_words)
	{
		return StorageDev::ReadRule(CHEST, std::vector<std::string_view>{ a_words });
	}

	// The friend's gun goes to the host's chest, or not.
	void Share(Worlds& a_w)
	{
		a_w.guest.Name({ Gun(BARREL), Gun(SIGHT) });
		a_w.guest.stash.Add(Gun(SIGHT), 1);
		a_w.guest.Share();
		a_w.Hear();
	}
}

TEST("storage dev: a rule reads as said, and anything unclear is no rule")
{
	const auto everyone = Read({ "everyone" });
	REQUIRE(everyone);
	CHECK((*everyone == Protocol::SetStorageAccess{ CHEST, AccessRule::kEveryone, {} }));
	const auto owner = Read({ "owner" });
	REQUIRE(owner);
	CHECK(owner->rule == AccessRule::kOwnerOnly);
	const auto chosen = Read({ "chosen", "+2", "-13" });
	REQUIRE(chosen);
	CHECK((*chosen == Protocol::SetStorageAccess{ CHEST, AccessRule::kChosen, { { 2, true }, { 13, false } } }));
	CHECK(Read({ "chosen" }));

	CHECK(!Read({}));
	CHECK(!Read({ "all" }));
	CHECK(!Read({ "owner", "+2" }));
	CHECK(!Read({ "everyone", "-2" }));
	for (const std::string_view word : { "", "2", "+", "+0", "+x", "+2x", "+99999999999" }) {
		CHECK(!Read({ "chosen", word }));
	}
	CHECK(!Read({ "chosen", "+2", "-2" }));

	std::vector<std::string>      ids;
	std::vector<std::string_view> words{ "chosen" };
	for (std::size_t i = 1; i <= Protocol::SetStorageAccess::MAX_CHANGES + 1; ++i) {
		ids.push_back("+" + std::to_string(i));
	}
	words.insert(words.end(), ids.begin(), ids.end());
	CHECK(!StorageDev::ReadRule(CHEST, words));
	words.pop_back();
	CHECK(StorageDev::ReadRule(CHEST, words));
}

TEST("storage dev: what is shown of a container's rule is what the session said to this game")
{
	CHECK(StorageDev::Describe(nullptr) == "access=everyone");
	const Protocol::StorageAccessRight shut{ .container = CHEST, .mayUse = false };
	CHECK(StorageDev::Describe(&shut) == "access=shut");
	const Protocol::StorageAccessRight owner{ .container = CHEST, .mayUse = true, .owner = true, .rule = AccessRule::kChosen, .chosen = { 2, 5 } };
	CHECK(StorageDev::Describe(&owner) == "access=ours owner rule=chosen +2 +5");
}

TEST("storage dev: weapons and armor turned on as the session runs go in the chest from there on, and not before")
{
	auto options = Options();
	options.storageGear = false;
	Worlds w{ std::move(options) };
	w.host.List();
	w.Hear();
	CHECK(!w.f.server.DevGearOn());

	w.f.server.DevRule("storageGear", true);
	REQUIRE(w.f.LoggedSoon("server: dev: storageGear on"));
	CHECK(w.f.server.DevGearOn());
	Share(w);
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 0);
	CHECK(w.Total(Gun(SIGHT)) == 1);

	// Never off again as it runs: what is a friend's in there could not be told of any more.
	w.f.server.DevRule("storageGear", false);
	REQUIRE(w.f.LoggedSoon("server: dev: storageGear stays as it is"));
	CHECK(w.f.server.DevGearOn());
}

TEST("storage dev: without the one pile weapons and armor stay out")
{
	auto options = Options();
	options.storageGear = false;
	options.storagePile = false;
	Fixture f{ options };
	f.server.DevRule("storageGear", true);
	REQUIRE(f.LoggedSoon("server: dev: storageGear stays as it is"));
	CHECK(!f.server.DevGearOn());
}

TEST("storage dev: only the dev channel gets there, and it is off unless the ini says otherwise")
{
	CHECK(!Config::Settings{}.devChannel);
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto channel = SourceTree::CodeOnly(SourceTree::Read(*root / "src" / "DevChannel.cpp"));
	const auto start = channel.find("void Start()");
	REQUIRE(start != std::string::npos);
	const auto gate = channel.find("if (!settings.devChannel)", start);
	CHECK(gate != std::string::npos && gate < channel.find("std::thread(", start));

	for (const auto& entry : std::filesystem::recursive_directory_iterator(*root / "src")) {
		const auto name = entry.path().filename().string();
		if (!entry.is_regular_file() || (entry.path().extension() != ".cpp" && entry.path().extension() != ".h")) {
			continue;
		}
		const auto code = SourceTree::CodeOnly(SourceTree::Read(entry.path()));
		CHECK(!code.contains("Storage::Command(") || name == "DevCommands.cpp");
		CHECK(!code.contains("DevSetRule(") || name == "DevCommands.cpp" || name.starts_with("Session."));
		CHECK(!code.contains("Storage::SetGear("));
		CHECK(!code.contains("TurnGearOn(") || name == "Storage.cpp");
	}
}
