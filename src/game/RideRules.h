#pragma once

#include "FormIds.h"
#include "Protocol.h"
#include "game/QuestActors.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>

// A friend riding a vertibird, shown the way the game itself seats a passenger. The engine's facts these rules rest on
// (1.11.240; docs/DESIGN.md "Riding a vertibird" has the whole of it):
// - a vertibird is an actor whose base carries hasPassengerMounts. Its seats are connect points of its model named as
//   a keyword is (p-AttachPassenger, ...), and a rider sits at the one whose keyword it carries (+984630, ID 2219354; +985610, ID
//   2219367). They are no furniture markers.
// - a seated rider is carried by a controller on its own 3D (TESObjectREFRSync::REFRSyncController, +569050, ID 2202735)
//   that puts the 3D and the reference on the seat's node as the scene graph updates. No AI is in it, so a body whose AI
//   is off is carried too, as long as nobody else places it.
// - the animated way in is stepped by the AI's update (+CEF0B0, ID 2231533), the instant one (+CDC660, ID 2231229) is not.
// Kept free of the game so it can be tested. Rides.cpp reads the facts and calls the engine.
namespace RideRules
{
	using Seat = Protocol::RideSeat;

	struct SeatInfo
	{
		Seat             seat;
		std::uint32_t    keyword;  // Fallout4.esm
		std::string_view node;     // the seat's node, named as its keyword's editor ID
	};

	inline constexpr std::array SEATS{
		SeatInfo{ Seat::kGunner, 0x000EECC4, "p-AttachGunner" },
		SeatInfo{ Seat::kPilot, 0x000F9B0C, "p-AttachPilot" },
		SeatInfo{ Seat::kCopilot, 0x00159C68, "p-AttachCopilot" },
		SeatInfo{ Seat::kPassenger, 0x001F9859, "p-AttachPassenger" },
		SeatInfo{ Seat::kSlot1, 0x000FF18C, "p-AttachSlot1" },
		SeatInfo{ Seat::kSlot2, 0x000FF18D, "p-AttachSlot2" },
	};

	constexpr const SeatInfo* InfoOf(Seat a_seat)
	{
		for (const auto& info : SEATS) {
			if (info.seat == a_seat) {
				return &info;
			}
		}
		return nullptr;
	}

	constexpr const SeatInfo* InfoOfKeyword(std::uint32_t a_keyword)
	{
		for (const auto& info : SEATS) {
			if (info.keyword == a_keyword) {
				return &info;
			}
		}
		return nullptr;
	}

	constexpr std::uint32_t Bit(Seat a_seat) { return 1u << static_cast<std::uint32_t>(a_seat); }

	// Whether a body has a pose in that seat.
	constexpr bool Posed(Seat a_seat, bool a_armor)
	{
		return a_armor ? a_seat == Seat::kSlot1 || a_seat == Seat::kSlot2 : a_seat == Seat::kPassenger || a_seat == Seat::kCopilot;
	}

	// Whether the engine is asked to seat it there. Not in a seat taken for want of one with a pose: the engine would count it
	// among the bird's riders, and a passenger the quest puts there later would find the seat taken. The controller alone does not
	// (+984710 goes by the interactions in the bird's extra data).
	constexpr bool AskEngine(Seat a_seat, Seat a_theirs, bool a_armor) { return a_seat == a_theirs || Posed(a_seat, a_armor); }

