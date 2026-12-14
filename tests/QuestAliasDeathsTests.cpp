// A quest fight that was won stays won in a game that comes to it later (src/game/QuestAliasDeaths.h, GitHub #771): the
// server's list of the quest aliases whose creature died as a spawn, its place on the wire and in the session file, and a
// game's judgement of its own new creature of such an alias.

#include "ServerFixture.h"

#include "SessionFile.h"
#include "game/CopyKill.h"
#include "game/QuestAliasDeaths.h"

#include <cstring>

using namespace TestServer;

namespace
{
	using QuestAliasDeaths::Book;
	using QuestAliasDeaths::Held;
	using QuestAliasDeaths::Key;
	using QuestAliasDeaths::List;
	using QuestAliasDeaths::Verdict;

	constexpr std::uint32_t WORLD = 0x0000003C;    // the Commonwealth
	constexpr std::uint32_t DN119 = 0x000BACBC;    // DN119Fight, Rotten Landfill's molerats (Molerat01 to 04, its aliases 3, 22, 23 and 24)
	constexpr std::uint32_t DN083 = 0x001243D6;    // DN083_Barney, Gun Run
	constexpr std::uint32_t MOLERAT = 0x0001E0F4;  // a base, any
	constexpr std::uint32_t SPAWN = 0xFF001234;
	constexpr std::uint32_t SPAWN2 = 0xFF005678;
	constexpr std::uint32_t SPAWN3 = 0xFF009ABC;

	constexpr Key MOLERAT01{ DN119, 3 };    // Molerat01 is its alias 3, Molerat02 its 22
	constexpr Key MOLERAT02{ DN119, 22 };
	constexpr Key MIRELURK26{ DN083, 26 };

	Protocol::Spawn Molerat(std::uint32_t a_id, std::uint16_t a_alias, std::uint32_t a_quest = DN119)
	{
		return { 0, a_id, MOLERAT, 0, WORLD, 1000.0f, 2000.0f, 100.0f, 0.5f, a_quest, a_alias, a_quest != 0 ? Protocol::SpawnKind::kQuestActor : Protocol::SpawnKind::kPlain };
	}

	auto Report(const Protocol::Spawn& a_spawn)
	{
		return Protocol::Encode(a_spawn, MT::kReportSpawn);
	}

	auto Died(std::uint32_t a_ref)
	{
		return Protocol::Encode(Protocol::ActorDeath{ .refId = a_ref, .playerId = 999, .killed = true, .x = 1000.0f, .y = 2000.0f, .z = 100.0f }, MT::kReportDeath);
	}

	// The lists a_packets told, in order.
	std::vector<std::vector<Key>> Lists(const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		std::vector<std::vector<Key>> out;
		for (auto& list : Decoded(a_packets, MT::kQuestAliasDeaths, [](auto a_data) { return Protocol::DecodeQuestAliasDeaths(a_data); })) {
			out.push_back(std::move(list.aliases));
		}
		return out;
	}

	std::vector<Held> Single(Key a_key) { return { Held{ a_key, true } }; }
}

// ---- the server's list ----------------------------------------------------------------------------------------------

TEST("quest alias deaths: the list puts a death last, takes a grant off, and keeps the newest past its size")
{
	List list;
	CHECK(list.Died(MOLERAT01));
	CHECK(!list.Died(MOLERAT01));  // already the newest: no change to tell
	CHECK(list.Died(MOLERAT02));
	CHECK(list.Died(MOLERAT01));   // again, now the newest
	CHECK((list.Keys() == std::vector<Key>{ MOLERAT02, MOLERAT01 }));
	CHECK(list.Holds(MOLERAT02));

	CHECK(list.Granted(MOLERAT02));
	CHECK(!list.Granted(MOLERAT02));
	CHECK(!list.Granted(MIRELURK26));
	CHECK((list.Keys() == std::vector<Key>{ MOLERAT01 }));

	List full;
	for (std::uint32_t i = 0; i < Protocol::MAX_QUEST_ALIAS_DEATHS + 3; ++i) {
		full.Died({ 0x00100000 + i, 1 });
	}
	REQUIRE(full.Keys().size() == Protocol::MAX_QUEST_ALIAS_DEATHS);
	CHECK(full.Keys().front() == (Key{ 0x00100003, 1 }));
	CHECK(!full.Holds({ 0x00100000, 1 }));

	List restored;
	restored.Died(MIRELURK26);
	const std::vector<Key> saved{ MOLERAT01, MOLERAT02, MOLERAT01 };
	restored.Restore(saved);
	CHECK((restored.Keys() == std::vector<Key>{ MOLERAT02, MOLERAT01 }));
	restored.Clear();
	CHECK(restored.Keys().empty());
}

// ---- a game's judgement ---------------------------------------------------------------------------------------------

