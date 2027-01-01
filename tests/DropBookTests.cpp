// The game-free half of giving items by dropping them: what may be given, when a dropped item has come to rest, our
// player's claims, and the co-save record of what our world holds of the session's transfers.

#include "Test.h"

#include "game/DropBook.h"

using namespace std::chrono_literals;

namespace
{
	using DropBook::Givable;
	using DropBook::ItemFacts;
	using LootScope::Item;

	ItemFacts Facts(Item a_kind, std::int32_t a_count = 1)
	{
		ItemFacts facts;
		facts.kind = a_kind;
		facts.count = a_count;
		return facts;
	}
}

TEST("drop book: weapons, armor, ammo, aid and junk are given; keys, notes, books and featured items are everyone's own")
{
	for (const auto kind : { Item::kWeapon, Item::kArmor, Item::kAmmo, Item::kAid, Item::kMisc, Item::kComponent, Item::kIngredient }) {
		CHECK(DropBook::Judge(Facts(kind)) == Givable::kGive);
	}
	for (const auto kind : { Item::kKey, Item::kNote, Item::kBook }) {
		CHECK(DropBook::Judge(Facts(kind)) == Givable::kPersonal);
	}
	auto bobblehead = Facts(Item::kMisc);
	bobblehead.featured = true;
	CHECK(DropBook::Judge(bobblehead) == Givable::kPersonal);
	CHECK(DropBook::Judge(Facts(Item::kOther)) == Givable::kNotItem);
}

TEST("drop book: a gun or armor with the featured keyword is given and taken as any other, a bobblehead is not")
{
	// The Broadsider, the Deliverer, the Silver Shroud's costume and the Tesla cannon of its Creation all have it.
	for (const auto kind : { Item::kWeapon, Item::kArmor }) {
		auto unique = Facts(kind);
		unique.featured = true;
		CHECK(DropBook::Judge(unique) == Givable::kGive);
		CHECK(DropBook::Receivable(kind, true));
		unique.questItem = true;  // a quest may still hold on to it
		CHECK(DropBook::Judge(unique) == Givable::kQuest);
	}
	for (const auto kind : { Item::kMisc, Item::kAid, Item::kBook, Item::kKey }) {
		CHECK(!DropBook::Receivable(kind, true));
	}
}

TEST("drop book: a quest item, or one whose base or a mod exists in our game only, stays ours")
{
	auto quest = Facts(Item::kWeapon);
	quest.questItem = true;
	CHECK(DropBook::Judge(quest) == Givable::kQuest);
	auto made = Facts(Item::kArmor);
	made.runtimeBase = true;
	CHECK(DropBook::Judge(made) == Givable::kNotEverywhere);
	auto modded = Facts(Item::kWeapon);
	modded.runtimeMod = true;
	CHECK(DropBook::Judge(modded) == Givable::kNotEverywhere);
}

TEST("drop book: a gun a quest only keeps an eye on is given; a quest item, and one an open objective wants, are not")
{
	using DropBook::QuestHolds;
	using DropBook::QuestLink;
	// The Tesla cannon's alias (optional, no quest item) and the holotape's beside it (a quest item), the quest running.
	CHECK(!QuestHolds(QuestLink{ .known = true, .running = true }));
	CHECK(QuestHolds(QuestLink{ .known = true, .questObject = true, .running = true }));
	// A quest item stays one when its quest is over: the game decides by the alias alone.
	CHECK(QuestHolds(QuestLink{ .known = true, .questObject = true }));
	CHECK(QuestHolds(QuestLink{ .known = true, .running = true, .wanted = true }));
	CHECK(!QuestHolds(QuestLink{ .known = true, .wanted = true }));
	CHECK(QuestHolds(QuestLink{}));
}

TEST("drop book: a stack is given up to what one dropped reference holds")
{
	CHECK(DropBook::Judge(Facts(Item::kAmmo, Protocol::MAX_DROP_COUNT)) == Givable::kGive);
	CHECK(DropBook::Judge(Facts(Item::kAmmo, Protocol::MAX_DROP_COUNT + 1)) == Givable::kTooMany);
	CHECK(DropBook::Judge(Facts(Item::kAmmo, 0)) == Givable::kTooMany);
}

TEST("drop book: a dropped item is reported once it has rested, never sooner than the minimum, and by the maximum")
{
	CHECK(!DropBook::Settled(1s, 1s));             // still for long enough, but too soon after the drop
	CHECK(!DropBook::Settled(2s, 100ms));          // moving
	CHECK(DropBook::Settled(2s, 600ms));           // came to rest
	CHECK(DropBook::Settled(DropBook::SETTLE_MAX, 0ms));  // still rolling: reported where it is
}

TEST("drop book: our player leaves a drop on a move, a loading screen, or its cell going")
{
	CHECK(!DropBook::Leaving(false, false, true, false));  // staying where it lies (its first look)
	CHECK(!DropBook::Leaving(false, false, true, true));   // staying where it lies
	CHECK(DropBook::Leaving(true, false, true, true));     // a fast travel or a load door about to start: the cells are still there
	CHECK(DropBook::Leaving(true, false, false, false));   // ... even for a drop made a moment before it
	CHECK(DropBook::Leaving(false, true, true, true));     // a loading screen this frame sees
	CHECK(DropBook::Leaving(false, true, false, false));
	CHECK(DropBook::Leaving(false, false, false, true));   // its cell no longer attached, after it was seen attached
}

TEST("drop book: the hook in front of the position job is a move only when a target or a flight is queued")
{
	// The rig's second control: the hook runs every frame, and with nothing queued no drop is left.
	CHECK(!DropBook::MoveStarting(false, false));
	CHECK(DropBook::MoveStarting(true, false));   // a door, a fast travel, a coc
	CHECK(DropBook::MoveStarting(false, true));   // a flight
	CHECK(DropBook::MoveStarting(true, true));
	// A plain drop, a frame of the hook with nothing queued: it waits to rest.
	const bool moving = DropBook::MoveStarting(false, false);
	CHECK(DropBook::SettleOf(false, false, DropBook::Leaving(moving, false, true, true), false, 16ms, 0ms) == DropBook::Settle::kWait);
	// A drop and a fast travel queued in that frame: reported and made way now.
	const bool travel = DropBook::MoveStarting(true, false);
	CHECK(DropBook::SettleOf(false, false, DropBook::Leaving(travel, false, true, true), true, 166ms, 0ms) == DropBook::Settle::kReportLeft);
}

