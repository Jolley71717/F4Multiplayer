// The two messages that say what numbers for weapons and armor stand for: a game's own (Protocol::GearNames) and the session's
// (Protocol::GearNumbers). Their translation is in FormTranslateTests.cpp, the table itself in GearTableTests.cpp.

#include "Test.h"

#include "Protocol.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace
{
	using Protocol::DecodeGearNames;
	using Protocol::DecodeGearNumbers;
	using Protocol::Encode;
	using Protocol::FIRST_GEAR_NUMBER;
	using Protocol::GearEntry;
	using Protocol::GearNames;
	using Protocol::GearNumbers;
	using Protocol::MAX_GEAR_NUMBERS;
	using Protocol::MAX_GEAR_PER_PACKET;

	constexpr std::uint32_t LAST_OWN = static_cast<std::uint32_t>(MAX_GEAR_NUMBERS);
	constexpr std::uint32_t LAST_NUMBER = FIRST_GEAR_NUMBER + LAST_OWN - 1;
	constexpr std::size_t   STEAM_LIMIT = 512 * 1024;  // one message (src/steam/SteamTransport.cpp), the least any link takes

	GearEntry Plain()
	{
		GearEntry entry;
		entry.base = 0x0000'4822;
		return entry;
	}

	// As large as an entry gets.
	GearEntry Largest()
	{
		GearEntry entry;
		entry.base = 0xFEFF'FFFF;
		for (std::size_t i = 0; i < Protocol::MAX_ITEM_MODS; ++i) {
			entry.mods.push_back({ static_cast<std::uint32_t>(0x0001'0000 + i), static_cast<std::uint8_t>(i), 255 });
		}
		entry.templateIndex = 0x1234;
		entry.name.assign(Protocol::MAX_ITEM_NAME_LENGTH, 'x');
		entry.percent = 100;
		return entry;
	}

	// Each entry a decoder refuses, one rule broken in each. (The writer cuts a name or a list of mods that is too long: a packet
	// with one is written by hand below.)
	std::vector<GearEntry> Broken()
	{
		std::vector<GearEntry> out(7, Largest());
		out[0].base = 0;
		out[1].base = 0xFF00'0801;
		out[2].mods[5].mod = 0;
		out[3].mods[5].mod = 0xFF00'0801;
		out[4].percent = -2;
		out[5].percent = 101;
		out[6].percent = 256;  // would be 0 in one byte
		return out;
	}

	bool NamesTake(std::uint32_t a_first, std::vector<GearEntry> a_entries)
	{
		return DecodeGearNames(Encode(GearNames{ a_first, std::move(a_entries) })).has_value();
	}

	bool NumbersTake(std::vector<GearNumbers::Numbered> a_entries)
	{
		return DecodeGearNumbers(Encode(GearNumbers{ std::move(a_entries) })).has_value();
	}

	// Cut anywhere, or with a byte too many.
	template <class Decode>
	bool RefusesOtherLengths(std::vector<std::uint8_t> a_packet, Decode a_decode)
	{
		for (std::size_t length = 0; length < a_packet.size(); ++length) {
			if (a_decode(std::span{ a_packet }.first(length))) {
				return false;
			}
		}
		a_packet.push_back(0);
		return !a_decode(a_packet);
	}

	// One entry with a_mods mods and a name a_name bytes long, as WriteGear lays it out but with nothing cut.
	void WriteByHand(Protocol::Writer& a_writer, std::size_t a_mods, std::size_t a_name)
	{
		a_writer.U32(0x0000'4822);
		a_writer.U16(0xFFFF);
		a_writer.U8(static_cast<std::uint8_t>(a_mods));
		for (std::size_t i = 0; i < a_mods; ++i) {
			a_writer.U32(0x0001'0001);
			a_writer.U16(0);
		}
		a_writer.U16(100);
		a_writer.Str(std::string(a_name, 'x'), 255);
	}

	bool NamesTakeByHand(std::size_t a_count, std::size_t a_mods, std::size_t a_name)
	{
		Protocol::Writer w{ Protocol::MessageType::kNameGear };
		w.U32(1);
		w.U8(static_cast<std::uint8_t>(a_count));
		for (std::size_t i = 0; i < a_count; ++i) {
			WriteByHand(w, a_mods, a_name);
		}
		return DecodeGearNames(w.Data()).has_value();
	}

	bool NumbersTakeByHand(std::size_t a_count, std::size_t a_mods, std::size_t a_name)
	{
		Protocol::Writer w{ Protocol::MessageType::kGearTable };
		w.U8(static_cast<std::uint8_t>(a_count));
		for (std::size_t i = 0; i < a_count; ++i) {
			w.U32(FIRST_GEAR_NUMBER + static_cast<std::uint32_t>(i));
			WriteByHand(w, a_mods, a_name);
		}
		return DecodeGearNumbers(w.Data()).has_value();
	}
}

TEST("gear wire: the smallest packet of each goes round")
{
	const GearNames blank{ 1, { GearEntry{} } };
	CHECK(DecodeGearNames(Encode(blank)) == blank);
	const GearNumbers one{ { { FIRST_GEAR_NUMBER, Plain() } } };
	CHECK(DecodeGearNumbers(Encode(one)) == one);
}

TEST("gear wire: the largest packet of each goes round, well inside what a link takes at once")
{
	const GearNames names{ LAST_OWN - static_cast<std::uint32_t>(MAX_GEAR_PER_PACKET) + 1, std::vector<GearEntry>(MAX_GEAR_PER_PACKET, Largest()) };
	const auto      named = Encode(names);
	CHECK(DecodeGearNames(named) == names);
	CHECK(named.size() == 21'128);
	CHECK(named.size() * 20 < STEAM_LIMIT);

	GearNumbers numbers;
	for (std::size_t i = 0; i < MAX_GEAR_PER_PACKET; ++i) {
		numbers.entries.push_back({ LAST_NUMBER - static_cast<std::uint32_t>(MAX_GEAR_PER_PACKET - 1 - i), Largest() });
	}
	const auto numbered = Encode(numbers);
	CHECK(DecodeGearNumbers(numbered) == numbers);
	CHECK(numbered.size() == 21'380);
	CHECK(numbered.size() * 20 < STEAM_LIMIT);
}

TEST("gear wire: a cut packet and one with a byte too many are refused")
{
	CHECK(RefusesOtherLengths(Encode(GearNames{ 1, { Plain(), GearEntry{}, Largest() } }), DecodeGearNames));
	CHECK(RefusesOtherLengths(Encode(GearNumbers{ { { FIRST_GEAR_NUMBER, Plain() }, { LAST_NUMBER, Largest() } } }), DecodeGearNumbers));
}

TEST("gear wire: a game's own numbers begin at 1")
{
	CHECK(NamesTake(1, { Plain() }));
	CHECK(!NamesTake(0, { Plain() }));
	CHECK(!NamesTake(0, { Plain(), Plain() }));
}

TEST("gear wire: a game's own numbers end where the table does")
{
	CHECK(NamesTake(LAST_OWN, { Plain() }));
	CHECK(NamesTake(LAST_OWN - 1, { Plain(), Plain() }));
	CHECK(!NamesTake(LAST_OWN, { Plain(), Plain() }));
	CHECK(!NamesTake(LAST_OWN + 1, { Plain() }));
	CHECK(!NamesTake(0xFFFF'FFFF, { Plain(), Plain() }));  // the sum runs over
}

TEST("gear wire: a packet with no entry is refused")
{
	CHECK(!NamesTake(1, {}));
	CHECK(!NumbersTake({}));
}

TEST("gear wire: more entries than one packet holds are refused")
{
	CHECK(NamesTakeByHand(MAX_GEAR_PER_PACKET, 0, 0));
	CHECK(!NamesTakeByHand(MAX_GEAR_PER_PACKET + 1, 0, 0));
	CHECK(NumbersTakeByHand(MAX_GEAR_PER_PACKET, 0, 0));
	CHECK(!NumbersTakeByHand(MAX_GEAR_PER_PACKET + 1, 0, 0));
}

TEST("gear wire: an entry that is no gear every game could make is refused")
{
	for (const auto& broken : Broken()) {
		CHECK(!Protocol::IsGearEntry(broken));
		CHECK(!NamesTake(1, { Plain(), broken }));
		CHECK(!NumbersTake({ { FIRST_GEAR_NUMBER, broken } }));
	}
}

TEST("gear wire: too many mods or too long a name is refused")
{
	const auto mods = Protocol::MAX_ITEM_MODS;
	const auto name = Protocol::MAX_ITEM_NAME_LENGTH;
	CHECK(NamesTakeByHand(1, mods, name));
	CHECK(!NamesTakeByHand(1, mods + 1, name));
	CHECK(!NamesTakeByHand(1, mods, name + 1));
	CHECK(NumbersTakeByHand(1, mods, name));
	CHECK(!NumbersTakeByHand(1, mods + 1, name));
	CHECK(!NumbersTakeByHand(1, mods, name + 1));
}

TEST("gear wire: a blank entry is a game's number for nothing, never one of the session's")
{
	CHECK(NamesTake(1, { Plain(), GearEntry{}, Plain() }));
	CHECK(!NumbersTake({ { FIRST_GEAR_NUMBER, GearEntry{} } }));
	// blank is exactly that: no base, but something of an item, is neither
	GearEntry named;
	named.name = "Old Faithful";
	CHECK(!NamesTake(1, { named }));
	GearEntry templated;
	templated.templateIndex = 0;
	CHECK(!NamesTake(1, { templated }));
}

TEST("gear wire: the session's numbers are the table's")
{
	CHECK(NumbersTake({ { FIRST_GEAR_NUMBER, Plain() }, { LAST_NUMBER, Plain() } }));
	CHECK(!NumbersTake({ { 0, Plain() } }));
	CHECK(!NumbersTake({ { 1, Plain() } }));
	CHECK(!NumbersTake({ { FIRST_GEAR_NUMBER - 1, Plain() } }));
	CHECK(!NumbersTake({ { LAST_NUMBER + 1, Plain() } }));
}

TEST("gear wire: the session's numbers ascend, each once")
{
	CHECK(NumbersTake({ { FIRST_GEAR_NUMBER + 1, Plain() }, { FIRST_GEAR_NUMBER + 5, Plain() } }));
	CHECK(!NumbersTake({ { FIRST_GEAR_NUMBER + 5, Plain() }, { FIRST_GEAR_NUMBER + 1, Plain() } }));
	CHECK(!NumbersTake({ { FIRST_GEAR_NUMBER + 5, Plain() }, { FIRST_GEAR_NUMBER + 5, Plain() } }));
}

TEST("gear wire: a name too long is cut at a whole character")
{
	auto gun = Plain();
	gun.name = std::string(Protocol::MAX_ITEM_NAME_LENGTH - 1, 'x') + "\xD0\x9D";
	const auto back = DecodeGearNames(Encode(GearNames{ 1, { gun } }));
	REQUIRE(back);
	CHECK(back->entries[0].name == std::string(Protocol::MAX_ITEM_NAME_LENGTH - 1, 'x'));
}