	// The seat a friend's stand-in takes in our bird: theirs when it is free, else the first free one with a pose for its
	// body, else any other but the gunner's and the pilot's, where it stands on the node. The passenger's and the slots' nodes
	// are all on the cabin's floor. The copilot's is in the cockpit, too low for power armor to stand in, so it comes last. The race's furniture animations name the seats that have one (Fallout4.esm, HumanRace's and
	// PowerArmorRace's subgraphs): a person has the passenger's and the copilot's, power armor slots 1 and 2. Every player
	// is a gunner in their own game, so in the bird our own player rides, a friend is a passenger. a_free holds a Bit for each
	// seat offered (Offered) that the engine says is free and none of our stand-ins has. kNone: every one is somebody's.
	constexpr Seat PickSeat(Seat a_theirs, std::uint32_t a_free, bool a_armor)
	{
		const auto free = [&](Seat a_seat) { return a_seat != Seat::kNone && (a_free & Bit(a_seat)) != 0; };
		if (free(a_theirs)) {
			return a_theirs;
		}
		for (const auto seat : a_armor ? std::array{ Seat::kSlot1, Seat::kSlot2, Seat::kPassenger, Seat::kCopilot } : std::array{ Seat::kPassenger, Seat::kCopilot, Seat::kSlot1, Seat::kSlot2 }) {
			if (free(seat)) {
				return seat;
			}
		}
		return Seat::kNone;
	}

	// ---- which bird of ours is theirs ------------------------------------------------------------------------------

	// One quest alias that holds the bird our player rides.
	struct AliasHold
	{
		std::uint32_t quest = 0;
		std::uint32_t alias = 0;
		std::uint16_t fill = 0;         // its fill type (QuestActors::FILL_CREATED, FILL_EXTERNAL)
		bool          running = false;  // the quest runs
		bool          shared = false;   // the session shares the quest's stages (QuestSync::SharesHere)
		bool          ride = false;     // a ride OwnAction knows
	};

	// The alias that names the bird to friends, whose own run of the quest holds their bird in the same one. Ranked, never the
	// first the engine lists: other quests take the bird into aliases of theirs in flight (Automatron's LastPlayerVertibird,
	// an external alias), and the name must not change with that (the rig, 2026-11-29).
	constexpr int RankOf(const AliasHold& a_hold)
	{
		if (!Protocol::IsShareableRef(a_hold.quest) || a_hold.alias > 0xFFFF || !a_hold.running || a_hold.fill == QuestActors::FILL_EXTERNAL) {
			return 0;
		}
		return a_hold.ride ? 3 : a_hold.fill == QuestActors::FILL_CREATED ? 2 : a_hold.shared ? 1 : 0;
	}

	template <class Range>
	std::optional<AliasHold> PickAlias(const Range& a_holds)
	{
		std::optional<AliasHold> best;
		int                      bestRank = 0;
		for (const AliasHold& hold : a_holds) {
			const int rank = RankOf(hold);
			if (rank != 0 && (!best || rank > bestRank || (rank == bestRank && (hold.quest < best->quest || (hold.quest == best->quest && hold.alias < best->alias))))) {
				best = hold;
				bestRank = rank;
			}
		}
		return best;
	}

	// What our own player rides, as a mission's move looks at it.
	struct Flight
	{
		bool         aboard = false;  // in a seat of a vertibird
		bool         gone = false;    // ... that is dead, disabled or deleted
		std::uint8_t fly = 0;         // its ActorState::flyState
	};

	// In the air, as the engine's own "on a flying mount" has it (+CA2CB0, ID 2230349): any fly state but none and perched.
	constexpr bool InTheAir(const Flight& a_flight)
	{
		constexpr std::uint8_t NONE = 0, PERCHED = 5;
		return a_flight.aboard && !a_flight.gone && a_flight.fly != NONE && a_flight.fly != PERCHED;
	}

	// Whether our player keeps the seat through the engine's kill of them (+CA00C0, ID 2230339). It takes a rider off the mount before it
	// asks whether they may die at all, so one who only goes down hung in the air where they were hit. Off a dead bird, and by a kill
	// that is one, they come off as ever.
	constexpr bool KeepsSeat(const Flight& a_ours, bool a_dies) { return a_ours.aboard && !a_ours.gone && !a_dies; }

	// Our player's E on a friend's stand-in, which hides the bird from the crosshair. It is for the bird while our player rides (to get
	// off) and when that friend sits in one (to get in beside them), and never for a trade then. The engine's own activation of a mount
	// does both (+CA2FB0, ID 2230352: a rider is sent off by the actor's own way out). In the air it does neither (+CDCED0, ID 2231236,
	// wants a mount that stands), so there nothing is asked of it.
	enum class Press : std::uint8_t
	{
		kFriend,   // for the friend, as anywhere
		kBird,     // goes on to the bird
		kNothing,  // in the air
	};

