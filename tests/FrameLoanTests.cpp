#include "Test.h"
#include "game/FrameLoan.h"
#include "game/FriendFrame.h"

#include <limits>

using namespace std::chrono_literals;
using FrameLoan::Press;
using FrameLoan::Stage;
using FrameLoan::Step;

TEST("frame loan: a press on a friend's frame asks for it, or says why not, and gets our player in once it is lent and filled")
{
	using FrameLoan::ChoosePress;
	using FrameLoan::PressFacts;
	const PressFacts here{ .ownerHere = true, .ownerLends = true };
	CHECK(ChoosePress(here) == Press::kAsk);
	// Asked: told again, never asked twice.
	auto facts = here;
	facts.asked = true;
	CHECK(ChoosePress(facts) == Press::kWait);
	// Lent to us: in once the kit is in our copy, told to wait until then.
	facts = here;
	facts.ours = true;
	CHECK(ChoosePress(facts) == Press::kWait);
	facts.filled = true;
	CHECK(ChoosePress(facts) == Press::kEnter);
	// Lent to us even should their status say they stopped lending since, or not have come in yet.
	facts.ownerLends = false;
	facts.ownerHere = false;
	CHECK(ChoosePress(facts) == Press::kEnter);
	// Why not, in that order.
	CHECK(ChoosePress({ .ownerHere = false, .ownerLends = true }) == Press::kOwnerGone);
	CHECK(ChoosePress({ .ownerHere = true, .ownerLends = true, .lentToOther = true }) == Press::kLent);
	CHECK(ChoosePress({ .ownerHere = true, .ownerLends = false }) == Press::kNotLending);
	CHECK(ChoosePress({ .ownerHere = true, .ownerLends = true, .otherLoan = true }) == Press::kBusy);
}

TEST("frame loan: an ask times out, a frame never got into goes back, and the loan ends a moment after our player is out")
{
	using FrameLoan::NextStep;
	using FrameLoan::WearFacts;
	const WearFacts standing{ .copyThere = true, .in = false };
	const WearFacts in{ .copyThere = true, .in = true };
	CHECK(NextStep(Stage::kAsked, 1s, standing) == Step::kNone);
	CHECK(NextStep(Stage::kAsked, FrameLoan::ASK_TIMEOUT, standing) == Step::kGiveUp);
	// Lent: waits for our player, then gives it back.
	CHECK(NextStep(Stage::kLent, 5s, standing) == Step::kNone);
	CHECK(NextStep(Stage::kLent, 5s, in) == Step::kWorn);
	CHECK(NextStep(Stage::kLent, FrameLoan::ENTER_TIMEOUT, standing) == Step::kReturn);
	CHECK(NextStep(Stage::kLent, 1s, {}) == Step::kReturn);  // our copy went (a cell unloaded, say)
	// Worn for as long as they are in it; out, and back in within the settle, still the same wear.
	CHECK(NextStep(Stage::kWorn, 10min, in) == Step::kNone);
	CHECK(NextStep(Stage::kWorn, 10min, standing) == Step::kOut);
	CHECK(NextStep(Stage::kOut, 500ms, standing) == Step::kNone);
	CHECK(NextStep(Stage::kOut, 500ms, in) == Step::kWorn);
	CHECK(NextStep(Stage::kOut, FrameLoan::EXIT_SETTLE, standing) == Step::kReturn);
	// Our copy gone as they got out: still the settle first.
	CHECK(NextStep(Stage::kOut, 500ms, {}) == Step::kNone);
	CHECK(NextStep(Stage::kOut, FrameLoan::EXIT_SETTLE, {}) == Step::kReturn);
	// In power armor while our copy does not resolve (a cell changing under them): still in it, whatever the stage.
	const WearFacts unsure{ .copyThere = false, .in = false, .inArmor = true };
	CHECK(NextStep(Stage::kWorn, 10min, unsure) == Step::kNone);
	CHECK(NextStep(Stage::kOut, 1h, unsure) == Step::kNone);
	CHECK(NextStep(Stage::kLent, 1h, unsure) == Step::kNone);
	// In power armor, our copy there and they not in it (another frame): out, but given back only once out of that too.
	const WearFacts elsewhere{ .copyThere = true, .in = false, .inArmor = true };
	CHECK(NextStep(Stage::kWorn, 1s, elsewhere) == Step::kOut);
	CHECK(NextStep(Stage::kOut, 1h, elsewhere) == Step::kNone);
	CHECK(NextStep(Stage::kOut, FrameLoan::EXIT_SETTLE, standing) == Step::kReturn);
	CHECK(NextStep(Stage::kNone, 1h, standing) == Step::kNone);
}

TEST("frame loan: lent items are found again by their base and the name they were given")
{
	const FrameLoan::Tag arm{ .slot = 2, .base = 0x00140C5A, .name = "Sam's T-60 Left Arm" };
	CHECK(FrameLoan::IsTagged(arm, 0x00140C5A, "Sam's T-60 Left Arm"));
	CHECK(!FrameLoan::IsTagged(arm, 0x00140C5A, "T-60 Left Arm"));  // our own
	CHECK(!FrameLoan::IsTagged(arm, 0x00140C5B, "Sam's T-60 Left Arm"));
	const FrameLoan::Tag unnamed{ .slot = 3, .base = 0x00140C5A };
	CHECK(!FrameLoan::IsTagged(unnamed, 0x00140C5A, ""));
}

TEST("frame loan: the return says of each lent item whether it was found and at what condition, in slot order")
{
	using FrameLoan::ComposeReturn;
	using FrameLoan::Found;
	using FrameLoan::Tag;
	const std::vector<Tag> tags{ { .slot = 7, .base = 0x00075FE4, .name = "Sam's Fusion Core", .core = true }, { .slot = 0, .base = 0x00140C58, .name = "Sam's T-60 Helmet" },
		{ .slot = 3, .base = 0x00140C5A, .name = "Sam's T-60 Left Arm" } };
	const auto back = ComposeReturn(tags, { { .slot = 0, .health = 0.4f }, { .slot = 7, .health = 0.75f } });
	CHECK(back.size() == 3);
	CHECK((back[0] == Protocol::ReturnedItem{ .slot = 0, .found = true, .health = 0.4f }));
	CHECK((back[1] == Protocol::ReturnedItem{ .slot = 3, .found = false, .health = -1.0f }));
	CHECK((back[2] == Protocol::ReturnedItem{ .slot = 7, .found = true, .health = 0.75f }));
	// Found twice (on our player and in the copy): the lower condition. A condition out of range is none.
	const auto twice = ComposeReturn(tags, { { .slot = 3, .health = 0.9f }, { .slot = 3, .health = 0.2f }, { .slot = 0, .health = std::numeric_limits<float>::quiet_NaN() } });
	CHECK((twice[0] == Protocol::ReturnedItem{ .slot = 0, .found = true, .health = -1.0f }));
	CHECK((twice[1] == Protocol::ReturnedItem{ .slot = 3, .found = true, .health = 0.2f }));
	CHECK(FrameLoan::Health(1.5f) == 1.0f);
	CHECK(FrameLoan::Health(-0.5f) == -1.0f);
	// A slot named twice is answered once.
	const auto doubled = ComposeReturn({ { .slot = 1, .base = 1 }, { .slot = 1, .base = 2 } }, {});
	CHECK(doubled.size() == 1);
	// Our copy gone (unloaded with its cell, what it held with it): one not found went with it, and is left out.
	const auto gone = ComposeReturn(tags, { { .slot = 3, .health = 0.5f } }, true);
	REQUIRE(gone.size() == 1);
	CHECK((gone[0] == Protocol::ReturnedItem{ .slot = 3, .found = true, .health = 0.5f }));
}

TEST("frame loan: the owner wears down an item that came back lower, and keeps every other as it is, one not found too")
{
	using FrameLoan::AfterBack;
	using FrameLoan::AfterReturn;
	using FrameLoan::Back;
	using Protocol::ReturnedItem;
	CHECK((AfterReturn(0.8f, nullptr) == AfterBack{}));  // its copy never made (a mod the borrower lacks)
	const ReturnedItem worn{ .slot = 0, .found = true, .health = 0.5f };
	CHECK((AfterReturn(0.8f, &worn) == AfterBack{ .what = Back::kWear, .health = 0.5f }));
	const ReturnedItem better{ .slot = 0, .found = true, .health = 0.9f };
	CHECK((AfterReturn(0.8f, &better) == AfterBack{}));
	// Not found by the borrower's game: only a find that failed (on the rig all 6 of a worn kit, every return), never word
	// that the borrower kept it. The owner's stays: taken out on it, every lent kit was lost at its return.
	const ReturnedItem lost{ .slot = 0, .found = false, .health = -1.0f };
	CHECK((AfterReturn(0.8f, &lost) == AfterBack{}));
	CHECK((AfterReturn(-1.0f, &lost) == AfterBack{}));
	const ReturnedItem lostWithHealth{ .slot = 0, .found = false, .health = 0.1f };  // a health with it changes nothing
	CHECK((AfterReturn(0.8f, &lostWithHealth) == AfterBack{}));
	// A whole kit of 5 pieces and a core, none found: nothing of the owner's changes.
	const std::vector<FrameLoan::Tag> kit{ { .slot = 0, .base = 1, .name = "a" }, { .slot = 1, .base = 2, .name = "b" }, { .slot = 2, .base = 3, .name = "c" },
		{ .slot = 3, .base = 4, .name = "d" }, { .slot = 4, .base = 5, .name = "e" }, { .slot = 5, .base = 0x00075FE4, .name = "f", .core = true } };
	const auto none = FrameLoan::ComposeReturn(kit, {});
	REQUIRE(none.size() == 6);
	for (const auto& item : none) {
		CHECK(!item.found);
		CHECK(AfterReturn(0.6f, &item).what == Back::kKeep);
	}
}

