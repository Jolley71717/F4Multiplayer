#include "game/BenchWatch.h"

#include "MainThread.h"
#include "game/BenchEnter.h"
#include "game/Equipment.h"
#include "game/OpenMenus.h"
#include "game/QuestSync.h"
#include "game/SaveGuard.h"
#include "game/WorkshopSync.h"

#include <array>
#include <atomic>
#include <format>
#include <mutex>

namespace BenchWatch
{
	namespace
	{
		using BenchEnter::Clock;
		using BenchEnter::End;

		// TESFurniture::GetMarkerEnabled(uint) (+44C590) and TESObjectREFR::GetMarkerUser(ActorHandle&, uint, bool ignoreReserved)
		// (+55EA40): what the furniture step (+D34950) and UIUtils::ShowCraftingMenu (+1086F30) read, both with true.
		constexpr REL::ID       GET_MARKER_ENABLED{ 2198041 };
		constexpr REL::ID       GET_MARKER_USER{ 2202566 };
		constexpr std::uint32_t FURNITURE_MARKERS = 22;  // the engine's loops' bound (Workshop::SetFurnitureUsed's, Equipment's)
		constexpr std::uint32_t MAX_OPENED_LOGGED = 40;  // menus that opened: a line each, up to this many a session

		BenchEnter::Watch watch;  // main thread
		std::array<std::uint32_t, static_cast<std::size_t>(End::kNeverIn) + 1> ends{};
		std::string                                                           last = "none";
		std::uint32_t                                                         openedLogged = 0;

		// The crafting bench's furniture, or null: a FURN whose workbench type is one with a menu.
		const RE::TESFurniture* BenchBase(const RE::TESObjectREFR* a_ref)
		{
			const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
			if (!base || base->GetFormType() != RE::ENUM_FORM_ID::kFURN) {
				return nullptr;
			}
			const auto furniture = static_cast<const RE::TESFurniture*>(base);
			return furniture->wbData.type != RE::WorkbenchData::Type::kNone ? furniture : nullptr;
		}

		std::string_view TypeName(const RE::TESFurniture& a_base)
		{
			switch (a_base.wbData.type.get()) {
			case RE::WorkbenchData::Type::kCreateObject:
				return "crafting";
			case RE::WorkbenchData::Type::kWeapons:
				return "weapons";
			case RE::WorkbenchData::Type::kAlchemy:
				return "cooking";
			case RE::WorkbenchData::Type::kArmor:
				return "armor";
			case RE::WorkbenchData::Type::kPowerArmor:
				return "power armor station";
			case RE::WorkbenchData::Type::kRobotMod:
				return "robot";
			default:
				return "other";
			}
		}

		RE::TESObjectREFR* BenchById(std::uint32_t a_id)
		{
			const auto ref = a_id ? SaveGuard::LookUp<RE::TESObjectREFR>(a_id) : nullptr;
			return ref && !ref->IsDeleted() ? ref : nullptr;
		}

		// Its markers' users, as the engine reads them (reservations not counted).
		struct Users
		{
			std::uint32_t other = 0;          // the first live actor on a marker that is not our player
			bool          marker0Other = false;  // marker 0's handle is set and is not our player's (one naming nothing too)
			std::string   text;               // each used marker: "0:00000014 2:0001A4D7(stale)"
		};

		Users UsersOf(RE::TESObjectREFR* a_bench, RE::PlayerCharacter* a_player)
		{
			Users users;
			const auto furniture = BenchBase(a_bench);
			if (!furniture || !a_player) {
				return users;
			}
			static REL::Relocation<bool (*)(const RE::TESFurniture*, std::uint32_t)>                                enabled{ GET_MARKER_ENABLED };
			static REL::Relocation<RE::ActorHandle* (*)(RE::TESObjectREFR*, RE::ActorHandle*, std::uint32_t, bool)> userOf{ GET_MARKER_USER };
			auto       ours = a_player->GetHandle();
			const auto playerHandle = ours ? ours.get_handle() : 0;
			for (std::uint32_t i = 0; i < FURNITURE_MARKERS; ++i) {
				if (!enabled(furniture, i)) {
					continue;
				}
				RE::ActorHandle handle;
				userOf(a_bench, &handle, i, true);
				if (!handle) {
					continue;
				}
				const auto raw = handle.get_handle();
				const auto actor = handle.get();
				const bool player = raw == playerHandle;
				if (i == 0 && !player) {
					users.marker0Other = true;
				}
				if (actor && !player && !users.other) {
					users.other = actor->GetFormID();
				}
				users.text += std::format("{}{}:{}", users.text.empty() ? "" : " ", i, player ? std::string{ "player" } : actor ? std::format("{:08X}", actor->GetFormID()) : std::string{ "stale" });
			}
			if (users.text.empty()) {
				users.text = "none";
			}
			return users;
		}

