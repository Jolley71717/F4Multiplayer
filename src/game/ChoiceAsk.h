#pragma once

#include "Protocol.h"
#include "StoryChoices.h"
#include "StoryWire.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Our player makes a story choice that shuts another out (common/StoryChoices.h): this game asks the server first, and what
// makes the choice here waits for the answer. Yes: it goes on as it would have. No: it is left undone, and the player is told
// who chose first. Kept free of the game so it can be tested (tests/ChoiceAskTests.cpp); the game's part is ChoiceAsk.cpp.
//
// Two things wait. A script's own call for a stage: the script sleeps until the call is made for it or answered. And a message
// box's button, where by its stage it is too late to say no (the Brotherhood's vertibird is in the air by then): the script
// that showed the box sleeps until it is told which button was pressed.
//
// Nothing waits for longer than ANSWER_WAIT: with no answer, or no link, the choice is made as it is in a game alone. Nothing
// that waits goes into a save, and nothing is called for a script from before a load.
namespace ChoiceAsk
{
	using Clock = std::chrono::steady_clock;
	using Protocol::ChoiceAnswer;
	using StoryChoices::CHOICES;
	using StoryChoices::NO_SIDE;

	inline constexpr auto ANSWER_WAIT = std::chrono::seconds(5);
	// From the yes at the box until the player is seen aboard: its script does that at once, and a slow game gets its time.
	inline constexpr auto ABOARD_WAIT = std::chrono::seconds(30);
	// From a friend's stage being given to the game to set until it reads done.
	inline constexpr auto FRIENDS_FOR = std::chrono::seconds(10);

	// The stage whose script counts what the player did and never tries again (the last of Lorenzo's buttons stays pressed):
	// refused, it is kept, and asked for again when the choice is open.
	[[nodiscard]] constexpr bool OnlyOnce(std::uint32_t a_quest, std::uint16_t a_stage) { return a_quest == StoryChoices::CABOT_HOUSE && a_stage == 1210; }

	// Set by a timer, not by something the player does: they aren't told it was refused.
	[[nodiscard]] constexpr bool ByTimer(std::uint32_t a_quest, std::uint16_t a_stage) { return a_quest == StoryChoices::CABOT_HOUSE && a_stage == 1270; }

	// Nobody can try it again in a game loaded from a save that lacks it: made as the save comes, not left for the answer.
	[[nodiscard]] constexpr bool LostBySave(std::uint32_t a_quest, std::uint16_t a_stage) { return OnlyOnce(a_quest, a_stage) || ByTimer(a_quest, a_stage); }

	// With nobody to ask for so long, without a break, what was refused is our player's to have after all: the friend who was first
	// left without doing it, and no game is there to say that the choice is open. A link that fails comes back sooner.
	inline constexpr auto ALONE_FOR = std::chrono::seconds(10);

	// A choice as this game has it now.
	struct Facts
	{
		bool                alone = false;  // in the world, and nobody to ask. Neither this nor asks: a loading screen
		bool                asks = false;  // in a session that shares the story and the choice's quests, with a friend there, in the world
		std::array<bool, StoryChoices::MAX_SIDES> done{};  // a stage of that side is done here
		bool                aboard = false;  // what a side held until given back (Holds::kUntilGiven) is for is under way here
	};
	using AllFacts = std::array<Facts, CHOICES.size()>;

	[[nodiscard]] constexpr bool AnyDone(const Facts& a_facts) { return std::ranges::contains(a_facts.done, true); }

	// Whether a side of it could still be asked for here. One that may be made again: as long as one is left.
	[[nodiscard]] constexpr bool CouldAsk(std::uint8_t a_choice, const Facts& a_facts)
	{
		if (!a_facts.asks) {
			return false;
		}
		const auto done = static_cast<std::size_t>(std::ranges::count(a_facts.done, true));
		return CHOICES[a_choice].again ? done < CHOICES[a_choice].sides.size() : done == 0;
	}

