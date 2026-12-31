// The shared session going back with an earlier save (common/SessionBack.h): the copies' files, what comes from the copy and
// what stays, that no item is lost or doubled, the question, and the server's half (Server::KeepCopy, Options::undoneStages).

#include "PlayerGame.h"

#include "BuiltStock.h"
#include "SessionBack.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <random>
#include <ranges>

using namespace TestGame;
using SessionBack::Info;
using SessionBack::Question;
using SessionFile::Snapshot;

namespace
{
	constexpr std::uint64_t CHARACTER = 0x000000004472204D;
	constexpr std::uint32_t HOST_ID = 1;
	constexpr std::uint32_t FRIEND_ID = 2;
	constexpr std::uint32_t OTHER_ID = 3;
	constexpr std::uint32_t BOX = 0xFF001234;  // a piece players built
	constexpr std::uint32_t AMMO = 0x0001F276;
	constexpr std::int64_t  THERE = 100;  // in the chest at first, in the test played at random

	std::uint64_t Nonce()
	{
		static std::uint64_t next = 0x1000;
		return ++next;
	}

	Snapshot Base()
	{
		Snapshot s;
		s.contentHash = HOST_HASH;
		s.sessionId = 0x5E55;
		s.nextId = 4;
		s.identities = { { HOST, HOST_ID }, { FRIEND, FRIEND_ID }, { 0xBEEF, OTHER_ID } };
		s.plugins = { "Fallout4.esm" };
		return s;
	}

	void Move(Snapshot& a_s, std::uint32_t a_player, Protocol::ContainerChange a_change)
	{
		a_s.containerChanges.push_back({ static_cast<std::uint32_t>(a_s.containerChanges.size()), a_player, a_change });
	}

	void Build(Snapshot& a_s, std::uint32_t a_player, std::uint32_t a_ref)
	{
		Protocol::WorkshopItem item;
		item.playerId = a_player;
		item.refId = a_ref;
		item.base = 0x0001F00D;
		item.workshop = 0x000250FE;
		item.character = 7;
		a_s.workshopItems.push_back(item);
	}

	void Scrap(Snapshot& a_s, std::uint32_t a_player, std::uint32_t a_ref)
	{
		std::erase_if(a_s.workshopItems, [&](const auto& a_item) { return a_item.playerId == a_player && a_item.refId == a_ref; });
		Move(a_s, 0, { a_ref, Protocol::CONTAINER_EMPTIED, -1, a_player });
	}

	SessionBack::Merged Back(const Snapshot& a_copy, const Snapshot& a_now)
	{
		std::string why;
		auto        merged = SessionBack::Merge(a_copy, a_now, HOST, Nonce, why);
		if (!merged) {
			std::printf("  refused: %s\n", why.c_str());
		}
		REQUIRE(merged);
		for (std::size_t i = 0; i < merged->session.containerChanges.size(); ++i) {
			CHECK(merged->session.containerChanges[i].index == i);
		}
		return std::move(*merged);
	}

	std::int64_t InBox(const Snapshot& a_s, std::uint32_t a_builder, std::uint32_t a_item)
	{
		BuiltStock stock;
		stock.Rebuild(a_s.containerChanges);
		for (const auto& contents : a_s.builtContents) {
			stock.Restore(contents);
		}
		return stock.Of({ a_builder, BOX }, a_item);
	}

	std::int64_t GivenBack(const Snapshot& a_s, std::uint32_t a_player, std::uint32_t a_item)
	{
		std::int64_t n = 0;
		for (const auto& drop : a_s.drops) {
			n += drop.receiverId == a_player && drop.base == a_item ? drop.count : 0;
		}
		return n;
	}

	std::size_t FilesIn(const std::filesystem::path& a_folder)
	{
		return static_cast<std::size_t>(std::distance(std::filesystem::directory_iterator{ a_folder }, std::filesystem::directory_iterator{}));
	}

	const auto NO_LOG = [](const std::string&) {};
}

// ---- the files ---------------------------------------------------------------------------------------------------------

TEST("session back: a copy reads back whole, and a missing, damaged or cut one, or another character's, is none")
{
	TempFolder folder;
	auto       session = PlayedSession();
	REQUIRE(SessionBack::Write(folder.path, false, { CHARACTER, 0xA1, 5, "Save3_x" }, session) != 0);
	const auto copy = SessionBack::Read(folder.path, CHARACTER, 0xA1, false);
	REQUIRE(copy);
	CHECK(copy->info.save == "Save3_x");
	CHECK(copy->info.made == 5);
	CHECK(copy->session.deadActors == session.deadActors);
	CHECK(copy->session.containerChanges == session.containerChanges);

	CHECK(!SessionBack::Read(folder.path, CHARACTER, 0xA2, false));      // missing
	CHECK(!SessionBack::Read(folder.path, CHARACTER + 1, 0xA1, false));  // another character
	CHECK(!SessionBack::Read(folder.path, CHARACTER, 0xA1, true));       // the rig's are apart

	const auto path = folder.path / SessionBack::FileName(CHARACTER, 0xA1, false);
	// Another character's copy under this one's name is still that character's.
	std::filesystem::copy_file(path, folder.path / SessionBack::FileName(CHARACTER + 1, 0xA1, false));
	CHECK(!SessionBack::Read(folder.path, CHARACTER + 1, 0xA1, false));
	CHECK(SessionBack::List(folder.path, false).size() == 1);

	std::vector<char> bytes;
	{
		std::ifstream in{ path, std::ios::binary };
		bytes.assign(std::istreambuf_iterator<char>(in), {});
	}
	const auto put = [&](const std::vector<char>& a_bytes) {
		std::ofstream out{ path, std::ios::binary | std::ios::trunc };
		out.write(a_bytes.data(), static_cast<std::streamsize>(a_bytes.size()));
	};
	for (std::size_t i = 0; i < bytes.size(); ++i) {
		auto bad = bytes;
		bad[i] = static_cast<char>(bad[i] ^ 0x10);
		put(bad);
		CHECK(!SessionBack::Read(folder.path, CHARACTER, 0xA1, false));
	}
	for (std::size_t n = 0; n < bytes.size(); n += 7) {
		put({ bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(n) });
		CHECK(!SessionBack::Read(folder.path, CHARACTER, 0xA1, false));
	}
	put(bytes);
	CHECK(SessionBack::Read(folder.path, CHARACTER, 0xA1, false));
}

