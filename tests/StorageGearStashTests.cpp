// Weapons and armor in a friend's stash and share (the one pile: common/StoragePile.h, Server::Options::storageGear), against a real
// server: every gun is counted in every world at the end. Ammo's are in StoragePileGameTests.cpp, single moves in
// StorageGearMoveTests.cpp.

#include "StorageGearGame.h"

using namespace GearTest;

namespace
{
	using Protocol::StashReason;
	using Protocol::StashRefusal;
	using Protocol::StorageStack;

	// The host's chest is listed, and holds a gun of the host's own that is nobody else's. The friend names their guns in another order
	// than the session has them, so a number that isn't translated is another gun.
	void Ready(Worlds& a_w)
	{
		a_w.host.chest.Add(Gun(STIMPAK), 1);
		a_w.host.Name({ Gun(STIMPAK) });
		a_w.host.List();
		a_w.guest.Name({ Gun(BARREL), Gun(SIGHT) });  // the session's second and third
		a_w.Hear();
	}

	// ... and the friend's one gun is in it.
	void Shared(Worlds& a_w, std::uint32_t a_mod = SIGHT)
	{
		Ready(a_w);
		a_w.guest.stash.Add(Gun(a_mod), 1);
		a_w.guest.Share();
		a_w.Hear();
		CHECK(a_w.host.chest.Of(Gun(a_mod)) == 1);
		CHECK(a_w.guest.stash.Of(Gun(a_mod)) == 0);
		CHECK(a_w.guest.onWay.empty());
	}

	bool Leaves(Worlds& a_w, Game& a_game)
	{
		a_game.Send(Protocol::EncodeLeaving());
		return a_w.Until([&] { return a_game.goodbye.has_value(); }) && a_game.goodbye->all;
	}

	void Turn(Worlds& a_w, bool a_on)
	{
		Protocol::LiveRules rules;
		rules.rules.sharedStorage = a_on;
		a_w.host.Send(Protocol::Encode(Protocol::HostCommand{ .action = Protocol::HostAction::kSetRules, .rules = rules }));
	}

	// The other friend takes the gun out of the chest.
	void OtherTakes(Worlds& a_w, std::uint32_t a_mod = SIGHT)
	{
		a_w.OtherComes();
		a_w.other.View();
		a_w.other.Name({ Gun(a_mod) });
		a_w.other.Move(Gun(a_mod), -1);
		a_w.Hear();
		CHECK(a_w.other.carried.Of(Gun(a_mod)) == 1);
	}

	// The host's own gun is where it was, whatever happened to the others'.
	void HostsIsThere(const Worlds& a_w)
	{
		CHECK(a_w.host.chest.Of(Gun(STIMPAK)) == 1);
		CHECK(a_w.Total(Gun(STIMPAK)) == 1);
	}
}

TEST("storage gear stash: a friend's two guns of one base go in, and each is theirs again as they leave")
{
	Worlds w;
	Ready(w);
	w.guest.stash.Add(Gun(BARREL), 1);
	w.guest.stash.Add(Gun(SIGHT), 2);
	w.guest.Share();
	w.Hear();
	CHECK(w.host.chest.Of(Gun(BARREL)) == 1);
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 2);
	CHECK(w.Booked(Gun(BARREL)) == 1);
	CHECK(w.Booked(Gun(SIGHT)) == 2);
	CHECK(w.guest.stashRefused.empty());
	CHECK(Leaves(w, w.guest));
	CHECK(w.guest.stash.Of(Gun(BARREL)) == 1);
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 2);
	CHECK(w.Total(Gun(BARREL)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 2);
	HostsIsThere(w);
}

TEST("storage gear stash: somebody took a friend's gun meanwhile: they get the other one back, and there is one of each in all")
{
	Worlds w;
	Ready(w);
	w.guest.stash.Add(Gun(BARREL), 1);
	w.guest.stash.Add(Gun(SIGHT), 1);
	w.guest.Share();
	w.Hear();
	OtherTakes(w);
	CHECK(Leaves(w, w.guest));
	CHECK(w.guest.stash.Of(Gun(BARREL)) == 1);
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 0);
	CHECK(w.Total(Gun(BARREL)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
	HostsIsThere(w);
}

TEST("storage gear stash: the host's chest is short of a share: its owner gets what there was, and the right gun")
{
	Worlds w;
	Ready(w);
	w.guest.stash.Add(Gun(BARREL), 1);
	w.guest.stash.Add(Gun(SIGHT), 2);
	w.guest.Share();
	w.Hear();
	w.host.chest.Add(Gun(SIGHT), -1);  // a script of the host's took it, untold
	CHECK(Leaves(w, w.guest));
	CHECK(w.guest.stash.Of(Gun(BARREL)) == 1);
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 1);
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
	HostsIsThere(w);
}