TEST("drop book: each way of leaving a drop is told apart, for the log")
{
	using DropBook::LeaveWhy;
	CHECK(DropBook::LeaveTrigger(false, false, true, true) == LeaveWhy::kNone);
	CHECK(DropBook::LeaveTrigger(true, true, false, true) == LeaveWhy::kMove);  // the move comes first
	CHECK(DropBook::LeaveTrigger(false, true, false, true) == LeaveWhy::kLoadingScreen);
	CHECK(DropBook::LeaveTrigger(false, false, false, true) == LeaveWhy::kCellGone);
	CHECK(DropBook::LeaveTrigger(false, false, false, false) == LeaveWhy::kNone);  // a fresh drop's cell, never seen attached
	CHECK(std::string_view{ DropBook::LeaveName(LeaveWhy::kMove) } == "a move starts");
	CHECK(std::string_view{ DropBook::LeaveName(LeaveWhy::kLoadingScreen) } == "a loading screen");
	CHECK(std::string_view{ DropBook::LeaveName(LeaveWhy::kCellGone) } == "its cell went");
}

TEST("drop book: a fresh drop whose cell doesn't read as attached yet is not left")
{
	// The rig's control: a drop and no move. Its cell isn't attached in its first frames, and it was never seen attached:
	// it waits to rest as before.
	CHECK(!DropBook::Leaving(false, false, false, false));
	CHECK(DropBook::SettleOf(false, false, DropBook::Leaving(false, false, false, false), true, 16ms, 0ms) == DropBook::Settle::kWait);
	CHECK(DropBook::SettleOf(false, false, DropBook::Leaving(false, false, false, false), false, 2s, 600ms) == DropBook::Settle::kReport);
}

TEST("drop book: a drop still waiting as our player leaves it is reported at once and makes way; otherwise it rests first")
{
	using DropBook::Settle;
	// The rig's case: a fast travel 166 ms after the drop, the item still falling. Reported where it is, out of our world now.
	CHECK(DropBook::SettleOf(false, false, true, true, 166ms, 0ms) == Settle::kReportLeft);
	// Staying: the rest path as before.
	CHECK(DropBook::SettleOf(false, false, false, false, 166ms, 0ms) == Settle::kWait);
	CHECK(DropBook::SettleOf(false, false, false, false, 2s, 600ms) == Settle::kReport);
	CHECK(DropBook::SettleOf(true, false, false, false, 3s, 2s) == Settle::kAnswer);
	// Reported at rest, and our player leaves before the answer: it makes way now, while its cell is there.
	CHECK(DropBook::SettleOf(true, false, true, true, 2s, 600ms) == Settle::kMakeWay);
	// Made way already: only the answer is left, whatever happens.
	CHECK(DropBook::SettleOf(true, true, true, true, 2s, 600ms) == Settle::kAnswer);
	CHECK(DropBook::SettleOf(true, true, false, false, 2s, 600ms) == Settle::kAnswer);
	// One the swap may not take out of our world is never reported without making way: as before, it waits.
	CHECK(DropBook::SettleOf(false, false, true, false, 166ms, 0ms) == Settle::kWait);
	CHECK(DropBook::SettleOf(false, false, true, false, 2s, 600ms) == Settle::kReport);
	CHECK(DropBook::SettleOf(true, false, true, false, 2s, 600ms) == Settle::kAnswer);
}

TEST("drop book: the server's answer swaps a drop lying here, finds one that made way as we left, and gives a refused one back")
{
	using DropBook::Answer;
	CHECK(DropBook::AnswerOf(true, false, true) == Answer::kSwap);
	CHECK(DropBook::AnswerOf(true, false, false) == Answer::kKept);    // picked up again before the answer
	CHECK(DropBook::AnswerOf(true, true, false) == Answer::kPlaced);   // made way as our player left it: nothing left to take out
	CHECK(DropBook::AnswerOf(false, false, true) == Answer::kRefused); // stays on our ground
	CHECK(DropBook::AnswerOf(false, false, false) == Answer::kRefused);
	CHECK(DropBook::AnswerOf(false, true, false) == Answer::kGiveBack);  // out of our world already: it comes back, never lost
}

TEST("drop book: one claim per item until answered, again after the retry time, and only so many at once")
{
	DropBook::Claims claims;
	const auto       t0 = DropBook::Clock::time_point{} + 1h;
	CHECK(claims.Start(7, t0));
	CHECK(!claims.Start(7, t0 + 1s));  // a held key: not a claim a frame
	CHECK(claims.Waiting(7));
	CHECK(claims.Start(7, t0 + DropBook::Claims::CLAIM_RETRY));  // an answer lost: asked again
	CHECK(claims.Answered(7));
	CHECK(!claims.Answered(7));  // a second answer (the item went to someone) is no claim of ours
	for (std::uint32_t id = 100; id < 108; ++id) {
		CHECK(claims.Start(id, t0));
	}
	CHECK(!claims.Start(200, t0 + 1s));  // eight out
	CHECK(claims.Start(200, t0 + DropBook::Claims::CLAIM_RETRY));  // the old ones expired
	claims.Clear();
	CHECK(claims.Size() == 0u);
}

