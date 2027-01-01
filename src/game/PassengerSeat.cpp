#include "game/PassengerSeat.h"

#include "Text.h"
#include "game/ActivateWatch.h"
#include "game/AutoSave.h"
#include "game/Downed.h"
#include "game/EngineRefs.h"
#include "game/GameStop.h"
#include "game/HookChain.h"
#include "game/Hud.h"
#include "game/RemotePlayers.h"
#include "game/SafeSpots.h"
#include "game/SaveGuard.h"
#include "game/StandInSeat.h"
#include "game/VehicleModels.h"
#include "game/VehicleSeats.h"
#include "net/Session.h"

#include <atomic>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <numbers>
#include <sstream>

namespace PassengerSeat
{
	namespace
	{
		using Clock = VehicleSeats::Clock;
		using VehicleSeats::Ride;
		using ButtonFn = void(RE::BSInputEventUser*, const RE::ButtonEvent*);

		constexpr std::uint32_t CHAIR = 0x00032575;            // NPCInvChairSit: a chair whose model is Markers\InvisibleGeneric01.nif
		constexpr std::size_t   BUTTON_SLOT = 8;               // BSInputEventUser::OnButtonEvent
		constexpr REL::ID       ACTIVATE_BUTTON{ 2234876 };    // ActivateHandler's, +DDF390
		constexpr float         CELL = 4096.0f;
		constexpr float         DROP = 8.0f;                   // units over the vehicle's underside they are let go of
		constexpr std::uintmax_t BIGGEST_FILE = 4u << 20;
		// Where the hips of who sits in the chair are from where they are put (the game's Chair\Neutral\PoseA, measured in 1.11.240).
		constexpr VehicleSeats::Vec CHAIR_HIPS{ 0.0f, 0.0f, 36.0f };

		// What they are in.
		struct Seated
		{
			std::uint32_t        driver = 0;
			std::uint32_t        base = 0;
			VehicleSeats::Seat   seat;
			VehicleRules::Pose   vehicle;  // where it was last
			float                heading = 0.0f;
			bool                 sent = false;  // to the chair
			std::uint32_t        handed = 0;
			VehicleRules::Shift  shift;  // the chair's from the seat, so that our hips are where a passenger's belong
			float                apart = 0.0f;  // the most they were from the seat as a frame began
		};

		// How fast a shown vehicle goes, from where it was.
		struct Seen
		{
			VehicleSeats::Vec at{};
			Clock::time_point when{};
			float             speed = 0.0f;
			bool              fresh = true;
		};

		// Where a driver's hips were over their seat, once they rested there: as told, and as one in a chair would have them.
		struct Driven
		{
			VehicleRules::Hips told;
			VehicleRules::Hips guessed;
		};

		ButtonFn*                                                 original = nullptr;
		std::map<std::uint32_t, VehicleSeats::Kind>               kinds;  // by base
		std::map<std::uint32_t, Driven>                           driven;  // by base
		bool                                                      read = false;
		std::map<std::uint32_t, Seen>                             seen;   // by driver
		Ride                                                      ride;
		Seated                                                    now;
		RE::ObjectRefHandle                                       chair;
		std::atomic<bool>                                         pressed{ false };   // for the next Frame
		std::atomic<bool>                                         offered{ false };   // the button would take a seat, as the last Frame found
		bool                                                      swallows = false;   // the press under way is ours to its release
		bool                                                      hinted = false;     // told of the seats in this session
		bool                                                      toldNoSave = false;  // ... and that no save is made in one
		std::atomic<bool>                                         holds{ false };

		RE::PlayerCharacter* Us() { return RE::PlayerCharacter::GetSingleton(); }

		// The mod's own lists, once: what is there is there from the game's start.
		void ReadLists()
		{
			if (std::exchange(read, true)) {
				return;
			}
			const auto      handler = RE::TESDataHandler::GetSingleton();
			std::error_code error;
			std::size_t     files = 0;
			for (std::filesystem::directory_iterator it{ "Data/F4SE/Plugins/B21_Vehicles", error }, end; handler && !error && it != end; it.increment(error)) {
				std::error_code bad;
				if (it->path().extension() != ".json" || !it->is_regular_file(bad) || it->file_size(bad) > BIGGEST_FILE || bad) {
					continue;
				}
				std::ifstream     in{ it->path(), std::ios::binary };
				std::stringstream text;
				text << in.rdbuf();
				++files;
				for (auto& kind : VehicleSeats::Read(text.view())) {
					if (const auto base = handler->LookupFormID(kind.form, kind.plugin)) {
						kinds[base] = std::move(kind);
					}
				}
			}
			if (files > 0) {
				REX::INFO("PassengerSeat: {} vehicles of {} files have seats for passengers", kinds.size(), files);
			}
		}