TEST("quest alias deaths: a game's new creature of a dead alias is held once the list has come, waits before, and is shared otherwise")
{
	Book book;
	// Before the list came (a welcome, a load): a single alias's creature waits; one of no alias, or a collection's, does not.
	CHECK(book.Judge(Single(MOLERAT01)) == Verdict::kWait);
	CHECK(book.Judge({}) == Verdict::kShare);
	const std::vector<Held> collection{ { MOLERAT01, false } };
	CHECK(book.Judge(collection) == Verdict::kShare);

	const std::vector<Key> list{ MOLERAT01 };
	book.Heard(list);
	CHECK(book.Current());
	CHECK(book.Size() == 1);
	CHECK(book.Judge(Single(MOLERAT01)) == Verdict::kHold);
	CHECK(book.Judge(Single(MOLERAT02)) == Verdict::kShare);
	CHECK(book.Judge(collection) == Verdict::kShare);  // a collection names no one creature by its alias
	CHECK(book.DeadOf(Single(MOLERAT01)) == MOLERAT01);
	CHECK(!book.DeadOf(Single(MOLERAT02)));
	// Any of its single aliases on the list holds it (an external alias's and its own quest's).
	const std::vector<Held> two{ { MOLERAT02, true }, { MOLERAT01, true } };
	CHECK(book.Judge(two) == Verdict::kHold);

	// A new list replaces the old.
	const std::vector<Key> other{ MOLERAT02 };
	book.Heard(other);
	CHECK(book.Judge(Single(MOLERAT01)) == Verdict::kShare);
	CHECK(book.Judge(Single(MOLERAT02)) == Verdict::kHold);

	// A welcome into a session waits for its list again.
	book.Welcomed();
	CHECK(book.Judge(Single(MOLERAT02)) == Verdict::kWait);
}

TEST("quest alias deaths: a live fight's respawn in a game where the alias's creature died is shared, until the game loads")
{
	Book book;
	const std::vector<Key> list{ MOLERAT01 };
	book.Heard(list);
	// DN119's script puts a new molerat into the alias as the last dies: in the game where it died, that is the fight going on.
	book.DiedHere(Single(MOLERAT01));
	CHECK(book.DiedHereCount() == 1);
	CHECK(book.Judge(Single(MOLERAT01)) == Verdict::kShare);
	// A collection's member's death is not noted.
	book.DiedHere(std::vector<Held>{ { MOLERAT02, false } });
	CHECK(book.DiedHereCount() == 1);

	// The session's end keeps our world's own deaths (it goes on) but not the list.
	book.Reset();
	CHECK(!book.Current());
	CHECK(book.Size() == 0);
	CHECK(book.DiedHereCount() == 1);
	book.Heard(list);
	CHECK(book.Judge(Single(MOLERAT01)) == Verdict::kShare);

	// A load brings back a world before them: a new creature of the alias is the catch-up's.
	book.Loaded();
	CHECK(book.DiedHereCount() == 0);
	CHECK(book.Judge(Single(MOLERAT01)) == Verdict::kWait);
	book.Heard(list);
	CHECK(book.Judge(Single(MOLERAT01)) == Verdict::kHold);
}

TEST("quest alias deaths: a held creature is killed as a dead spawn's own, its protection lifted, an essential one kept")
{
	using CopyKill::Protection;
	using CopyKill::Whose;
	CHECK(CopyKill::ForOwnDeath(false, false, Whose::kAliasDead) == Protection::kNone);
	CHECK(CopyKill::ForOwnDeath(true, false, Whose::kAliasDead) == Protection::kLift);
	CHECK(CopyKill::ForOwnDeath(false, true, Whose::kAliasDead) == Protection::kKept);
	CHECK(CopyKill::ForOwnDeath(true, true, Whose::kAliasDead) == Protection::kKept);
}

// ---- the wire -------------------------------------------------------------------------------------------------------

TEST("quest alias deaths: the list reads back, and one too long, naming no plugin's quest, or with bytes left is refused")
{
	const Protocol::QuestAliasDeaths list{ { MOLERAT01, MIRELURK26 } };
	const auto                       packet = Protocol::Encode(list);
	const auto                       read = Protocol::DecodeQuestAliasDeaths(packet);
	REQUIRE(read);
	CHECK(*read == list);

	const auto none = Protocol::DecodeQuestAliasDeaths(Protocol::Encode(Protocol::QuestAliasDeaths{}));
	REQUIRE(none);
	CHECK(none->aliases.empty());

	auto longer = packet;
	longer.push_back(0);
	CHECK(!Protocol::DecodeQuestAliasDeaths(longer));

	CHECK(!Protocol::DecodeQuestAliasDeaths(Protocol::Encode(Protocol::QuestAliasDeaths{ { { 0xFF000001, 1 } } })));
	CHECK(!Protocol::DecodeQuestAliasDeaths(Protocol::Encode(Protocol::QuestAliasDeaths{ { { 0, 1 } } })));

	// More than the server keeps: the encoder leaves the rest off, and a count past it is refused.
	Protocol::QuestAliasDeaths many;
	for (std::uint32_t i = 0; i < Protocol::MAX_QUEST_ALIAS_DEATHS + 1; ++i) {
		many.aliases.push_back({ 0x00100000 + i, 1 });
	}
	auto       big = Protocol::Encode(many);
	const auto capped = Protocol::DecodeQuestAliasDeaths(big);
	REQUIRE(capped);
	CHECK(capped->aliases.size() == Protocol::MAX_QUEST_ALIAS_DEATHS);
	const std::uint16_t over = Protocol::MAX_QUEST_ALIAS_DEATHS + 1;
	std::memcpy(big.data() + 1, &over, sizeof(over));
	CHECK(!Protocol::DecodeQuestAliasDeaths(big));
}