TEST("frame loan: a lent item whose name did not hold is taken from our copy by its base, never our player's own core")
{
	using FrameLoan::Found;
	using FrameLoan::Tag;
	using FrameLoan::TakeUnnamed;
	using FrameLoan::NotFound;
	const std::vector<Tag> tags{ { .slot = 0, .base = 0x00140C58, .name = "Sam's T-60 Helmet" }, { .slot = 3, .base = 0x00140C5A, .name = "Sam's T-60 Left Arm" },
		{ .slot = 4, .base = 0x00140C5A, .name = "Sam's T-60 Right Arm" }, { .slot = 7, .base = 0x00075FE4, .name = "Sam's Fusion Core", .core = true } };
	// Found by name: the helmet. The rest are looked for by base, in the order they were made.
	const auto missing = NotFound(tags, { Found{ .slot = 0, .health = 0.5f } });
	REQUIRE(missing.size() == 3);
	CHECK(missing[0].slot == 3);
	CHECK(missing[1].slot == 4);
	CHECK(missing[2].slot == 7);
	CHECK(NotFound(tags, { { .slot = 0 }, { .slot = 3 }, { .slot = 4 }, { .slot = 7 } }).empty());
	CHECK(NotFound({}, {}).empty());
	// Two missing of a base, both in the copy: both taken. One in it: one (the other is somewhere else in our world).
	CHECK(TakeUnnamed(2, 2, 0) == 2);
	CHECK(TakeUnnamed(2, 1, 0) == 1);
	CHECK(TakeUnnamed(1, 3, 0) == 1);  // never more than are missing: an own piece of that base stays for our player
	CHECK(TakeUnnamed(1, 0, 0) == 0);
	// A core: what our player lost of their own to the frame goes back to them, never taken as the lent one.
	CHECK(TakeUnnamed(1, 1, 1) == 0);  // the lent core ran down and one of theirs went in: it is theirs
	CHECK(TakeUnnamed(1, 2, 1) == 1);
	CHECK(TakeUnnamed(1, 1, -2) == 1);  // more of their own than as they got in: nothing held back
	CHECK(TakeUnnamed(1, 5, (std::numeric_limits<std::int32_t>::max)()) == 0);  // after a load, no count of theirs: cores stay
	CHECK(TakeUnnamed(0, 4, 0) == 0);
}

TEST("frame loan: a lent piece taken by its base is one with the mods its copy was made with, never our player's own with others")
{
	using FrameLoan::FitsUnnamed;
	const std::optional<std::vector<std::uint32_t>> made{ { 0x0001F2A1, 0x0001F2B0 } };
	CHECK(FitsUnnamed(made, { 0x0001F2A1, 0x0001F2B0 }));
	CHECK(FitsUnnamed(made, { 0x0001F2B0, 0x0001F2A1 }));  // any order
	// Our player's own piece of the base, put on from the Pip-Boy in place of the lent one: other mods, or fewer, or none.
	CHECK(!FitsUnnamed(made, { 0x0001F2A1, 0x0001F2C3 }));
	CHECK(!FitsUnnamed(made, { 0x0001F2A1 }));
	CHECK(!FitsUnnamed(made, {}));
	// A core (no instance): none made, none found.
	CHECK(FitsUnnamed(std::optional<std::vector<std::uint32_t>>{ std::vector<std::uint32_t>{} }, {}));
	CHECK(!FitsUnnamed(std::optional<std::vector<std::uint32_t>>{ std::vector<std::uint32_t>{} }, { 0x0001F2A1 }));
	// Not known (after a load, the co-save keeps no mods): any stack of the base.
	CHECK(FitsUnnamed(std::nullopt, { 0x0001F2C3 }));
}

TEST("frame loan: a frame our player wears all the way in is theirs, so nothing buries a copy worn on loan from under them")
{
	using FriendFrame::ChooseLeave;
	using FriendFrame::Leave;
	using FriendFrame::Ours;
	// All the way in, the engine has cleared the seat and has no last frame for them yet: only its worn frame names it. On the
	// rig the copy was buried as its owner's game shared it again after a load (or the session ended), and E then did
	// nothing: the engine's exit never finished.
	CHECK(Ours({ .wearing = true }));
	CHECK(ChooseLeave({ .ours = Ours({ .wearing = true }) }) == Leave::kRelease);
	CHECK(Ours({ .seated = true }));    // getting in
	CHECK(Ours({ .lastUsed = true }));  // got out of it last
	CHECK(!Ours({}));
	CHECK(ChooseLeave({ .ours = Ours({}) }) == Leave::kBury);
}

TEST("frame loan: the owner lends while they lend, the frame is theirs here, nobody is in it and nobody has it")
{
	using FrameLoan::ChooseLend;
	using Protocol::LoanRefusal;
	CHECK(ChooseLend({ .lends = true, .here = true }) == LoanRefusal::kNone);
	CHECK(ChooseLend({ .lends = false, .here = true }) == LoanRefusal::kNotLending);
	CHECK(ChooseLend({ .lends = true, .here = false }) == LoanRefusal::kUnavailable);
	CHECK(ChooseLend({ .lends = true, .here = true, .inUse = true }) == LoanRefusal::kUnavailable);
	CHECK(ChooseLend({ .lends = true, .here = true, .lentOut = true }) == LoanRefusal::kLent);
}

TEST("frame loan: the kit is every piece and one fusion core, nothing else a frame holds")
{
	using FrameLoan::KitStack;
	using FrameLoan::PickKit;
	const KitStack piece{ .piece = true, .fits = true };
	const KitStack core{ .core = true, .fits = true };
	const KitStack other{ .fits = true };
	const KitStack strange{ .piece = true, .fits = false };  // a runtime mod on it: no other game names it
	const auto kit = PickKit({ piece, core, other, piece, core, strange, piece });
	CHECK((kit == std::vector<std::size_t>{ 0, 1, 3, 6 }));
	std::vector<KitStack> many(40, piece);
	CHECK(PickKit(many).size() == Protocol::MAX_LENT_ITEMS);
	CHECK(PickKit({}).empty());
}

TEST("frame loan: a return only ever lowers a condition")
{
	using FrameLoan::HealthAfter;
	using Protocol::ReturnedItem;
	CHECK(HealthAfter(0.8f, { .slot = 0, .found = true, .health = 0.5f }) == 0.5f);
	CHECK(!HealthAfter(0.5f, { .slot = 0, .found = true, .health = 0.8f }));  // repaired on the way: no
	CHECK(!HealthAfter(0.5f, { .slot = 0, .found = false, .health = -1.0f }));
	CHECK(!HealthAfter(0.5f, { .slot = 0, .found = true, .health = -1.0f }));
	CHECK(!HealthAfter(0.5f, { .slot = 0, .found = true, .health = 1.5f }));
	// One lent at its full condition, with none noted on it.
	CHECK(HealthAfter(-1.0f, { .slot = 0, .found = true, .health = 0.9f }) == 0.9f);
	CHECK(!HealthAfter(-1.0f, { .slot = 0, .found = true, .health = 1.0f }));
}

TEST("frame loan: the owner's frame goes where the borrower left it, or stays where it stood")
{
	using FrameLoan::ChoosePlace;
	using FrameLoan::Place;
	Protocol::FrameReturn back{ .borrowerId = 2, .ownerId = 1, .spawnId = 0xFF800001, .ended = false, .cell = 0, .worldspace = 0x0000003C, .x = 1, .y = 2, .z = 3 };
	CHECK(ChoosePlace(back) == Place::kMove);
	back.worldspace = 0;
	back.cell = 0x0001F278;
	CHECK(ChoosePlace(back) == Place::kMove);
	back.cell = 0;  // a place our game has no form for
	CHECK(ChoosePlace(back) == Place::kStay);
	back.cell = 0x0001F278;
	back.ended = true;
	CHECK(ChoosePlace(back) == Place::kStay);
}

TEST("frame loan: the owner's frame given back is told where it goes until the console's moves land, or for LANDING_WAIT")
{
	using FrameLoan::Landed;
	using FrameLoan::Landing;
	using FrameLoan::LANDED_WITHIN;
	using FrameLoan::LANDING_WAIT;
	const float nan = std::numeric_limits<float>::quiet_NaN();
	// Landed: at the spot, or near it (setpos takes whole units, the engine settles it), at once or later.
	CHECK(Landed(0.0f, 0ms) == Landing::kLanded);
	CHECK(Landed(0.9f, 100ms) == Landing::kLanded);
	CHECK(Landed(LANDED_WITHIN, LANDING_WAIT - 1ms) == Landing::kLanded);
	CHECK(Landed(LANDED_WITHIN, LANDING_WAIT + 1s) == Landing::kLanded);
	// Still where it stood (the moves not run yet), or in another place (NaN): waits on, the move still told.
	CHECK(Landed(8800.0f, 0ms) == Landing::kWait);
	CHECK(Landed(LANDED_WITHIN + 1.0f, LANDING_WAIT - 1ms) == Landing::kWait);
	CHECK(Landed(nan, 250ms) == Landing::kWait);
	// Never landed: given up after LANDING_WAIT (logged where it is), never waited on for good.
	CHECK(Landed(8800.0f, LANDING_WAIT) == Landing::kGiveUp);
	CHECK(Landed(nan, LANDING_WAIT + 1s) == Landing::kGiveUp);
}