	// a_ours: the bird our player rides. a_theirs: the one the stand-in sits in. aboard is false where there is none.
	constexpr Press PressOn(const Flight& a_ours, const Flight& a_theirs)
	{
		const auto& bird = a_ours.aboard ? a_ours : a_theirs;
		return !bird.aboard || bird.gone ? Press::kFriend : InTheAir(bird) ? Press::kNothing : Press::kBird;
	}

	// Whether an actor is carried: it has a mount, and is getting in, in the seat or getting out of it (ActorState::interactingState 1, 2 and
	// 3, which +CB12B0, ID 2230495, sets from the sit states). The engine's IsPlayerRiding asks for 2 alone (+CA2D20, ID 2230350), and
	// a player is on the way into a vertibird's seat for more than 2 s.
	constexpr bool Carries(std::uint32_t a_interacting, bool a_mount) { return a_mount && a_interacting != 0; }

	// Whether the bird is the mission's: any alias of its quest holds it, or of another quest of its plugin when that isn't one of
	// the game's own files.
	template <class Range>
	bool IsMissions(const Range& a_holds, std::uint32_t a_mission, bool a_ownPlugin)
	{
		return std::ranges::any_of(a_holds, [&](const AliasHold& a_hold) { return a_hold.quest == a_mission || (a_ownPlugin && FormIds::SamePlugin(a_hold.quest, a_mission)); });
	}

	// A move of our player the engine is to make by its own travel, asked for while they rode. The travel takes a player out of a chair
	// but leaves one with a mount on it (+D56330, ID 2232905, asks +46E690, ID 2198759, before +CDBFA0, ID 2231227).
	struct Leaving
	{
		std::uint32_t bird = 0;         // the handle of the bird they rode as it was asked for, 0 none
		std::uint32_t mission = 0;      // whose script asked
		bool          friends = false;  // it runs here for a friend's stage or scene
		bool          toFriend = false; // our own move to a friend: off whatever it is
	};

	// Whether they get off before it. Never off a bird they boarded after the script's call: it put them there. Nor off the
	// mission's own, whose script brings it along or has them get off itself, as in the game of whoever did it. In their own mission a
	// bird no quest can be named for may be its script's too, so that one is left alone unless the move is a friend's.
	template <class Range>
	bool GetsOff(const Leaving& a_leaving, std::uint32_t a_bird, const Range& a_holds, bool a_ownPlugin)
	{
		if (a_bird == 0) {
			return false;
		}
		return a_leaving.toFriend || (a_leaving.bird == a_bird && !IsMissions(a_holds, a_leaving.mission, a_ownPlugin) && (a_leaving.friends || PickAlias(a_holds)));
	}

	// Whether our player is on another quest's flight than a_mission's, which holds that mission's move until they are off it.
	// a_holds: every alias that holds the bird. a_ownPlugin: the mission's plugin isn't one of the game's own files, so its quests are
	// one story. The mission's own flight never holds its move, whatever kind of alias has the bird: the move may be what ends it.
	// Nor does a bird that no quest can be named for.
	template <class Range>
	bool OthersFlight(const Flight& a_flight, const Range& a_holds, std::uint32_t a_mission, bool a_ownPlugin)
	{
		return InTheAir(a_flight) && PickAlias(a_holds) && !IsMissions(a_holds, a_mission, a_ownPlugin);
	}

	// A bird of ours that may be the one they ride.
	struct Bird
	{
		bool here = false;      // it is loaded, alive, with 3D, in the space our player is in
		bool ourRide = false;   // our own player rides it
		bool ownQuest = false;  // our own run of their quest made it (their alias, in our game)
		bool shared = false;    // ... and the session shares that quest here
		bool copy = false;      // our copy of their very bird, moved by their game
		bool flight = false;    // our copy of another friend's bird of the same flight (SameFlight)
		bool in = false;        // their stand-in is in a seat of it
		float apart = 0.0f;     // from it to where they are
	};

