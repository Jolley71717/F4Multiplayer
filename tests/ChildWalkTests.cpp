#include "Test.h"

#include "SourceTree.h"
#include "game/ChildWalk.h"
#include "game/Slices.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

// The scenes and lines of the game's quests, read in slices while the game loads and frees them (src/game/ChildWalk.h). The game
// here is a model of what its code does: a quest's children are loaded and freed together, a freed one leaves the lists and the
// form map, and its memory is the next one's at once. Reading what isn't there ends the test.

namespace
{
	using namespace std::chrono_literals;
	using ChildWalk::Form;
	using ChildWalk::State;

	constexpr Form FIRST = 0x07000800, SECOND = 0x07000801, THIRD = 0x07000802;

	struct Game
	{
		struct Block
		{
			bool        live = false;
			Form        form = 0, quest = 0;
			std::string holds;
		};
		std::vector<Block>                 memory;
		std::map<Form, std::size_t>        forms;   // the form map: an ID -> its block
		std::map<Form, std::vector<Form>>  files;   // each quest's children, as its plugin's file has them
		std::set<Form>                     loaded, busy;

		void Load(Form a_quest)
		{
			for (const Form form : files.at(a_quest)) {
				auto at = std::ranges::find(memory, false, &Block::live);  // the first free block, as the game's allocator gives it
				if (at == memory.end()) {
					at = memory.insert(memory.end(), Block{});
				}
				*at = { true, form, a_quest, "of " + std::to_string(form) };
				forms[form] = static_cast<std::size_t>(at - memory.begin());
			}
			loaded.insert(a_quest);
		}
		void Free(Form a_quest)
		{
			loaded.erase(a_quest);
			for (const Form form : files.at(a_quest)) {
				memory[forms.at(form)] = {};
				forms.erase(form);
			}
		}
	};

	Game Made(std::size_t a_each)
	{
		Game game;
		Form next = 0x07001000;
		for (const Form quest : { FIRST, SECOND, THIRD }) {
			for (std::size_t k = 0; k < a_each; ++k) {
				game.files[quest].push_back(next++);
			}
		}
		return game;
	}

	// what the walk asks, as the game half answers it
	struct Source
	{
		Game&                       game;
		std::map<Form, std::string> read;
		std::size_t                 most = 0;  // the most read in one go

		State Now(Form a_quest) const { return game.busy.contains(a_quest) ? State::kBusy : game.loaded.contains(a_quest) ? State::kHere : State::kAway; }
		State List(Form a_quest, std::vector<Form>& a_children)
		{
			if (Now(a_quest) == State::kHere) {
				a_children = game.files.at(a_quest);
			}
			return Now(a_quest);
		}
		State Read(Form a_quest, std::span<const Form> a_children, std::size_t& a_gone)
		{
			if (Now(a_quest) != State::kHere) {
				return Now(a_quest);
			}
			most = (std::max)(most, a_children.size());
			for (const Form form : a_children) {
				const auto it = game.forms.find(form);
				if (it == game.forms.end() || game.memory[it->second].quest != a_quest) {
					++a_gone;
					continue;
				}
				const auto& block = game.memory[it->second];
				REQUIRE(block.live);
				CHECK(block.form == form);
				read[form] = block.holds;
			}
			return State::kHere;
		}
	};

	// Walks to the end, a_between(n) run after the nth slice.
	ChildWalk::Result Walk(Source& a_source, std::size_t a_slice, const std::function<void(int)>& a_between = {})
	{
		ChildWalk::Result result;
		auto              work = ChildWalk::Walk(a_source, { FIRST, SECOND, THIRD }, a_slice, result);
		for (int n = 1; work.Step(); ++n) {
			REQUIRE(n < 10000);
			if (a_between) {
				a_between(n);
			}
		}
		return result;
	}

	bool AllRight(const Source& a_source, Form a_quest)
	{
		return std::ranges::all_of(a_source.game.files.at(a_quest), [&](Form a_form) {
			const auto it = a_source.read.find(a_form);
			return it != a_source.read.end() && it->second == "of " + std::to_string(a_form);
		});
	}
}