TEST("drop book: a grant that comes while another take is being finished waits, in order, once each, and keeps its drop")
{
	// Two presses of Take answered in one frame (a server hitch bunched the grants): the second take must not replace the
	// first, which would then never be judged (a dupe once the record lacks it, or a copy left blocked: a loss).
	DropBook::GrantsWaiting waiting;
	Protocol::DroppedItem   rada;
	rada.dropId = 6;
	rada.base = 0x00023742;
	rada.count = 1;
	CHECK(waiting.Empty());
	CHECK(waiting.Add(6, rada));
	CHECK(!waiting.Add(6, rada));  // a repeated claim's answer: it waits once
	CHECK(waiting.Add(9, std::nullopt));
	CHECK(!waiting.Add(0, std::nullopt));  // no drop
	CHECK(waiting.Has(6) && waiting.Has(9) && !waiting.Has(7));
	CHECK(waiting.Size() == 2u);
	auto first = waiting.Next();
	CHECK(first && first->dropId == 6u && first->drop && first->drop->base == 0x00023742u && first->drop->count == 1);
	auto second = waiting.Next();
	CHECK(second && second->dropId == 9u && !second->drop);
	CHECK(!waiting.Next());
	for (std::uint32_t id = 1; id <= DropBook::GrantsWaiting::MAX; ++id) {
		CHECK(waiting.Add(id, std::nullopt));
	}
	CHECK(!waiting.Add(1000, std::nullopt));  // full: the caller gives it back
	CHECK(waiting.TakeAll().size() == DropBook::GrantsWaiting::MAX);
	CHECK(waiting.Empty());
	CHECK(waiting.Add(1000, std::nullopt));
	waiting.Clear();
	CHECK(waiting.Size() == 0u);
}

TEST("drop book: a press on a friend's stand-in takes a copy at its feet, nearest first, the friend's own first, never ours, none out of reach")
{
	using DropBook::LyingCopy;
	using DropBook::Spot;
	using Pick = std::optional<std::size_t>;
	constexpr std::uint32_t US = 1, FRIEND = 2, OTHER = 3;
	const auto under = [](const std::vector<LyingCopy>& a_copies, Spot a_standIn, Spot a_player) {
		return DropBook::UnderStandIn(a_copies, a_standIn, a_player, FRIEND, US);
	};
	const Spot standIn{ 0.0f, 0.0f, 0.0f };
	const Spot player{ 100.0f, 0.0f, 0.0f };  // 100 u off, where a press reaches the stand-in
	// The friend's own drop, a step in front of their feet: taken, also at the 87 to 109 u the rig measured, not at 160 u.
	CHECK(under({ { { 30.0f, 15.0f, 2.0f }, FRIEND } }, standIn, player) == Pick{ 0 });
	CHECK(under({ { { 109.0f, 0.0f, 0.0f }, FRIEND } }, standIn, { 190.0f, 0.0f, 0.0f }) == Pick{ 0 });
	CHECK(under({ { { 86.6f, 0.0f, 0.0f }, FRIEND } }, standIn, player) == Pick{ 0 });
	CHECK(!under({ { { 160.0f, 0.0f, 0.0f }, FRIEND } }, standIn, player));
	// Two at its feet: the nearer the stand-in, in either order.
	CHECK(under({ { { 60.0f, 0.0f, 0.0f }, FRIEND }, { { -10.0f, 10.0f, 0.0f }, FRIEND } }, standIn, player) == Pick{ 1 });
	CHECK(under({ { { -10.0f, 10.0f, 0.0f }, FRIEND }, { { 60.0f, 0.0f, 0.0f }, FRIEND } }, standIn, player) == Pick{ 0 });
	// The pressed friend's drop before a nearer one of another player's, in either order; another player's when it is all.
	CHECK(under({ { { 5.0f, 0.0f, 0.0f }, OTHER }, { { 50.0f, 0.0f, 0.0f }, FRIEND } }, standIn, player) == Pick{ 1 });
	CHECK(under({ { { 50.0f, 0.0f, 0.0f }, FRIEND }, { { 5.0f, 0.0f, 0.0f }, OTHER } }, standIn, player) == Pick{ 0 });
	CHECK(under({ { { 50.0f, 0.0f, 0.0f }, OTHER } }, standIn, player) == Pick{ 0 });
	// Never our own drop lying at the friend's feet (a press on its copy takes that back), however near.
	CHECK(!under({ { { 1.0f, 0.0f, 0.0f }, US } }, standIn, player));
	CHECK(under({ { { 1.0f, 0.0f, 0.0f }, US }, { { 70.0f, 0.0f, 0.0f }, OTHER } }, standIn, player) == Pick{ 1 });
	// Across: STAND_ON_REACH is in, a little more is out.
	CHECK(under({ { { 0.0f, DropBook::STAND_ON_REACH, 0.0f }, FRIEND } }, standIn, player) == Pick{ 0 });
	CHECK(!under({ { { 0.0f, DropBook::STAND_ON_REACH + 0.5f, 0.0f }, FRIEND } }, standIn, player));
	// Up or down: STAND_ON_RISE is in (50 u up within 150 across too), a little more is out (a floor above or below).
	CHECK(under({ { { 0.0f, 0.0f, DropBook::STAND_ON_RISE }, FRIEND } }, standIn, player) == Pick{ 0 });
	CHECK(under({ { { -DropBook::STAND_ON_REACH, 0.0f, -DropBook::STAND_ON_RISE }, FRIEND } }, standIn, { 0.0f, 100.0f, 0.0f }) == Pick{ 0 });
	CHECK(under({ { { 40.0f, -60.0f, 50.0f }, FRIEND } }, standIn, player) == Pick{ 0 });
	CHECK(!under({ { { 0.0f, 0.0f, DropBook::STAND_ON_RISE + 0.5f }, FRIEND } }, standIn, player));
	CHECK(!under({ { { 0.0f, 0.0f, -DropBook::STAND_ON_RISE - 0.5f }, FRIEND } }, standIn, player));
	// Reach: on the stand-in's far side, no farther from our player than the stand-in is plus STAND_ON_REACH (250 u here)...
	CHECK(under({ { { -DropBook::STAND_ON_REACH, 0.0f, 0.0f }, FRIEND } }, standIn, player) == Pick{ 0 });
	// ... so one at the far edge and a floor's rise off is out, while the same one on our side is in.
	CHECK(!under({ { { -DropBook::STAND_ON_REACH, 0.0f, DropBook::STAND_ON_RISE }, FRIEND } }, standIn, player));
	CHECK(under({ { { DropBook::STAND_ON_REACH, 0.0f, DropBook::STAND_ON_RISE }, FRIEND } }, standIn, player) == Pick{ 0 });
	// A press from farther off reaches as far again past the stand-in: a copy ~200 u off on its far side is taken.
	CHECK(under({ { { -60.0f, 0.0f, 0.0f }, FRIEND } }, standIn, { 140.0f, 0.0f, 0.0f }) == Pick{ 0 });
	// Nothing shown: nothing taken.
	CHECK(!under({}, standIn, player));
}