	// Two friends whose quests hold their birds in the same alias: one flight, each game's own bird of it.
	constexpr bool SameFlight(const Protocol::Ride& a_one, const Protocol::Ride& a_other)
	{
		return a_one.quest != 0 && a_one.quest == a_other.quest && a_one.alias == a_other.alias;
	}

	// Our own quest's bird stands for theirs while the two stand together at the pad (they boarded, ours waits for us) and till
	// theirs is far enough away for a copy of it beside ours (SpawnBook::VEHICLE_CLEARANCE and its margin), so there is no
	// moment without a bird for them.
	inline constexpr float PAD_RANGE = 2048.0f;

	// The copy of one friend's bird stands for another's of the same flight while the other's own is withheld for being too near
	// it. That one is placed from SpawnBook::VEHICLE_CLEARANCE and its margin on, so this reaches well past it: the friend stays
	// till their own has come. A friend farther behind or ahead than this is not at that bird.
	inline constexpr float FLIGHT_RANGE = 4096.0f;

	// How much farther a bird they are in already may be, so nobody hops in and out at the edge.
	inline constexpr float EDGE = 256.0f;

	// How good a bird is for them, 0 not at all. The one our player rides on the same quest first, however far apart the two
	// flights are: both scenes fly one path a little apart in time, and the two are together. Then their own bird's copy, which
	// is where they are. Then our quest's bird, still beside where they are. Then the copy of the bird of another friend on the same
	// flight. Their own copy is never taken away once they are in it (SpawnBook::VehicleWhy, ridden), so from another's bird
	// they change over once, however the two birds drift after that.
	constexpr int Worth(const Bird& a_bird)
	{
		if (!a_bird.here) {
			return 0;
		}
		if (a_bird.ourRide && ((a_bird.ownQuest && a_bird.shared) || a_bird.copy)) {
			return 4;
		}
		if (a_bird.copy) {
			return 3;
		}
		const float edge = a_bird.in ? EDGE : 0.0f;
		if (a_bird.ownQuest && a_bird.apart <= PAD_RANGE + edge) {
			return 2;
		}
		return a_bird.flight && a_bird.apart <= FLIGHT_RANGE + edge ? 1 : 0;
	}

	// Whether a bird is a better one for them than another. Of two as good the one they are in, else the nearer.
	constexpr bool Better(const Bird& a_bird, const Bird& a_than)
	{
		const int worth = Worth(a_bird);
		const int than = Worth(a_than);
		if (worth != than || worth == 0) {
			return worth > than;
		}
		return a_bird.in != a_than.in ? a_bird.in : a_bird.apart < a_than.apart;
	}

	// The seats of it a friend's stand-in may be given of the free ones: the gunner's only in our copy of their very bird. In any
	// other it is somebody's own: our player's in the bird our quest has for them, another friend's in the copy of theirs.
	// By what the bird is to them, not by whether it is mirrored yet: a friend already aboard is seated in the copy in its first
	// frames, before their game's first state of it has come and made it a puppet (the rig, 2026-12-22).
	constexpr std::uint32_t Offered(std::uint32_t a_free, const Bird& a_bird)
	{
		return a_bird.copy ? a_free : a_free & ~Bit(Seat::kGunner);
	}

	// What it is to them, for the log. The lanes and the rig's plan wait for these words.
	constexpr std::string_view NameOf(const Bird& a_bird)
	{
		return a_bird.flight ? "another friend's of the same flight" : a_bird.copy ? "our copy of theirs" : a_bird.ourRide ? "the bird our player rides" : "our own quest's";
	}

	// ---- their stand-in ---------------------------------------------------------------------------------------------

	enum class Act : std::uint8_t
	{
		kFollow,  // they ride nothing: it follows their states as ever
		kSeat,    // put it in the seat
		kKeep,    // it is in the seat: the engine carries it, nobody places it
		kLeave,   // out of the seat it is in
		kHide,    // they ride a bird we have none of, or no seat takes it: not drawn, never walking in the air
	};