TEST("frame loan: the owner's frame given back is moved onto our player only after ANCHOR_WAIT with nothing in the spot's cell")
{
	using FrameLoan::ANCHOR_WAIT;
	using FrameLoan::OntoPlayer;
	CHECK(!OntoPlayer(std::nullopt));  // not looked for yet with the spot in sight
	CHECK(!OntoPlayer(0s));
	CHECK(!OntoPlayer(ANCHOR_WAIT - 1ms));
	CHECK(OntoPlayer(ANCHOR_WAIT));
	CHECK(OntoPlayer(ANCHOR_WAIT + 1min));
}

TEST("frame loan: the LOAN record reads back as written, and nothing of a damaged one")
{
	FrameLoan::Record record{ .copy = 0xFF0012AB, .base = 0x0019DED9, .spawnId = 0xFF800005, .owner = 3 };
	record.tags.push_back({ .slot = 0, .base = 0x00140C58, .name = "Sam's T-60 Helmet" });
	record.tags.push_back({ .slot = 7, .base = 0x00075FE4, .name = "Sam's Fusion Core", .core = true });
	const auto bytes = FrameLoan::Encode(record);
	CHECK(FrameLoan::Decode(bytes) == record);
	for (std::size_t cut = 0; cut < bytes.size(); ++cut) {
		CHECK(!FrameLoan::Decode({ bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(cut) }));
	}
	auto longer = bytes;
	longer.push_back(0);
	CHECK(!FrameLoan::Decode(longer));
	auto badCore = bytes;
	badCore[17 + 1 + 4] = 2;  // the first tag's core flag
	CHECK(!FrameLoan::Decode(badCore));
	CHECK(!FrameLoan::Decode(FrameLoan::Encode({})));  // no copy
	// A name longer than the record keeps is cut, not lost.
	FrameLoan::Record longName{ .copy = 1, .base = 2 };
	longName.tags.push_back({ .slot = 1, .base = 3, .name = std::string(300, 'x') });
	const auto cut = FrameLoan::Decode(FrameLoan::Encode(longName));
	CHECK(cut && cut->tags.size() == 1 && cut->tags[0].name.size() == FrameLoan::MAX_TAG_NAME);
}

TEST("frame loan: a worn loan's end forfeits the lent items not found, one forfeit each")
{
	using FrameLoan::Tag;
	const std::vector<Tag> tags{ { .slot = 0, .base = 0x10, .name = "Sam's T-60 Helmet" }, { .slot = 1, .base = 0x11, .name = "Sam's T-60 Left Arm" },
		{ .slot = 2, .base = 0x75FE4, .name = "Sam's Fusion Core", .core = true } };
	const std::vector<FrameLoan::Found> found{ { .slot = 1, .health = 0.5f } };
	const auto lost = FrameLoan::NotFound(tags, found);
	CHECK(lost.size() == 2 && lost[0].slot == 0 && lost[1].slot == 2);
	CHECK(FrameLoan::NotFound(tags, { { .slot = 0 }, { .slot = 1 }, { .slot = 2 } }).empty());
	std::vector<Tag> forfeited;
	FrameLoan::Forfeit(forfeited, lost);
	CHECK(forfeited.size() == 2 && forfeited[0].slot == 0 && forfeited[1].slot == 2);
	// A later loan of the same frame leaving the helmet behind again: a second forfeit of that name (two copies of it are
	// in our world, each taken once), the newest last.
	FrameLoan::Forfeit(forfeited, { tags[0] });
	CHECK(forfeited.size() == 3 && forfeited[2] == tags[0]);
	// A tag with no name is never forfeit (no item is named so; it would match nothing anyway).
	FrameLoan::Forfeit(forfeited, { { .slot = 3, .base = 0x12 } });
	CHECK(forfeited.size() == 3);
	// At most MAX_FORFEITS, the oldest going first.
	std::vector<Tag> many;
	for (std::uint32_t i = 0; i < FrameLoan::MAX_FORFEITS + 6; ++i) {
		many.push_back({ .slot = 0, .base = 0x1000 + i, .name = "Sam's piece" });
	}
	FrameLoan::Forfeit(forfeited, many);
	CHECK(forfeited.size() == FrameLoan::MAX_FORFEITS);
	CHECK(forfeited.front().base == 0x1000 + 6 && forfeited.back().base == 0x1000 + FrameLoan::MAX_FORFEITS + 5);
}

TEST("frame loan: only a lent item seen while worn is forfeit; one never in our copy is not")
{
	using FrameLoan::Tag;
	const std::vector<Tag> tags{ { .slot = 0, .base = 0x75FE4, .name = "Sam's Fusion Core", .core = true }, { .slot = 1, .base = 0x154ABD, .name = "Sam's T-60 Helmet" },
		{ .slot = 2, .base = 0x154ABE, .name = "Sam's T-60 Left Arm" } };
	// The rig's batch 12: the kit gone from our copy before our player got in, nothing seen while worn, nothing found at the
	// return. Nothing is forfeit (it was six a loan, eight loans filling the list with 48).
	CHECK(FrameLoan::Forfeits(tags, {}, {}).empty());
	CHECK(FrameLoan::NotFound(tags, {}).size() == 3);
	// Seen while worn and found at the return: nothing forfeit.
	const std::vector<std::uint8_t> all{ 0, 1, 2 };
	CHECK(FrameLoan::Forfeits(tags, { { .slot = 0 }, { .slot = 1 }, { .slot = 2 } }, all).empty());
	// Seen while worn and not found at the return (put in a chest): forfeit, one each.
	const auto lost = FrameLoan::Forfeits(tags, { { .slot = 1, .health = 0.4f } }, all);
	CHECK(lost.size() == 2 && lost[0] == tags[0] && lost[1] == tags[2]);
	// Only the ones seen: the arm never was, so it is not forfeit though not found.
	const auto some = FrameLoan::Forfeits(tags, {}, { 1 });
	CHECK(some.size() == 1 && some[0] == tags[1]);
}

TEST("frame loan: the lent items seen while worn are held once each, and only lent ones")
{
	using FrameLoan::Tag;
	const std::vector<Tag> tags{ { .slot = 0, .base = 0x10, .name = "Sam's T-60 Helmet" }, { .slot = 3, .base = 0x11, .name = "Sam's T-60 Torso" } };
	std::vector<std::uint8_t> held;
	FrameLoan::Hold(held, tags, {});
	CHECK(held.empty());
	FrameLoan::Hold(held, tags, { 3 });
	CHECK(held == std::vector<std::uint8_t>{ 3 });
	// Seen again (in the copy as they got in, then on our player): still once.
	FrameLoan::Hold(held, tags, { 3, 0, 3 });
	CHECK(held == (std::vector<std::uint8_t>{ 3, 0 }));
	// A slot no lent item has is never held.
	FrameLoan::Hold(held, tags, { 7 });
	CHECK(held.size() == 2);
	// A save made in the frame notes only those, in the kit's order: its load forfeits no more than the loan's end would.
	CHECK(FrameLoan::Held(tags, held) == tags);
	CHECK(FrameLoan::Held(tags, { 3 }) == std::vector<Tag>{ tags[1] });
	CHECK(FrameLoan::Held(tags, {}).empty());
	CHECK(FrameLoan::Held({}, { 0, 3 }).empty());
}

TEST("frame loan: the lent items are looked for as our player gets in and before a save, then a while, and then no more")
{
	using namespace std::chrono_literals;
	using FrameLoan::LooksForHeld;
	// As they get in, and before a save (forced): whenever some are not seen yet.
	CHECK(LooksForHeld(0, 6, true, 0ms, 0ms));
	CHECK(LooksForHeld(5, 6, true, 2h, 0ms));
	// All seen: never again, forced or not.
	CHECK(!LooksForHeld(6, 6, true, 0ms, 1s));
	CHECK(!LooksForHeld(6, 6, false, 1s, 1s));
	CHECK(!LooksForHeld(0, 0, true, 0ms, 0ms));
	// After they got in: every CONFIRM_EVERY, for CONFIRM_FOR, and then it stops (the kit gone before they got in).
	CHECK(!LooksForHeld(0, 6, false, 1s, FrameLoan::CONFIRM_EVERY - 1ms));
	CHECK(LooksForHeld(0, 6, false, 1s, FrameLoan::CONFIRM_EVERY));
	CHECK(LooksForHeld(0, 6, false, FrameLoan::CONFIRM_FOR - 1ms, 1s));
	CHECK(!LooksForHeld(0, 6, false, FrameLoan::CONFIRM_FOR, 1s));
	CHECK(!LooksForHeld(0, 6, false, 3h, 1s));
}