TEST("session back: a copy that can't be written leaves nothing behind")
{
	TempFolder folder;
	CHECK(SessionBack::Write(folder.path / "gone", false, { CHARACTER, 1, 1, "a" }, PlayedSession()) == 0);
	// The rename can't be made: something that is no file holds the name.
	std::filesystem::create_directories(folder.path / SessionBack::FileName(CHARACTER, 1, false) / "x");
	CHECK(SessionBack::Write(folder.path, false, { CHARACTER, 1, 1, "a" }, PlayedSession()) == 0);
	CHECK(FilesIn(folder.path) == 1);
}

TEST("session back: copies go with their saves, an overwritten save's older copy goes, and only files of the feature's own name")
{
	TempFolder folder;
	const auto write = [&](std::uint64_t a_character, std::uint64_t a_key, std::string a_save) {
		const auto made = SessionBack::NextMade(SessionBack::List(folder.path, false), 100);  // the clock stands still: all in one second
		REQUIRE(SessionBack::Write(folder.path, false, { a_character, a_key, made, std::move(a_save) }, PlayedSession()) != 0);
	};
	const auto keys = [&] {
		std::vector<std::uint64_t> out;
		for (const auto& copy : SessionBack::List(folder.path, false)) {
			out.push_back(copy.info.key);
		}
		return out;
	};
	using Keys = std::vector<std::uint64_t>;
	std::set<std::string> saves{ "one", "quick", "three" };
	const auto            there = [&](const std::string& a_save) { return saves.contains(a_save); };
	write(CHARACTER, 9, "one");
	write(CHARACTER, 8, "quick");
	write(CHARACTER, 7, "quick");  // written over in the same second: the newer stays
	write(CHARACTER, 6, "three");
	write(CHARACTER + 1, 5, "theirs");  // another character's newest
	CHECK(keys() == (Keys{ 9, 8, 7, 6, 5 }));
	for (const auto* name : { "F4Multiplayer.000000004472204D.session", "F4Multiplayer.000000004472204D.0000000000000001.sessioncopy.txt", "F4Multiplayer.dev.000000004472204D.0000000000000001.sessioncopy",
			 "notes.sessioncopy", "F4Multiplayer.000000004472204D.000000000000000g.sessioncopy" }) {
		std::ofstream{ folder.path / name } << "mine";
	}
	CHECK(SessionBack::Prune(folder.path, false, there) == 1);
	CHECK(keys() == (Keys{ 9, 7, 6, 5 }));

	// A saves folder with none of them is the wrong folder: nothing goes.
	CHECK(SessionBack::Prune(folder.path, false, [](const std::string&) { return false; }) == 0);
	saves.erase("one");
	saves.erase("three");  // the newest's own copy stays: it is what a normal continue is told by
	CHECK(SessionBack::Prune(folder.path, false, there) == 1);
	CHECK(keys() == (Keys{ 7, 6, 5 }));

	// The caps, the oldest first, never the newest of all.
	CHECK(SessionBack::Prune(folder.path, false, there, 2) == 1);
	CHECK(keys() == (Keys{ 6, 5 }));
	CHECK(SessionBack::Prune(folder.path, false, there, 100, 1) == 1);
	CHECK(keys() == Keys{ 5 });
	CHECK(FilesIn(folder.path) == 6);  // and the five that aren't ours
}

// ---- the world and the people ------------------------------------------------------------------------------------------

TEST("session back: the world is the copy's, people and gifts and what friends hold are today's")
{
	auto copy = Base();
	copy.deadActors = { RAIDER };
	copy.pickedUp = { 0x100 };
	copy.pickers = { HOST_ID };
	copy.questStages.push_back({ .quest = 0x22, .stage = 10 });
	copy.refStates.push_back({ .refId = 0x55, .open = 0, .locked = 1 });
	Build(copy, HOST_ID, 0xFF000801);
	Build(copy, FRIEND_ID, 0xFF000802);

	auto now = copy;
	now.nextId = 5;
	now.identities.push_back({ 0xCAFE, 4 });
	now.accountSalt = 9;
	now.builders = { FRIEND };
	now.deadActors = { RAIDER, RAIDER2 };
	now.questStages.push_back({ .quest = 0x22, .stage = 20 });
	now.refStates = { { .refId = 0x55, .open = 1, .locked = 0 } };
	now.pickedUp = { 0x100, 0x101, 0x102, 0x103 };
	now.pickers = { HOST_ID, HOST_ID, FRIEND_ID, 0 };
	now.traps = { { .playerId = FRIEND_ID, .refId = 0x201, .state = Protocol::TrapState::kTaken }, { .playerId = HOST_ID, .refId = 0x202, .state = Protocol::TrapState::kTaken },
		{ .playerId = FRIEND_ID, .refId = 0x203, .state = Protocol::TrapState::kFired } };
	now.workshopItems.clear();
	Build(now, HOST_ID, 0xFF000803);    // built since; the one of the copy scrapped
	Build(now, FRIEND_ID, 0xFF000804);  // the friend's too
	Protocol::DroppedItem gift;
	gift.dropId = 7;
	gift.ownerId = FRIEND_ID;
	gift.nonce = 77;
	gift.base = STIMPAK;
	gift.count = 1;
	gift.worldspace = 0x3C;
	now.drops = { gift };

	const auto  back = Back(copy, now);
	const auto& s = back.session;
	CHECK(s.deadActors == copy.deadActors);
	CHECK(s.questStages == copy.questStages);
	CHECK(s.refStates == copy.refStates);
	CHECK(s.pickedUp == (std::vector<std::uint32_t>{ 0x100, 0x102, 0x103 }));
	CHECK(s.pickers == (std::vector<std::uint32_t>{ HOST_ID, FRIEND_ID, 0 }));
	CHECK(s.traps.size() == 1);
	CHECK(s.identities == now.identities);
	CHECK(s.nextId == 5);
	CHECK(s.accountSalt == 9);
	CHECK(s.builders == now.builders);
	CHECK(s.drops == now.drops);
	std::set<std::uint32_t> pieces;
	for (const auto& item : s.workshopItems) {
		pieces.insert(item.refId);
	}
	CHECK(pieces == (std::set<std::uint32_t>{ 0xFF000801, 0xFF000804 }));
	CHECK(back.piecesGone == 1);
	CHECK(back.undone == (std::set<std::pair<std::uint32_t, std::uint32_t>>{ { 0x22, 20 } }));
	CHECK(SessionBack::Differs(now, back));
	// It reads back from its file as it is.
	const auto read = SessionFile::Decode(SessionFile::Encode(s));
	REQUIRE(read);
	CHECK(read->workshopItems == s.workshopItems);

	// The same content, a clock and a rolled can aside, is nothing to ask about.
	auto later = copy;
	later.worldTime = Protocol::WorldTime{};
	CHECK(!SessionBack::Differs(later, Back(copy, later)));
}

