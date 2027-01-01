#pragma once

#include "StageAuthority.h"
#include "StoryWire.h"
#include "game/OverRows.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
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
			const auto local = quest.quest & 0xFFFFFF;
			std::erase_if(quest.stages, [&](const Protocol::StoryStage& s) {
				return !OverRows::Refuses(*file, local, s.stage, true).empty() || ((s.flags & Protocol::StoryStage::kOwnChoice) != 0 && !OverRows::NoOwn(*file, local, s.stage).empty());
			});
			if (!OverRows::NoOwn(*file, local, std::nullopt).empty()) {
				quest.flags &= static_cast<std::uint8_t>(~Protocol::StoryQuest::kOwn);
			}
		}
		return quest;
	}

	Took Taken(const Protocol::StoryQuest& a_quest, std::string_view a_plugin, bool a_once)
	{
		if (a_quest.count == 0) {
			_quests.clear();  // the picks stay: the same session's quests, should they be shared again
			_open.clear();
			Begin(a_quest.plan);
			_whole = true;
			return Took::kYes;
		}
		if (a_quest.IsEnd()) {
			if (a_quest.plan != _makers || a_quest.index != _quests.size() || _whole) {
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
			_open.clear();
			Begin(a_quest.plan);
			_whole = false;
		}
		if (a_quest.plan != _makers || a_quest.index != _quests.size() || (!_quests.empty() && a_quest.count != _quests.front().count)) {
			return Took::kOrder;
		}
		_quests.push_back(Checked(a_quest, a_plugin));
		_quests.back().plan = _plan;
		return Took::kYes;  // the picks stay, those of a quest this plan doesn't have too: the next one's may have it again
	}

	// Every game counts its plans from 1, so half of one maker's and the next one's would pass for one plan: the session's own
	// number goes up with each, and is what the others are told.
	void Begin(std::uint32_t a_makers)
	{
		_makers = a_makers;
		++_plan;
	}

	// Room for one more quest in a list that outlives the plans. Whoever makes a plan can name any quests in it, and a new one
	// each time, so at the limit the newest of a quest this plan doesn't have goes: the older ones are what people played with.
	template <class T, class F>
	bool Room(std::vector<T>& a_list, F a_quest) const
	{
		if (a_list.size() < Protocol::MAX_STORY_KEPT) {
			return true;
		}
		const auto it = std::find_if(a_list.rbegin(), a_list.rend(), [&](const T& e) { return !Find(a_quest(e)); });
		if (it == a_list.rend()) {
			return false;
		}
		a_list.erase(std::next(it).base());
		return true;
	}
	bool RoomForPicks() { return Room(_picks, [](const Protocol::StoryPicks& p) { return p.quest; }); }

public:
	// The session's number of the plan taken last.
	std::uint32_t Number() const { return _plan; }

	const Protocol::StoryQuest* Find(std::uint32_t a_quest) const
	{
		const auto it = std::ranges::find(_quests, a_quest, &Protocol::StoryQuest::quest);
		return it == _quests.end() ? nullptr : &*it;
	}

	// Whether this form is of a plugin whose own quests the plan has: a quest of it that only runs beside them (Vault-Tec
	// Workshop's workshop scripts' quest) is in no plan, but its aliases hold what theirs go by.
	bool HasPluginOf(std::uint32_t a_form) const
	{
		// The plugin's place in the load order: a light plugin's is the 12 bits after FE.
		const auto place = [](std::uint32_t a_id) { return (a_id >> 24) == 0xFE ? a_id >> 12 : a_id >> 24; };
		return (a_form >> 24) != 0xFF && std::ranges::any_of(_quests, [&](const auto& q) { return (q.flags & Protocol::StoryQuest::kOverRows) == 0 && place(q.quest) == place(a_form); });
	}

	// A stage a game reports: StageAuthority's judgement, but for a planned quest's.
	StageAuthority::Refusal Judge(std::uint32_t a_id, const StageAuthority::Quest& a_quest, std::uint16_t a_stage, bool a_fromHost) const
	{
		const auto refusal = StageAuthority::Judge(a_quest, a_stage, a_fromHost);
		return refusal == StageAuthority::Refusal::kNotOfficial && Takes(a_id) ? StageAuthority::Refusal::kNone : refusal;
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
		if (!quest || !Takes(a_picks.quest) || quest->picks.empty() || (quest->flags & Protocol::StoryQuest::kRepeats) != 0) {
			return Picked::kRefused;
		}
		if (!a_picks.fills.empty() && !std::ranges::equal(a_picks.fills, quest->picks, [](const Protocol::RadiantFill& f, const Protocol::StoryPick& p) { return f.alias == p.alias && (f.kind != 0) == p.place; })) {
			return Picked::kRefused;
		}
		const auto it = std::ranges::find(_picks, a_picks.quest, &Protocol::StoryPicks::quest);
		if (it == _picks.end()) {
			if (!RoomForPicks()) {
				return Picked::kRefused;
			}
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

	// A quest of the plan, beside the one of that number the session's stages and picks are of.
	enum class Is : std::uint8_t
	{
		kSame,
		kUnknown,  // nothing says which version those were of: no plan had it before
		kChanged,  // another version: the numbers may mean something else now
	};
	Is VersionIs(const Protocol::StoryQuest& a_quest) const
	{
		if ((a_quest.flags & Protocol::StoryQuest::kOverRows) != 0) {
			return Is::kSame;
		}
		const auto it = std::ranges::find(_prints, a_quest.quest, &Print::first);
		return it == _prints.end() ? Is::kUnknown : it->second == a_quest.fingerprint ? Is::kSame : Is::kChanged;
	}

	static constexpr std::size_t MAX_ASIDE = Protocol::MAX_STORY_ASIDE;                // versions of quests set aside in all
	static constexpr std::size_t MAX_ASIDE_VERSIONS = 4;                               // ... of one quest
	static constexpr std::size_t MAX_ASIDE_STAGES = Protocol::MAX_STORY_ASIDE_STAGES;  // ... and the stages of all of them

	struct Turned
	{
		bool                                     aside = false;  // something of the version before was set aside
		std::optional<Protocol::StoryAside>      back;           // what the session had of the version played now
		std::vector<Protocol::StoryAside>        forgotten;      // those let go for room
	};

	// The plan is whole, and this quest of it is of another version than the session's (VersionIs), whose stages a_stages are. On
	// a dedicated server the next player may have the old version again, so what there is of it is set aside, not dropped, and
	// what was set aside of the version played now comes back.
	Turned Turn(const Protocol::StoryQuest& a_quest, std::vector<Protocol::QuestStage> a_stages)
	{
		Turned     turned;
		const auto print = std::ranges::find(_prints, a_quest.quest, &Print::first);
		if (print != _prints.end() && print->second != a_quest.fingerprint) {
			Protocol::StoryAside old{ a_quest.quest, print->second, std::move(a_stages) };
			if (const auto it = std::ranges::find(_picks, a_quest.quest, &Protocol::StoryPicks::quest); it != _picks.end()) {
				if (!it->fills.empty()) {
					old.picks = std::move(*it);
				}
				_picks.erase(it);
			}
			if (const auto it = std::ranges::find_if(_aside, [&](const auto& a) { return a.quest == a_quest.quest && a.fingerprint == a_quest.fingerprint; }); it != _aside.end()) {
				turned.back = std::move(*it);
				_aside.erase(it);
				if (!turned.back->picks.fills.empty() && RoomForPicks()) {
					_picks.push_back(turned.back->picks);
				}
			}
			if (!old.stages.empty() || !old.picks.fills.empty()) {
				turned.aside = true;
				_aside.push_back(std::move(old));
				// The one with the fewest stages goes, the oldest among equals: a version nobody has can be made up at will, and
				// must not push out the one people play. The one played now isn't among them.
				const auto fewest = [&](std::uint32_t a_of) {
					auto found = _aside.end();
					for (auto it = _aside.begin(); it != _aside.end(); ++it) {
						if ((a_of == 0 || it->quest == a_of) && (found == _aside.end() || it->stages.size() < found->stages.size())) {
							found = it;
						}
					}
					return found;
				};
				const auto let = [&](auto a_it) {
					turned.forgotten.push_back(std::move(*a_it));
					_aside.erase(a_it);
				};
				if (std::ranges::count(_aside, a_quest.quest, &Protocol::StoryAside::quest) > static_cast<std::ptrdiff_t>(MAX_ASIDE_VERSIONS)) {
					let(fewest(a_quest.quest));
				}
				const auto stages = [&] {
					std::size_t n = 0;
					for (const auto& a : _aside) {
						n += a.stages.size();
					}
					return n;
				};
				while (_aside.size() > MAX_ASIDE) {
					let(fewest(0));
				}
				while (!_aside.empty() && stages() > MAX_ASIDE_STAGES) {
					let(_aside.begin());
				}
			}
		}
		if (print != _prints.end()) {
			print->second = a_quest.fingerprint;
		} else if (Room(_prints, [](const Print& p) { return p.first; })) {
			_prints.emplace_back(a_quest.quest, a_quest.fingerprint);
		}
		return turned;
	}

	const std::vector<Protocol::StoryAside>& Aside() const { return _aside; }
	void RestoreAside(std::vector<Protocol::StoryAside> a_aside) { _aside = std::move(a_aside); }

	// Each quest's fingerprint in the last whole plan that had it, for the session's file. The first kept come first.
	using Print = std::pair<std::uint32_t, std::uint64_t>;
	const std::vector<Print>& Prints() const { return _prints; }
	void RestorePrints(std::vector<Print> a_prints) { _prints = std::move(a_prints); }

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

	// Whom to ask now, once each: the first who offered, while there is no plan with a quest in it and nobody is at it. One who took
	// too long goes to the end of the line: they offered, and may be done by the time those after them have failed too.
	std::optional<std::uint32_t> Ask(std::chrono::steady_clock::time_point a_now)
	{
		if (_offers.empty() || (_whole && !_quests.empty()) || (_maker != 0 && !_whole && a_now - _asked < MAKES_WITHIN)) {
			return std::nullopt;
		}
		if (_maker != 0 && !_whole) {
			_offers.push_back(_maker);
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
		std::erase_if(_open, [&](const Protocol::StoryMove& m) { return m.playerId == a_player; });
		std::erase(_offers, a_player);
		if (a_player == _maker) {
			_maker = 0;
			if (!_whole) {
				_quests.clear();
			}
		}
		std::erase_if(_picks, [&](const Protocol::StoryPicks& p) { return p.playerId == a_player && p.fills.empty(); });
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
	// Whether what a game says of a planned quest is taken now. Not of another version than the session's before its plan is
	// whole (Turn): it would be set aside with the old one's.
	bool Takes(std::uint32_t a_quest) const
	{
		const auto* quest = Find(a_quest);
		return quest && (_whole || VersionIs(*quest) != Is::kChanged);
	}

	std::uint32_t                     _plan = 0;    // the session's number of it
	std::uint32_t                     _makers = 0;  // ... and its maker's own
	bool                              _whole = false;
	std::uint32_t                     _maker = 0;    // no game hosts: whose game was asked for the plan
	std::vector<std::uint32_t>        _offers;       // ... and who else would, in the order they said so
	std::chrono::steady_clock::time_point _asked{};
	std::vector<Protocol::StoryQuest> _quests;
	std::vector<Protocol::StoryPicks> _picks;  // by quest, the first set each
	std::vector<Print>                _prints;
	std::vector<Protocol::StoryAside>      _aside;  // other versions' stages and picks, the oldest first
	std::vector<Protocol::StoryMove>  _open;

	static constexpr std::ptrdiff_t MAX_OPEN = 32;  // of one player's
};
