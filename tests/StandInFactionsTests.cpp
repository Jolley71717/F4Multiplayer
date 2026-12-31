// The factions a friend's stand-in is in (src/game/StandInFactions.h): the wire format, the translation, the server's
// table of them for whoever joins later, and what a game puts its stand-in in and takes it out of.

#include "ServerFixture.h"

#include "FormTranslate.h"
#include "game/NpcRoll.h"
#include "game/SaveStrays.h"
#include "game/StandInFactions.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;
using Protocol::FactionRank;
using Protocol::PlayerFactions;
using StandInFactions::Factions;
using StandInFactions::Standing;

namespace
{
	constexpr std::uint32_t INSTITUTE = 0x0005E558;
	constexpr std::uint32_t MINUTEMEN = 0x00068043;
	constexpr std::uint32_t PLUGINS = 0x02000802;  // a plugin's
	constexpr std::uint32_t RUNTIME = 0xFF001234;

	// A stand-in as the engine keeps it: its own NPC's factions, and the changes on it.
	struct StandIn
	{
		Factions                   base;
		Factions                   changes{ { SaveStrays::STAND_IN_FACTION, SaveStrays::STAND_IN_RANK } };
		std::vector<std::uint32_t> lacks;  // factions this game doesn't have
		std::uint32_t              crime = 0;

		[[nodiscard]] Factions In() const { return NpcRoll::Effective(base, changes); }

		void Set(std::uint32_t a_faction, std::int8_t a_rank)
		{
			if (const auto it = std::ranges::find(changes, a_faction, &FactionRank::faction); it != changes.end()) {
				it->rank = a_rank;
			} else {
				changes.push_back({ a_faction, a_rank });
			}
		}

		// One update of the game (RemotePlayers' KeepFactions). The calls it made.
		std::size_t Update(Standing& a_standing)
		{
			if (!a_standing.due) {
				return 0;
			}
			const auto plan = StandInFactions::Decide(a_standing, In(), crime, [&](std::uint32_t a_id) { return !std::ranges::contains(lacks, a_id); });
			for (const auto& entry : plan.add) {
				Set(entry.faction, entry.rank);
			}
			for (const auto faction : plan.remove) {
				Set(faction, -1);
			}
			StandInFactions::Done(a_standing, plan);
			return plan.add.size() + plan.remove.size();
		}

		// SaveGuard still knows it for a stand-in.
		[[nodiscard]] bool Marked() const
		{
			return std::ranges::any_of(changes, [](const FactionRank& a_entry) { return SaveStrays::StandInFaction(a_entry.faction, a_entry.rank); });
		}
	};
}

TEST("stand-in factions: what is told is the player's memberships of plugins' factions, sorted, each once")
{
	const auto list = StandInFactions::Listed({ { PLUGINS, 1 }, { INSTITUTE, 0 }, { RUNTIME, 0 }, { SaveStrays::STAND_IN_FACTION, 0 },
		{ NpcRoll::CURRENT_COMPANION_FACTION, 0 }, { MINUTEMEN, -1 }, { INSTITUTE, 3 }, { 0, 0 } });
	CHECK((list.factions == Factions{ { INSTITUTE, 0 }, { PLUGINS, 1 } }));
	CHECK(list.cut == 0);

	// The player's NPC has PlayerFaction, and what a quest took them out of has a rank below 0.
	const Factions base{ { SaveStrays::STAND_IN_FACTION, 0 }, { MINUTEMEN, 0 } };
	const Factions changes{ { INSTITUTE, 0 }, { MINUTEMEN, -1 } };
	CHECK((StandInFactions::Listed(NpcRoll::Effective(base, changes)).factions == Factions{ { INSTITUTE, 0 } }));

	Factions many;
	for (std::uint32_t i = 0; i < Protocol::MAX_PLAYER_FACTIONS + 3; ++i) {
		many.push_back({ 0x1000 + i, 0 });
	}
	const auto cut = StandInFactions::Listed(many);
	CHECK(cut.factions.size() == Protocol::MAX_PLAYER_FACTIONS);
	CHECK(cut.cut == 3);
}

