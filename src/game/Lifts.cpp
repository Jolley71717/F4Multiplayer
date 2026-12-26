#include "game/Lifts.h"

#include "game/LiftRules.h"
#include "game/LinkedTargets.h"
#include "game/Papyrus.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"

#include <atomic>
#include <utility>

namespace Lifts
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using LiftRules::Button;
		using LiftRules::Do;
		using LiftRules::Kind;
		using Protocol::LiftFloor;
		using Object = RE::BSTSmartPointer<RE::BSScript::Object>;

		struct Lift
		{
			RE::NiPointer<RE::TESObjectREFR> ref;  // the one with the script
			const LiftRules::Script*         script = nullptr;
			Object                           object;
			Button                           button = Button::kNone;  // what was used is to it
		};

		LiftRules::Queue  waiting;
		std::atomic<bool> on{ true };
		thread_local bool pressing = false;
		std::uint32_t     pressed = 0;    // friends' presses made on our lifts
		std::uint32_t     alone = 0;      // left alone: our lift was where theirs went
		std::uint32_t     waited = 0;     // waited for our car to stop
		std::uint32_t     forgotten = 0;  // waited in vain
		std::uint32_t     panels = 0;     // load elevator panels not replayed

		const char* Name(LiftFloor a_floor)
		{
			return a_floor == LiftFloor::kTop ? "top" : a_floor == LiftFloor::kBottom ? "bottom" : "no floor";
		}

		bool Flag(const Object& a_object, std::string_view a_name, bool& a_out)
		{
			const auto variable = Papyrus::Variable(*a_object, a_name);
			if (!variable || !variable->is<bool>()) {
				return false;
			}
			a_out = RE::BSScript::get<bool>(*variable);
			return true;
		}

		// The lift that links to a_ref, and what a_ref is to it. The lift's script reads links from itself to its buttons, so the
		// way back is what the engine keeps on each target (ExtraLinkedRefChildren, type 0x51; the walk of the scripts' own
		// GetRefsLinkedToMe, +2838D0, ID 2190310). A simple lift's buttons are a chain, each linked to the next.
		Lift Find(RE::TESObjectREFR& a_ref)
		{
			constexpr int MOST = 16;
			RE::NiPointer<RE::TESObjectREFR> current{ &a_ref };
			bool                             beside = false;  // on the panel that links a_ref plainly: a car's second panel
			for (int i = 0; i < MOST && current; ++i) {
				const auto children = current->extraList ? current->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					return {};
				}
				RE::NiPointer<RE::TESObjectREFR> next, panel;
				for (const auto& child : children->linkedChildren) {
					const auto from = child.REFR.get();
					if (!from || from.get() == &a_ref) {
						continue;
					}
					const std::uint32_t keyword = child.keyword ? child.keyword->GetFormID() : 0;
					for (const auto& script : LiftRules::SCRIPTS) {
						const auto button = LiftRules::ButtonOf(script.kind, keyword);
						if (button == Button::kNone || (i > 0 && button != Button::kToggle) || (beside && script.kind != Kind::kDoors) || (i > 0 && !beside && script.kind != Kind::kSimple)) {
							continue;
						}
						// Found by a script that extends one of these too (FindBoundObject).
						if (auto object = Papyrus::BoundObject(from.get(), script.script, false, false)) {
							return { from, &script, std::move(object), button };
						}
					}
					if (keyword == LiftRules::LINK_2) {
						next = from;
					} else if (keyword == 0 && i == 0) {
						panel = from;
					}
				}
				beside = !next && panel;
				current = next ? next : panel;
			}
			return {};
		}

		std::optional<LiftRules::Reading> Read(const Lift& a_lift)
		{
			// Not set up yet by its script (it has never loaded, or our player hasn't come near it): its variable says nothing.
			if (a_lift.object && a_lift.script->kind != Kind::kStage) {
				bool ready = false;
				if (!Flag(a_lift.object, "bHasAlreadyLoaded", ready) || !ready) {
					return std::nullopt;
				}
			}
			bool top = false, moving = false, activated = false, off = false;
			if (!a_lift.object || !Flag(a_lift.object, a_lift.script->top, top)) {
				return std::nullopt;
			}
			if (a_lift.script->kind == Kind::kDoors &&
				(!Flag(a_lift.object, "bElevatorIsMoving", moving) || !Flag(a_lift.object, "bBeingActivated", activated) || !Flag(a_lift.object, "bStartDeactivated", off))) {
				return std::nullopt;
			}
			const char* state = a_lift.object->currentState.c_str();
			return LiftRules::ReadingOf(a_lift.script->kind, state ? state : "", top, moving, activated, off);
		}

		// The scripts' activate event alone, in our player's name: TESObjectREFR_Events::SendActivate (+52B880, ID 2201555), what
		// ActivateRef (+5144B0) sends before anything of the base form's runs. The lift's script takes no one else's.
		void SendAsPlayer(RE::TESObjectREFR& a_ref)
		{
			using fn_t = void (*)(RE::NiPointer<RE::TESObjectREFR>&, RE::NiPointer<RE::TESObjectREFR>&);
			static REL::Relocation<fn_t>     send{ REL::ID(2201555) };
			RE::NiPointer<RE::TESObjectREFR> target{ &a_ref };
			RE::NiPointer<RE::TESObjectREFR> by{ RE::PlayerCharacter::GetSingleton() };
			if (by) {
				pressing = true;
				send(target, by);
				pressing = false;
			}
		}

		bool Press(const Lift& a_lift, RE::TESObjectREFR& a_ref, std::uint32_t a_player)
		{
			if (a_lift.script->kind == Kind::kDoors) {
				// For a door the button beside it: the script asks where our player stands at a door.
				const auto button = a_lift.button == Button::kTopDoor ? LinkedTargets::Under(*a_lift.ref, LiftRules::LINK_2) :
				                    a_lift.button == Button::kBottomDoor ? LinkedTargets::Under(*a_lift.ref, LiftRules::LINK_3) : &a_ref;
				if (!button) {
					return false;
				}
				SendAsPlayer(*button);
				return true;
			}
			const auto standIn = SaveGuard::LookUp<RE::Actor>(RemotePlayers::ActorIdOf(a_player));
			if (!standIn || standIn->IsDeleted() || !standIn->Get3D() || !standIn->GetParentCell()) {
				return false;
			}
			a_ref.ActivateRef(standIn, nullptr, 0, false, false, false);
			return true;
		}

		// False: no lift of ours to judge, or no floor named.
		bool Take(RE::TESObjectREFR& a_ref, std::uint32_t a_player, LiftFloor a_floor, bool a_first)
		{
			const auto lift = Find(a_ref);
			const auto reading = lift.ref ? Read(lift) : std::nullopt;
			const auto then = lift.ref ? LiftRules::Decide(lift.script->kind, lift.button, a_floor, reading) : Do::kAsBefore;
			if (then == Do::kAsBefore) {
				return false;
			}
			const auto id = lift.ref->GetFormID();
			const auto say = [&](std::string_view a_what) {
				REX::INFO("Lifts: player {} sent lift {:08X} to the {} by {:08X}; ours is at the {}{}: {}", a_player, id, Name(a_floor), a_ref.GetFormID(),
					Name(LiftRules::FloorOf(reading->top)), reading->busy ? ", under way" : "", a_what);
			};
			switch (then) {
			case Do::kWait:
				if (a_first) {
					waiting[id] = { a_ref.GetFormID(), a_player, a_floor, Clock::now() };
					++waited;
					say("the press waits till it stops");
				}
				return true;
			case Do::kPress:
				waiting.erase(id);
				if (Press(lift, a_ref, a_player)) {
					++pressed;
					say("pressed here too");
				} else {
					++forgotten;
					say("no stand-in of theirs here to press it");
				}
				return true;
			default:
				waiting.erase(id);
				++alone;
				say(reading->off ? "switched off here, left alone" : "left alone");
				return true;
			}
		}
	}

	LiftFloor OurPress(RE::TESObjectREFR& a_ref)
	{
		if (!On()) {
			return LiftFloor::kNone;
		}
		const auto lift = Find(a_ref);
		if (!lift.ref) {
			return LiftFloor::kNone;
		}
		if (LiftRules::IsDoor(lift.button)) {
			// Used from its front it only opens; and a lift may leave its door out of it altogether.
			bool       ignored = true;
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto& at = a_ref.data.location;
			if (!player || !Flag(lift.object, lift.button == Button::kTopDoor ? "ignoreOuterDoorAActivation" : "ignoreOuterDoorBActivation", ignored) || ignored ||
				LiftRules::InFrontOf(at.x, at.y, a_ref.data.angle.z, player->data.location.x, player->data.location.y)) {
				return LiftFloor::kNone;
			}
		}
		const auto reading = Read(lift);
		const auto floor = reading ? LiftRules::Goal(lift.script->kind, lift.button, *reading) : LiftFloor::kNone;
		if (floor != LiftFloor::kNone) {
			waiting.erase(lift.ref->GetFormID());
		}
		REX::INFO("Lifts: our player used {:08X} of lift {:08X}, which goes to: {}", a_ref.GetFormID(), lift.ref->GetFormID(), Name(floor));
		return floor;
	}

	bool TakePress(RE::TESObjectREFR& a_ref, std::uint32_t a_player, LiftFloor a_floor)
	{
		return On() && a_floor != LiftFloor::kNone && Take(a_ref, a_player, a_floor, true);
	}

	bool TakesUsAway(RE::TESObjectREFR& a_ref)
	{
		if (!On()) {
			return false;
		}
		const auto object = Papyrus::BoundObject(&a_ref, LiftRules::LOAD_PANEL, false, false);
		bool       inside = false;
		if (!object || !Flag(object, LiftRules::LOAD_PANEL_INSIDE, inside) || !inside) {
			return false;
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto door = a_ref.GetLinkedRef(nullptr);
		if (!player || !door) {
			return false;  // it opens nothing
		}
		const auto spot = [](const RE::NiPoint3& a_at) { return LiftRules::At{ a_at.x, a_at.y, a_at.z }; };
		if (LiftRules::InSameCar(spot(player->data.location), spot(a_ref.data.location), spot(door->data.location), door->data.angle.z)) {
			return false;
		}
		++panels;
		REX::INFO("Lifts: a friend's press on the panel {:08X} inside a load elevator isn't made here: our player isn't in it, and it would take them along", a_ref.GetFormID());
		return true;
	}

	void Frame()
	{
		if (waiting.empty()) {
			return;
		}
		const auto now = Clock::now();
		for (const auto& [id, press] : LiftRules::Queue{ waiting }) {  // a copy: Take takes them off
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(press.ref);
			if (!On() || LiftRules::Expired(press, now) || !ref || ref->IsDeleted() || !ref->Get3D() || !Take(*ref, press.player, press.floor, false)) {
				waiting.erase(id);
				++forgotten;
				REX::INFO("Lifts: player {}'s press on {:08X} waited for lift {:08X} and is forgotten", press.player, press.ref, id);
			}
		}
	}

	void Reset() { waiting.clear(); }

	bool Pressing() { return pressing; }

	bool On() { return on.load(std::memory_order_relaxed); }

	std::string SetTest(std::string_view a_mode)
	{
		if (a_mode == "on" || a_mode == "off") {
			on = a_mode == "on";
			waiting.clear();
		} else if (!a_mode.empty() && a_mode != "reset") {
			return "usage: lifts [on|off|reset]";
		}
		return std::format("lifts: {} {} {}", On() ? "on" : "off", Describe(), RemotePlayers::DescribeRides(!a_mode.empty()));
	}

	std::string Describe()
	{
		return std::format("liftPresses={}/{}/{}/{} liftPanelsLeft={}", pressed, alone, waited, forgotten, panels);
	}
}