TEST("session back: what isn't surely the same session's past is refused")
{
	auto copy = Base();
	Move(copy, HOST_ID, { CHEST, STIMPAK, -1 });
	std::string why;
	const auto  refused = [&](Snapshot a_copy, Snapshot a_now, std::uint64_t a_host = HOST, std::size_t a_most = SessionBack::MAX_CHANGES) {
        why.clear();
        return !SessionBack::Merge(a_copy, a_now, a_host, Nonce, why, a_most) && !why.empty();
	};
	CHECK(!refused(copy, copy));
	auto other = copy;
	other.sessionId = 1;
	CHECK(refused(copy, other));
	other = copy;
	other.plugins = { "Other.esm" };
	CHECK(refused(copy, other));
	other = copy;
	other.containerChanges[0].change.count = -2;
	CHECK(refused(copy, other));
	CHECK(refused(copy, Base()));  // the kept one is behind the copy
	CHECK(refused(copy, copy, 0xD00D));
	other = copy;
	Move(other, HOST_ID, { CHEST, STIMPAK, -1 });
	CHECK(refused(copy, other, HOST, 2));  // no room to undo it
	CHECK(!refused(copy, other, HOST, 3));
}

// ---- items -------------------------------------------------------------------------------------------------------------

// Three games with a chest each, played at random: moves, saves, friends away and back, their own loads, and the host going
// back to any save it ever made, forward again too. Every chest is the same once all are caught up, and the chest and the
// three inventories always add up to what there was. (The counts may go below zero: an item the host put in after the save
// and a friend took is had twice, which no rule can mend, and shows as one the chest owes.)
TEST("session back: whatever order players move things, save, leave and go back in, nothing in a shared chest is lost or doubled")
{
	struct World
	{
		std::int64_t chest = THERE;
		std::int64_t pocket = 0;
		std::size_t  next = 0;
	};
	struct Save
	{
		World    world;
		Snapshot copy;
	};
	std::size_t backs = 0;
	for (std::uint32_t seed = 1; seed <= 300; ++seed) {
		std::mt19937             random{ seed };
		auto                     now = Base();
		std::map<std::uint32_t, World> worlds{ { HOST_ID, {} }, { FRIEND_ID, {} }, { OTHER_ID, {} } };
		std::vector<Save>        saves;
		const auto               catchUp = [&](std::uint32_t a_player) {
            auto& world = worlds[a_player];
            for (; world.next < now.containerChanges.size(); ++world.next) {
                if (const auto& change = now.containerChanges[world.next]; change.playerId != a_player) {
                    world.chest += change.change.count;
                }
            }
		};
		for (int step = 0; step < 60; ++step) {
			const auto player = static_cast<std::uint32_t>(random() % 3 + 1);
			switch (random() % 8) {
			case 0:
				catchUp(HOST_ID);
				saves.push_back({ worlds[HOST_ID], now });
				break;
			case 1:
				if (!saves.empty()) {
					const auto& save = saves[random() % saves.size()];
					now = Back(save.copy, now).session;
					worlds[HOST_ID] = save.world;
					catchUp(HOST_ID);
					++backs;
				}
				break;
			default: {
				if (player == HOST_ID || random() % 2) {
					catchUp(player);  // (a friend may have been away for long)
				}
				const auto count = static_cast<std::int32_t>(random() % 9) - 4;
				if (count != 0) {
					worlds[player].chest += count;
					worlds[player].pocket -= count;
					Move(now, player, { CHEST, STIMPAK, count });
				}
				break;
			}
			}
		}
		std::int64_t total = 0;
		for (auto& [player, world] : worlds) {
			catchUp(player);
			total += world.pocket;
		}
		for (const auto& [player, world] : worlds) {
			CHECK(world.chest == worlds[HOST_ID].chest);
			CHECK(world.chest + total == THERE);
		}
	}
	CHECK(backs > 500);
}

TEST("session back: storage the host's game keeps is left to its save")
{
	auto copy = Base();
	auto now = copy;
	Move(now, HOST_ID, { CHEST, STIMPAK, -3 });
	Move(now, FRIEND_ID, { CHEST, STIMPAK, 5 });
	now.storageOwners = { { CHEST, HOST_ID, 0 } };
	CHECK(Back(copy, now).reversed == 0);  // the friend's five stay in the log and go into the host's loaded world
	now.storageOwners = { { CHEST, 0, 2 } };  // given back since: friends' copies took none of it while it was kept
	CHECK(Back(copy, now).reversed == 0);
	Move(now, HOST_ID, { CHEST, STIMPAK, -1 });
	const auto back = Back(copy, now);
	CHECK(back.reversed == 1);
	CHECK(back.session.containerChanges.back() == (Protocol::IndexedContainerChange{ 3, HOST_ID, { CHEST, STIMPAK, 1 } }));
}

TEST("session back: a container of the host's that stands in both keeps what friends put in and took")
{
	auto copy = Base();
	Build(copy, HOST_ID, BOX);
	Move(copy, HOST_ID, { BOX, STIMPAK, 6, HOST_ID });
	auto now = copy;
	Move(now, HOST_ID, { BOX, STIMPAK, -4, HOST_ID });
	Move(now, FRIEND_ID, { BOX, AMMO, 30, HOST_ID });
	Move(now, FRIEND_ID, { BOX, STIMPAK, -1, HOST_ID });
	auto back = Back(copy, now);
	CHECK(InBox(back.session, HOST_ID, STIMPAK) == 5);
	CHECK(InBox(back.session, HOST_ID, AMMO) == 30);
	CHECK(back.session.drops.empty());

	// Machines moved things in it since, which no numbered change says.
	now.builtContents = { { HOST_ID, BOX, 0, true, 0, { { AMMO, 400 } } } };
	back = Back(copy, now);
	CHECK(InBox(back.session, HOST_ID, STIMPAK) == 5);
	CHECK(InBox(back.session, HOST_ID, AMMO) == 30);
}