	// What waits for an answer.
	struct Waits
	{
		enum class What : std::uint8_t
		{
			kScript,  // a script's call for a stage, its stack asleep
			kBox,     // a box's first button, pressed
			kOurs,    // a stage no script waits for any more: set by us on a yes
		};

		What          what = What::kScript;
		std::uint32_t id = 0;  // the script's stack, or the box's number
		std::uint32_t quest = 0;
		std::uint16_t stage = 0;

		bool operator==(const Waits&) const = default;
	};

	struct Act
	{
		enum class Do : std::uint8_t
		{
			kGo,     // the call is made, the button counts
			kNo,     // the script is told that its stage wasn't set, or that the box's other button was pressed
			kLeave,  // before a save: the script is told its stage was set, and the ask goes on without it
		};

		Do    what = Do::kGo;
		Waits who;

		bool operator==(const Act&) const = default;
	};

	// For the player: who has the choice (0: nobody to name), and which side.
	struct Told
	{
		std::uint8_t  choice = 0;
		std::uint8_t  side = 0;
		std::uint32_t playerId = 0;

		bool operator==(const Told&) const = default;
	};

	struct Out
	{
		std::vector<Protocol::ChoiceAsk> send;
		std::vector<Act>                 acts;
		std::vector<Told>                told;
		std::vector<std::string>         log;
	};

	// What becomes of a call as it is made.
	enum class Gate : std::uint8_t
	{
		kAlone,     // nobody to ask, or nobody the choice matters to
		kReported,  // a stage that is never held
		kSettled,   // a side is done here already: the game's own scripts know what that leaves (Lorenzo's door opens once he is dead)
		kFriends,   // a friend's stage is being set here, and this is its doing
		kOurs,      // the choice is ours
		kAsked,     // waits: we ask
		kWaits,     // waits for the ask under way
		kRefused,   // a no at once
	};

	[[nodiscard]] constexpr bool Goes(Gate a_gate) { return a_gate < Gate::kAsked; }

	[[nodiscard]] constexpr std::string_view Words(Gate a_gate)
	{
		switch (a_gate) {
		case Gate::kAlone:
			return "goes on, nobody to ask";
		case Gate::kReported:
			return "goes on, never held";
		case Gate::kSettled:
			return "goes on, the choice is settled here";
		case Gate::kFriends:
			return "goes on, a friend's stage did it";
		case Gate::kOurs:
			return "goes on, the choice is ours";
		case Gate::kAsked:
			return "waits, the server is asked";
		case Gate::kWaits:
			return "waits for the ask under way";
		case Gate::kRefused:
			return "refused, the other side was first";
		}
		return "";
	}

	class Asker
	{
	public:
		// A script calls for a stage of the list.
		Gate OnStage(const StoryChoices::Place& a_place, const Waits& a_who, const Facts& a_facts, Clock::time_point a_now, Out& a_out)
		{
			if (a_place.asked == StoryChoices::Stage::Asked::kReported) {
				return Gate::kReported;
			}
			return Enter(a_place.choice, a_place.side, a_who, a_facts, a_now, a_out);
		}

		// The button that makes the choice was pressed in a box.
		Gate OnBox(std::uint8_t a_choice, std::uint8_t a_side, std::uint32_t a_box, const Facts& a_facts, Clock::time_point a_now, Out& a_out)
		{
			return Enter(a_choice, a_side, { .what = Waits::What::kBox, .id = a_box }, a_facts, a_now, a_out);
		}

