// Weapons and armor an NPC of the host's game takes out of the one pile (Protocol::OthersTook), against a real server: a friend's comes
// back as the very one it was. Other items are in StoragePileGameTests.cpp, and which gun it was in GearStacksTests.cpp.

#include "StorageGearGame.h"

using namespace GearTest;

namespace
{
	constexpr std::uint32_t SETTLERS = 0x0001'0003;  // a mod: Gun(SETTLERS)

	// The host's own chest has two kinds of one base, and the friend's guns are of that base too. Each game has other numbers for them.
	struct Armory : Worlds
	{
		explicit Armory(Server::Options a_options = Options()) :
			Worlds(std::move(a_options))
		{
			guest.Name({ Gun(BARREL), Gun(SIGHT) });
			host.chest.Add(Gun(STIMPAK), 1);
			host.chest.Add(Gun(SETTLERS), 1);
			host.List();
			Hear();
		}

		void Stash(std::int32_t a_sights)
		{
			guest.stash.Add(Gun(BARREL), 1);
			guest.stash.Add(Gun(SIGHT), a_sights);
			guest.Share();
			Hear();
			REQUIRE(host.chest.Of(Gun(SIGHT)) >= a_sights);
			host.List();  // (its game names them as it lists them)
			Hear();
		}

		void NpcTakes(const GearEntry& a_gun, std::int32_t a_count = 1)
		{
			host.chest.Add(a_gun, -a_count);
			host.Send(Protocol::Encode(Protocol::OthersTook{ CHEST, host.Own(a_gun), a_count }));
			Hear();
		}

		// What the host's world has of each kind, that the session's count of it is the same, and that no other is there.
		void Has(std::int32_t a_stimpak, std::int32_t a_settlers, std::int32_t a_barrel, std::int32_t a_sight)
		{
			for (const auto& [mod, count] : { std::pair{ STIMPAK, a_stimpak }, std::pair{ SETTLERS, a_settlers }, std::pair{ BARREL, a_barrel }, std::pair{ SIGHT, a_sight } }) {
				CHECK(host.chest.Of(Gun(mod)) == count);
				CHECK(Booked(Gun(mod)) == count);
			}
		}

		bool Leaves()
		{
			guest.Send(Protocol::EncodeLeaving());
			return Until([&] { return guest.goodbye.has_value(); }) && guest.goodbye->all;
		}
	};
}

TEST("storage gear npc: a friend's gun an NPC takes is put back as the same one, the host's isn't, and the friend leaves with theirs")
{
	Armory a;
	a.Stash(2);
	CHECK(a.host.Own(Gun(SIGHT)) != a.guest.Own(Gun(SIGHT)));
	a.NpcTakes(Gun(SIGHT));
	a.Has(1, 1, 1, 2);
	a.NpcTakes(Gun(STIMPAK));
	a.Has(0, 1, 1, 2);
	a.NpcTakes(Gun(SIGHT), 2);
	a.Has(0, 1, 1, 2);
	CHECK(a.Leaves());
	CHECK(a.guest.stash.Of(Gun(SIGHT)) == 2);
	CHECK(a.guest.stash.Of(Gun(BARREL)) == 1);
	CHECK(a.host.chest.Of(Gun(SIGHT)) == 0);
	CHECK(a.host.chest.Of(Gun(SETTLERS)) == 1);
}

TEST("storage gear npc: of two guns alike, one the host's and one a friend's, the host's goes first")
{
	Armory a;
	a.host.chest.Add(Gun(SIGHT), 1);
	a.host.List();
	a.Stash(1);
	a.Has(1, 1, 1, 2);
	a.NpcTakes(Gun(SIGHT));
	a.Has(1, 1, 1, 1);
	a.NpcTakes(Gun(SIGHT));
	a.Has(1, 1, 1, 1);
	CHECK(a.Leaves());
	CHECK(a.guest.stash.Of(Gun(SIGHT)) == 1);
}

TEST("storage gear npc: a take after the host's load and before its chest is listed is put back too")
{
	Armory a;
	a.Stash(1);
	const auto save = a.host.Saved();
	a.host.Restore(save);
	++a.host.asked;
	a.f.Advance(std::chrono::seconds{ 2 });
	a.host.Send(Protocol::Encode(Protocol::WorldRequest{ a.host.session, a.host.next, Protocol::WorldRequest::kLoad }));
	a.Hear();
	a.NpcTakes(Gun(SIGHT));
	a.host.List();
	a.Hear();
	a.Has(1, 1, 1, 1);
	CHECK(a.Leaves());
	CHECK(a.guest.stash.Of(Gun(SIGHT)) == 1);
}

TEST("storage gear npc: a gun the host's game never named is left out and logged once, one named blank is left out, and with gear off all are")
{
	{
		Armory a;
		a.Stash(1);
		const auto next = OwnGearItem(static_cast<std::uint32_t>(a.host.named.size() + 1));
		for (int i = 0; i < 2; ++i) {
			a.host.Send(Protocol::Encode(Protocol::OthersTook{ CHEST, next, 1 }));
			a.Hear();
		}
		CHECK(a.f.LoggedCount("of a weapon or armor it never named: left out") == 1u);
		a.host.Name({ GearEntry{} });
		a.host.Send(Protocol::Encode(Protocol::OthersTook{ CHEST, next, 1 }));
		a.Has(1, 1, 1, 1);
	}
	Worlds w{ Options(false) };
	w.host.Send(Protocol::Encode(Protocol::StorageListing{ CHEST, 0, { { AMMO, 5 } } }, MT::kReportStorage));
	w.host.Name({ Gun(SIGHT) });
	w.host.Send(Protocol::Encode(Protocol::OthersTook{ CHEST, OwnGearItem(1), 1 }));
	CHECK(w.f.LoggedCount("of a weapon or armor it never named: left out") == 1u);
}