	// The stand-in's way into its power armor. The engine's switch-in ends whatever the actor sits in and throws away the 3D that the
	// seat's controller is on (+989D90, ID 2219442, by +CDBFA0, ID 2231227, and +D02600, ID 2231882). Done to a rider it left it in the bird's
	// books and off its seat, 34534 units on average (the rig, 2026-12-23). So the armor comes first and the seat after it.
	enum class Armor : std::uint8_t
	{
		kNone,      // it needs none, or is in it on the power armor skeleton, or there is no try left
		kDue,       // its friend wears one, and it is still to be switched in
		kUnderWay,  // switched in, its new 3D not there yet. Ends by itself (ArmorFrames::SKELETON_LIMIT)
	};

	struct Facts
	{
		bool rides = false;  // they ride
		bool bird = false;   // we have a bird for them
		bool ready = false;  // the stand-in has its 3D and AI process, and is not climbing in or out of power armor
		bool seat = false;   // a seat of it is free for them (PickSeat)
		bool in = false;     // it is in a seat
		bool right = false;  // ... of the very bird and seat wanted
		int  tries = 0;      // seatings that did not take, or did not last
		std::chrono::steady_clock::duration sinceTry{};
		Armor armor = Armor::kNone;
		std::chrono::steady_clock::duration waited{};  // for a switch-in that is due (ArmorWait)
		bool strays = false;  // it was on its seat and is far off it now (Strays)
		int  lost = 0;        // how often it strayed off a seat of this bird
	};

	inline constexpr int  MAX_TRIES = 5;
	inline constexpr auto TRY_EVERY = std::chrono::seconds(1);
	inline constexpr auto SETTLED = std::chrono::seconds(5);  // seated this long, a seating took
	// How long a seat waits for a switch-in that is due, once the stand-in is ready: longer than all the switch-in's own waits and
	// tries take. After it the friend is seated as they are, and leaves the seat for the switch-in if it comes yet (SeatBook::LeaveForArmor).
	inline constexpr auto ARMOR_WAIT = std::chrono::seconds(10);
	inline constexpr int  MAX_LOST = 5;  // strayed this often, it is not seated in that bird again
	inline constexpr auto LOST_FORGOTTEN = std::chrono::minutes(1);  // seated this long, the times before are forgotten

	constexpr bool WaitsForArmor(const Facts& a_facts)
	{
		return a_facts.armor == Armor::kUnderWay || (a_facts.armor == Armor::kDue && a_facts.waited < ARMOR_WAIT);
	}

	constexpr Act Choose(const Facts& a_facts)
	{
		if (a_facts.in && (!(a_facts.rides && a_facts.bird && a_facts.right) || a_facts.strays)) {
			return Act::kLeave;
		}
		if (!a_facts.rides) {
			return Act::kFollow;
		}
		if (a_facts.in) {
			return Act::kKeep;
		}
		if (a_facts.bird && a_facts.ready && a_facts.seat && !WaitsForArmor(a_facts) && a_facts.lost < MAX_LOST && a_facts.tries < MAX_TRIES && (a_facts.tries == 0 || a_facts.sinceTry >= TRY_EVERY)) {
			return Act::kSeat;
		}
		return Act::kHide;
	}

	// ---- how well it sits (the dev channel's measure) ---------------------------------------------------------------

	// Frame by frame, how far the rider is drawn from its seat.
	struct Gap
	{
		std::uint32_t frames = 0;
		std::uint32_t off = 0;  // frames more than OFF from it
		float         worst = 0.0f;
		double        sum = 0.0;

		static constexpr float OFF = 1.0f;

		void Add(float a_gap)
		{
			++frames;
			off += a_gap > OFF;
			worst = a_gap > worst ? a_gap : worst;
			sum += a_gap;
		}

		[[nodiscard]] double Mean() const { return frames ? sum / frames : 0.0; }
	};

	// ---- the seats we gave ------------------------------------------------------------------------------------------