TEST("child walk: every child of a loaded quest is read, a slice at a time, and a quest not loaded is said to be away")
{
	auto game = Made(50);
	game.Load(FIRST);
	game.Load(THIRD);
	Source source{ game };
	int    slices = 0;
	const auto result = Walk(source, 8, [&](int) { ++slices; });
	CHECK(source.read.size() == 100);
	CHECK(AllRight(source, FIRST) && AllRight(source, THIRD));
	CHECK((result.away == std::set<Form>{ SECOND }));
	CHECK(result.gone == 0 && result.busy == 0);
	CHECK(source.most <= 8);
	CHECK(slices >= 12);
}

TEST("child walk: a quest's scenes freed between two slices are not read, and the quest is said to be away")
{
	for (int when = 1; when <= 6; ++when) {
		auto game = Made(50);
		for (const Form quest : { FIRST, SECOND, THIRD }) {
			game.Load(quest);
		}
		Source     source{ game };
		const auto result = Walk(source, 8, [&](int n) {
			if (n == when) {
				game.Free(FIRST);
			}
		});
		CHECK((result.away == std::set<Form>{ FIRST }));
		CHECK(!AllRight(source, FIRST));
		CHECK(AllRight(source, SECOND) && AllRight(source, THIRD));
	}
}

TEST("child walk: a freed scene's memory given to another quest's is never read as the first one's")
{
	auto game = Made(50);
	game.Load(FIRST);
	game.Load(THIRD);
	const auto kept = game.forms;  // what the reader used to keep: where each one was
	Source     source{ game };
	const auto result = Walk(source, 8, [&](int n) {
		if (n == 2) {
			game.Free(FIRST);
			game.Load(SECOND);
		}
	});
	// the model does give the blocks away: by its old address, each of the first's is now one of the second's
	for (const Form form : game.files.at(FIRST)) {
		CHECK(game.memory[kept.at(form)].live);
		CHECK(game.memory[kept.at(form)].quest == SECOND);
	}
	CHECK(result.away.contains(FIRST));
	for (const auto& [form, holds] : source.read) {
		CHECK(holds == "of " + std::to_string(form));
	}
	CHECK(AllRight(source, SECOND) && AllRight(source, THIRD));
}

TEST("child walk: scenes freed and loaded again elsewhere between two slices are read where they are now")
{
	auto game = Made(50);
	game.Load(FIRST);
	Source     source{ game };
	const auto result = Walk(source, 8, [&](int n) {
		if (n == 3) {
			game.Free(FIRST);
			game.Load(SECOND);
			game.Load(FIRST);
		}
	});
	CHECK(AllRight(source, FIRST) && AllRight(source, SECOND));
	CHECK((result.away == std::set<Form>{ THIRD }));
}

TEST("child walk: one scene gone while its quest stays leaves the quest away and the others read")
{
	auto game = Made(20);
	game.Load(FIRST);
	const Form lost = game.files.at(FIRST).back();
	Source     source{ game };
	const auto result = Walk(source, 8, [&](int n) {
		if (n == 1) {
			game.memory[game.forms.at(lost)] = {};
			game.forms.erase(lost);
		}
	});
	CHECK(result.gone == 1);
	CHECK(result.away.contains(FIRST));
	CHECK(source.read.size() == 19);
}

TEST("child walk: a quest being loaded is asked again a frame later, then read whole; one that stays so is left as away")
{
	auto game = Made(20);
	game.Load(FIRST);
	game.Load(SECOND);
	game.busy = { SECOND };
	{
		Source            source{ game };
		ChildWalk::Result result;
		auto              work = ChildWalk::Walk(source, { FIRST, SECOND }, 64, result);
		CHECK(!work.Run(1h));  // the frame is left though there is time: the game's loader needs it
		CHECK(work.Resting());
		CHECK(AllRight(source, FIRST) && !AllRight(source, SECOND));
		CHECK(!work.Run(1h));
		game.busy.clear();
		CHECK(work.Run(1h));
		CHECK(!work.Resting());
		CHECK(AllRight(source, SECOND));
		CHECK(result.away.empty() && result.busy == 0);
	}
	game.busy = { SECOND };
	Source     source{ game };
	int        rests = 0;
	const auto result = Walk(source, 64, [&](int) { ++rests; });
	CHECK(rests >= ChildWalk::BUSY_ROUNDS - 1);
	CHECK(rests < 2 * ChildWalk::BUSY_ROUNDS);
	CHECK(result.busy == 1);
	CHECK((result.away == std::set<Form>{ SECOND, THIRD }));
}