TEST("frame loan: after the lend our copy keeps the kit by its names, and nothing of the base's container, even of a lent base")
{
	using FrameLoan::KeepsAfterLend;
	using FrameLoan::Tag;
	const std::vector<Tag> tags{ { .slot = 0, .base = 0x75FE4, .name = "Sam's Fusion Core", .core = true }, { .slot = 1, .base = 0x154ABD, .name = "Sam's T-60 Helmet" } };
	// Every name held: the kit stays, and a piece or core the engine filled the list with goes, of a lent base too.
	CHECK(KeepsAfterLend(tags, 0x154ABD, "Sam's T-60 Helmet", true));
	CHECK(KeepsAfterLend(tags, 0x75FE4, "Sam's Fusion Core", true));
	CHECK(!KeepsAfterLend(tags, 0x154ABD, "", true));
	CHECK(!KeepsAfterLend(tags, 0x75FE4, "", true));
	CHECK(!KeepsAfterLend(tags, 0x154ABE, "", true));
	// A name of the kit on another base is not it.
	CHECK(!KeepsAfterLend(tags, 0x154ABE, "Sam's T-60 Helmet", true));
	// A name that did not hold: every stack of a lent base stays (it may be the kit), nothing else.
	CHECK(KeepsAfterLend(tags, 0x154ABD, "", false));
	CHECK(KeepsAfterLend(tags, 0x75FE4, "", false));
	CHECK(!KeepsAfterLend(tags, 0x154ABE, "", false));
	// No kit: nothing stays.
	CHECK(!KeepsAfterLend({}, 0x154ABD, "", true));
	CHECK(!KeepsAfterLend({}, 0x154ABD, "", false));
}

TEST("frame loan: the LOAN record keeps the forfeits, reads an older build's, and forfeits nothing of a damaged one")
{
	using FrameLoan::Decode;
	using FrameLoan::Encode;
	FrameLoan::Record record{ .copy = 0xFF0012AB, .base = 0x0019DED9, .spawnId = 0xFF800005, .owner = 3 };
	record.tags.push_back({ .slot = 0, .base = 0x00140C58, .name = "Sam's T-60 Helmet" });
	record.forfeited.push_back({ .slot = 2, .base = 0x00140C5A, .name = "Sam's T-60 Left Arm" });
	record.forfeited.push_back({ .slot = 7, .base = 0x00075FE4, .name = "Sam's Fusion Core", .core = true });
	const auto bytes = Encode(record);
	CHECK(Decode(bytes) == record);
	CHECK(Decode(bytes, FrameLoan::RECORD_VERSION) == record);
	for (std::size_t cut = 0; cut < bytes.size(); ++cut) {
		CHECK(!Decode({ bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(cut) }));
	}
	auto longer = bytes;
	longer.push_back(0);
	CHECK(!Decode(longer));
	// The forfeits alone, with nothing of a loan (a save made after the loan ended): kept, and nothing to clean up.
	FrameLoan::Record alone;
	alone.forfeited = record.forfeited;
	const auto aloneRead = Decode(Encode(alone));
	CHECK(aloneRead == alone);
	CHECK(aloneRead && FrameLoan::ChooseAfterLoad(*aloneRead, false, 0, false) == FrameLoan::AfterLoad::kNothing);
	CHECK(!Decode(Encode({})));  // nothing at all
	// A loan's with an empty list.
	auto none = record;
	none.forfeited.clear();
	CHECK(Decode(Encode(none)) == none);
	// An older build's (version 1: the loan alone, with no count of forfeits after it) reads with none forfeited; read as
	// the other version, neither layout is taken for the other.
	auto older = Encode(none);
	CHECK(older.back() == 0);
	older.pop_back();
	CHECK(Decode(older, 1) == none);
	CHECK(!Decode(older, 2));
	CHECK(!Decode(bytes, 1));
	CHECK(!Decode(bytes, 0));
	CHECK(!Decode(bytes, FrameLoan::RECORD_VERSION + 1));
	// Damaged: a count over the most, a core flag that is no flag, a name longer than what is left.
	const std::size_t forfeitsAt = 17 + 1 + 4 + 1 + 1 + record.tags[0].name.size();
	CHECK(bytes[forfeitsAt] == 2);
	auto tooMany = bytes;
	tooMany[forfeitsAt] = static_cast<std::uint8_t>(FrameLoan::MAX_FORFEITS + 1);
	CHECK(!Decode(tooMany));
	auto badCore = bytes;
	badCore[forfeitsAt + 1 + 1 + 4] = 2;
	CHECK(!Decode(badCore));
	auto longName = bytes;
	longName[forfeitsAt + 1 + 1 + 4 + 1] = 255;
	CHECK(!Decode(longName));
	// Whatever any byte is, the record reads within its bytes (and a loan with no copy is never read).
	for (std::size_t i = 0; i < bytes.size(); ++i) {
		for (const std::uint8_t value : { std::uint8_t{ 0 }, std::uint8_t{ 1 }, std::uint8_t{ 0x7F }, std::uint8_t{ 0xFF } }) {
			auto changed = bytes;
			changed[i] = value;
			const auto read = Decode(changed);
			CHECK(!read || read->copy != 0 || read->tags.empty());
		}
	}
	// Of more forfeits than the record keeps, the newest.
	FrameLoan::Record full;
	for (std::uint32_t i = 0; i < FrameLoan::MAX_FORFEITS + 3; ++i) {
		full.forfeited.push_back({ .slot = 0, .base = 0x2000 + i, .name = "Sam's piece" });
	}
	const auto fullRead = Decode(Encode(full));
	CHECK(fullRead && fullRead->forfeited.size() == FrameLoan::MAX_FORFEITS && fullRead->forfeited.front().base == 0x2000 + 3);
}

TEST("frame loan: the spawn lent to us is held from the kit coming until the loan ends, and spawn id 0 is never held")
{
	using FrameLoan::HoldsSpawn;
	CHECK(!HoldsSpawn(Stage::kNone, 7, 7));
	CHECK(!HoldsSpawn(Stage::kAsked, 7, 7));
	CHECK(HoldsSpawn(Stage::kLent, 7, 7));
	CHECK(HoldsSpawn(Stage::kWorn, 7, 7));
	CHECK(HoldsSpawn(Stage::kOut, 7, 7));
	CHECK(!HoldsSpawn(Stage::kWorn, 7, 8));
	// A loan worn on past its session lets go of its id: no spawn of the next session is taken for it.
	CHECK(!HoldsSpawn(Stage::kWorn, 0, 0));
	CHECK(!HoldsSpawn(Stage::kWorn, 0, 7));
}

TEST("frame loan: the frame we got out of is told as parked unless it is lent out or the copy lent to us")
{
	using FrameLoan::TellsParked;
	CHECK(TellsParked(false, false));
	CHECK(!TellsParked(true, false));
	CHECK(!TellsParked(false, true));
	CHECK(!TellsParked(true, true));
}

TEST("frame loan: the clean-up after a load waits the exit settle once our player is out")
{
	using FrameLoan::CleanupDue;
	CHECK(!CleanupDue(true, std::nullopt));
	CHECK(!CleanupDue(true, 1s));
	CHECK(CleanupDue(true, 2s));
	CHECK(CleanupDue(true, 5s));
	CHECK(CleanupDue(false, std::nullopt));  // no copy: nothing to settle
}

TEST("frame loan: while our player is sent out of the frame a loaded save had them in, no friend's frame copy stands near them")
{
	using FrameLoan::KeepsClear;
	// The rig's batch 14: stuck with the owner's frame copy ~25 units off (3 of 3); out with it 48 units off or more.
	CHECK(KeepsClear(true, 25.0f));
	CHECK(KeepsClear(true, 0.0f));
	CHECK(KeepsClear(true, 48.0f));
	CHECK(KeepsClear(true, FrameLoan::EXIT_CLEARANCE));
	CHECK(!KeepsClear(true, FrameLoan::EXIT_CLEARANCE + 1.0f));
	CHECK(!KeepsClear(true, std::numeric_limits<float>::quiet_NaN()));  // in another place
	CHECK(!KeepsClear(false, 25.0f));                                    // out of it, or no clean-up: copies stand where they are
}

TEST("frame loan: a send-out that never gets our player out takes the lent items off them once, after a while")
{
	using FrameLoan::TakesWornBack;
	CHECK(!TakesWornBack(std::nullopt, false));  // not sent out yet
	CHECK(!TakesWornBack(5s, false));            // the rig's loads were out within 5 s
	CHECK(!TakesWornBack(19s, false));
	CHECK(TakesWornBack(FrameLoan::SEND_OUT_LIMIT, false));
	CHECK(TakesWornBack(10min, false));
	CHECK(!TakesWornBack(10min, true));  // once
}

TEST("frame loan: after loading a save made in a borrowed frame, our player is sent out and the copy and the lent items go")
{
	using FrameLoan::AfterLoad;
	using FrameLoan::ChooseAfterLoad;
	FrameLoan::Record record{ .copy = 0xFF0012AB, .base = 0x0019DED9, .spawnId = 0xFF800005, .owner = 3 };
	record.tags.push_back({ .slot = 0, .base = 0x00140C58, .name = "Sam's T-60 Helmet" });
	CHECK(ChooseAfterLoad(record, true, 0x0019DED9, true) == AfterLoad::kAll);
	// The id names something else now: only the named items go.
	CHECK(ChooseAfterLoad(record, true, 0x0019DEDA, true) == AfterLoad::kItems);
	CHECK(ChooseAfterLoad(record, true, 0x0019DED9, false) == AfterLoad::kItems);
	CHECK(ChooseAfterLoad(record, false, 0, false) == AfterLoad::kItems);
	record.tags.clear();
	CHECK(ChooseAfterLoad(record, false, 0, false) == AfterLoad::kNothing);
	CHECK(ChooseAfterLoad({}, true, 0x0019DED9, true) == AfterLoad::kNothing);
}