		void OnAnswer(const ChoiceAnswer& a_answer, const AllFacts& a_facts, Clock::time_point a_now, Out& a_out)
		{
			if (a_answer.choice >= rows.size()) {
				return;
			}
			auto& row = rows[a_answer.choice];
			if (a_answer.number == 0) {
				a_out.log.push_back(std::format("story choice {} is open again", a_answer.choice));
				row.due = true;  // Frame asks for what was refused
				return;
			}
			if (!row.ask || row.ask->number != a_answer.number) {
				// For an ask taken back, or one we went ahead without. That one's yes is what we acted on; its no means a friend has it.
				if (row.ahead && row.ahead->number == a_answer.number) {
					if (const auto ours = std::exchange(row.ahead, std::nullopt)->side; a_answer.side != ours) {
						if (row.mine) {  // not done yet
							row.mine.reset();
							row.due = false;
						}
						a_out.log.push_back(std::format("story choice {}: player {} had chosen before we went ahead: both stand", a_answer.choice, a_answer.playerId));
					}
				}
				return;
			}
			const auto& facts = a_facts[a_answer.choice];
			// The yes is from before: a friend's stage of the other side may have come since.
			const auto against = Against(a_answer.choice, row.ask->side, facts, a_now);
			if (a_answer.side != row.ask->side) {
				No(a_answer.choice, a_answer.side, a_answer.playerId, a_out);
			} else if (against) {
				No(a_answer.choice, *against, 0, a_out);
			} else {
				Yes(a_answer.choice, a_now, a_out);
			}
		}

		// Each frame in the world.
		void Frame(const AllFacts& a_facts, Clock::time_point a_now, Out& a_out)
		{
			for (std::uint8_t c = 0; c < rows.size(); ++c) {
				auto&       row = rows[c];
				const auto& facts = a_facts[c];
				if (row.ask) {
					if (const auto against = Against(c, row.ask->side, facts, a_now)) {
						No(c, *against, 0, a_out);
					} else if (Taken(row, row.ask->side, facts, a_now)) {
						Yes(c, a_now, a_out);
					} else if (facts.alone) {
						a_out.log.push_back(std::format("story choice {}: the last friend left, so it is made without an answer", c));
						row.ahead = Ahead{ row.ask->number, row.ask->side };
						Yes(c, a_now, a_out);
					} else if (a_now - row.ask->at >= ANSWER_WAIT) {
						a_out.log.push_back(std::format("story choice {}: no answer in {} s, so it is made without one", c, std::chrono::seconds(ANSWER_WAIT).count()));
						row.ahead = Ahead{ row.ask->number, row.ask->side };
						Yes(c, a_now, a_out);
					}
				}
				if (CHOICES[c].again ? row.mine && facts.done[row.mine->side] : AnyDone(facts)) {  // the stage settles it, with the server too
					row.mine.reset();
					row.again.reset();
				}
				if (!facts.alone) {
					row.aloneSince.reset();
				} else if (!row.aloneSince) {
					row.aloneSince = a_now;
				}
				if (row.again && !row.ask && row.aloneSince && a_now - *row.aloneSince >= ALONE_FOR) {
					a_out.log.push_back(std::format("story choice {}: nobody is left to ask, so what was refused is done after all", c));
					a_out.acts.push_back({ Act::Do::kGo, row.again->second });
					row.again.reset();
				}
				Keep(c, facts, a_now, a_out);
				if (!facts.asks || (facts.aboard && !row.aboard)) {
					row.due = true;
				}
				row.aboard = facts.aboard;
				if (!facts.asks || !row.due || row.ask || AnyDone(facts)) {
					continue;
				}
				if (row.again) {
					const auto [side, who] = *row.again;
					Ask(c, side, { who }, false, a_now, a_out);
				} else if (const auto side = UntilGiven(c); side && facts.aboard && !row.mine) {
					Ask(c, *side, {}, true, a_now, a_out);
				}
			}
		}

		// A friend's stage of the list is given to the game to set.
		void FriendSets(const StoryChoices::Place& a_place, Clock::time_point a_now) { rows[a_place.choice].friends[a_place.side] = a_now + FRIENDS_FOR; }