TEST("stand-in factions: said at once, as they change, and now and then again")
{
	const auto                           t0 = StandInFactions::Clock::time_point{} + 1h;
	const Factions                       none;
	const Factions                       joined{ { INSTITUTE, 0 } };
	std::optional<StandInFactions::Said> said;
	CHECK(StandInFactions::SayDue(said, none, t0));  // in none: said too
	said = StandInFactions::Said{ none, t0 };
	CHECK(!StandInFactions::SayDue(said, none, t0 + 1s));
	CHECK(StandInFactions::SayDue(said, joined, t0 + 1s));
	said = StandInFactions::Said{ joined, t0 + 1s };
	CHECK(!StandInFactions::SayDue(said, joined, t0 + 2s));
	CHECK(StandInFactions::SayDue(said, { { INSTITUTE, 1 } }, t0 + 2s));  // another rank
	CHECK(StandInFactions::SayDue(said, none, t0 + 2s));                  // thrown out, or an older save loaded
	CHECK(!StandInFactions::Changed(said, joined));
	CHECK(StandInFactions::SayDue(said, joined, t0 + 1s + StandInFactions::SAY_AGAIN));
}

TEST("stand-in factions: the stand-in follows its friend in and out, and keeps the stand-ins' mark")
{
	StandIn  standIn;
	Standing standing;
	CHECK(standIn.Update(standing) == 0);
	CHECK(StandInFactions::Hear(standing, { { INSTITUTE, 0 }, { MINUTEMEN, 0 } }));
	CHECK(standIn.Update(standing) == 2);
	CHECK((standIn.In() == Factions{ { INSTITUTE, 0 }, { MINUTEMEN, 0 } }));
	CHECK(standIn.Marked());

	CHECK(!StandInFactions::Hear(standing, { { MINUTEMEN, 0 }, { INSTITUTE, 0 } }));  // the same again
	CHECK(standIn.Update(standing) == 0);

	CHECK(StandInFactions::Hear(standing, { { MINUTEMEN, 2 } }));  // out of the one, up in the other
	CHECK(standIn.Update(standing) == 2);
	CHECK((standIn.In() == Factions{ { MINUTEMEN, 2 } }));
	CHECK(StandInFactions::Hear(standing, {}));
	CHECK(standIn.Update(standing) == 1);
	CHECK(standIn.In().empty());
	CHECK(standing.given.empty());
	CHECK(standIn.Marked());
}

TEST("stand-in factions: a new stand-in is put in them all again")
{
	StandIn  first;
	Standing standing;
	StandInFactions::Placed(standing);
	CHECK(!standing.due);
	StandInFactions::Hear(standing, { { INSTITUTE, 0 } });
	CHECK(first.Update(standing) == 1);
	StandIn second;
	StandInFactions::Placed(standing);
	CHECK(second.Update(standing) == 1);
	CHECK((second.In() == Factions{ { INSTITUTE, 0 } }));
	// Told while none stood: the next one is in what was said last.
	StandInFactions::Hear(standing, { { MINUTEMEN, 0 } });
	StandIn third;
	StandInFactions::Placed(standing);
	CHECK(third.Update(standing) == 1);
	CHECK((third.In() == Factions{ { MINUTEMEN, 0 } }));
}

TEST("stand-in factions: only what we put it in is taken out")
{
	StandIn standIn;
	standIn.base = { { MINUTEMEN, 1 } };  // its own NPC's
	Standing standing;
	StandInFactions::Hear(standing, { { INSTITUTE, 0 }, { MINUTEMEN, 0 } });
	CHECK(standIn.Update(standing) == 1);
	CHECK((standIn.In() == Factions{ { INSTITUTE, 0 }, { MINUTEMEN, 1 } }));
	StandInFactions::Hear(standing, {});
	CHECK(standIn.Update(standing) == 1);
	CHECK((standIn.In() == Factions{ { MINUTEMEN, 1 } }));
}

TEST("stand-in factions: one this game lacks is skipped, and so is its own NPC's crime faction")
{
	StandIn standIn;
	standIn.lacks = { PLUGINS };
	standIn.crime = MINUTEMEN;
	Standing standing;
	StandInFactions::Hear(standing, { { INSTITUTE, 0 }, { MINUTEMEN, 0 }, { PLUGINS, 0 } });
	const auto plan = StandInFactions::Decide(standing, standIn.In(), standIn.crime, [](std::uint32_t a_id) { return a_id != PLUGINS; });
	CHECK(plan.unknown == 1);
	CHECK(standIn.Update(standing) == 1);
	CHECK((standIn.In() == Factions{ { INSTITUTE, 0 } }));
}