	enum class How : std::uint8_t
	{
		kNot,
		kEngine,  // a passenger as any (the engine's interaction, its pose, its controller)
		kFixed,   // on the seat's node by the engine's controller alone, in its standing pose
	};

	// Which reference: its form ID and its handle. The engine gives a temporary's form ID again once it is gone (its cell
	// unloaded under a stand-in, say), and never the handle with it.
	struct Who
	{
		std::uint32_t id = 0;
		std::uint32_t handle = 0;

		friend bool operator==(const Who&, const Who&) = default;
	};

	struct Rider
	{
		Who           who;
		Who           bird;
		Seat          seat = Seat::kNone;
		How           how = How::kNot;
		bool          asked = false;  // the engine was asked to seat it (AskEngine)
		bool          given = false;  // the seat's keyword is ours to take back
		Gap           gap;
		float         longest = 0.0f;  // the longest step its seat was drawn going in one frame
		bool          settled = false;  // on its seat since it was given it, so drawn (Settle)
		int           waited = 0;       // the frames before that
		float         first = 0.0f;     // how far off it was in the first of them that had a node
		std::array<float, 3> at{};  // where the seat was drawn last
		int           astray = 0;       // the frames in a row it was far off its seat (Strays)
	};

	// Seated, a rider still has the place it had before for a frame or more: the node of a seat nobody sat in yet is hung from the
	// model by a queued task, and has a place of its own only with the bird's next update. In a bird in flight that is hundreds of units
	// off. So it is not drawn, and its gap not counted, until it was once on its seat, or SETTLE_FRAMES went by.
	inline constexpr int SETTLE_FRAMES = 30;

	// Once a frame, with how far it is from its seat (none: the seat has no node yet). True in the frame it settles.
	constexpr bool Settle(Rider& a_rider, std::optional<float> a_gap)
	{
		if (a_rider.settled) {
			return false;
		}
		if (a_gap && *a_gap <= Gap::OFF) {
			a_rider.settled = true;
			return true;
		}
		a_rider.first = a_gap && a_rider.first == 0.0f ? *a_gap : a_rider.first;
		a_rider.settled = ++a_rider.waited >= SETTLE_FRAMES;
		return a_rider.settled;
	}

	// The engine can take a rider off its seat and still name the bird as what it sits in, so the seat itself is looked at. A frame
	// behind its bird, as at a cell's border, a rider is some 25 units off, twice that at half the frame rate, and on its seat the frame
	// after.
	inline constexpr float FAR_OFF = 128.0f;
	inline constexpr int   ASTRAY_FRAMES = 10;

	// Once a frame, after Settle, with how far it is from its seat (none: the bird or the rider has no 3D, or the seat no node yet, as while
	// one is rebuilt). True once it was on its seat and has been far off it for ASTRAY_FRAMES in a row.
	constexpr bool Strays(Rider& a_rider, std::optional<float> a_gap)
	{
		if (!a_rider.settled || !a_gap || *a_gap <= FAR_OFF) {
			a_rider.astray = 0;
			return false;
		}
		return ++a_rider.astray >= ASTRAY_FRAMES;
	}

	// Someone of the game's own has come to the seat it only stands in: it makes room. a_free: the engine's word for the seat, which
	// does not count one that stands there by the controller alone.
	constexpr bool MakesRoom(const Rider& a_rider, bool a_free) { return a_rider.how == How::kFixed && !a_rider.asked && !a_free; }

	// The cell a rider belongs in. A bird that flies is in its worldspace's sky cell, and the engine takes the riders it knows into it and
	// out of it with the bird (+CA6120, ID 2230400). One fixed to the node it does not know. Left in the land's cells it was moved to the next one
	// at each border, and an actor new in a cell is left out of the frame's updates (+DAFC00, ID 2234052, sets the flag that +DBE080,
	// ID 2234226, turns away): drawn a frame's flight behind the bird, once a border (the rig, 2026-12-23).
	enum class CellMove : std::uint8_t
	{
		kStay,
		kIntoSky,
		kOutOfSky,
	};

