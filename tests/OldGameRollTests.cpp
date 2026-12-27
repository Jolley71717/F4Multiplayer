// The same enemy at a leveled spot on old Fallout 4 (oldgame/RollRules.h): two pretend games with players of other levels, over the
// real server.

#include "ServerFixture.h"
#include "Test.h"

#include "oldgame/RollRules.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace
{
	using TestServer::Fixture;
	using MT = Protocol::MessageType;
	using SharedRoll::Form;

	constexpr std::uint32_t RAIDER = 0x0001A000;  // what the spots are placed as
	constexpr std::uint32_t LIST = 0x0001B000;
	constexpr std::uint32_t LEGEND = 0x0001C099;
	constexpr std::uint32_t FIRST = 0x0001C000;  // the list's NPCs
	constexpr std::uint32_t SPOT = 0x00020000;   // the first of the placed references
	constexpr std::uint32_t SPOTS = 40;

	std::optional<Form> Look(std::uint32_t a_id)
	{
		Form form{ .kind = Form::Kind::kNpc };
		if (a_id == RAIDER) {
			form.useFlags = 0x103;
			form.baseTemplate = LIST;
			form.legendTemplate = LEGEND;
			form.legendChance = 10.0f;
		} else if (a_id == LIST) {
			form.kind = Form::Kind::kList;
			for (std::uint32_t i = 0; i < 30; ++i) {
				form.entries.push_back({ FIRST + i, static_cast<std::uint16_t>(1 + i / 5 * 5) });
			}
		}
		return form;
	}

	struct Game
	{
		RollRules::Book book;
		PeerId          peer{};
		std::uint16_t   level = 1;
		float           difficulty = 1.0f;

		// What this game builds at a_ref, or none for its own dice.
		std::optional<RollRules::Roll> Build(std::uint32_t a_ref) const
		{
			if (const auto known = book.Known(a_ref, RAIDER)) {
				return known;
			}
			const auto terms = book.TermsFor(a_ref);
			if (!terms) {
				return std::nullopt;
			}
			RollRules::Place place;
			place.ref = a_ref;
			place.base = RAIDER;
			place.zone = SharedRoll::Zone{ .min = 5, .max = 40, .scale = 0.6f };
			place.legendaryMult = difficulty;
			const auto args = RollRules::ArgsFor(place, *terms);
			const auto result = SharedRoll::Pick(RAIDER, args.levels, args.seed, args.legendaryMult, Look);
			REQUIRE(result.picked);
			return RollRules::FromPick(place, *terms, *result.picked);
		}
	};

	Protocol::NpcIdentity Rolled(std::uint32_t a_ref, std::uint32_t a_npc, std::uint16_t a_level = 7)
	{
		Protocol::NpcIdentity one;
		one.refId = a_ref;
		one.originalBase = RAIDER;
		one.level = a_level;
		one.mask = 0x103;
		one.templates[0] = one.templates[1] = one.templates[8] = a_npc;
		return one;
	}

	struct Two
	{
		Fixture server;
		Game    host;
		Game    other;

		Two()
		{
			server.fake->SetLocal(1);
			host.level = 30;
			other.level = 10;
			other.difficulty = 4.0f;
			Enter(host, 1, "Host");
			Enter(other, 2, "Friend");
		}

		void Enter(Game& a_game, PeerId a_peer, const std::string& a_name)
		{
			a_game.peer = a_peer;
			const auto welcome = server.Join(a_peer, Fixture::MakeHello(a_name));
			REQUIRE(welcome);
			a_game.book.Welcomed(welcome->sessionId);
		}

		void Send(const Game& a_game, std::optional<std::vector<std::uint8_t>> a_packet)
		{
			REQUIRE(a_packet);
			server.fake->Deliver(a_game.peer, std::move(*a_packet));
			REQUIRE(server.fake->Settle());
		}

		void Hear()
		{
			for (auto* game : { &host, &other }) {
				for (const auto& packet : TestServer::Received(server, game->peer)) {
					if (const auto type = Protocol::PeekType(packet); type && OldGameRules::Hears(*type)) {
						game->book.Hear(packet);
					}
				}
			}
		}

		void TellStatus(Game& a_game)
		{
			Send(a_game, a_game.book.Status(a_game.level, 2, a_game.difficulty, 80.0f));
		}

		void Claim(const Game& a_game, std::uint32_t a_ref)
		{
			Send(a_game, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, Protocol::ClaimReason::kUnowned, false } }));
		}

		void Die(const Game& a_game, std::uint32_t a_ref)
		{
			Protocol::ActorDeath death;
			death.refId = a_ref;
			death.killed = true;
			Send(a_game, Protocol::Encode(death, MT::kReportDeath));
		}
	};

	bool Same(const std::optional<RollRules::Roll>& a_one, const std::optional<RollRules::Roll>& a_other)
	{
		return a_one && a_other && a_one->templates == a_other->templates && a_one->mask == a_other->mask && a_one->legendary == a_other->legendary &&
		       RollRules::LevelFor(*a_one, 1000, 1, 0) == RollRules::LevelFor(*a_other, 1000, 1, 0);
	}
}