TEST("frame loan: a worn loan that ends with its owner still in the session sends our player out, every way it ends")
{
	using FrameLoan::OwnerlessFacts;
	using FrameLoan::SendsOut;
	using FrameLoan::SaysOwnerLeft;
	using FrameLoan::NextStep;
	const OwnerlessFacts worn{ .stage = Stage::kWorn, .ownerless = true, .ownerHere = true, .in = true };
	// The loan held: never sent out of it.
	auto facts = worn;
	facts.ownerless = false;
	CHECK(!SendsOut(facts, std::nullopt));
	// Ended, its owner gone (they left, or the session is over): worn on, the suit going as they get out.
	facts = worn;
	facts.ownerHere = false;
	CHECK(!SendsOut(facts, std::nullopt));
	CHECK(SaysOwnerLeft(false));
	// Each way it ends with them still here: the server's end (their game's load, or their player got into it as a late
	// grant went out), our link's failure and our rejoin, or theirs and their rejoin. The same facts in each once the
	// owner is in the session with us: sent out at once, not told they left.
	CHECK(SendsOut(worn, std::nullopt));
	CHECK(!SaysOwnerLeft(true));
	// Again every SEND_OUT_EVERY while they are still in it, not every frame.
	CHECK(!SendsOut(worn, 1s));
	CHECK(SendsOut(worn, FrameLoan::SEND_OUT_EVERY));
	// Out of it: the settle, then the loan's end (Finish: an ownerless suit goes, with no return).
	facts = worn;
	facts.in = false;
	CHECK(!SendsOut(facts, std::nullopt));
	CHECK(NextStep(Stage::kWorn, 1s, { .copyThere = true, .in = false }) == Step::kOut);
	CHECK(NextStep(Stage::kOut, FrameLoan::EXIT_SETTLE, { .copyThere = true, .in = false }) == Step::kReturn);
	// Out and back in within the settle: worn again, and sent out again.
	CHECK(NextStep(Stage::kOut, 500ms, { .copyThere = true, .in = true }) == Step::kWorn);
	CHECK(SendsOut(worn, FrameLoan::SEND_OUT_EVERY));
	// Only a worn suit: an ask, a lend not got into yet and the settle after getting out are none of its business.
	for (const auto stage : { Stage::kNone, Stage::kAsked, Stage::kLent, Stage::kOut }) {
		facts = worn;
		facts.stage = stage;
		CHECK(!SendsOut(facts, std::nullopt));
	}
}


TEST("frame loan: our frame is held in memory from the offer until its loan is over and nothing waits for it, and let go of only with its 3D in")
{
	using FrameLoan::ChooseHold;
	using FrameLoan::FrameHold;
	// Offered or lent and not held: held now, loaded or not (one already in an unloaded cell is held as found).
	CHECK(ChooseHold(false, true, false, true) == FrameHold::kKeep);
	CHECK(ChooseHold(false, true, false, false) == FrameHold::kKeep);
	CHECK(ChooseHold(false, true, true, true) == FrameHold::kKeep);
	// Never lent: nothing.
	CHECK(ChooseHold(false, false, false, true) == FrameHold::kNone);
	CHECK(ChooseHold(false, false, true, false) == FrameHold::kNone);
	// Held and lent still (the borrower walked on with our player far away): kept, whatever its 3D.
	CHECK(ChooseHold(true, true, false, false) == FrameHold::kNone);
	CHECK(ChooseHold(true, true, false, true) == FrameHold::kNone);
	// The loan over: kept while a move to where it was given back, or what came back to be put on it, waits for it.
	CHECK(ChooseHold(true, false, true, true) == FrameHold::kNone);
	CHECK(ChooseHold(true, false, true, false) == FrameHold::kNone);
	// And while its cell is not loaded: never let go of where the engine would free it unmoved.
	CHECK(ChooseHold(true, false, false, false) == FrameHold::kNone);
	// Over, nothing waiting, its 3D in: let go of.
	CHECK(ChooseHold(true, false, false, true) == FrameHold::kLetGo);
	// An offer given up unconfirmed (LEND_WAIT): kept HOLD_AFTER_OFFER more, for a late grant whose word our player may be
	// walking away from; then let go of as any other (its 3D in).
	CHECK(ChooseHold(true, false, false, true, 0s) == FrameHold::kNone);
	CHECK(ChooseHold(true, false, false, true, FrameLoan::HOLD_AFTER_OFFER - 1s) == FrameHold::kNone);
	CHECK(ChooseHold(true, false, false, true, FrameLoan::HOLD_AFTER_OFFER) == FrameHold::kLetGo);
	CHECK(ChooseHold(true, false, false, false, FrameLoan::HOLD_AFTER_OFFER) == FrameHold::kNone);
	// Room for every frame our game shares.
	static_assert(FrameLoan::MAX_HELD >= 12);
	static_assert(FrameLoan::HOLD_AFTER_OFFER >= std::chrono::minutes(1));  // well past a stall that outlasts LEND_WAIT (15 s)
}

TEST("frame loan: a send-out that never gets our player out runs the engine's exit a few times, spaced, then tells them, once")
{
	using FrameLoan::Force;
	using FrameLoan::ForceFacts;
	using FrameLoan::ForcesOut;
	// Sent out SEND_OUT_LIMIT ago, nothing else has them, the power armor state still.
	const ForceFacts due{ .sinceFirst = FrameLoan::SEND_OUT_LIMIT, .steady = FrameLoan::STATE_STEADY };
	// Not sent out yet, or not for long: the send-outs have it.
	auto facts = due;
	facts.sinceFirst.reset();
	CHECK(ForcesOut(facts) == Force::kNone);
	facts.sinceFirst = FrameLoan::SEND_OUT_LIMIT - 1s;
	CHECK(ForcesOut(facts) == Force::kNone);
	// Still in SEND_OUT_LIMIT after the first: the engine's exit, at once.
	CHECK(ForcesOut(due) == Force::kForce);
	// Not again until FORCE_EVERY after the last.
	facts = due;
	facts.forced = 1;
	facts.sinceForced = 1s;
	CHECK(ForcesOut(facts) == Force::kNone);
	facts.sinceForced = FrameLoan::FORCE_EVERY;
	CHECK(ForcesOut(facts) == Force::kForce);
	facts.forced = FrameLoan::MAX_FORCES - 1;
	CHECK(ForcesOut(facts) == Force::kForce);
	// MAX_FORCES of them and still in: told, once, and nothing after.
	facts.forced = FrameLoan::MAX_FORCES;
	CHECK(ForcesOut(facts) == Force::kTellStuck);
	facts.sinceForced = 1s;
	CHECK(ForcesOut(facts) == Force::kNone);
	facts.sinceForced = 1h;
	facts.told = true;
	CHECK(ForcesOut(facts) == Force::kNone);
	// Spaced wider than the send-outs, so a send-out's exit begun has its frames to go on before the next forced one.
	static_assert(FrameLoan::FORCE_EVERY >= FrameLoan::SEND_OUT_EVERY);
}

TEST("frame loan: the forced exit waits while anything else has our player: a vertibird's seat, off the ground, a menu, an exit going on")
{
	using FrameLoan::ClearToForce;
	using FrameLoan::Force;
	using FrameLoan::ForceFacts;
	using FrameLoan::ForcesOut;
	const ForceFacts due{ .sinceFirst = FrameLoan::SEND_OUT_LIMIT, .steady = FrameLoan::STATE_STEADY };
	CHECK(ClearToForce(due));
	// Seated in other furniture than the frame (a vertibird ride in the suit: the vanilla exit refuses there, and the begin
	// would put the frame at them in the air, the finish set them down in the seat out of it).
	auto facts = due;
	facts.otherSeat = true;
	CHECK(!ClearToForce(facts));
	CHECK(ForcesOut(facts) == Force::kNone);
	// Jumping, falling, flying, swimming or climbing.
	facts = due;
	facts.offGround = true;
	CHECK(ForcesOut(facts) == Force::kNone);
	// Any menu (dialogue, VATS, a terminal, a lock, waiting, sleeping, a message box, the inventory ones, the console), or a
	// loading screen.
	facts = due;
	facts.menu = true;
	CHECK(ForcesOut(facts) == Force::kNone);
	// The power armor state changed a moment ago (an exit going on by itself): never run over it.
	facts = due;
	facts.steady = FrameLoan::STATE_STEADY - 1s;
	CHECK(ForcesOut(facts) == Force::kNone);
	facts.steady = FrameLoan::STATE_STEADY;
	CHECK(ForcesOut(facts) == Force::kForce);
	// A try put off so is no try: the next one is the first still, as soon as nothing has them.
	facts = due;
	facts.menu = true;
	for (int i = 0; i < 10; ++i) {
		CHECK(ForcesOut(facts) == Force::kNone);
	}
	facts.menu = false;
	CHECK(facts.forced == 0);
	CHECK(ForcesOut(facts) == Force::kForce);
	// Nor are they told while something else has them; the word waits too.
	facts = due;
	facts.forced = FrameLoan::MAX_FORCES;
	facts.sinceForced = FrameLoan::FORCE_EVERY;
	facts.otherSeat = true;
	CHECK(ForcesOut(facts) == Force::kNone);
	facts.otherSeat = false;
	CHECK(ForcesOut(facts) == Force::kTellStuck);
}