TEST("storage gear stash: the host lists a number it never named where a friend's gun is: every share stays, the ammo's too, until a good listing")
{
	Worlds w;
	w.host.chest.Add(Ammo(), 10);
	Shared(w);
	CHECK(w.Booked(Ammo()) == 10);
	w.host.Send(Protocol::Encode(Protocol::StorageListing{ CHEST, w.host.next, { { AMMO, 3 }, { w.host.Own(Gun(STIMPAK)), 1 }, { OwnGearItem(static_cast<std::uint32_t>(w.host.named.size()) + 1), 1 } } }, MT::kReportStorage));
	w.Hear();
	CHECK(w.Booked(Gun(SIGHT)) == 1);
	CHECK(w.Booked(Gun(STIMPAK)) == 1);
	CHECK(w.Booked(Ammo()) == 10);

	w.host.List();  // names what it hasn't, and says the same chest
	w.Hear();
	CHECK(w.Booked(Gun(SIGHT)) == 1);
	CHECK(w.Booked(Ammo()) == 10);
	CHECK(Leaves(w, w.guest));
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
	CHECK(w.host.chest.Of(Ammo()) == 10);
	HostsIsThere(w);
}

TEST("storage gear stash: two of a friend's numbers for one gun: each stack goes in, and back, on its own")
{
	Worlds w;
	w.host.List();
	w.guest.Name({ Gun(SIGHT), Gun(SIGHT) });
	w.guest.View();
	w.guest.onWay = { { Gun(SIGHT), 1 }, { Gun(SIGHT), 2 } };
	w.guest.Send(Protocol::Encode(Protocol::StashReport{ CHEST, { { OwnGearItem(1), 1 }, { OwnGearItem(2), 2 } } }));
	w.Hear();
	CHECK(w.guest.onWay.empty());
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 3);
	CHECK(Leaves(w, w.guest));
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 3);
	CHECK(w.Total(Gun(SIGHT)) == 3);

	// Closed to them by now: refused, each as they named it.
	w.guest.onWay = { { Gun(SIGHT), 1 }, { Gun(SIGHT), 2 } };
	w.guest.stash.Add(Gun(SIGHT), -3);
	w.guest.Send(Protocol::Encode(Protocol::StashReport{ CHEST, { { OwnGearItem(1), 1 }, { OwnGearItem(2), 2 } } }));
	w.Hear();
	REQUIRE(w.guest.stashRefused.size() == 1u);
	CHECK((w.guest.stashRefused[0] == StashRefusal{ CHEST, StashReason::kClosed, { { OwnGearItem(1), 1 }, { OwnGearItem(2), 2 } } }));
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 3);
}