TEST("drop book: the record holds the session we are in, and tells the server only that session's transfers")
{
	DropBook::Record record;
	record.Made(1);  // in no session yet: nothing to record it under
	CHECK(record.Empty());
	record.Bind(0xA);
	record.Made(11);
	record.Made(11);
	record.Took(5);
	record.Bind(0xB);
	record.Took(9);
	auto b = record.ForServer();
	CHECK(b.sessionId == 0xB);
	CHECK(b.made.empty());
	CHECK(b.taken == std::vector<std::uint32_t>{ 9 });
	record.Bind(0xA);
	const auto a = record.ForServer();
	CHECK(a.made == std::vector<std::uint64_t>{ 11 });
	CHECK(a.taken == std::vector<std::uint32_t>{ 5 });
	CHECK(record.HasMade(11));
	CHECK(record.HasTaken(5));
	CHECK(!record.HasTaken(9));
	record.Bind(0);  // out of the session: nothing sent, nothing recorded
	CHECK(record.ForServer().sessionId == 0);
	record.Took(77);
	record.Bind(0xA);
	CHECK(!record.HasTaken(77));
}

TEST("drop book: the record round-trips through the co-save, and a loaded one keeps the session we are in")
{
	DropBook::Record record;
	record.Bind(0xA);
	record.Made(0x1122334455667788);
	record.Took(3);
	record.Bind(0xB);
	record.Took(4);
	const auto bytes = record.Save();
	auto       loaded = DropBook::Record::Load(bytes);
	REQUIRE(loaded);
	CHECK(loaded->Save() == bytes);

	DropBook::Record now;
	now.Bind(0xA);
	now.Took(99);  // after the save: the loaded world doesn't have it
	now.Replace(std::move(*loaded));
	CHECK(now.Current() == 0xA);
	const auto sent = now.ForServer();
	CHECK(sent.made == std::vector<std::uint64_t>{ 0x1122334455667788 });
	CHECK(sent.taken == std::vector<std::uint32_t>{ 3 });
}

TEST("drop book: a damaged record is not read")
{
	DropBook::Record record;
	record.Bind(0xA);
	record.Took(3);
	auto bytes = record.Save();
	CHECK(!DropBook::Record::Load(std::span{ bytes }.first(bytes.size() - 1)));
	bytes.push_back(0);
	CHECK(!DropBook::Record::Load(bytes));
	bytes.pop_back();
	bytes[0] = 9;  // a version to come
	CHECK(!DropBook::Record::Load(bytes));
	CHECK(!DropBook::Record::Load({}));
}

TEST("drop book: the record keeps the latest sessions and, in each, the latest transfers")
{
	DropBook::Record record;
	for (std::uint64_t session = 1; session <= DropBook::Record::MAX_SESSIONS + 1; ++session) {
		record.Bind(session);
		record.Took(static_cast<std::uint32_t>(session));
	}
	record.Bind(1);  // the oldest went: a fresh entry (in place of the next oldest, 2)
	CHECK(!record.HasTaken(1));
	record.Bind(3);
	CHECK(record.HasTaken(3));
	for (std::uint32_t id = 0; id < Protocol::MAX_DROP_RECORD + 5; ++id) {
		record.Took(1000 + id);
	}
	const auto sent = record.ForServer();
	CHECK(sent.taken.size() == Protocol::MAX_DROP_RECORD);
	CHECK(sent.taken.back() == 1000 + Protocol::MAX_DROP_RECORD + 4);
	const auto loaded = DropBook::Record::Load(record.Save());
	CHECK(loaded.has_value());
}

// A save from before this session (or from another host's) has no entry for it: what our player gives and takes from
// then on must still be recorded, or a reload copies those items or loses them.
TEST("drop book: a loaded save with no entry for the session we are in, or a revert, still records what we give and take")
{
	DropBook::Record older;
	older.Bind(0xB);
	older.Took(4);
	auto loaded = DropBook::Record::Load(older.Save());
	REQUIRE(loaded);

	DropBook::Record now;
	now.Bind(0xA);
	now.Took(99);
	now.Replace(std::move(*loaded));
	CHECK(now.Current() == 0xA);
	CHECK(now.ForServer().sessionId == 0xA);
	CHECK(now.ForServer().taken.empty());  // the loaded world has none of this session's transfers
	now.Made(7);
	now.Took(5);
	CHECK(now.HasMade(7));
	CHECK(now.HasTaken(5));
	const auto sent = now.ForServer();
	CHECK(sent.made == std::vector<std::uint64_t>{ 7 });
	CHECK(sent.taken == std::vector<std::uint32_t>{ 5 });
	// And the save made now holds them, beside the older session's.
	const auto saved = DropBook::Record::Load(now.Save());
	REQUIRE(saved);
	DropBook::Record again;
	again.Bind(0xA);
	again.Replace(*saved);
	CHECK(again.HasTaken(5));
	again.Bind(0xB);
	CHECK(again.HasTaken(4));

	// A revert (a new game, or the load's own first step) empties the record; we are still in the session.
	DropBook::Record reverted;
	reverted.Bind(0xA);
	reverted.Took(1);
	reverted.Replace(DropBook::Record{});
	CHECK(!reverted.HasTaken(1));
	reverted.Took(2);
	CHECK(reverted.HasTaken(2));
	CHECK(reverted.ForServer().sessionId == 0xA);
	// Out of any session, a load binds nothing.
	DropBook::Record alone;
	alone.Replace(DropBook::Record{});
	CHECK(alone.Empty());
}

