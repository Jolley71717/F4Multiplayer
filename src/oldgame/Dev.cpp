#include "oldgame/Dev.h"

#include "DevChannel.h"
#include "game/FriendBotPlan.h"
#include "game/Hotkeys.h"
#include "game/InputGate.h"
#include "game/VirtualPad.h"
#include "oldgame/DevRules.h"
#include "oldgame/Enemies.h"
#include "oldgame/EnemyRules.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include <vector>

namespace OldGame::Dev
{
	namespace
	{
		using Clock = PadPlan::Clock;

		constexpr float       EYES = 120.0f;  // our player's eyes above their feet, as the friend bot has them
		constexpr std::size_t AT_MOST = 20;   // listed by one `around`

		RE::PlayerCharacter* InWorld()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && player->parentCell && player->Get3D() ? player : nullptr;
		}

		struct Seen
		{
			RE::NiPointer<RE::Actor> actor;
			RE::ActorHandle          handle;
			DevRules::Bearing        way;
			bool                     dead = false;
			bool                     hostile = false;
		};

		// The actors loaded near our player, the nearest first. The game's list of high actors, and the ones the enemies' part
		// knows, as a body leaves that list.
		std::vector<Seen> Near(RE::PlayerCharacter& a_player, float a_radius)
		{
			std::vector<RE::ActorHandle> handles = Enemies::Handles();
			if (const auto lists = RE::ProcessLists::GetSingleton()) {
				for (const auto& handle : lists->highActorHandles) {
					handles.push_back(handle);
				}
			}
			const auto&       me = a_player.data.location;
			std::vector<Seen> out;
			for (const auto& handle : handles) {
				const auto actor = handle.get();
				if (!actor || actor.get() == &a_player || !actor->parentCell || !actor->Get3D() || std::ranges::any_of(out, [&](const Seen& a_seen) { return a_seen.actor.get() == actor.get(); })) {
					continue;
				}
				const auto& at = actor->data.location;
				const auto  way = DevRules::Look(at.x - me.x, at.y - me.y, at.z - me.z, a_player.data.angle.z * PadPlan::TO_DEGREES);
				if (way.distance > a_radius) {
					continue;
				}
				const auto life = static_cast<std::int32_t>(static_cast<const RE::ActorState&>(*actor).lifeState);
				const bool dead = EnemyRules::Dead(life);
				out.push_back({ actor, handle, way, dead, !dead && actor->GetHostileToActor(&a_player) });
			}
			std::ranges::sort(out, {}, [](const Seen& a_seen) { return a_seen.way.distance; });
			return out;
		}

		std::string HealthOf(RE::Actor& a_actor)
		{
			const auto values = RE::ActorValue::GetSingleton();
			if (!values || !values->health) {
				return "?";
			}
			const auto& owner = static_cast<const RE::ActorValueOwner&>(a_actor);
			return std::format("{:.1f}/{:.1f}", owner.GetActorValue(*values->health), owner.GetPermanentActorValue(*values->health));
		}

		std::string Around(std::string_view a_args)
		{
			const auto parsed = DevRules::ParseAround(a_args);
			if (const auto error = std::get_if<std::string>(&parsed)) {
				return *error;
			}
			const auto player = InWorld();
			if (!player) {
				return "error: not in game";
			}
			const auto& me = player->data.location;
			const auto  cell = player->parentCell;
			const auto  seen = Near(*player, std::get<float>(parsed));
			std::string out = std::format("me x={:.1f} y={:.1f} z={:.1f} facing={:.1f} pitch={:.1f} cell={:08X} health={} actors={}", me.x, me.y, me.z,
				player->data.angle.z * PadPlan::TO_DEGREES, player->data.angle.x * PadPlan::TO_DEGREES, cell->GetFormID(), HealthOf(*player), seen.size());
			for (std::size_t i = 0; i < std::min(seen.size(), AT_MOST); ++i) {
				const auto& one = seen[i];
				const auto  id = one.actor->GetFormID();
				const auto& at = one.actor->data.location;
				// One made as the game runs can be a friend's stand-in: no player's name goes out.
				const char* name = id < 0xFF000000 ? one.actor->GetDisplayFullName() : nullptr;
				out += std::format(" | {:08X} '{}' {} health={} x={:.1f} y={:.1f} z={:.1f} dist={:.0f} bearing={:.1f} off={:.1f} ({})", id, name ? name : "",
					one.dead ? "dead" : one.hostile ? "hostile" : "peaceful", HealthOf(*one.actor), at.x, at.y, at.z, one.way.distance, one.way.bearing, one.way.off,
					Enemies::Describe(id));
			}
			return out;
		}

		// ---- aimat ----
		struct Aiming
		{
			RE::ActorHandle      actor;
			std::uint32_t        ref = 0;
			DevRules::AimCommand command;
			Clock::time_point    until;
			float                yawOff = 0.0f;
			float                pitchOff = 0.0f;
			std::uint32_t        onIt = 0;  // frames
		};
		std::optional<Aiming> aiming;
		std::string           lastAim = "none yet";

		std::string DescribeAim(const Aiming& a_aim)
		{
			return std::format("at {:08X} off={:.1f} pitchOff={:.1f} framesOnIt={}{}", a_aim.ref, a_aim.yawOff, a_aim.pitchOff, a_aim.onIt, a_aim.command.fire ? " fire" : "");
		}

		void EndAim(std::string_view a_why)
		{
			lastAim = std::format("{} {}", a_why, DescribeAim(*aiming));
			aiming.reset();
			VirtualPad::LetGoAim();
			REX::INFO("Old game: dev: aimat {}", lastAim);
		}