TEST("storage gear stash: of a gun the host's game lacks, one the table has no number for and a good one, the good one goes in and each other is given back as it was")
{
	Worlds     w{ Options(), { "Fallout4.esm" }, { "Fallout4.esm", "Mod.esp" } };
	const auto lacking = GearEntry{ .base = 0x0000'4822, .mods = { { BARREL, 0, 1 }, { MOD_FORM, 0, 1 } }, .name = {} };
	const auto kind = [](std::size_t a_n) { return Gun(0x0002'0000 + static_cast<std::uint32_t>(a_n)); };
	w.host.List();

	// All the kinds a friend may add, but for one: then the one the host lacks, and one too many.
	constexpr std::size_t MOST = Protocol::MAX_GEAR_NUMBERS / 4;
	std::vector<GearEntry> names;
	for (std::size_t i = 0; i < MOST - 1; ++i) {
		names.push_back(kind(i));
		if (names.size() == Protocol::MAX_GEAR_PER_PACKET) {
			w.guest.Name(std::exchange(names, {}));
		}
	}
	names.push_back(lacking);
	names.push_back(Gun(SIGHT));
	w.guest.Name(names);
	for (const auto& gun : { lacking, Gun(SIGHT), kind(7) }) {
		w.guest.stash.Add(gun, 1);
	}
	w.guest.Share();
	w.Hear();
	REQUIRE(w.guest.stashRefused.size() == 1u);
	CHECK((w.guest.stashRefused[0] == StashRefusal{ CHEST, StashReason::kCantHold, { { w.guest.Own(lacking), 1 }, { w.guest.Own(Gun(SIGHT)), 1 } } }));
	CHECK(w.guest.stash.Of(lacking) == 1);
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 1);
	CHECK(w.host.chest.Of(kind(7)) == 1);
	CHECK(Leaves(w, w.guest));
	for (const auto& gun : { lacking, Gun(SIGHT), kind(7) }) {
		CHECK(w.guest.stash.Of(gun) == 1);
		CHECK(w.Total(gun) == 1);
	}
}

TEST("storage gear stash: past the pile's part of the log a gun is refused by the friend's own number, and is theirs")
{
	auto options = Options();
	options.maxWorldEntries = 15;  // the pile may use 5: one gun, with its way back
	Worlds w{ options };
	Ready(w);
	w.guest.stash.Add(Gun(BARREL), 1);
	w.guest.stash.Add(Gun(SIGHT), 1);
	w.guest.Share();
	w.Hear();
	REQUIRE(w.guest.stashRefused.size() == 1u);
	CHECK((w.guest.stashRefused[0] == StashRefusal{ CHEST, StashReason::kPileFull, { { w.guest.Own(Gun(SIGHT)), 1 } } }));
	CHECK(w.host.chest.Of(Gun(BARREL)) == 1);
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(BARREL)) == 1);
	HostsIsThere(w);
}

TEST("storage gear stash: a friend whose link fails has their share waiting: told by number first as they are back, and theirs as they leave")
{
	Worlds w;
	Shared(w);
	w.guest.Rejoin(w.guest.next);  // (no change to hear: the counts alone name the gun)
	w.Hear();
	CHECK(w.guest.known.size() == 1u);
	w.guest.Name({ Gun(SIGHT) });
	w.guest.SettleUp();
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
	CHECK(Leaves(w, w.guest));
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
	HostsIsThere(w);
}

TEST("storage gear stash: the host turns sharing off, or stops the session: everybody has their own gun again")
{
	for (const bool stops : { false, true }) {
		Worlds w;
		Shared(w);
		w.OtherComes();
		w.other.Name({ Gun(MOD_FORM), Gun(BARREL) });
		w.other.stash.Add(Gun(BARREL), 1);
		w.other.Share();
		w.Hear();
		CHECK(w.host.chest.Of(Gun(BARREL)) == 1);
		if (stops) {
			w.f.server.HandOut();
			CHECK(w.Until([&] { return w.f.server.HandedOut(); }));
		} else {
			Turn(w, false);
			CHECK(w.Until([&] { return w.guest.stash.Of(Gun(SIGHT)) + w.other.stash.Of(Gun(BARREL)) == 2; }));
		}
		CHECK(w.guest.stash.Of(Gun(SIGHT)) == 1);
		CHECK(w.other.stash.Of(Gun(BARREL)) == 1);
		CHECK(w.Total(Gun(SIGHT)) == 1);
		CHECK(w.Total(Gun(BARREL)) == 1);
		HostsIsThere(w);
	}
}

TEST("storage gear stash: the host's game gives the chest back: the shares go out first, and claimed again each gun is there once")
{
	Worlds w;
	Shared(w);
	w.guest.carried.Add(Gun(BARREL), 1);
	w.guest.Move(Gun(BARREL), 1);  // a single put, theirs too
	w.Hear();
	w.host.Send(Protocol::Encode(Protocol::StorageRelease{ CHEST }));
	CHECK(w.Until([&] { return w.f.Logged("given back by the host's game"); }));
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 1);
	CHECK(w.guest.stash.Of(Gun(BARREL)) == 1);
	w.host.List();
	w.Hear();
	CHECK(w.Total(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(BARREL)) == 1);
	w.guest.Share();
	w.Hear();
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.host.chest.Of(Gun(BARREL)) == 1);
	CHECK(w.Booked(Gun(SIGHT)) == 1);
	CHECK(w.Booked(Gun(BARREL)) == 1);
	HostsIsThere(w);
}

