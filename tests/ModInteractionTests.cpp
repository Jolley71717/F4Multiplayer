#include "ModInteraction.h"
#include "ServerFixture.h"
#include "Test.h"
#include "TogetherBook.h"

#include <limits>
#include <map>
#include <random>
#include <set>
#include <vector>

// Two players' interactions that other mods bring: their names and terms (common/ModInteraction.h), what the server's book
// does with them beyond the rules they share with high fives and hugs (common/TogetherBook.h, TogetherTests.cpp), and their
// way through a real server (kModTogether, kModValues).

using namespace std::chrono_literals;
using namespace TestServer;
using Protocol::ModTerms;
using Protocol::ModTogether;
using Protocol::ModValue;
using Protocol::ModValues;
using Protocol::Together;
using Protocol::TogetherKind;
using Protocol::TogetherWord;
using TogetherBook::Place;
using TogetherBook::Word;

namespace
{
	using Clock = TogetherBook::Clock;
	constexpr std::uint32_t A = 1, B = 2, C = 3;
	constexpr std::uint32_t DRAWN = 0xC0FFEE;

	const ModTerms NONE{};  // an answer or a stop needs none
	const ModTerms ROCK{ .plugin = "Games.esp", .name = "Rock paper scissors", .apart = 400.0f, .seconds = 60 };
	const ModTerms SALSA{ .plugin = "Dances.esl", .name = "Salsa", .apart = 0.0f, .seconds = 0 };

	std::vector<ModValue> One(std::int32_t a_value) { return { a_value }; }

	struct Table
	{
		std::map<std::uint32_t, Place> places{ { A, At(0) }, { B, At(100) }, { C, At(-100) } };
		std::uint32_t                  draws = 0;
		TogetherBook::Book             book{ [this](std::uint32_t a_id) { return places.contains(a_id) ? std::optional{ places.at(a_id) } : std::nullopt; }, [this] { return DRAWN + draws++; } };
		std::vector<Word>              words;
		Clock::time_point              now = Clock::now();
		std::uint32_t                  asks = 0;

		static Place At(float a_x) { return { true, 0, 0x3C, a_x, 0.0f, 0.0f }; }

		void Say(std::uint32_t a_from, TogetherWord a_word, const ModTerms& a_terms = NONE, std::uint32_t a_to = 0, std::uint32_t a_number = 0)
		{
			book.Hear(a_from, ModTogether{ .word = a_word, .terms = a_terms, .playerId = a_to, .number = a_number, .ask = a_word == TogetherWord::kAsk ? ++asks : 0 }, now, words);
		}
		void Say(std::uint32_t a_from, TogetherWord a_word, TogetherKind a_kind, std::uint32_t a_to = 0, std::uint32_t a_number = 0)
		{
			book.Hear(a_from, Together{ a_word, a_kind, a_to, a_number, a_word == TogetherWord::kAsk ? ++asks : 0 }, now, words);
		}
		// What one player (or everyone else: Word::OTHERS) was told of mods' interactions since, which is then forgotten.
		std::vector<ModTogether> Told(std::uint32_t a_to)
		{
			std::vector<ModTogether> out;
			std::erase_if(words, [&](const Word& a_word) {
				if (a_word.to == a_to && a_word.mod) {
					out.push_back(*a_word.mod);
				}
				return a_word.to == a_to && a_word.mod;
			});
			return out;
		}
		void After(Clock::duration a_time)
		{
			now += a_time;
			book.Tick(now, words);
		}
		std::uint32_t Begin(std::uint32_t a_from, std::uint32_t a_to, const ModTerms& a_terms = ROCK)
		{
			words.clear();
			Say(a_from, TogetherWord::kAsk, a_terms, a_to);
			const auto asked = Told(a_to);
			REQUIRE((asked.size() == 1 && asked[0].word == TogetherWord::kAsked));
			Say(a_to, TogetherWord::kYes, NONE, 0, asked[0].number);
			REQUIRE((book.In(a_from) == asked[0].number && book.In(a_to) == asked[0].number));
			words.clear();
			return asked[0].number;
		}
		std::vector<TogetherBook::ValuesFor> Values(std::uint32_t a_from, std::uint32_t a_number, std::uint32_t a_round, std::vector<ModValue> a_values)
		{
			std::vector<TogetherBook::ValuesFor> out;
			book.Values(a_from, { 99, a_number, a_round, std::move(a_values) }, out);  // (whose they are is the server's to say)
			return out;
		}
	};
}