TEST("session back: a container of the host's scrapped since stands again with what the save had and what friends moved")
{
	auto copy = Base();
	Build(copy, HOST_ID, BOX);
	Move(copy, HOST_ID, { BOX, STIMPAK, 4, HOST_ID });
	auto now = copy;
	Move(now, FRIEND_ID, { BOX, AMMO, 20, HOST_ID });
	Move(now, FRIEND_ID, { BOX, STIMPAK, -1, HOST_ID });
	Move(now, HOST_ID, { BOX, STIMPAK, -2, HOST_ID });
	Scrap(now, HOST_ID, BOX);
	// The ID used again for another piece, with a friend's things in it, which goes now.
	Build(now, HOST_ID, BOX);
	Move(now, FRIEND_ID, { BOX, AMMO, 7, HOST_ID });
	Move(now, OTHER_ID, { BOX, AMMO, -3, HOST_ID });
	const auto back = Back(copy, now);
	CHECK(InBox(back.session, HOST_ID, STIMPAK) == 3);
	CHECK(InBox(back.session, HOST_ID, AMMO) == 20);
	CHECK(GivenBack(back.session, FRIEND_ID, AMMO) == 4);  // seven less the three another friend has
	CHECK(GivenBack(back.session, OTHER_ID, AMMO) == 0);
	// The host's game, whose save has the four, hears only what friends moved, all of it after the piece's last emptying.
	std::map<std::uint32_t, std::int64_t> hears;
	for (const auto& change : back.session.containerChanges | std::views::drop(copy.containerChanges.size())) {
		if (change.change.item == Protocol::CONTAINER_EMPTIED) {
			hears.clear();
		} else if (change.playerId != HOST_ID) {
			hears[change.change.item] += change.change.count;
		}
	}
	CHECK(hears == (std::map<std::uint32_t, std::int64_t>{ { STIMPAK, -1 }, { AMMO, 20 } }));
}

TEST("session back: what friends put in a container that is gone comes back to them, and what the host took from theirs before its scrap")
{
	auto copy = Base();
	auto now = copy;
	Build(now, HOST_ID, BOX);
	Move(now, FRIEND_ID, { BOX, STIMPAK, 5, HOST_ID });
	Move(now, HOST_ID, { BOX, STIMPAK, -3, HOST_ID });
	Move(now, HOST_ID, { BOX, AMMO, 40, HOST_ID });
	auto back = Back(copy, now);
	CHECK(GivenBack(back.session, FRIEND_ID, STIMPAK) == 5);
	CHECK(GivenBack(back.session, FRIEND_ID, AMMO) == 0);
	CHECK(InBox(back.session, HOST_ID, AMMO) == 0);
	CHECK(back.session.containerChanges.back().change.item == Protocol::CONTAINER_EMPTIED);
	CHECK(SessionFile::Decode(SessionFile::Encode(back.session))->drops == back.session.drops);

	Build(copy, FRIEND_ID, BOX);
	Move(copy, FRIEND_ID, { BOX, STIMPAK, 5, FRIEND_ID });
	now = copy;
	Move(now, HOST_ID, { BOX, STIMPAK, -2, FRIEND_ID });
	back = Back(copy, now);
	CHECK(InBox(back.session, FRIEND_ID, STIMPAK) == 5);  // still standing: the host's take is undone in it
	CHECK(back.session.drops.empty());
	Scrap(now, FRIEND_ID, BOX);
	CHECK(GivenBack(Back(copy, now).session, FRIEND_ID, STIMPAK) == 2);
}

// ---- as hosting starts -------------------------------------------------------------------------------------------------

namespace
{
	struct Kept
	{
		TempFolder            folder;
		std::filesystem::path file = folder.path / CharacterBinding::FileName(CHARACTER, false);
		Snapshot              now;
		std::string           why;

		Kept()
		{
			now = Base();
			now.deadActors = { RAIDER };
			Copy(0xA);
			now.deadActors.push_back(RAIDER2);
			Copy(0xB);
			REQUIRE(SessionFile::Save(file, now));
		}
		void Copy(std::uint64_t a_key)
		{
			REQUIRE(SessionBack::Write(folder.path, false, { CHARACTER, a_key, SessionBack::NextMade(SessionBack::List(folder.path, false), 1), std::format("save{}", a_key) }, now) != 0);
		}
		std::optional<SessionBack::Offer> Look(std::uint64_t a_key) { return SessionBack::Look(folder.path, false, CHARACTER, a_key, file, HOST, Nonce, why); }
	};
}

TEST("session back: asked for an earlier save only, and going back sets the kept session aside")
{
	Kept kept;
	CHECK(!kept.Look(0));    // a save from before the feature
	CHECK(kept.why.contains("no copy"));
	CHECK(!kept.Look(0xB));  // the newest, with nothing done since: a normal continue
	CHECK(kept.why.contains("nothing a player sees"));  // each silent outcome says its reason
	CHECK(!kept.Look(0xC));
	CHECK(kept.why.contains("gone or can't be read"));  // said in the log, carried on
	const auto offer = kept.Look(0xA);
	REQUIRE(offer);

	std::vector<std::string> lines;
	REQUIRE(SessionBack::GoBack(*offer, [&](const std::string& a_line) { lines.push_back(a_line); }));
	CHECK(lines.size() == 2);
	CHECK(SessionFile::Load(kept.file)->deadActors == std::vector<std::uint32_t>{ RAIDER });
	CHECK(SessionFile::Load(kept.file.string() + ".earlier")->deadActors.size() == 2);
	CHECK(!std::filesystem::exists(SessionBack::Waiting(kept.file)));
	// That save is the one played on now: loading it again is a normal continue, and the later one is an earlier branch.
	CHECK(!kept.Look(0xA));
	CHECK(kept.Look(0xB));
}

TEST("session back: the same content as the kept session is not asked about")
{
	Kept kept;
	kept.Copy(0xC);  // 0xB and 0xC are the same
	CHECK(!kept.Look(0xB));
}

TEST("session back: played on without saving, the newest save is asked about too, and once only")
{
	Kept kept;
	kept.now.deadActors.push_back(RAIDER2 + 1);
	kept.now.refStates.push_back({ .refId = CHEST, .open = 1, .locked = 0 });
	REQUIRE(SessionFile::Save(kept.file, kept.now));  // killed and unlocked after the last save, which is 0xB
	const auto offer = kept.Look(0xB);
	REQUIRE(offer);
	REQUIRE(SessionBack::GoBack(*offer, NO_LOG));
	CHECK(SessionFile::Load(kept.file)->deadActors.size() == 2);
	CHECK(SessionFile::Load(kept.file)->refStates.empty());
	CHECK(!kept.Look(0xB));  // nothing differs now
}

