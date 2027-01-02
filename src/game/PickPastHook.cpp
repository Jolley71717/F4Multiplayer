#include "game/PickPastHook.h"

#include "MainThread.h"
#include "game/HookChain.h"
#include "game/OpenMenus.h"
#include "game/PickPast.h"
#include "game/RemotePlayers.h"
#include "game/Rides.h"
#include "game/VehicleModels.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <vector>

// How the picker goes about it (+994B80), read in 1.11.240: the player's update (+D70BE0) calls it once a frame with the
// camera's place and direction. That update is a job of the frame's job list ("AutoAim_PickRef", +BD5980), so it runs on
// whichever thread takes it and mostly not on the main one: the hooks here read nothing of ours but Words. It casts as far as the game lets a press reach, sorts what was met by distance and goes through it. An
// actor is asked about first (+997330), and one that doesn't count is passed over as if it weren't there, for the fuzzy look
// around the crosshair too. The reach is set anew on each run and the result goes out at one place (+994570), so a second
// run changes nothing but that result.
namespace PickPast
{
	namespace
	{
		// What the picker stores: the handle of what is picked, three more, two pointers it found them by and a number. Plain
		// values to us: copied within the one call, the first handle alone read. And the spot it was met at.
		struct Result
		{
			alignas(8) std::array<std::byte, 0x24> picked{};
			std::array<float, 3>                   at{};
		};

		using PickFn = void (*)(void*, void*, const float*, const float*, std::uint32_t);
		using CountsFn = bool (*)(void*, RE::Actor*);
		using StoreFn = void (*)(void*, const void*, const float*);
		PickFn   originalPick = nullptr;
		CountsFn originalCounts = nullptr;
		StoreFn  originalStore = nullptr;

		constexpr std::size_t CALL_STUB = 14;  // what a write_call<5> takes of the trampoline

		// The look under way on this thread, in the frame of PickHook that runs it.
		thread_local Look<Result>* looking = nullptr;

		std::atomic<bool>          installed{ false };
		std::atomic<bool>          on{ true };
		std::atomic<bool>          told{ false };    // the session's first look past a friend is logged
		std::atomic<std::uint32_t> looks{ 0 };       // second runs
		std::atomic<std::uint32_t> wentPast{ 0 };    // ...whose result took the friend's place
		std::atomic<std::uint32_t> slowest{ 0 };     // ...and the longest of them, in microseconds

		Words words;

		// Why there was no second run, for the dev channel: picks with friends about, those on another thread than the main
		// one, those that ended on nothing and on no actor, and the words on the actors they ended on.
		std::atomic<std::uint32_t>                                                  picks{ 0 };
		std::atomic<std::uint32_t>                                                  onOtherThreads{ 0 };
		std::atomic<std::uint32_t>                                                  onNothing{ 0 };
		std::atomic<std::uint32_t>                                                  onNoActor{ 0 };
		std::array<std::atomic<std::uint32_t>, static_cast<std::size_t>(Word::kCount)> said{};

		void Count(std::atomic<std::uint32_t>& a_count) { a_count.fetch_add(1, std::memory_order_relaxed); }

		[[nodiscard]] std::uint32_t Said(Word a_word) { return said[static_cast<std::size_t>(a_word)].load(std::memory_order_relaxed); }

		// Whether the pick, which ended on a_first, is run again. Any thread.
		bool LooksPast(const RE::TESObjectREFR* a_first)
		{
			if (!a_first) {
				Count(onNothing);
				return false;
			}
			if (!a_first->Is(RE::ENUM_FORM_ID::kACHR)) {
				Count(onNoActor);
				return false;
			}
			const auto word = words.On(a_first->GetFormID());
			Count(said[static_cast<std::size_t>(word)]);
			return word == Word::kPast;
		}

		RE::NiPointer<RE::TESObjectREFR> PickedOf(const Result& a_result)
		{
			RE::ObjectRefHandle handle;
			static_assert(sizeof(handle) == sizeof(std::uint32_t));
			std::memcpy(&handle, a_result.picked.data(), sizeof(handle));
			return handle.get();
		}

		Found FoundIn(RE::TESObjectREFR* a_ref)
		{
			const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
			if (!base) {
				return {};
			}
			Found found{ .something = true };
			if (const auto actor = a_ref->As<RE::Actor>()) {
				found.actor = true;
				found.dead = actor->IsDead(false);
				return found;
			}
			using enum RE::ENUM_FORM_ID;
			switch (base->GetFormType()) {
			case kCONT:
				found.container = true;
				break;
			case kDOOR:
				found.door = true;
				break;
			case kFURN:
				found.workbench = static_cast<RE::TESFurniture*>(base)->wbData.type != RE::WorkbenchData::Type::kNone;
				break;
			case kWEAP:
			case kARMO:
			case kAMMO:
			case kALCH:
			case kMISC:
			case kBOOK:
			case kKEYM:
			case kNOTE:
			case kINGR:
				found.item = true;
				break;
			default:
				break;
			}
			return found;
		}

		void StoreHook(void* a_caster, const void* a_picked, const float* a_at)
		{
			if (!looking) {
				originalStore(a_caster, a_picked, a_at);
				return;
			}
			Result result;
			std::memcpy(result.picked.data(), a_picked, result.picked.size());
			std::memcpy(result.at.data(), a_at, sizeof(result.at));
			looking->Keep(result);
		}

		bool CountsHook(void* a_caster, RE::Actor* a_actor)
		{
			return !(looking && looking->LooksBehind() && a_actor && words.On(a_actor->GetFormID()) == Word::kPast) && originalCounts(a_caster, a_actor);
		}