		std::string AimAt(std::string_view a_args)
		{
			const auto parsed = DevRules::ParseAim(a_args);
			if (const auto error = std::get_if<std::string>(&parsed)) {
				return *error;
			}
			const auto& command = std::get<DevRules::AimCommand>(parsed);
			using Kind = DevRules::AimCommand::Kind;
			if (command.kind == Kind::kStatus) {
				return aiming ? "aiming " + DescribeAim(*aiming) : "not aiming; last: " + lastAim;
			}
			if (command.kind == Kind::kStop) {
				if (aiming) {
					EndAim("stopped");
				}
				return "stopped; last: " + lastAim;
			}
			const auto player = InWorld();
			if (!player) {
				return "error: not in game";
			}
			for (const auto& one : Near(*player, DevRules::AROUND_RADIUS)) {
				if (command.kind == Kind::kNearest ? one.hostile : one.actor->GetFormID() == command.ref) {
					if (aiming) {
						EndAim("replaced");
					}
					if (!VirtualPad::HoldAim(0.0f, 0.0f, 0.0f)) {  // plugs the pad in, and ends a walkto
						return "error: the game's XInput isn't hooked (see the log)";
					}
					aiming.emplace(Aiming{ .actor = one.handle, .ref = one.actor->GetFormID(), .command = command, .until = Clock::now() + command.hold });
					return std::format("aiming at {:08X}, {:.0f} away, {:.1f} degrees off, for {} ms{}", aiming->ref, one.way.distance, one.way.off, command.hold.count(), command.fire ? ", firing" : "");
				}
			}
			return command.kind == Kind::kNearest ? "error: nothing hostile near" : "error: no such actor near";
		}

		void StepAim()
		{
			if (!aiming) {
				return;
			}
			const auto player = InWorld();
			const auto actor = aiming->actor.get();
			if (!player || !actor || actor->GetFormID() != aiming->ref || !actor->Get3D()) {
				EndAim("ended, one of the two is gone:");
				return;
			}
			if (Clock::now() >= aiming->until) {
				EndAim("done");
				return;
			}
			const auto& me = player->data.location;
			const auto& to = actor->data.location;
			const float dx = to.x - me.x;
			const float dy = to.y - me.y;
			aiming->yawOff = PadPlan::AngleDiff(PadPlan::Bearing(dx, dy), player->data.angle.z * PadPlan::TO_DEGREES);
			aiming->pitchOff = FriendBotPlan::PitchTo((to.z + aiming->command.height) - (me.z + EYES), std::hypot(dx, dy)) - player->data.angle.x * PadPlan::TO_DEGREES;
			const auto aim = FriendBotPlan::AimAt(aiming->yawOff, aiming->pitchOff);
			aiming->onIt += aim.fire ? 1 : 0;
			VirtualPad::HoldAim(aim.rightX, aim.rightY, aiming->command.fire && aim.fire ? 1.0f : 0.0f);
		}

		// The pad's own state, and the game's two settings it hangs on.
		std::string Pad(std::string_view a_args)
		{
			const auto gamepad = RE::GetINISetting("bGamepadEnable:General");
			const auto active = RE::GetINISetting("bAlwaysActive:General");
			const auto say = [](RE::Setting* a_setting) { return !a_setting ? "not found" : a_setting->GetBinary() ? "on" : "off"; };
			return std::format("{} bGamepadEnable={} bAlwaysActive={}", VirtualPad::Command(a_args), say(gamepad), say(active));
		}

		struct Entry
		{
			std::string_view     name;
			DevCommands::Handler handler;
		};
		constexpr std::array COMMANDS{
			Entry{ "pad", Pad },
			Entry{ "walkto", VirtualPad::WalkTo },
			Entry{ "around", Around },
			Entry{ "aimat", AimAt },
		};
	}

	DevCommands::Handler Find(std::string_view a_name)
	{
		const auto it = std::ranges::find(COMMANDS, a_name, &Entry::name);
		return it != COMMANDS.end() ? it->handler : nullptr;
	}

	std::string Help()
	{
		std::string out = "commands: ping help";
		for (const auto& entry : COMMANDS) {
			out += std::format(" {}", entry.name);
		}
		return out;
	}

	void Start()
	{
		REX::WARN("Old game: TEST BUILD with the dev channel on: local tools can drive this game (bDevChannel in F4Multiplayer.ini)");
		VirtualPad::Install();
		DevChannel::Start({ .find = Find, .help = Help });
	}

	void Background()
	{
		// As main.cpp does for the current game: the game stops its frames and its input when its window is not in front unless
		// its own bAlwaysActive is on, and with it on would read the keyboard and mouse meant for another window.
		static RE::Setting* const active = [] {
			const auto setting = RE::GetINISetting("bAlwaysActive:General");
			const auto gamepad = RE::GetINISetting("bGamepadEnable:General");
			REX::INFO("Old game: dev: bAlwaysActive is {}, bGamepadEnable is {}", !setting ? "not found" : setting->GetBinary() ? "on" : "off",
				!gamepad ? "not found" : gamepad->GetBinary() ? "on" : "off, so the game ignores the pad");
			return setting;
		}();
		if (active && !active->GetBinary()) {
			active->SetBinary(true);
		}
		const auto input = RE::BSInputDeviceManager::GetSingleton();
		if (!input) {
			return;
		}
		static InputGate::Gate gate;
		const bool             front = Hotkeys::GameInFront();
		const auto             step = gate.Frame(true, front, false);
		if (step.polling) {
			input->pollingEnabled = *step.polling;
		}
		if (step.clear) {
			for (const auto device : input->devices) {
				if (device) {
					device->ClearInputState();
				}
			}
		}
		VirtualPad::GateFrame(*input, front);
	}

	void Frame()
	{
		VirtualPad::Frame();
		StepAim();
	}
}