TEST("session back: what only friends moved, and the time of day, are no reason to ask about the newest save")
{
	Kept kept;
	Move(kept.now, FRIEND_ID, { CHEST, STIMPAK, 5 });
	kept.now.pickedUp.push_back(CHEST + 1);
	kept.now.pickers.push_back(FRIEND_ID);
	kept.now.worldTime = Protocol::WorldTime{ .gameHour = 3.0f, .daysPassed = 9.0f };
	REQUIRE(SessionFile::Save(kept.file, kept.now));
	CHECK(!kept.Look(0xB));
}

TEST("session back: going back to one save again and again gives friends their things once")
{
	Kept kept;
	Build(kept.now, HOST_ID, BOX);
	Move(kept.now, FRIEND_ID, { BOX, STIMPAK, 5, HOST_ID });
	REQUIRE(SessionFile::Save(kept.file, kept.now));
	auto offer = kept.Look(0xB);
	REQUIRE(offer);
	REQUIRE(SessionBack::GoBack(*offer, NO_LOG));
	CHECK(GivenBack(*SessionFile::Load(kept.file), FRIEND_ID, STIMPAK) == 5);
	CHECK(!kept.Look(0xB));

	// Played on, not saved, and back again: only what is new is undone.
	kept.now = *SessionFile::Load(kept.file);
	kept.now.deadActors.push_back(RAIDER2 + 1);
	REQUIRE(SessionFile::Save(kept.file, kept.now));
	offer = kept.Look(0xB);
	REQUIRE(offer);
	REQUIRE(SessionBack::GoBack(*offer, NO_LOG));
	CHECK(GivenBack(*SessionFile::Load(kept.file), FRIEND_ID, STIMPAK) == 5);
	CHECK(!kept.Look(0xB));
}

TEST("session back: a container scrapped after a going back stands again with what friends had put in since the save, told to the host too")
{
	Kept kept;
	Build(kept.now, HOST_ID, BOX);
	Move(kept.now, HOST_ID, { BOX, STIMPAK, 4, HOST_ID });
	kept.Copy(0xC);
	const auto saved = kept.now.containerChanges.size();
	Move(kept.now, FRIEND_ID, { BOX, AMMO, 20, HOST_ID });
	Move(kept.now, FRIEND_ID, { BOX, STIMPAK, -4, HOST_ID });
	kept.now.deadActors.push_back(RAIDER2 + 1);
	REQUIRE(SessionFile::Save(kept.file, kept.now));
	for (int time = 0; time < 3; ++time) {
		const auto offer = kept.Look(0xC);
		REQUIRE(offer);
		REQUIRE(SessionBack::GoBack(*offer, NO_LOG));
		CHECK(!kept.Look(0xC));
		kept.now = *SessionFile::Load(kept.file);
		CHECK(InBox(kept.now, HOST_ID, STIMPAK) == 0);
		CHECK(InBox(kept.now, HOST_ID, AMMO) == 20);
		CHECK(kept.now.drops.empty());
		// The host's game loads the save, which has the four, and hears only what friends moved.
		std::map<std::uint32_t, std::int64_t> hears;
		for (const auto& change : kept.now.containerChanges | std::views::drop(saved)) {
			if (change.change.item == Protocol::CONTAINER_EMPTIED) {
				hears.clear();
			} else if (change.playerId != HOST_ID) {
				hears[change.change.item] += change.change.count;
			}
		}
		CHECK(hears == (std::map<std::uint32_t, std::int64_t>{ { STIMPAK, -4 }, { AMMO, 20 } }));
		Scrap(kept.now, HOST_ID, BOX);
		REQUIRE(SessionFile::Save(kept.file, kept.now));
	}
}

TEST("session back: a copy gone back to reads back with what the save itself has of it, and cut short it is none")
{
	TempFolder folder;
	auto       session = PlayedSession();
	const auto plain = SessionBack::Write(folder.path, false, { CHARACTER, 0xA1, 5, "Save3_x" }, session);
	CHECK(SessionBack::Read(folder.path, CHARACTER, 0xA1, false)->info.own == SessionBack::ALL_CHANGES);
	const auto back = SessionBack::Write(folder.path, false, { CHARACTER, 0xA1, 5, "Save3_x", 0 }, session);
	CHECK(back == plain + 8);
	const auto copy = SessionBack::Read(folder.path, CHARACTER, 0xA1, false);
	REQUIRE(copy);
	CHECK(copy->info.own == 0);
	CHECK(copy->info.save == "Save3_x");
	CHECK(copy->session.containerChanges == session.containerChanges);
	CHECK(SessionBack::List(folder.path, false).size() == 1);
	std::filesystem::resize_file(folder.path / SessionBack::FileName(CHARACTER, 0xA1, false), SessionBack::detail::HEADER + 7 + 4);
	CHECK(!SessionBack::Read(folder.path, CHARACTER, 0xA1, false));
	CHECK(SessionBack::List(folder.path, false).empty());
}

TEST("session back: a save made after hosting stopped has a copy of the kept session, and is asked about once hosting moved it on")
{
	Kept       kept;
	const auto there = [](const std::string&) { return true; };
	CHECK(!SessionBack::KeepStopped(kept.folder.path, false, { CHARACTER, 0xC, 0, "saveC" }, kept.file, 0x1234, 1, there));  // the world is in a friend's session
	CHECK(!kept.Look(0xC));
	REQUIRE(SessionBack::KeepStopped(kept.folder.path, false, { CHARACTER, 0xC, 0, "saveC" }, kept.file, kept.now.sessionId, 1, there));
	CHECK(SessionBack::List(kept.folder.path, false).back().info.key == 0xC);
	CHECK(!kept.Look(0xC));
	kept.now.deadActors.push_back(RAIDER2 + 1);
	REQUIRE(SessionFile::Save(kept.file, kept.now));
	CHECK(kept.Look(0xC));
	std::filesystem::remove(kept.file);
	CHECK(!kept.Look(0xC));
	CHECK(kept.why.contains("no session is kept"));
	CHECK(!SessionBack::KeepStopped(kept.folder.path, false, { CHARACTER, 0xD, 0, "saveD" }, kept.file, kept.now.sessionId, 1, there));
}