		const std::vector<VehicleSeats::Seat>* SeatsOf(std::uint32_t a_base)
		{
			ReadLists();
			const auto it = kinds.find(a_base);
			return it != kinds.end() ? &it->second.seats : nullptr;
		}

		VehicleSeats::Vec PlaceOf(const RE::TESObjectREFR& a_ref)
		{
			const auto& at = a_ref.data.location;
			return { at.x, at.y, at.z };
		}

		// Where those are who may have a seat of it: the friends who told so, and whoever of the game's is that near one. Not the friends'
		// stand-ins: who drives sits nearer to a motorcycle's second seat than a companion in it may be.
		std::vector<VehicleSeats::Vec> Taken(std::uint32_t a_driver, const VehicleRules::Pose& a_vehicle)
		{
			std::vector<VehicleSeats::Vec> out;
			for (const auto& other : RemotePlayers::Passengers()) {
				if (other.ride.driver == a_driver) {
					out.push_back(VehicleRide::At(a_vehicle, other.ride.at));
				}
			}
			const auto lists = RE::ProcessLists::GetSingleton();
			if (!lists) {
				return out;
			}
			for (const auto& handle : lists->highActorHandles) {
				const auto actor = handle.get();
				if (actor && actor.get() != Us() && RemotePlayers::PlayerIdFor(actor->GetFormID()) == 0 && !actor->IsDead(false) && !actor->IsDeleted() && !actor->IsDisabled()) {
					out.push_back(PlaceOf(*actor));
				}
			}
			return out;
		}

		// What they look at, when that comes before a seat. Who sits in a friend's vehicle doesn't: seen through its window, the driver took
		// the button (Give something).
		bool LooksAtSomething()
		{
			const auto target = ActivateWatch::CrosshairTarget().value_or(RE::NiPointer<RE::TESObjectREFR>{});
			return target && !VehicleModels::SitsInOne(target->GetFormID());
		}

		struct Choice
		{
			std::uint32_t      driver = 0;
			std::uint32_t      base = 0;
			VehicleRules::Pose vehicle;
			VehicleSeats::Seat seat;
		};

		// The seat the button would take now.
		std::optional<Choice> Choose(RE::PlayerCharacter& a_us)
		{
			std::optional<Choice> best;
			float                 bestAway = 0.0f;
			const auto            from = PlaceOf(a_us);
			VehicleModels::EachShown([&](std::uint32_t a_driver, std::uint32_t a_base, const VehicleRules::Pose& a_pose) {
				const auto seats = SeatsOf(a_base);
				const auto it = seen.find(a_driver);
				if (!seats || it == seen.end() || it->second.fresh || it->second.speed > VehicleSeats::SLOW || VehicleRide::Apart(a_pose.position, from) > 2048.0f) {
					return;
				}
				const auto taken = Taken(a_driver, a_pose);
				const auto seat = VehicleSeats::Nearest(*seats, a_pose, from, taken);
				const auto away = seat ? VehicleRide::Apart(VehicleRide::At(a_pose, seat->at), from) : 0.0f;
				if (seat && (!best || away < bestAway)) {
					best = Choice{ a_driver, a_base, a_pose, *seat };
					bestAway = away;
				}
			});
			return best;
		}

		// The game gets a sitting player up as soon as they move (PlayerCharacter's update +D58F50, ID 2232920, by the move input), which
		// would throw them out at full speed: no moving while in the seat. The button is the way out.
		void HoldStill(bool a_hold)
		{
			static bool                                        held = false;
			static RE::BSTSmartPointer<RE::BSInputEnableLayer> layer;
			if (held == a_hold) {
				return;
			}
			const auto manager = RE::BSInputEnableManager::GetSingleton();
			if (!manager || (!layer && !manager->AllocateNewLayer(layer, "F4Multiplayer passenger")) || !layer) {
				return;
			}
			using User = RE::UserEvents::USER_EVENT_FLAG;
			constexpr auto user = static_cast<User>(std::to_underlying(User::kMovement) | std::to_underlying(User::kJumping) | std::to_underlying(User::kSneaking));
			manager->EnableUserEvent(layer->layerID, user, !a_hold, RE::UserEvents::SENDER_ID::kScript);
			held = a_hold;
		}