	// a_bird: the bird is in the sky cell. False once the rider is out of its seat.
	constexpr CellMove MoveWith(bool a_bird, bool a_rider)
	{
		return a_bird == a_rider ? CellMove::kStay : a_bird ? CellMove::kIntoSky : CellMove::kOutOfSky;
	}

	// The seatings tried of one stand-in in one bird. Another of either gets its own.
	struct Tries
	{
		using Clock = std::chrono::steady_clock;

		Who               standIn;
		Who               bird;
		int               count = 0;
		int               lost = 0;  // seatings that took, and it strayed off the seat later (Strays)
		Clock::time_point at{};

		// a_bird: the one offered now, none (id 0) while there is none.
		void For(const Who& a_standIn, const Who& a_bird)
		{
			if (standIn != a_standIn || (a_bird.id != 0 && bird != a_bird)) {
				Afresh();
				at = {};
			}
			standIn = a_standIn;
			bird = a_bird.id != 0 ? a_bird : bird;
		}

		void Afresh() { count = lost = 0; }

		void Lost() { ++lost; }

		void Tried(Clock::time_point a_now)
		{
			++count;
			at = a_now;
		}

		// It is in its seat: after SETTLED that took, and the tries before it are forgotten. The seats it lost only after LOST_FORGOTTEN, or
		// one lost every few seconds would be given again for good.
		void Sits(Clock::time_point a_now)
		{
			if (a_now - at > SETTLED) {
				count = 0;
			}
			if (a_now - at > LOST_FORGOTTEN) {
				lost = 0;
			}
		}
	};

	// How long one stand-in has been ready with its switch-in still due.
	struct ArmorWait
	{
		using Clock = std::chrono::steady_clock;

		Who                              standIn;
		std::optional<Clock::time_point> since;

		// Once a frame. a_waiting: it is ready, and the switch-in is due.
		Clock::duration Waited(const Who& a_standIn, bool a_waiting, Clock::time_point a_now)
		{
			if (!a_waiting || standIn != a_standIn) {
				since.reset();
			}
			standIn = a_standIn;
			if (a_waiting && !since) {
				since = a_now;
			}
			return since ? a_now - *since : Clock::duration{};
		}

		// It has left its seat for the switch-in: the wait begins again.
		void Restart() { since.reset(); }
	};

	// Who we put in a seat, and who we keep from being drawn. Everything a seating takes hold of on a body is taken here and
	// given back here, whichever way it ends. A Body is one stand-in as the engine has it (Rides.cpp), or a test's:
	//   bool GiveKeyword()   the seat's keyword, false when it carries it already
	//   void TakeKeyword()
	//   void Hold(bool)      neither placed nor driven by us (Puppets::Hold)
	//   bool Engine()        the engine's instant way in
	//   void LeaveEngine()   out of it, and of what a refused one left behind
	//   void Rest(bool)      its character controller stays out of it
	//   bool Fix()           the engine's controller alone, on the seat's node
	//   void Unfix()
	//   void Carry(bool)     fixed, it is updated after its bird and kept in its cell, as the engine does with its own passengers
	//   void Cull()          not drawn
	class SeatBook
	{
	public:
		// a_hidden: not drawn until it is on its seat (Settle). Said last: what goes into the sky cell the engine draws, whatever
		// was said before (+4E9370, ID 2200620).
		template <class Body>
		How Sit(const Rider& a_rider, Body& a_body, bool a_engine, bool a_fixed, bool a_hidden = false)
		{
			auto entry = a_rider;
			entry.asked = a_engine;
			entry.given = a_body.GiveKeyword();
			a_body.Hold(true);
			if (a_engine) {
				if (a_body.Engine()) {
					entry.how = How::kEngine;
				} else {
					a_body.LeaveEngine();
				}
			}
			if (entry.how == How::kNot && a_fixed) {
				a_body.Rest(true);
				if (a_body.Fix()) {
					a_body.Carry(true);
					entry.how = How::kFixed;
				} else {
					a_body.Rest(false);
				}
			}
			if (entry.how == How::kNot) {
				GiveBack(entry, a_body);
			} else {
				riders.insert_or_assign(entry.who.id, entry);
			}
			if (a_hidden) {
				Hide(entry.who);
				a_body.Cull();
			}
			return entry.how;
		}

