#include "SourceTree.h"
#include "Test.h"
#include "game/SaveTable.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// The table of what the mod keeps in a save (game/SaveTable.h), with a co-save of ours in F4SE's place, and the rows
// themselves (src/SaveRecords.cpp) as they are written.
namespace
{
	using SaveTable::Bytes;
	using SaveTable::Row;
	using SaveTable::Saved;
	using SaveTable::Say;
	using SaveTable::ToOurs;

	constexpr std::uint32_t Tag(std::string_view a_letters)
	{
		std::uint32_t tag = 0;
		for (const auto letter : a_letters) {
			tag = tag << 8 | static_cast<std::uint8_t>(letter);
		}
		return tag;
	}
	constexpr std::uint32_t ONE = Tag("ONE_"), TWO = Tag("TWO_"), NEWER = Tag("NEW_");

	struct Record
	{
		std::uint32_t tag = 0;
		std::uint32_t version = 0;
		Bytes         bytes;
		std::uint32_t length = 0;  // as the save says it: more than the bytes in one cut short
	};

	// F4SE's co-save, as SaveTable uses it.
	struct File
	{
		mutable std::vector<Record> records;
		mutable std::size_t         at = 0;
		bool                        full = false;  // takes nothing more

		bool OpenRecord(std::uint32_t a_tag, std::uint32_t a_version) const
		{
			if (!full) {
				records.push_back({ a_tag, a_version, {}, 0 });
			}
			return !full;
		}
		bool WriteRecordData(const void* a_bytes, std::uint32_t a_length) const
		{
			const auto from = static_cast<const std::uint8_t*>(a_bytes);
			records.back().bytes.assign(from, from + a_length);
			records.back().length = a_length;
			return true;
		}
		bool GetNextRecordInfo(std::uint32_t& a_tag, std::uint32_t& a_version, std::uint32_t& a_length) const
		{
			if (at >= records.size()) {
				return false;
			}
			const auto& record = records[at++];
			a_tag = record.tag;
			a_version = record.version;
			a_length = record.length;
			return true;
		}
		std::uint32_t ReadRecordData(void* a_to, std::uint32_t a_length) const
		{
			const auto& bytes = records[at - 1].bytes;
			const auto  got = (std::min)(a_length, static_cast<std::uint32_t>(bytes.size()));
			if (got != 0) {
				std::memcpy(a_to, bytes.data(), got);
			}
			return got;
		}
		// A load order one place up: a plugin's form 01xxxxxx is 02xxxxxx here.
		std::optional<std::uint32_t> ResolveFormID(std::uint32_t a_id) const { return a_id + 0x01000000; }
	};

	// Two parts of a mod: what each has now, and what was done to it.
	Bytes         one, two;
	std::uint32_t oneRead = 0, idRead = 0;
	int           oneReverts = 0, twoReverts = 0, oneUnread = 0;
	bool          oneThrows = false;

	void OneRevert()
	{
		++oneReverts;
		one.clear();
	}

	void TwoRevert()
	{
		++twoReverts;
		two.clear();
	}

	const std::array ROWS{
		Row{ .tag = ONE, .name = "the first", .oldest = 2, .newest = 3, .longest = 4, .kept = true,
			.save = [] {
				if (oneThrows) {
					throw std::runtime_error("no room");
				}
				return Saved{ .bytes = one, .version = 2 };
			},
			.load = [](std::uint32_t a_version, const Bytes& a_bytes, const ToOurs& a_toOurs) {
				if (oneThrows) {
					throw std::runtime_error("bad bytes");
				}
				one = a_bytes;
				oneRead = a_version;
				idRead = a_toOurs(0x01000800).value_or(0);
			},
			.revert = &OneRevert,
			.unread = [] { ++oneUnread; } },
		Row{ .tag = TWO, .name = "the second", .oldest = 1, .newest = 1, .shortest = 2, .longest = 2,
			.save = [] { return Saved{ .bytes = two }; },
			.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs&) { two = a_bytes; },
			.revert = &TwoRevert },
	};

	std::vector<Record> kept;  // told to be kept outside the save

	void Keep(std::uint32_t a_tag, std::uint32_t a_version, const Bytes& a_bytes)
	{
		kept.push_back({ a_tag, a_version, a_bytes, static_cast<std::uint32_t>(a_bytes.size()) });
	}

	std::vector<std::string> said;

	void Log(Say a_say, const std::string& a_line) { said.push_back((a_say == Say::kError ? "error " : "warn ") + a_line); }

	bool Said(std::string_view a_text)
	{
		return std::ranges::any_of(said, [&](const std::string& a_line) { return a_line.contains(a_text); });
	}

	void Fresh(Bytes a_one = {}, Bytes a_two = {})
	{
		one = std::move(a_one);
		two = std::move(a_two);
		oneRead = idRead = 0;
		oneReverts = twoReverts = oneUnread = 0;
		oneThrows = false;
		said.clear();
		kept.clear();
	}
}