TEST("old game rolls: two games with players of other levels and difficulties build the same enemies, and not all alike")
{
	Two two;
	CHECK(!two.host.Build(SPOT));  // nobody's level is known yet, so it is each game's own
	two.TellStatus(two.host);
	two.TellStatus(two.other);
	two.Hear();
	CHECK(two.host.book.World().level == two.other.book.World().level);
	CHECK(two.host.book.World().level != 0);
	std::set<std::uint32_t> kinds;
	for (std::uint32_t i = 0; i < SPOTS; ++i) {
		const auto one = two.host.Build(SPOT + i);
		CHECK(Same(one, two.other.Build(SPOT + i)));
		REQUIRE(one);
		kinds.insert(RollRules::PrintOf(one->templates));
	}
	CHECK(kinds.size() > 1u);
}

TEST("old game rolls: a player's level and difficulty are told once, and again when one changes")
{
	RollRules::Book book;
	CHECK(!book.Status(5, 2, 1.0f, 100.0f));  // in no session
	book.Welcomed(7);
	const auto first = book.Status(5, 2, 1.0f, 0.0f);
	REQUIRE(first);
	const auto told = Protocol::DecodePlayerStatus(*first);
	REQUIRE(told);
	CHECK(told->level == 5);
	CHECK(told->difficulty == 2);
	CHECK(told->legendaryMult == 1000);
	CHECK(told->health == 1);  // 0 would say our player is dead
	CHECK(!book.Status(5, 2, 1.0f, 50.0f));
	CHECK(book.Status(6, 2, 1.0f, 50.0f));
	CHECK(book.Status(6, 4, 2.0f, 50.0f));
	CHECK(!book.Status(0, 4, 2.0f, 50.0f));
	book.Welcomed(8);
	CHECK(book.Status(6, 4, 2.0f, 50.0f));  // another session
}

TEST("old game rolls: what the game that runs an enemy has is built in the other, though it would pick another")
{
	Two two;
	two.TellStatus(two.host);
	two.TellStatus(two.other);
	two.Hear();
	constexpr std::uint32_t MET = FIRST + 77;  // in no list, so no pick gives it
	two.Claim(two.host, SPOT);
	CHECK(two.host.book.Wants(SPOT));
	two.Send(two.host, two.host.book.Report(Rolled(SPOT, MET, 23)));
	CHECK(!two.host.book.Wants(SPOT));
	CHECK(!two.host.book.Report(Rolled(SPOT, MET, 23)));  // once
	two.Hear();
	const auto there = two.other.Build(SPOT);
	CHECK(Same(there, two.host.Build(SPOT)));
	REQUIRE(there);
	CHECK(there->told);
	CHECK(there->templates[0] == MET);
	CHECK(RollRules::LevelFor(*there, 1500, 1, 10) == 23);
	CHECK(!two.other.book.Wants(SPOT));
	CHECK(!two.other.book.Known(SPOT, RAIDER + 1));  // placed as something else here

	// One who joins later is told too.
	Game late;
	late.level = 50;
	two.Enter(late, 3, "Late");
	for (const auto& packet : TestServer::Received(two.server, 3)) {
		late.book.Hear(packet);
	}
	CHECK(Same(there, late.Build(SPOT)));
	CHECK(Same(two.host.Build(SPOT + 1), late.Build(SPOT + 1)));
}