// Our game swapped a dropped item for a copy and sent kPlaced, and the link went before the server had it: the server
// forgot the offer with us, so the item must come back to our world, and our record must say it never left.
TEST("drop book: our drops the server never said lie there are given back as we leave, and the record says they never left")
{
	Protocol::DroppedItem gun;
	gun.dropId = 4;
	gun.nonce = 0x77;
	gun.base = 0x00004822;
	gun.count = 1;
	Protocol::DroppedItem stims = gun;
	stims.dropId = 5;
	stims.nonce = 0x78;
	stims.base = 0x00023736;
	stims.count = 3;
	Protocol::DroppedItem cola = gun;
	cola.dropId = 6;
	cola.nonce = 0x79;

	DropBook::Record    record;
	DropBook::Unconfirmed unconfirmed;
	record.Bind(0xA);
	for (const auto& drop : { gun, stims, cola }) {
		record.Made(drop.nonce);
		unconfirmed.Swapped(drop);
	}
	CHECK(unconfirmed.Size() == 3);
	unconfirmed.Heard(5);  // the server says the stimpaks lie there (its kDropPlaced to every game, ours too)
	unconfirmed.Heard(6);  // someone took the Nuka-Cola: it lay there
	unconfirmed.Heard(9);  // not ours
	CHECK(!unconfirmed.Waiting(5));
	CHECK(unconfirmed.Waiting(4));

	// The link goes: the gun is given back, and only it.
	const auto back = unconfirmed.TakeAll();
	REQUIRE(back.size() == 1);
	CHECK(back[0] == gun);
	CHECK(unconfirmed.Size() == 0);
	record.Unmade(back[0].nonce);
	CHECK(!record.HasMade(0x77));
	CHECK(record.HasMade(0x78));
	CHECK((record.ForServer().made == std::vector<std::uint64_t>{ 0x78, 0x79 }));  // the server lays nothing of the gun down
	CHECK(unconfirmed.TakeAll().empty());

	// No drop ID (a refused drop) is never waited for.
	Protocol::DroppedItem refused = gun;
	refused.dropId = 0;
	unconfirmed.Swapped(refused);
	CHECK(unconfirmed.Size() == 0);
}

TEST("drop book: a take our player's pickup didn't finish is done only once our copy left the world and their count rose by the drop's count")
{
	using DropBook::TakeState;
	CHECK(DropBook::JudgeTake(false, false, 10, 13, 3) == TakeState::kTaken);
	CHECK(DropBook::JudgeTake(false, false, 10, 14, 3) == TakeState::kTaken);    // something else of that base came in too
	CHECK(DropBook::JudgeTake(true, false, 10, 13, 3) == TakeState::kWaiting);   // the count rose, but our copy still lies there
	CHECK(DropBook::JudgeTake(false, false, 10, 11, 3) == TakeState::kWaiting);  // gone from the world, but not (all) to us
	CHECK(DropBook::JudgeTake(false, false, 10, 10, 1) == TakeState::kWaiting);  // its cell unloaded under it
	CHECK(DropBook::JudgeTake(false, false, 10, 9, 1) == TakeState::kWaiting);
	CHECK(DropBook::JudgeTake(false, false, 0, 1, 1) == TakeState::kTaken);
}

TEST("drop book: an item with no reference named is looked for only when it can only have been dropped")
{
	CHECK(DropBook::MayScan(5u, 4u, 1, false));
	CHECK(DropBook::MayScan(5u, 0u, 5, false));
	CHECK(!DropBook::MayScan(5u, 4u, 1, true));           // used up: a stim, food (an equip event of it came)
	CHECK(!DropBook::MayScan(std::nullopt, 4u, 1, false));  // no count from before: the menu just opened
	CHECK(!DropBook::MayScan(5u, 5u, 1, false));          // the count didn't fall (the item came back, or never left)
	CHECK(!DropBook::MayScan(5u, 3u, 1, false));          // fell by more than the events say: something else went too
	CHECK(!DropBook::MayScan(5u, 6u, 1, false));
	CHECK(!DropBook::MayScan(5u, 5u, 0, false));
}

TEST("drop book: an item picked up from where a plugin placed it is a drop when it goes back into the world as that reference")
{
	// (created, picked up by our player this session), whether the event names the reference or the scan finds it
	CHECK(DropBook::MayBeOurs(true, false));   // the usual drop: a new reference
	CHECK(DropBook::MayBeOurs(false, true));   // a plugin's reference our player picked up: the stimpak picked up in Sanctuary
	// A plugin's item that lay near them all along, or one picked up before the session: a friend's world still has it
	// where the plugin placed it, so it is never given, even when the event names it.
	CHECK(!DropBook::MayBeOurs(false, false));

	// The note decides it: picked up in the session, dropped, picked up again.
	DropBook::PlacedPickups pickups;
	constexpr std::uint32_t STIMPAK = 0x000ADC8F;
	CHECK(!DropBook::MayBeOurs(false, pickups.Has(STIMPAK)));
	pickups.PickedUp(STIMPAK);
	CHECK(DropBook::MayBeOurs(false, pickups.Has(STIMPAK)));
	pickups.Dropped(STIMPAK);
	CHECK(!DropBook::MayBeOurs(false, pickups.Has(STIMPAK)));  // dropped once: a second event for it is no new drop
	pickups.PickedUp(STIMPAK);
	CHECK(DropBook::MayBeOurs(false, pickups.Has(STIMPAK)));
	pickups.Clear();  // the session ended, or a load
	CHECK(!DropBook::MayBeOurs(false, pickups.Has(STIMPAK)));
}

