#include "Test.h"

#include "DropStore.h"
#include "game/CharacterBinding.h"
#include "game/DropBook.h"
#include "game/RecordHistory.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

// A save made with the mod switched off holds none of its records: what it holds of the items given is what the character's
// saves held when it was written (RecordHistory), never "nothing", which would lose what the player gave and double what they took.
namespace
{
	constexpr std::uint32_t ALICE = 1;
	constexpr std::uint32_t BOB = 2;
	constexpr std::uint64_t SESSION = 0x5E55105E55105E55ull;
	constexpr std::uint64_t CHARACTER = 0x12345678;

	Protocol::DroppedItem Gun(std::uint64_t a_nonce)
	{
		Protocol::DroppedItem item;
		item.nonce = a_nonce;
		item.base = 0x0004F46A;
		item.count = 1;
		return item;
	}

	std::uint32_t Laid(DropStore& a_store, std::uint32_t a_owner, const Protocol::DroppedItem& a_item)
	{
		const auto added = a_store.Add(a_owner, a_item);
		REQUIRE(added.drop);
		REQUIRE(a_store.Confirm(a_owner, added.drop->dropId));
		return added.drop->dropId;
	}

	using State = RecordHistory::State;
	constexpr std::uint64_t ANNA = RecordHistory::Who("Anna");

	State Made(std::int64_t a_time, double a_days, std::uint8_t a_value, std::uint64_t a_who = ANNA)
	{
		return { a_time, a_who, a_days, { "Fallout4.esm" }, { { 'DROP', 1, { a_value, a_value } } } };
	}

	std::uint8_t Value(const State* a_state)
	{
		REQUIRE(a_state);
		return a_state->records.front().bytes.front();
	}

	Protocol::DropRecord ForServer(DropBook::Record a_record, std::uint64_t a_key)
	{
		a_record.Bind(SESSION);
		auto out = a_record.ForServer();
		out.character = a_key;
		return out;
	}
}

TEST("record history: a save made with the mod switched off loses nothing the player gave and doubles nothing they took")
{
	for (const bool fresh : { false, true }) {      // a character begun with the mod, and one from before it
		for (const bool kept : { false, true }) {
			CharacterBinding::World world;
			world.Started(fresh, CHARACTER, 99);
			const auto key = world.Key(7);
			DropStore  store;
			store.SetCharacter(ALICE, key);
			const auto given = Laid(store, ALICE, Gun(11));
			const auto bobs = Laid(store, BOB, Gun(21));
			REQUIRE(store.Take(ALICE, bobs));

			DropBook::Record record;
			record.Bind(SESSION);
			record.Made(11);
			record.Took(bobs);
			RecordHistory history;
			REQUIRE(history.Note({ 1000, ANNA, 5.5, {}, { { 'DROP', 1, record.Save() }, { 'CHAR', 1, world.Save(7) } } }));

			// Played on without the mod, saved at 5000, and the mod is back: F4SE reverts, and has nothing to read.
			DropBook::Record loaded;
			world.Revert();
			if (kept) {
				const auto file = RecordHistory::Load(history.Save());
				REQUIRE(file);
				const auto state = file->For(5000, ANNA, 5.9);
				REQUIRE(state);
				auto was = DropBook::Record::Load(state->records[0].bytes);
				REQUIRE(was);
				loaded.Replace(std::move(*was));
				world.Loaded(state->records[1].bytes);
			}
			world.Started(false, CHARACTER, 1234);
			CHECK((world.Key(7) == key) == (kept || !fresh));
			const auto out = store.Reconcile(ALICE, ForServer(loaded, world.Key(7)), SESSION);
			// Without what was kept, a character from before the mod: the gift leaves the session and what she took lies there again.
			const bool wrong = !kept && !fresh;
			CHECK(out.withdrawn.size() == (wrong ? 1u : 0u));
			CHECK(out.returned.size() == (wrong ? 1u : 0u));
			CHECK((store.Find(given) != nullptr) == !wrong);
			CHECK((store.TakerOf(bobs) == ALICE) == !wrong);
		}
	}
}