TEST("session back: a full disk changes nothing, and a stop in the middle is ended at the next start")
{
	Kept       kept;
	const auto offer = kept.Look(0xA);
	REQUIRE(offer);
	const auto blocked = SessionBack::Waiting(kept.file).string() + ".tmp";
	std::filesystem::create_directories(blocked);  // nothing can be written there
	CHECK(!SessionBack::GoBack(*offer, NO_LOG));
	CHECK(SessionFile::Load(kept.file)->deadActors.size() == 2);
	CHECK(!std::filesystem::exists(kept.file.string() + ".earlier"));
	CHECK(!SessionBack::Owed(kept.file));
	std::filesystem::remove(blocked);

	// Stopped before the kept one was set aside: it stands, and what was written goes.
	REQUIRE(SessionFile::Save(SessionBack::Waiting(kept.file), offer->merged.session));
	CHECK(SessionBack::Finish(kept.file));
	CHECK(SessionFile::Load(kept.file)->deadActors.size() == 2);
	// Stopped after it: the one from the save takes the place, rather than a fresh session.
	REQUIRE(SessionFile::Save(SessionBack::Waiting(kept.file), offer->merged.session));
	CHECK(!SessionBack::Owed(kept.file));
	REQUIRE(SessionFile::SetEarlierAside(kept.file, NO_LOG));
	CHECK(SessionBack::Owed(kept.file));
	CHECK(SessionBack::Finish(kept.file));
	CHECK(!SessionBack::Owed(kept.file));
	CHECK(SessionFile::Load(kept.file)->deadActors.size() == 1);
	CHECK(SessionBack::Finish(kept.file));
}

TEST("session back: a save's key is its own copy's while hosting, the loaded save's until then, and none after")
{
	SessionBack::World world;
	const auto         saved = [&] {
        SessionBack::World read;
        read.Loaded(world.Save());
        read.Started(false);
        return read.ToAsk();
	};
	CHECK(world.Save().empty());
	CHECK(!world.Hosted());
	world.Saving(0x11);
	world.Hosting();
	CHECK(world.Hosted());
	CHECK(saved() == 0x11);
	CHECK(saved() == 0);  // a save without a copy, hosting or after it

	std::vector<std::uint8_t> record(8);
	record[0] = 0x22;
	world.Revert();
	world.Loaded(record);
	world.Started(false);
	CHECK(world.ToAsk() == 0x22);
	CHECK(saved() == 0x22);  // played on without hosting: still ahead of that copy alone
	world.Hosting();
	CHECK(world.ToAsk() == 0);

	world.Loaded(record);
	world.Started(true);  // a death reload in the middle of hosting
	CHECK(world.ToAsk() == 0);
	world.Revert();
	world.Started(false);  // a save from before the feature
	CHECK(world.ToAsk() == 0);
	world.Loaded(std::vector<std::uint8_t>(5));
	world.Started(false);
	CHECK(world.ToAsk() == 0);
}

TEST("session back: the question is put up once, and hosting never waits for longer than its time")
{
	Question   question;
	const auto start = Question::Clock::now();
	CHECK(question.Next(start, true) == Question::Step::kNone);
	question.Ask(start);
	CHECK(question.Open());
	CHECK(question.Next(start, false) == Question::Step::kNone);
	CHECK(question.Next(start + 1s, true) == Question::Step::kShow);
	CHECK(question.Next(start + 2s, true) == Question::Step::kNone);
	const auto first = question.Serial();
	CHECK(question.Answer(first, Question::GO_BACK));
	CHECK(!question.Answer(first, Question::CARRY_ON));
	CHECK(question.Next(start + 3s, true) == Question::Step::kGoBack);
	CHECK(!question.Open());

	question.Ask(start);
	CHECK(!question.Answer(first, Question::GO_BACK));  // the old box's
	CHECK(question.Answer(question.Serial(), Question::CARRY_ON));
	CHECK(question.Next(start, true) == Question::Step::kCarryOn);

	question.Ask(start);  // never shown, or shown and never answered
	CHECK(question.Next(start + Question::ANSWER_WITHIN, false) == Question::Step::kTimeUp);
	CHECK(!question.Answer(question.Serial(), Question::GO_BACK));
	question.Ask(start);
	question.Drop();
	CHECK(question.Next(start + 1s, true) == Question::Step::kNone);
}

// ---- the server --------------------------------------------------------------------------------------------------------

namespace
{
	constexpr PeerId HOST_PEER = 1;
	constexpr PeerId FRIEND_PEER = 2;

	bool AskCopy(Fixture& a_f, const std::filesystem::path& a_folder, std::uint64_t a_key, std::uint32_t a_after)
	{
		a_f.server.KeepCopy({ a_folder, a_folder / "Saves", false, { CHARACTER, a_key, 0, "save" + std::to_string(a_key) }, a_after });
		return true;
	}
}

TEST("session back: a save's copy is written once the host's last moves are in, and none without them")
{
	TempFolder      folder;
	Server::Options options;
	options.hostIdentity = HOST;
	options.sessionFile = (folder.path / "kept.session").string();
	Fixture f{ options };
	REQUIRE(JoinHost(f, HOST_PEER));
	AskCopy(f, folder.path, 1, 1);
	Sync(f, HOST_PEER);
	Sync(f, HOST_PEER);
	CHECK(SessionBack::List(folder.path, false).empty());
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::ContainerChange{ CHEST, STIMPAK, -2 }, MT::kReportContainer));
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostInfoRequest{}));
	REQUIRE(f.LoggedSoon("a copy of the session is kept with the save"));
	const auto copy = SessionBack::Read(folder.path, CHARACTER, 1, false);
	REQUIRE(copy);
	CHECK(copy->session.containerChanges.size() == 1);
	CHECK(copy->session.sessionId != 0);

	AskCopy(f, folder.path, 2, 9);  // never heard
	Sync(f, HOST_PEER);
	Sync(f, HOST_PEER);
	f.Advance(11s);
	CHECK(f.LoggedSoon("the save has no copy of the session"));
	CHECK(SessionBack::List(folder.path, false).size() == 1);
}

