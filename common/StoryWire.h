#pragma once

#include "Protocol.h"
#include "StoryChoices.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

// The messages that share the stories of quest mods (docs/MOD-QUEST-SHARING.md): the host's plan, and a move a scene or a
// line of such a story makes. Apart from Protocol.h, which holds their numbers, since nothing else reads them.
namespace Protocol
{
	inline constexpr std::size_t MAX_STORY_QUESTS = 512;     // in a plan
	inline constexpr std::size_t MAX_STORY_STAGES = 1024;    // of one quest, that need care
	inline constexpr std::size_t MAX_STORY_TALKS = 512;      // scenes and lines of one quest that move the player themselves
	inline constexpr std::size_t MAX_STORY_PICKS = 64;       // of one quest
	inline constexpr std::size_t MAX_STORY_STARTS = 128;     // other quests one starts
	inline constexpr std::size_t MAX_STORY_KEPT = 8192;          // quests whose picks and version a session keeps, over all its plans
	inline constexpr std::size_t MAX_STORY_ASIDE = 2048;         // versions of quests set aside in a session (StoryAside)
	inline constexpr std::size_t MAX_STORY_ASIDE_STAGES = 16384; // ... and the stages of all of them
	inline constexpr std::size_t MAX_STORY_FACTIONS = 8;     // one stage turns on the player
	inline constexpr std::size_t MAX_STORY_OBJECTIVES = 16;  // a stage that only the host's game runs sets
	inline constexpr std::size_t MAX_STORY_GOALS = 1024;     // of one quest
	inline constexpr std::size_t MAX_STORY_AFTER = 1024;     // of one quest: the stages its goals come after, all its goals' together
	inline constexpr std::uint8_t MAX_STORY_WARN = 30;       // seconds
	inline constexpr std::uint32_t MAX_ALIAS = 0xFFFF;       // the number of a quest's alias (a pick's goes in 16 bits too)

	// What a stage of a planned quest needs of a game it is set in from another's.
	struct StoryObjective
	{
		std::uint16_t objective = 0;
		bool          done = false;  // else shown

		bool operator==(const StoryObjective&) const = default;
	};

	struct StoryStage
	{
		static constexpr std::uint8_t kMoves = 1;        // takes the player somewhere: warned, then set, wherever they are
		static constexpr std::uint8_t kTakes = 2;        // takes the controls or the screen, and leaves them where they stand
		static constexpr std::uint8_t kHostile = 4;      // turns a faction on them: held while any of it is near
		static constexpr std::uint8_t kUnreadable = 8;   // the host's game couldn't tell: set as a plain one, and said in the log
		static constexpr std::uint8_t kOnlyDoer = 16;    // a rules file: marked done without its script
		static constexpr std::uint8_t kOwnChoice = 32;   // a rules file: never set from another game
		static constexpr std::uint8_t kRowMoves = 64;    // of a kOverRows quest: how it moves the player stays our row's
		static constexpr std::uint8_t kCalm = 128;       // of one: a rules file says it turns nobody on the player
		static constexpr std::uint8_t kAll = 255;

		std::uint16_t              stage = 0;
		std::uint8_t               flags = 0;
		std::uint8_t               warn = 10;   // seconds, before a move
		std::uint16_t              waits = 0;   // tenths of a second its script may run on
		std::vector<std::uint32_t> factions;    // kHostile
		// Its script damages a workbench's own pieces (after 0.47.0): the host's game alone runs it. The others mark it done, with
		// what it does to its quest's objectives, in order.
		bool                        hostsBench = false;
		std::vector<StoryObjective> objectives{};  // hostsBench

		bool operator==(const StoryStage&) const = default;
	};

	// A scene or a line whose own script takes the player somewhere, with no stage doing it: everyone goes with them. The
	// plan lists those the host's game could read, and what a rules file says of one. One it doesn't list counts all the
	// same once its script moves a player (common/PluginTalks.h: the game loads a quest's scenes as late as its start).
	struct StoryTalk
	{
		std::uint32_t form = 0;
		bool          line = false;
		std::uint8_t  warn = 10;
		bool          stays = false;  // a rules file: nobody goes with the player it moves

		bool operator==(const StoryTalk&) const = default;
	};

	// An alias of a quest that every game must fill the same (common/PluginPicks.h).
	struct StoryPick
	{
		std::uint16_t alias = 0;
		bool          place = false;  // a location

		bool operator==(const StoryPick&) const = default;
	};