TEST("storage gear stash: what the session had put into the chest before it was claimed again is told by number first")
{
	Worlds w;
	Ready(w);
	w.OtherComes();
	w.guest.carried.Add(Gun(SIGHT), 1);
	w.guest.View();
	w.guest.Move(Gun(SIGHT), 1);
	w.Hear();
	w.host.Send(Protocol::Encode(Protocol::StorageRelease{ CHEST }));
	REQUIRE(w.Until([&] { return w.f.Logged("given back by the host's game"); }));
	w.host.List();
	w.Hear();
	// Back with a world that has every change: only what is told before the contents names the gun.
	w.other.Rejoin(w.other.next);
	w.other.SettleUp();
	w.Hear();
	CHECK(w.other.known.empty());
	w.other.heard.clear();
	w.f.Advance(std::chrono::seconds{ 2 });
	w.other.View();
	w.Hear();
	const auto place = [&](MT a_type) {
		return std::ranges::find_if(w.other.heard, [&](const auto& a_packet) { return Protocol::PeekType(a_packet) == a_type; }) - w.other.heard.begin();
	};
	const auto earlier = place(MT::kStorageEarlier);
	REQUIRE(earlier < std::ssize(w.other.heard));
	CHECK(place(MT::kGearTable) < earlier);
	CHECK(w.Total(Gun(SIGHT)) == 1);
	HostsIsThere(w);
}

TEST("storage gear stash: a friend loads a save from before the stash went in, one from after, and one from before with it handed back")
{
	Worlds w;
	Ready(w);
	w.guest.stash.Add(Gun(SIGHT), 1);
	const auto before = w.guest.Saved();
	w.guest.Share();
	w.Hear();
	const auto after = w.guest.Saved();
	const auto once = [&](std::int32_t a_chest, std::int32_t a_stash) {
		w.Hear();
		CHECK(w.host.chest.Of(Gun(SIGHT)) == a_chest);
		CHECK(w.guest.stash.Of(Gun(SIGHT)) == a_stash);
		CHECK(w.Total(Gun(SIGHT)) == 1);
	};
	w.guest.Load(before);
	once(1, 0);
	w.guest.Load(after);
	once(1, 0);
	CHECK(Leaves(w, w.guest));
	once(0, 1);
	const auto back = w.guest.Saved();
	for (const auto& save : { before, after, back }) {
		w.guest.Restore(save);
		w.guest.Rejoin(w.guest.next);
		w.Hear();
		w.guest.Name({ Gun(BARREL), Gun(SIGHT) });
		w.guest.SettleUp();
		once(0, 1);
		w.guest.Load(save);
		once(0, 1);
	}
	HostsIsThere(w);
}

TEST("storage gear stash: a friend's put is undone and done again, before and after its share was handed back")
{
	for (const bool handedBack : { false, true }) {
		Worlds w;
		Ready(w);
		w.guest.carried.Add(Gun(SIGHT), 1);
		w.guest.View();
		const auto before = w.guest.Saved();
		w.guest.Move(Gun(SIGHT), 1);
		w.Hear();
		const auto after = w.guest.Saved();
		CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
		if (handedBack) {
			CHECK(Leaves(w, w.guest));
			CHECK(w.guest.stash.Of(Gun(SIGHT)) == 1);
			w.guest.Rejoin(w.guest.next);
			w.Hear();
			w.guest.Name({ Gun(BARREL), Gun(SIGHT) });
			w.guest.SettleUp();
		}
		w.guest.Load(before);
		w.Hear();
		CHECK(w.guest.carried.Of(Gun(SIGHT)) == 1);
		CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
		CHECK(w.Total(Gun(SIGHT)) == 1);
		w.guest.Load(after);
		w.Hear();
		CHECK(w.guest.carried.Of(Gun(SIGHT)) == 0);
		CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
		CHECK(w.Total(Gun(SIGHT)) == 1);
		CHECK(w.Booked(Gun(SIGHT)) == 1);
		HostsIsThere(w);
	}
}

TEST("storage gear stash: the host loads a save from before the stash went in: the chest has it again, and its owner as they leave")
{
	Worlds w;
	Ready(w);
	const auto before = w.host.Saved();
	w.guest.stash.Add(Gun(SIGHT), 1);
	w.guest.Share();
	w.Hear();
	w.host.Load(before);
	w.Hear();
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.Booked(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
	CHECK(Leaves(w, w.guest));
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 1);
	w.host.Load(before);  // and once it is back with its owner
	w.Hear();
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
	CHECK(w.Total(Gun(SIGHT)) == 1);
	HostsIsThere(w);
}