TEST("mod interactions: a mod is a plugin's file name and a short one, both printable, and never a path")
{
	const auto named = [](std::string a_plugin, std::string a_name) { return ModInteraction::Named({ .plugin = std::move(a_plugin), .name = std::move(a_name) }); };
	CHECK(named("Dances.esp", "Salsa"));
	CHECK(named("\xD0\xA2\xD0\xB0\xD0\xBD\xD1\x86\xD1\x8B 2 [EN].esl", "Secret handshake #1"));
	CHECK(named(std::string(260, 'x'), std::string(64, 'x')));
	for (const std::string bad : { "", " a", "a ", "a\nb", "a\x7F", "<b>", "a\xE2\x80\xAE" "b", "a\xFF", "a\xC3" }) {
		CHECK(!named(bad, "Salsa"));
		CHECK(!named("Dances.esp", bad));
	}
	for (const std::string path : { "Data/Dances.esp", "..\\Dances.esp", "C:Dances.esp" }) {
		CHECK(!named(path, "Salsa"));
	}
	CHECK(!named(std::string(261, 'x'), "Salsa"));
	CHECK(!named("Dances.esp", std::string(65, 'x')));

	const auto same = [](const char* a_plugin, const char* a_name) { return ModInteraction::Same(SALSA, { .version = 9, .plugin = a_plugin, .name = a_name, .apart = 80.0f }); };
	CHECK(same("DANCES.ESL", "Salsa"));
	CHECK(!same("Dances.esl", "salsa"));
	CHECK(!same("Dances.esp", "Salsa"));
}

TEST("mod interactions: a mod's distance and duration count within our limits, and ours where it gives none")
{
	const auto within = [](float a_apart, std::uint16_t a_seconds) {
		const auto terms = ModInteraction::Within({ .apart = a_apart, .seconds = a_seconds });
		return std::pair{ terms.apart, terms.seconds };
	};
	CHECK((within(0.0f, 0) == std::pair{ 300.0f, std::uint16_t{ 600 } }));
	CHECK((within(150.0f, 1) == std::pair{ 150.0f, std::uint16_t{ 1 } }));
	CHECK((within(1.0f, 601) == std::pair{ 64.0f, std::uint16_t{ 600 } }));
	CHECK((within(1e9f, 65535) == std::pair{ 1000.0f, std::uint16_t{ 600 } }));
	CHECK(within(-5.0f, 5).first == 300.0f);
	CHECK(within(std::numeric_limits<float>::quiet_NaN(), 5).first == 300.0f);
	CHECK(within(std::numeric_limits<float>::infinity(), 5).first == 1000.0f);
}

TEST("mod interactions: numbers cross as they are, and one that is none, endless, of no kind or too many is refused")
{
	const ModValues good{ 2, 5, 3, { std::int32_t{ -1 }, 0.5f, (std::numeric_limits<std::int32_t>::min)(), -0.0f, 1e38f, std::int32_t{ 0 }, 1.0f, std::int32_t{ 7 } } };
	CHECK(Protocol::DecodeModValues(Protocol::Encode(good)) == good);
	for (const float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity() }) {
		CHECK(!Protocol::DecodeModValues(Protocol::Encode(ModValues{ 2, 5, 0, { std::int32_t{ 1 }, bad } })));
		auto ask = ModTogether{ .word = TogetherWord::kAsk, .terms = ROCK };
		ask.terms.apart = bad;
		CHECK(!Protocol::DecodeModTogether(Protocol::Encode(ask)));
	}
	CHECK(!Protocol::DecodeModValues(Protocol::Encode(ModValues{ 2, 5, 0, {} })));
	const auto raw = [](std::uint8_t a_count, std::uint8_t a_kind) {
		Protocol::Writer w{ MT::kModValues };
		w.U32(2);
		w.U32(5);
		w.U32(0);
		w.U8(a_count);
		for (int i = 0; i < a_count; ++i) {
			w.U8(a_kind);
			w.U32(0);
		}
		return w.Data();
	};
	CHECK(Protocol::DecodeModValues(raw(8, 1)));
	CHECK(!Protocol::DecodeModValues(raw(9, 0)));
	CHECK(!Protocol::DecodeModValues(raw(1, 2)));
	for (const int word : { 0, 13, 255 }) {
		CHECK(!Protocol::DecodeModTogether(Protocol::Encode(ModTogether{ .word = static_cast<TogetherWord>(word) })));
	}
	// The words of a mod's interaction alone are none of a hug's.
	CHECK(!Protocol::DecodeTogether(Protocol::Encode(Together{ TogetherWord::kLacksMod, TogetherKind::kHug, 2, 1, 0 }, MT::kTogether)));
}

