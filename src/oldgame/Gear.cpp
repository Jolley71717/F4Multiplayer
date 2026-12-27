#include "oldgame/Gear.h"

#include "game/Drop3D.h"
#include "game/Equipment.h"

#include <chrono>
#include <utility>

namespace OldGame::Gear
{
	namespace
	{
		using namespace std::chrono_literals;

		constexpr auto EQUIP_LANDS = 1s;  // as long as Puppets waits with a draw after an equip

		bool HandWeapon(std::uint32_t a_item)
		{
			const auto weapon = RE::TESForm::GetFormByID<RE::TESObjectWEAP>(a_item);
			if (!weapon) {
				return false;
			}
			const auto type = weapon->weaponData.type.get();
			return type != RE::WEAPON_TYPE::kGrenade && type != RE::WEAPON_TYPE::kMine;
		}

		// What of these goes on a stand-in here: clothes, armor and hand weapons this game has.
		std::vector<std::uint32_t> Outfit(std::vector<std::uint32_t> a_items)
		{
			std::erase_if(a_items, [](std::uint32_t a_item) {
				const auto form = RE::TESForm::GetFormByID(a_item);
				if (form && form->GetFormType() == RE::ENUM_FORM_ID::kARMO) {
					return Equipment::IsFrameItem(form) || Equipment::IsPowerArmorPiece(form);
				}
				return !HandWeapon(a_item);
			});
			return a_items;
		}

		void Dress(RE::Actor& a_standIn, Worn& a_worn, Clock::time_point a_now)
		{
			using StandInGear::Put;
			const bool ready = a_standIn.Get3D() && Equipment::ReadyForItems(&a_standIn, "stand-in dressing");
			const auto dressing = StandInGear::Dress(a_worn.gear, ArmorFrames::Dress::kClothes, ready, a_now, HandWeapon,
				[&](const std::vector<std::uint32_t>& a_items) { return StandInGear::Wears(Outfit(Equipment::Read(&a_standIn)), Outfit(a_items), HandWeapon); });
			if (dressing.refit) {
				REX::INFO("Old game: stand-in {:08X} does not wear what it was given, so it is dressed again", a_standIn.GetFormID());
			}
			if (dressing.put == Put::kNone) {
				return;
			}
			a_worn.hold.Worked(a_now);
			Drop3D::Hold(&a_standIn);  // what is taken off is still on it: the engine only queues the detaching (HeldTree.h)
			if (Equipment::DressByEngine(&a_standIn, Outfit(a_worn.gear.items), a_worn.gear.mods, dressing.put == Put::kApply)) {
				StandInGear::TookAway(a_worn.gear, a_now);  // the gun's new copy goes on in a moment
			}
			if (dressing.redraw) {
				a_worn.redraw = true;
				a_worn.drawFrom = a_now + EQUIP_LANDS;
			}
		}

		// As Puppets::MatchWeaponDrawn. Each ask plays the weapon's sound, so there are only a few of them (DrawMatch).
		void Draw(RE::Actor& a_standIn, Worn& a_worn, bool a_weaponOut, Clock::time_point a_now)
		{
			auto&      bits = static_cast<RE::ActorState&>(a_standIn);
			const auto state = DrawMatch::StateOf(std::to_underlying(bits.weaponState));
			const auto what = DrawMatch::Next(a_worn.draw, a_weaponOut, state, a_worn.redraw, a_worn.drawFrom, a_now);
			if (what == DrawMatch::Do::kNothing) {
				return;
			}
			a_worn.redraw = false;
			if (what == DrawMatch::Do::kRestart) {
				const auto from = DrawMatch::From(state);
				bits.SetWeaponState(static_cast<RE::WEAPON_STATE>(std::to_underlying(from)));
				if (DrawMatch::Drawn(from) != a_weaponOut) {
					a_standIn.DrawWeaponMagicHands(a_weaponOut);
				}
				return;
			}
			a_standIn.DrawWeaponMagicHands(what == DrawMatch::Do::kDraw);
		}
	}

	std::optional<Protocol::Equipment> News(const std::optional<Protocol::Equipment>& a_told)
	{
		const auto          player = RE::PlayerCharacter::GetSingleton();
		Protocol::Equipment gear{ 0, Equipment::Read(player), Equipment::ReadMods(player) };
		return a_told && *a_told == gear ? std::nullopt : std::optional{ std::move(gear) };
	}

	void Placed(Worn& a_worn)
	{
		StandInGear::Placed(a_worn.gear);
		a_worn.draw = {};
		a_worn.redraw = false;
		a_worn.drawFrom = {};
		a_worn.hold = {};
	}

	void Frame(RE::Actor& a_standIn, Worn& a_worn, bool a_weaponOut, Clock::time_point a_now)
	{
		Dress(a_standIn, a_worn, a_now);
		// Nothing is drawn before it holds what they hold.
		if (a_worn.gear.dressed && a_standIn.Get3D() && a_standIn.currentProcess && a_standIn.currentProcess->middleHigh) {
			Draw(a_standIn, a_worn, a_weaponOut, a_now);
		}
	}

	void BeforeLoad()
	{
		Equipment::BeforeLoad();
	}
}