		// Out of its seat. What it was, none when it sat in none of ours.
		template <class Body>
		std::optional<Rider> Out(const Who& a_who, Body& a_body)
		{
			const auto found = Find(a_who);
			if (!found) {
				return std::nullopt;
			}
			const auto entry = *found;
			riders.erase(a_who.id);
			if (entry.how == How::kEngine) {
				a_body.LeaveEngine();
			} else {
				a_body.Carry(false);
				a_body.Unfix();
				a_body.Rest(false);
			}
			GiveBack(entry, a_body);
			return entry;
		}

		// Its switch into power armor comes now: out of its seat first, and not drawn till it has one again. None: it is in no seat, and
		// may be switched in. Seated, it is switched in the frame after.
		template <class Body>
		std::optional<Rider> LeaveForArmor(const Who& a_who, Body& a_body)
		{
			const auto entry = Out(a_who, a_body);
			if (entry) {
				Hide(a_who);
				a_body.Cull();
			}
			return entry;
		}

		// Its entry. One another reference left under its form ID is dropped: that one is gone, with all it was given.
		Rider* Find(const Who& a_who)
		{
			const auto it = riders.find(a_who.id);
			if (it == riders.end()) {
				return nullptr;
			}
			if (it->second.who != a_who) {
				riders.erase(it);
				return nullptr;
			}
			return &it->second;
		}

		// The bird its seat is in, none when it sits in none of ours. Drops nothing: a_who may be long gone, its form ID another's.
		[[nodiscard]] Who BirdOf(const Who& a_who) const
		{
			const auto it = riders.find(a_who.id);
			return it != riders.end() && it->second.who == a_who ? it->second.bird : Who{};
		}

		[[nodiscard]] bool Taken(const Who& a_bird, Seat a_seat) const
		{
			return std::ranges::any_of(riders, [&](const auto& a_entry) { return a_entry.second.bird == a_bird && a_entry.second.seat == a_seat; });
		}

		[[nodiscard]] bool Holds(const Who& a_bird) const
		{
			return std::ranges::any_of(riders, [&](const auto& a_entry) { return a_entry.second.bird == a_bird; });
		}

		void Hide(const Who& a_who) { hidden.insert_or_assign(a_who.id, a_who.handle); }

		// Whether that very one was hidden, till now.
		bool Show(const Who& a_who)
		{
			const bool was = Hidden(a_who);
			hidden.erase(a_who.id);
			return was;
		}

		[[nodiscard]] bool Hidden(const Who& a_who) const
		{
			const auto it = hidden.find(a_who.id);
			return it != hidden.end() && it->second == a_who.handle;
		}

		// Forgets the ones the game took away under us, so no seat or bird stays taken for them. a_there(Who): it still is.
		template <class There>
		void Sweep(There a_there)
		{
			std::erase_if(riders, [&](const auto& a_entry) { return !a_there(a_entry.second.who); });
			std::erase_if(hidden, [&](const auto& a_entry) { return !a_there(Who{ a_entry.first, a_entry.second }); });
		}

		void Clear()
		{
			riders.clear();
			hidden.clear();
		}

		[[nodiscard]] bool Empty() const { return riders.empty() && hidden.empty(); }

		[[nodiscard]] const std::map<std::uint32_t, Rider>& Riders() const { return riders; }

	private:
		template <class Body>
		static void GiveBack(const Rider& a_entry, Body& a_body)
		{
			if (a_entry.given) {
				a_body.TakeKeyword();
			}
			a_body.Hold(false);
		}

		std::map<std::uint32_t, Rider>         riders;  // by the stand-in's form ID
		std::map<std::uint32_t, std::uint32_t> hidden;  // the stand-ins not drawn: their handles by form ID
	};
}