TEST("mod interactions: both hear it begin with the same random number and who is first, everyone else only that there is one")
{
	Table t;
	t.Say(A, TogetherWord::kAsk, ROCK, B);
	const auto asked = t.Told(B);
	REQUIRE(asked.size() == 1);
	const auto number = asked[0].number;
	CHECK((asked[0] == ModTogether{ TogetherWord::kAsked, ROCK, A, number, 0, 0, 0 }));
	CHECK(t.words.empty());  // nobody else hears an ask
	t.Say(B, TogetherWord::kYes, NONE, A, number);
	CHECK((t.Told(A) == std::vector{ ModTogether{ TogetherWord::kBegun, ROCK, B, number, 1, A, DRAWN } }));
	CHECK((t.Told(B) == std::vector{ ModTogether{ TogetherWord::kBegun, ROCK, A, number, 0, A, DRAWN } }));
	CHECK((t.Told(Word::OTHERS) == std::vector{ ModTogether{ TogetherWord::kSeenBegun, ROCK, B, number, 0, A, 0 } }));
	CHECK(t.words.empty());
	// One who joins now hears of it, and of no hug.
	t.book.Going(C, t.words);
	CHECK((t.Told(C) == std::vector{ ModTogether{ TogetherWord::kSeenBegun, ROCK, B, number, 0, A, 0 } }));
	t.Say(B, TogetherWord::kStop);
	CHECK((t.Told(A) == std::vector{ ModTogether{ TogetherWord::kOver, ROCK, B, number, 0, 0, 0 } }));
	CHECK((t.Told(B) == std::vector{ ModTogether{ TogetherWord::kOver, ROCK, A, number, 0, 0, 0 } }));
	CHECK((t.Told(Word::OTHERS) == std::vector{ ModTogether{ TogetherWord::kSeenOver, ROCK, B, number, 0, A, 0 } }));
	t.book.Going(C, t.words);
	CHECK(t.words.empty());
	// The next one has a number of its own.
	t.Say(B, TogetherWord::kAsk, ROCK, A);
	t.Say(A, TogetherWord::kYes, NONE, B, t.Told(A).at(0).number);
	const auto again = t.Told(A).at(0);
	CHECK((again.word == TogetherWord::kBegun && again.random == DRAWN + 1 && again.first == B));
}

TEST("mod interactions: a friend's game without the mod says so, which is no refusal of theirs")
{
	Table t;
	t.Say(A, TogetherWord::kAsk, ROCK, B);
	const auto number = t.Told(B).at(0).number;
	t.Say(C, TogetherWord::kLacksMod, NONE, 0, number);  // not theirs to say
	CHECK(t.words.empty());
	t.Say(B, TogetherWord::kLacksMod, NONE, 0, number);
	CHECK((t.Told(A) == std::vector{ ModTogether{ TogetherWord::kLacksMod, ROCK, B, number, 1, 0, 0 } }));
	CHECK(t.Told(B).at(0).word == TogetherWord::kOver);
	CHECK(t.book.Empty());
	// They can be asked for something else at once, as after a no they can't.
	t.Say(A, TogetherWord::kAsk, TogetherKind::kHug, B);
	REQUIRE(t.words.size() == 1);
	CHECK(t.words[0].message.word == TogetherWord::kAsked);
	// It is no answer to a hug, nor is a mod's yes.
	const auto hug = t.words[0].message.number;
	t.words.clear();
	t.Say(B, TogetherWord::kLacksMod, NONE, 0, hug);
	t.Say(B, TogetherWord::kYes, NONE, 0, hug);
	CHECK((t.words.empty() && t.book.In(A) == 0));
	t.Say(B, TogetherWord::kNo, TogetherKind::kHug, 0, hug);
	t.words.clear();
	t.Say(A, TogetherWord::kAsk, ROCK, B);
	CHECK(t.Told(A).at(0).word == TogetherWord::kCant);  // the no to a hug holds for a mod's too
}