		// Nobody answers any more: what waits goes ahead. The server lets go of what this game held.
		void LinkLost(Out& a_out)
		{
			for (std::uint8_t c = 0; c < rows.size(); ++c) {
				auto& row = rows[c];
				if (const auto ask = std::exchange(row.ask, std::nullopt)) {
					a_out.log.push_back(std::format("story choice {}: the link is gone, so it is made without an answer", c));
					Do(*ask, Act::Do::kGo, a_out);
					row.again.reset();
				}
				row.mine.reset();
				row.ahead.reset();
				row.due = true;
			}
		}

		// Another session's holds and stages are none of the next one's. What was refused is still undone in this world: kept until
		// a side is done, it is asked for in the next session or done alone.
		void SessionOver(Out& a_out)
		{
			LinkLost(a_out);
			for (auto& row : rows) {
				auto again = std::move(row.again);
				row = {};
				row.again = std::move(again);
			}
		}

		// No script that waits goes into a save. One that waits for its stage is told it was set, and the ask goes on without it.
		// One whose box was pressed is told the other button, and what was asked is given back: the player can use it again.
		// A stage that a game loaded from this save could never reach again (LostBySave) is made now instead, so the save has it:
		// the choice is made as with no answer. Only where a call may be made (a_calls, the main thread).
		void BeforeSave(bool a_calls, Clock::time_point a_now, Out& a_out)
		{
			for (std::uint8_t c = 0; c < rows.size(); ++c) {
				auto& row = rows[c];
				if (!row.ask) {
					continue;
				}
				std::vector<Waits> left;
				bool               box = false, made = false;
				for (auto who : row.ask->waits) {
					if (who.what == Waits::What::kBox) {
						box = true;
						a_out.acts.push_back({ Act::Do::kNo, who });
						continue;
					}
					if (who.what == Waits::What::kScript) {
						if (LostBySave(who.quest, who.stage)) {
							if (a_calls) {
								made = true;
								a_out.acts.push_back({ Act::Do::kGo, who });
								continue;
							}
							a_out.log.push_back(std::format("story choice {}: stage {} can't be made for the save off the main thread, so the save lacks it", c, who.stage));
						}
						a_out.acts.push_back({ Act::Do::kLeave, who });
						who.what = Waits::What::kOurs;
						who.id = 0;
					}
					if (std::ranges::find(left, who) == left.end()) {
						left.push_back(who);
					}
				}
				row.ask->waits = std::move(left);
				if (made) {
					a_out.log.push_back(std::format("story choice {}: a save comes, so it is made without an answer", c));
					row.ahead = Ahead{ row.ask->number, row.ask->side };
					Yes(c, a_now, a_out);
					continue;
				}
				if (box && row.ask->waits.empty()) {
					row.ask.reset();
					GiveBack(c, a_out);
				}
			}
		}

		// The world is replaced: its scripts are gone, and nothing is called for them. The server frees what we held at the load's
		// own request for the world.
		void Loading() { rows = {}; }

		// Something that was refused is kept to be asked for or done (Frame), in a session or not.
		[[nodiscard]] bool Keeps() const
		{
			return std::ranges::any_of(rows, [](const Row& a_row) { return a_row.again.has_value(); });
		}

		[[nodiscard]] std::size_t Waiting() const
		{
			std::size_t count = 0;
			for (const auto& row : rows) {
				count += row.ask ? row.ask->waits.size() : 0;
			}
			return count;
		}

	private:
		struct Pending
		{
			std::uint16_t      number = 0;
			std::uint8_t       side = 0;
			bool               quiet = false;  // the player is aboard already: a no changes nothing
			Clock::time_point  at{};
			std::vector<Waits> waits;
		};

		struct Mine
		{
			std::uint8_t      side = 0;
			Clock::time_point until{};       // as long as the server holds it, counted from the ask; until seen aboard for one held until given back
			bool              aboard = false;
		};

