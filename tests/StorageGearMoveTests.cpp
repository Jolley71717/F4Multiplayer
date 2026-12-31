// Single moves of weapons and armor at the host's shared containers (Server::Options::storageGear), against a real server: every
// gun is counted in every world at the end. What a viewer is told is in StorageGearGameTests.cpp, stashes and shares in
// StorageGearStashTests.cpp.

#include "StorageGearGame.h"

using namespace GearTest;

TEST("storage gear moves: a friend takes one of two guns that differ in a mod: that one goes, and the host is told which first")
{
	Worlds w;
	w.host.chest.Add(Gun(BARREL), 1);
	w.host.chest.Add(Gun(SIGHT), 1);
	w.host.Name({ Gun(BARREL), Gun(SIGHT) });
	w.host.List();
	w.guest.View();
	w.guest.Name({ Gun(SIGHT) });
	w.guest.Move(Gun(SIGHT), -1);
	w.Hear();  // (a change before what its number stands for counts there)
	CHECK(w.host.chest.Of(Gun(BARREL)) == 1);
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
	CHECK(w.guest.carried.Of(Gun(SIGHT)) == 1);
	CHECK(w.Booked(Gun(BARREL)) == 1);
	CHECK(w.Booked(Gun(SIGHT)) == 0);
	CHECK(w.Total(Gun(BARREL)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
}

TEST("storage gear moves: a gun nobody named before goes in, and every player can say which it is")
{
	Worlds w;
	w.OtherComes();
	w.host.List();
	w.guest.View();
	w.guest.carried.Add(Gun(SIGHT), 1);
	w.guest.Name({ Gun(SIGHT) });
	w.guest.Move(Gun(SIGHT), 1);
	w.Hear();
	for (const auto* game : { &w.host, &w.guest, &w.other }) {
		REQUIRE(game->changes.size() == 1u);
		const auto gun = game->known.find(game->changes[0].change.item);
		CHECK((gun != game->known.end() && gun->second == Gun(SIGHT)));
	}
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.Booked(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
}

TEST("storage gear moves: two friends take the last gun: one has it, the other is refused by the number they used")
{
	Worlds w;
	w.OtherComes();
	w.host.chest.Add(Gun(SIGHT), 1);
	w.host.Name({ Gun(SIGHT) });
	w.host.List();
	w.guest.View();
	w.other.View();
	w.guest.Name({ Gun(SIGHT) });
	w.other.Name({ Gun(BARREL), Gun(SIGHT) });  // their second, the session's first
	w.guest.Move(Gun(SIGHT), -1);
	w.other.Move(Gun(SIGHT), -1);
	w.Hear();
	REQUIRE(w.other.refused.size() == 1u);
	CHECK((w.other.refused[0] == StorageRefusal{ CHEST, OwnGearItem(2), -1, STORAGE_NOT_NUMBERED, StorageReason::kNotHeld }));
	CHECK(w.guest.carried.Of(Gun(SIGHT)) == 1);
	CHECK(w.other.carried.Of(Gun(SIGHT)) == 0);
	CHECK(w.other.carried.Of(Gun(BARREL)) == 0);
	CHECK(w.Total(Gun(SIGHT)) == 1);
}

TEST("storage gear moves: own numbers that are other guns in the session: each move is of the right one, the host's own too")
{
	Worlds w;
	w.host.chest.Add(Gun(BARREL), 2);
	w.host.chest.Add(Gun(SIGHT), 2);
	w.guest.Name({ Gun(STIMPAK), Gun(SIGHT), Gun(BARREL) });  // the session's 1, 2, 3
	w.host.Name({ Gun(BARREL), Gun(SIGHT), Gun(STIMPAK) });   // ... are 3, 2, 1 to the host
	w.host.List();
	w.guest.View();
	w.host.Move(Gun(BARREL), -1);
	CHECK(w.Booked(Gun(BARREL)) == 1);  // (the host lists nothing again)
	CHECK(w.Booked(Gun(SIGHT)) == 2);
	w.host.Move(Gun(BARREL), 1);
	w.host.Move(Gun(SIGHT), -1);
	w.guest.Move(Gun(BARREL), -2);
	w.guest.Move(Gun(BARREL), 1);
	w.Hear();
	CHECK(w.host.refused.empty());
	CHECK(w.guest.refused.empty());
	CHECK(w.host.chest.Of(Gun(BARREL)) == 1);
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.guest.carried.Of(Gun(BARREL)) == 1);
	CHECK(w.Booked(Gun(BARREL)) == 1);
	CHECK(w.Booked(Gun(SIGHT)) == 1);
	CHECK(w.Booked(Gun(STIMPAK)) == 0);
	CHECK(w.Total(Gun(BARREL)) == 2);
	CHECK(w.Total(Gun(SIGHT)) == 2);
}

TEST("storage gear moves: a number never named, or named blank, is refused and never numbered: a take, a put and a late move; the host's is let go")
{
	Worlds w;
	w.host.chest.Add(Gun(SIGHT), 1);
	w.host.Name({ Gun(SIGHT) });
	w.host.List();
	w.guest.View();
	w.guest.Raw(CHEST, OwnGearItem(1), -1);  // the session's first is in there, but it isn't theirs
	w.guest.Raw(CHEST, OwnGearItem(1), 1);
	w.guest.Name({ GearEntry{} });
	w.guest.Raw(CHEST, OwnGearItem(1), -1);
	w.guest.Send(Protocol::Encode(Protocol::WorldRequest{ w.guest.session, 0, Protocol::WorldRequest::kLoad }));
	w.guest.Settle(2, 0, {}, { { CHEST, OwnGearItem(2), -1 }, { CHEST, OwnGearItem(2), 1 } });
	w.host.Raw(CHEST, OwnGearItem(7), -1);
	w.host.Raw(CHEST, OwnGearItem(7), 1);
	w.Hear();
	REQUIRE(w.guest.refused.size() == 5u);
	for (const auto& refusal : w.guest.refused) {
		CHECK((refusal.reason == StorageReason::kCantHold && refusal.index == STORAGE_NOT_NUMBERED));
	}
	CHECK(w.guest.refused[4].item == OwnGearItem(2));
	CHECK(w.host.refused.empty());
	CHECK(w.f.LoggedTimes("move of a weapon or armor it never named") == 1u);
	CHECK(w.host.changes.empty());
	CHECK(w.guest.changes.empty());
	CHECK(w.Booked(Gun(SIGHT)) == 1);
}

TEST("storage gear moves: a gun the host's game lacks the base or one mod of is refused, and one it has goes in")
{
	Worlds     w{ Options(), { "Fallout4.esm" }, { "Fallout4.esm", "Mod.esp" } };
	const auto base = GearEntry{ .base = MOD_FORM, .mods = { { BARREL, 0, 1 } }, .name = {} };
	const auto mod = GearEntry{ .base = 0x0000'4822, .mods = { { BARREL, 0, 1 }, { MOD_FORM + 1, 0, 1 } }, .name = {} };
	w.host.List();
	w.guest.View();
	w.guest.Name({ base, mod, Gun(BARREL) });
	for (const auto& gun : { base, mod, Gun(BARREL) }) {
		w.guest.carried.Add(gun, 1);
		w.guest.Move(gun, 1);
	}
	w.host.Hear();
	w.guest.Hear();
	REQUIRE(w.guest.refused.size() == 2u);
	CHECK((w.guest.refused[0] == StorageRefusal{ CHEST, OwnGearItem(1), 1, STORAGE_NOT_NUMBERED, StorageReason::kCantHold }));
	CHECK((w.guest.refused[1] == StorageRefusal{ CHEST, OwnGearItem(2), 1, STORAGE_NOT_NUMBERED, StorageReason::kCantHold }));
	CHECK(w.guest.carried.Of(base) == 1);
	CHECK(w.guest.carried.Of(mod) == 1);
	CHECK(w.host.chest.Of(Gun(BARREL)) == 1);
	CHECK(w.Total(Gun(BARREL)) == 1);
}

TEST("storage gear moves: at a container nobody keeps, or a built one, no gun is numbered, and other items are")
{
	Worlds w;
	w.host.Name({ Gun(SIGHT) });
	w.guest.Name({ Gun(SIGHT) });
	Protocol::WorkshopItem crate;
	crate.refId = CRATE;
	crate.base = 0x0001'F2A1;
	crate.workshop = 0x0002'50FE;
	w.host.Send(Protocol::Encode(crate, MT::kReportWorkshopItem));
	for (auto* game : { &w.host, &w.guest }) {
		game->Raw(LOOSE, OwnGearItem(1), 1);
		game->Raw(CRATE, OwnGearItem(1), 1, w.host.id);
		game->Raw(LOOSE, STIMPAK, 1);
		game->Raw(CRATE, STIMPAK, 1, w.host.id);
	}
	w.Hear();
	REQUIRE(w.guest.refused.size() == 2u);
	CHECK((w.guest.refused[0] == StorageRefusal{ LOOSE, OwnGearItem(1), 1, STORAGE_NOT_NUMBERED, StorageReason::kClosed }));
	CHECK((w.guest.refused[1] == StorageRefusal{ CRATE, OwnGearItem(1), 1, STORAGE_NOT_NUMBERED, StorageReason::kCantHold, w.host.id }));
	REQUIRE(w.host.refused.size() == 1u);  // no listing would put a built one right
	CHECK((w.host.refused[0] == StorageRefusal{ CRATE, OwnGearItem(1), 1, STORAGE_NOT_NUMBERED, StorageReason::kCantHold, w.host.id }));
	CHECK(w.f.LoggedTimes("move of a weapon or armor at a container nobody keeps") == 1u);
	REQUIRE(w.host.changes.size() == 4u);
	for (const auto& change : w.host.changes) {
		CHECK(change.change.item == STIMPAK);
	}
}

TEST("storage gear moves: a take the host's chest is short of is given back by the session's number, also to a friend who was away")
{
	for (const bool away : { false, true }) {
		Worlds w;
		w.host.chest.Add(Gun(SIGHT), 1);
		w.guest.Name({ Gun(SIGHT), Gun(BARREL) });
		w.host.Name({ Gun(BARREL), Gun(SIGHT) });
		w.host.List();
		w.host.chest.Add(Gun(SIGHT), -1);  // gone from there, and not told yet
		w.guest.View();
		w.guest.Move(Gun(SIGHT), -1);
		if (away) {
			w.host.Hear();
			w.guest.Rejoin(1);  // their world has the take already: no world state names the gun
			w.guest.Settle(1, 1);
		}
		w.Hear();
		REQUIRE(w.guest.refused.size() == 1u);
		CHECK((w.guest.refused[0] == StorageRefusal{ CHEST, OwnGearItem(1), -1, 0, StorageReason::kShort }));
		CHECK(w.Total(Gun(SIGHT)) == 0);
		CHECK(w.Total(Gun(BARREL)) == 0);
	}
}

TEST("storage gear moves: a joiner, and a player owed the world after loads, are told what the numbers stand for before its changes")
{
	auto options = Options();
	options.worldStateRefill = std::chrono::hours{ 1 };
	Worlds w{ options };
	w.host.chest.Add(Gun(SIGHT), 1);
	w.host.Name({ Gun(SIGHT), Gun(BARREL) });
	w.host.List();
	w.host.Move(Gun(SIGHT), -1);
	w.other.Join();  // (nothing viewed)
	w.Hear();
	REQUIRE(w.other.changes.size() == 1u);
	CHECK(w.other.known.size() == 1u);

	for (int i = 0; i < 100 && !w.f.Logged("has asked for the world too often"); ++i) {
		w.other.Send(Protocol::Encode(Protocol::WorldRequest{ w.other.session, 1, Protocol::WorldRequest::kLoad }));
	}
	REQUIRE(w.f.Logged("has asked for the world too often"));
	w.host.carried.Add(Gun(BARREL), 1);
	w.host.Move(Gun(BARREL), 1);
	w.Hear();
	CHECK(w.other.changes.size() == 1u);  // owed
	w.f.Advance(std::chrono::hours{ 2 });
	auto packets = std::vector<std::vector<std::uint8_t>>{};
	REQUIRE(Await(w.f, OTHER_PEER, MT::kWorldState, packets));
	std::optional<std::size_t> table;
	std::optional<std::size_t> world;
	for (std::size_t i = 0; i < packets.size(); ++i) {
		if (Protocol::PeekType(packets[i]) == MT::kGearTable) {
			table = i;
		} else if (const auto state = Protocol::PeekType(packets[i]) == MT::kWorldState ? Protocol::DecodeWorldState(packets[i]) : std::nullopt; state && !state->containerChanges.empty()) {
			world = i;
		}
	}
	REQUIRE(world);
	CHECK((table && *table < *world));
}

TEST("storage gear moves: a take undone for a loaded world names its gun to a player who came back since")
{
	Worlds w;
	w.OtherComes();
	w.host.chest.Add(Gun(SIGHT), 1);
	w.host.Name({ Gun(SIGHT) });
	w.host.List();
	w.guest.View();
	w.guest.Name({ Gun(SIGHT) });
	w.guest.Move(Gun(SIGHT), -1);
	w.Hear();
	w.other.Rejoin(1);  // has the take: told of no gun
	w.guest.carried.Add(Gun(SIGHT), -1);  // a save from before it
	w.guest.Send(Protocol::Encode(Protocol::WorldRequest{ w.guest.session, 0, Protocol::WorldRequest::kLoad }));
	w.guest.Settle(2, 1, { 0 });
	w.Hear();
	REQUIRE(w.other.changes.size() == 1u);
	CHECK((w.other.changes[0].playerId == 0 && w.other.changes[0].change.count == 1));
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.Booked(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
}

TEST("storage gear moves: a late put after a rejoin is refused until its gun is named anew, then goes in")
{
	Worlds w;
	w.host.Name({ Gun(BARREL) });
	w.host.List();
	w.guest.View();
	w.guest.Name({ Gun(BARREL), Gun(SIGHT) });
	w.guest.carried.Add(Gun(SIGHT), 1);

	// Put in as the connection goes. The game that comes back sends it with a number of before.
	w.guest.Rejoin(0);
	w.guest.Settle(1, 0, {}, { { CHEST, OwnGearItem(2), 1 } });
	w.Hear();
	REQUIRE(w.guest.refused.size() == 1u);
	CHECK((w.guest.refused[0] == StorageRefusal{ CHEST, OwnGearItem(2), 1, STORAGE_NOT_NUMBERED, StorageReason::kCantHold }));
	CHECK(w.host.changes.empty());
	CHECK(w.Total(Gun(SIGHT)) == 1);

	// ... and here named, by another number than before.
	w.guest.Rejoin(0);
	w.guest.Name({ Gun(SIGHT) });
	w.guest.carried.Add(Gun(SIGHT), -1);
	w.guest.Settle(1, 0, {}, { { CHEST, OwnGearItem(1), 1 } });
	w.Hear();
	CHECK(w.guest.refused.empty());
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.host.chest.Of(Gun(BARREL)) == 0);
	CHECK(w.Booked(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
}

TEST("storage gear moves: switched off, such an item is what it was: refused to a friend at storage, numbered as it is elsewhere")
{
	Worlds w{ Options(false) };
	w.host.Name({ Gun(BARREL), Gun(SIGHT) });
	w.guest.Name({ Gun(SIGHT) });
	w.host.List();
	w.guest.View();
	w.guest.Raw(CHEST, OwnGearItem(1), 1);
	w.guest.Raw(CHEST, OwnGearItem(1), -1);
	w.guest.Raw(LOOSE, OwnGearItem(1), 1);
	w.host.Raw(CHEST, OwnGearItem(2), 1);
	w.host.Hear();
	w.guest.Hear();
	REQUIRE(w.guest.refused.size() == 2u);
	CHECK((w.guest.refused[0] == StorageRefusal{ CHEST, OwnGearItem(1), 1, STORAGE_NOT_NUMBERED, StorageReason::kCantHold }));
	CHECK((w.guest.refused[1] == StorageRefusal{ CHEST, OwnGearItem(1), -1, STORAGE_NOT_NUMBERED, StorageReason::kNotHeld }));
	REQUIRE(w.host.changes.size() == 2u);
	CHECK((w.host.changes[0].change == Protocol::ContainerChange{ LOOSE, OwnGearItem(1), 1 }));
	CHECK((w.host.changes[1].change == Protocol::ContainerChange{ CHEST, OwnGearItem(2), 1 }));
	CHECK(w.host.known.empty());
	CHECK(w.guest.known.empty());
}

// One gun, made from two object templates, lies in two stacks with the player who has them, and is one thing to the session.
TEST("storage gear moves: a gun in two stacks that differ in the template: a friend with a third takes one, and one is left")
{
	const auto made = [](std::uint16_t a_template) {
		auto gun = Gun(SIGHT);
		gun.templateIndex = a_template;
		return gun;
	};
	Worlds w;
	w.host.chest.Add(made(1), 1);
	w.host.chest.Add(made(2), 1);
	w.host.List();
	CHECK(w.host.named.size() == 2u);
	w.guest.Name({ made(3) });
	CHECK(w.Booked(made(1)) == 2);  // by the first one's template

	w.guest.Move(made(3), -1);
	w.Hear();
	CHECK(w.guest.refused.empty());
	CHECK(w.guest.carried.Of(made(3)) == 1);
	CHECK(w.host.chest.Of(made(1)) + w.host.chest.Of(made(2)) == 1);
	CHECK(w.Booked(made(1)) == 1);

	w.guest.Move(made(3), -2);  // more than is left
	w.Hear();
	CHECK(w.guest.refused.size() == 1u);
	CHECK(w.guest.carried.Of(made(3)) == 1);
	CHECK(w.Booked(made(1)) == 1);
}