TEST("mod interactions: nobody is in one and a hug too, whichever came first")
{
	Table t;
	t.Begin(A, B);
	t.Say(C, TogetherWord::kAsk, TogetherKind::kHug, A);
	t.Say(A, TogetherWord::kAsk, TogetherKind::kHug, C);
	REQUIRE(t.words.size() == 2);
	CHECK((t.words[0].message.word == TogetherWord::kCant && t.words[1].message.word == TogetherWord::kCant));
	Table hug;
	hug.Say(A, TogetherWord::kAsk, TogetherKind::kHug, B);
	hug.Say(B, TogetherWord::kYes, TogetherKind::kHug, A, 1);
	REQUIRE(hug.book.In(A) == 1);
	hug.words.clear();
	hug.Say(C, TogetherWord::kAsk, ROCK, A);
	hug.Say(B, TogetherWord::kAsk, ROCK, C);
	CHECK(hug.Told(C).at(0).word == TogetherWord::kCant);
	CHECK(hug.Told(B).at(0).word == TogetherWord::kCant);
	CHECK(hug.words.empty());
	// An ask of either kind takes the place of the last, and one that begins closes both kinds around it.
	Table asks;
	asks.Say(A, TogetherWord::kAsk, TogetherKind::kHug, B);
	asks.Say(A, TogetherWord::kAsk, ROCK, B);
	asks.Say(B, TogetherWord::kYes, TogetherKind::kHug, A, 1);
	CHECK(asks.book.In(A) == 0);
	asks.Say(C, TogetherWord::kAsk, TogetherKind::kHands, A);
	asks.Say(B, TogetherWord::kYes, NONE, A, 2);
	CHECK(asks.book.In(B) == 2);
	CHECK(std::ranges::any_of(asks.words, [](const Word& a_word) { return a_word.to == C && a_word.message.word == TogetherWord::kCant; }));
}

TEST("mod interactions: two who ask each other for the same begin it, by the first one's terms, for another of the mod's they don't")
{
	Table t;
	t.Say(A, TogetherWord::kAsk, ROCK, B);
	t.words.clear();
	auto theirs = ROCK;
	theirs.plugin = "GAMES.ESP";
	theirs.seconds = 5;
	t.Say(B, TogetherWord::kAsk, theirs, A);
	CHECK((t.Told(A).at(0) == ModTogether{ TogetherWord::kBegun, ROCK, B, 1, 1, A, DRAWN }));
	CHECK((t.Told(B).at(0) == ModTogether{ TogetherWord::kBegun, ROCK, A, 1, 2, A, DRAWN }));
	Table other;
	auto  chess = ROCK;
	chess.name = "Chess";
	other.Say(A, TogetherWord::kAsk, ROCK, B);
	other.Say(B, TogetherWord::kAsk, chess, A);
	CHECK((other.book.In(A) == 0 && other.Told(A).at(0).word == TogetherWord::kAsked));
}

TEST("mod interactions: one without a proper name, or with oneself, can't be")
{
	Table t;
	auto  path = ROCK, nameless = ROCK;
	path.plugin = "a/b.esp";
	nameless.name.clear();
	t.Say(A, TogetherWord::kAsk, path, B);
	t.Say(A, TogetherWord::kAsk, nameless, B);
	t.Say(A, TogetherWord::kAsk, ROCK, A);
	const auto told = t.Told(A);
	CHECK((told.size() == 3 && std::ranges::all_of(told, [](const auto& a_word) { return a_word.word == TogetherWord::kCant; })));
	CHECK((t.words.empty() && t.book.Empty()));
}