		// The ask we went ahead without an answer to.
		struct Ahead
		{
			std::uint16_t number = 0;
			std::uint8_t  side = 0;
		};

		struct Row
		{
			std::optional<Pending>                         ask;
			std::optional<Mine>                            mine;
			std::optional<std::pair<std::uint8_t, Waits>>  again;  // refused, and nothing in the game tries it again (OnlyOnce): the side, and the stage
			std::array<Clock::time_point, StoryChoices::MAX_SIDES> friends{};  // a friend's stage of that side is being set here, until then
			std::optional<Ahead>                           ahead;
			bool                                           due = true;  // what has no script to ask for it may be asked now
			bool                                           aboard = false;
			std::optional<Clock::time_point>               aloneSince;
		};

		[[nodiscard]] static constexpr bool IsUntilGiven(std::uint8_t a_choice, std::uint8_t a_side) { return CHOICES[a_choice].sides[a_side].holds == StoryChoices::Holds::kUntilGiven; }

		[[nodiscard]] static constexpr std::optional<std::uint8_t> UntilGiven(std::uint8_t a_choice)
		{
			for (std::uint8_t s = 0; s < CHOICES[a_choice].sides.size(); ++s) {
				if (IsUntilGiven(a_choice, s)) {
					return s;
				}
			}
			return std::nullopt;
		}

		[[nodiscard]] static bool Taken(const Row& a_row, std::uint8_t a_side, const Facts& a_facts, Clock::time_point a_now) { return a_facts.done[a_side] || a_now < a_row.friends[a_side]; }

		// Another side that a friend has here already. None for a choice that may be made again: whose stands, the server says.
		[[nodiscard]] std::optional<std::uint8_t> Against(std::uint8_t a_choice, std::uint8_t a_side, const Facts& a_facts, Clock::time_point a_now) const
		{
			for (std::uint8_t s = 0; s < CHOICES[a_choice].sides.size() && !CHOICES[a_choice].again; ++s) {
				if (s != a_side && Taken(rows[a_choice], s, a_facts, a_now)) {
					return s;
				}
			}
			return std::nullopt;
		}

		Gate Enter(std::uint8_t a_choice, std::uint8_t a_side, const Waits& a_who, const Facts& a_facts, Clock::time_point a_now, Out& a_out)
		{
			if (!a_facts.asks || !StoryChoices::Is(a_choice, a_side)) {
				return Gate::kAlone;
			}
			auto& row = rows[a_choice];
			if (CHOICES[a_choice].again ? a_facts.done[a_side] : AnyDone(a_facts)) {
				return Gate::kSettled;
			}
			if (Taken(row, a_side, a_facts, a_now)) {
				return Gate::kFriends;
			}
			if (const auto against = Against(a_choice, a_side, a_facts, a_now)) {
				Refuse(a_choice, a_side, a_who);
				if (!ByTimer(a_who.quest, a_who.stage)) {
					a_out.told.push_back({ a_choice, *against, 0 });
				}
				return Gate::kRefused;
			}
			if (row.mine && row.mine->side == a_side) {
				return Gate::kOurs;
			}
			if (row.ask) {
				if (row.ask->side != a_side) {  // two at once in one game: the first stands
					Refuse(a_choice, a_side, a_who);
					return Gate::kRefused;
				}
				row.ask->waits.push_back(a_who);
				row.ask->quiet = false;
				return Gate::kWaits;
			}
			if (row.mine) {
				// The other side is ours and our player thinks again. Given back ahead of the ask: after it, the server would let go of
				// what the ask brought.
				row.mine.reset();
				GiveBack(a_choice, a_out);
			}
			Ask(a_choice, a_side, { a_who }, false, a_now, a_out);
			return Gate::kAsked;
		}