TEST("session back: a save made just before the host's game goes has its copy, and one hosting stopped too soon for is said")
{
	TempFolder      folder;
	Server::Options options;
	options.hostIdentity = HOST;
	options.sessionFile = (folder.path / "kept.session").string();
	Fixture f{ options };
	REQUIRE(JoinHost(f, HOST_PEER));
	f.HoldClock();  // no tick comes between the host's last packet and its going
	AskCopy(f, folder.path, 1, 1);
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::ContainerChange{ CHEST, STIMPAK, -2 }, MT::kReportContainer));
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostInfoRequest{}));
	f.fake->Drop(HOST_PEER);
	REQUIRE(f.LoggedSoon("a copy of the session is kept with the save"));
	const auto copy = SessionBack::Read(folder.path, CHARACTER, 1, false);
	REQUIRE(copy);
	CHECK(copy->session.containerChanges.size() == 1);

	AskCopy(f, folder.path, 2, 1);  // never heard
	f.server.Stop();
	CHECK(f.Logged("1 saves have no copy of the session"));
	CHECK(SessionBack::List(folder.path, false).size() == 1);
}

TEST("session back: a save loaded while hosting is compared by the server, with the session as it is then")
{
	TempFolder      folder;
	Server::Options options;
	options.hostIdentity = HOST;
	options.sessionFile = (folder.path / "kept.session").string();
	Fixture f{ options };
	REQUIRE(JoinHost(f, HOST_PEER));
	const auto check = [&](std::uint64_t a_key) {
		f.server.CheckBack({ folder.path, false, CHARACTER, a_key });
		std::optional<SessionBack::Behind> answer;
		for (int i = 0; i < 6000 && !answer; ++i) {
			answer = f.server.TakeBackAnswer();
			std::this_thread::sleep_for(5ms);
		}
		REQUIRE(answer);
		CHECK(answer->key == a_key);
		CHECK(!answer->quests);  // none of these is a quest's
		CHECK(!f.server.TakeBackAnswer());  // given once
		return answer->differs;
	};
	// (Made in one game: a copy is read without it, and so is the session it is held against.)
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::ContainerChange{ CHEST, Protocol::FIRST_GEAR_NUMBER, 1 }, MT::kReportContainer));
	Sync(f, HOST_PEER);
	AskCopy(f, folder.path, 1, 1);
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostInfoRequest{}));
	REQUIRE(f.LoggedSoon("a copy of the session is kept with the save"));
	CHECK(!check(1));  // nothing done since
	CHECK(f.Logged("nothing a player sees has changed"));
	CHECK(!check(7));  // its copy is gone: hosting again could not ask either
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::ContainerChange{ CHEST, STIMPAK, -2 }, MT::kReportContainer));
	Sync(f, HOST_PEER);
	CHECK(check(1));
}

TEST("session back: a save loaded while hosting brings the question each time quests would go back, and once a session for anything else")
{
	using Behind = SessionBack::Behind;
	SessionBack::LoadAsk ask;
	ask.Hosting();
	CHECK(!ask.OnLoad(0));  // a save with no copy: hosting again could not ask either
	CHECK(ask.OnLoad(0xA));
	CHECK(!ask.OnAnswer(Behind{ 0xA, false, false }));
	CHECK(ask.OnLoad(0xA));
	CHECK(ask.OnLoad(0xB));  // loaded again before the answer
	CHECK(!ask.OnAnswer(Behind{ 0xA, true, true }));
	CHECK(ask.OnAnswer(Behind{ 0xB, true, false }));
	CHECK(!ask.OnAnswer(Behind{ 0xB, true, true }));  // answered already
	CHECK(ask.OnLoad(0xB));
	CHECK(!ask.OnAnswer(Behind{ 0xB, true, false }));  // reloading after a death: asked already
	for (int i = 0; i < 2; ++i) {
		CHECK(ask.OnLoad(0xB));
		CHECK(ask.OnAnswer(Behind{ 0xB, true, true }));  // a mission failed since: always
	}
	ask.Hosting();
	CHECK(ask.OnLoad(0xB));
	CHECK(ask.OnAnswer(Behind{ 0xB, true, false }));
}

TEST("session back: a yes to it holds for the same save loaded once more, for nothing else, and once")
{
	using Clock = SessionBack::LoadAgain::Clock;
	using Loaded = SessionBack::LoadAgain::Loaded;
	const auto             now = Clock::now();
	SessionBack::LoadAgain again;
	CHECK(again.OnLoaded(false, 7, 0) == Loaded::kNotAsked);
	CHECK(!again.TakeYes(0));

	again.Ask(7, 0xA, now);
	CHECK(again.Waiting());
	again.OnLoadBegins(now + 1s);
	CHECK(!again.Late(now + 10min));  // a slow load is no late one
	CHECK(again.OnLoaded(false, 7, 0xA) == Loaded::kSame);
	CHECK(!again.Waiting());
	CHECK(again.TakeYes(0xA));
	CHECK(!again.TakeYes(0xA));

	// Another save, another character's or a new game instead: nothing is agreed to, and the player is told.
	const auto instead = [&](bool a_new, std::uint64_t a_character, std::uint64_t a_key) {
		again.Ask(7, 0xA, now);
		again.OnLoadBegins(now + 1s);
		return again.OnLoaded(a_new, a_character, a_key) == Loaded::kOther && !again.TakeYes(0xA) && !again.Waiting();
	};
	CHECK(instead(false, 7, 0xB));  // a new autosave in its slot
	CHECK(instead(false, 8, 0xA));
	CHECK(instead(true, 7, 0xA));

	// Agreed to, but hosting could not ask by then: the next load knows nothing of it.
	again.Ask(7, 0xA, now);
	CHECK(again.OnLoaded(false, 7, 0xA) == Loaded::kSame);
	CHECK(again.OnLoaded(false, 7, 0xA) == Loaded::kNotAsked);
	CHECK(!again.TakeYes(0xA));

	// The game asks first whether to load it, and the player takes their time: no late one until the box is long gone.
	again.Ask(7, 0xA, now);
	again.OnBoxOpen(now + 1s);
	again.OnBoxOpen(now + 50s);
	again.OnBoxOpen(now + 100s);
	CHECK(!again.Late(now + 100s + SessionBack::LoadAgain::LOADS_WITHIN));
	CHECK(again.Late(now + 101s + SessionBack::LoadAgain::LOADS_WITHIN));
	again.OnBoxOpen(now + 200s);  // nothing waits any more
	CHECK(!again.Waiting());
	CHECK(!again.Late(now + 1h));

	// The load never began.
	again.Ask(7, 0xA, now);
	CHECK(!again.Late(now + SessionBack::LoadAgain::LOADS_WITHIN));
	CHECK(again.Late(now + SessionBack::LoadAgain::LOADS_WITHIN + 1s));
	CHECK(!again.Late(now + SessionBack::LoadAgain::LOADS_WITHIN + 1s));
	CHECK(again.OnLoaded(false, 7, 0xA) == Loaded::kNotAsked);
}

