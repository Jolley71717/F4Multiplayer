#pragma once

#include "StageAuthority.h"
#include "StoryWire.h"
#include "game/OverRows.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

// The server's copy of the host's plan of quest mods' stories (docs/MOD-QUEST-SHARING.md): kept for those who join later,
// and what lets a stage of another plugin's quest through (StageAuthority takes none without it). Only the host's game's
// plan is taken, or on a dedicated server the one player's it asked (Ask). A quest with hand rows is in one only as what a mod's rules file lays over them (StoryQuest::kOverRows).
class StoryBook
{
public:
	enum class Took : std::uint8_t
	{
		kYes,
		kNotHost,
		kHandRows,  // a quest of the four masters the hand tables cover
		kOrder,     // not the next of its plan
	};

	static constexpr std::string_view Why(Took a_took)
	{
		return a_took == Took::kNotHost ? "only the host's game shares a plan" : a_took == Took::kHandRows ? "a quest the hand rows cover" : "out of order";
	}

	// Whether a plan may hold a quest of this plugin.
	static bool MayHold(std::string_view a_plugin) { return !a_plugin.empty() && !StageRules::FileOf(a_plugin); }

	// a_player: the maker's (Makes), whose one plan an ask is taken; 0: the host's.
	Took Take(const Protocol::StoryQuest& a_quest, std::string_view a_plugin, bool a_fromHost, std::uint32_t a_player = 0)
	{
		if (!a_fromHost && !Makes(a_player)) {
			return Took::kNotHost;
		}
		const auto took = Taken(a_quest, a_plugin, !a_fromHost);
		if (took == Took::kYes && !a_fromHost && _whole) {
			_maker = 0;  // that was it
		}
		return took;
	}

private:
	// The stages of a quest of the game's own that no rules file may be laid over (OverRows::Refuses) are left out: whoever's
	// game made the plan, it is asked again here.
	static Protocol::StoryQuest Checked(const Protocol::StoryQuest& a_quest, std::string_view a_plugin)
	{
		auto       quest = a_quest;
		const auto file = StageRules::FileOf(a_plugin);
		if (file && (quest.flags & Protocol::StoryQuest::kOverRows) != 0) {
			std::erase_if(quest.stages, [&](const Protocol::StoryStage& s) { return !OverRows::Refuses(*file, quest.quest & 0xFFFFFF, s.stage, true).empty(); });
		}
		return quest;
	}

	Took Taken(const Protocol::StoryQuest& a_quest, std::string_view a_plugin, bool a_once)
	{
		if (a_quest.count == 0) {
			_quests.clear();  // the picks stay: the same session's quests, should they be shared again
			_plan = a_quest.plan;
			_whole = true;
			return Took::kYes;
		}
		if (a_quest.IsEnd()) {
			if (a_quest.plan != _plan || a_quest.index != _quests.size() || _whole) {
				return Took::kOrder;
			}
			_whole = true;
			return Took::kYes;
		}
		if (a_plugin.empty() || (!MayHold(a_plugin) && !(a_quest.flags & Protocol::StoryQuest::kOverRows))) {
			return Took::kHandRows;
		}
		if (a_quest.index == 0) {
			if (a_once && !_quests.empty()) {
				return Took::kOrder;  // a second plan for one ask
			}
			_quests.clear();
			_plan = a_quest.plan;
			_whole = false;
		}
		if (a_quest.plan != _plan || a_quest.index != _quests.size() || (!_quests.empty() && a_quest.count != _quests.front().count)) {
			return Took::kOrder;
		}
		_quests.push_back(Checked(a_quest, a_plugin));
		_last = Is::kSame;
		if ((a_quest.flags & Protocol::StoryQuest::kOverRows) == 0) {
			const auto [print, fresh] = _prints.try_emplace(a_quest.quest, a_quest.fingerprint);
			_last = fresh ? Is::kUnknown : print->second == a_quest.fingerprint ? Is::kSame : Is::kChanged;
			print->second = a_quest.fingerprint;
			if (_last == Is::kChanged) {
				std::erase_if(_picks, [&](const Protocol::StoryPicks& p) { return p.quest == a_quest.quest; });
			}
		}
		if (a_quest.index + 1 == a_quest.count) {
			std::erase_if(_picks, [&](const Protocol::StoryPicks& p) { return !Find(p.quest); });  // the same host's plan again keeps the rest
		}
		return Took::kYes;
	}

public:
	const Protocol::StoryQuest* Find(std::uint32_t a_quest) const
	{
		const auto it = std::ranges::find(_quests, a_quest, &Protocol::StoryQuest::quest);
		return it == _quests.end() ? nullptr : &*it;
	}

