#include "game/Rides.h"

#include "game/Official.h"
#include "game/OwnAction.h"
#include "game/Puppets.h"
#include "game/QuestActors.h"
#include "game/QuestSync.h"
#include "game/RideRules.h"
#include "game/SaveGuard.h"
#include "game/Spawns.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <map>
#include <mutex>
#include <ranges>

namespace Rides
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using RideRules::How;
		using RideRules::Rider;
		using RideRules::Seat;
		using RideRules::Who;

		Who WhoIs(const RE::Actor* a_actor)
		{
			return a_actor ? Who{ .id = a_actor->GetFormID(), .handle = const_cast<RE::Actor*>(a_actor)->GetHandle().get_handle() } : Who{};
		}

		// The engine's own ride: a counted RefrInteraction, a PassengerInteraction for an actor with hasPassengerMounts
		// (vtable +252B1B8), the rider's in its extra data (type 0xA9). Read only
		// (tools/engine-audit/types/F4MPTypes.h has the same layout).
		struct PassengerInteraction
		{
			void*                vtable;    // 00
			std::uint32_t        refCount;  // 08
			std::uint32_t        pad0C;     // 0C
			std::uint32_t        rider;     // 10 its handle (+984A20)
			std::uint32_t        mount;     // 14 (+DBF8D0)
			std::uint8_t         attached;  // 18 the rider's 3D is on the seat (+985610)
			std::uint8_t         pad19[7];  // 19
			const RE::BGSKeyword* seat;     // 20 the keyword the seat is named by (+CDD3C0)
		};
		static_assert(sizeof(PassengerInteraction) == 0x28);

		void Release(PassengerInteraction*& a_ride)
		{
			if (a_ride && std::atomic_ref{ a_ride->refCount }.fetch_sub(1) == 1) {
				(*reinterpret_cast<void (***)(PassengerInteraction*, std::uint32_t)>(a_ride))[0](a_ride, 1);
			}
			a_ride = nullptr;
		}

		// The rider's interaction (+4FE6E0, ID 2200870), counted: Release it.
		PassengerInteraction* RideOf(RE::Actor* a_rider)
		{
			PassengerInteraction*                                                     ride = nullptr;
			static REL::Relocation<bool (*)(RE::Actor*, PassengerInteraction**)>      func{ REL::ID(2200870) };
			func(a_rider, &ride);
			return ride;
		}

		// An actor a passenger can ride (Actor's flag 1 of +43C, which every mount test of the engine reads: +CDCED0).
		bool IsMount(const RE::Actor* a_actor)
		{
			constexpr std::uint32_t KEYWORD_PASSENGER_MOUNTS = 0x000EECC2;  // hasPassengerMounts, Fallout4.esm
			static const auto       keyword = RE::TESForm::GetFormByID<RE::BGSKeyword>(KEYWORD_PASSENGER_MOUNTS);
			return a_actor && keyword && static_cast<const RE::IKeywordFormBase&>(*a_actor).HasKeyword(keyword);
		}

		RE::BGSKeyword* KeywordOf(Seat a_seat)
		{
			const auto info = RideRules::InfoOf(a_seat);
			return info ? RE::TESForm::GetFormByID<RE::BGSKeyword>(info->keyword) : nullptr;
		}

		bool Carries(const RE::Actor* a_actor, const RE::BGSKeyword* a_keyword)
		{
			return a_keyword && static_cast<const RE::IKeywordFormBase&>(*a_actor).HasKeyword(a_keyword);
		}

		// A connect point of a model (tools/engine-audit/types/F4MPTypes.h). A model's own are its "CPA" extra data, a
		// BSConnectPoint::Parents, read as the engine reads a mount's seats (+984630, ID 2219354).
		struct ConnectPoint
		{
			std::uint32_t     refCount;  // 00
			std::uint32_t     pad04;     // 04
			std::uint64_t     pad08;     // 08
			RE::BSFixedString name;      // 10
		};
		static_assert(offsetof(ConnectPoint, name) == 0x10);

		struct ConnectPoints : RE::NiExtraData
		{
			ConnectPoint** points;  // 18
			std::uint64_t  pad20;   // 20
			std::uint32_t  count;   // 28
		};
		static_assert(offsetof(ConnectPoints, points) == 0x18 && offsetof(ConnectPoints, count) == 0x28);

		// Whether the bird has that seat. Its node is no sign of it: the engine makes one when somebody first sits there.
		bool HasSeat(RE::Actor* a_bird, Seat a_seat)
		{
			const auto info = RideRules::InfoOf(a_seat);
			const auto root = a_bird && info ? a_bird->Get3D() : nullptr;
			const auto points = root ? static_cast<ConnectPoints*>(root->GetExtraData(RE::BSFixedString("CPA"))) : nullptr;
			if (!points || !points->points) {
				return false;
			}
			const RE::BSFixedString name(info->node.data());
			return std::ranges::any_of(points->points, points->points + points->count, [&](const ConnectPoint* a_point) { return a_point && a_point->name == name; });
		}

		// The seat's node, null while nobody has sat there yet.
		RE::NiAVObject* SeatNode(RE::Actor* a_bird, Seat a_seat)
		{
			const auto info = RideRules::InfoOf(a_seat);
			const auto root = a_bird && info ? a_bird->Get3D() : nullptr;
			return root ? root->GetObjectByName(RE::BSFixedString(info->node.data())) : nullptr;
		}

		// The seat's node, made as the engine makes it for a rider when there is none (+186EFA0, ID 2277627, with the callback that
		// hangs it from the model through the task queue, +9859D0, ID 2219370; from +985F00, ID 2219374).
		RE::NiAVObject* MakeSeatNode(RE::Actor* a_bird, Seat a_seat)
		{
			if (const auto node = SeatNode(a_bird, a_seat)) {
				return node;
			}
			static REL::Relocation<RE::NiAVObject* (*)(RE::NiNode*, const RE::BSFixedString&, const char*, RE::NiNode*, void*)> make{ REL::ID(2277627) };
			static REL::Relocation<std::uintptr_t>                                                                             hang{ REL::ID(2219370) };
			const auto root = HasSeat(a_bird, a_seat) ? a_bird->Get3D()->IsNode() : nullptr;
			return root ? make(root, RE::BSFixedString(RideRules::InfoOf(a_seat)->node.data()), nullptr, root, reinterpret_cast<void*>(hang.address())) : nullptr;
		}

		// Whether nobody rides that seat of it, by the engine's own list of its riders (+984710, ID 2219355).
		bool SeatFree(RE::Actor* a_rider, RE::Actor* a_bird, Seat a_seat)
		{
			static REL::Relocation<bool (*)(RE::Actor*, RE::Actor*, const RE::BGSKeyword*)> func{ REL::ID(2219355) };
			const auto                                                                      keyword = KeywordOf(a_seat);
			return keyword && HasSeat(a_bird, a_seat) && func(a_rider, a_bird, keyword);
		}

		RE::NiPointer<RE::TESObjectREFR> OccupiedBy(const RE::Actor* a_actor)
		{
			const auto middle = a_actor->currentProcess ? a_actor->currentProcess->middleHigh : nullptr;
			return middle ? middle->occupiedFurniture.get() : RE::NiPointer<RE::TESObjectREFR>{};
		}

		const char* HowText(How a_how)
		{
			return a_how == How::kEngine ? "seated by the engine" : a_how == How::kFixed ? "fixed to the seat's node" : "not seated";
		}

		// The engine's instant way in, as Actor.SnapIntoInteraction takes an actor (+BB33A0, ID 2227202): the interaction made
		// and put on the rider (+CDD3C0, ID 2231243), then finished at once (+CDC660, ID 2231229: the seat's animations, sit
		// state 3, the controller). False: the engine would not.
		bool SeatByEngine(RE::Actor* a_rider, RE::Actor* a_bird)
		{
			static REL::Relocation<void (*)(RE::Actor*, RE::Actor*, PassengerInteraction**)> make{ REL::ID(2231243) };
			static REL::Relocation<bool (*)(RE::Actor*)>                                     finish{ REL::ID(2231229) };
			PassengerInteraction*                                                            ride = nullptr;
			make(a_rider, a_bird, &ride);
			const bool took = ride && finish(a_rider);
			Release(ride);
			return took;
		}

		// Its character controller is told to stay out of it as the engine tells a passenger's (+1898050, ID 2278226, from
		// +984380), or to take over again.
		void Rest(RE::Actor* a_rider, bool a_rest)
		{
			static REL::Relocation<void (*)(RE::bhkCharacterController*, bool)> rest{ REL::ID(2278226) };
			const auto middle = a_rider->currentProcess ? a_rider->currentProcess->middleHigh : nullptr;
			if (middle && middle->charController) {
				rest(middle->charController.get(), a_rest);
			}
		}

		// The controller that carries a passenger, alone (+568CB0, ID 2202729): the rider's 3D and reference are put on the node
		// each time the scene graph updates it.
		bool FixToNode(RE::Actor* a_rider, RE::Actor* a_bird, RE::NiAVObject* a_node)
		{
			static REL::Relocation<bool (*)(RE::Actor*, RE::Actor*, RE::NiAVObject*, const RE::NiTransform*, bool)> fix{ REL::ID(2202729) };
			RE::NiTransform                                                                                         at;
			if (!a_node || !a_rider->Get3D()) {
				return false;
			}
			at.rotate.MakeIdentity();  // CommonLibF4's NiMatrix3::IDENTITY, which NiTransform::MakeIdentity takes, has its first row three times
			at.translate = {};
			at.scale = 1.0f;
			return fix(a_rider, a_bird, a_node, &at, false);
		}

		// The engine updates its actors in jobs, one each, all at once: +DB9C00 (ID 2234149) moves and animates one, then +DB9CA0
		// (ID 2234150) updates its 3D (+C68610, ID 2229778, to +CA9500, ID 2230447), and with it the controller above, which reads the
		// seat's node where the bird's own job has left it. So a rider has to come after its bird. The engine sees to that as it
		// queues the jobs (+DB2BA0, ID 2234076, by +DBCE90, ID 2234200): an actor with an interaction with a mount, or whose process has
		// a follow target, goes into a second lot, begun when the first is through. One fixed to the node has no interaction,
		// and stood where the bird was a frame ago whenever its job was the quicker one. So it follows the bird, which its AI, off
		// as it is, makes nothing of.
		void Follow(RE::Actor* a_rider, RE::Actor* a_bird)
		{
			const auto process = a_rider->currentProcess;
			if (process) {
				process->followTarget = a_bird ? static_cast<RE::TESObjectREFR*>(a_bird)->GetHandle() : RE::ObjectRefHandle{};
			}
		}

		// In its worldspace's sky cell, where the engine keeps what flies.
		bool InSky(const RE::Actor* a_actor)
		{
			const auto cell = a_actor->parentCell;
			return cell && cell->IsExterior() && cell->worldSpace && cell == cell->worldSpace->skyCell;
		}

		// Into the sky cell with its bird and out of it again (RideRules::MoveWith), by the engine's own calls for its riders (+5776F0,
		// ID 2202922, and +577980, ID 2202923, from +CA6120). a_bird: null on its way out of the seat.
		void KeepCell(RE::Actor* a_rider, const RE::Actor* a_bird)
		{
			static REL::Relocation<void (*)(RE::TESWorldSpace*, RE::TESObjectREFR*)> intoSky{ REL::ID(2202922) };
			static REL::Relocation<void (*)(RE::TESWorldSpace*, RE::TESObjectREFR*)> outOfSky{ REL::ID(2202923) };
			const auto                                                               cell = a_rider->parentCell;
			if (!cell || !cell->IsExterior() || !cell->worldSpace) {
				return;
			}
			const auto world = cell->worldSpace;
			switch (RideRules::MoveWith(a_bird && InSky(a_bird), InSky(a_rider))) {
			case RideRules::CellMove::kIntoSky:
				intoSky(world, a_rider);
				break;
			case RideRules::CellMove::kOutOfSky:
				outOfSky(world, a_rider);
				break;
			case RideRules::CellMove::kStay:
				break;
			}
		}

		// ---- a rider we seated ---------------------------------------------------------------------------------------

		RideRules::SeatBook book;

		// A stand-in as RideRules::SeatBook handles it.
		struct Body
		{
			RE::Actor* rider;
			RE::Actor* bird;  // null on its way out
			Seat       seat;
			bool       drawn = false;  // the seating had it drawn (Cull)

			bool GiveKeyword()
			{
				const auto keyword = KeywordOf(seat);
				if (!keyword || Carries(rider, keyword)) {
					return false;
				}
				rider->AddKeyword(keyword);
				return true;
			}

			void TakeKeyword() { rider->RemoveKeyword(KeywordOf(seat)); }
			void Hold(bool a_hold) { Puppets::Hold(rider, a_hold); }
			bool Engine() { return SeatByEngine(rider, bird); }

			// The interaction it was given, and its extra data.
			void LeaveEngine()
			{
				if (rider->currentProcess) {
					rider->StopInteractingQuick(true, false, true);
				}
			}

			void Rest(bool a_rest) { Rides::Rest(rider, a_rest); }
			bool Fix() { return FixToNode(rider, bird, MakeSeatNode(bird, seat)); }

			void Unfix()
			{
				static REL::Relocation<void (*)(RE::Actor*)> unfix{ REL::ID(2202730) };
				if (rider->currentProcess) {
					unfix(rider);
				}
			}

			void Carry(bool a_carry)
			{
				Follow(rider, a_carry ? bird : nullptr);
				Puppets::Carry(rider, a_carry);
				KeepCell(rider, a_carry ? bird : nullptr);
			}

			void Cull()
			{
				if (const auto root = rider->Get3D()) {
					drawn = !root->GetAppCulled();
					root->SetAppCulled(true);
				}
			}
		};

		How Sit(RE::Actor* a_rider, RE::Actor* a_bird, Seat a_seat, bool a_engine, bool a_fixed, bool a_hidden)
		{
			Body       body{ a_rider, a_bird, a_seat };
			const auto how = book.Sit({ .who = WhoIs(a_rider), .bird = WhoIs(a_bird), .seat = a_seat }, body, a_engine, a_fixed, a_hidden);
			const auto entry = book.Find(WhoIs(a_rider));
			const auto in = OccupiedBy(a_rider);
			REX::INFO("Rides: {:08X} {} {} of {:08X} (node {}, keyword {}, sit state {}, interacting {}, in {:08X}){}", a_rider->GetFormID(), HowText(how), RideRules::InfoOf(a_seat)->node, a_bird->GetFormID(),
				SeatNode(a_bird, a_seat) ? "found" : "missing", entry && entry->given ? "given" : entry ? "its own" : "not kept", static_cast<int>(a_rider->DoGetSitSleepState()), static_cast<int>(a_rider->interactingState),
				in ? in->GetFormID() : 0, body.drawn ? ", drawn by the seating and hidden again" : "");
			return how;
		}

		// a_forArmor: for its switch into power armor (RideRules::SeatBook::LeaveForArmor). True: it was in a seat of ours.
		bool Out(RE::Actor* a_rider, bool a_forArmor = false)
		{
			const auto who = WhoIs(a_rider);
			const auto found = book.Find(who);
			Body       body{ a_rider, nullptr, found ? found->seat : Seat::kNone };
			const auto entry = a_forArmor ? book.LeaveForArmor(who, body) : book.Out(who, body);
			if (entry) {
				REX::INFO("Rides: {:08X} is out of {} of {:08X}: {} frames, {:.2f} off its seat on average, {:.1f} at worst, {} frames off{}", who.id, RideRules::InfoOf(entry->seat)->node, entry->bird.id, entry->gap.frames, entry->gap.Mean(),
					entry->gap.worst, entry->gap.off, a_forArmor ? ", for its switch into power armor" : "");
			}
			return entry.has_value();
		}

		// Whether that very actor is still in the game.
		bool There(const Who& a_who)
		{
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_who.id);
			return actor && !actor->IsDeleted() && WhoIs(actor) == a_who;
		}

		// How far it is from its seat now, none while that can't be said. a_strays: RideRules::Strays.
		std::optional<float> Measure(RE::Actor* a_rider, Rider& a_entry, bool& a_strays)
		{
			const auto bird = SaveGuard::LookUp<RE::Actor>(a_entry.bird.id);
			const auto node = SeatNode(bird, a_entry.seat);
			const auto root = a_rider->Get3D();
			const bool  known = node && root && WhoIs(bird) == a_entry.bird;
			const auto  gap = known ? std::optional{ root->world.translate.GetDistance(node->world.translate) } : std::nullopt;
			if (RideRules::Settle(a_entry, gap)) {
				REX::INFO("Rides: {:08X} is drawn in {} of {:08X}: {} frames after it was seated, {:.1f} off at first{}", a_entry.who.id, RideRules::InfoOf(a_entry.seat)->node, a_entry.bird.id, a_entry.waited, a_entry.first,
					a_entry.waited >= RideRules::SETTLE_FRAMES ? ", and not on its seat yet" : "");
			}
			a_strays = RideRules::Strays(a_entry, gap);
			if (!known || !a_entry.settled) {
				return gap;
			}
			const auto& at = node->world.translate;
			a_entry.gap.Add(*gap);
			if (a_entry.gap.frames > 1) {
				a_entry.longest = std::max(a_entry.longest, at.GetDistance({ a_entry.at[0], a_entry.at[1], a_entry.at[2] }));
			}
			a_entry.at = { at.x, at.y, at.z };
			return gap;
		}

		// ---- the friends' rides --------------------------------------------------------------------------------------

		struct Friend
		{
			Protocol::Ride       ride;
			RideRules::Tries     tries;
			RideRules::ArmorWait armorWait;
			RE::NiPoint3         at;    // where their own game has them
			std::string          said;  // the last line said of it
		};
		std::map<std::uint32_t, Friend> friends;  // by player id, those who ride

		// The last ride heard of each friend, kept once they got off: their bird still stands for that of another on the same flight.
		std::map<std::uint32_t, Protocol::Ride> lastRides;

		void Say(std::uint32_t a_player, Friend& a_friend, std::string a_text)
		{
			if (a_friend.said != a_text) {
				REX::INFO("Rides: player {} {}", a_player, a_text);
				a_friend.said = std::move(a_text);
			}
		}

		void Show(RE::Actor* a_standIn, bool a_shown)
		{
			const auto root = a_standIn->Get3D();
			if (!a_shown) {
				book.Hide(WhoIs(a_standIn));
				if (root) {
					root->SetAppCulled(true);  // each frame: a rebuilt 3D comes in drawn
				}
			} else if (book.Show(WhoIs(a_standIn)) && root) {
				root->SetAppCulled(false);
			}
		}

		std::uint32_t ownVehicle = 0;  // the actor our player rides (its form ID here), 0 none

		RE::Actor* AliasActor(std::uint32_t a_quest, std::uint16_t a_alias)
		{
			const auto quest = a_quest ? RE::TESForm::GetFormByID<RE::TESQuest>(a_quest) : nullptr;
			if (!quest || (quest->data.flags & QuestActors::QUEST_RUNNING) == 0) {
				return nullptr;
			}
			const auto ref = quest->GetAliasedRef(a_alias).get();
			return ref ? ref->As<RE::Actor>() : nullptr;
		}

		RideRules::Bird Look(RE::Actor* a_bird, const RE::NiPoint3& a_spot)
		{
			RideRules::Bird bird;
			if (!a_bird || !IsMount(a_bird)) {
				return bird;
			}
			bird.here = !a_bird->IsDeleted() && !a_bird->IsDisabled() && !a_bird->IsDead(false) && a_bird->Get3D();
			bird.ourRide = ownVehicle != 0 && a_bird->GetFormID() == ownVehicle;
			bird.apart = a_bird->data.location.GetDistance(a_spot);
			return bird;
		}

		// The bird here a friend's message names, null when we have none.
		RE::Actor* VehicleHere(const Protocol::Ride& a_ride)
		{
			const auto local = a_ride.vehicle != 0 && Protocol::IsSpawnRef(a_ride.vehicle) ? Spawns::LocalOf(a_ride.vehicle) : a_ride.vehicle;
			return local ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
		}

		struct Picked
		{
			RE::Actor*      actor = nullptr;
			RideRules::Bird bird;
		};

		// The bird of ours they are shown in (RideRules::Better).
		Picked PickBird(std::uint32_t a_player, const Friend& a_friend)
		{
			const auto& ride = a_friend.ride;
			const auto  seatedIn = book.BirdOf(a_friend.tries.standIn);
			Picked      best;
			const auto  offer = [&](RE::Actor* a_actor, auto a_mark) {
				auto bird = Look(a_actor, a_friend.at);
				bird.in = seatedIn.id != 0 && WhoIs(a_actor) == seatedIn;
				a_mark(bird);
				if (RideRules::Better(bird, best.bird)) {
					best = { a_actor, bird };
				}
			};
			if (const auto own = AliasActor(ride.quest, ride.alias)) {
				offer(own, [&](RideRules::Bird& a_bird) {
					a_bird.ownQuest = true;
					a_bird.shared = QuestSync::SharesHere(RE::TESForm::GetFormByID<RE::TESQuest>(ride.quest));
				});
			}
			if (const auto copy = VehicleHere(ride)) {
				offer(copy, [](RideRules::Bird& a_bird) { a_bird.copy = true; });
			}
			for (const auto& [player, other] : lastRides) {
				if (player == a_player || other.vehicle == ride.vehicle || !RideRules::SameFlight(ride, other)) {
					continue;
				}
				if (const auto copy = VehicleHere(other)) {
					offer(copy, [](RideRules::Bird& a_bird) { a_bird.flight = true; });
				}
			}
			return best;
		}

		// ---- our own ride ---------------------------------------------------------------------------------------------

		std::vector<std::vector<std::uint8_t>> outgoing;
		std::optional<Protocol::Ride>          told;

		// Every quest alias that holds the bird.
		std::vector<RideRules::AliasHold> HoldsOf(RE::Actor* a_bird)
		{
			const auto aliases = a_bird->extraList ? a_bird->extraList->GetByType<RE::ExtraAliasInstanceArray>() : nullptr;
			if (!aliases) {
				return {};
			}
			// Read under the list's lock, the quests asked about after it (QuestSync's own reads).
			std::vector<std::pair<const RE::TESQuest*, RideRules::AliasHold>> read;
			{
				const RE::BSAutoReadLock l{ aliases->aliasArrayLock };
				for (const auto& entry : aliases->aliasArray) {
					if (entry.quest && entry.alias && entry.alias->owningQuest == entry.quest) {
						read.emplace_back(entry.quest, RideRules::AliasHold{ .quest = entry.quest->GetFormID(), .alias = entry.alias->aliasID, .fill = entry.alias->fillType });
					}
				}
			}
			std::vector<RideRules::AliasHold> holds;
			for (auto& [quest, hold] : read) {
				hold.running = (quest->data.flags & QuestActors::QUEST_RUNNING) != 0;
				hold.shared = QuestSync::SharesHere(quest);
				hold.ride = std::ranges::any_of(OwnAction::ROWS, [&](const OwnAction::Row& a_row) {
					return a_row.file == StageRules::File::kFallout4 && a_row.quest == hold.quest && a_row.ride == hold.alias;
				});
				holds.push_back(hold);
			}
			return holds;
		}

		// Whether the mission's plugin is a mod's, so that all its quests are one story.
		bool OwnPlugin(std::uint32_t a_mission)
		{
			const auto mission = RE::TESForm::GetFormByID(a_mission);
			const auto file = mission ? mission->GetFile(0) : nullptr;
			return file && !Official::IsOfficialFile(file);
		}

		std::mutex                        leavingLock;  // scripts ask on the VM's threads
		std::optional<RideRules::Leaving> leaving;

		// The bird a player sits in, or is getting into. None from when they begin to get off.
		RE::NiPointer<RE::TESObjectREFR> BirdOf(const RE::Actor* a_player)
		{
			const auto sit = static_cast<int>(a_player->DoGetSitSleepState());
			auto       on = OccupiedBy(a_player);
			return on && IsMount(on->As<RE::Actor>()) && sit >= 1 && sit <= 3 ? on : RE::NiPointer<RE::TESObjectREFR>{};
		}

		RideRules::Flight FlightOf(RE::Actor* a_bird)
		{
			if (!a_bird) {
				return {};
			}
			return { .aboard = true, .gone = a_bird->IsDead(false) || a_bird->IsDisabled() || a_bird->IsDeleted(), .fly = static_cast<std::uint8_t>(static_cast<const RE::ActorState&>(*a_bird).flyState) };
		}

		Protocol::Ride OwnRide(RE::Actor* a_player)
		{
			Protocol::Ride ride;
			ownVehicle = 0;
			auto interaction = RideOf(a_player);
			if (!interaction) {
				return ride;
			}
			const auto info = interaction->seat ? RideRules::InfoOfKeyword(interaction->seat->GetFormID()) : nullptr;
			Release(interaction);
			// Off as they begin to get off (the engine's want-to-stand), so the friends' games let the stand-in out as they step down.
			const auto on = BirdOf(a_player);
			const auto bird = on ? on->As<RE::Actor>() : nullptr;
			if (!bird) {
				return ride;
			}
			ownVehicle = bird->GetFormID();
			ride.seat = info ? info->seat : Seat::kGunner;
			ride.vehicle = Protocol::IsShareableRef(ownVehicle) ? ownVehicle : Spawns::IdOf(ownVehicle);
			if (const auto alias = RideRules::PickAlias(HoldsOf(bird))) {
				ride.quest = alias->quest;
				ride.alias = static_cast<std::uint16_t>(alias->alias);
			}
			return ride;
		}
	}

	void Frame()
	{
		book.Sweep(There);
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->Get3D()) {
			return;
		}
		const auto ride = OwnRide(player);
		if (told ? *told == ride : ride.seat == Seat::kNone) {
			return;
		}
		told = ride;
		outgoing.push_back(Protocol::Encode(ride, Protocol::MessageType::kReportRide));
		if (ride.seat == Seat::kNone) {
			REX::INFO("Rides: we ride nothing now");
		} else {
			REX::INFO("Rides: we ride {:08X} at {}; friends are told vehicle {:08X}, quest {:08X} alias {}", ownVehicle, RideRules::InfoOf(ride.seat)->node, ride.vehicle, ride.quest, ride.alias);
		}
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing() { return std::exchange(outgoing, {}); }

	bool OurPlayerRides(const RE::Actor* a_actor) { return a_actor && ownVehicle != 0 && a_actor->GetFormID() == ownVehicle; }

	bool OnOthersFlight(std::uint32_t a_mission)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto on = player ? BirdOf(player) : nullptr;
		const auto bird = on ? on->As<RE::Actor>() : nullptr;
		if (!bird) {
			return false;
		}
		const auto flight = FlightOf(bird);
		if (!RideRules::InTheAir(flight)) {
			return false;
		}
		return RideRules::OthersFlight(flight, HoldsOf(bird), a_mission, OwnPlugin(a_mission));
	}

	bool WeRide()
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		return player && BirdOf(player);
	}

	bool KeepsSeat(const RE::PlayerCharacter* a_player, bool a_dies)
	{
		const auto on = BirdOf(a_player);
		return RideRules::KeepsSeat(FlightOf(on ? on->As<RE::Actor>() : nullptr), a_dies);
	}

	bool FriendRides(std::uint32_t a_player) { return friends.contains(a_player); }

	bool RidesWithUs(std::uint32_t a_player)
	{
		const auto it = friends.find(a_player);  // not lastRides: that keeps the bird of one who got off
		return told && it != friends.end() && Protocol::RideTogether(*told, it->second.ride);
	}

	bool PressOn(RE::Actor* a_standIn)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player || !a_standIn) {
			return false;
		}
		const auto on = BirdOf(player);
		const auto entry = book.Find(WhoIs(a_standIn));
		const auto seated = entry ? SaveGuard::LookUp<RE::Actor>(entry->bird.id) : nullptr;
		const auto ours = on ? on->As<RE::Actor>() : nullptr;
		const auto theirs = seated && WhoIs(seated) == entry->bird ? seated : nullptr;
		const auto press = RideRules::PressOn(FlightOf(ours), FlightOf(theirs));
		if (press == RideRules::Press::kFriend) {
			return false;
		}
		if (press == RideRules::Press::kBird) {
			const auto bird = ours ? ours : theirs;
			const bool done = bird->ActivateRef(player, nullptr, 1, false, false, false);
			REX::INFO("Rides: our E on {:08X} went on to the bird {:08X} {} (activated={})", a_standIn->GetFormID(), bird->GetFormID(), ours ? "we ride" : "they sit in", done);
		}
		return true;
	}

	bool GetOurPlayerOff()
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		// By the interaction, which the engine goes by too: it is there from the way in to the end of the way out.
		const auto mount = player && player->currentProcess ? player->GetMountHandle().get() : nullptr;
		if (!mount || !IsMount(mount.get())) {
			return false;
		}
		REX::INFO("Rides: our player is taken out of {:08X} for a move", mount->GetFormID());
		player->StopInteractingQuick(true, true, true);
		return true;
	}

	void ScriptMoves(std::uint32_t a_mission, bool a_friends)
	{
		const auto            player = RE::PlayerCharacter::GetSingleton();
		const auto            bird = player ? player->GetMountHandle().get_handle() : 0u;
		const std::lock_guard l{ leavingLock };
		leaving = RideRules::Leaving{ .bird = bird, .mission = a_mission, .friends = a_friends };
	}

	void WeTravel()
	{
		const std::lock_guard l{ leavingLock };
		leaving = RideRules::Leaving{ .toFriend = true };
	}

	void BeforeTravel()
	{
		std::optional<RideRules::Leaving> now;
		{
			const std::lock_guard l{ leavingLock };
			now = std::exchange(leaving, std::nullopt);
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!now || !player) {
			return;
		}
		auto       handle = player->GetMountHandle();
		const auto bird = handle.get();
		if (bird && IsMount(bird.get()) && RideRules::GetsOff(*now, handle.get_handle(), HoldsOf(bird.get()), OwnPlugin(now->mission))) {
			GetOurPlayerOff();
		}
	}

	void Set(const Protocol::Ride& a_ride)
	{
		if (a_ride.seat == Seat::kNone) {
			if (friends.erase(a_ride.playerId) != 0) {
				REX::INFO("Rides: player {} rides nothing now", a_ride.playerId);
			}
			return;
		}
		auto& entry = friends[a_ride.playerId];
		entry.ride = a_ride;
		entry.tries.Afresh();
		lastRides[a_ride.playerId] = a_ride;
		REX::INFO("Rides: player {} rides vehicle {:08X}, quest {:08X} alias {}, at {}", a_ride.playerId, a_ride.vehicle, a_ride.quest, a_ride.alias, RideRules::InfoOf(a_ride.seat)->node);
	}

	void Left(std::uint32_t a_player)
	{
		friends.erase(a_player);
		lastRides.erase(a_player);
	}

	bool UpdateStandIn(std::uint32_t a_player, RE::Actor* a_standIn, bool a_ready, bool a_inArmor, RideRules::Armor a_armor)
	{
		const auto who = WhoIs(a_standIn);
		const auto it = friends.find(a_player);
		const auto held = book.Find(who);
		if (it == friends.end() && !held) {
			Show(a_standIn, true);
			return false;
		}
		const auto now = Clock::now();
		RideRules::Facts     facts;
		std::optional<float> gap;
		if (held) {
			gap = Measure(a_standIn, *held, facts.strays);
		}
		facts.in = held != nullptr;
		facts.ready = a_ready && a_standIn->Get3D();
		Picked picked;
		auto&  bird = picked.actor;
		Seat   seat = Seat::kNone;
		if (it != friends.end()) {
			auto& entry = it->second;
			entry.tries.For(who, {});
			picked = PickBird(a_player, entry);
			entry.tries.For(who, WhoIs(bird));
			facts.rides = true;
			facts.bird = bird != nullptr;
			facts.tries = entry.tries.count;
			facts.sinceTry = now - entry.tries.at;
			facts.lost = entry.tries.lost;
			facts.armor = a_armor;
			facts.waited = entry.armorWait.Waited(who, facts.ready && a_armor == RideRules::Armor::kDue, now);
			if (facts.in) {
				seat = held->seat;
				// Still in it: the engine's own word for its passengers, ours for one fixed to the node.
				const bool still = held->how == How::kFixed || (OccupiedBy(a_standIn) && OccupiedBy(a_standIn)->GetFormID() == held->bird.id);
				facts.right = still && bird && held->bird == WhoIs(bird) && !RideRules::MakesRoom(*held, SeatFree(a_standIn, bird, seat));
			} else if (bird) {
				std::uint32_t free = 0;
				for (const auto& info : RideRules::SEATS) {
					const bool ours = book.Taken(WhoIs(bird), info.seat);
					free |= !ours && SeatFree(a_standIn, bird, info.seat) ? RideRules::Bit(info.seat) : 0;
				}
				seat = RideRules::PickSeat(entry.ride.seat, RideRules::Offered(free, picked.bird), a_inArmor);
				facts.seat = seat != Seat::kNone;
			}
		}
		switch (RideRules::Choose(facts)) {
		case RideRules::Act::kLeave:
			if (facts.strays && facts.rides && facts.bird && held->bird == WhoIs(bird)) {
				auto& tries = it->second.tries;
				tries.Lost();
				const auto in = OccupiedBy(a_standIn);
				REX::WARN("Rides: {:08X} strayed {:.0f} units off {} of {:08X} for {} frames (sit state {}, interacting {}, in {:08X}): taken off it, {} (time {} of {})", who.id, gap.value_or(0.0f), RideRules::InfoOf(held->seat)->node,
					held->bird.id, held->astray, static_cast<int>(a_standIn->DoGetSitSleepState()), static_cast<int>(a_standIn->interactingState), in ? in->GetFormID() : 0,
					tries.lost < RideRules::MAX_LOST ? "to be seated again" : "and not seated in that bird again", tries.lost, RideRules::MAX_LOST);
			}
			Out(a_standIn);
			if (facts.rides) {
				Show(a_standIn, false);  // between two seats it is nowhere
			}
			return facts.rides;
		case RideRules::Act::kKeep:
			it->second.tries.Sits(now);
			if (held->how == How::kFixed) {
				Follow(a_standIn, bird);  // whatever its AI had for it since
				KeepCell(a_standIn, bird);
			}
			Show(a_standIn, held->settled);
			return true;
		case RideRules::Act::kSeat:
			{
				auto& entry = it->second;
				entry.tries.Tried(now);
				Show(a_standIn, false);
				const auto how = Sit(a_standIn, bird, seat, RideRules::AskEngine(seat, entry.ride.seat, a_inArmor), true, true);  // drawn once it is on the seat (RideRules::Settle)
				Say(a_player, entry, std::format("rides in {:08X} ({}): stand-in {:08X} is {}", bird->GetFormID(), RideRules::NameOf(picked.bird), who.id, HowText(how)));
				return true;
			}
		case RideRules::Act::kHide:
			Show(a_standIn, false);
			Say(a_player, it->second, !facts.bird ? "rides a bird we have none of: not drawn" : !facts.ready ? "rides: its stand-in is not ready" : RideRules::WaitsForArmor(facts) ? "rides: its stand-in gets into its power armor first" : facts.lost > 0 ? "rides: its stand-in came off its seat, not drawn" : !facts.seat ? "rides a bird with no seat free: not drawn" : "rides, and no seat took its stand-in: not drawn");
			return true;
		case RideRules::Act::kFollow:
			Show(a_standIn, true);
			break;
		}
		return false;
	}

	std::optional<RE::NiPoint3> SpotInAnother(std::uint32_t a_player, const RE::NiPoint3& a_spot)
	{
		const auto it = friends.find(a_player);
		if (it == friends.end()) {
			return std::nullopt;
		}
		it->second.at = a_spot;
		const auto [actor, bird] = PickBird(a_player, it->second);
		return actor && (bird.ourRide || bird.flight) ? std::optional{ actor->data.location } : std::nullopt;
	}

	std::optional<SeatPlace> SeatOf(const RE::Actor* a_standIn)
	{
		const auto entry = a_standIn ? book.Find(WhoIs(a_standIn)) : nullptr;
		const auto bird = entry ? SaveGuard::LookUp<RE::Actor>(entry->bird.id) : nullptr;
		if (!bird || WhoIs(bird) != entry->bird) {
			return std::nullopt;
		}
		const auto node = SeatNode(bird, entry->seat);
		return SeatPlace{ .bird = entry->bird.id, .at = node ? node->world.translate : bird->data.location };
	}

	bool Hidden(const RE::Actor* a_standIn) { return book.Hidden(WhoIs(a_standIn)); }

	void LetGo(RE::Actor* a_standIn)
	{
		if (a_standIn) {
			Out(a_standIn);
			book.Show(WhoIs(a_standIn));
		}
	}

	bool LeaveForArmor(RE::Actor* a_standIn)
	{
		if (!Out(a_standIn, true)) {
			return false;
		}
		for (auto& entry : friends | std::views::values) {
			if (entry.armorWait.standIn == WhoIs(a_standIn)) {
				entry.armorWait.Restart();
			}
		}
		return true;
	}

	bool Holds(const RE::Actor* a_bird)
	{
		return a_bird && book.Holds(WhoIs(a_bird));
	}

	bool OurRideStandsFor(std::uint32_t a_spawnId)
	{
		return a_spawnId != 0 && ownVehicle != 0 && std::ranges::any_of(friends, [&](const auto& a_entry) {
			const auto& ride = a_entry.second.ride;
			if (ride.vehicle != a_spawnId || !OurPlayerRides(AliasActor(ride.quest, ride.alias))) {
				return false;
			}
			return QuestSync::SharesHere(RE::TESForm::GetFormByID<RE::TESQuest>(ride.quest));
		});
	}

	void Reset()
	{
		friends.clear();
		lastRides.clear();
		book.Clear();
		outgoing.clear();
		told.reset();
		ownVehicle = 0;
		const std::lock_guard l{ leavingLock };
		leaving.reset();
	}

	std::string Describe()
	{
		std::string out = std::format("rides: ours={:08X} friends={}", ownVehicle, friends.size());
		for (const auto& [player, entry] : friends) {
			out += std::format(" [player {} vehicle={:08X} quest={:08X}/{} seat={} tries={} '{}']", player, entry.ride.vehicle, entry.ride.quest, entry.ride.alias, static_cast<int>(entry.ride.seat), entry.tries.count, entry.said);
		}
		for (const auto& [id, entry] : book.Riders()) {
			out += std::format(" [{:08X} in {:08X} {} {} frames={} mean={:.2f} worst={:.1f} off={} step={:.1f}]", id, entry.bird.id, RideRules::InfoOf(entry.seat)->node, HowText(entry.how), entry.gap.frames, entry.gap.Mean(),
				entry.gap.worst, entry.gap.off, entry.longest);
		}
		return out;
	}

	std::string DescribeRider(RE::Actor* a_rider, bool a_reset)
	{
		auto       ride = RideOf(a_rider);
		const auto in = OccupiedBy(a_rider);
		const auto root = a_rider->Get3D();
		const auto cell = a_rider->GetParentCell();
		auto       out = std::format("rider {:08X} sit={} interacting={} in={:08X} interaction={} attached={} seat={:08X} cell={:08X} ref=({:.0f},{:.0f},{:.0f}) 3d=({:.0f},{:.0f},{:.0f})", a_rider->GetFormID(), static_cast<int>(a_rider->DoGetSitSleepState()),
				  static_cast<int>(a_rider->interactingState), in ? in->GetFormID() : 0, ride != nullptr, ride ? ride->attached : 0, ride && ride->seat ? ride->seat->GetFormID() : 0, cell ? cell->GetFormID() : 0, a_rider->data.location.x,
				  a_rider->data.location.y, a_rider->data.location.z, root ? root->world.translate.x : 0.0f, root ? root->world.translate.y : 0.0f, root ? root->world.translate.z : 0.0f);
		Release(ride);
		if (const auto rider = book.Find(WhoIs(a_rider))) {
			auto& entry = *rider;
			out += std::format(" how={} frames={} mean={:.2f} worst={:.1f} off={} step={:.1f}", entry.how == How::kEngine ? "engine" : "fixed", entry.gap.frames, entry.gap.Mean(), entry.gap.worst, entry.gap.off, entry.longest);
			if (a_reset) {
				entry.gap = {};
				entry.longest = 0.0f;
			}
		}
		return out;
	}

	std::string Dev(RE::Actor* a_rider, RE::Actor* a_bird, std::string_view a_seat, std::string_view a_way)
	{
		if (a_seat == "out") {
			Out(a_rider);
			return DescribeRider(a_rider, false);
		}
		if (!a_bird || !IsMount(a_bird)) {
			return "error: that is no actor with passenger seats";
		}
		const auto info = std::ranges::find_if(RideRules::SEATS, [&](const auto& a_info) {
			const auto name = a_info.node.substr(std::string_view{ "p-Attach" }.size());
			return std::ranges::equal(name, a_seat, [](char a_a, char a_b) { return std::tolower(static_cast<unsigned char>(a_a)) == std::tolower(static_cast<unsigned char>(a_b)); });
		});
		if (info == RideRules::SEATS.end()) {
			return "error: seats are gunner, pilot, copilot, passenger, slot1, slot2";
		}
		Out(a_rider);
		const bool free = SeatFree(a_rider, a_bird, info->seat);
		const auto how = Sit(a_rider, a_bird, info->seat, a_way != "fixed", a_way != "engine", false);
		return std::format("{} (seat was {}): {}", HowText(how), free ? "free" : "taken", DescribeRider(a_rider, false));
	}
}
