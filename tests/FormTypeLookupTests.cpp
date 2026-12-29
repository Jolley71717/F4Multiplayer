#include "Test.h"

#include "game/FormTypeLookup.h"

#include <array>
#include <optional>
#include <vector>

// The game's signature-to-type lookup (src/game/FormTypeLookup.h), modelled one memory access a step, and two threads
// stepped through every order there is, from every state its two globals can be in.
namespace
{
	using namespace FormTypeLookup;

	constexpr std::array<std::uint8_t, START.size()> GAME{ 0x3B, 0x0D, 0x0A, 0x9A, 0xBD, 0x02, 0x8B, 0xD1, 0x75, 0x07, 0x8B, 0x05, 0xFC, 0x99, 0xBD, 0x02, 0xC3, 0x33, 0xC0 };

	std::uint32_t TypeOf(std::uint32_t a_signature)
	{
		return a_signature == INFO ? INFO_TYPE : CELL_TYPE;
	}

	struct Globals
	{
		std::uint32_t signature = 0;
		std::uint32_t type = 0;
	};

	// One call of the function, as far as it has got.
	struct Call
	{
		enum class At
		{
			kCompare,
			kReadType,
			kWriteType,
			kWriteSignature,
			kDone,
		};
		std::uint32_t signature = 0;
		At            at = At::kCompare;
		std::uint32_t answer = 0;

		void Step(Globals& a_globals, std::uint8_t a_jump)
		{
			switch (at) {
			case At::kCompare:
				at = a_jump == JUMP_ALWAYS || a_globals.signature != signature ? At::kWriteType : At::kReadType;
				break;
			case At::kReadType:
				answer = a_globals.type;
				at = At::kDone;
				break;
			case At::kWriteType:
				answer = TypeOf(signature);  // the table's search, in a register
				a_globals.type = answer;
				at = At::kWriteSignature;
				break;
			case At::kWriteSignature:
				a_globals.signature = signature;
				at = At::kDone;
				break;
			case At::kDone:
				break;
			}
		}
	};

	struct Tally
	{
		std::uint32_t orders = 0;
		std::uint32_t wrong = 0;  // orders in which some answer was another signature's type
	};

	// Every order of the two threads' steps from here, each thread making a_calls calls one after the other.
	void Run(const Globals& a_globals, const std::array<Call, 2>& a_threads, const std::array<int, 2>& a_left, bool a_wrong, std::uint8_t a_jump, Tally& a_tally)
	{
		bool ended = true;
		for (std::size_t i = 0; i < a_threads.size(); ++i) {
			if (a_left[i] == 0) {
				continue;
			}
			ended = false;
			auto globals = a_globals;
			auto threads = a_threads;
			auto left = a_left;
			bool wrong = a_wrong;
			threads[i].Step(globals, a_jump);
			if (threads[i].at == Call::At::kDone) {
				wrong = wrong || threads[i].answer != TypeOf(threads[i].signature);
				threads[i] = Call{ threads[i].signature };
				--left[i];
			}
			Run(globals, threads, left, wrong, a_jump, a_tally);
		}
		if (ended) {
			++a_tally.orders;
			a_tally.wrong += a_wrong ? 1 : 0;
		}
	}

	Tally EveryOrder(std::uint8_t a_jump, const Globals& a_start, int a_calls)
	{
		Tally tally;
		Run(a_start, { Call{ INFO }, Call{ CELL } }, { a_calls, a_calls }, false, a_jump, tally);
		return tally;
	}
}

TEST("form type lookup: as the game has it, some order of two threads gives one the other's type; with the fix none does")
{
	const Globals lastInfo{ INFO, INFO_TYPE };
	const Globals lastCell{ CELL, CELL_TYPE };
	const Globals none{};

	// One lookup each, a dialogue line's just answered: the crash (a line made as a cell).
	CHECK(EveryOrder(JUMP_IF_NEW, lastInfo, 1).wrong > 0);
	CHECK(EveryOrder(JUMP_IF_NEW, lastCell, 1).wrong > 0);
	CHECK(EveryOrder(JUMP_IF_NEW, none, 2).wrong > 0);

	for (const auto& start : { none, lastInfo, lastCell, Globals{ INFO, CELL_TYPE } }) {  // (the last: what the race leaves behind)
		for (const int calls : { 1, 2, 3 }) {
			const auto fixed = EveryOrder(JUMP_ALWAYS, start, calls);
			CHECK(fixed.orders > 0);
			CHECK(fixed.wrong == 0);
		}
	}
}

TEST("form type lookup: one thread alone always gets its own type, before and after the fix")
{
	for (const auto jump : { JUMP_IF_NEW, JUMP_ALWAYS }) {
		Globals globals;
		for (const auto signature : { INFO, INFO, CELL, INFO, CELL, CELL }) {
			Call call{ signature };
			while (call.at != Call::At::kDone) {
				call.Step(globals, jump);
			}
			CHECK(call.answer == TypeOf(signature));
		}
	}
}

TEST("form type lookup: only the game's own function, unpatched, is patched")
{
	CHECK(Matches(GAME));
	CHECK(GAME[JUMP_AT] == JUMP_IF_NEW);
	for (std::size_t i = 0; i < GAME.size(); ++i) {
		auto bytes = GAME;
		bytes[i] ^= 0x01;
		CHECK(Matches(bytes) == (START[i] == ANY));  // the globals' places may be anywhere
	}
	auto patched = GAME;
	patched[JUMP_AT] = JUMP_ALWAYS;
	CHECK(!Matches(patched));
	CHECK(!Matches(std::span{ GAME }.first(GAME.size() - 1)));
}

TEST("form type lookup: the signatures are the file's letters, and the dev race runs only at the main menu with nothing loaded or loading")
{
	CHECK(INFO == 0x4F464E49);
	CHECK(CELL == 0x4C4C4543);
	CHECK(MayRace({ .mainMenu = true }));
	CHECK(!MayRace({}));
	CHECK(!MayRace({ .mainMenu = true, .loadingScreen = true }));
	CHECK(!MayRace({ .mainMenu = true, .inCell = true }));
}
