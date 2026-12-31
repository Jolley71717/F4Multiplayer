// A quest fight that was won stays won in a game that comes to it later (src/game/QuestAliasDeaths.h, GitHub #771): the
// server's list of the quest aliases whose creature died as a spawn, its place on the wire and in the session file, and a
// game's judgement of its own new creature of such an alias.

#include "ServerFixture.h"

#include "SessionFile.h"
#include "game/CopyKill.h"
#include "game/NpcHold.h"
#include "game/QuestActors.h"
#include "game/QuestAliasDeaths.h"

#include <chrono>
#include <cstring>
#include <limits>
#include <set>
#include <string>

using namespace TestServer;

namespace
{
	using QuestAliasDeaths::Book;
	using QuestAliasDeaths::Held;
	using QuestAliasDeaths::Kept;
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

	// Fallout4.esm's flags, as the ESM dump reads them: DN119Fight is Run Once; DN083_Barney (Gun Run) Start Game Enabled,
	// Starts Enabled and Run Once. A repeatable quest has neither; one that starts with the game alone can stop and start again.
	constexpr std::uint16_t DN119_FLAGS = QuestAliasDeaths::QUEST_RUN_ONCE;
	constexpr std::uint16_t DN083_FLAGS = QuestActors::QUEST_STARTS_ENABLED | QuestAliasDeaths::QUEST_RUN_ONCE;
	constexpr std::uint16_t REPEATABLE_FLAGS = QuestActors::QUEST_RUNNING;
	constexpr std::uint16_t STARTS_ENABLED_FLAGS = QuestActors::QUEST_RUNNING | QuestActors::QUEST_STARTS_ENABLED;