	// A stage a game reports: StageAuthority's judgement, but for a planned quest's.
	StageAuthority::Refusal Judge(std::uint32_t a_id, const StageAuthority::Quest& a_quest, std::uint16_t a_stage, bool a_fromHost) const
	{
		const auto refusal = StageAuthority::Judge(a_quest, a_stage, a_fromHost);
		return refusal == StageAuthority::Refusal::kNotOfficial && Find(a_id) ? StageAuthority::Refusal::kNone : refusal;
	}

	// A move is relayed for a planned quest, unless a rules file keeps the others where they are. Whether the scene or line is
	// that quest's own, the games tell (StoryShare::OnMove): the server knows no records.
	bool TakesMove(const Protocol::StoryMove& a_move) const
	{
		const auto* quest = Find(a_move.quest);
		return quest && a_move.source != 0 && !quest->TalkOf(a_move.source).stays;
	}

	// ---- the picks of quests that run once ----

	enum class Picked : std::uint8_t
	{
		kKept,     // the first set for the quest: everyone else is told
		kMayPick,  // nobody's are here and nobody was asked to: the one who asks is, and everyone is told
		kOther,    // another's set is here, or another is to pick: only the sender is told, by what Picks holds
		kRefused,  // no quest of the plan that runs once with those very picks
	};

	// A game's picks, or its question. The first set stands for as long as the plan does.
	Picked TakePicks(const Protocol::StoryPicks& a_picks, std::uint32_t a_player)
	{
		const auto* quest = Find(a_picks.quest);
		if (!quest || quest->picks.empty() || (quest->flags & Protocol::StoryQuest::kRepeats) != 0) {
			return Picked::kRefused;
		}
		if (!a_picks.fills.empty() && !std::ranges::equal(a_picks.fills, quest->picks, [](const Protocol::RadiantFill& f, const Protocol::StoryPick& p) { return f.alias == p.alias && (f.kind != 0) == p.place; })) {
			return Picked::kRefused;
		}
		const auto it = std::ranges::find(_picks, a_picks.quest, &Protocol::StoryPicks::quest);
		if (it == _picks.end()) {
			_picks.push_back(a_picks);
			_picks.back().playerId = a_player;
			return a_picks.fills.empty() ? Picked::kMayPick : Picked::kKept;
		}
		if (!it->fills.empty() || a_picks.fills.empty()) {
			return it->playerId == a_player && it->fills.empty() ? Picked::kMayPick : Picked::kOther;
		}
		it->fills = a_picks.fills;  // the one who was to pick, or another whose game started it all the same
		it->playerId = a_player;
		return Picked::kKept;
	}

	// What is known of a quest's picks: whose, or who is to make them.
	const Protocol::StoryPicks* Picks(std::uint32_t a_quest) const
	{
		const auto it = std::ranges::find(_picks, a_quest, &Protocol::StoryPicks::quest);
		return it == _picks.end() ? nullptr : &*it;
	}

	const std::vector<Protocol::StoryPicks>& AllPicks() const { return _picks; }

	// ---- a mod updated between two plays of a session ----