TEST("frame loan: the send-outs stop as the forced exit is due, and a power armor state that never settles is told of all the same")
{
	using FrameLoan::Force;
	using FrameLoan::ForceFacts;
	using FrameLoan::ForcesOut;
	using FrameLoan::SendsAgain;
	// Sent out (the first, and again) until SEND_OUT_LIMIT after the first, and not from then on: no send-out keeps the
	// state from settling for the forced exit, nor lands on one.
	CHECK(SendsAgain(std::nullopt));
	CHECK(SendsAgain(0s));
	CHECK(SendsAgain(FrameLoan::SEND_OUT_LIMIT - 1s));
	CHECK(!SendsAgain(FrameLoan::SEND_OUT_LIMIT));
	CHECK(!SendsAgain(FrameLoan::SEND_OUT_LIMIT + 1h));
	// The state moves all the time (never STATE_STEADY): no run, at any time after SEND_OUT_LIMIT, until the word's own
	// deadline, when they are told once, with no run made.
	ForceFacts facts{ .steady = FrameLoan::STATE_STEADY - 1s };
	for (auto since = FrameLoan::SEND_OUT_LIMIT; since < FrameLoan::TELL_STUCK_AFTER; since += 1s) {
		facts.sinceFirst = since;
		CHECK(ForcesOut(facts) == Force::kNone);
	}
	facts.sinceFirst = FrameLoan::TELL_STUCK_AFTER;
	CHECK(ForcesOut(facts) == Force::kTellStuck);
	facts.told = true;
	facts.sinceFirst = FrameLoan::TELL_STUCK_AFTER + 1h;
	CHECK(ForcesOut(facts) == Force::kNone);
	// The same with a run or two made before it stopped settling.
	facts = ForceFacts{ .sinceFirst = FrameLoan::TELL_STUCK_AFTER, .forced = 1, .sinceForced = FrameLoan::FORCE_EVERY, .steady = 0s };
	CHECK(ForcesOut(facts) == Force::kTellStuck);
	// Settled after the word: the runs left are still made.
	facts.told = true;
	facts.steady = FrameLoan::STATE_STEADY;
	CHECK(ForcesOut(facts) == Force::kForce);
	// The deadline waits on a seat, the ground and a menu as the runs do.
	facts = ForceFacts{ .sinceFirst = FrameLoan::TELL_STUCK_AFTER, .otherSeat = true };
	CHECK(ForcesOut(facts) == Force::kNone);
	facts.otherSeat = false;
	facts.menu = true;
	CHECK(ForcesOut(facts) == Force::kNone);
	facts.menu = false;
	facts.offGround = true;
	CHECK(ForcesOut(facts) == Force::kNone);
	facts.offGround = false;
	CHECK(ForcesOut(facts) == Force::kTellStuck);
	// Later than the runs' own word would come if they settled (MAX_FORCES spaced FORCE_EVERY after SEND_OUT_LIMIT).
	static_assert(FrameLoan::TELL_STUCK_AFTER >= FrameLoan::SEND_OUT_LIMIT + FrameLoan::FORCE_EVERY * FrameLoan::MAX_FORCES);
}

TEST("frame loan: both fusion cores are cores, by their ids, and no other ammunition is")
{
	using FrameLoan::IsCoreId;
	CHECK(IsCoreId(0x00075FE4));  // AmmoFusionCore
	CHECK(IsCoreId(0x001BBFCA));  // AmmoFusionCoreNoSteal: what a frame found in the world holds
	CHECK(!IsCoreId(0x0001F66B));  // 10mm rounds
	CHECK(!IsCoreId(0x001BBFC9));
	CHECK(!IsCoreId(0));
}

namespace
{
	using FrameLoan::CoreStack;
	using Cores = std::vector<CoreStack>;
	constexpr std::uint32_t ORDINARY = FrameLoan::FUSION_CORE;
	constexpr std::uint32_t NO_STEAL = FrameLoan::FUSION_CORE_NO_STEAL;

	std::int32_t Total(const Cores& a_stacks)
	{
		std::int32_t n = 0;
		for (const auto& stack : a_stacks) {
			n += stack.count;
		}
		return n;
	}
}

TEST("frame loan: a borrower with no cores has none written down and none given back, even if the frame holds a core")
{
	// Nothing on them before or after, a core (the frame's own, say) in the frame: nothing moved, nothing returned.
	const auto moved = FrameLoan::CoresMoved({}, {}, { { ORDINARY, 1, 1.0f } });
	CHECK(moved.empty());
	const auto back = FrameLoan::CoresToGiveBack(moved, { { ORDINARY, 1, 1.0f } });
	CHECK(back.give.empty());
	CHECK(back.missing == 0);
}

TEST("frame loan: one ordinary core the activate moved goes back, and one it left on them does not")
{
	// Moved: 1 before, 0 after, 1 in the frame.
	const auto moved = FrameLoan::CoresMoved({ { ORDINARY, 1, 1.0f } }, {}, { { ORDINARY, 1, 1.0f } });
	REQUIRE(moved.size() == 1);
	CHECK(moved[0].count == 1);
	const auto back = FrameLoan::CoresToGiveBack(moved, { { ORDINARY, 1, 1.0f } });
	REQUIRE(back.give.size() == 1);
	CHECK(back.give[0].base == ORDINARY);
	CHECK(back.give[0].count == 1);
	CHECK(back.missing == 0);
	// Not moved: still on them after the entry, the frame holds none of theirs.
	CHECK(FrameLoan::CoresMoved({ { ORDINARY, 1, 1.0f } }, { { ORDINARY, 1, 1.0f } }, {}).empty());
	// Two of them, one moved.
	const auto one = FrameLoan::CoresMoved({ { ORDINARY, 2, 1.0f } }, { { ORDINARY, 1, 1.0f } }, { { ORDINARY, 1, 1.0f } });
	CHECK(Total(one) == 1);
}

TEST("frame loan: a half-used core the activate moved goes back at its charge, not another stack of its base")
{
	// They hold a full core and a half-used one; the entry moved the half-used one.
	const Cores before{ { ORDINARY, 1, 1.0f }, { ORDINARY, 1, 0.5f } };
	const Cores after{ { ORDINARY, 1, 1.0f } };
	const Cores frame{ { ORDINARY, 1, 0.5f } };
	const auto  moved = FrameLoan::CoresMoved(before, after, frame);
	REQUIRE(moved.size() == 1);
	CHECK(moved[0].charge == 0.5f);
	// The frame holds, besides, a full core of its own base (an unnamed one, more than was moved): only the half-used goes.
	const auto back = FrameLoan::CoresToGiveBack(moved, { { ORDINARY, 1, 1.0f }, { ORDINARY, 1, 0.5f } });
	REQUIRE(back.give.size() == 1);
	CHECK(back.give[0].charge == 0.5f);
	CHECK(back.give[0].count == 1);
}

TEST("frame loan: a no-steal core, and both kinds, go back each as its own base")
{
	const auto none = FrameLoan::CoresMoved({ { NO_STEAL, 1, 1.0f } }, {}, { { NO_STEAL, 1, 1.0f } });
	REQUIRE(none.size() == 1);
	CHECK(none[0].base == NO_STEAL);
	const auto backNone = FrameLoan::CoresToGiveBack(none, { { NO_STEAL, 1, 1.0f } });
	REQUIRE(backNone.give.size() == 1);
	CHECK(backNone.give[0].base == NO_STEAL);
	// Both kinds on them, the entry moved the ordinary one: the no-steal one is not touched, and an ordinary core in the
	// frame is not handed back for a no-steal one.
	const Cores both{ { ORDINARY, 1, 1.0f }, { NO_STEAL, 1, 1.0f } };
	const auto  moved = FrameLoan::CoresMoved(both, { { NO_STEAL, 1, 1.0f } }, { { ORDINARY, 1, 1.0f } });
	REQUIRE(moved.size() == 1);
	CHECK(moved[0].base == ORDINARY);
	const auto back = FrameLoan::CoresToGiveBack(moved, { { NO_STEAL, 1, 1.0f } });
	CHECK(back.give.empty());
	CHECK(back.missing == 1);
}

