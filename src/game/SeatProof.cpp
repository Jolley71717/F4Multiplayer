#include "game/SeatProof.h"

#include "game/EngineRefs.h"
#include "game/SaveGuard.h"

#include <chrono>
#include <cmath>
#include <numbers>
#include <sstream>

namespace SeatProof
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr std::uint32_t CHAIR = 0x00032575;  // NPCInvChairSit: a chair whose model is Markers\InvisibleGeneric01.nif
		constexpr std::uint16_t NO_COLLISION = 0x800;

		enum class Way
		{
			kAlone,  // the chair alone is moved
			kPut,    // and the player is put where they sat on it (Actor::SetPosition)
			kGhost,  // and has no collision meanwhile
		};

		RE::ObjectRefHandle chair;
		bool                going = false;
		Way                 way = Way::kPut;
		float               speed = 0.0f;
		float               turn = 0.0f;
		float               seconds = 0.0f;
		float               heading = 0.0f;
		RE::NiPoint3        at;
		float               startZ = 0.0f;
		float               risen = 0.0f;
		constexpr float     RISE = 1500.0f;
		float               offset[3]{};  // the player on the chair: right, ahead, up in its own axes
		float               offsetHeading = 0.0f;
		Clock::time_point   began;
		Clock::time_point   last;
		Clock::time_point   told;
		int                 frames = 0;
		float               apartMost = 0.0f;   // the reference from where it should be, before we put it there
		float               drawnMost = 0.0f;   // the same of the drawn figure, from the drawn chair
		int                 handed = 0;         // cells the chair was handed over to
		int                 notSitting = 0;     // frames in which they were not in the chair

		RE::PlayerCharacter* Us() { return RE::PlayerCharacter::GetSingleton(); }

		RE::NiPoint3 Seat()
		{
			const float s = std::sin(heading);
			const float c = std::cos(heading);
			return { at.x + offset[0] * c + offset[1] * s, at.y - offset[0] * s + offset[1] * c, at.z + offset[2] };
		}

		std::string State()
		{
			const auto us = Us();
			const auto ref = chair.get();
			if (!us) {
				return "no player";
			}
			const auto  middle = us->currentProcess ? us->currentProcess->middleHigh : nullptr;
			const auto  in = middle ? middle->occupiedFurniture.get() : nullptr;
			const auto  cell = us->GetParentCell();
			const auto  theirs = ref ? ref->GetParentCell() : nullptr;
			const auto  root = us->Get3D(false);
			const auto  camera = RE::PlayerCamera::GetSingleton();
			const auto& p = us->data.location;
			return std::format("seatproof: sit={} in={:08X} chair={:08X} loaded={} chairCell={:08X} cell={:08X} at=({:.0f},{:.0f},{:.0f}) chairAt=({:.0f},{:.0f},{:.0f}) drawn=({:.0f},{:.0f},{:.0f}) first={} going={} frames={} apart={:.1f} drawnApart={:.1f} out={} handed={}",
				static_cast<int>(us->DoGetSitSleepState()), in ? in->GetFormID() : 0, ref ? ref->GetFormID() : 0, ref && ref->Get3D() != nullptr, theirs ? theirs->GetFormID() : 0, cell ? cell->GetFormID() : 0, p.x,
				p.y, p.z, ref ? ref->data.location.x : 0.0f, ref ? ref->data.location.y : 0.0f, ref ? ref->data.location.z : 0.0f, root ? root->world.translate.x : 0.0f, root ? root->world.translate.y : 0.0f,
				root ? root->world.translate.z : 0.0f, camera && camera->QCameraEquals(RE::CameraStates::kFirstPerson), going, frames, apartMost, drawnMost, notSitting, handed);
		}

		void Ghost(bool a_on)
		{
			if (const auto us = Us(); us && us->loadedData) {
				us->loadedData->flags = static_cast<std::uint16_t>(a_on ? us->loadedData->flags | NO_COLLISION : us->loadedData->flags & ~NO_COLLISION);
			}
		}

		std::string Sit()
		{
			const auto us = Us();
			const auto cell = us ? us->GetParentCell() : nullptr;
			const auto form = RE::TESForm::GetFormByID<RE::TESFurniture>(CHAIR);
			if (!cell || !form) {
				return "seatproof: no cell or no chair form";
			}
			if (!chair.get()) {
				RE::NEW_REFR_DATA data;
				data.location = us->data.location;
				data.direction = { 0.0f, 0.0f, us->data.angle.z };
				data.object = form;
				data.interior = cell->IsInterior() ? cell : nullptr;
				data.world = cell->IsInterior() ? nullptr : cell->worldSpace;
				data.clearStillLoadingFlag = true;
				chair = EngineRefs::CreateReferenceAtLocation(data);
				const auto made = chair.get();
				if (!made) {
					return "seatproof: no chair made";
				}
				SaveGuard::Track(made.get());
				return std::format("seatproof: chair {:08X} made; say sit again", made->GetFormID());
			}
			const auto ref = chair.get();
			const bool done = ref->ActivateRef(us, nullptr, 1, false, false, false);
			return std::format("seatproof: activated {:08X}: {}", ref->GetFormID(), done);
		}

		// The chair is handed to the exterior cell it is in now, or it goes with the one it was made in as that unloads.
		// (TESObjectREFR::MoveRefToNewSpace +514F80, 2201149, as workshop mode's drop does. Never into a cell that isn't attached: it
		// would take the chair's 3D.)
		void IntoItsCell(RE::TESObjectREFR& a_ref)
		{
			const auto from = a_ref.GetParentCell();
			const auto us = Us();
			const auto to = us ? us->GetParentCell() : nullptr;
			if (!from || !to || from == to || from->IsInterior() || to->IsInterior() || !to->IsAttached() || from->worldSpace != to->worldSpace) {
				return;
			}
			const auto grid = [](float a_at) { return static_cast<int>(std::floor(a_at / 4096.0f)); };
			const auto data = to->GetCoordinates();
			if (!data || data->cellX != grid(a_ref.data.location.x) || data->cellY != grid(a_ref.data.location.y)) {
				return;  // ours hasn't changed yet
			}
			const RE::NiPointer<RE::TESObjectREFR> held{ &a_ref };
			a_ref.MoveRefToNewSpace(nullptr, from->worldSpace);
			++handed;
			REX::INFO("SeatProof: handed over {:08X} -> {:08X}: {}", from->GetFormID(), to->GetFormID(), State());
		}

		void Stop(std::string_view a_why)
		{
			if (!going) {
				return;
			}
			going = false;
			Ghost(false);
			REX::INFO("SeatProof: over after {} frames ({}): {}", frames, a_why, State());
		}
	}

	std::string Command(std::string_view a_args)
	{
		std::istringstream in{ std::string{ a_args } };
		std::string        what;
		in >> what;
		if (what == "sit") {
			return Sit();
		}
		if (what == "up") {
			const auto ref = chair.get();
			return ref && Us() ? std::format("seatproof: activated to get up: {}", ref->ActivateRef(Us(), nullptr, 1, false, false, false)) : "seatproof: no chair";
		}
		if (what == "end") {
			Stop("asked");
			const auto ref = chair.get();
			if (!ref) {
				return "seatproof: no chair";
			}
			SaveGuard::ExcludeOurs(ref.get());
			ref->Disable();
			ref->SetDelete(true);
			chair = {};
			return "seatproof: chair gone";
		}
		if (what == "go") {
			std::string how = "put";
			turn = 0.0f;
			in >> speed >> seconds;
			if (!in) {
				return "seatproof go <units a second> <seconds> [turn] [alone|put|ghost]";
			}
			in >> turn >> how;
			const auto us = Us();
			const auto ref = chair.get();
			if (!us || !ref) {
				return "seatproof: no chair";
			}
			way = how == "alone" ? Way::kAlone : how == "ghost" ? Way::kGhost : Way::kPut;
			at = ref->data.location;
			startZ = at.z;
			risen = 0.0f;
			heading = ref->data.angle.z;
			const auto  away = us->data.location - at;
			const float s = std::sin(heading);
			const float c = std::cos(heading);
			offset[0] = away.x * c - away.y * s;
			offset[1] = away.x * s + away.y * c;
			offset[2] = away.z;
			offsetHeading = us->data.angle.z - heading;
			frames = 0;
			apartMost = drawnMost = 0.0f;
			notSitting = handed = 0;
			began = last = told = Clock::now();
			going = true;
			return std::format("seatproof: going {} at {} for {} s, turning {}: {}", how, speed, seconds, turn, State());
		}
		return State();
	}

	void Frame()
	{
		if (!going) {
			return;
		}
		const auto us = Us();
		const auto ref = chair.get();
		if (!us || !ref) {
			Stop("the chair is gone");
			return;
		}
		const auto  now = Clock::now();
		const float step = (std::min)(std::chrono::duration<float>(now - last).count(), 0.1f);
		last = now;
		// What the engine made of the last frame.
		if (frames > 0) {
			apartMost = (std::max)(apartMost, us->data.location.GetDistance(Seat()));
			const auto a = us->Get3D(false);
			const auto b = ref->Get3D();
			if (a && b) {
				const RE::NiPoint3 figure = a->world.translate - b->world.translate;
				const float        rest = std::sqrt(offset[0] * offset[0] + offset[1] * offset[1] + offset[2] * offset[2]);
				drawnMost = (std::max)(drawnMost, std::abs(std::sqrt(figure.x * figure.x + figure.y * figure.y + figure.z * figure.z) - rest));
			}
		}
		const auto middle = us->currentProcess ? us->currentProcess->middleHigh : nullptr;
		const auto sits = middle ? middle->occupiedFurniture.get() : nullptr;
		notSitting += sits != ref ? 1 : 0;
		if (now - told >= std::chrono::seconds(1)) {
			told = now;
			REX::INFO("SeatProof: {}", State());
			apartMost = drawnMost = 0.0f;
		}
		if (std::chrono::duration<float>(now - began).count() >= seconds) {
			Stop("time is up");
			return;
		}
		heading += turn * std::numbers::pi_v<float> / 180.0f * step;
		at.x += std::sin(heading) * speed * step;
		at.y += std::cos(heading) * speed * step;
		// Up and then level, clear of the houses and hills: only the speed and the cells are looked at.
		risen += risen < RISE ? 300.0f * step : 0.0f;
		at.z = startZ + risen;
		ref->SetLocationOnReference(at);
		ref->SetAngleOnReference({ 0.0f, 0.0f, heading });
		ref->Update3DPosition(true);
		if (way != Way::kAlone) {
			if (way == Way::kGhost) {
				Ghost(true);
			}
			us->SetPosition(Seat(), true);
			us->SetHeading(heading + offsetHeading);
		}
		IntoItsCell(*ref);
		++frames;
	}
}