	// The judged aliases of a creature from a_key's single alias, in a quest with those flags (as Spawns' AliasHeldOf has them).
	std::vector<Held> Of(Key a_key, std::uint16_t a_flags) { return { Held{ a_key, QuestAliasDeaths::Judged(true, a_flags) } }; }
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
	// A quest's are let go, and nobody else's.
	restored.Died(MIRELURK26, true);
	CHECK(restored.Forget([](std::uint32_t a_quest) { return a_quest == MOLERAT01.quest; }) == 2);
	CHECK(restored.Forget([](std::uint32_t a_quest) { return a_quest == MOLERAT01.quest; }) == 0);
	CHECK((restored.Keys() == std::vector<Key>{ MIRELURK26 }));
	CHECK((restored.HostsOwn() == std::vector<Key>{ MIRELURK26 }));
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

TEST("quest alias deaths: a game back in the middle of a fight kills its creature of a dead alias once, and the respawn after it is shared")
{
	// The quest's script as it is (DN119FightController, DN119AliasRespawnScript): each death makes a new creature in the alias
	// until the stage that ends the respawns is done here. a_stageFrom: the round from which that stage waits here, a_stageDone:
	// the round it is set in (NEVER: after the last). Each round is one creature judged at a few scans, the stage coming and going between.
	struct Seen
	{
		int  killed = 0;
		bool shared = false;
		bool alive = false;  // one still stands here, not shared
	};
	constexpr int SCANS = 100, NEVER = SCANS;
	const auto play = [](int a_stageFrom, int a_stageDone) {
		Book book;
		book.Heard(std::vector<Key>{ MOLERAT01 });
		Seen seen;
		bool creature = true;
		for (int scan = 0; scan < SCANS; ++scan) {
			const bool done = scan >= a_stageDone;
			const bool waits = !done && scan >= a_stageFrom;
			if (!creature) {
				continue;
			}
			switch (book.Judge(Single(MOLERAT01), waits)) {
			case Verdict::kHold:
				++seen.killed;
				book.KilledFor(Single(MOLERAT01), waits);
				creature = !done;  // the script asks for the stage as its creature dies
				break;
			case Verdict::kShare:
				seen.shared = true;
				seen.alive = false;
				return seen;
			case Verdict::kWait:
				break;
			}
			seen.alive = creature;
		}
		return seen;
	};
	// The rig's case: no stage ends the respawns, as the fight goes on. It was killed 17 times in a minute.
	const auto midway = play(NEVER, NEVER);
	CHECK(midway.killed == 1 && midway.shared);
	// Won, and its stages set before the creature is met: killed once, no other comes.
	const auto won = play(0, 0);
	CHECK(won.killed == 1 && !won.shared && !won.alive);
	// Won, and the stages still wait as it is met: the one made in between is killed when they are set, whenever that is.
	for (const int done : { 1, 2, 5, 50 }) {
		const auto late = play(0, done);
		CHECK(late.killed == 2 && !late.shared && !late.alive);
	}
	// A stage that never comes to be set here keeps the second one unshared, and nothing is killed on and on.
	const auto stuck = play(0, NEVER);
	CHECK(stuck.killed == 1 && !stuck.shared && stuck.alive);

	// Another alias's is judged for itself, and a load starts over.
	Book book;
	book.Heard(std::vector<Key>{ MOLERAT01, MOLERAT02 });
	book.KilledFor(Single(MOLERAT01), false);
	CHECK(book.Judge(Single(MOLERAT01)) == Verdict::kShare);
	CHECK(book.Judge(Single(MOLERAT02)) == Verdict::kHold);
	book.KilledFor(Single(MOLERAT02), true);
	CHECK(book.Judge(Single(MOLERAT02), true) == Verdict::kWait);
	book.Loaded();
	book.Heard(std::vector<Key>{ MOLERAT01, MOLERAT02 });
	CHECK(book.Judge(Single(MOLERAT01)) == Verdict::kHold);
	CHECK(book.Judge(Single(MOLERAT02), true) == Verdict::kHold);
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
	const auto listAt = std::ranges::find_if(got, [](const auto& a_packet) { return Protocol::PeekType(a_packet) == MT::kQuestAliasDeaths; });
	const auto stateAt = std::ranges::find_if(got, [](const auto& a_packet) { return Protocol::PeekType(a_packet) == MT::kWorldState; });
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

TEST("quest alias deaths: the session file reaches layout 53 only with a dead alias, and an older one with one is damaged")
{
	SessionFile::Snapshot snapshot;
	snapshot.contentHash = 1;
	snapshot.deadActors = { 0x0001A2B3 };
	const auto    plain = SessionFile::Encode(snapshot);
	std::uint16_t version = 0;
	std::memcpy(&version, plain.data() + 4, sizeof(version));
	CHECK(version < SessionFile::QUEST_ALIAS_DEATHS);

	snapshot.questAliasDeaths = { MOLERAT02, MIRELURK26 };
	snapshot.hostQuestAliasDeaths = { MIRELURK26 };
	auto with = SessionFile::Encode(snapshot);
	std::memcpy(&version, with.data() + 4, sizeof(version));
	CHECK(version == SessionFile::QUEST_ALIAS_DEATHS);
	const auto read = SessionFile::Decode(with);
	REQUIRE(read);
	CHECK((read->questAliasDeaths == std::vector<Key>{ MOLERAT02, MIRELURK26 }));
	CHECK(read->hostQuestAliasDeaths == std::vector<Key>{ MIRELURK26 });
	CHECK(read->deadActors.size() == 1);

	// None of the host's own: written as none, read back as none.
	snapshot.hostQuestAliasDeaths.clear();
	const auto noneOwn = SessionFile::Decode(SessionFile::Encode(snapshot));
	REQUIRE(noneOwn);
	CHECK(noneOwn->hostQuestAliasDeaths.empty());
	CHECK(noneOwn->questAliasDeaths.size() == 2);

	// 50 is what machines left in built containers: a file of it never holds the list, and one with the packet is damaged.
	static_assert(SessionFile::QUEST_ALIAS_DEATHS == 53);
	static_assert(!SessionFile::HasQuestAliasDeaths(SessionFile::BUILT_CONTENTS));
	// 52 is the picks of quest mods' quests alone, and holds no list either
	static_assert(!SessionFile::HasQuestAliasDeaths(SessionFile::STORY_PICKS));
	// its test builds' number, and that of another branch, are no file of this build
	static_assert(!SessionFile::Readable(49) && !SessionFile::Readable(51));
	const std::uint16_t old = SessionFile::BUILT_CONTENTS;
	std::memcpy(with.data() + 4, &old, sizeof(old));
	CHECK(!SessionFile::Decode(with));
}

// ---- a quest's new run (the engine's run-once flag) -----------------------------------------------------------------

TEST("quest alias deaths: only a quest the engine runs once is judged: DN119 and Gun Run are, a repeatable quest is not")
{
	static_assert(QuestAliasDeaths::QUEST_RUN_ONCE == QuestActors::QUEST_RUN_ONCE);
	CHECK(QuestAliasDeaths::Judged(true, DN119_FLAGS));
	CHECK(QuestAliasDeaths::Judged(true, DN083_FLAGS | QuestActors::QUEST_RUNNING));
	CHECK(!QuestAliasDeaths::Judged(false, DN119_FLAGS));  // a collection's member, a script's placing
	CHECK(!QuestAliasDeaths::Judged(true, REPEATABLE_FLAGS));
	CHECK(!QuestAliasDeaths::Judged(true, STARTS_ENABLED_FLAGS));
	CHECK(!QuestAliasDeaths::Judged(true, 0));
}

TEST("quest alias deaths: a quest that stops and starts again makes a new fight: its new run's creature is shared, its alias on the list or not")
{
	constexpr std::uint32_t REPEATS = 0x0002F000;  // a quest with no run-once flag (a script stops and starts it)
	constexpr Key           RAIDER{ REPEATS, 5 };
	Book                    book;
	// Its first run's creature died: the server lists its alias, as for any quest's (it knows no quest's flags).
	const std::vector<Key> list{ RAIDER, MOLERAT01 };
	book.Heard(list);
	// The quest stops, and starts again in the same game: its alias makes a new creature, shared as before.
	CHECK(book.Judge(Of(RAIDER, REPEATABLE_FLAGS)) == Verdict::kShare);
	CHECK(book.Judge(Of(RAIDER, STARTS_ENABLED_FLAGS)) == Verdict::kShare);
	CHECK(!book.DeadOf(Of(RAIDER, REPEATABLE_FLAGS)));
	// Its death here notes nothing.
	book.DiedHere(Of(RAIDER, REPEATABLE_FLAGS));
	CHECK(book.DiedHereCount() == 0);
	// The run-once fight's alias beside it is still held.
	CHECK(book.Judge(Of(MOLERAT01, DN119_FLAGS)) == Verdict::kHold);
	// After a load or a rejoin, before the list comes: the repeatable quest's creature doesn't wait for it.
	book.Loaded();
	CHECK(book.Judge(Of(RAIDER, REPEATABLE_FLAGS)) == Verdict::kShare);
	CHECK(book.Judge(Of(MOLERAT01, DN119_FLAGS)) == Verdict::kWait);
	book.Heard(list);
	CHECK(book.Judge(Of(RAIDER, REPEATABLE_FLAGS)) == Verdict::kShare);
}

TEST("quest alias deaths: a radiant run after a rejoin is a new fight: never keyed, never held, never waits")
{
	constexpr std::uint32_t RADIANT = 0x0002F100;
	constexpr Key           TARGET{ RADIANT, 2 };
	// A radiant quest's created creature is never keyed as a quest actor (RadiantRules shares those by their run): no
	// kQuestActor spawn of it, so its death never lists its alias.
	QuestActors::Quest radiant{ .shared = true, .official = true, .flags = REPEATABLE_FLAGS, .type = QuestActors::QUEST_TYPE_MISC, .radiant = true };
	CHECK(!QuestActors::Keyed(radiant, QuestActors::FILL_CREATED, 0, MOLERAT, TARGET.alias, true));
	CHECK(!QuestActors::Keyed(radiant, QuestActors::FILL_CREATED, 0, MOLERAT, TARGET.alias, false));
	// Even run-once flagged, a radiant is never keyed.
	radiant.flags |= QuestAliasDeaths::QUEST_RUN_ONCE;
	CHECK(!QuestActors::Keyed(radiant, QuestActors::FILL_CREATED, 0, MOLERAT, TARGET.alias, true));
	// And were its alias on the list (an older build's), its quest runs again: its next run's creature after a rejoin is
	// shared, with or without the list.
	Book book;
	book.Welcomed();
	CHECK(book.Judge(Of(TARGET, REPEATABLE_FLAGS)) == Verdict::kShare);
	const std::vector<Key> list{ TARGET };
	book.Heard(list);
	CHECK(book.Judge(Of(TARGET, REPEATABLE_FLAGS)) == Verdict::kShare);
}

// ---- the host's game loading a save from before the fight -------------------------------------------------------------

namespace
{
	constexpr std::uint64_t HOST_IDENTITY = 0x1111;
	constexpr float         FAR_AWAY = 100000.0f;  // far from the fight (1000, 2000): no friend's game has it loaded

	Server::Options Hosted()
	{
		Server::Options options;
		options.hostIdentity = HOST_IDENTITY;
		return options;
	}

	void JoinAsHost(Fixture& a_f, PeerId a_peer)
	{
		a_f.fake->SetLocal(a_peer);
		JoinAs(a_f, a_peer, "Host", HOST_IDENTITY);
	}

	std::vector<std::uint8_t> At(std::uint32_t a_sequence, float a_x, float a_y)
	{
		Protocol::PlayerState state;
		state.sequence = a_sequence;
		state.worldspace = WORLD;
		state.x = a_x, state.y = a_y, state.z = 100.0f;
		return Protocol::Encode(state);
	}

	std::vector<std::uint8_t> LoadRequest() { return Protocol::Encode(Protocol::WorldRequest{ 0, 0, Protocol::WorldRequest::kLoad }); }

	// The last list a_packets told, or none.
	std::optional<std::vector<Key>> LastList(const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		auto lists = Lists(a_packets);
		return lists.empty() ? std::nullopt : std::optional{ lists.back() };
	}
}

TEST("quest alias deaths: the host's own fight, seen by no friend, isn't told to its game; its load from before has the creature alive for everyone")
{
	Fixture f{ Hosted() };
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob", 0xB0B);
	f.fake->Deliver(1, At(1, 1000.0f, 2000.0f));
	f.fake->Deliver(2, At(1, FAR_AWAY, 0.0f));  // far from the fight
	f.fake->Deliver(1, Report(Molerat(SPAWN, 3)));
	Clear(f, { 1, 2 });

	// The host fights alone: the alias is on the session's list, but its game isn't told so.
	f.fake->Deliver(1, Died(SPAWN));
	CHECK(LastList(Received(f, 2)) == std::vector<Key>{ MOLERAT01 });
	CHECK(LastList(Received(f, 1)) == std::vector<Key>{});
	// A newcomer hears it: the fight is won for a game that comes to it later.
	JoinAs(f, 3, "Carol", 0xCA7);
	CHECK(LastList(Received(f, 3)) == std::vector<Key>{ MOLERAT01 });

	// The host dies and its game loads a save from before the fight: the world state's list leaves it out, so the quest's
	// new creature there is shared, and its grant takes the alias off the list for everyone.
	f.fake->Deliver(1, LoadRequest());
	CHECK(LastList(Received(f, 1)) == std::vector<Key>{});
	f.fake->Deliver(2, LoadRequest());
	CHECK(LastList(Received(f, 2)) == std::vector<Key>{ MOLERAT01 });  // a friend's load still has it
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(1, Report(Molerat(SPAWN2, 3)));
	CHECK(LastList(Received(f, 2)) == std::vector<Key>{});
	CHECK(LastList(Received(f, 3)) == std::vector<Key>{});
}

TEST("quest alias deaths: a host's fight a friend may have seen stays a shared event, told to the host's game after its load too")
{
	Fixture f{ Hosted() };
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob", 0xB0B);
	f.fake->Deliver(1, At(1, 1000.0f, 2000.0f));
	f.fake->Deliver(2, At(1, 1500.0f, 2000.0f));  // beside the host: the molerats are loaded in his game too
	f.fake->Deliver(1, Report(Molerat(SPAWN, 3)));
	f.fake->Deliver(1, Report(Molerat(SPAWN2, 22)));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Died(SPAWN));
	CHECK(LastList(Received(f, 1)) == std::vector<Key>{ MOLERAT01 });

	// Bob leaves; the host kills the second alone: that one is its world's own.
	f.fake->Drop(2);
	Clear(f, { 1 });
	f.fake->Deliver(1, Died(SPAWN2));
	CHECK(LastList(Received(f, 1)) == std::vector<Key>{ MOLERAT01 });

	// Its load from before the fight: the shared one is told (its new creature there is held, as Bob's copy lay dead), its
	// own is not.
	f.fake->Deliver(1, LoadRequest());
	CHECK(LastList(Received(f, 1)) == std::vector<Key>{ MOLERAT01 });

	// An alias stays the host's own only while every death of it was: a friend near at its next creature's death makes it
	// a shared one from then on.
	List list;
	CHECK(list.Died(MOLERAT02, true));
	CHECK(list.For(true).empty());
	CHECK(list.For(false) == std::vector<Key>{ MOLERAT02 });
	CHECK(!list.Died(MOLERAT02, true));  // nothing new
	CHECK(list.Died(MOLERAT02, false));  // seen this time: the host's game hears it now
	CHECK(list.For(true) == std::vector<Key>{ MOLERAT02 });
	CHECK(!list.Died(MOLERAT02, true));  // and stays shared
	CHECK(list.HostsOwn().empty());
	const std::vector<Key> keys{ MOLERAT01, MOLERAT02 }, own{ MOLERAT02 };
	list.Restore(keys, own);
	CHECK(list.HostsOwn() == own);
	CHECK(list.For(true) == std::vector<Key>{ MOLERAT01 });
	CHECK(list.Size() == 2);
}

TEST("quest alias deaths: on a dedicated server no game is the host's: every death is told to every game")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	f.fake->Deliver(1, At(1, 1000.0f, 2000.0f));
	f.fake->Deliver(1, Report(Molerat(SPAWN, 3)));
	Clear(f, { 1 });
	f.fake->Deliver(1, Died(SPAWN));  // alone
	CHECK(LastList(Received(f, 1)) == std::vector<Key>{ MOLERAT01 });
	f.fake->Deliver(1, LoadRequest());
	CHECK(LastList(Received(f, 1)) == std::vector<Key>{ MOLERAT01 });
}