		void PickHook(void* a_caster, void* a_world, const float* a_from, const float* a_direction, std::uint32_t a_group)
		{
			if (!on.load(std::memory_order_relaxed) || !words.Any()) {
				originalPick(a_caster, a_world, a_from, a_direction, a_group);
				return;
			}
			Count(picks);
			if (!MainThread::IsMain()) {
				Count(onOtherThreads);
			}
			Look<Result> look;
			looking = &look;
			originalPick(a_caster, a_world, a_from, a_direction, a_group);
			bool       wins = false;
			const auto first = look.Front() ? PickedOf(*look.Front()) : nullptr;
			if (LooksPast(first.get())) {
				const auto start = std::chrono::steady_clock::now();
				look.LookBehind();
				originalPick(a_caster, a_world, a_from, a_direction, a_group);
				Count(looks);
				const auto behind = look.Behind() ? PickedOf(*look.Behind()) : nullptr;
				wins = Wins(FoundIn(behind.get()));
				if (wins) {
					Count(wentPast);
					if (!told.exchange(true)) {
						REX::INFO("PickPast: the crosshair goes past friend's stand-in {:08X} to {:08X} behind it (the first time in this session)", first->GetFormID(),
							behind->GetFormID());
					}
				}
				// (One pick at a time: the game has one such job a frame.)
				const auto took = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
				if (took > slowest.load(std::memory_order_relaxed)) {
					slowest.store(took, std::memory_order_relaxed);
				}
			}
			looking = nullptr;
			if (const auto& chosen = look.Choose(wins)) {
				originalStore(a_caster, chosen->picked.data(), chosen->at.data());
			}
		}
	}

	bool Install()
	{
		if (installed) {
			return true;
		}
		const REL::ID picker{ PICKER };
		const REL::ID counts{ COUNTS };
		const REL::ID store{ STORE };
		auto&         trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < 3 * CALL_STUB) {
			REX::WARN("PickPast: no room for the hooks ({} bytes free); E on a friend goes past them to a door alone", trampoline.free_size());
			return false;
		}
		const auto pickSite = HookChain::Site(PLAYER_UPDATE, PICK_CALL, picker.address());
		const auto storeSite = HookChain::Site(PICKER, STORE_CALL, store.address());
		const auto pick = HookChain::AtCall(pickSite, picker.address());
		const auto stores = HookChain::AtCall(storeSite, store.address());
		std::array<std::uintptr_t, COUNTS_CALLS.size()>   countSites{};
		std::array<HookChain::Found, COUNTS_CALLS.size()> asks{};
		for (std::size_t i = 0; i < countSites.size(); ++i) {
			countSites[i] = HookChain::Site(PICKER, COUNTS_CALLS[i], counts.address());
			asks[i] = HookChain::AtCall(countSites[i], counts.address());
		}
		// All or none: a second run whose question or whose result isn't ours would only show the friend twice.
		if (!pick.Chains() || !stores.Chains() || !HookChain::Common(asks)) {
			REX::WARN("PickPast: the crosshair's picker isn't called where 1.11.240 calls it (another plugin's patch?); left as it is, so E on a friend goes past them to a door alone");
			return false;
		}
		HookChain::Note(pick, "PickPast: the crosshair's picker");
		HookChain::Note(stores, "PickPast: the picker's result");
		for (const auto& one : asks) {
			HookChain::Note(one, "PickPast: whether an actor counts to the picker");
		}
		originalPick = reinterpret_cast<PickFn>(pick.target);
		originalStore = reinterpret_cast<StoreFn>(stores.target);
		originalCounts = reinterpret_cast<CountsFn>(asks[0].target);
		// The picker's own call last: until it is ours no look is under way, and the other two do as the game's.
		trampoline.write_call<5>(storeSite, &StoreHook);
		for (const auto site : countSites) {
			trampoline.write_call<5>(site, &CountsHook);
		}
		trampoline.write_call<5>(pickSite, &PickHook);
		installed = true;
		REX::INFO("PickPast: the crosshair goes past a friend to a container, an item, a workbench, a door or a body behind them");
		return true;
	}

	void Frame()
	{
		MainThread::Assert("PickPast: the words on the friends");
		if (!installed) {
			return;
		}
		static std::vector<Words::Entry> entries;
		entries.clear();
		if (RemotePlayers::Any()) {
			const auto vats = RE::VATS::GetSingleton();
			const bool weRide = Rides::WeRide();
			const bool building = OpenMenus::Open(OpenMenus::Menu::kWorkshop);
			const bool targeting = OpenMenus::Open(OpenMenus::Menu::kVats) || (vats && vats->mode.any(RE::VATS::VATS_MODE_ENUM::kPlayback));
			RemotePlayers::EachStandIn([&](std::uint32_t a_id, RE::Actor& a_actor) {
				const auto figure = a_actor.GetFormID();
				entries.push_back({ figure, WordOn(Friend{
											   .standIn = true,
											   .downed = !RemotePlayers::Up(a_id),
											   .rides = weRide || Rides::FriendRides(a_id) || VehicleModels::SitsInOne(figure),
											   .building = building,
											   .targeting = targeting,
										   }) });
			});
		}
		words.Set(entries);
	}

	void Reset()
	{
		told = false;
		words.Set({});
	}

	void SetOn(bool a_on)
	{
		on = a_on;
	}

	std::string Describe()
	{
		return std::format("pickPast={} pickLooks={} pickWentPast={} (picks={} offMain={} onNothing={} onNoActor={} noFriend={} downed={} rides={} building={} vats={} slowest={}us)",
			!installed ? "none" : on ? "on" : "off", looks.load(), wentPast.load(), picks.load(), onOtherThreads.load(), onNothing.load(), onNoActor.load(), Said(Word::kNoFriend),
			Said(Word::kDowned), Said(Word::kRides), Said(Word::kBuilding), Said(Word::kTargeting), slowest.load());
	}
}