TEST("frame loan: an activate's baseline is the most of each core any read from a frame before the activate's own saw")
{
	FrameLoan::CoreSnapshots snaps{};
	CHECK(!FrameLoan::BaselineAt(snaps, 10));  // nothing read yet: the activate reads the cores itself
	FrameLoan::PushSnapshot(snaps, { { ORDINARY, 2, 1.0f } }, 9);
	FrameLoan::PushSnapshot(snaps, { { ORDINARY, 1, 1.0f } }, 10);  // read after the insert
	// The activate seen in frame 10: frame 9's read only, 2.
	CHECK(Total(*FrameLoan::BaselineAt(snaps, 10)) == 2);
	// Seen a frame late (frame 11): frame 10's read already had the core gone; the most of the two is 2, not 1.
	CHECK(Total(*FrameLoan::BaselineAt(snaps, 11)) == 2);
	// Two frames late, a third read after the insert: still 2.
	FrameLoan::PushSnapshot(snaps, { { ORDINARY, 1, 1.0f } }, 11);
	CHECK(Total(*FrameLoan::BaselineAt(snaps, 12)) == 2);
	// A second read in one frame replaces the first.
	FrameLoan::PushSnapshot(snaps, { { ORDINARY, 1, 1.0f }, { NO_STEAL, 1, 1.0f } }, 11);
	const auto both = *FrameLoan::BaselineAt(snaps, 12);
	CHECK(Total(both) == 3);  // 2 ordinary (frame 9) and 1 no-steal (frame 11)
	// Too old (no copy near since): none.
	CHECK(!FrameLoan::BaselineAt(snaps, 11 + FrameLoan::SNAPSHOT_MAX_AGE + 1));
	// The rig's case, a frame late: reads 2 then 1, the copy holds 1: 1 moved, 1 given back.
	FrameLoan::CoreSnapshots late{};
	FrameLoan::PushSnapshot(late, { { ORDINARY, 2, 1.0f } }, 20);
	FrameLoan::PushSnapshot(late, { { ORDINARY, 1, 1.0f } }, 21);
	const auto moved = FrameLoan::CoresMoved(*FrameLoan::BaselineAt(late, 22), { { ORDINARY, 1, 1.0f } }, { { ORDINARY, 1, 1.0f } });
	CHECK(Total(moved) == 1);
	CHECK(Total(FrameLoan::CoresToGiveBack(moved, { { ORDINARY, 1, 1.0f } }).give) == 1);
}

TEST("frame loan: a core put in by an earlier press whose activate never reached us still counts: unchanged reads keep the older one")
{
	// The rig's run 3: 2 cores read while walking up (frames 100-150), the game's insert at a first press of E (frame 151)
	// whose activate never came, the same 1 read every frame after, and the activate of the second press 2 s later.
	FrameLoan::CoreSnapshots snaps{};
	for (std::uint64_t f = 100; f <= 150; ++f) {
		FrameLoan::PushSnapshot(snaps, { { ORDINARY, 2, 1.0f } }, f);
	}
	for (std::uint64_t f = 151; f <= 270; ++f) {
		FrameLoan::PushSnapshot(snaps, { { ORDINARY, 1, 1.0f } }, f);
	}
	CHECK(snaps[0].frame == 270);
	CHECK(snaps[1].frame == 150);  // the 2 is kept, as last seen in frame 150
	CHECK(!snaps[2].taken);
	const auto base = FrameLoan::BaselineAt(snaps, 271);
	REQUIRE(base);
	CHECK(Total(*base) == 2);
	const auto moved = FrameLoan::CoresMoved(*base, { { ORDINARY, 1, 1.0f } }, { { ORDINARY, 1, 1.0f } });
	CHECK(Total(moved) == 1);
	CHECK(Total(FrameLoan::CoresToGiveBack(moved, { { ORDINARY, 1, 1.0f } }).give) == 1);
	// The 2 not seen for more than SNAPSHOT_MAX_AGE frames: only the 1 counts.
	CHECK(Total(*FrameLoan::BaselineAt(snaps, 150 + FrameLoan::SNAPSHOT_MAX_AGE + 1)) == 1);
	// The same readings in another order are the same reading.
	CHECK(FrameLoan::SameStacks({ { ORDINARY, 1, 1.0f }, { NO_STEAL, 1, 1.0f } }, { { NO_STEAL, 1, 1.0f }, { ORDINARY, 1, 1.0f } }));
	CHECK(!FrameLoan::SameStacks({ { ORDINARY, 1, 1.0f } }, { { ORDINARY, 1, 0.5f } }));
}

TEST("frame loan: with the baseline from before the activate, the core the game moved goes back, and only as many as the frame holds")
{
	// The rig's case: 2 before (the frame before the activate), 1 left on them, 1 in the copy: 1 moved, 1 back.
	const auto moved = FrameLoan::CoresMoved({ { ORDINARY, 2, 1.0f } }, { { ORDINARY, 1, 1.0f } }, { { ORDINARY, 1, 1.0f } });
	CHECK(Total(moved) == 1);
	// 2 before, none after (one moved, one used or dropped in that frame), 1 in the copy: 1 moved, never 2.
	const auto one = FrameLoan::CoresMoved({ { ORDINARY, 2, 1.0f } }, {}, { { ORDINARY, 1, 1.0f } });
	CHECK(Total(one) == 1);
	CHECK(Total(FrameLoan::CoresToGiveBack(one, { { ORDINARY, 1, 1.0f } }).give) == 1);
}

TEST("frame loan: a core the borrower dropped or sold after they activated the copy was never moved, and none extra comes back")
{
	// They had 1, dropped it (0 after), and the frame holds none: nothing moved.
	CHECK(FrameLoan::CoresMoved({ { ORDINARY, 1, 1.0f } }, {}, {}).empty());
	// They had 2, one moved and one dropped: 2 gone, but the frame holds one: one written down.
	CHECK(Total(FrameLoan::CoresMoved({ { ORDINARY, 2, 1.0f } }, {}, { { ORDINARY, 1, 1.0f } })) == 1);
	// After the entry, whatever they do with the cores on them changes nothing: what is written down is all that comes back,
	// and never more than the frame holds.
	const Cores moved{ { ORDINARY, 1, 1.0f } };
	CHECK(Total(FrameLoan::CoresToGiveBack(moved, { { ORDINARY, 1, 1.0f } }).give) == 1);
	CHECK(Total(FrameLoan::CoresToGiveBack(moved, { { ORDINARY, 5, 1.0f } }).give) == 1);
}

TEST("frame loan: a core the activate moved and used up in the copy is not made again")
{
	const Cores moved{ { ORDINARY, 1, 1.0f } };
	// Gone from the frame: nothing comes back, it is told as missing.
	const auto gone = FrameLoan::CoresToGiveBack(moved, {});
	CHECK(gone.give.empty());
	CHECK(gone.missing == 1);
	// Used down in the frame (its charge changed): the one of its base that is there goes back, as it is.
	const auto worn = FrameLoan::CoresToGiveBack(moved, { { ORDINARY, 1, 0.25f } });
	REQUIRE(worn.give.size() == 1);
	CHECK(worn.give[0].charge == 0.25f);
	CHECK(worn.missing == 0);
	// Never a core of another base for it.
	const auto other = FrameLoan::CoresToGiveBack(moved, { { NO_STEAL, 1, 1.0f } });
	CHECK(other.give.empty());
	CHECK(other.missing == 1);
}

TEST("frame loan: a core with no charge noted is a full one, and matches one at 1.0")
{
	using FrameLoan::SameCharge;
	CHECK(SameCharge(-1.0f, 1.0f));
	CHECK(SameCharge(1.0f, -1.0f));
	CHECK(SameCharge(-1.0f, -1.0f));
	CHECK(!SameCharge(-1.0f, 0.5f));
	CHECK(!SameCharge(0.5f, 0.75f));
	CHECK(SameCharge(0.5f, 0.5004f));
	// A core written down with no charge is found, and given back, as the full one it is.
	const auto moved = FrameLoan::CoresMoved({ { ORDINARY, 1, -1.0f } }, {}, { { ORDINARY, 1, 1.0f } });
	REQUIRE(moved.size() == 1);
	CHECK(Total(FrameLoan::CoresToGiveBack(moved, { { ORDINARY, 1, 1.0f } }).give) == 1);
}

TEST("frame loan: a core is the borrower's own only as a fusion core and with no name, and a stack is found by that")
{
	using FrameLoan::IsOwnCore;
	using FrameLoan::IsStackOf;
	using Type = GearClass::FormType;
	CHECK(IsOwnCore(Type::kAmmo, true, false));   // AmmoFusionCore, AmmoFusionCoreNoSteal: the battery keyword, unnamed
	CHECK(!IsOwnCore(Type::kAmmo, true, true));   // the owner's lent core is named
	CHECK(!IsOwnCore(Type::kAmmo, false, false));  // other ammunition (10mm rounds, AmmoFusionCoreMeltdown)
	const CoreStack want{ ORDINARY, 1, 0.5f };
	CHECK(IsStackOf(want, ORDINARY, false, 0.5f));
	CHECK(!IsStackOf(want, ORDINARY, true, 0.5f));  // named: the owner's
	CHECK(!IsStackOf(want, ORDINARY, false, 1.0f));  // another charge
	CHECK(!IsStackOf(want, NO_STEAL, false, 0.5f));  // the other base
	CHECK(IsStackOf({ ORDINARY, 1, -1.0f }, ORDINARY, false, 1.0f));  // a full core, with or without a charge noted
}