// ---- the server -----------------------------------------------------------------------------------------------------

TEST("quest alias deaths: a quest creature's death puts its alias on the list everyone hears, a new one of it granted takes it off")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Report(Molerat(SPAWN, 3)));
	f.fake->Deliver(1, Report(Molerat(SPAWN2, 0, 0)));  // a plain spawn: no alias
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Died(SPAWN));
	const auto toBob = Lists(Received(f, 2));
	REQUIRE(toBob.size() == 1);
	CHECK((toBob[0] == std::vector<Key>{ MOLERAT01 }));
	const auto toAlice = Lists(Received(f, 1));  // the killer's game too
	REQUIRE(toAlice.size() == 1);
	CHECK((toAlice[0] == std::vector<Key>{ MOLERAT01 }));

	// A plain spawn's death puts nothing on it.
	f.fake->Deliver(1, Died(SPAWN2));
	CHECK(Lists(Received(f, 2)).empty());

	// The fight's respawn into the alias, shared and granted: a live one of it again, off the list.
	f.fake->Deliver(1, Report(Molerat(SPAWN3, 3)));
	const auto after = Lists(Received(f, 2));
	REQUIRE(after.size() == 1);
	CHECK(after[0].empty());
}

TEST("quest alias deaths: a joiner hears the list before the world state that ends its catch-up, an empty one too")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	const auto first = Received(f, 2);
	REQUIRE(Lists(first).size() == 1);
	CHECK(Lists(first)[0].empty());

	f.fake->Deliver(1, Report(Molerat(SPAWN, 3)));
	f.fake->Deliver(1, Report(Molerat(SPAWN2, 22)));
	f.fake->Deliver(1, Died(SPAWN));
	f.fake->Deliver(1, Died(SPAWN2));
	Sync(f, 1);
	JoinAs(f, 3, "Carol");
	const auto got = Received(f, 3);
	const auto lists = Lists(got);
	REQUIRE(lists.size() == 1);
	CHECK((lists[0] == std::vector<Key>{ MOLERAT01, MOLERAT02 }));
	const auto listAt = std::ranges::find_if(got, [](const auto& a_packet) { return !a_packet.empty() && a_packet[0] == Type(MT::kQuestAliasDeaths); });
	const auto stateAt = std::ranges::find_if(got, [](const auto& a_packet) { return !a_packet.empty() && a_packet[0] == Type(MT::kWorldState); });
	REQUIRE(stateAt != got.end());
	CHECK(listAt < stateAt);
}

TEST("quest alias deaths: the list is kept in the session file, so a joiner after a restart still hears it")
{
	const TempSessionFile file;
	Server::Options       options;
	options.sessionFile = file.path.string();
	{
		Fixture f{ options };
		JoinAs(f, 1, "Alice", 0xA11CE);
		f.fake->Deliver(1, Report(Molerat(SPAWN, 3)));
		f.fake->Deliver(1, Died(SPAWN));
		Clear(f, { 1 });
	}  // stopping saves
	{
		Fixture f{ options };
		JoinAs(f, 2, "Bob");
		const auto lists = Lists(Received(f, 2));
		REQUIRE(lists.size() == 1);
		CHECK((lists[0] == std::vector<Key>{ MOLERAT01 }));
	}
}

TEST("quest alias deaths: the session file reaches layout 49 only with a dead alias, and an older one with one is damaged")
{
	SessionFile::Snapshot snapshot;
	snapshot.contentHash = 1;
	snapshot.deadActors = { 0x0001A2B3 };
	const auto    plain = SessionFile::Encode(snapshot);
	std::uint16_t version = 0;
	std::memcpy(&version, plain.data() + 4, sizeof(version));
	CHECK(version < SessionFile::QUEST_ALIAS_DEATHS);

	snapshot.questAliasDeaths = { MOLERAT02, MIRELURK26 };
	auto with = SessionFile::Encode(snapshot);
	std::memcpy(&version, with.data() + 4, sizeof(version));
	CHECK(version == SessionFile::QUEST_ALIAS_DEATHS);
	const auto read = SessionFile::Decode(with);
	REQUIRE(read);
	CHECK((read->questAliasDeaths == std::vector<Key>{ MOLERAT02, MIRELURK26 }));
	CHECK(read->deadActors.size() == 1);

	// 48 is next-1.0's layout (its built gifts): a file of it never holds the list, and one with the packet is damaged.
	CHECK(SessionFile::QUEST_ALIAS_DEATHS == 49);
	CHECK(!SessionFile::HasQuestAliasDeaths(48));
	const std::uint16_t old = SessionFile::QUEST_ALIAS_DEATHS - 1;
	std::memcpy(with.data() + 4, &old, sizeof(old));
	CHECK(!SessionFile::Decode(with));
}