TEST("quest alias deaths: the host's own stay its own after the server restarts")
{
	const TempSessionFile file;
	auto                  options = Hosted();
	options.sessionFile = file.path.string();
	{
		Fixture f{ options };
		JoinAsHost(f, 1);
		f.fake->Deliver(1, At(1, 1000.0f, 2000.0f));
		f.fake->Deliver(1, Report(Molerat(SPAWN, 3)));
		f.fake->Deliver(1, Died(SPAWN));  // alone
		Clear(f, { 1 });
	}  // stopping saves
	{
		Fixture f{ options };
		JoinAsHost(f, 1);
		CHECK(LastList(Received(f, 1)) == std::vector<Key>{});
		JoinAs(f, 2, "Bob", 0xB0B);
		CHECK(LastList(Received(f, 2)) == std::vector<Key>{ MOLERAT01 });
	}
}

// ---- a creature that died without being shared (kReportQuestAliasDeath) ----------------------------------------------

namespace
{
	// A game's word that its creature of a_key died with no spawn to say so, near the fight's place unless said.
	std::vector<std::uint8_t> DiedUnshared(Key a_key, std::uint32_t a_spawnId = 0, float a_x = 1000.0f, float a_y = 2000.0f)
	{
		return Protocol::Encode(Protocol::QuestAliasDeath{ a_key, a_spawnId, a_x, a_y, 100.0f });
	}