TEST("session back: after a yes the same save, loaded again with hosting stopped, is one hosting can go back with")
{
	Kept                      kept;
	SessionBack::World        world;
	std::vector<std::uint8_t> record;
	SessionBack::detail::Put(record, std::uint64_t{ 0xA });
	world.Hosting();
	world.Loaded(record);
	world.Started(true);
	CHECK(world.LoadedKey() == 0xA);
	CHECK(kept.Look(world.LoadedKey()));  // as the server compares: the question comes
	CHECK(world.ToAsk() == 0);            // hosting stopped and started again without a load: no question
	world.Loaded(record);
	CHECK(world.SavedKey() == 0xA);  // known before the world starts: hosting stops first
	world.Started(false);
	CHECK(kept.Look(world.ToAsk()));
}

TEST("session back: hosted after going back, a friend is given what their container held, once, and the host's undone take is undone for them")
{
	TempFolder folder;
	const auto file = folder.path / "kept.session";
	auto       copy = Base();
	copy.plugins.clear();
	auto now = copy;
	Move(now, HOST_ID, { CHEST, STIMPAK, -3 });
	Build(now, HOST_ID, BOX);
	Move(now, FRIEND_ID, { BOX, AMMO, 12, HOST_ID });
	const auto back = Back(copy, now);
	REQUIRE(SessionFile::Save(file, back.session));

	Server::Options options;
	options.hostIdentity = HOST;
	options.sessionFile = file.string();
	Fixture f{ options };
	REQUIRE(JoinHost(f, HOST_PEER));
	REQUIRE(f.Join(FRIEND_PEER, Hello("Friend", FRIEND)));
	const auto record = [&](PeerId a_peer, std::uint64_t a_character, std::vector<std::uint32_t> a_taken) {
		Protocol::DropRecord said;
		said.sessionId = 0x5E55;
		said.character = a_character;
		said.taken = std::move(a_taken);
		f.fake->Deliver(a_peer, Protocol::Encode(said));
	};
	record(HOST_PEER, HOST_COOP, {});  // the host's world never made such a trade, and must not take it back
	record(FRIEND_PEER, FRIEND_COOP, {});
	std::vector<std::vector<std::uint8_t>> got;
	REQUIRE(Await(f, FRIEND_PEER, MT::kTrade, got));
	const auto trades = Decoded(got, MT::kTrade, [](auto a_data) { return Protocol::DecodeTrade(a_data); });
	REQUIRE(trades.size() == 1);
	CHECK(trades[0].item.base == AMMO);
	CHECK(trades[0].item.count == 12);
	CHECK(trades[0].item.ownerId == HOST_ID);
	std::int32_t chest = 0;
	for (const auto& state : WorldStates(got)) {
		for (const auto& change : state.containerChanges) {
			chest += change.change.container == CHEST ? change.change.count : 0;
		}
	}
	CHECK(chest == 0);
	f.fake->Deliver(FRIEND_PEER, Protocol::Encode(Protocol::ClaimDrop{ trades[0].item.dropId, Protocol::DropClaim::kTake }));
	got.clear();
	REQUIRE(Await(f, FRIEND_PEER, MT::kDropGone, got));
	f.Advance(60s);
	record(FRIEND_PEER, FRIEND_COOP, { trades[0].item.dropId });
	CHECK(Count(Received(f, FRIEND_PEER), MT::kTrade) == 0);
}

TEST("session back: a friend's game that says an undone stage again as it is let back in doesn't push the quest forward")
{
	Server::Options options;
	options.hostIdentity = HOST;
	options.undoneStages = { { 0x000229E6, 20 } };
	Fixture f{ options };
	REQUIRE(JoinHost(f, HOST_PEER));
	REQUIRE(f.Join(FRIEND_PEER, Hello("Friend", FRIEND)));
	f.HoldClock();
	const auto say = [&](PeerId a_peer, std::uint16_t a_stage) {
		f.fake->Deliver(a_peer, Protocol::Encode(Protocol::QuestStage{ .quest = 0x000229E6, .stage = a_stage }, MT::kReportQuestStage));
	};
	Clear(f, { HOST_PEER, FRIEND_PEER });
	say(FRIEND_PEER, 20);
	Sync(f, FRIEND_PEER);
	CHECK(Count(Received(f, HOST_PEER), MT::kQuestStage) == 0);
	CHECK(f.Logged("before the session went back"));
	f.Advance(31s);
	say(FRIEND_PEER, 20);  // done in play, later on
	Sync(f, FRIEND_PEER);
	CHECK(Count(Received(f, HOST_PEER), MT::kQuestStage) == 1);
}

TEST("session back: the size and the time of a copy of a long session")
{
	auto         session = Base();
	std::mt19937 random{ 1 };
	for (std::uint32_t i = 0; i < 20000; ++i) {
		Move(session, i % 2 + 1, { 0x00010000 + random() % 4000, 0x00020000 + random() % 900, static_cast<std::int32_t>(random() % 20) + 1 });
	}
	for (std::uint32_t i = 0; i < 3000; ++i) {
		session.deadActors.push_back(0x00030000 + i);
		session.pickedUp.push_back(0x00040000 + i);
		session.pickers.push_back(1);
		session.questStages.push_back({ .quest = 0x00050000 + i / 10, .stage = static_cast<std::uint16_t>(i % 10) });
	}
	for (std::uint32_t i = 0; i < 4000; ++i) {
		Build(session, HOST_ID, 0xFF000800 + i);
	}
	TempFolder folder;
	const auto began = std::chrono::steady_clock::now();
	const auto bytes = SessionBack::Write(folder.path, false, { CHARACTER, 1, 1, "x" }, session);
	const auto wrote = std::chrono::steady_clock::now();
	const auto copy = SessionBack::Read(folder.path, CHARACTER, 1, false);
	const auto read = std::chrono::steady_clock::now();
	REQUIRE(copy);
	(void)Back(copy->session, session);
	const auto merged = std::chrono::steady_clock::now();
	const auto ms = [](auto a_time) { return std::chrono::duration<double, std::milli>(a_time).count(); };
	std::printf("  copy: %zu KB, written in %.1f ms, read in %.1f ms, merged in %.1f ms\n", bytes / 1024, ms(wrote - began), ms(read - wrote), ms(merged - read));
	CHECK(bytes > 0);
	CHECK(bytes < 4u << 20);
}