TEST("child walk: the quest reader keeps no form over a yield")
{
	const auto code = SourceTree::CodeOnly(SourceTree::Read("src/game/QuestClassifierGame.cpp"));
	REQUIRE(!code.empty());
	CHECK(code.find("GetFormArray<RE::BGSScene>") == std::string::npos);
	CHECK(code.find("GetFormArray<RE::TESTopic>") == std::string::npos);
	// Each coroutine's own lists are of IDs: a range over the game's forms stands only in a function that doesn't yield.
	std::size_t coroutines = 0;
	for (auto at = code.find("Slices::Work "); at != std::string::npos; at = code.find("Slices::Work ", at + 1)) {
		const auto body = code.find("\n\t\t{", at);
		const auto line = code.find('\n', at);
		if (body != line) {
			continue;  // a member, or a declaration
		}
		const auto end = code.find("\n\t\t}\n", body);
		REQUIRE(end != std::string::npos);
		const auto text = code.substr(body, end - body);
		if (text.find("co_yield") == std::string::npos) {
			continue;
		}
		++coroutines;
		CHECK(text.find("std::vector<RE::") == std::string::npos);
		for (auto use = text.find("GetFormArray<RE::TESQuest>"); use != std::string::npos; use = text.find("GetFormArray<RE::TESQuest>", use + 1)) {
			CHECK(text.substr(text.rfind('\n', use), use - text.rfind('\n', use)).find("IdsOf(") != std::string::npos);
		}
	}
	CHECK(coroutines == 4);
}

TEST("child walk: a quest's children are read only with its place's lock had at once, and never while a start still loads them")
{
	constexpr std::uint32_t US = 7, OTHER = 9;
	bool                    here = true;
	std::uint32_t           owner = 0, count = 0;
	std::uint32_t           countAsAsked = 0;
	const auto              enter = [&](bool a_promoting, bool a_place = true) {
		return ChildWalk::Enter(a_promoting, a_place ? &owner : nullptr, a_place ? &count : nullptr, US, [&] {
			countAsAsked = count;
			return here;
		});
	};

	// free: taken, and the quest is asked with it held
	auto entered = enter(false);
	CHECK(entered.state == State::kHere && entered.locked);
	CHECK(owner == US && count == 1 && countAsAsked == 1);
	// ours already: once more, so that letting go of this one leaves the first
	entered = enter(false);
	CHECK(entered.state == State::kHere && entered.locked);
	CHECK(owner == US && count == 2);

	// the loader's: busy at once, its lock as it was, and the quest not asked
	owner = OTHER;
	count = 1;
	countAsAsked = 0;
	entered = enter(false);
	CHECK(entered.state == State::kBusy && !entered.locked);
	CHECK(owner == OTHER && count == 1 && countAsAsked == 0);
	// taken by another, who hasn't written its name yet
	owner = 0;
	CHECK(enter(false).state == State::kBusy);
	CHECK(owner == 0 && count == 1);

	// a start still loads them: busy, though the lock is free, and it isn't taken
	count = 0;
	entered = enter(true);
	CHECK(entered.state == State::kBusy && !entered.locked);
	CHECK(owner == 0 && count == 0);
	CHECK(enter(true, false).state == State::kBusy);

	// none loaded: away, and the lock taken for the asking is told, so that it is let go
	here = false;
	entered = enter(false);
	CHECK(entered.state == State::kAway && entered.locked);
	// a quest with no place has no lock
	here = true;
	entered = enter(false, false);
	CHECK(entered.state == State::kHere && !entered.locked);
}
