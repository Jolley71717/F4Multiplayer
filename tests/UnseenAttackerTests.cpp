// Why an NPC that hits our stand-in is not to be seen here, as the log says it (game/UnseenAttacker.h).

#include "Test.h"

#include "game/UnseenAttacker.h"

#include <limits>
#include <string>

using UnseenAttacker::Facts;
using UnseenAttacker::Of;
using UnseenAttacker::Text;
using UnseenAttacker::Why;
using State = PlayerHits::Attacker;
using Book = SpawnBook::Theirs::Why;

namespace
{
	constexpr std::uint32_t SPAWN = 0xFF001234;  // a spawn id
	constexpr std::uint32_t PLACED = 0x0001F001;  // a plugin's reference

	bool Has(const std::string& a_text, std::string_view a_part) { return a_text.find(a_part) != std::string::npos; }
}

TEST("unseen attacker: one of a plugin our game lacks is told by the plugin's name")
{
	const Facts spawn{ .attacker = SPAWN, .lacked = "Raiders.esp" };
	CHECK(Of(spawn) == Why::kNoPlugin);
	CHECK(Has(Text(spawn), "Raiders.esp"));
	const Facts placed{ .attacker = 0x0A001234, .state = State::kUnnamed, .lacked = "Raiders.esp" };
	CHECK(Of(placed) == Why::kNoPlugin);
	CHECK(Has(Text(placed), "Raiders.esp"));
	CHECK(Of({ .state = State::kUnnamed }) == Why::kNoPlugin);  // nothing known of it at all
}

TEST("unseen attacker: a shared one without a copy is told by what keeps it from one")
{
	const auto of = [](Book a_why) { return Of({ .attacker = SPAWN, .copy = { a_why, 7000.0f } }); };
	CHECK(of(Book::kFarFromUs) == Why::kTooFar);
	CHECK(of(Book::kPlace) == Why::kWaits);
	CHECK(of(Book::kRollWait) == Why::kWaits);
	CHECK(of(Book::kRetryWait) == Why::kWaits);
	CHECK(of(Book::kTwinHeld) == Why::kTwin);
	CHECK(of(Book::kHasCopy) == Why::kNoBody);
	CHECK(of(Book::kOwnerFar) == Why::kNotPlaced);
	CHECK(of(Book::kBaseNotOk) == Why::kNotPlaced);
	CHECK(Has(Text({ .attacker = SPAWN, .copy = { Book::kFarFromUs, 7000.0f } }), "7000 units"));
	CHECK(Has(Text({ .attacker = SPAWN, .copy = { Book::kFarFromUs, std::numeric_limits<float>::quiet_NaN() } }), "another place"));
	CHECK(Has(Text({ .attacker = SPAWN, .copy = { Book::kOwnerFar, 100.0f } }), SpawnBook::Theirs::WhyName(Book::kOwnerFar)));
}

TEST("unseen attacker: one no game told ours of is not one our game has not loaded")
{
	CHECK(Of({ .attacker = SPAWN }) == Why::kNeverTold);
	CHECK(Of({ .attacker = PLACED }) == Why::kNotLoaded);
}

TEST("unseen attacker: one that is here, but not to be seen, is told as before")
{
	for (const auto state : { State::kDead, State::kElsewhere, State::kFar }) {
		const Facts facts{ .attacker = SPAWN, .state = state, .copy = { Book::kHasCopy, 100.0f } };
		CHECK(Of(facts) == Why::kSeenWrong);
		CHECK(Text(facts) == PlayerHits::Name(state));
	}
}

TEST("unseen attacker: a line for each NPC and reason once, and no more than forty")
{
	UnseenAttacker::Said said;
	CHECK(said.First(SPAWN, Why::kTooFar));
	CHECK(!said.First(SPAWN, Why::kTooFar));
	CHECK(said.First(SPAWN, Why::kTwin));
	CHECK(said.First(SPAWN + 1, Why::kTooFar));
	int more = 0;
	for (std::uint32_t i = 2; i < 100; ++i) {
		more += said.First(SPAWN + i, Why::kTooFar);
	}
	CHECK(more == 37);
}

TEST("unseen attacker: a spawn our game could not read is known by its id until another has it")
{
	UnseenAttacker::Lacked lacked;
	CHECK(lacked.PluginOf(SPAWN).empty());
	lacked.Dropped(SPAWN, "Raiders.esp");
	CHECK(lacked.PluginOf(SPAWN) == "Raiders.esp");
	CHECK(lacked.PluginOf(SPAWN + 1).empty());
	lacked.Forget(SPAWN);
	CHECK(lacked.PluginOf(SPAWN).empty());
	for (std::uint32_t i = 0; i < 2 * UnseenAttacker::Lacked::MOST; ++i) {
		lacked.Dropped(SPAWN + i, "Raiders.esp");
	}
	CHECK(!lacked.PluginOf(SPAWN + 2 * static_cast<std::uint32_t>(UnseenAttacker::Lacked::MOST) - 1).empty());  // the newest stays
	lacked.Clear();
	CHECK(lacked.PluginOf(SPAWN + 1).empty());
}