	// The owners told of a_ref, in order.
	std::vector<std::uint32_t> OwnersOf(const std::vector<std::vector<std::uint8_t>>& a_packets, std::uint32_t a_ref)
	{
		std::vector<std::uint32_t> out;
		for (const auto& list : Decoded(a_packets, MT::kActorOwners, [](auto a_data) { return Protocol::DecodeOwners(a_data); })) {
			for (const auto& entry : list) {
				if (entry.refId == a_ref) {
					out.push_back(entry.playerId);
				}
			}
		}
		return out;
	}
}

TEST("quest alias deaths: a death nothing else tells is reported, one the session's own word caused never is")
{
	using QuestAliasDeaths::Fallen;
	using QuestAliasDeaths::Reports;
	using QuestAliasDeaths::ToReport;
	CHECK(Reports(Fallen{ .inSession = true }));
	CHECK(!Reports(Fallen{}));  // no session to tell
	CHECK(!Reports(Fallen{ .inSession = true, .held = true }));  // killed here because it is on the list: never told back
	CHECK(!Reports(Fallen{ .inSession = true, .killedForReport = true }));
	CHECK(!Reports(Fallen{ .inSession = true, .shared = true }));  // its spawn's death says it
	CHECK(!Reports(Fallen{ .inSession = true, .friends = true }));  // a friend's spawn it stands for
	// Its death went out as it began to fall, and the server ended its spawn before the death event, 3 s later, so it is no
	// spawn of ours by then (rig, 2026-12-22: each of a friend's four shared molerats was told a second time, as unshared).
	NpcHold::SpawnFalls falls;
	const auto          fell = NpcHold::Clock::now();
	falls.Reported(0xFF001039, fell);
	CHECK(!Reports(Fallen{ .inSession = true, .shared = false, .reported = falls.TakeReported(0xFF001039, fell + std::chrono::seconds(3)) }));
	CHECK(Reports(Fallen{ .inSession = true, .reported = falls.TakeReported(0xFF001047, fell) }));  // never reported at a fall: told

	// Under the alias it would have been shared by (the lowest of its keys), and only when that one is judged.
	CHECK(ToReport(Of(MOLERAT01, DN119_FLAGS)) == MOLERAT01);
	CHECK(!ToReport(Of(MOLERAT01, REPEATABLE_FLAGS)));
	CHECK(!ToReport({}));
	const std::vector<Held> two{ { MIRELURK26, true }, { MOLERAT01, true } };
	CHECK(ToReport(two) == MOLERAT01);
	const std::vector<Held> lowestNotJudged{ { MIRELURK26, true }, { MOLERAT01, false } };
	CHECK(!ToReport(lowestNotJudged));
}

