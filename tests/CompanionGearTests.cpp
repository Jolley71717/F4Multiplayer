// A friend's companion, as our copy of it is dressed: lent what the friend handed it, its own put away, and all of it given
// back before a save, a load, the session's end or any other stop of mirroring it (CompanionGear.h).

#include "Test.h"
#include "game/CompanionGear.h"
#include "game/GearPlan.h"

#include <algorithm>
#include <cstdint>
#include <set>
#include <vector>

namespace
{
	using CompanionGear::Loan;
	using GearPlan::Slots;
	using List = std::vector<std::uint32_t>;

	constexpr std::uint32_t PIPER = 0x00002F1E;

	constexpr std::uint32_t RED_COAT = 0x00011001;      // body: her own
	constexpr std::uint32_t NEWSBOY_CAP = 0x00011002;   // head: her own
	constexpr std::uint32_t PIPE_PISTOL = 0x00011003;   // hands: her own
	constexpr std::uint32_t COMBAT_SUIT = 0x00011004;   // body: what the friend handed her
	constexpr std::uint32_t COMBAT_RIFLE = 0x00011005;  // hands: what the friend handed her
	constexpr std::uint32_t SUNGLASSES = 0x00011006;    // eyes: the friend's, which she carries here too
	constexpr std::uint32_t MOD_HELMET = 0x00011007;    // head: from a plugin our game lacks
	constexpr std::uint32_t FRAG_GRENADE = 0x00011008;  // the grenade slot
	constexpr std::uint32_t T45_TORSO = 0x00011009;     // a power armor piece
	constexpr std::uint32_t T45_HELMET = 0x0001100A;    // head: a power armor piece

	Slots SlotsOf(std::uint32_t a_item)
	{
		switch (a_item) {
		case RED_COAT:
		case COMBAT_SUIT:
			return Slots{ 1 } << 3;
		case NEWSBOY_CAP:
		case MOD_HELMET:
		case T45_HELMET:
			return Slots{ 1 } << 0;
		case SUNGLASSES:
			return Slots{ 1 } << 17;
		case T45_TORSO:
			return Slots{ 1 } << 11;
		case PIPE_PISTOL:
		case COMBAT_RIFLE:
			return GearPlan::WEAPON_SLOT;
		case FRAG_GRENADE:
			return GearPlan::THROWABLE_SLOT;
		default:
			return 0;
		}
	}

	bool Known(std::uint32_t a_item) { return a_item != MOD_HELMET; }
	bool Lendable(std::uint32_t a_item) { return Known(a_item) && a_item != T45_TORSO && a_item != T45_HELMET && a_item != FRAG_GRENADE; }

	// Our game's copy of the companion, as the engine treats it: equipping takes off what fills the same slots, an item it
	// doesn't carry can't go on, and a take unequips.
	struct Copy
	{
		std::multiset<std::uint32_t> carried;
		List                         worn;
		bool                         inFrame = false;
		Loan                         loan{ .copy = PIPER };

		bool Has(std::uint32_t a_item) const { return carried.contains(a_item); }
		bool Wears(std::uint32_t a_item) const { return std::ranges::contains(worn, a_item); }

		void Equip(std::uint32_t a_item)
		{
			REQUIRE(Has(a_item));
			std::erase_if(worn, [&](std::uint32_t a_worn) { return (SlotsOf(a_worn) & SlotsOf(a_item)) != 0; });
			worn.push_back(a_item);
		}

		void Take(std::uint32_t a_item)
		{
			if (const auto it = carried.find(a_item); it != carried.end()) {
				carried.erase(it);
			}
			if (!Has(a_item)) {
				std::erase(worn, a_item);
			}
		}

		int                     told = 0;  // the passes the log would say
		std::set<std::uint32_t> refused;  // gives that fail here (AddInventoryItem took none)

		// Equipment::LendCompanionGear's one item work: give back, lend, take off what is in the way and can be replaced, then
		// put the owner's items on (GearPlan).
		CompanionGear::Plan Dress(const List& a_wanted, bool a_whole = true)
		{
			const auto has = [&](std::uint32_t a_item) { return Has(a_item); };
			const auto plan = CompanionGear::Make(loan, worn, a_wanted, a_whole, inFrame, has, Lendable, Known, SlotsOf);
			for (const auto item : plan.giveBack) {
				Take(item);
			}
			List lent;
			for (const auto item : plan.lend) {
				if (!refused.contains(item)) {
					carried.insert(item);
					lent.push_back(item);
				}
			}
			const auto before = loan.putAway.size();
			CompanionGear::Record(loan, plan, lent);
			told += CompanionGear::Tells(plan, before, loan.putAway.size()) ? 1 : 0;
			for (const auto item : CompanionGear::ToTakeOff(plan, a_wanted, inFrame, has, SlotsOf)) {
				std::erase(worn, item);
			}
			const auto piece = [](std::uint32_t a_item) { return a_item == T45_TORSO || a_item == T45_HELMET; };
			const auto equip = GearPlan::Equip(worn, a_wanted, inFrame, has, piece, SlotsOf);
			for (const auto item : equip) {
				Equip(item);
			}
			CompanionGear::RecordPutOn(loan, equip);
			return plan;
		}