TEST("mod interactions: it ends when the mod's own time is up or the two are farther apart than it allows")
{
	Table      t;
	const auto number = t.Begin(A, B);  // 400 apart, 60 s
	t.places[B] = Table::At(400);
	t.After(59999ms);
	CHECK((t.words.empty() && t.book.In(A) == number));
	t.places[B] = Table::At(401);
	t.After(0ms);
	CHECK(t.Told(A).at(0).word == TogetherWord::kOver);
	CHECK(t.Told(Word::OTHERS).at(0).word == TogetherWord::kSeenOver);
	t.places[B] = Table::At(100);
	t.Begin(A, B);
	t.After(60s);
	CHECK(t.Told(B).at(0).word == TogetherWord::kOver);
	// None given: 10 minutes, and 300.
	t.Begin(A, B, SALSA);
	t.places[B] = Table::At(300);
	t.After(599s);
	CHECK(t.words.empty());
	t.After(1s);
	CHECK(t.book.In(A) == 0);
	// One that ends beyond 100 begins no farther off.
	auto close = ROCK;
	close.apart = 100.0f;
	t.places[B] = Table::At(101);
	t.words.clear();
	t.Say(A, TogetherWord::kAsk, close, B);
	CHECK(t.Told(A).at(0).word == TogetherWord::kCant);
	t.places[B] = Table::At(100);
	t.Begin(A, B, close);
	// Whoever goes down, or away, ends it as a hug.
	t.places[A].up = false;
	t.After(16ms);
	CHECK(t.book.In(B) == 0);
	t.places[A].up = true;
	t.Begin(A, B);
	t.book.Away(A, t.words);
	CHECK(t.Told(B).at(0).word == TogetherWord::kOver);
	CHECK(t.Told(Word::OTHERS).at(0).word == TogetherWord::kSeenOver);
}

TEST("mod interactions: what a mod says reaches the friend alone, as its sender's, and only within the one they are in")
{
	Table t;
	CHECK(t.Values(A, 0, 0, One(1)).empty());
	const auto number = t.Begin(A, B);
	const auto out = t.Values(B, number, 0, { std::int32_t{ 4 }, 2.5f });
	REQUIRE(out.size() == 1);
	CHECK((out[0].to == A && out[0].message == ModValues{ B, number, 0, { std::int32_t{ 4 }, 2.5f } }));
	CHECK(t.Values(C, number, 0, One(1)).empty());
	CHECK(t.Values(A, number + 1, 0, One(1)).empty());
	t.Say(A, TogetherWord::kStop);
	CHECK(t.Values(A, number, 0, One(1)).empty());
	const auto next = t.Begin(A, B);
	CHECK(t.Values(A, number, 0, One(1)).empty());  // late, of the last one
	CHECK(t.Values(A, next, 0, One(1)).size() == 1);
	// A hug has no mod to say anything.
	Table hug;
	hug.Say(A, TogetherWord::kAsk, TogetherKind::kHug, B);
	hug.Say(B, TogetherWord::kYes, TogetherKind::kHug, A, 1);
	REQUIRE(hug.book.In(A) == 1);
	CHECK(hug.Values(A, 1, 0, One(1)).empty());
}

TEST("mod interactions: a hidden choice is told to both only once both have made theirs, and the first one said stays")
{
	Table      t;
	const auto number = t.Begin(A, B);
	for (const std::uint32_t round : { 1u, 2u, 3u }) {
		const auto first = round % 2 == 0 ? A : B, second = round % 2 == 0 ? B : A;
		CHECK(t.Values(first, number, round, One(1)).empty());
		CHECK(t.Values(first, number, round, One(2)).empty());         // no second thoughts
		CHECK(t.Values(second, number, round + 1, One(8)).empty());    // nor a round ahead
		CHECK(t.Values(second, number, round - 1, One(9)).size() == (round == 1 ? 1 : 0));  // (round 0: said openly) or one that is told
		CHECK(t.Values(C, number, round, One(3)).empty());
		auto out = t.Values(second, number, round, One(3));
		REQUIRE(out.size() == 2);
		std::ranges::sort(out, {}, &TogetherBook::ValuesFor::to);
		CHECK((out[0].to == A && out[0].message == ModValues{ B, number, round, One(first == B ? 1 : 3) }));
		CHECK((out[1].to == B && out[1].message == ModValues{ A, number, round, One(first == A ? 1 : 3) }));
	}
	// One left open is told to nobody, and the next interaction starts at round 1 with none.
	CHECK(t.Values(A, number, 4, One(1)).empty());
	t.Say(B, TogetherWord::kStop);
	const auto next = t.Begin(B, A);
	CHECK(t.Values(B, next, 1, One(2)).empty());
	CHECK(t.Values(A, next, 1, One(1)).size() == 2);
}