TEST("quest alias deaths: an unshared death reads back, and one of no plugin's quest, no spawn's id, no place or a wrong length is refused")
{
	const Protocol::QuestAliasDeath sent{ MOLERAT01, SPAWN, 1000.0f, 2000.0f, 100.0f };
	const auto                      packet = Protocol::Encode(sent);
	const auto                      read = Protocol::DecodeQuestAliasDeath(packet);
	REQUIRE(read);
	CHECK(*read == sent);
	CHECK(Protocol::DecodeQuestAliasDeath(DiedUnshared(MOLERAT01)).has_value());  // never reported as a spawn
	auto longer = packet;
	longer.push_back(0);
	CHECK(!Protocol::DecodeQuestAliasDeath(longer));
	CHECK(!Protocol::DecodeQuestAliasDeath(std::span{ packet }.first(packet.size() - 1)));
	CHECK(!Protocol::DecodeQuestAliasDeath(DiedUnshared({ 0xFF000001, 1 })));
	CHECK(!Protocol::DecodeQuestAliasDeath(DiedUnshared({ 0, 1 })));
	CHECK(!Protocol::DecodeQuestAliasDeath(DiedUnshared(MOLERAT01, 0x0001A2B3)));  // a plugin's reference is no spawn
	CHECK(!Protocol::DecodeQuestAliasDeath(DiedUnshared(MOLERAT01, 0, std::numeric_limits<float>::infinity())));
}

TEST("quest alias deaths: a friend's one-shot kill of a creature nobody shared holds for a third player who joins after the fight")
{
	Fixture f{ Hosted() };
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob", 0xB0B);
	f.fake->Deliver(1, At(1, 1500.0f, 2000.0f));
	f.fake->Deliver(2, At(1, 1000.0f, 2000.0f));
	Clear(f, { 1, 2 });

	f.fake->Deliver(2, DiedUnshared(MOLERAT01));  // dead before it turned hostile: never a spawn
	CHECK(LastList(Received(f, 1)) == std::vector<Key>{ MOLERAT01 });
	CHECK(LastList(Received(f, 2)) == std::vector<Key>{ MOLERAT01 });

	JoinAs(f, 3, "Carol", 0xCA7);
	const auto toCarol = LastList(Received(f, 3));
	REQUIRE(toCarol);
	CHECK(*toCarol == std::vector<Key>{ MOLERAT01 });
	// Her game's catch-up makes the molerat anew: killed there, not shared. The one still alive is a fight's as before.
	Book carol;
	carol.Heard(*toCarol);
	CHECK(carol.Judge(Of(MOLERAT01, DN119_FLAGS)) == Verdict::kHold);
	CHECK(carol.Judge(Of(MOLERAT02, DN119_FLAGS)) == Verdict::kShare);

	// The same said twice changes nothing, and a respawn of the fight, shared, takes it off for everyone.
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(2, DiedUnshared(MOLERAT01));
	CHECK(Lists(Received(f, 1)).empty());
	f.fake->Deliver(2, Report(Molerat(SPAWN, 3)));
	CHECK(LastList(Received(f, 3)) == std::vector<Key>{});
}