		// StopMirroring's give-back: Equipment::GiveBackCompanionGear, then NpcSync's KeepTakenOnly.
		void GiveBack()
		{
			if (!loan.Empty()) {
				TakeBack();
			}
			if (!CompanionGear::KeepsTaken(loan)) {
				loan = { .copy = PIPER };
			}
		}

		void TakeBack()
		{
			const auto back = CompanionGear::GiveBack(loan, worn, [&](std::uint32_t a_item) { return Has(a_item); });
			for (const auto item : back.takeOut) {
				Take(item);
			}
			for (const auto item : back.putOn) {
				Equip(item);
			}
			CompanionGear::Returned(loan, back);
		}
	};

	Copy OurPiper()
	{
		return { .carried = { RED_COAT, NEWSBOY_CAP, PIPE_PISTOL, SUNGLASSES }, .worn = { RED_COAT, NEWSBOY_CAP, PIPE_PISTOL } };
	}
}

TEST("companion gear: a friend's companion wears the armor and gun they handed her, lent to our copy, her own coat and cap put away")
{
	auto piper = OurPiper();
	const auto plan = piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE, SUNGLASSES });
	REQUIRE((plan.lend == List{ COMBAT_SUIT, COMBAT_RIFLE }));  // the sunglasses she carries here too: not lent
	REQUIRE((plan.putAway == List{ RED_COAT, NEWSBOY_CAP, PIPE_PISTOL }));
	REQUIRE(piper.Wears(COMBAT_SUIT));
	REQUIRE(piper.Wears(COMBAT_RIFLE));
	REQUIRE(piper.Wears(SUNGLASSES));
	REQUIRE(!piper.Wears(NEWSBOY_CAP));  // the friend's Piper wears no cap
	REQUIRE(piper.Has(RED_COAT));        // put away, never taken
	REQUIRE(piper.Has(NEWSBOY_CAP));
}

TEST("companion gear: the next report changes nothing more, and the same gear is never lent twice")
{
	auto piper = OurPiper();
	piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	const auto again = piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	REQUIRE(!again.Changes());
	REQUIRE(piper.carried.count(COMBAT_SUIT) == 1);
}

TEST("companion gear: a lent gun the friend's companion stops holding goes back at once, and her own pistol stays put away till the loan ends")
{
	auto piper = OurPiper();
	piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	const auto plan = piper.Dress({ COMBAT_SUIT });
	REQUIRE((plan.giveBack == List{ COMBAT_RIFLE }));
	REQUIRE(!piper.Has(COMBAT_RIFLE));
	REQUIRE(!piper.Wears(PIPE_PISTOL));
	REQUIRE((piper.loan.lent == List{ COMBAT_SUIT }));
}

TEST("companion gear: giving back takes out every lent item and puts her own back on, so no save holds the friend's gear")
{
	auto piper = OurPiper();
	piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE, SUNGLASSES });
	piper.GiveBack();
	REQUIRE(!piper.Has(COMBAT_SUIT));
	REQUIRE(!piper.Has(COMBAT_RIFLE));
	REQUIRE(piper.Wears(RED_COAT));
	REQUIRE(piper.Wears(NEWSBOY_CAP));
	REQUIRE(piper.Wears(PIPE_PISTOL));
	REQUIRE(piper.Has(SUNGLASSES));  // her own, never lent: it stays
	REQUIRE(piper.carried.size() == 4);
}

TEST("companion gear: mirrored again after a save, she is lent the friend's gear afresh")
{
	auto piper = OurPiper();
	piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	piper.GiveBack();
	const auto plan = piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	REQUIRE((plan.lend == List{ COMBAT_SUIT, COMBAT_RIFLE }));
	REQUIRE(piper.Wears(COMBAT_SUIT));
}

TEST("companion gear: a lent item gone from our copy (a pickpocket's take) is not lent again while the loan lasts")
{
	auto piper = OurPiper();
	piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	piper.Take(COMBAT_RIFLE);
	const auto plan = piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	REQUIRE(plan.lend.empty());
	piper.GiveBack();
	REQUIRE(!piper.Has(COMBAT_RIFLE));
	REQUIRE(!piper.Has(COMBAT_SUIT));
}

