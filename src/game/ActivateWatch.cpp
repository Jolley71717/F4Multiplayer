#include "game/ActivateWatch.h"

#include "Config.h"
#include "game/GameStop.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>

namespace ActivateWatch
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using ProcessFn = void (*)(RE::BSInputEventReceiver*, const RE::InputEvent*);

		constexpr REL::ID PERFORM_INPUT{ 2234814 };  // PlayerControls::PerformInputProcessing, +DDBE50
		constexpr std::size_t    MAX_LINES = 400;

		ProcessFn         original = nullptr;
		std::atomic<Clock::rep>   until{ 0 };  // armed until this tick (set by the dev command, read by the hook)
		std::atomic<std::size_t> lines{ 0 };

		std::string HandlerBytes()
		{
			const auto controls = RE::PlayerControls::GetSingleton();
			const auto handler = controls ? reinterpret_cast<const std::byte*>(controls->activateHandler) : nullptr;
			if (!handler) {
				return "none";
			}
			// ActivateHandler_F4MP in tools/engine-audit/types/F4MPTypes.h: qc +18, pressSeen +30, holdDone +31, exitHoldDone +32, holdActed +33
			const auto b = [&](std::size_t a_offset) { return std::to_integer<int>(handler[a_offset]); };
			return std::format("qc={} seen={} hold={} exitHold={} acted={} on={}", b(0x18), b(0x30), b(0x31), b(0x32), b(0x33), b(0x08));
		}

		// What the crosshair is on: the pick data (+30F9FF8, ID 4797738) read by its accessor (+9942B0, ID 2219544), which the
		// activate handler (+DDF390, +DE0E40) reads to choose what a press activates. "none" with the bench ahead is aim.
		std::optional<RE::NiPointer<RE::TESObjectREFR>> Target()
		{
			static REL::Relocation<void**>                                           pickData{ REL::ID(4797738) };
			static REL::Relocation<std::uint32_t* (*)(void*, std::uint32_t*)> getPick{ REL::ID(2219544) };
			if (!*pickData) {
				return std::nullopt;
			}
			std::uint32_t raw = 0;
			getPick(*pickData, &raw);
			RE::ObjectRefHandle handle;
			static_assert(sizeof(handle) == sizeof(raw));
			std::memcpy(&handle, &raw, sizeof(raw));
			return handle.get();
		}

		std::string Pick()
		{
			const auto target = Target();
			if (!target) {
				return "nodata";
			}
			return *target ? std::format("{:08X}", (*target)->GetFormID()) : "none";
		}

		std::string Gate()
		{
			const auto controls = RE::PlayerControls::GetSingleton();
			const auto pipboy = RE::PipboyManager::GetSingleton();
			const auto player = RE::PlayerCharacter::GetSingleton();
			// +DDBE50 reads the player's +130 & 0x1E0000 (the sit state) as one of its conditions
			const auto sit = player ? (*reinterpret_cast<const std::uint32_t*>(reinterpret_cast<const std::byte*>(player) + 0x130) & 0x1E0000) >> 17 : 99u;
			const auto menus = GameStop::MenuMode();
			return std::format("pick={} menus={} block={} pipboy={}{}{} sit={}", Pick(), menus ? *menus : 99u, controls ? controls->blockPlayerInput : false,
				pipboy && pipboy->pipboyOpening ? "o" : "-", pipboy && pipboy->pipboyClosing ? "c" : "-",
				pipboy ? static_cast<int>(pipboy->loweringReason.underlying()) : 99, sit);
		}

		void Hook(RE::BSInputEventReceiver* a_this, const RE::InputEvent* a_head)
		{
			if (lines >= MAX_LINES || Clock::now().time_since_epoch().count() >= until) {
				original(a_this, a_head);
				return;
			}
			struct Seen
			{
				const RE::ButtonEvent* event;
				std::int32_t           handledBefore;
			};
			std::array<Seen, 16> seen{};
			std::size_t          count = 0;
			for (auto e = a_head; e && count < seen.size(); e = e->next) {
				if (e->eventType == RE::INPUT_EVENT_TYPE::kButton) {
					const auto button = static_cast<const RE::ButtonEvent*>(e);
					// presses and releases only: a held button's frames in between are many and say little
					if (button->heldDownSecs == 0.0f || button->value == 0.0f) {
						seen[count++] = { button, static_cast<std::int32_t>(e->handled.underlying()) };
					}
				}
			}
			const auto before = count ? HandlerBytes() : std::string{};
			const auto gate = count ? Gate() : std::string{};
			original(a_this, a_head);
			if (!count) {
				return;
			}
			const auto after = HandlerBytes();
			for (std::size_t i = 0; i < count && lines < MAX_LINES; ++i, ++lines) {
				const auto b = seen[i].event;
				REX::INFO("ActivateWatch: {} dev={} id={:X} value={:.0f} held={:.3f} handled {}->{} | {} | handler {} -> {}", b->strUserEvent.c_str(),
					static_cast<int>(b->device.underlying()), b->idCode, b->value, b->heldDownSecs, seen[i].handledBefore, static_cast<std::int32_t>(b->handled.underlying()),
					gate, before, after);
			}
		}
	}

	bool Install()
	{
		if (original || !Config::Get().devChannel) {
			return true;
		}
		const auto slot = RE::VTABLE::PlayerControls[0].address();  // slot 0: PerformInputProcessing
		const auto current = *reinterpret_cast<const std::uintptr_t*>(slot);
		if (current != PERFORM_INPUT.address()) {
			REX::WARN("ActivateWatch: PlayerControls' input slot holds another function than 1.11.240's (another plugin's hook?), so activate presses aren't watched");
			return false;
		}
		original = reinterpret_cast<ProcessFn>(current);
		REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&Hook));
		REX::INFO("ActivateWatch: the player's input is watchable (dev channel: controls watch)");
		return true;
	}

	std::string Arm(int a_seconds)
	{
		if (!original) {
			return "not installed (dev channel off, or the slot wasn't 1.11.240's)";
		}
		const auto seconds = std::clamp(a_seconds, 1, 60);
		lines = 0;
		until = (Clock::now() + std::chrono::seconds(seconds)).time_since_epoch().count();
		return std::format("watching presses and releases for {} s (at most {} lines, ActivateWatch: in the plugin log)", seconds, MAX_LINES);
	}
}

namespace ActivateWatch
{
	std::string CrosshairRef()
	{
		return Pick();
	}

	std::optional<RE::NiPointer<RE::TESObjectREFR>> CrosshairTarget()
	{
		return Target();
	}
}