TEST("drop book: a dropped item made at runtime is deleted for the copy; a plugin's reference is only disabled")
{
	using DropBook::MakeWay;
	CHECK(DropBook::HowItMakesWay(true) == MakeWay::kDelete);
	CHECK(DropBook::HowItMakesWay(false) == MakeWay::kDisable);  // deleted or left out of the save, a load would put it back
}

TEST("drop book: the plugin references our player picked up are noted until dropped, the oldest forgotten past the cap")
{
	DropBook::PlacedPickups pickups;
	pickups.PickedUp(0x000ADC8F);
	pickups.PickedUp(0x000ADC90);
	CHECK(pickups.Has(0x000ADC8F));
	CHECK(pickups.Has(0x000ADC90));
	CHECK(pickups.Size() == 2);
	pickups.PickedUp(0x000ADC8F);  // picked up again (dropped unseen): one note
	CHECK(pickups.Size() == 2);
	pickups.Dropped(0x000ADC8F);
	CHECK(!pickups.Has(0x000ADC8F));
	CHECK(pickups.Has(0x000ADC90));
	pickups.Dropped(0x000ADC8F);  // dropped twice: nothing
	CHECK(pickups.Size() == 1);

	pickups.PickedUp(0);
	pickups.PickedUp(0xFF001234);  // made at runtime: the scan takes those anyway
	CHECK(!pickups.Has(0));
	CHECK(!pickups.Has(0xFF001234));
	CHECK(pickups.Size() == 1);

	pickups.Clear();
	for (std::uint32_t i = 1; i <= DropBook::PlacedPickups::MAX + 1; ++i) {
		pickups.PickedUp(0x00100000 + i);
	}
	CHECK(pickups.Size() == DropBook::PlacedPickups::MAX);
	CHECK(!pickups.Has(0x00100001));  // the oldest went
	CHECK(pickups.Has(0x00100002));
	CHECK(pickups.Has(0x00100000 + DropBook::PlacedPickups::MAX + 1));

	// Picked up again, an old note is the newest: not the next to go.
	pickups.PickedUp(0x00100002);
	pickups.PickedUp(0x00200000);
	CHECK(pickups.Has(0x00100002));
	CHECK(!pickups.Has(0x00100003));
}

TEST("drop book: our copy is scrapped only when the workshop's event names it; gone otherwise it is lost or still standing")
{
	using DropBook::CopyGone;
	// (resolves, named)
	CHECK(DropBook::JudgeCopy(true, true) == CopyGone::kScrapped);    // the workshop's event named it
	CHECK(DropBook::JudgeCopy(false, true) == CopyGone::kScrapped);   // and the game took the reference already
	CHECK(DropBook::JudgeCopy(false, false) == CopyGone::kLost);      // gone with no event (its cell went, in workshop mode too): placed again
	CHECK(DropBook::JudgeCopy(true, false) == CopyGone::kStanding);   // switched off or hidden: no scrap of ours
}

TEST("drop book: a scrap is claimed once, ours if the server grants it to us, else lost to whoever had it first")
{
	using Outcome = DropBook::Scraps::Outcome;
	DropBook::Scraps scraps;
	CHECK(scraps.Scrapped(7));
	CHECK(!scraps.Scrapped(7));  // the event and the frame's look both saw it: one claim
	CHECK(!scraps.Scrapped(0));
	CHECK(scraps.Waiting(7));
	CHECK((scraps.Unanswered() == std::vector<std::uint32_t>{ 7 }));
	CHECK(scraps.Answered(9, 2, 2) == Outcome::kNotScrapped);  // the answer to something else
	CHECK(scraps.Answered(7, 2, 2) == Outcome::kOurs);
	CHECK(!scraps.Waiting(7));
	CHECK(scraps.Answered(7, 2, 2) == Outcome::kNotScrapped);  // answered already: a later word is another matter

	CHECK(scraps.Scrapped(8));
	CHECK(scraps.Answered(8, 3, 2) == Outcome::kLost);  // player 3 took it a moment before
	CHECK(scraps.Scrapped(10));
	CHECK(scraps.Answered(10, 0, 2) == Outcome::kLost);  // back with its owner: not ours either

	// Never refused for want of room: unclaimed, the item would lie on for the others while our player had its components.
	for (std::uint32_t id = 100; id < 300; ++id) {
		CHECK(scraps.Scrapped(id));
	}
	CHECK(scraps.Waiting(299));
	CHECK(scraps.Size() == 200u);
	scraps.Clear();
	CHECK(scraps.Size() == 0u);
}

TEST("drop book: a scrap is recorded as taken at once, and taken back out of the record if it was lost")
{
	DropBook::Record record;
	record.Bind(0xA);
	record.Took(5);
	record.Took(6);
	record.Untook(5);
	CHECK(!record.HasTaken(5));
	CHECK(record.HasTaken(6));
	CHECK((record.ForServer().taken == std::vector<std::uint32_t>{ 6 }));
	record.Untook(42);  // never taken: nothing changes
	CHECK((record.ForServer().taken == std::vector<std::uint32_t>{ 6 }));
}