TEST("companion gear: a helmet from a plugin our game lacks: her cap stays on, only what is in the way of the friend's other gear is put away")
{
	auto piper = OurPiper();
	const auto plan = piper.Dress({ COMBAT_SUIT, MOD_HELMET });
	REQUIRE((plan.lend == List{ COMBAT_SUIT }));
	REQUIRE((plan.putAway == List{ RED_COAT }));
	REQUIRE(piper.Wears(NEWSBOY_CAP));
	REQUIRE(piper.Wears(PIPE_PISTOL));
	REQUIRE(piper.Wears(COMBAT_SUIT));
}

TEST("companion gear: no grenade, mine or power armor piece is ever lent, and in a frame only what goes in the hands is")
{
	auto piper = OurPiper();
	auto plan = piper.Dress({ COMBAT_SUIT, FRAG_GRENADE, T45_TORSO });
	REQUIRE((plan.lend == List{ COMBAT_SUIT }));

	auto framed = OurPiper();
	framed.inFrame = true;
	plan = framed.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	REQUIRE((plan.lend == List{ COMBAT_RIFLE }));
	REQUIRE((plan.putAway == List{ PIPE_PISTOL }));  // the frame's body is MirrorFrames'
	REQUIRE(framed.Wears(RED_COAT));
}

TEST("companion gear: a power armor piece the friend's wears outside a frame leaves her own in its slot on, and the next look matches")
{
	auto piper = OurPiper();
	auto plan = piper.Dress({ COMBAT_SUIT, T45_HELMET });
	REQUIRE((plan.lend == List{ COMBAT_SUIT }));
	REQUIRE((plan.putAway == List{ RED_COAT }));  // never her cap, under a helmet that is never lent here
	REQUIRE(piper.Wears(NEWSBOY_CAP));
	REQUIRE(piper.Wears(COMBAT_SUIT));
	REQUIRE(!piper.Dress({ COMBAT_SUIT, T45_HELMET }).Changes());  // nothing planned that never happens, so no re-dress
}

TEST("companion gear: what was taken from her is never lent again in the session, through a save and a take again")
{
	auto piper = OurPiper();
	piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	piper.Take(COMBAT_RIFLE);  // a pickpocket's take
	piper.GiveBack();          // the save
	REQUIRE((piper.loan.taken == List{ COMBAT_RIFLE }));
	REQUIRE(piper.loan.Empty());
	const auto plan = piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });  // mirrored again after it
	REQUIRE((plan.lend == List{ COMBAT_SUIT }));
	REQUIRE(!piper.Has(COMBAT_RIFLE));
	REQUIRE(piper.Wears(PIPE_PISTOL));  // her own gun, since the friend's was taken from her here
}

TEST("companion gear: a take between reports is written off at the next pass, not only at a give-back")
{
	auto piper = OurPiper();
	piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	piper.Take(COMBAT_RIFLE);
	const auto plan = piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	REQUIRE((plan.lost == List{ COMBAT_RIFLE }));
	REQUIRE((piper.loan.lent == List{ COMBAT_SUIT }));
	REQUIRE((piper.loan.taken == List{ COMBAT_RIFLE }));
}

TEST("companion gear: a report that is not whole never strips her or gives back, it only lends what it names")
{
	auto piper = OurPiper();
	auto plan = piper.Dress({}, false);  // an inventory its game hasn't filled yet
	REQUIRE(!plan.Changes());
	REQUIRE(piper.Wears(RED_COAT));
	REQUIRE(piper.Wears(NEWSBOY_CAP));
	REQUIRE(piper.Wears(PIPE_PISTOL));

	piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	plan = piper.Dress({ COMBAT_SUIT }, false);  // the rifle not said this time
	REQUIRE(plan.giveBack.empty());
	REQUIRE(piper.Has(COMBAT_RIFLE));

	auto other = OurPiper();
	plan = other.Dress({ COMBAT_SUIT }, false);
	REQUIRE((plan.lend == List{ COMBAT_SUIT }));
	REQUIRE((plan.putAway == List{ RED_COAT }));  // in the suit's way, so put away
	REQUIRE(other.Wears(NEWSBOY_CAP));             // not in its way, so kept on
}

TEST("companion gear: her own coat stays on when the suit that goes in its place could not be lent, and her cap still comes off")
{
	auto piper = OurPiper();
	piper.refused.insert(COMBAT_SUIT);
	piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE });
	REQUIRE(piper.Wears(RED_COAT));      // never bare
	REQUIRE(!piper.Wears(NEWSBOY_CAP));  // nothing of theirs goes on her head
	REQUIRE(piper.Wears(COMBAT_RIFLE));  // put on in the same pass as the lend
	REQUIRE(!piper.Wears(PIPE_PISTOL));
	REQUIRE((piper.loan.lent == List{ COMBAT_RIFLE }));
}