		// On their own feet, with nothing else that has them.
		bool Free(RE::PlayerCharacter& a_us)
		{
			return !a_us.IsDead(false) && !Downed::IsDown() && !Downed::HoldsSaves() && a_us.Get3D(false) && a_us.GetParentCell() && a_us.DoGetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal &&
			       std::to_underlying(static_cast<const RE::ActorState&>(a_us).interactingState) == 0 && !Hud::LoadingScreenUp();
		}

		bool Begin(const Choice& a_choice)
		{
			const auto us = Us();
			const auto cell = us ? us->GetParentCell() : nullptr;
			const auto form = RE::TESForm::GetFormByID<RE::TESFurniture>(CHAIR);
			if (!cell || !form) {
				return false;
			}
			const auto at = VehicleRide::At(a_choice.vehicle, a_choice.seat.at);
			now = { .driver = a_choice.driver, .base = a_choice.base, .seat = a_choice.seat, .vehicle = a_choice.vehicle, .heading = VehicleSeats::HeadingIn(a_choice.vehicle, a_choice.seat.facing) };
			RE::NEW_REFR_DATA data;
			data.location = { at[0], at[1], at[2] };
			data.direction = { 0.0f, 0.0f, now.heading };
			data.object = form;
			data.interior = cell->IsInterior() ? cell : nullptr;
			data.world = cell->IsInterior() ? nullptr : cell->worldSpace;
			data.clearStillLoadingFlag = true;
			chair = EngineRefs::CreateReferenceAtLocation(data);
			const auto made = chair.get();
			if (!made) {
				REX::WARN("PassengerSeat: no chair was made");
				return false;
			}
			SaveGuard::Track(made.get());
			holds.store(true, std::memory_order_release);
			ride.Begin(Clock::now());
			HoldStill(true);
			us->SetHeading(now.heading);
			REX::INFO("PassengerSeat: our player takes seat {} of player {}'s vehicle {:08X}, chair {:08X}", now.seat.index, now.driver, now.base, made->GetFormID());
			return true;
		}

		void ChairGone()
		{
			if (const auto ref = chair.get()) {
				SaveGuard::ExcludeOurs(ref.get());
				ref->Disable();
				ref->SetDelete(true);
			}
			chair = {};
		}

		// The exterior cell it is in now takes it, or it goes with the one it was made in as that unloads
		// (TESObjectREFR::MoveRefToNewSpace +514F80, 2201149, as workshop mode's drop does). Only the cell our player is in, which is
		// attached: another would take the chair's 3D.
		void IntoItsCell(RE::TESObjectREFR& a_ref, RE::PlayerCharacter& a_us)
		{
			const auto from = a_ref.GetParentCell();
			const auto to = a_us.GetParentCell();
			if (!from || !to || from == to || from->IsInterior() || to->IsInterior() || !to->IsAttached() || from->worldSpace != to->worldSpace) {
				return;
			}
			const auto grid = [](float a_at) { return static_cast<int>(std::floor(a_at / CELL)); };
			const auto data = to->GetCoordinates();
			if (!data || data->cellX != grid(a_ref.data.location.x) || data->cellY != grid(a_ref.data.location.y)) {
				return;  // ours hasn't changed yet
			}
			const RE::NiPointer<RE::TESObjectREFR> held{ &a_ref };
			a_ref.MoveRefToNewSpace(nullptr, from->worldSpace);
			++now.handed;
		}