TEST("quest alias deaths: a creature past its player's share of spawns is refused, and its death still holds for a joiner")
{
	Fixture f;
	f.HoldClock();
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, At(1, 1000.0f, 2000.0f));
	f.fake->Deliver(2, At(1, 1500.0f, 2000.0f));
	for (std::uint32_t i = 0; i < Protocol::MAX_SPAWNS_PER_PLAYER; ++i) {
		f.fake->Deliver(1, Report(Molerat(0xFF100000 + i, 0, 0)));
	}
	Sync(f, 1);
	f.Advance(std::chrono::seconds(5));  // the pace allows another: only the room is missing
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Report(Molerat(SPAWN, 3)));
	CHECK(OwnersOf(Received(f, 1), SPAWN) == std::vector<std::uint32_t>{ 0 });  // refused: no room

	f.fake->Deliver(1, DiedUnshared(MOLERAT01, SPAWN));
	CHECK(LastList(Received(f, 2)) == std::vector<Key>{ MOLERAT01 });
	JoinAs(f, 3, "Carol");
	CHECK(LastList(Received(f, 3)) == std::vector<Key>{ MOLERAT01 });
}

TEST("quest alias deaths: a creature that died before its game heard the server's answer ends as a spawn in every game")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, At(1, 1000.0f, 2000.0f));
	f.fake->Deliver(2, At(1, 1500.0f, 2000.0f));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Report(Molerat(SPAWN, 3)));
	f.fake->Deliver(1, DiedUnshared(MOLERAT01, SPAWN));  // granted by now, which her game had not heard
	const auto toBob = Received(f, 2);
	const auto owners = OwnersOf(toBob, SPAWN);
	REQUIRE(!owners.empty());
	CHECK(owners.back() == 0);  // his copy of it is over
	CHECK(LastList(toBob) == std::vector<Key>{ MOLERAT01 });
	CHECK(Decoded(toBob, MT::kActorDied, [](auto a_data) { return Protocol::DecodeActorDeath(a_data); }).size() == 1);
	JoinAs(f, 3, "Carol");
	CHECK(LastList(Received(f, 3)) == std::vector<Key>{ MOLERAT01 });
}

TEST("quest alias deaths: an unshared death doesn't count while another game's live spawn of that alias stands")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, At(1, 1000.0f, 2000.0f));
	f.fake->Deliver(2, At(1, 1500.0f, 2000.0f));
	f.fake->Deliver(1, Report(Molerat(SPAWN, 3)));
	Sync(f, 1);
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(2, DiedUnshared(MOLERAT01));
	f.fake->Deliver(2, DiedUnshared(MOLERAT01, SPAWN));  // nor by naming hers
	Sync(f, 2);
	const auto toCarol = Received(f, 3);
	CHECK(Lists(toCarol).empty());
	CHECK(OwnersOf(toCarol, SPAWN).empty());  // hers lives on
	f.fake->Deliver(1, Died(SPAWN));
	CHECK(LastList(Received(f, 3)) == std::vector<Key>{ MOLERAT01 });
}

TEST("quest alias deaths: the host's own unshared kill, seen by no friend, isn't told to its game, and one a friend stood near is")
{
	Fixture f{ Hosted() };
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob", 0xB0B);
	JoinAs(f, 3, "Carol", 0xCA7);
	f.fake->Deliver(1, At(1, 1000.0f, 2000.0f));
	f.fake->Deliver(2, At(1, FAR_AWAY, 0.0f));
	f.fake->Deliver(3, At(1, FAR_AWAY, 0.0f));
	Sync(f, 2);
	Sync(f, 3);
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(1, DiedUnshared(MOLERAT01));
	CHECK(LastList(Received(f, 3)) == std::vector<Key>{ MOLERAT01 });
	CHECK(LastList(Received(f, 1)) == std::vector<Key>{});

	f.fake->Deliver(3, At(2, 1500.0f, 2000.0f));  // Carol comes to the fight
	Sync(f, 3);
	f.fake->Deliver(1, DiedUnshared(MOLERAT02));
	CHECK(LastList(Received(f, 1)) == std::vector<Key>{ MOLERAT02 });
	CHECK((LastList(Received(f, 2)) == std::vector<Key>{ MOLERAT01, MOLERAT02 }));
}