TEST("companion gear: the friend's items go on in the same pass that lends them, so she is never left bare")
{
	auto piper = OurPiper();
	piper.Dress({ COMBAT_SUIT, COMBAT_RIFLE, SUNGLASSES });
	REQUIRE((std::ranges::is_permutation(piper.worn, List{ COMBAT_SUIT, COMBAT_RIFLE, SUNGLASSES })));
}

TEST("companion gear: a friend's companion and our copy of the host's settler are lent what their owner's wears; nobody else is")
{
	using CompanionGear::Lends;
	static_assert(Lends({ .friendsCompanion = true }));
	static_assert(Lends({ .hostsSettler = true }));
	static_assert(!Lends({}));  // a raider, a settler of the game's own data, and every settler in the host's own game
	static_assert(!Lends({ .friendsCompanion = true, .ourCompanion = true }));
	static_assert(!Lends({ .hostsSettler = true, .ourCompanion = true }));
	static_assert(!Lends({ .hostsSettler = true, .dead = true }));
}

TEST("companion gear: a settler's copy keeps its loan as our game takes over running it, and gives it back at any other stop")
{
	using CompanionGear::GivesBackAtStop;
	static_assert(!GivesBackAtStop(true, true));
	static_assert(GivesBackAtStop(true, false));   // a save, a load, its cell gone, the session's end
	static_assert(GivesBackAtStop(false, true));   // a companion: always
	static_assert(GivesBackAtStop(false, false));
}

TEST("companion gear: a suit the host puts on and takes off again goes on and off the copy, and the copy does not keep it")
{
	auto piper = OurPiper();
	piper.Dress({ COMBAT_SUIT });
	REQUIRE(piper.Wears(COMBAT_SUIT));
	REQUIRE(!piper.Wears(RED_COAT));
	piper.Dress({ RED_COAT });  // the host took the suit off again
	REQUIRE(!piper.Has(COMBAT_SUIT));
	REQUIRE(piper.Wears(RED_COAT));
}

TEST("companion gear: a companion that changes between two weapons of its own gets back the one it had, and is said once")
{
	// A player's log: Codsworth, a friend's, changed his weapon every 2 s of a fight, both his own here too. Every change was said as a
	// loan, and a give-back put the other of the two on, whichever he had.
	constexpr std::uint32_t OWN_RIFLE = COMBAT_RIFLE;  // carried here too, so never lent
	auto                    piper = OurPiper();        // she has the pistol in hand
	piper.carried.insert(OWN_RIFLE);
	const List armor{ RED_COAT, NEWSBOY_CAP };
	const auto with = [&](std::uint32_t a_weapon) { auto out = armor; out.push_back(a_weapon); return out; };
	for (int i = 0; i < 4; ++i) {
		piper.Dress(with(OWN_RIFLE));
		REQUIRE(piper.Wears(OWN_RIFLE));
		REQUIRE(!piper.Wears(PIPE_PISTOL));
		piper.Dress(with(PIPE_PISTOL));
		REQUIRE(piper.Wears(PIPE_PISTOL));
	}
	REQUIRE(piper.told == 1);
	piper.GiveBack();  // while she has her own on: nothing to do
	REQUIRE(piper.Wears(PIPE_PISTOL));
	REQUIRE(!piper.Wears(OWN_RIFLE));
	piper.Dress(with(OWN_RIFLE));
	piper.GiveBack();  // and while the other is on: hers goes back on
	REQUIRE(piper.Wears(PIPE_PISTOL));
	REQUIRE(!piper.Wears(OWN_RIFLE));
	REQUIRE(piper.Has(OWN_RIFLE));
}

TEST("companion gear: what was put on in a loan that ended with nothing to give back is her own in the next one")
{
	auto       piper = OurPiper();
	const List own{ RED_COAT, NEWSBOY_CAP, PIPE_PISTOL };
	piper.Dress({ RED_COAT, NEWSBOY_CAP, COMBAT_RIFLE });
	piper.Take(COMBAT_RIFLE);  // a pickpocket's, so the loan is kept to remember it
	piper.GiveBack();
	REQUIRE((piper.loan.taken == List{ COMBAT_RIFLE }));

	auto with = own;
	with.push_back(SUNGLASSES);
	piper.Dress(with);  // her own sunglasses go on: nothing lent, nothing put away
	REQUIRE(piper.loan.Empty());
	piper.GiveBack();
	REQUIRE(piper.loan.putOn.empty());
	REQUIRE((piper.loan.taken == List{ COMBAT_RIFLE }));  // still never lent again
	REQUIRE(piper.Wears(SUNGLASSES));                     // she has them on by herself from here

	piper.Dress(own);
	REQUIRE(!piper.Wears(SUNGLASSES));
	piper.GiveBack();
	REQUIRE(piper.Wears(SUNGLASSES));
}