TEST("record history: a save has what the last one before it had, and one from before them all nothing")
{
	RecordHistory history;
	CHECK(history.For(5000, ANNA, 9) == nullptr);
	CHECK(history.Note(Made(1000, 1, 1)));
	CHECK(!history.Note(Made(1500, 2, 1)));  // nothing new
	CHECK(history.Note(Made(2000, 3, 2)));
	CHECK(history.For(1000 - RecordHistory::NEAR_BY - 1, ANNA, 9) == nullptr);
	CHECK(Value(history.For(1000 - RecordHistory::NEAR_BY, ANNA, 9)) == 1);  // its own save's file, written a little before
	CHECK(Value(history.For(1900, ANNA, 9)) == 1);
	CHECK(Value(history.For(9000, ANNA, 9)) == 2);
	// Another player's save under the same ID (a new game not named yet).
	CHECK(history.For(9000, RecordHistory::Who("Bert"), 9) == nullptr);
}

TEST("record history: an older save looked at again is not the last one, and one played on without the mod is no later world's")
{
	RecordHistory history;
	CHECK(history.Note(Made(1000, 1, 1)));
	CHECK(history.Note(Made(2000, 3, 2)));
	// The older save is loaded at 3000 and nothing is saved: it goes in at its own time.
	CHECK(!history.Note(Made(1000, 1, 1)));
	CHECK(!history.Note(Made(998, 1, 1)));
	CHECK(Value(history.For(4000, ANNA, 3)) == 2);
	// The older save played on for a day without the mod: the second one's world was further on by then.
	CHECK(Value(history.For(4000, ANNA, 2)) == 1);
	CHECK(history.For(4000, ANNA, 0.5) == nullptr);
	// A save the history doesn't know yet, loaded late, goes in between.
	CHECK(history.Note(Made(1500, 2, 3)));
	CHECK(Value(history.For(1600, ANNA, 9)) == 3);
	CHECK(Value(history.For(4000, ANNA, 9)) == 2);
	// The same said again of a world less far on is kept: it is what holds for that one.
	CHECK(history.Note(Made(5000, 0.7, 2)));
	CHECK(Value(history.For(6000, ANNA, 0.8)) == 2);
}

TEST("record history: the file comes back whole, and a damaged one tells nothing")
{
	RecordHistory history;
	for (std::uint8_t i = 0; i < 80; ++i) {
		CHECK(history.Note(Made(1000 + 100 * i, i, i)));
	}
	CHECK(history.Size() == RecordHistory::MAX_STATES);
	const auto text = history.Save();
	const auto back = RecordHistory::Load(text);
	REQUIRE(back);
	CHECK(back->Size() == RecordHistory::MAX_STATES);
	CHECK(Value(back->For(90000, ANNA, 90)) == 79);
	CHECK(back->For(90000, ANNA, 90)->plugins == std::vector<std::string>{ "Fallout4.esm" });
	CHECK(back->Save() == text);
	CHECK(!RecordHistory::Load(""));
	CHECK(!RecordHistory::Load(text + "x"));
	for (std::size_t i = 0; i < text.size(); ++i) {
		CHECK(!RecordHistory::Load(std::string_view{ text }.substr(0, i)));
	}
	// Every byte damaged in turn: read or not, never past its end.
	for (std::size_t i = 0; i < 400; ++i) {
		auto broken = text;
		broken[i] = static_cast<char>(0xFF);
		(void)RecordHistory::Load(broken);
	}
	RecordHistory big;
	CHECK(big.Note(Made(1, 1, 1)));
	CHECK(big.Note({ 2, ANNA, 1, {}, { { 'CONT', 1, std::vector<std::uint8_t>(RecordHistory::MAX_BYTES + 1) } } }));
	CHECK(big.Size() == 1);  // the last one is kept whatever its length
	CHECK(big.For(3, ANNA, 1)->records.front().type == 'CONT');
}