		bool CraftingMenuOpen()
		{
			using OpenMenus::Menu;
			return OpenMenus::AnyOpen({ Menu::kExamine, Menu::kCooking, Menu::kPowerArmorMod, Menu::kRobotMod });
		}

		std::string DescribeBench(std::uint32_t a_id)
		{
			const auto ref = BenchById(a_id);
			const auto base = BenchBase(ref);
			if (!ref || !base) {
				return std::format("{:08X} (gone)", a_id);
			}
			// Whose: a copy of another player's piece (the shared workshop's), a piece built in this game (a runtime form), or
			// one of the world's.
			const char* whose = WorkshopSync::IsCopyMarked(*ref) ? "a copy of a friend's game's piece" : (a_id >> 24) == 0xFF ? "built in this game" : "the world's";
			return std::format("{:08X} (base {:08X}, {}, {})", a_id, base->GetFormID(), TypeName(*base), whose);
		}

		void Tell(const BenchEnter::Report& a_report)
		{
			++ends[static_cast<std::size_t>(a_report.end)];
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto bench = BenchById(a_report.bench);
			const auto users = bench && player ? UsersOf(bench, player) : Users{};
			const double secs = std::chrono::duration<double>(a_report.took).count();
			last = std::format("our E at bench {}: {} ({:.1f} s after the E; sit states {}; marker users now {}{}{}{})", DescribeBench(a_report.bench), BenchEnter::Name(a_report.end),
				secs, a_report.states.empty() ? "none" : a_report.states, users.text,
				a_report.otherUser ? std::format("; {:08X} seen on a marker", a_report.otherUser) : "", a_report.marker0Other ? "; marker 0 someone else's while in it" : "",
				a_report.activations ? std::format("; activated again {} time(s) while getting in", a_report.activations) : "");
			// A quick back-out and a walk-off before the menu happen in plain play too. They get the same full line, as info.
			if (a_report.end == BenchEnter::End::kClosedQuickly || a_report.end == BenchEnter::End::kLetGo) {
				REX::INFO("BenchWatch: {}; {}", last, Equipment::DescribePlayerUse());
			} else if (BenchEnter::Failed(a_report.end)) {
				REX::WARN("BenchWatch: {}; {}", last, Equipment::DescribePlayerUse());
			} else if (openedLogged < MAX_OPENED_LOGGED) {
				++openedLogged;
				REX::INFO("BenchWatch: {}", last);
			}
		}
	}

	void OnPlayerActivated(RE::TESObjectREFR* a_ref)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!a_ref || !player) {
			return;
		}
		// Read here, as the activation is sent: TESObjectREFR::ActivateRef sends its event (+0x42B) before the bench's own
		// Activate, which a sit state not 0 turns into a way out.
		const auto id = a_ref->GetFormID();
		const bool bench = BenchBase(a_ref) != nullptr;
		const auto sitState = static_cast<std::int32_t>(player->DoGetSitSleepState());
		const auto now = Clock::now();
		MainThread::Post([id, bench, sitState, now] { watch.Activated(id, bench, sitState, now); });
	}

	void Frame()
	{
		if (!watch.Watching()) {
			return;
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		BenchEnter::Sample sample;
		sample.sitState = static_cast<std::int32_t>(player->DoGetSitSleepState());
		sample.menuOpen = CraftingMenuOpen();
		sample.closedByUs = QuestSync::MenusClosed();
		if (const auto bench = BenchById(watch.Bench())) {
			const auto users = UsersOf(bench, player);
			sample.otherUser = users.other;
			sample.marker0Other = users.marker0Other;
		}
		if (const auto report = watch.Look(sample, Clock::now())) {
			Tell(*report);
		}
	}

	bool AtBench()
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return false;
		}
		const auto middle = player->currentProcess ? player->currentProcess->middleHigh : nullptr;
		const auto occupied = middle ? middle->occupiedFurniture.get() : nullptr;
		return BenchEnter::AtBench(watch.Watching(), static_cast<std::int32_t>(player->DoGetSitSleepState()), BenchBase(occupied.get()) != nullptr);
	}

	std::string Describe()
	{
		const auto at = [](End a_end) { return ends[static_cast<std::size_t>(a_end)]; };
		return std::format("benchwatch watching={} opened={} closedByUs={} closedAtOnce={} activatedAgain={} markerTaken={} marker0Other={} letGo={} noMenu={} neverIn={} | last: {}",
			watch.Watching(), at(End::kOpened), at(End::kClosedByUs), at(End::kClosedQuickly), at(End::kSecondActivation), at(End::kMarkerTaken), at(End::kMarker0Other),
			at(End::kLetGo), at(End::kNoMenu), at(End::kNeverIn), last);
	}
}
