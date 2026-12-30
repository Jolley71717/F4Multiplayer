#include "Test.h"

#include "DropStore.h"
#include "game/CharacterBinding.h"
#include "game/DropBook.h"
#include "game/RecordHistory.h"

#include <cstdint>
#include <cstring>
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

	// The key a load gives the world: a_saved 0, the save has none.
	std::uint64_t KeyOf(std::uint64_t a_saved)
	{
		CharacterBinding::World world;
		world.Revert();
		if (a_saved != 0) {
			std::vector<std::uint8_t> bytes(sizeof(a_saved));
			std::memcpy(bytes.data(), &a_saved, sizeof(a_saved));
			world.Loaded(bytes);
		}
		CHECK(world.HasSaved() == (a_saved != 0));
		world.Started(false, CHARACTER, 99);
		return world.Key(7);
	}

	Protocol::DropRecord ForServer(DropBook::Record a_record, std::uint64_t a_key)
	{
		a_record.Bind(SESSION);
		auto out = a_record.ForServer();
		out.character = a_key;
		return out;
	}

	std::vector<std::uint8_t> Bytes(std::uint8_t a_value) { return { a_value, a_value }; }
}

TEST("record history: a save made with the mod switched off loses nothing the player gave and doubles nothing they took")
{
	const auto key = KeyOf(0);
	REQUIRE(KeyOf(key) == key);  // the same world with the mod's record and without
	for (const bool kept : { false, true }) {
		DropStore store;
		store.SetCharacter(ALICE, key);
		const auto given = Laid(store, ALICE, Gun(11));
		const auto bobs = Laid(store, BOB, Gun(21));
		REQUIRE(store.Take(ALICE, bobs));

		DropBook::Record record;
		record.Bind(SESSION);
		record.Made(11);
		record.Took(bobs);
		RecordHistory history;
		REQUIRE(history.Note(1000, record.Save()));

		// Played on without the mod, saved at 5000, and the mod is back.
		DropBook::Record loaded;
		CHECK(loaded.Bare());
		if (kept) {
			const auto file = RecordHistory::Load(history.Save());
			REQUIRE(file);
			const auto bytes = file->At(5000);
			REQUIRE(bytes);
			auto was = DropBook::Record::Load(*bytes);
			REQUIRE(was);
			CHECK(!was->Bare());
			loaded.Replace(std::move(*was));
		}
		const auto out = store.Reconcile(ALICE, ForServer(loaded, KeyOf(0)), SESSION);
		// Without what was kept: the gift is gone from the session and what she took lies there again.
		CHECK(out.withdrawn.size() == (kept ? 0u : 1u));
		CHECK(out.returned.size() == (kept ? 0u : 1u));
		CHECK((store.Find(given) != nullptr) == kept);
		CHECK((store.TakerOf(bobs) == ALICE) == kept);
	}
}

TEST("record history: a save is what the one before it held, and one from before them all holds nothing")
{
	RecordHistory history;
	CHECK(history.At(5000) == nullptr);
	CHECK(history.Note(1000, Bytes(1)));
	CHECK(!history.Note(1500, Bytes(1)));  // nothing new
	CHECK(history.Note(2000, Bytes(2)));
	CHECK(history.Note(3000, Bytes(1)));  // an older save loaded and played on
	CHECK(history.At(1000 - RecordHistory::NEAR - 1) == nullptr);
	REQUIRE(history.At(1000 - RecordHistory::NEAR));  // its own save's file, written a little before
	CHECK(*history.At(1500) == Bytes(1));
	CHECK(*history.At(2500) == Bytes(2));
	CHECK(*history.At(9000) == Bytes(1));
	// The clock was set back: what was said last holds from then on.
	CHECK(history.Note(1500, Bytes(4)));
	CHECK(history.Size() == 2);
	CHECK(*history.At(9000) == Bytes(4));
}

TEST("record history: the file comes back whole, and a damaged one tells nothing")
{
	RecordHistory history;
	for (std::uint8_t i = 0; i < 40; ++i) {
		CHECK(history.Note(1000 + 100 * i, Bytes(i)));
	}
	CHECK(history.Size() == RecordHistory::MAX_STATES);
	const auto text = history.Save();
	const auto back = RecordHistory::Load(text);
	REQUIRE(back);
	CHECK(back->Size() == RecordHistory::MAX_STATES);
	CHECK(*back->At(9000) == Bytes(39));
	CHECK(back->Save() == text);
	CHECK(!RecordHistory::Load(""));
	CHECK(!RecordHistory::Load(text + "x"));
	for (std::size_t i = 0; i < text.size(); ++i) {
		CHECK(!RecordHistory::Load(std::string_view{ text }.substr(0, i)));
	}
	RecordHistory big;
	CHECK(!big.Note(1, std::vector<std::uint8_t>(RecordHistory::MAX_BYTES + 1)));
	CHECK(big.Note(1, std::vector<std::uint8_t>(RecordHistory::MAX_BYTES)));
	CHECK(big.Note(2, Bytes(1)));
	CHECK(big.Size() == 1);
}