TEST("save table: what each part keeps is written, forgotten before the load, and read back")
{
	Fresh({ 1, 2, 3 }, { 8, 9 });
	File file;
	SaveTable::Save(ROWS, file, Log, Keep);
	REQUIRE(file.records.size() == 2);
	CHECK(file.records[0].tag == ONE);
	CHECK(file.records[0].version == 2);  // the version its part wrote
	CHECK(file.records[1].version == 1);  // the row's newest
	SaveTable::Revert(ROWS, Log);
	CHECK(one.empty() && two.empty());
	SaveTable::Load(ROWS, file, Log, Keep);
	CHECK(one == (Bytes{ 1, 2, 3 }));
	CHECK(two == (Bytes{ 8, 9 }));
	CHECK(oneRead == 2);
	CHECK(idRead == 0x02000800);  // the save's load order is not ours
	CHECK(oneUnread == 0);
	CHECK(said.empty());
}

TEST("save table: a part with nothing to keep writes no record")
{
	Fresh({}, { 8, 9 });
	File file;
	SaveTable::Save(ROWS, file, Log, Keep);
	REQUIRE(file.records.size() == 1);
	CHECK(file.records[0].tag == TWO);
	CHECK(said.empty());
}

TEST("save table: a record that can't be read is said, told to its part, and costs no other")
{
	const std::vector<Record> bad{
		{ ONE, 4, { 1 }, 1 },              // from a newer version of the mod
		{ ONE, 1, { 1 }, 1 },              // from one too old
		{ ONE, 2, { 1, 2, 3, 4, 5 }, 5 },  // too long
		{ ONE, 2, { 1 }, 3 },              // cut short
	};
	for (const auto& record : bad) {
		Fresh();
		File file;
		file.records = { record, { TWO, 1, { 8, 9 }, 2 } };
		SaveTable::Load(ROWS, file, Log, Keep);
		CHECK(one.empty());
		CHECK(oneUnread == 1);
		CHECK(two == (Bytes{ 8, 9 }));
		CHECK(said.size() == 1);
		CHECK(Said("warn loading the first (ONE_)"));
	}
	// A part with no answer to that: as if the save had none. Too short for it, here.
	Fresh();
	File file;
	file.records = { { TWO, 1, { 8 }, 1 }, { NEWER, 1, { 1 }, 1 }, { ONE, 3, { 7 }, 1 } };
	SaveTable::Load(ROWS, file, Log, Keep);
	CHECK(two.empty());
	CHECK(one == (Bytes{ 7 }));
	CHECK(Said("the second (TWO_)"));
	CHECK(Said("knows no record NEW_"));  // a save of a newer version
}