TEST("old game rolls: the roll of one that died is over, and its next life is another one, the same in both games")
{
	Two two;
	two.TellStatus(two.host);
	two.TellStatus(two.other);
	two.Hear();
	int changed = 0;
	for (std::uint32_t i = 0; i < 10; ++i) {
		const auto before = two.host.Build(SPOT + i);
		REQUIRE(before);
		two.Claim(two.host, SPOT + i);
		two.Send(two.host, two.host.book.Report(Rolled(SPOT + i, before->templates[0])));
		two.Die(two.host, SPOT + i);
		two.Hear();
		CHECK(!two.host.book.Known(SPOT + i, RAIDER));
		CHECK(!two.other.book.Known(SPOT + i, RAIDER));
		const auto after = two.host.Build(SPOT + i);
		CHECK(Same(after, two.other.Build(SPOT + i)));
		changed += after && after->templates != before->templates ? 1 : 0;
	}
	CHECK(changed > 0);
}

TEST("old game rolls: enemies made as the game runs, those a quest rolls and a game outside a session are left alone")
{
	CHECK(RollRules::Shared(SPOT));
	CHECK(!RollRules::Shared(0xFF000801));
	CHECK(!RollRules::Shared(0x00102249));  // Curie
	Two two;
	two.TellStatus(two.host);
	two.Hear();
	CHECK(two.host.book.TermsFor(SPOT));
	CHECK(!two.host.book.TermsFor(0xFF000801));
	CHECK(!two.host.book.Wants(0xFF000801));
	auto bare = Rolled(SPOT, FIRST);
	bare.mask = 0;
	CHECK(!two.host.book.Report(bare));
	CHECK(two.host.book.Wants(SPOT));
	two.host.book.Left();
	CHECK(!two.host.book.TermsFor(SPOT));
	CHECK(!two.host.book.Wants(SPOT));
}

TEST("old game rolls: the level is the told one, or made from the session's")
{
	RollRules::Roll roll;
	CHECK(RollRules::LevelFor(roll, 1000, 0, 0) == 0);
	roll.sessionLevel = 20;
	CHECK(RollRules::LevelFor(roll, 1500, 0, 0) == 30);
	CHECK(RollRules::LevelFor(roll, 1500, 0, 25) == 25);
	roll.level = 12;
	CHECK(RollRules::LevelFor(roll, 1500, 20, 25) == 12);
}

TEST("old game rolls: a decision goes to the run of the resolver it was made in, and to no other")
{
	RollRules::Frames<int, 3> frames;
	CHECK(!frames.Take(1000));
	CHECK(frames.Keep(1000, 1));
	CHECK(!frames.Take(900));  // a run inside it that nothing was decided for
	CHECK(frames.Keep(900, 2));
	CHECK(frames.Keep(800, 3));
	CHECK(!frames.Keep(700, 4));  // too many inside one another
	CHECK(frames.Take(800) == 3);
	CHECK(!frames.Take(800));  // once
	CHECK(frames.Take(900) == 2);
	CHECK(frames.Take(1000) == 1);

	// A run that ended without its second call leaves nothing for the next one at the same place, or further out.
	CHECK(frames.Keep(1000, 5));
	frames.Enter(1000);
	CHECK(!frames.Take(1000));
	CHECK(frames.Keep(900, 6));
	CHECK(!frames.Take(1000));
	CHECK(!frames.Take(900));
}

TEST("old game rolls: a call is patched only while it leads where it was read to")
{
	// The resolver's two calls (+148D0E to +4801C0 and +14916B to +149340).
	const auto call = [](std::uintptr_t a_at, std::uintptr_t a_to) {
		const auto    raw = static_cast<std::uint32_t>(a_to - a_at - 5);
		RollRules::Site site{ "test", a_at, { 0xE8 }, a_to };
		for (std::size_t i = 0; i < 4; ++i) {
			site.bytes[1 + i] = static_cast<std::uint8_t>(raw >> (8 * i));
		}
		return site;
	};
	for (auto site : { call(0x140148D0E, 0x1404801C0), call(0x14014916B, 0x140149340), call(0x140149340, 0x140148D0E) }) {
		CHECK(RollRules::AsRead(site));
		auto other = site;
		other.target += 0x10;
		CHECK(!RollRules::AsRead(other));
		other = site;
		other.bytes[0] = 0xE9;  // another plugin's jump
		CHECK(!RollRules::AsRead(other));
		other = site;
		other.target = 0;  // not in the Address Library
		CHECK(!RollRules::AsRead(other));
	}
	std::array<std::uint8_t, 8> scale{ 0xF3, 0x0F, 0x59, 0x0D, 0xF6, 0xFF, 0xFF, 0xFF };
	CHECK(RollRules::ScaleAt(scale, 1000) == std::uintptr_t{ 998 });
	scale[2] = 0x58;
	CHECK(!RollRules::ScaleAt(scale, 1000));
}