TEST("mod interactions: whatever is said in whatever order, nobody is in two, and everyone else knows of just those there are")
{
	std::size_t begun = 0, told = 0;
	for (unsigned seed = 1; seed <= 1500; ++seed) {
		std::mt19937                                                     random{ seed };
		Table                                                            t;
		std::map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> seen;    // number -> its two
		std::map<std::uint32_t, std::uint32_t>                           inOne;   // player -> number, by what they were told
		std::map<std::pair<std::uint32_t, std::uint32_t>, std::map<std::uint32_t, std::vector<ModValue>>> chose;  // interaction and round -> what each said first
		std::map<std::uint32_t, std::uint32_t> rounds;  // interaction -> the one it is at
		for (int step = 0; step < 200; ++step) {
			const std::uint32_t who = 1 + random() % 3, whom = 1 + random() % 3, number = 1 + random() % 40;
			const auto          word = static_cast<TogetherWord>(1 + random() % 12);
			std::vector<TogetherBook::ValuesFor> out;
			switch (random() % 7) {
			case 0:
				t.places[who].up = random() % 4 != 0;
				t.After(std::chrono::milliseconds(random() % 5000));
				break;
			case 1:
				if (random() % 5 == 0) {
					t.book.Away(who, t.words);
				}
				break;
			case 2:
			case 3:
				t.Say(who, random() % 2 != 0 ? TogetherWord::kAsk : word, random() % 2 != 0 ? ROCK : SALSA, whom, number);
				break;
			case 4:
				t.Say(who, random() % 2 != 0 ? TogetherWord::kAsk : word, TogetherKind::kHug, whom, number);
				break;
			default: {
				const auto    in = t.book.In(who);
				const auto    round = static_cast<std::uint32_t>(random() % 4);
				const auto    value = One(static_cast<std::int32_t>(random() % 3));
				t.book.Values(who, { 0, in, round, value }, out);
				if (in != 0 && round == rounds.try_emplace(in, 1).first->second) {
					chose[{ in, round }].try_emplace(who, value);
				}
				for (const auto& values : out) {
					REQUIRE(values.message.playerId != values.to);
					REQUIRE((inOne.at(values.to) == values.message.number && inOne.at(values.message.playerId) == values.message.number));
					if (values.message.round != 0) {
						REQUIRE(out.size() == 2);
						const auto& said = chose.at({ in, round });
						REQUIRE((said.size() == 2 && values.message.values == said.at(values.message.playerId)));
						++told;
					}
				}
				rounds[in] += out.size() == 2;
				break;
			}
			}
			// Whoever is asked mostly says yes.
			for (std::size_t i = 0; i < t.words.size(); ++i) {
				const auto now = t.words[i];
				if (now.mod && now.mod->word == TogetherWord::kAsked && random() % 3 != 0) {
					t.Say(now.to, TogetherWord::kYes, NONE, 0, now.mod->number);
				} else if (!now.mod && now.message.word == TogetherWord::kAsked && random() % 3 != 0) {
					t.Say(now.to, TogetherWord::kYes, TogetherKind::kHug, 0, now.message.number);
				}
			}
			for (const auto& said : t.words) {
				const auto about = said.mod ? said.mod->word : said.message.word;
				const auto of = said.mod ? said.mod->number : said.message.number;
				if (about == TogetherWord::kBegun) {
					REQUIRE(inOne.try_emplace(said.to, of).second);
					++begun;
				} else if (about == TogetherWord::kOver) {
					if (const auto it = inOne.find(said.to); it != inOne.end() && it->second == of) {
						inOne.erase(it);
					}
				} else if (about == TogetherWord::kSeenBegun) {
					REQUIRE(seen.try_emplace(of, said.mod->first, said.mod->playerId).second);
				} else if (about == TogetherWord::kSeenOver) {
					REQUIRE(seen.erase(of) == 1);
				}
			}
			t.words.clear();
			for (std::uint32_t id = 1; id <= 3; ++id) {
				REQUIRE(t.book.In(id) == (inOne.contains(id) ? inOne.at(id) : 0));
			}
			t.book.Going(9, t.words);
			REQUIRE(t.words.size() == seen.size());
			for (const auto& [of, two] : seen) {
				REQUIRE((inOne.at(two.first) == of && inOne.at(two.second) == of));
			}
			t.words.clear();
		}
	}
	CHECK(begun > 3000);
	CHECK(told > 300);
}