TEST("drop book: what a copy's scrap put in its workbench is known, apart from other scraps' and other benches'")
{
	using namespace std::chrono_literals;
	using Yields = DropBook::ScrapYields;
	using Item = Yields::Item;
	constexpr std::uint32_t BENCH = 0x0001F0A0;
	constexpr std::uint32_t OTHER_BENCH = 0x0001F0A1;
	constexpr std::uint32_t STEEL = 0x000731A4;
	constexpr std::uint32_t SCREW = 0x00069086;
	constexpr std::uint32_t WOOD = 0x000731A3;
	const auto t = DropBook::Clock::time_point{} + 100s;

	Yields yields;
	// The components came in just before the event, and a little after it.
	yields.Added(BENCH, STEEL, 3, t - 10ms);
	yields.Destroyed(7, BENCH, t);
	yields.Added(BENCH, SCREW, 1, t + 5ms);
	yields.Added(BENCH, STEEL, 2, t + 20ms);
	yields.Added(OTHER_BENCH, STEEL, 9, t + 5ms);  // another settlement's
	// Our player's own scrap a moment later, of the same bench: its wood is its own.
	yields.Destroyed(0, BENCH, t + 300ms);
	yields.Added(BENCH, WOOD, 4, t + 310ms);
	// Much later, nothing to do with either.
	yields.Added(BENCH, WOOD, 1, t + 2s);

	CHECK(yields.Due(t + Yields::WINDOW).empty());  // not known yet: more may come
	const auto due = yields.Due(t + Yields::WINDOW * 2);
	REQUIRE(due.size() == 1u);
	CHECK(due[0].dropId == 7);
	CHECK(due[0].bench == BENCH);
	CHECK((due[0].items == std::vector<Item>{ { STEEL, 5 }, { SCREW, 1 } }));
	// Our own scrap's yield is let go with it, and the wood never becomes the copy's.
	CHECK(yields.Due(t + 10s).empty());
	CHECK(yields.Waiting() == 0u);

	// A scrap with nothing seen coming in: known, and empty.
	yields.Destroyed(8, BENCH, t + 20s);
	const auto empty = yields.Due(t + 21s);
	REQUIRE(empty.size() == 1u);
	CHECK(empty[0].items.empty());

	// Nothing came from nowhere for no bench, of nothing, or none of it.
	yields.Added(0, STEEL, 1, t + 30s);
	yields.Added(BENCH, 0, 1, t + 30s);
	yields.Added(BENCH, STEEL, 0, t + 30s);
	yields.Destroyed(9, BENCH, t + 30s);
	yields.Destroyed(10, 0, t + 30s);  // no workbench named: not noted
	const auto none = yields.Due(t + 31s);
	REQUIRE(none.size() == 1u);
	CHECK(none[0].dropId == 9);
	CHECK(none[0].items.empty());

	// Bounded: the newest scraps are kept.
	for (std::uint32_t id = 1; id <= Yields::MAX_SCRAPS + 5; ++id) {
		yields.Destroyed(id, BENCH, t + 40s);
	}
	CHECK(yields.Waiting() == Yields::MAX_SCRAPS);
	yields.Clear();
	CHECK(yields.Waiting() == 0u);
}

TEST("drop book: a lost scrap takes back by base only what has no instance of its own; an item stored whole comes out as itself")
{
	using Yields = DropBook::ScrapYields;
	using Item = Yields::Item;
	constexpr std::uint32_t BENCH = 0x0001F0A0;
	constexpr std::uint32_t STEEL = 0x000731A4;
	constexpr std::uint32_t SCREW = 0x00069086;
	constexpr std::uint32_t PISTOL = 0x0004822;  // a 10mm pistol, stored whole: our player may have their own legendary one there
	constexpr std::uint32_t VEST = 0x0001EED7;
	const auto fungible = [](std::uint32_t a_base) { return a_base == STEEL || a_base == SCREW; };

	// Scrapped: components alone, all taken back by base.
	const auto scrapped = Yields::PlanTakeBack({ 7, BENCH, { { STEEL, 5 }, { SCREW, 1 } } }, fungible);
	CHECK((scrapped.out == std::vector<Item>{ { STEEL, 5 }, { SCREW, 1 } }));
	CHECK(scrapped.whole.empty());
	// Stored whole: never by base; it comes out as its own stack (PickStack).
	const auto stored = Yields::PlanTakeBack({ 8, BENCH, { { PISTOL, 1 } } }, fungible);
	CHECK(stored.out.empty());
	CHECK((stored.whole == std::vector<Item>{ { PISTOL, 1 } }));
	// Both in one moment: the components by base, the vest as itself.
	const auto both = Yields::PlanTakeBack({ 9, BENCH, { { VEST, 1 }, { STEEL, 2 } } }, fungible);
	CHECK((both.out == std::vector<Item>{ { STEEL, 2 } }));
	CHECK((both.whole == std::vector<Item>{ { VEST, 1 } }));
	// Nothing, or nothing of anything: no take.
	const auto none = Yields::PlanTakeBack({ 10, BENCH, { { 0, 3 }, { STEEL, 0 } } }, fungible);
	CHECK(none.out.empty());
	CHECK(none.whole.empty());
}

TEST("drop book: an item stored whole comes out of the workbench as its own stack, never our player's own of the same base")
{
	using DropBook::PickStack;
	using DropBook::StackInfo;
	using Kind = DropBook::StackPick::Kind;
	Protocol::DroppedItem rifle;
	rifle.base = 0x0004822;
	rifle.count = 1;
	rifle.mods = { { 0x200, 0 }, { 0x100, 0 } };
	rifle.name = "Furious Rifle";
	const StackInfo ours{ .count = 1, .instanced = true, .mods = { 0x100, 0x300 }, .name = "Our Rifle" };  // our player's own, modded
	const StackInfo theirs{ .count = 1, .instanced = true, .mods = { 0x100, 0x200 }, .name = "Furious Rifle" };
	// The friend's rifle beside ours: that stack, whichever comes first.
	CHECK((PickStack({ ours, theirs }, rifle, 1) == DropBook::StackPick{ Kind::kStack, 1 }));
	CHECK((PickStack({ theirs, ours }, rifle, 1) == DropBook::StackPick{ Kind::kStack, 0 }));
	// Only ours there (moved out since, or another of the same base): nothing taken.
	CHECK((PickStack({ ours }, rifle, 1) == DropBook::StackPick{}));
	// The same mods under another name: not it.
	StackInfo renamed = theirs;
	renamed.name = "Our Rifle";
	CHECK((PickStack({ renamed }, rifle, 1) == DropBook::StackPick{}));
	// A drop named nothing of its own takes the stack with its mods, whatever it is called.
	Protocol::DroppedItem plainName = rifle;
	plainName.name.clear();
	CHECK((PickStack({ ours, renamed }, plainName, 1) == DropBook::StackPick{ Kind::kStack, 1 }));
	// A plain item (a key, a holotape): all of its base are the same thing; by base, if there are enough.
	Protocol::DroppedItem key;
	key.base = 0x000A1B2C;
	key.count = 1;
	const StackInfo keys{ .count = 2 };
	CHECK((PickStack({ keys }, key, 1).kind == Kind::kStack));
	CHECK((PickStack({ StackInfo{ .count = 1 }, StackInfo{ .count = 1 } }, key, 2) == DropBook::StackPick{ Kind::kAny, 0 }));
	CHECK((PickStack({ StackInfo{ .count = 1 } }, key, 2) == DropBook::StackPick{}));
	// A plain drop never takes a modded one of its base.
	Protocol::DroppedItem plainRifle;
	plainRifle.base = rifle.base;
	plainRifle.count = 1;
	CHECK((PickStack({ ours }, plainRifle, 1) == DropBook::StackPick{}));
	CHECK((PickStack({}, rifle, 1) == DropBook::StackPick{}));
	CHECK((PickStack({ theirs }, rifle, 0) == DropBook::StackPick{}));
}