		void Ask(std::uint8_t a_choice, std::uint8_t a_side, std::vector<Waits> a_waits, bool a_quiet, Clock::time_point a_now, Out& a_out)
		{
			if (++lastNumber == 0) {  // 0 is no ask's
				++lastNumber;
			}
			auto& row = rows[a_choice];
			row.ask = Pending{ lastNumber, a_side, a_quiet, a_now, std::move(a_waits) };
			row.due = false;
			a_out.send.push_back({ lastNumber, a_choice, a_side });
		}

		void Yes(std::uint8_t a_choice, Clock::time_point a_now, Out& a_out)
		{
			auto&      row = rows[a_choice];
			const auto ask = std::exchange(row.ask, std::nullopt);
			row.mine = Mine{ ask->side, IsUntilGiven(a_choice, ask->side) ? a_now + ABOARD_WAIT : ask->at + StoryChoices::HOLD_FOR };
			row.again.reset();
			Do(*ask, Act::Do::kGo, a_out);
		}

		// a_stands: the side that has it.
		void No(std::uint8_t a_choice, std::uint8_t a_stands, std::uint32_t a_playerId, Out& a_out)
		{
			auto&      row = rows[a_choice];
			const auto ask = std::exchange(row.ask, std::nullopt);
			bool       player = false;
			for (const auto& who : ask->waits) {
				Refuse(a_choice, ask->side, who);
				player |= who.what != Waits::What::kOurs && !ByTimer(who.quest, who.stage);
			}
			row.due = false;
			Do(*ask, Act::Do::kNo, a_out);
			if (player) {
				a_out.told.push_back({ a_choice, a_stands, a_playerId });
			}
			if (ask->quiet) {
				a_out.log.push_back(std::format("story choice {}: player {} has the other side, and ours is under way already: both stand", a_choice, a_playerId));
			}
		}

		void Refuse(std::uint8_t a_choice, std::uint8_t a_side, const Waits& a_who)
		{
			auto& row = rows[a_choice];
			row.due = false;
			if (a_who.what != Waits::What::kBox && OnlyOnce(a_who.quest, a_who.stage)) {
				row.again.emplace(a_side, Waits{ .what = Waits::What::kOurs, .quest = a_who.quest, .stage = a_who.stage });
			}
		}

		// What we hold: until the server lets it go by itself, or given back once what it was for is over.
		void Keep(std::uint8_t a_choice, const Facts& a_facts, Clock::time_point a_now, Out& a_out)
		{
			auto& row = rows[a_choice];
			if (!row.mine) {
				return;
			}
			if (!IsUntilGiven(a_choice, row.mine->side)) {
				if (a_now >= row.mine->until) {
					row.mine.reset();
				}
				return;
			}
			if (a_facts.aboard) {
				row.mine->aboard = true;
			} else if (row.mine->aboard || a_now >= row.mine->until) {
				row.mine.reset();
				GiveBack(a_choice, a_out);
			}
		}

		static void GiveBack(std::uint8_t a_choice, Out& a_out) { a_out.send.push_back({ 0, a_choice, NO_SIDE }); }

		static void Do(const Pending& a_ask, Act::Do a_what, Out& a_out)
		{
			for (const auto& who : a_ask.waits) {
				a_out.acts.push_back({ a_what, who });
			}
		}

		std::array<Row, CHOICES.size()> rows;
		std::uint16_t                   lastNumber = 0;  // never begun again: an old answer fits no new ask
	};

	// A script's call for a stage of the list that came on another thread than the main one. The VM's update runs on one of the
	// game's job threads too (the rig, 2027-01-01: every stage of Lorenzo's room was called for from one), and the asking is the
	// main thread's alone: the script sleeps until the next frame decides it. Any thread.
	class CalledElsewhere
	{
	public:
		struct Call
		{
			std::uint32_t quest = 0;
			std::uint16_t stage = 0;
			std::uint32_t stack = 0;
			std::string   by;

			bool operator==(const Call&) const = default;
		};

		// The choices to ask about now, a bit each. None: every call goes on as the game has it.
		void Open(std::uint32_t a_choices)
		{
			const std::lock_guard l{ lock };
			open = a_choices;
		}