// ---- a real server --------------------------------------------------------------------

namespace
{
	struct Room
	{
		Fixture                         f;
		std::map<PeerId, std::uint32_t> ids;
		std::uint32_t                   sequence = 0;

		Room()
		{
			f.HoldClock();
			for (const PeerId peer : { 1, 2, 3 }) {
				Enter(peer);
			}
			Clear(f, { 1, 2, 3 });
		}
		void Enter(PeerId a_peer)
		{
			ids[a_peer] = JoinAs(f, a_peer, std::format("Player {}", a_peer), 100 + a_peer);
			Stand(a_peer);
			Health(a_peer, 100);
		}
		void Stand(PeerId a_peer, float a_x = 0.0f)
		{
			Protocol::PlayerState state;
			state.sequence = ++sequence;
			state.worldspace = 0x3C;
			state.x = a_x;
			f.fake->Deliver(a_peer, Protocol::Encode(state));
		}
		void Health(PeerId a_peer, std::uint8_t a_health)
		{
			Protocol::PlayerStatus status;
			status.health = a_health;
			status.level = 5;
			f.fake->Deliver(a_peer, Protocol::Encode(status, MT::kReportStatus));
		}
		void Say(PeerId a_from, TogetherWord a_word, const ModTerms& a_terms, PeerId a_to, std::uint32_t a_number = 0)
		{
			f.fake->Deliver(a_from, Protocol::Encode(ModTogether{ .word = a_word, .terms = a_terms, .playerId = ids.at(a_to), .number = a_number }));
		}
		void Values(PeerId a_from, std::uint32_t a_number, std::uint32_t a_round, std::int32_t a_value)
		{
			f.fake->Deliver(a_from, Protocol::Encode(ModValues{ 77, a_number, a_round, One(a_value) }));
		}
		std::vector<ModTogether> Told(PeerId a_peer) { return Decoded(Received(f, a_peer), MT::kModTogether, Protocol::DecodeModTogether); }
		std::vector<ModValues>   Heard(PeerId a_peer) { return Decoded(Received(f, a_peer), MT::kModValues, Protocol::DecodeModValues); }
		std::uint32_t            Begin(PeerId a_from, PeerId a_to)
		{
			Say(a_from, TogetherWord::kAsk, ROCK, a_to);
			Sync(f, a_from);
			const auto asked = Told(a_to);
			REQUIRE((asked.size() == 1 && asked[0].word == TogetherWord::kAsked && asked[0].terms == ROCK));
			Say(a_to, TogetherWord::kYes, NONE, a_from, asked[0].number);
			Sync(f, a_to);
			return asked[0].number;
		}
	};
}