namespace
{
	// One activate of a friend's frame copy that holds no core, as the game plays it: it moves our player's first core (a
	// full one before a used one) into the copy; then our rule runs (the cores read before it, what is gone and stands in the
	// copy, given back); then the lend empties the copy of whatever unnamed cores it holds.
	Cores Activate(Cores a_player, bool a_ruleRuns, std::int32_t& a_lost)
	{
		const Cores before = a_player;
		Cores       copy;
		if (!a_player.empty()) {
			auto first = std::ranges::max_element(a_player, {}, [](const CoreStack& a_stack) { return a_stack.charge < 0.0f ? 1.0f : a_stack.charge; });
			copy.push_back({ first->base, 1, first->charge });
			if (--first->count == 0) {
				a_player.erase(first);
			}
		}
		if (a_ruleRuns) {
			const auto moved = FrameLoan::CoresMoved(before, a_player, copy);
			for (const auto& stack : FrameLoan::CoresToGiveBack(moved, copy).give) {
				a_player.push_back(stack);
				for (auto& there : copy) {
					if (there.base == stack.base && FrameLoan::SameCharge(there.charge, stack.charge)) {
						there.count -= stack.count;
					}
				}
			}
		}
		a_lost = 0;  // what the lend's emptying then destroys
		for (const auto& there : copy) {
			a_lost += there.count;
		}
		return a_player;
	}

	bool Same(const Cores& a_a, const Cores& a_b)
	{
		for (const auto& stack : a_a) {
			if (FrameLoan::CoresOf(a_a, stack.base, stack.charge) != FrameLoan::CoresOf(a_b, stack.base, stack.charge)) {
				return false;
			}
		}
		for (const auto& stack : a_b) {
			if (FrameLoan::CoresOf(a_a, stack.base, stack.charge) != FrameLoan::CoresOf(a_b, stack.base, stack.charge)) {
				return false;
			}
		}
		return true;
	}
}

TEST("frame loan: an activate of a coreless friend's frame never costs our player a core, asked twice, for every kind of borrower")
{
	const std::vector<Cores> borrowers{
		{},                                                       // none
		{ { ORDINARY, 1, 1.0f } },                                // one ordinary
		{ { ORDINARY, 1, 1.0f }, { ORDINARY, 1, 0.5f } },         // two, one half used
		{ { ORDINARY, 1, -1.0f }, { ORDINARY, 1, 0.5f } },        // the same, the full one with no charge noted
		{ { NO_STEAL, 2, 1.0f } },                                // two no-steal
		{ { ORDINARY, 1, 1.0f }, { NO_STEAL, 1, 0.25f } },        // both kinds
	};
	for (const auto& borrower : borrowers) {
		auto         player = borrower;
		std::int32_t lost = 0;
		for (int ask = 0; ask < 2; ++ask) {  // asked twice, counts unchanged at every stage
			player = Activate(player, true, lost);
			CHECK(lost == 0);  // nothing left in the copy for the lend to destroy
			CHECK(Same(player, borrower));
		}
	}
	// Without the rule the lend destroyed it: one every ask, as the rig saw (2 -> 1 -> 0).
	auto         player = borrowers[2];
	std::int32_t lost = 0;
	player = Activate(player, false, lost);
	CHECK(lost == 1);
	CHECK(Total(player) == 1);
	player = Activate(player, false, lost);
	CHECK(Total(player) == 0);
}

TEST("frame loan: a core in the copy that no activate put there is never given to our player")
{
	// They activated with one core and it stayed on them: the copy's own core (never theirs) is not given back.
	const Cores before{ { ORDINARY, 1, 1.0f } };
	CHECK(FrameLoan::CoresMoved(before, before, { { ORDINARY, 1, 1.0f } }).empty());
	// They had none: a core in the copy is nobody's but the copy's.
	CHECK(FrameLoan::CoresMoved({}, {}, { { NO_STEAL, 1, 1.0f } }).empty());
	// One went from them and a core of another base stands in the copy: none given back for it.
	CHECK(FrameLoan::CoresMoved({ { ORDINARY, 1, 1.0f } }, {}, { { NO_STEAL, 1, 1.0f } }).empty());
	// The owner's lent core is named, so it is never read as theirs, and the stack match refuses it.
	CHECK(!FrameLoan::IsOwnCore(GearClass::FormType::kAmmo, true, true));
	CHECK(!FrameLoan::IsStackOf({ NO_STEAL, 1, 1.0f }, NO_STEAL, true, 1.0f));
}

namespace
{
	// One stack of an inventory, as CoreStacksOf reads it: its base's type, whether the engine's battery test says core
	// (+987DF0), whether it is named, and how many.
	struct HeldStack
	{
		GearClass::FormType type;
		std::uint32_t       base;
		bool                battery;
		bool                named;
		std::int32_t        count;
	};

	// What CoreStacksOf keeps of an inventory: the stacks FrameLoan::IsOwnCore takes.
	Cores OwnCores(const std::vector<HeldStack>& a_held)
	{
		Cores out;
		for (const auto& stack : a_held) {
			if (FrameLoan::IsOwnCore(stack.type, stack.battery, stack.named) && stack.count > 0) {
				out.push_back({ stack.base, stack.count, 1.0f });
			}
		}
		return out;
	}
}

TEST("frame loan: a borrower's own cores are every unnamed AMMO, MISC or ALCH the engine counts as a battery, a mod's too, and nothing else")
{
	using Type = GearClass::FormType;
	constexpr std::uint32_t MOD_MISC_CORE = 0x0A000801;
	constexpr std::uint32_t MOD_ALCH_CORE = 0x0A000802;
	constexpr std::uint32_t MELTDOWN = 0x00178D66;  // AmmoFusionCoreMeltdown: ammunition with no battery keyword
	const std::vector<HeldStack> held{
		{ Type::kAmmo, ORDINARY, true, false, 2 },          // the game's core
		{ Type::kMisc, MOD_MISC_CORE, true, false, 1 },     // a mod's core, a MISC: the id test never saw it
		{ Type::kAid, MOD_ALCH_CORE, true, false, 3 },      // a mod's core, an ALCH
		{ Type::kAmmo, MELTDOWN, false, false, 5 },         // AMMO without the keyword
		{ Type::kAmmo, 0x0001F66B, false, false, 50 },      // 10mm rounds
		{ Type::kAmmo, NO_STEAL, true, true, 1 },           // a named core: the owner's, lent
		{ Type::kMisc, MOD_MISC_CORE, true, true, 1 },      // a mod's core, named: the owner's too
		{ Type::kArmor, 0x0A000803, true, false, 1 },       // the keyword on armor means nothing to the engine
		{ Type::kWeapon, 0x0A000804, true, false, 1 },      // nor on a weapon
	};
	const auto own = OwnCores(held);
	CHECK(own.size() == 3);
	CHECK(FrameLoan::CoresOf(own, ORDINARY, 1.0f) == 2);
	CHECK(FrameLoan::CoresOf(own, MOD_MISC_CORE, 1.0f) == 1);
	CHECK(FrameLoan::CoresOf(own, MOD_ALCH_CORE, 1.0f) == 3);
	CHECK(FrameLoan::CoresOf(own, MELTDOWN, 1.0f) == 0);
	CHECK(FrameLoan::CoresOf(own, NO_STEAL, 1.0f) == 0);
	// So the game's insert moving the mod's MISC core into the copy is read, and it goes back: the core the lend would
	// otherwise destroy.
	auto after = held;
	after[1].count = 0;
	const auto moved = FrameLoan::CoresMoved(own, OwnCores(after), { { MOD_MISC_CORE, 1, 1.0f } });
	REQUIRE(moved.size() == 1);
	CHECK(moved[0].base == MOD_MISC_CORE);
	CHECK(Total(FrameLoan::CoresToGiveBack(moved, { { MOD_MISC_CORE, 1, 1.0f } }).give) == 1);
}

TEST("frame loan: the borrower makes the kit's tagged core only if its own game counts it as one, and pieces only untagged")
{
	using FrameLoan::TakesKitItem;
	// (tagged core, a core here, a piece here, a core made already)
	CHECK(TakesKitItem(true, true, false, false));    // the core, a core here too: made
	CHECK(!TakesKitItem(true, false, false, false));  // tagged, but no core here (another version of the mod): lent with no core
	CHECK(!TakesKitItem(true, true, false, true));    // a second core: never
	CHECK(!TakesKitItem(true, false, true, false));   // a piece tagged as the core: no
	CHECK(TakesKitItem(false, false, true, false));   // a piece
	CHECK(TakesKitItem(false, false, true, true));    // a piece after the core
	CHECK(!TakesKitItem(false, true, false, false));  // a core not tagged as one: not made as a piece
	CHECK(!TakesKitItem(false, false, false, false));  // neither: anything else a kit names
}

TEST("frame loan: a frame holding the no-steal core is lent with it, one core, the first")
{
	using FrameLoan::KitStack;
	// Five pieces and the no-steal core: all six go (the report was 5 pieces and the core lent as "5 items").
	std::vector<KitStack> stacks;
	for (int i = 0; i < 5; ++i) {
		stacks.push_back({ .piece = true, .fits = true });
	}
	stacks.push_back({ .core = FrameLoan::IsCoreId(0x001BBFCA), .fits = true });
	CHECK(FrameLoan::PickKit(stacks).size() == 6);
	// Ammunition that is no core stays in the frame; of two cores only the first goes.
	stacks.push_back({ .core = FrameLoan::IsCoreId(0x0001F66B), .fits = true });
	stacks.push_back({ .core = FrameLoan::IsCoreId(0x00075FE4), .fits = true });
	CHECK(FrameLoan::PickKit(stacks).size() == 6);
}