		// Chair and player where the seat is.
		void Carry(RE::PlayerCharacter& a_us)
		{
			const auto ref = chair.get();
			if (!ref) {
				return;
			}
			const auto by = VehicleRules::Turned(now.shift.Frame(HipsIn(now.base), CHAIR_HIPS, Clock::now(), VehicleRules::RIDER_UP_MOST), now.seat.facing);
			const auto at = VehicleRide::At(now.vehicle, { now.seat.at[0] + by[0], now.seat.at[1] + by[1], now.seat.at[2] + by[2] });
			if (now.sent) {
				now.apart = (std::max)(now.apart, VehicleRide::Apart(PlaceOf(a_us), PlaceOf(*ref)));
			}
			const float heading = VehicleSeats::HeadingIn(now.vehicle, now.seat.facing);
			const float turned = std::remainder(heading - now.heading, 2.0f * std::numbers::pi_v<float>);
			now.heading = heading;
			ref->SetLocationOnReference({ at[0], at[1], at[2] });
			ref->SetAngleOnReference({ 0.0f, 0.0f, heading });
			ref->Update3DPosition(true);
			a_us.SetPosition({ at[0], at[1], at[2] }, true);
			a_us.SetHeading(a_us.data.angle.z + turned);  // (only by what the vehicle turned: where they look is theirs)
			IntoItsCell(*ref, a_us);
			if (!now.sent && ref->Get3D()) {
				now.sent = ref->ActivateRef(&a_us, nullptr, 1, false, false, false);
			}
		}

		// Beside the vehicle, where the way there is free; else on top of it.
		void PutOut(RE::PlayerCharacter& a_us)
		{
			const auto box = VehicleModels::BoxOf(now.base);
			if (!box) {
				return;
			}
			VehicleSeats::Vec to = VehicleRide::At(now.vehicle, { now.seat.at[0], now.seat.at[1], box->high[2] + DROP });
			for (auto way : VehicleSeats::WaysOut(*box, now.seat.at)) {
				way[2] += DROP;
				const auto at = VehicleRide::At(now.vehicle, way);
				if (SafeSpots::WayTo(&a_us, { at[0], at[1], at[2] })) {
					to = at;
					break;
				}
			}
			a_us.SetPosition({ to[0], to[1], to[2] }, true);
		}

		void Over(std::string_view a_why)
		{
			REX::INFO("PassengerSeat: our player is out of player {}'s vehicle ({}): at most {:.1f} from the chair, which went through {} cells", now.driver, a_why, now.apart, now.handed);
			HoldStill(false);
			ride.Forget();
			now = {};
			pressed = false;
			offered = false;
			holds.store(false, std::memory_order_release);
		}

		// The press is ours. True: the game doesn't hear of it. The button comes on another thread than Frame (seen in the logs), so it
		// only leaves word for the next one.
		bool Press()
		{
			if (GameStop::MenuMode().value_or(1) != 0 || (!holds.load(std::memory_order_acquire) && !offered)) {
				return false;
			}
			pressed = true;
			return true;
		}

		// On their feet: whether the button would take a seat now, and taking it. What they look at comes first.
		void Offer(RE::PlayerCharacter& a_us, Clock::time_point a_now)
		{
			static Clock::time_point next{};
			static bool              seat = false;
			const bool may = !seen.empty() && AutoSave::Gated() && Session::LocalId() != 0 && Free(a_us) && !LooksAtSomething();
			if (pressed.exchange(false)) {
				const auto choice = may ? Choose(a_us) : std::nullopt;
				if (choice && Begin(*choice)) {
					offered = false;
					return;
				}
			}
			if (may && a_now >= next) {
				next = a_now + std::chrono::milliseconds(100);
				seat = Choose(a_us).has_value();
			}
			offered = may && seat;
		}

		void OnButton(RE::BSInputEventUser* a_this, const RE::ButtonEvent* a_event)
		{
			if (a_event) {
				const bool down = a_event->value != 0.0f;
				if (down && a_event->heldDownSecs == 0.0f) {
					swallows = Press();
				}
				if (swallows) {
					swallows = down;  // to its release, which is ours too
					return;
				}
			}
			original(a_this, a_event);
		}

		void Watch(Clock::time_point a_now)
		{
			static std::vector<std::uint32_t> here;
			here.clear();
			VehicleModels::EachShown([&](std::uint32_t a_driver, std::uint32_t, const VehicleRules::Pose& a_pose) {
				here.push_back(a_driver);
				const auto [it, fresh] = seen.try_emplace(a_driver);
				auto& was = it->second;
				const float seconds = std::chrono::duration<float>(a_now - was.when).count();
				if (fresh) {
					was = { .at = a_pose.position, .when = a_now };
				} else if (seconds >= 0.1f) {
					was = { .at = a_pose.position, .when = a_now, .speed = VehicleRide::Apart(was.at, a_pose.position) / seconds, .fresh = false };
				}
			});
			std::erase_if(seen, [](const auto& a_entry) { return std::ranges::find(here, a_entry.first) == here.end(); });
		}