	// The quest last taken, beside the one of that number the session's stages and picks are of.
	enum class Is : std::uint8_t
	{
		kSame,
		kUnknown,  // nothing says which version those were of: no plan had it before
		kChanged,  // another version: the numbers may mean something else now, and its picks are dropped
	};
	Is LastIs() const { return _last; }

	// Each quest's fingerprint in the last plan that had it, for the session's file.
	const std::map<std::uint32_t, std::uint64_t>& Prints() const { return _prints; }
	void RestorePrints(const std::vector<std::pair<std::uint32_t, std::uint64_t>>& a_prints) { _prints = { a_prints.begin(), a_prints.end() }; }

	// Those made, for the session's file: who is to pick is nobody after a restart.
	std::vector<Protocol::StoryPicks> MadePicks() const
	{
		auto made = _picks;
		std::erase_if(made, [](const Protocol::StoryPicks& p) { return p.fills.empty(); });
		return made;
	}
	void RestorePicks(std::vector<Protocol::StoryPicks> a_picks) { _picks = std::move(a_picks); }

	// Everyone left a session nobody hosts: the next who offers makes the plan anew, with their mods and rules as they are then.
	void Emptied()
	{
		_quests.clear();
		_offers.clear();
		_maker = 0;
		_whole = false;
	}

	// ---- who makes the plan where no game hosts ----

	static constexpr std::chrono::minutes MAKES_WITHIN{ 3 };  // the one asked: past it another is, if one offered

	// A player's game would make it.
	void Offer(std::uint32_t a_player)
	{
		if (a_player != _maker && std::ranges::find(_offers, a_player) == _offers.end()) {
			_offers.push_back(a_player);
		}
	}

	// Whom to ask now, once each: the first who offered, while there is no plan with a quest in it and nobody is at it.
	std::optional<std::uint32_t> Ask(std::chrono::steady_clock::time_point a_now)
	{
		if (_offers.empty() || (_whole && !_quests.empty()) || (_maker != 0 && !_whole && a_now - _asked < MAKES_WITHIN)) {
			return std::nullopt;
		}
		_maker = _offers.front();
		_offers.erase(_offers.begin());
		_asked = a_now;
		_whole = false;
		_quests.clear();
		return _maker;
	}

	// The one whose game's plan is taken besides the host's.
	bool Makes(std::uint32_t a_player) const { return a_player != 0 && a_player == _maker; }

	bool Whole() const { return _whole; }

	// A player left: a quest they were to pick for, and haven't, is anyone's to pick for again. A plan of theirs stays, but
	// for half of one, which the next who offered makes anew.
	void Left(std::uint32_t a_player)
	{
		std::erase(_offers, a_player);
		if (a_player == _maker) {
			_maker = 0;
			if (!_whole) {
				_quests.clear();
			}
		}
		std::erase_if(_picks, [&](const Protocol::StoryPicks& p) { return p.playerId == a_player && p.fills.empty(); });
	}

	const std::vector<Protocol::StoryQuest>& Quests() const { return _quests; }

	// What one who joins now is told: the quests so far and the end, if it came.
	std::vector<Protocol::StoryQuest> ForJoiner() const
	{
		auto all = _quests;
		if (_whole && !all.empty()) {
			const auto count = static_cast<std::uint16_t>(all.size());
			all.push_back(Protocol::StoryQuest{ _plan, count, count });
		}
		return all;
	}

private:
	std::uint32_t                     _plan = 0;
	bool                              _whole = false;
	std::uint32_t                     _maker = 0;    // no game hosts: whose game was asked for the plan
	std::vector<std::uint32_t>        _offers;       // ... and who else would, in the order they said so
	std::chrono::steady_clock::time_point _asked{};
	std::vector<Protocol::StoryQuest> _quests;
	std::vector<Protocol::StoryPicks> _picks;  // by quest, the first set each
	std::map<std::uint32_t, std::uint64_t> _prints;
	Is                                _last = Is::kSame;
};