TEST("save table: a part that throws is said, and the others are saved and loaded")
{
	Fresh({ 1 }, { 8, 9 });
	oneThrows = true;
	File file;
	SaveTable::Save(ROWS, file, Log, Keep);
	// The first is a kept row: a record with no bytes says that it had something to say.
	REQUIRE(file.records.size() == 2);
	CHECK(file.records[0].tag == ONE && file.records[0].bytes.empty());
	CHECK(file.records[1].tag == TWO);
	CHECK(Said("error saving the first (ONE_): no room"));
	REQUIRE(kept.size() == 1);
	CHECK(kept[0].tag == ONE && kept[0].bytes.empty());

	Fresh();
	SaveTable::Load(ROWS, file, Log, Keep);
	CHECK(one.empty());
	CHECK(oneUnread == 1);
	CHECK(two == (Bytes{ 8, 9 }));
	CHECK(Said("warn loading the first (ONE_): it could not be written"));

	Fresh();
	oneThrows = true;
	file.records = { { ONE, 2, { 1 }, 1 }, { TWO, 1, { 8, 9 }, 2 } };
	file.at = 0;
	SaveTable::Load(ROWS, file, Log, Keep);
	CHECK(two == (Bytes{ 8, 9 }));
	CHECK(Said("error loading the first (ONE_): bad bytes"));
	CHECK(oneUnread == 1);
}

TEST("save table: a throw as a record is kept outside the save costs the save nothing")
{
	Fresh({ 1, 2, 3 }, { 8, 9 });
	File file;
	SaveTable::Save(ROWS, file, Log, [](std::uint32_t, std::uint32_t, const Bytes&) { throw std::runtime_error("no room"); });
	REQUIRE(file.records.size() == 2);
	CHECK(file.records[0].bytes == (Bytes{ 1, 2, 3 }));
	CHECK(file.records[1].bytes == (Bytes{ 8, 9 }));
	CHECK(Said("error keeping the first (ONE_): no room"));
}

TEST("save table: a save that takes no record, and one no load would read, are errors in the log")
{
	Fresh({ 1 });
	File file;
	file.full = true;
	SaveTable::Save(ROWS, file, Log, Keep);
	CHECK(Said("error saving the first (ONE_): F4SE did not take it"));

	Fresh({ 1, 2, 3, 4, 5 });
	File open;
	SaveTable::Save(ROWS, open, Log, Keep);
	CHECK(open.records.size() == 1);
	CHECK(Said("error saving the first (ONE_): version 2 with 5 bytes"));
}

TEST("save table: a kept row's records are told as they are written and read, and put back as if the save held them")
{
	Fresh({ 1, 2, 3 }, { 8, 9 });
	File file;
	SaveTable::Save(ROWS, file, Log, Keep);
	REQUIRE(kept.size() == 1);  // the second row is not kept
	CHECK(kept[0].tag == ONE && kept[0].version == 2 && kept[0].bytes == (Bytes{ 1, 2, 3 }));

	Fresh();
	SaveTable::Load(ROWS, file, Log, Keep);
	REQUIRE(kept.size() == 1);
	CHECK(kept[0].tag == ONE && kept[0].version == 2 && kept[0].bytes == (Bytes{ 1, 2, 3 }));

	Fresh();
	const auto up = [](std::uint32_t a_id) { return std::optional{ a_id + 0x02000000 }; };
	SaveTable::PutBack(ROWS, ONE, 2, { 1, 2, 3 }, up, Log);
	SaveTable::PutBack(ROWS, TWO, 1, { 8, 9 }, up, Log);
	SaveTable::PutBack(ROWS, NEWER, 1, { 1 }, up, Log);
	CHECK(one == (Bytes{ 1, 2, 3 }));
	CHECK(idRead == 0x03000800);
	CHECK(two.empty());
	CHECK(said.empty());
	CHECK(oneUnread == 0);
	SaveTable::PutBack(ROWS, ONE, 4, { 1 }, up, Log);
	CHECK(oneUnread == 1);
}

TEST("save table: a kept record the save has and that can't be read still says the save was made with the mod")
{
	Fresh();
	File file;
	file.records = { { ONE, 4, { 1 }, 1 } };
	SaveTable::Load(ROWS, file, Log, Keep);
	REQUIRE(kept.size() == 1);
	CHECK(kept[0].tag == ONE);

	Fresh();
	file.records = { { ONE, 2, { 1 }, 3 } };  // cut short: nothing of it is taken for whole
	file.at = 0;
	SaveTable::Load(ROWS, file, Log, Keep);
	REQUIRE(kept.size() == 1);
	CHECK(kept[0].bytes.empty());
}