	// A stage a player may do after a higher one (QuestClassifier::Goals): a game past it by number takes a friend's all the
	// same while its goal is open there.
	struct StoryGoal
	{
		static constexpr std::uint16_t kNone = 0xFFFF;

		std::uint16_t stage = 0;
		std::uint16_t objective = kNone;  // the stage closes it: open while it is shown and not closed
		std::uint16_t next = kNone;       // with no objective: open until this stage, which all the goals lead to, is done. With
		                                  // one: open only up to this stage, the last the quest's own order has it done at
		bool          counted = false;    // one of several that lead to one count or check; else, with no `next`, its script does no harm late
		std::vector<std::uint16_t> after{};  // with an objective and `next`: the higher stages it comes after, ascending. While one of them waits here, it does

		auto Key() const { return std::pair{ stage, objective }; }
		bool operator==(const StoryGoal&) const = default;
	};

	// One quest of the host's plan. A plan is `count` of these with one `plan` number, sent in order, and an end (index =
	// count, no quest); a new number replaces the plan before it. count 0: the host shares no such story. A game without a
	// quest's plugin never gets that quest (FormTranslate), and tells by the end how many it lacks.
	struct StoryQuest
	{
		static constexpr std::uint8_t kAnyOrder = 1;    // a rules file: a lower stage after a higher one is news
		static constexpr std::uint8_t kTalksStay = 2;   // a rules file: nobody goes with a player its scenes and lines move, but for those listed
		static constexpr std::uint8_t kRepeats = 4;     // runs again and again, each run with picks and stages of its own (RadiantSync)
		// Shared without a plan (the base game's, an official add-on's): only the stages, scenes and lines a mod's rules file
		// speaks of, laid over our own rows (game/OverRows.h)
		static constexpr std::uint8_t kOverRows = 8;
		static constexpr std::uint8_t kOwn = 16;  // of one with kOverRows: no stage is set from another's game but those listed
		static constexpr std::uint8_t kAll = 31;

		std::uint32_t           plan = 0;
		std::uint16_t           index = 0;
		std::uint16_t           count = 0;
		std::uint32_t           quest = 0;
		std::uint64_t           fingerprint = 0;  // of the quest and its scripts in the host's files
		std::uint8_t            flags = 0;
		std::vector<StoryStage> stages;  // ascending, only those that need care
		std::vector<StoryTalk>  talks;
		std::vector<StoryPick>  picks;  // ascending by alias
		std::vector<std::uint32_t> starts;  // the plan's other quests a stage of it starts or sets, ascending
		std::vector<StoryGoal>  goals;  // ascending by stage and objective

		bool IsEnd() const { return quest == 0; }

		// What the plan says of a scene or line of this quest whose script moves a player.
		StoryTalk TalkOf(std::uint32_t a_form) const
		{
			for (const auto& t : talks) {
				if (t.form == a_form) {
					return t;
				}
			}
			StoryTalk unlisted;
			unlisted.form = a_form;
			unlisted.stays = (flags & kTalksStay) != 0;
			return unlisted;
		}

		bool operator==(const StoryQuest&) const = default;
	};

	// What a planned quest that runs once picked as it started (kReportStoryPicks, kStoryPicks): one game's, and every other
	// game starts it with those. The server keeps the first set of each quest. Empty from a game: it is to start the quest, and
	// nobody's picks are here yet, so may it pick? The server names one picker (playerId) and tells everyone.
	struct StoryPicks
	{
		std::uint32_t            playerId = 0;  // stamped by the server: whose they are, or who is to pick
		std::uint32_t            quest = 0;
		std::vector<RadiantFill> fills;  // RADIANT_UNSHARED_REF: one no other game can have

		bool operator==(const StoryPicks&) const = default;
	};

	// What a session had of a planned quest in another version of its mod than the one played now: set aside until that version
	// is back (StoryBook::Turn). In the server's session file alone, never on the wire.
	struct StoryAside
	{
		std::uint32_t           quest = 0;
		std::uint64_t           fingerprint = 0;
		std::vector<QuestStage> stages;
		StoryPicks              picks;  // no fills: none made

		bool operator==(const StoryAside&) const = default;
	};

	enum class StoryStep : std::uint8_t
	{
		kBegun,   // the script made its call: the others are warned
		kLanded,  // the doer stands where it took them, their cell loaded: the others go there
		kEnded,   // it took them nowhere (they died, or the game refused it): nobody goes
		kRuns,    // a stage's only: its script goes on here and hasn't moved its doer yet. The others wait with the stage
		kCount,
	};