TEST("quest alias deaths: a player's unshared deaths far from them, or past their share of the list, are refused, and a friend's still count")
{
	Fixture f;
	f.HoldClock();
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, At(1, 1000.0f, 2000.0f));
	f.fake->Deliver(2, At(1, 1000.0f, 2000.0f));
	Sync(f, 1);
	Sync(f, 2);
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(1, DiedUnshared(MOLERAT01, 0, FAR_AWAY, 0.0f));
	CHECK(Lists(Received(f, 3)).empty());

	// One quest after another, at a pace the budget of deaths allows: a quarter of the list, and no more.
	constexpr std::uint32_t SHARE = Protocol::MAX_QUEST_ALIAS_DEATHS / 4;
	for (std::uint32_t i = 0; i < SHARE + 5; ++i) {
		f.fake->Deliver(1, DiedUnshared({ 0x00100000 + i, 1 }));
		Sync(f, 1);  // taken before the clock moves on
		f.Advance(std::chrono::milliseconds(500));
	}
	Sync(f, 1);
	auto list = LastList(Received(f, 3));
	REQUIRE(list);
	CHECK(list->size() == SHARE);
	f.fake->Deliver(2, DiedUnshared(MOLERAT01));
	list = LastList(Received(f, 3));
	REQUIRE(list);
	CHECK(list->size() == SHARE + 1);
	CHECK(list->back() == MOLERAT01);

	// Said over and over in one moment, two in turn: no more than the budget of deaths is passed on to the others.
	f.Advance(std::chrono::seconds(30));
	Clear(f, { 3 });
	for (int i = 0; i < 90; ++i) {
		f.fake->Deliver(2, DiedUnshared(i % 2 ? MOLERAT01 : MOLERAT02));
	}
	Sync(f, 2);
	CHECK(Lists(Received(f, 3)).size() <= 60);
}

// ---- deaths around a lost link (Kept) -------------------------------------------------------------------------------

namespace
{
	using namespace std::chrono_literals;

	// One player's game as Spawns runs it: what lives in its aliases, its book of the list and its kept deaths, over a real server.
	struct PlayerGame
	{
		Fixture&              f;
		PeerId                peer;
		std::string           name;
		std::uint64_t         identity;
		Kept::Clock::time_point now{ 1h };  // the game's clock
		Book                  book;
		Kept                  kept;
		std::set<Key>         alive;
		bool                  hosting = false;
		bool                  joined = false;
		std::size_t           told = 0;

		void Join()
		{
			const auto welcome = f.Join(peer, Fixture::MakeHello(name, identity));
			REQUIRE(welcome);
			joined = true;
			kept.Welcomed(welcome->sessionId, welcome->wentBack, hosting, now);
			book.Welcomed();
			f.fake->Deliver(peer, At(1, 1000.0f, 2000.0f));
			Hear();
		}

		// What the server said is heard, then a frame: the kept deaths go once the list is here.
		void Hear()
		{
			if (const auto list = LastList(Received(f, peer))) {
				book.Heard(*list);
			}
			if (!joined || !book.Current()) {
				return;
			}
			for (const auto& key : kept.Take(now, [&](const Key& a_key) { return alive.contains(a_key); })) {
				f.fake->Deliver(peer, Protocol::Encode(Protocol::QuestAliasDeath{ .key = key }));
				++told;
			}
		}

		void LinkFails()
		{
			f.fake->Drop(peer);
			Noticed();
		}

		void Noticed()
		{
			joined = false;
			kept.Lost(now);
			book.Reset();
		}

		void Makes(Key a_key)
		{
			alive.insert(a_key);
			if (joined) {
				kept.Lives(a_key);  // its scan
			}
		}

		// a_arrives: the server still hears us.
		void Kills(Key a_key, bool a_arrives = true)
		{
			alive.erase(a_key);
			book.DiedHere(Of(a_key, DN119_FLAGS));
			kept.Died(a_key, now);
			if (joined && a_arrives) {
				f.fake->Deliver(peer, DiedUnshared(a_key));
			}
		}
	};

	// Whether a player who joins now finds their own new creature of a_key held.
	bool DeadForAJoiner(Fixture& a_f, PeerId a_peer, Key a_key)
	{
		JoinAs(a_f, a_peer, "Joiner" + std::to_string(a_peer));
		const auto list = LastList(Received(a_f, a_peer));
		REQUIRE(list);
		Book book;
		book.Heard(*list);
		return book.Judge(Of(a_key, DN119_FLAGS)) == Verdict::kHold;
	}
}

TEST("quest alias deaths: one that died while its player's link was down stays dead for a friend who joins later")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	PlayerGame bob{ f, 2, "Bob", 0xB0B };
	bob.Join();
	bob.Makes(MOLERAT01);
	bob.Makes(MOLERAT02);
	bob.LinkFails();
	bob.now += 20s;
	bob.Kills(MOLERAT01);
	bob.now += 60s;
	bob.Join();
	CHECK(bob.told == 1);
	Sync(f, 2);
	CHECK(DeadForAJoiner(f, 3, MOLERAT01));
	CHECK(!DeadForAJoiner(f, 4, MOLERAT02));  // the one still alive
	bob.Hear();
	CHECK(bob.told == 1);  // once
}