		// Whether the call is kept for the main thread, its script asleep. Looked at and kept in one go, so that none comes in
		// behind a save or a load that has shut it.
		[[nodiscard]] bool Keep(std::uint8_t a_choice, Call a_call)
		{
			const std::lock_guard l{ lock };
			if ((open >> a_choice & 1) == 0) {
				return false;
			}
			calls.push_back(std::move(a_call));
			return true;
		}

		// Shut until opened again: what waited, in its order, to be decided (a save) or dropped (a load).
		[[nodiscard]] std::vector<Call> Shut()
		{
			const std::lock_guard l{ lock };
			open = 0;
			return std::exchange(calls, {});
		}

		[[nodiscard]] std::vector<Call> Take()
		{
			const std::lock_guard l{ lock };
			return std::exchange(calls, {});
		}

	private:
		std::mutex        lock;
		std::uint32_t     open = 0;
		std::vector<Call> calls;
	};
	static_assert(CHOICES.size() <= 32);

	// Which of the boxes that wait to be shown a script's call has just queued: the one whose callback is the game's own for a
	// script's box (a_scripts, its vtable) and keeps that call's stack. Not by its place: the game sorts them, a script's box behind
	// the others (MessageMenuManager::QueueMessage +1078F50, ID 2249457). None when no box is, or more than one.
	// a_vtable(k): of the k-th box's callback, 0 with none. a_stack(k): asked of a script's box alone, no other has one.
	template <class VtableOf, class StackOf>
	[[nodiscard]] std::optional<std::size_t> BoxOf(std::size_t a_count, std::uintptr_t a_scripts, std::uint32_t a_call, VtableOf&& a_vtable, StackOf&& a_stack)
	{
		std::optional<std::size_t> found;
		for (std::size_t k = 0; k < a_count; ++k) {
			if (a_vtable(k) != a_scripts || a_stack(k) != a_call) {
				continue;
			}
			if (found) {
				return std::nullopt;
			}
			found = k;
		}
		return found;
	}

	// ---- The game's side (ChoiceAsk.cpp). Main thread, but for Lists, StageCalled, WrapsBox and WrapBox ----

	// Whether it is a stage of the list: a_quest is the quest's form id here, as for the two after it. Any thread.
	[[nodiscard]] bool Lists(std::uint32_t a_quest, std::uint32_t a_stage);

	// What becomes of a script's call for a stage of the list (StoryNatives.cpp, where each such call passes): made now, made or
	// answered later by us, or answered false now. a_by: what called, for the log. Any thread (CalledElsewhere).
	enum class Verdict : std::uint8_t
	{
		kCall,
		kHeld,
		kRefused,
	};
	Verdict StageCalled(std::uint32_t a_quest, std::uint16_t a_stage, std::uint32_t a_stack, const std::string& a_by);

	// A friend's stage is about to be set here.
	void FriendStage(std::uint32_t a_quest, std::uint16_t a_stage);

	// Whether a box a script shows now makes a choice by its first button, and there is somebody to ask. No while the UI isn't
	// settled (Hud::IsSettled): the box is the game's alone then, and the choice asked for once the player is aboard. Any thread.
	[[nodiscard]] bool WrapsBox(std::uint32_t a_message, std::string_view a_script);
	// It has been queued by the call of this stack: it answers through us. Any thread.
	void WrapBox(std::uint32_t a_stack);

	void OnAnswer(const ChoiceAnswer& a_answer);
	void Frame(bool a_inSession);
	void LinkLost();
	void SessionOver();
	void BeforeSave();
	// A load begins, or a new game. Nothing is asked until Loaded.
	void Loading();
	// The world is loaded, and the session has asked for its changes: the server lets go of our choices as it hears that, so what
	// this world still stands by is asked for behind it.
	void Loaded();
	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing();
}