TEST("stand-in factions: a friend's word never touches the stand-ins' mark or makes it our companion")
{
	StandIn  standIn;
	Standing standing;
	CHECK(!StandInFactions::Hear(standing, { { SaveStrays::STAND_IN_FACTION, 5 }, { NpcRoll::CURRENT_COMPANION_FACTION, 0 }, { RUNTIME, 0 } }));
	CHECK(standIn.Update(standing) == 0);
	CHECK(standIn.Marked());
	CHECK(standIn.In().empty());
}

TEST("stand-in factions: the message reads back, and a bad one is none")
{
	const PlayerFactions good{ 3, { { INSTITUTE, 0 }, { PLUGINS, 4 } } };
	CHECK(Protocol::DecodePlayerFactions(Protocol::Encode(good)) == good);
	const PlayerFactions none{ 3, {} };
	CHECK(Protocol::DecodePlayerFactions(Protocol::Encode(none)) == none);
	for (const auto& bad : { Factions{ { RUNTIME, 0 } }, Factions{ { 0, 0 } }, Factions{ { INSTITUTE, -1 } }, Factions{ { INSTITUTE, 0 }, { INSTITUTE, 1 } } }) {
		CHECK(!Protocol::DecodePlayerFactions(Protocol::Encode(PlayerFactions{ 3, bad })));
	}
	auto packet = Protocol::Encode(good);
	packet.push_back(0);
	CHECK(!Protocol::DecodePlayerFactions(packet));
	packet.resize(packet.size() - 2);
	CHECK(!Protocol::DecodePlayerFactions(packet));

	Protocol::Writer w{ MT::kPlayerFactions };
	w.U32(3);
	w.U8(static_cast<std::uint8_t>(Protocol::MAX_PLAYER_FACTIONS + 1));
	for (std::uint32_t i = 0; i <= Protocol::MAX_PLAYER_FACTIONS; ++i) {
		w.U32(0x1000 + i);
		w.U8(0);
	}
	CHECK(!Protocol::DecodePlayerFactions(w.Data()));
}

TEST("stand-in factions: a plugin's faction goes in the session's numbering, and one it lacks is left out")
{
	// Ours: Fallout4.esm, Mine.esp, Shared.esp. The session's: Fallout4.esm, Shared.esp.
	const FormIds::Mapper mapper(Protocol::ComparedLoadOrder({ "Fallout4.esm", "Mine.esp", "Shared.esp" }, {}),
		Protocol::ComparedLoadOrder({ "Fallout4.esm", "Shared.esp" }, {}));
	const auto out = FormTranslate::Translate(Protocol::Encode(PlayerFactions{ 0, { { INSTITUTE, 0 }, { 0x01000801, 0 }, { PLUGINS, 1 } } }), mapper, FormTranslate::Way::kToSession);
	REQUIRE(out.kind == FormTranslate::Result::Kind::kChanged);
	const auto msg = Protocol::DecodePlayerFactions(out.packet);
	REQUIRE(msg);
	CHECK((msg->factions == Factions{ { INSTITUTE, 0 }, { 0x01000802, 1 } }));
}

TEST("stand-in factions: the server passes them on as the sender's, once, and gives a newcomer the latest")
{
	Fixture    f;
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(alice);
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	Clear(f, { 1, 2 });
	const auto told = [&](PeerId a_peer) {
		return Decoded(Received(f, a_peer), MT::kPlayerFactions, [](auto a_data) { return Protocol::DecodePlayerFactions(a_data); });
	};

	f.fake->Deliver(1, Protocol::Encode(PlayerFactions{ 999, { { INSTITUTE, 0 } } }));
	Sync(f, 1);  // handled before what Bob was sent is read
	const PlayerFactions first{ alice->playerId, { { INSTITUTE, 0 } } };
	CHECK((told(2) == std::vector{ first }));
	CHECK(told(1).empty());

	f.fake->Deliver(1, Protocol::Encode(PlayerFactions{ 0, { { INSTITUTE, 0 } } }));  // the same again
	f.fake->Deliver(1, Protocol::Encode(PlayerFactions{ 0, { { RUNTIME, 0 } } }));    // a bad one
	Sync(f, 1);
	CHECK(told(2).empty());

	f.fake->Deliver(1, Protocol::Encode(PlayerFactions{ 0, { { MINUTEMEN, 0 } } }));
	Sync(f, 1);
	const PlayerFactions latest{ alice->playerId, { { MINUTEMEN, 0 } } };
	CHECK((told(2) == std::vector{ latest }));
	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	CHECK((told(3) == std::vector{ latest }));  // Bob never said any
}