TEST("mod interactions: through the server, the two hear it begin and end, a third and a later joiner that there is one")
{
	Room       r;
	const auto number = r.Begin(1, 2);
	const auto toOne = r.Told(1), toTwo = r.Told(2);
	REQUIRE((toOne.size() == 1 && toTwo.size() == 1));
	CHECK((toOne[0].word == TogetherWord::kBegun && toOne[0].playerId == r.ids[2] && toOne[0].first == r.ids[1]));
	CHECK((toTwo[0].word == TogetherWord::kBegun && toTwo[0].playerId == r.ids[1] && toTwo[0].first == r.ids[1]));
	CHECK(toOne[0].random == toTwo[0].random);
	const ModTogether seen{ TogetherWord::kSeenBegun, ROCK, r.ids[2], number, 0, r.ids[1], 0 };
	CHECK((r.Told(3) == std::vector{ seen }));
	r.ids[4] = JoinAs(r.f, 4, "Player 4", 104);
	CHECK((r.Told(4) == std::vector{ seen }));

	// The third sees nothing of what the mod says, nor a choice.
	r.Values(1, number, 0, 5);
	r.Values(1, number, 1, 1);
	Sync(r.f, 1);
	CHECK((r.Heard(2) == std::vector{ ModValues{ r.ids[1], number, 0, One(5) } }));
	r.Values(2, number, 1, 2);
	Sync(r.f, 2);
	CHECK((r.Heard(1) == std::vector{ ModValues{ r.ids[2], number, 1, One(2) } }));
	CHECK((r.Heard(2) == std::vector{ ModValues{ r.ids[1], number, 1, One(1) } }));
	CHECK(r.Heard(3).empty());

	// One of the two leaves: the friend and everyone else hear that it is over.
	r.f.fake->Drop(1);
	Sync(r.f, 2);
	const auto over = r.Told(2);
	REQUIRE(over.size() == 1);
	CHECK((over[0].word == TogetherWord::kOver && over[0].number == number));
	for (const PeerId peer : { 3, 4 }) {
		const auto told = r.Told(peer);
		REQUIRE(told.size() == 1);
		CHECK((told[0].word == TogetherWord::kSeenOver && told[0].number == number));
	}
	r.ids[5] = JoinAs(r.f, 5, "Player 5", 105);
	CHECK(r.Told(5).empty());
}

TEST("mod interactions: through the server, twenty messages at once and ten a second, a choice always, asks shared with hugs")
{
	Room       r;
	const auto number = r.Begin(1, 2);
	Clear(r.f, { 1, 2, 3 });
	const auto say = [&](int a_count) {
		for (int i = 0; i < a_count; ++i) {
			r.Values(1, number, 0, i);
		}
		Sync(r.f, 1);
		return r.Heard(2).size();
	};
	CHECK(say(30) == 20);
	r.Values(1, number, 1, 1);
	r.Values(2, number, 1, 2);
	Sync(r.f, 2);
	CHECK(r.Heard(1).size() == 1);
	r.f.Advance(1s);
	Clear(r.f, { 1, 2, 3 });
	CHECK(say(30) == 10);
	CHECK(!r.f.fake->Disconnected(1));
	// Asks: four at once, of both kinds together.
	r.Say(1, TogetherWord::kStop, NONE, 2);
	Sync(r.f, 1);
	Clear(r.f, { 1, 2, 3 });
	r.f.Advance(1min);
	for (int i = 0; i < 3; ++i) {
		r.f.fake->Deliver(1, Protocol::Encode(Together{ TogetherWord::kAsk, TogetherKind::kHug, r.ids[3], 0, 1 }, MT::kReportTogether));
		r.Say(1, TogetherWord::kAsk, ROCK, 2);
	}
	Sync(r.f, 1);
	CHECK(std::ranges::count(r.Told(2), TogetherWord::kAsked, &ModTogether::word) == 2);
}

TEST("mod interactions: a mod's names are in no line of the server's log, and one who isn't in is not heard")
{
	Room r;
	r.f.fake->Connect(9);
	r.f.fake->Deliver(9, Protocol::Encode(ModTogether{ .word = TogetherWord::kAsk, .terms = ROCK, .playerId = r.ids[1] }));
	r.f.fake->Deliver(9, Protocol::Encode(ModValues{ 1, 1, 0, One(1) }));
	const auto number = r.Begin(1, 2);
	r.Say(1, TogetherWord::kStop, ROCK, 2, number);
	Sync(r.f, 1);
	const auto log = r.f.LogLines();
	CHECK(std::ranges::any_of(log, [](const std::string& a_line) { return a_line.find("(a mod's) begins") != std::string::npos; }));
	CHECK(std::ranges::none_of(log, [](const std::string& a_line) { return a_line.find("Games") != std::string::npos || a_line.find("Rock") != std::string::npos; }));
}