	// A planned quest's scene or line takes a player somewhere (kReportStoryMove, kStoryMove). playerId is stamped by the
	// server; serial counts that player's moves. The place is told with kLanded only.
	// With the quest itself as the source it is about one of its stages, which moves the players by its own script in each
	// game: kRuns ahead of the stage's report if that script hasn't moved its doer yet, then kBegun or kEnded, never kLanded.
	struct StoryMove
	{
		std::uint32_t playerId = 0;
		std::uint32_t serial = 0;
		StoryStep     step = StoryStep::kBegun;
		std::uint32_t quest = 0;
		std::uint32_t source = 0;  // the scene or the line, or the quest: a stage's
		std::uint32_t cell = 0;    // an interior's, or 0
		std::uint32_t worldspace = 0;
		float         x = 0.0f, y = 0.0f, z = 0.0f;
		std::uint16_t stage = 0;  // a stage's only

		bool IsStage() const { return source == quest; }

		bool operator==(const StoryMove&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const StoryQuest& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.plan);
		w.U16(a_msg.index);
		w.U16(a_msg.count);
		w.U32(a_msg.quest);
		w.U64(a_msg.fingerprint);
		w.U8(a_msg.flags);
		const auto stages = (std::min)(a_msg.stages.size(), MAX_STORY_STAGES);
		w.U16(static_cast<std::uint16_t>(stages));
		for (std::size_t i = 0; i < stages; ++i) {
			const auto& s = a_msg.stages[i];
			const auto  factions = (std::min)(s.factions.size(), MAX_STORY_FACTIONS);
			w.U16(s.stage);
			w.U8(s.flags);
			w.U8(s.warn);
			w.U16(s.waits);
			w.U8(static_cast<std::uint8_t>(factions));
			for (std::size_t k = 0; k < factions; ++k) {
				w.U32(s.factions[k]);
			}
			const auto objectives = (std::min)(s.objectives.size(), MAX_STORY_OBJECTIVES);
			w.U8(s.hostsBench ? 1 : 0);
			w.U8(static_cast<std::uint8_t>(objectives));
			for (std::size_t k = 0; k < objectives; ++k) {
				w.U16(s.objectives[k].objective);
				w.U8(s.objectives[k].done ? 1 : 0);
			}
		}
		const auto talks = (std::min)(a_msg.talks.size(), MAX_STORY_TALKS);
		w.U16(static_cast<std::uint16_t>(talks));
		for (std::size_t i = 0; i < talks; ++i) {
			w.U32(a_msg.talks[i].form);
			w.U8(static_cast<std::uint8_t>((a_msg.talks[i].line ? 1 : 0) | (a_msg.talks[i].stays ? 2 : 0)));
			w.U8(a_msg.talks[i].warn);
		}
		const auto picks = (std::min)(a_msg.picks.size(), MAX_STORY_PICKS);
		w.U8(static_cast<std::uint8_t>(picks));
		for (std::size_t i = 0; i < picks; ++i) {
			w.U16(a_msg.picks[i].alias);
			w.U8(a_msg.picks[i].place ? 1 : 0);
		}
		const auto starts = (std::min)(a_msg.starts.size(), MAX_STORY_STARTS);
		w.U8(static_cast<std::uint8_t>(starts));
		for (std::size_t i = 0; i < starts; ++i) {
			w.U32(a_msg.starts[i]);
		}
		const auto goals = (std::min)(a_msg.goals.size(), MAX_STORY_GOALS);
		w.U16(static_cast<std::uint16_t>(goals));
		for (std::size_t i = 0; i < goals; ++i) {
			w.U16(a_msg.goals[i].stage);
			w.U16(a_msg.goals[i].objective);
			w.U16(a_msg.goals[i].next);
			w.U8(a_msg.goals[i].counted ? 1 : 0);
			const auto after = (std::min)(a_msg.goals[i].after.size(), std::size_t{ 0xFF });
			w.U8(static_cast<std::uint8_t>(after));
			for (std::size_t k = 0; k < after; ++k) {
				w.U16(a_msg.goals[i].after[k]);
			}
		}
		return w.Data();
	}