		// Once a session, the first time they stand by a seat they could take.
		void Hint(Clock::time_point a_now)
		{
			static Clock::time_point next{};
			if (hinted || seen.empty() || a_now < next) {
				return;
			}
			next = a_now + std::chrono::milliseconds(500);
			const auto us = Us();
			if (us && original && AutoSave::Gated() && Free(*us) && Choose(*us)) {
				hinted = true;
				Hud::Notify(Text::Get("vehicle.seat_hint"));
			}
		}
	}

	bool Install()
	{
		if (original) {
			return true;
		}
		const auto slot = RE::VTABLE::ActivateHandler[0].address() + sizeof(std::uintptr_t) * BUTTON_SLOT;
		const auto held = *reinterpret_cast<const std::uintptr_t*>(slot);
		if (!HookChain::Note(HookChain::AtSlot(held, ACTIVATE_BUTTON.address()), "PassengerSeat: the use button")) {
			REX::WARN("PassengerSeat: the use button's slot is not 1.11.240's (another plugin's patch?); no seats in friends' vehicles");
			return false;
		}
		original = reinterpret_cast<ButtonFn*>(held);
		REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&OnButton));
		REX::INFO("PassengerSeat: the use button takes a seat in a friend's vehicle");
		return true;
	}

	bool Offers()
	{
		return offered || HoldsSaves();
	}

	void Frame()
	{
		const auto at = Clock::now();
		const auto us = Us();
		if (!us) {
			return;
		}
		Watch(at);
		if (!ride.Busy()) {
			Offer(*us, at);
			Hint(at);
			return;
		}
		bool there = false;
		VehicleModels::EachShown([&](std::uint32_t a_driver, std::uint32_t a_base, const VehicleRules::Pose& a_pose) {
			if (a_driver == now.driver && a_base == now.base) {
				now.vehicle = a_pose;
				there = true;
			}
		});
		const auto process = us->currentProcess ? us->currentProcess->middleHigh : nullptr;
		const auto in = process ? process->occupiedFurniture.get() : nullptr;
		const auto ref = chair.get();
		bool       clash = false;  // two took the same seat at once: the lower number keeps it
		for (const auto& other : RemotePlayers::Passengers()) {
			clash = clash || (other.ride.driver == now.driver && other.ride.seat == now.seat.index + 1 && other.id < Session::LocalId());
		}
		const bool inChair = ref && in == ref && StandInSeat::InFurniture(static_cast<std::int32_t>(us->DoGetSitSleepState()));
		const Ride::Facts facts{ .there = there,
			.able = ref && !clash && !us->IsDead(false) && !Downed::IsDown() && us->GetParentCell() && !Hud::LoadingScreenUp(),
			.inChair = inChair,
			.inAny = in != nullptr,
			.pressed = pressed.exchange(false),
			.may = true };
		const auto was = ride.Now();
		const auto what = ride.Frame(facts, at);
		if (was == Ride::Phase::kSitting && ride.Now() == Ride::Phase::kRiding) {
			REX::INFO("PassengerSeat: our player sits");
			if (!std::exchange(toldNoSave, true)) {
				Hud::Notify(Text::Get("vehicle.no_save"));  // here, as save and quit would quit without one and nobody would see why
			}
		}
		switch (what) {
		case Ride::Do::kHold:
			Carry(*us);
			break;
		case Ride::Do::kRise:
			Carry(*us);
			if (ref) {
				ref->ActivateRef(us, nullptr, 1, false, false, false);
			}
			break;
		case Ride::Do::kLeave:
			ChairGone();
			if (!us->IsDead(false) && us->GetParentCell() && !Hud::LoadingScreenUp()) {
				PutOut(*us);
			}
			Over(clash ? "a friend has the seat" : !there ? "the vehicle is gone" : "they got out");
			break;
		case Ride::Do::kDrop:
			ChairGone();
			Over("they never sat down");
			break;
		case Ride::Do::kNothing:
			break;
		}
	}

	std::optional<VehicleRide::Vec> HipsIn(std::uint32_t a_base)
	{
		const auto it = driven.find(a_base);
		return it == driven.end() ? std::nullopt : it->second.told.Rest() ? it->second.told.Rest() : it->second.guessed.Rest();
	}

	void DriverSits(std::uint32_t a_base, const VehicleRules::Pose& a_vehicle, const std::optional<VehicleRide::Vec>& a_hips)
	{
		ReadLists();
		const auto it = kinds.find(a_base);
		if (it == kinds.end()) {
			return;
		}
		const bool sits = a_hips && (*a_hips)[2] <= VehicleSeats::STANDS_OVER;  // one who stands at a helm says nothing of a seat
		auto&      known = driven[a_base];
		(sits ? known.told : known.guessed).Look(VehicleSeats::HipsOver(a_vehicle, sits ? *a_hips : CHAIR_HIPS, it->second.driver), Clock::now());
	}

	std::optional<VehicleRide::Vec> DriverHips(std::uint32_t a_base, const VehicleRules::Pose& a_vehicle)
	{
		const auto over = HipsIn(a_base);
		return over ? std::optional{ VehicleSeats::HipsFrom(a_vehicle, *over, kinds.at(a_base).driver) } : std::nullopt;
	}

	std::uint32_t RidesWith()
	{
		return ride.Busy() ? now.driver : 0;
	}

	std::uint32_t Chair()
	{
		const auto ref = chair.get();
		return ref ? ref->GetFormID() : 0;
	}

	std::optional<VehicleRide::Sender::Said> SayRide()
	{
		if (!ride.Busy() || ride.Now() == Ride::Phase::kGettingUp) {
			return std::nullopt;
		}
		return VehicleRide::Sender::Said{ .ride = { .driver = now.driver, .at = now.seat.at, .seat = static_cast<std::uint8_t>(now.seat.index + 1), .facing = now.seat.facing }, .walked = VehicleRide::Vec{} };
	}

	bool HoldsSaves()
	{
		return holds.load(std::memory_order_acquire);
	}

	void BeforeSaveOrLoad()
	{
		if (ride.Busy()) {
			ChairGone();
			Over("a save or a load comes");
		}
		seen.clear();
		pressed = offered = false;
	}

	void Release()
	{
		if (ride.Busy()) {
			ChairGone();
			if (const auto us = Us(); us && us->GetParentCell() && !us->IsDead(false)) {
				PutOut(*us);
			}
			Over("the session ended");
		}
		seen.clear();
		pressed = offered = false;
		hinted = toldNoSave = false;
	}

	std::string Command(std::string_view a_args)
	{
		const auto us = Us();
		if (a_args == "take") {
			const auto choice = us && !ride.Busy() && Free(*us) ? Choose(*us) : std::nullopt;
			return choice && Begin(*choice) ? std::format("vehicleseat: taken {}", now.seat.index) : "vehicleseat: none to take";
		}
		if (a_args == "leave") {
			const bool busy = ride.Busy();
			pressed = busy;
			return busy ? "vehicleseat: getting out" : "vehicleseat: in none";
		}
		if (!us) {
			return "vehicleseat: no player yet";
		}
		const auto  ref = chair.get();
		const auto  choice = us && !ride.Busy() && Free(*us) ? Choose(*us) : std::nullopt;
		std::string shown;
		for (const auto& [driver, was] : seen) {
			shown += std::format(" {}:{:.0f}", driver, was.speed);
		}
		const auto& p = us->data.location;
		const auto& by = now.shift.Now();
		const auto  told = HipsIn(now.base);
		return std::format("vehicleseat: phase={} driver={} seat={} sit={} chair={:08X} apart={:.1f} handed={} holdsSaves={} hooked={} gated={} kinds={} near={} shift=({:.0f},{:.0f},{:.0f}) hips={} at=({:.0f},{:.0f},{:.0f}) vehicles:{}", static_cast<int>(ride.Now()), now.driver, now.seat.index,
			static_cast<int>(us->DoGetSitSleepState()), ref ? ref->GetFormID() : 0, now.apart, now.handed, HoldsSaves(), original != nullptr, AutoSave::Gated(), kinds.size(), choice ? static_cast<int>(choice->seat.index) : -1, by[0], by[1], by[2], told ? std::format("({:.0f},{:.0f},{:.0f})", (*told)[0], (*told)[1], (*told)[2]) : "none", p.x, p.y, p.z, shown);
	}
}