TEST("save table: two records of one part are forgotten with one call")
{
	Fresh();
	const std::array rows{ ROWS[0], ROWS[1], ROWS[1] };
	SaveTable::Revert(rows, Log);
	CHECK(oneReverts == 1);
	CHECK(twoReverts == 1);
}

TEST("save table: a row that lacks a part, or has another's tag, doesn't pass")
{
	CHECK(SaveTable::Whole(ROWS));
	const auto without = [](auto a_change) {
		auto rows = ROWS;
		a_change(rows[1]);
		return !SaveTable::Whole(rows);
	};
	CHECK(without([](Row& a_row) { a_row.save = nullptr; }));
	CHECK(without([](Row& a_row) { a_row.load = nullptr; }));
	CHECK(without([](Row& a_row) { a_row.revert = nullptr; }));
	CHECK(without([](Row& a_row) { a_row.oldest = 2; }));
	CHECK(without([](Row& a_row) { a_row.longest = 1; }));
	CHECK(without([](Row& a_row) { a_row.name = {}; }));
	CHECK(without([](Row& a_row) { a_row.tag = ONE; }));
	CHECK(!without([](Row&) {}));
}

// Players' saves hold these. A row that goes, or a tag that changes, loses what they kept: only add here.
TEST("save table: every record players' saves may hold is still read, and nothing else writes to the co-save")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto rows = SourceTree::Read(*root / "src" / "SaveRecords.cpp");
	const std::array tags{ "KEPT", "CONT", "DROP", "CHAR", "RADI", "STOR", "STSH", "LOAN", "SUIT", "SUTM", "LOOK", "RSRC", "WSCP", "GHST", "VNDR", "QRWD", "STRY", "STRW", "ALIP", "BODY", "BACK",
		"WTHR", "SHAR", "STGR", "RAID" };
	std::size_t written = 0;
	for (std::size_t at = rows.find("Row{ .tag = '"); at != std::string::npos; at = rows.find("Row{ .tag = '", at + 1)) {
		++written;
	}
	CHECK(written == tags.size());
	for (const std::string tag : tags) {
		CHECK(rows.contains("Row{ .tag = '" + tag + "'"));
	}
	// The items shared between players: a save made without the mod has these put back, or they are had twice. And a raid's dead, or
	// they would die in the others' saves too.
	std::size_t keptRows = 0;
	for (const std::string tag : { "CONT", "DROP", "CHAR", "STOR", "STSH", "QRWD", "SHAR", "STGR", "RAID" }) {
		const auto at = rows.find("Row{ .tag = '" + tag + "'");
		CHECK(at != std::string::npos && rows.find(".kept = true", at) < rows.find('\n', at));
	}
	for (std::size_t at = rows.find(".kept = true"); at != std::string::npos; at = rows.find(".kept = true", at + 1)) {
		++keptRows;
	}
	CHECK(keptRows == 9);
	// A record whose ids stay the save's own names another form once the load order changes: these hold none that can.
	std::size_t unresolved = 0;
	for (std::size_t at = rows.find("const ToOurs&)"); at != std::string::npos; at = rows.find("const ToOurs&)", at + 1)) {
		++unresolved;
	}
	CHECK(unresolved == 6);  // DROP, CHAR, LOOK, QRWD, BACK, SHAR

	for (const auto& entry : std::filesystem::recursive_directory_iterator(*root / "src")) {
		const auto name = entry.path().filename().string();
		if (!entry.is_regular_file() || (entry.path().extension() != ".cpp" && entry.path().extension() != ".h") || name == "SaveTable.h") {
			continue;
		}
		const auto code = SourceTree::CodeOnly(SourceTree::Read(entry.path()));
		if (code.contains("OpenRecord(") || code.contains("GetNextRecordInfo(")) {
			std::printf("%s uses the co-save itself: give it a row in SaveRecords.cpp\n", name.c_str());
			CHECK(false);
		}
	}
}