TEST("quest alias deaths: one told into a link the server had dropped goes again after the rejoin")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	PlayerGame bob{ f, 2, "Bob", 0xB0B };
	bob.Join();
	bob.Makes(MOLERAT01);
	bob.Makes(MOLERAT02);
	bob.Kills(MOLERAT02);  // heard, long before
	bob.now += 5min;
	f.fake->Drop(2);
	bob.Kills(MOLERAT01, false);
	bob.now += 20s;
	bob.Noticed();
	bob.now += 5s;
	bob.Join();
	CHECK(bob.told == 1);
	Sync(f, 2);
	CHECK(DeadForAJoiner(f, 3, MOLERAT01));
}

TEST("quest alias deaths: a respawn alive at the rejoin keeps its alias off the list")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	PlayerGame bob{ f, 2, "Bob", 0xB0B };
	bob.Join();
	bob.Makes(MOLERAT01);
	bob.LinkFails();
	bob.Kills(MOLERAT01);
	bob.Makes(MOLERAT01);  // its quest makes another while the link is down
	bob.now += 30s;
	bob.Join();
	CHECK(bob.told == 0);
	Sync(f, 2);
	CHECK(!DeadForAJoiner(f, 3, MOLERAT01));
}

TEST("quest alias deaths: a friend's live spawn stands over a death told after a rejoin")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	f.fake->Deliver(1, At(1, 1000.0f, 2000.0f));
	PlayerGame bob{ f, 2, "Bob", 0xB0B };
	bob.Join();
	bob.Makes(MOLERAT01);
	bob.LinkFails();
	bob.Kills(MOLERAT01);
	f.fake->Deliver(1, Report(Molerat(SPAWN, 3)));
	Sync(f, 1);
	bob.Join();
	CHECK(bob.told == 1);
	Sync(f, 2);
	Clear(f, { 1 });
	CHECK(!DeadForAJoiner(f, 3, MOLERAT01));
	CHECK(OwnersOf(Received(f, 1), SPAWN).empty());  // hers lives on
}

TEST("quest alias deaths: the host's game tells nothing late, so its save from before the fight has the creature alive")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	PlayerGame host{ f, 1, "Host", HOST_IDENTITY };
	host.hosting = true;
	host.Join();
	JoinAs(f, 2, "Bob", 0xB0B);  // somewhere the server doesn't know yet
	host.Makes(MOLERAT01);
	host.Makes(MOLERAT02);
	host.Kills(MOLERAT02, false);
	host.LinkFails();
	host.Kills(MOLERAT01);
	host.now += 30s;
	host.Join();
	CHECK(host.told == 0);

	f.fake->Deliver(1, LoadRequest());
	CHECK(LastList(Received(f, 1)) == std::vector<Key>{});
}

TEST("quest alias deaths: a kept death goes at a load, a leave, another session, one that went back, and past the grace")
{
	constexpr std::uint64_t SESSION = 0x51, OTHER = 0x52;
	const Kept::Clock::time_point start{ 1h };
	const auto nobody = [](const Key&) { return false; };
	const auto down = [&](Kept& a_kept) {
		a_kept.Welcomed(SESSION, 2, false, start);
		a_kept.Lost(start);
		a_kept.Died(MOLERAT01, start + 10s);
	};
	const auto told = [&](Kept& a_kept, std::uint64_t a_session, std::uint32_t a_wentBack, Kept::Clock::duration a_after) {
		a_kept.Welcomed(a_session, a_wentBack, false, start + a_after);
		return a_kept.Take(start + a_after, nobody).size();
	};
	{ Kept kept; down(kept); CHECK(told(kept, SESSION, 2, 60s) == 1); }
	{ Kept kept; down(kept); CHECK(told(kept, OTHER, 2, 60s) == 0); }
	{ Kept kept; down(kept); CHECK(told(kept, SESSION, 3, 60s) == 0); }  // the host loaded a save meanwhile
	{ Kept kept; down(kept); CHECK(told(kept, SESSION, 2, Kept::GRACE) == 0); }
	{ Kept kept; down(kept); kept.Left(); CHECK(told(kept, SESSION, 2, 60s) == 0); }
	{ Kept kept; down(kept); kept.Loaded(); kept.Died(MOLERAT02, start + 20s); CHECK(told(kept, SESSION, 2, 60s) == 0); }
	{ Kept kept; kept.Died(MOLERAT01, start); CHECK(told(kept, SESSION, 2, 60s) == 0); }  // alone, before any session
	{ Kept kept; down(kept); kept.Lost(start + 4min); CHECK(told(kept, SESSION, 2, Kept::GRACE) == 0); }  // tries that fail don't lengthen it
	{
		// Welcomed, and gone again before the list came: still kept.
		Kept kept;
		down(kept);
		kept.Welcomed(SESSION, 2, false, start + 30s);
		kept.Lost(start + 31s);
		CHECK(told(kept, SESSION, 2, 60s) == 1);
	}
	{
		Kept kept;
		kept.Welcomed(SESSION, 2, false, start);
		kept.Lost(start);
		for (std::uint16_t i = 0; i < Kept::MAX + 5; ++i) {
			kept.Died({ DN119, i }, start + 1s);
		}
		CHECK(told(kept, SESSION, 2, 60s) == Kept::MAX);
	}
}