TEST("drop book: a take whose copy left the world in our player's own pickup is taken, whatever their count of its base says")
{
	using DropBook::TakeState;
	// 10 carried, the 50 taken, and 3 of that base out of our player's inventory again in the same frame (a friend's take
	// from a container numbered before ours, a gift lost): 57. Judged by the count, the take was given back after its tries
	// while the 50 were in the inventory.
	CHECK(DropBook::JudgeTake(false, true, 10, 57, 50) == TakeState::kTaken);
	CHECK(DropBook::JudgeTake(false, true, 1, 0, 1) == TakeState::kTaken);    // a stimpak taken and one used at once
	CHECK(DropBook::JudgeTake(false, true, 10, 60, 50) == TakeState::kTaken);
	// Not in our pickup: the count must say so, as before (a copy whose cell unloaded under it never came to us).
	CHECK(DropBook::JudgeTake(false, false, 10, 57, 50) == TakeState::kWaiting);
	CHECK(DropBook::JudgeTake(false, false, 10, 10, 1) == TakeState::kWaiting);
	// Still lying, or nothing to take: never taken.
	CHECK(DropBook::JudgeTake(true, true, 10, 60, 50) == TakeState::kWaiting);
	CHECK(DropBook::JudgeTake(false, true, 10, 10, 0) == TakeState::kWaiting);
}

// A friend's drop is placed here only if it is what a drop gives: never an NPC, a projectile or an explosion (no inventory
// item at all), nor what each player collects for themselves, whatever a modified game reports.
TEST("drop book: a friend's drop is received only as an item a drop gives")
{
	for (const auto kind : { Item::kWeapon, Item::kArmor, Item::kMisc, Item::kAmmo, Item::kAid, Item::kIngredient, Item::kComponent }) {
		CHECK(DropBook::Receivable(kind, false));
		CHECK(DropBook::Judge(Facts(kind)) == Givable::kGive);  // what our own drops give, the same rule
	}
	CHECK(!DropBook::Receivable(Item::kOther, false));  // an NPC, a projectile, an explosion, an activator
	CHECK(!DropBook::Receivable(Item::kKey, false));
	CHECK(!DropBook::Receivable(Item::kNote, false));
	CHECK(!DropBook::Receivable(Item::kBook, false));
	CHECK(!DropBook::Receivable(Item::kMisc, true));  // a bobblehead
	CHECK(!DropBook::Receivable(Item::kBook, true));  // a magazine
}

// A drop whose event names no reference is looked for among the items lying near the player. The ID of an item picked up goes
// to the next one dropped, so the drop's can be below that of one that lay there all along, or be one seen before.
TEST("drop book: a drop is the item that came since the menu opened, whatever its ID")
{
	using DropBook::LooseSeen;
	using Ref = LooseSeen::Ref;
	constexpr std::uint32_t LOW = 0xFF000801, HIGH = 0xFF000900;

	// An old gun with the higher ID lay there as the Pip-Boy opened: the one dropped has the lower, freed since.
	LooseSeen seen;
	const Ref old{ HIGH, 1, 50.0f };
	seen.Opened(std::vector{ old });
	const Ref drop{ LOW, 2, 80.0f };
	auto      found = seen.Pick(std::vector{ old, drop });
	REQUIRE(found);
	CHECK(*found == 1);
	CHECK(!seen.Pick(std::vector{ old, drop }));  // once

	// It is swapped for the session's copy, and another dropped in the same menu gets its ID.
	const Ref again{ LOW, 3, 80.0f };
	found = seen.Pick(std::vector{ old, again });
	REQUIRE(found);
	CHECK(*found == 1);

	// Two of a kind dropped before either is looked at: each is a drop, the nearest first.
	const Ref close{ 0xFF000802, 4, 20.0f }, away{ 0xFF000803, 5, 40.0f };
	found = seen.Pick(std::vector{ old, away, close });
	REQUIRE(found);
	CHECK(*found == 2);
	found = seen.Pick(std::vector{ old, away, close });
	REQUIRE(found);
	CHECK(*found == 1);
	CHECK(!seen.Pick(std::vector{ old, away, close }));

	// The next menu notes afresh: what lies there now is no drop from it, and nothing of before is held against a new one.
	seen.Closed();
	seen.Opened(std::vector{ old, close });
	CHECK(!seen.Pick(std::vector{ old, close }));
	CHECK(seen.Pick(std::vector{ old, close, Ref{ LOW, 6, 60.0f } }) == std::optional<std::size_t>{ 2 });
}

TEST("drop book: with no menu noted, the nearest item not seen before is the drop, and the others lay there")
{
	using Ref = DropBook::LooseSeen::Ref;
	DropBook::LooseSeen seen;
	const std::vector<Ref> lying{ { 0xFF000900, 1, 300.0f }, { 0xFF000801, 2, 40.0f } };
	CHECK(seen.Pick(lying) == std::optional<std::size_t>{ 1 });
	CHECK(!seen.Pick(lying));
	CHECK(!seen.Pick(std::vector<Ref>{}));
}