TEST("storage gear stash: the host loads a save from between a share's way out of the chest and its owner having it")
{
	for (const bool given : { false, true }) {
		Worlds w;
		Shared(w);
		w.host.tellsDone = false;
		w.guest.Send(Protocol::EncodeLeaving());
		CHECK(w.Until([&] { return w.host.chest.Of(Gun(SIGHT)) == 0; }));
		CHECK(w.guest.stash.Of(Gun(SIGHT)) == 0);  // on its way
		const auto between = w.host.Saved();
		w.host.tellsDone = true;
		if (given) {
			CHECK(w.Until([&] { return w.guest.goodbye.has_value(); }));
		}
		w.host.Load(between);
		CHECK(w.Until([&] { return w.guest.goodbye.has_value(); }));
		CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
		CHECK(w.guest.stash.Of(Gun(SIGHT)) == 1);
		CHECK(w.Total(Gun(SIGHT)) == 1);
		HostsIsThere(w);
	}
}

TEST("storage gear stash: a debt told by a friend's own number that is another gun's in the session: that one is untouched, and theirs is paid")
{
	Worlds w;
	Ready(w);
	w.guest.stash.Add(Gun(BARREL), 1);
	w.guest.carried.Add(Gun(SIGHT), 1);
	const auto before = w.guest.Saved();
	w.guest.carried.Add(Gun(SIGHT), -1);  // into their own chest, before it goes in
	w.guest.stash.Add(Gun(SIGHT), 1);
	w.guest.Share();
	w.Hear();
	// To the friend the second is SIGHT, to the session it is BARREL.
	CHECK(w.guest.known.at(w.guest.Own(Gun(SIGHT))) == Gun(BARREL));
	w.guest.Load(before);
	w.Hear();
	CHECK(w.guest.carried.Of(Gun(SIGHT)) == 1);
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
	CHECK(w.host.chest.Of(Gun(BARREL)) == 1);
	CHECK(Leaves(w, w.guest));
	CHECK(w.guest.stash.Of(Gun(BARREL)) == 1);
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 0);
	CHECK(w.Total(Gun(BARREL)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
	HostsIsThere(w);
}

namespace
{
	// The friend carries the gun in one save, has it in the pile in the next, and loads the first: their world has it again, and owes it.
	void Owing(Worlds& a_w)
	{
		Ready(a_w);
		a_w.guest.carried.Add(Gun(SIGHT), 1);
		const auto before = a_w.guest.Saved();
		a_w.guest.carried.Add(Gun(SIGHT), -1);
		a_w.guest.stash.Add(Gun(SIGHT), 1);
		a_w.guest.Share();
		a_w.Hear();
		a_w.guest.Load(before, false);
		CHECK(a_w.guest.owed.Of(Gun(SIGHT)) == 1);
	}

	Protocol::StorageSettle Unnamed(const Game& a_game)
	{
		auto settle = a_game.Settling();
		settle.debts = { { CHEST, OwnGearItem(static_cast<std::uint32_t>(a_game.named.size() + 1)), 1 } };
		return settle;
	}
}

TEST("storage gear stash: a debt of a gun never named: nothing of that settle is done, and the next one pays it")
{
	Worlds w;
	Owing(w);
	const auto changes = w.host.changes.size();
	w.guest.Send(Protocol::Encode(Unnamed(w.guest)));
	w.Hear();
	CHECK(w.host.changes.size() == changes);
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.f.LoggedTimes("settle with a weapon or armor it never named") == 1u);
	w.guest.Raw(CHEST, OwnGearItem(1), 1);  // closed to them
	w.Hear();
	REQUIRE(w.guest.refused.size() == 1u);
	CHECK(w.guest.refused[0].reason == StorageReason::kClosed);
	w.guest.carried.Add(Gun(BARREL), -1);

	w.guest.Load(w.guest.Saved());
	w.Hear();
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
	CHECK(w.guest.carried.Of(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
	HostsIsThere(w);
}

TEST("storage gear stash: a debt that is paid, and then told as a gun never named: it stays paid")
{
	Worlds w;
	Owing(w);
	w.guest.SettleUp();
	w.Hear();
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
	w.guest.Load(w.guest.Saved(), false);
	w.guest.Send(Protocol::Encode(Unnamed(w.guest)));
	w.Hear();
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
	CHECK(w.Total(Gun(SIGHT)) == 1);
	w.guest.Load(w.guest.Saved());
	w.Hear();
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
	CHECK(w.Total(Gun(SIGHT)) == 1);
	HostsIsThere(w);
}

TEST("storage gear stash: a late move beside a debt of a gun never named is refused by the friend's own number, and there is one gun")
{
	for (const std::int32_t count : { -1, 1 }) {
		Worlds w;
		Owing(w);
		auto settle = Unnamed(w.guest);
		settle.late = { { CHEST, w.guest.Own(Gun(SIGHT)), count } };
		w.guest.carried.Add(Gun(SIGHT), -count);
		w.guest.Send(Protocol::Encode(settle));
		w.Hear();
		REQUIRE(w.guest.refused.size() == 1u);
		CHECK((w.guest.refused[0] == StorageRefusal{ CHEST, w.guest.Own(Gun(SIGHT)), count, STORAGE_NOT_NUMBERED, StorageReason::kClosed }));
		CHECK(w.guest.carried.Of(Gun(SIGHT)) == 1);
		CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);  // the debt is still to be paid
		w.guest.Load(w.guest.Saved());
		w.Hear();
		CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
		CHECK(w.guest.carried.Of(Gun(SIGHT)) == 1);
		CHECK(w.Total(Gun(SIGHT)) == 1);
		HostsIsThere(w);
	}
}

TEST("storage gear stash: a debt named blank is left out, and the rest of the settle is done")
{
	Worlds w;
	Owing(w);
	w.guest.Name({ GearEntry{} });
	auto settle = w.guest.Settling();
	settle.debts.push_back({ CHEST, OwnGearItem(3), 1 });
	w.guest.Send(Protocol::Encode(settle));
	w.Hear();
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
	CHECK(w.Total(Gun(SIGHT)) == 1);
	HostsIsThere(w);
}

// Known, and accepted: what somebody has used by then can't be taken back from them (StoragePile.h, "later"). It is the same with ammo,
// and the friend's next stash of that gun pays for it.
TEST("storage gear stash: a friend's gun is used by another, and the friend loads a save from before they found it: one too many as they find it again, until it goes in")
{
	Worlds w;
	Ready(w);
	const auto before = w.guest.Saved();
	w.guest.stash.Add(Gun(SIGHT), 1);
	w.guest.Share();
	w.Hear();
	OtherTakes(w);
	w.guest.Load(before);
	w.Hear();
	CHECK(w.other.carried.Of(Gun(SIGHT)) == 1);
	CHECK(w.guest.owed.Of(Gun(SIGHT)) == 1);
	w.guest.stash.Add(Gun(SIGHT), 1);
	CHECK(w.Total(Gun(SIGHT)) == 2);  // one gun was ever found in the world the friend plays
	w.guest.Share();
	w.Hear();
	CHECK(w.Total(Gun(SIGHT)) == 1);
	CHECK(w.other.carried.Of(Gun(SIGHT)) == 1);
	HostsIsThere(w);
}

TEST("storage gear stash: switched off, a weapon or armor of a stash is refused as before, and no number is told")
{
	Worlds w{ Options(false) };
	w.host.List();
	w.guest.Name({ Gun(SIGHT) });
	w.guest.stash.Add(Gun(SIGHT), 1);
	w.guest.Share();
	w.guest.Send(Protocol::Encode(Protocol::StashReport{ CHEST, { { STIMPAK, 2 } } }));
	w.Hear();
	REQUIRE(w.guest.stashRefused.size() == 1u);
	CHECK((w.guest.stashRefused[0] == StashRefusal{ CHEST, StashReason::kCantHold, { { OwnGearItem(1), 1 } } }));
	CHECK(w.guest.stash.Of(Gun(SIGHT)) == 1);
	REQUIRE(w.host.changes.size() == 1u);
	CHECK((w.host.changes[0].change == Protocol::ContainerChange{ CHEST, STIMPAK, 2 }));
	CHECK(w.host.known.empty());
	CHECK(w.guest.known.empty());
}
