#pragma once

#include "StageAuthority.h"
#include "StoryWire.h"

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <vector>

// The server's copy of the host's plan of quest mods' stories (docs/MOD-QUEST-SHARING.md): kept for those who join later,
// and what lets a stage of another plugin's quest through (StageAuthority takes none without it). Only the host's game's
// plan is taken. The quests with hand rows are never in one: those go by their rows, whatever a plan says.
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

	Took Take(const Protocol::StoryQuest& a_quest, std::string_view a_plugin, bool a_fromHost)
	{
		if (!a_fromHost) {
			return Took::kNotHost;
		}
		if (a_quest.count == 0) {
			_quests.clear();
			_open.clear();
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
		if (!MayHold(a_plugin)) {
			return Took::kHandRows;
		}
		if (a_quest.index == 0) {
			_quests.clear();
			_open.clear();
			_plan = a_quest.plan;
			_whole = false;
		}
		if (a_quest.plan != _plan || a_quest.index != _quests.size() || (!_quests.empty() && a_quest.count != _quests.front().count)) {
			return Took::kOrder;
		}
		_quests.push_back(a_quest);
		return Took::kYes;
	}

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
		if (quest && a_move.IsStage()) {
			const auto it = std::ranges::find(quest->stages, a_move.stage, &Protocol::StoryStage::stage);
			return it != quest->stages.end() && (it->flags & Protocol::StoryStage::kMoves) != 0;
		}
		return quest && a_move.source != 0 && !quest->TalkOf(a_move.source).stays;
	}

	// A word on a moving stage (TakesMove said yes): false, it changes nothing and isn't passed on. One whose script goes on is
	// kept until its doer says what came of it, or leaves, for whoever joins meanwhile. Only the first word counts against a
	// budget (Opens): the last must reach the others, who wait for it.
	bool Opens(const Protocol::StoryMove& a_move) const { return a_move.step == Protocol::StoryStep::kRuns; }
	bool TakeStage(std::uint32_t a_player, const Protocol::StoryMove& a_move)
	{
		const auto same = [&](const Protocol::StoryMove& m) { return m.playerId == a_player && m.quest == a_move.quest && m.stage == a_move.stage; };
		if (!Opens(a_move)) {
			return std::erase_if(_open, same) != 0;
		}
		if (std::ranges::any_of(_open, same) || std::ranges::count(_open, a_player, &Protocol::StoryMove::playerId) >= MAX_OPEN) {
			return false;
		}
		_open.push_back(a_move);
		_open.back().playerId = a_player;
		return true;
	}
	void Left(std::uint32_t a_player)
	{
		std::erase_if(_open, [&](const Protocol::StoryMove& m) { return m.playerId == a_player; });
	}
	// The stages whose doers' scripts go on now, for one who joins: told after the plan and before the stages done.
	const std::vector<Protocol::StoryMove>& Open() const { return _open; }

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
	std::vector<Protocol::StoryQuest> _quests;
	std::vector<Protocol::StoryMove>  _open;

	static constexpr std::ptrdiff_t MAX_OPEN = 32;  // of one player's
};