	inline std::optional<StoryQuest> DecodeStoryQuest(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StoryQuest msg;
		msg.plan = r.U32();
		msg.index = r.U16();
		msg.count = r.U16();
		msg.quest = r.U32();
		msg.fingerprint = r.U64();
		msg.flags = r.U8();
		const auto stages = r.U16();
		if (!r.Ok() || msg.count > MAX_STORY_QUESTS || msg.index > msg.count || (msg.index == msg.count) != msg.IsEnd() || (msg.flags & ~StoryQuest::kAll) != 0 ||
			stages > MAX_STORY_STAGES || (msg.IsEnd() && stages != 0)) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < stages && r.Ok(); ++i) {
			StoryStage s;
			s.stage = r.U16();
			s.flags = r.U8();
			s.warn = r.U8();
			s.waits = r.U16();
			const auto factions = r.U8();
			if (!r.Ok() || (s.flags & ~StoryStage::kAll) != 0 || s.warn > MAX_STORY_WARN || factions > MAX_STORY_FACTIONS || (!msg.stages.empty() && s.stage <= msg.stages.back().stage)) {
				return std::nullopt;
			}
			for (std::uint8_t k = 0; k < factions; ++k) {
				s.factions.push_back(r.U32());
			}
			const auto more = r.U8();
			const auto objectives = r.U8();
			if (!r.Ok() || more > 1 || objectives > MAX_STORY_OBJECTIVES || (more == 0 && objectives != 0)) {
				return std::nullopt;
			}
			s.hostsBench = more == 1;
			for (std::uint8_t k = 0; k < objectives; ++k) {
				const auto objective = r.U16();
				const auto done = r.U8();
				if (!r.Ok() || done > 1) {
					return std::nullopt;
				}
				s.objectives.push_back({ objective, done == 1 });
			}
			msg.stages.push_back(std::move(s));
		}
		const auto talks = r.U16();
		if (!r.Ok() || talks > MAX_STORY_TALKS || (msg.IsEnd() && talks != 0)) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < talks && r.Ok(); ++i) {
			StoryTalk  t;
			t.form = r.U32();
			const auto bits = r.U8();
			t.line = (bits & 1) != 0;
			t.stays = (bits & 2) != 0;
			t.warn = r.U8();
			if (!r.Ok() || t.form == 0 || bits > 3 || t.warn > MAX_STORY_WARN) {
				return std::nullopt;
			}
			msg.talks.push_back(t);
		}
		const auto picks = r.U8();
		if (!r.Ok() || picks > MAX_STORY_PICKS || (msg.IsEnd() && picks != 0)) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < picks && r.Ok(); ++i) {
			StoryPick p;
			p.alias = r.U16();
			const auto bits = r.U8();
			p.place = bits == 1;
			if (!r.Ok() || bits > 1 || (!msg.picks.empty() && p.alias <= msg.picks.back().alias)) {
				return std::nullopt;
			}
			msg.picks.push_back(p);
		}
		const auto starts = r.U8();
		if (!r.Ok() || starts > MAX_STORY_STARTS || (msg.IsEnd() && starts != 0)) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < starts && r.Ok(); ++i) {
			msg.starts.push_back(r.U32());
			if (!r.Ok() || !IsShareableRef(msg.starts.back())) {
				return std::nullopt;
			}
		}
		const auto goals = r.U16();
		if (!r.Ok() || goals > MAX_STORY_GOALS || (msg.IsEnd() && goals != 0)) {
			return std::nullopt;
		}
		std::size_t afterAll = 0;
		for (std::uint16_t i = 0; i < goals && r.Ok(); ++i) {
			StoryGoal g;
			g.stage = r.U16();
			g.objective = r.U16();
			g.next = r.U16();
			const auto bits = r.U8();
			g.counted = bits == 1;
			const auto after = r.U8();
			for (std::uint8_t k = 0; k < after && r.Ok(); ++k) {
				g.after.push_back(r.U16());
			}
			afterAll += g.after.size();
			// only one late by its quest's own order comes after others, and it always does: all of them higher, none past `next`
			const bool own = g.objective != StoryGoal::kNone && g.next != StoryGoal::kNone;
			if (!r.Ok() || afterAll > MAX_STORY_AFTER || own == g.after.empty() ||
				(own && (g.after.front() <= g.stage || g.after.back() > g.next || std::ranges::adjacent_find(g.after, std::greater_equal{}) != g.after.end()))) {
				return std::nullopt;
			}
			// one with no objective is a count's, and says which stage the count sets
			const bool told = g.objective != StoryGoal::kNone ? g.next == StoryGoal::kNone || (!g.counted && g.next > g.stage) : g.counted && g.next != StoryGoal::kNone;
			if (!r.Ok() || bits > 1 || !told || (!msg.goals.empty() && g.Key() <= msg.goals.back().Key())) {
				return std::nullopt;
			}
			msg.goals.push_back(g);
		}
		// what is laid over our own rows says nothing of how the quest starts, and only it leaves a part to them, or the quest to
		// each player
		const bool over = (msg.flags & StoryQuest::kOverRows) != 0;
		if (over ? (msg.flags & StoryQuest::kRepeats) || !msg.picks.empty() || !msg.starts.empty() || !msg.goals.empty() :
		           (msg.flags & StoryQuest::kOwn) || std::ranges::any_of(msg.stages, [](const StoryStage& s) { return (s.flags & (StoryStage::kRowMoves | StoryStage::kCalm)) != 0; })) {
			return std::nullopt;
		}
		return r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	// A dedicated server has no game to read the mods with, so a player's makes the plan: kStoryOffer, kStoryAsk. Any server's
	// kStoryAsk with a number asks for nothing: so many quests of the plan are another version's than when the session was last
	// played, and what it had of them is dropped.
	struct StoryOffer
	{
		std::uint16_t changed = 0;

		bool operator==(const StoryOffer&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const StoryOffer& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U16(a_msg.changed);
		return w.Data();
	}

	inline std::optional<StoryOffer> DecodeStoryOffer(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		const StoryOffer msg{ r.U16() };
		return r.AtEnd() && msg.changed <= MAX_STORY_QUESTS ? std::optional{ msg } : std::nullopt;
	}

	// The built piece an alias of a shared quest holds in the host's game (common/AliasPieces.h): told by the host's game, by the
	// server to the others. builder: who built it, as a WorkshopItem's playerId tells it; the host's own is 0 from its game.
	// A ref of 0: it holds none any more. A quest of 0: no alias holds any (the host's game left).
	struct AliasPiece
	{
		std::uint32_t quest = 0;
		std::uint32_t alias = 0;
		std::uint32_t builder = 0;
		std::uint32_t ref = 0;  // made at run time

		bool operator==(const AliasPiece&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const AliasPiece& a_msg)
	{
		Writer w{ MessageType::kAliasPiece };
		w.U32(a_msg.quest);
		w.U32(a_msg.alias);
		w.U32(a_msg.builder);
		w.U32(a_msg.ref);
		return w.Data();
	}

	inline std::optional<AliasPiece> DecodeAliasPiece(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		AliasPiece msg;
		msg.quest = r.U32();
		msg.alias = r.U32();
		msg.builder = r.U32();
		msg.ref = r.U32();
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		if (msg.quest == 0) {
			return msg == AliasPiece{} ? std::optional{ msg } : std::nullopt;
		}
		const bool piece = msg.ref == 0 ? msg.builder == 0 : (msg.ref >> 24) == 0xFF && msg.ref != 0xFFFFFFFF;
		return IsShareableRef(msg.quest) && msg.alias <= MAX_ALIAS && piece ? std::optional{ msg } : std::nullopt;
	}

	// A story choice that shuts another out (common/StoryChoices.h: which, and which side). number: the sender's own for this ask,
	// never 0; the answer carries it. A side of StoryChoices::NO_SIDE: the yes they had isn't needed any more (number 0).
	struct ChoiceAsk
	{
		std::uint16_t number = 0;
		std::uint8_t  choice = 0;
		std::uint8_t  side = 0;

		bool operator==(const ChoiceAsk&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const ChoiceAsk& a_msg)
	{
		Writer w{ MessageType::kAskChoice };
		w.U16(a_msg.number);
		w.U8(a_msg.choice);
		w.U8(a_msg.side);
		return w.Data();
	}

	inline std::optional<ChoiceAsk> DecodeChoiceAsk(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		ChoiceAsk msg;
		msg.number = r.U16();
		msg.choice = r.U8();
		msg.side = r.U8();
		const bool back = msg.side == StoryChoices::NO_SIDE;
		return r.AtEnd() && back == (msg.number == 0) && StoryChoices::Is(msg.choice, back ? 0 : msg.side) ? std::optional{ msg } : std::nullopt;
	}

	// The server's answer: the side that stands (the one asked for: go ahead) and who took it, 0 when nobody can be named. A side
	// of StoryChoices::NO_SIDE, with number 0: the choice the receiver was refused is open again.
	struct ChoiceAnswer
	{
		std::uint16_t number = 0;
		std::uint8_t  choice = 0;
		std::uint8_t  side = 0;
		std::uint32_t playerId = 0;

		bool operator==(const ChoiceAnswer&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const ChoiceAnswer& a_msg)
	{
		Writer w{ MessageType::kChoiceAnswer };
		w.U16(a_msg.number);
		w.U8(a_msg.choice);
		w.U8(a_msg.side);
		w.U32(a_msg.playerId);
		return w.Data();
	}

	inline std::optional<ChoiceAnswer> DecodeChoiceAnswer(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		ChoiceAnswer msg;
		msg.number = r.U16();
		msg.choice = r.U8();
		msg.side = r.U8();
		msg.playerId = r.U32();
		const bool open = msg.side == StoryChoices::NO_SIDE;
		return r.AtEnd() && open == (msg.number == 0) && (!open || msg.playerId == 0) && StoryChoices::Is(msg.choice, open ? 0 : msg.side) ? std::optional{ msg } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const StoryPicks& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.quest);
		const auto fills = (std::min)(a_msg.fills.size(), MAX_STORY_PICKS);
		w.U8(static_cast<std::uint8_t>(fills));
		for (std::size_t i = 0; i < fills; ++i) {
			w.U16(static_cast<std::uint16_t>(a_msg.fills[i].alias));
			w.U8(a_msg.fills[i].kind);
			w.U32(a_msg.fills[i].form);
		}
		return w.Data();
	}

	inline std::optional<StoryPicks> DecodeStoryPicks(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StoryPicks msg;
		msg.playerId = r.U32();
		msg.quest = r.U32();
		const auto fills = r.U8();
		if (!r.Ok() || !IsShareableRef(msg.quest) || fills > MAX_STORY_PICKS) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < fills && r.Ok(); ++i) {
			RadiantFill f;
			f.alias = r.U16();
			f.kind = r.U8();
			f.form = r.U32();
			// as a radiant's (DecodeRadiantStart), but what the other side can't name is told as that for a place too
			const bool known = f.form == 0 || f.form == RADIANT_UNSHARED_REF || (f.kind == 0 ? IsActorRef(f.form) || f.form == PLAYER_REF_ID : IsShareableRef(f.form));
			if (!r.Ok() || f.kind > 1 || !known || (!msg.fills.empty() && f.alias <= msg.fills.back().alias)) {
				return std::nullopt;
			}
			msg.fills.push_back(f);
		}
		return r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const StoryMove& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.serial);
		w.U8(static_cast<std::uint8_t>(a_msg.step));
		w.U32(a_msg.quest);
		w.U32(a_msg.source);
		w.U32(a_msg.cell);
		w.U32(a_msg.worldspace);
		w.F32(a_msg.x);
		w.F32(a_msg.y);
		w.F32(a_msg.z);
		w.U16(a_msg.stage);
		return w.Data();
	}

	inline std::optional<StoryMove> DecodeStoryMove(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StoryMove msg;
		msg.playerId = r.U32();
		msg.serial = r.U32();
		const auto step = r.U8();
		msg.step = static_cast<StoryStep>(step);
		msg.quest = r.U32();
		msg.source = r.U32();
		msg.cell = r.U32();
		msg.worldspace = r.U32();
		msg.x = r.F32();
		msg.y = r.F32();
		msg.z = r.F32();
		msg.stage = r.U16();
		if (!r.AtEnd() || step >= static_cast<std::uint8_t>(StoryStep::kCount) || msg.quest == 0 || msg.source == 0 || !std::isfinite(msg.x) || !std::isfinite(msg.y) || !std::isfinite(msg.z)) {
			return std::nullopt;
		}
		if (msg.IsStage() ? msg.step == StoryStep::kLanded : (msg.step == StoryStep::kRuns || msg.stage != 0)) {
			return std::nullopt;
		}
		// Landed somewhere: a cell or a worldspace, and no farther than a map goes.
		constexpr float MAP_EDGE = 1.0e7f;
		if (msg.step == StoryStep::kLanded && ((msg.cell == 0 && msg.worldspace == 0) || std::abs(msg.x) > MAP_EDGE || std::abs(msg.y) > MAP_EDGE || std::abs(msg.z) > MAP_EDGE)) {
			return std::nullopt;
		}
		return msg;
	}
}
