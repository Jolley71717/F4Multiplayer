#include "game/PlayerOutOfWorld.h"

#include "game/Downed.h"
#include "game/DropBook.h"
#include "game/Hud.h"
#include "game/OpenMenus.h"
#include "game/Party.h"

#include <format>
#include <limits>

namespace PlayerOutOfWorld
{
	namespace
	{
		Watch         watch;
		std::uint32_t takenBack = 0;  // since the game started, for net status

		Seen Look(RE::PlayerCharacter& a_player)
		{
			const auto& location = a_player.data.location;
			Seen        seen{ .at = { .x = location.x, .y = location.y, .z = location.z } };
			const auto  cell = a_player.GetParentCell();
			if (!cell) {
				return seen;
			}
			seen.hasCell = true;
			seen.attached = cell->IsAttached();
			if (cell->IsInterior()) {
				seen.at.cell = cell->GetFormID();
				return seen;
			}
			seen.at.worldspace = cell->worldSpace ? cell->worldSpace->GetFormID() : 0;
			if (const auto grid = cell->GetCoordinates()) {
				seen.cellX = grid->cellX;
				seen.cellY = grid->cellY;
			}
			return seen;
		}

		// The game or we are moving them: a queued move (a load door, a fast travel, a coc, a script's MoveTo; Drops and
		// LoadStart read the same), one being made, or our teleport waiting for its place to load.
		bool Travels(const RE::PlayerCharacter& a_player)
		{
			return DropBook::MoveStarting(a_player.queuedTargetLoc.isValid, a_player.queuedFlightLoc.isValid) || a_player.positioning || Party::Arriving();
		}

		// Their body's position, from the character controller ("none" without one). As +B81020 (ID 2226260) reads it.
		std::string BodyOf(const RE::PlayerCharacter& a_player)
		{
			const auto process = a_player.currentProcess;
			const auto controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
			if (!controller) {
				return "none";
			}
			RE::hkVector4f at;
			controller->GetPositionImpl(at, true);
			return std::format("({:.0f},{:.0f},{:.0f})", at.x * RE::HK_TO_BS_SCALE, at.y * RE::HK_TO_BS_SCALE, at.z * RE::HK_TO_BS_SCALE);
		}

		// Everything known of the moment, before anything is changed: it is how the cause would be found.
		std::string Describe(const RE::PlayerCharacter& a_player)
		{
			const auto& at = a_player.data.location;
			const auto  cell = a_player.GetParentCell();
			const auto& state = static_cast<const RE::ActorState&>(a_player);
			const auto  process = a_player.currentProcess;
			const auto  package = process ? process->currentPackage.package : nullptr;
			return std::format("position ({:.0f},{:.0f},{:.0f}), body {}, cell {:08X}, 3d={}, package {:08X}, aiDriven={}, knock={}, life={}, sit={}, moveMode={:X}", at.x, at.y, at.z, BodyOf(a_player),
				cell ? cell->GetFormID() : 0, a_player.Get3D() != nullptr, package ? package->GetFormID() : 0, static_cast<bool>(a_player.aiControlledPackage), static_cast<std::uint32_t>(state.knockState),
				static_cast<std::uint32_t>(state.lifeState), static_cast<std::int32_t>(state.GetSitSleepState()), static_cast<std::uint32_t>(state.moveMode));
		}

		std::string Name(const Spot& a_spot)
		{
			return std::format("({:.0f},{:.0f},{:.0f}) in {:08X}", a_spot.x, a_spot.y, a_spot.z, a_spot.cell != 0 ? a_spot.cell : a_spot.worldspace);
		}

		void TakeBack(RE::PlayerCharacter& a_player)
		{
			const auto         spot = *watch.Kept();
			const RE::NiPoint3 to{ spot.x, spot.y, spot.z + 10.0f };
			REX::WARN("Out of the world: our player has dropped out of it, with no load or travel on: {}; taking them back to {} (try {} of {})", Describe(a_player), Name(spot), watch.Tries(), MOST_TRIES);
			// The position first, the body's too (+C60B50, ID 2229706, sets both): the loaded area follows it each frame (+C35210,
			// ID 2228930). It gives them no cell. The travel does (+D7A960, ID 2233249, through +D79F90).
			const bool there = StillThere(Look(a_player), spot);
			if (there || !a_player.GetParentCell() || !Finite(Look(a_player).at)) {
				a_player.SetPosition(to, true);
			}
			++takenBack;
			if (!there && !Party::BringBack(spot.cell, spot.worldspace, to)) {
				REX::WARN("Out of the world: that place has no name to load it by");
			}
		}
	}

	void Frame(Clock::time_point a_now, bool a_inSession)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player || !a_inSession) {
			watch.Forget();
			return;
		}
		const auto held = [&] { return Hud::LoadingScreenUp() || OpenMenus::MainMenuOpen() || player->IsDead(false) || Downed::IsDown(); };
		switch (watch.Frame(a_now, Look(*player), Travels(*player), held)) {
		case Step::kTakeBack:
			TakeBack(*player);
			break;
		case Step::kBack:
			REX::INFO("Out of the world: our player is back in it: {}", Describe(*player));
			break;
		case Step::kNoSpot:
			REX::WARN("Out of the world: our player is in no place, and no good spot of theirs is known: {}", Describe(*player));
			break;
		case Step::kGiveUp:
			REX::WARN("Out of the world: our player is still out after {} tries, no more are made; loading a save helps: {}", MOST_TRIES, Describe(*player));
			break;
		case Step::kNone:
			break;
		}
	}

	void Forget()
	{
		watch.Forget();
	}

	std::string Describe()
	{
		return std::format("outOfWorld: takenBack={} tries={} spot={}", takenBack, watch.Tries(), watch.Kept() ? Name(*watch.Kept()) : "none");
	}

	std::string BreakPosition(std::string_view a_how)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->GetParentCell()) {
			return "error: no player in the world";
		}
		const auto cell = player->GetParentCell();
		if (a_how != "nan" && (a_how != "gone" || cell->IsInterior() || !cell->worldSpace)) {
			return "error: usage: breakpos nan|gone (gone: outside only)";
		}
		const auto before = Describe(*player);
		if (a_how == "gone") {
			// What the border step makes of a position with no cell (+514F80, ID 2201149), asked for in the same frame: by the
			// next one the game may have made cells there.
			player->data.location.x = player->data.location.y = 1e6f;
			player->MoveRefToNewSpace(nullptr, cell->worldSpace);
		} else {
			player->data.location.x = player->data.location.y = std::numeric_limits<float>::quiet_NaN();
		}
		return "broken, was: " + before + "; now: " + Describe(*player);
	}
}
