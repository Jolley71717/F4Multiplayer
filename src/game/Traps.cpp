#include "game/Traps.h"

#include "game/BaseScripts.h"
#include "game/NpcSync.h"
#include "game/Papyrus.h"
#include "game/Puppets.h"
#include "game/SaveGuard.h"
#include "game/TrapRules.h"
#include "game/WeaponFire.h"
#include "MainThread.h"

#include <algorithm>
#include <format>
#include <optional>
#include <string_view>
#include <unordered_map>

namespace Traps
{
	namespace
	{
		using Clock = TrapRules::Clock;
		using TrapRules::Action;
		using TrapRules::Kind;
		using TrapRules::Phase;
		using namespace std::chrono_literals;

		// How far around our player traps are looked for: the loaded cells (outdoors, five by five of 4096 units).
		constexpr float WATCH_RANGE = 12000.0f;
		constexpr auto  DISCOVER_EVERY = 1s;
		constexpr auto  POLL_EVERY = 250ms;

		struct Watch
		{
			Kind              kind = Kind::kNone;
			Phase             last = Phase::kUnknown;
			Clock::time_point seenSince{};
			RE::NiPoint3      at;
			std::uint32_t     cell = 0;        // the cell it lies in (whether that is still loaded)
			std::uint32_t     interior = 0;    // as the session places it: the interior cell, or the worldspace
			std::uint32_t     worldspace = 0;
			bool              counting = false;  // a mine: its countdown seen started (MineCountdown looked at it)
			TrapRules::PlateWatch plate;             // a pressure plate's
			std::uint32_t     plateFrom = 0;     // the player whose plate set ours off
		};

		struct Shield
		{
			RE::NiPoint3      at;
			Clock::time_point until;
			std::uint32_t     from = 0;
		};

		struct Class
		{
			Kind              kind = Kind::kNone;
			Clock::time_point firstLooked{};
			bool              final = false;  // ClassFinal: not looked at again until the next load, or its cell is back
			std::uint32_t     cell = 0;       // its parent cell when looked at: forgotten once that is no longer loaded
		};

		std::unordered_map<std::uint32_t, Class>             classified;  // references looked at while loaded (kNone: no trap)
		std::unordered_map<std::uint32_t, Watch>             watched;
		std::unordered_map<std::uint32_t, TrapRules::Known>  known;  // the session's spent traps
		std::unordered_map<std::uint32_t, Clock::time_point> activatedByUs;
		std::vector<TrapRules::Fired>                        fired;  // traps that went off here lately (Claims)
		std::vector<TrapRules::Spot>                         mines;  // the armed mines we watch (Claims)
		std::vector<Shield>                                  shields;
		struct Step
		{
			Protocol::TrapState state;
			Clock::time_point   arrived{};
		};
		std::unordered_map<std::uint32_t, Step>              steps;  // friends' pressure plates that went off just now (kSprung)
		std::vector<std::vector<std::uint8_t>>               outgoing;
		Clock::time_point                                    nextDiscover{};
		Clock::time_point                                    nextPoll{};
		std::optional<Clock::time_point>                     inWorldSince;

		std::uint32_t reported = 0, setOffLive = 0, spentQuietly = 0, disarmed = 0, taken = 0, received = 0, claimed = 0, lengthened = 0, plates = 0, platesFor = 0;
		std::uint32_t logged = 0;

		// The dev channel's mine probe (traps probe on|off): each frame, what the engine holds of each watched mine (its
		// countdown, its countdown sound, its flags), logged when it changes and every frame while it counts down, with the
		// actors near it: how a mine's warning ran in each game (how MineCountdown was measured).
		struct Probed
		{
			bool          gone = false;
			bool          counting = false;
			std::uint32_t sound = 0xFFFFFFFF;
			std::uint64_t flags = 0;
		};
		bool                                        probing = false;
		std::unordered_map<std::uint32_t, Probed>   probed;
		std::uint32_t                               probeLogged = 0;

		TrapRules::Spot SpotOf(const RE::NiPoint3& a_at) { return { a_at.x, a_at.y, a_at.z }; }

		// The script object of a trap's script bound to it (or of one that extends it), or null; nothing logged when there
		// is none (Papyrus::BoundObject warns).
		RE::BSTSmartPointer<RE::BSScript::Object> ScriptObject(RE::TESObjectREFR* a_ref, std::string_view a_script)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm || !a_ref) {
				return {};
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), a_ref);
			if (handle == handles.EmptyHandle()) {
				return {};
			}
			const RE::BSFixedString                   name{ a_script };
			RE::BSTSmartPointer<RE::BSScript::Object> object;
			if (!vm->FindBoundObject(handle, name.c_str(), false, object, false)) {
				return {};
			}
			return object;
		}

		// What kind of trap a loaded reference is: a mine (a placed grenade projectile that explodes), or an activator
		// running one of the trap scripts (or one that extends it: a grenade bouquet's TrapGrenadeBouquet extends TrapBase).
		Kind Classify(RE::TESObjectREFR* a_ref)
		{
			const auto base = a_ref->GetObjectReference();
			if (!base) {
				return Kind::kNone;
			}
			if (a_ref->Is(RE::ENUM_FORM_ID::kPGRE)) {
				const auto projectile = base->As<RE::BGSProjectile>();
				return projectile && projectile->data.explosionType ? Kind::kMine : Kind::kNone;
			}
			if (!base->Is(RE::ENUM_FORM_ID::kACTI)) {
				return Kind::kNone;
			}
			// Each trap script looked up by name, first in the base's data (BaseScripts: what the game binds to every reference
			// of it, a type that extends the script included), then bound to the reference (FindBoundObject finds one that
			// extends it too: a script on the reference itself, or a type the VM hadn't loaded when the data was read). Not by
			// walking the bound scripts (ForEachBoundObject): the walk showed only one script of a grenade bouquet a settlement
			// can build, which has workshopobjectscript beside its trap script, and which one changed from one run to the next.
			// Fallout4.esm has no keyword that marks a trap (only TrapGunKeyword* on the gun traps): the scripts are the mark.
			for (const auto& script : TrapRules::SCRIPTS) {
				if (BaseScripts::Has(base, script.name) || ScriptObject(a_ref, script.name)) {
					return script.kind;
				}
			}
			return Kind::kNone;
		}

		// Classify, remembered: once it is known (ClassFinal), it isn't looked at again until the next load.
		Kind KindOf(RE::TESObjectREFR* a_ref, Clock::time_point a_now)
		{
			const auto id = a_ref->GetFormID();
			auto       it = classified.find(id);
			if (it != classified.end() && it->second.final) {
				return it->second.kind;
			}
			if (it == classified.end()) {
				const auto cell = a_ref->GetParentCell();
				it = classified.emplace(id, Class{ Kind::kNone, a_now, false, cell ? cell->GetFormID() : 0 }).first;
			}
			const auto base = a_ref->GetObjectReference();
			it->second.kind = Classify(a_ref);
			it->second.final = TrapRules::ClassFinal(it->second.kind, base && base->Is(RE::ENUM_FORM_ID::kACTI), it->second.firstLooked, a_now);
			return it->second.kind;
		}

		bool CellAttached(std::uint32_t a_cell)
		{
			const auto cell = RE::TESForm::GetFormByID<RE::TESObjectCELL>(a_cell);
			return cell && cell->IsAttached();
		}

		Phase Read(std::uint32_t a_id, const Watch& a_watch)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			if (!ref || ref->IsDeleted() || ref->IsDisabled()) {
				return Phase::kGone;
			}
			if (a_watch.kind == Kind::kMine) {
				return Phase::kArmed;
			}
			const auto object = ScriptObject(ref, TrapRules::ScriptOf(a_watch.kind));
			if (!object) {
				return Phase::kUnknown;
			}
			if (a_watch.kind == Kind::kPlate) {
				return Phase::kArmed;  // up or down: Plates'
			}
			const char* state = object->currentState.c_str();
			return TrapRules::PhaseOf(a_watch.kind, state ? state : "");
		}

		void Log(std::string a_line)
		{
			if (logged < 200) {
				++logged;
				REX::INFO("Traps: {}", a_line);
			}
		}

		template <class... Args>
		bool Call(RE::TESObjectREFR* a_ref, Kind a_kind, std::string_view a_function, Args... a_args)
		{
			return Papyrus::CallMethod(a_ref, TrapRules::ScriptOf(a_kind), a_function, false, a_args...);
		}

		bool GoTo(RE::TESObjectREFR* a_ref, Kind a_kind, std::string_view a_state)
		{
			return Call(a_ref, a_kind, "GoToState", RE::BSFixedString{ a_state });
		}

		// A mine a friend's report spends here goes: turned off first, the way its own disarm leaves it (TrapRules::Spend),
		// its countdown and its beeping stopped. Disabled alone, one whose countdown had started stayed on the HUD's mine
		// warning, which never looks at whether the reference is disabled (TrapRules::HudWarns).
		void Spend(RE::TESObjectREFR* a_ref)
		{
			if (a_ref->Is(RE::ENUM_FORM_ID::kPGRE)) {
				const auto projectile = static_cast<RE::Projectile*>(a_ref);
				const auto spent = TrapRules::Spend(projectile->flags);
				if (TrapRules::HudWarns(projectile->explosionTimer, projectile->flags)) {
					Log(std::format("{:08X} (mine) spent here while counting ({:.2f} s left): off the HUD's mine warning", a_ref->GetFormID(), projectile->explosionTimer));
				}
				projectile->sndCountdown.Stop();  // as its TurnOff does (+E471F0, ID 2237010)
				projectile->explosionTimer = spent.timer;
				projectile->flags = spent.flags;
			}
			a_ref->Disable();
		}

		// Sets a mine's blast off where it lies, as a friend's explosion is placed (WeaponFire), and the mine goes.
		void Blow(RE::TESObjectREFR* a_ref, std::uint32_t a_from)
		{
			const auto base = a_ref->GetObjectReference();
			const auto projectile = base ? base->As<RE::BGSProjectile>() : nullptr;
			if (projectile && projectile->data.explosionType) {
				WeaponFire::SetOffTrapExplosion(projectile->data.explosionType, a_ref->data.location, a_from);
			}
			Spend(a_ref);
		}

		// Does to our trap what was done to the friend's. True once it is done (or there is nothing to do).
		bool Act(std::uint32_t a_id, const Watch& a_watch, Action a_action, std::uint32_t a_from)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			if (!ref) {
				return true;
			}
			const auto kind = a_watch.kind;
			bool       done = true;
			switch (a_action) {
			case Action::kWait:
				return false;
			case Action::kNothing:
				return true;
			case Action::kTake:
				if (kind == Kind::kMine) {
					Spend(ref);
				} else {
					ref->Disable();
				}
				++taken;
				break;
			case Action::kFireLive:
				++setOffLive;
				shields.push_back({ ref->data.location, Clock::now() + TrapRules::CLAIM_WINDOW, a_from });
				fired.push_back({ SpotOf(ref->data.location), Clock::now() });
				WeaponFire::ShieldCopiesNear(ref->data.location, TrapRules::CLAIM_RADIUS, a_from);
				switch (kind) {
				case Kind::kMine:
					Blow(ref, a_from);
					break;
				case Kind::kTripwire:
					done = Call(ref, kind, "Trigger");  // its trip: the sound, the snap, and what it is linked to set off
					break;
				case Kind::kTension:
					done = GoTo(ref, kind, "triggered");  // the same, for a tension trigger
					break;
				case Kind::kTrap:
					done = GoTo(ref, kind, "warn");  // its warning, then FireTrap
					break;
				case Kind::kBearTrap:
					done = GoTo(ref, kind, "Disarming");  // it snaps shut on nobody (no hit in that state)
					break;
				case Kind::kPlate:  // never kept as gone off (Protocol::TrapSupersedes): its steps are Plates'
				case Kind::kNone:
					break;
				}
				break;
			case Action::kFireQuiet:
				++spentQuietly;
				fired.push_back({ SpotOf(ref->data.location), Clock::now() });
				switch (kind) {
				case Kind::kMine:
					Spend(ref);
					break;
				case Kind::kTripwire:
					done = GoTo(ref, kind, "Inactive");  // tripped: shown destroyed (its own onBeginState)
					break;
				case Kind::kTension:
					// Its "triggered" would set off what it is linked to: those come spent on their own. Busy does nothing.
					done = GoTo(ref, kind, "Busy") && Call(ref, kind, "SetDestroyed", true);
					break;
				case Kind::kTrap:
					done = GoTo(ref, kind, "TrapFired") && Call(ref, kind, "SetDestroyed", true);
					break;
				case Kind::kBearTrap:
					done = GoTo(ref, kind, "Disarming");
					break;
				case Kind::kPlate:
				case Kind::kNone:
					break;
				}
				break;
			case Action::kDisarm:
				++disarmed;
				switch (kind) {
				case Kind::kMine:
					Spend(ref);
					break;
				case Kind::kTripwire:
				case Kind::kTension:
					done = GoTo(ref, kind, "Disarmed");  // its own disarmed look (the reward and the XP are in DisarmTrigger, not here)
					break;
				case Kind::kTrap:
					{
						// Not its Disarm state: DisarmTrap gives the disarm's reward and XP to our player. What it ends as instead:
						// destroyed, or gone if the trap is one a disarm takes away.
						const auto object = ScriptObject(ref, TrapRules::ScriptOf(kind));
						const auto disables = object ? object->GetProperty(RE::BSFixedString{ "DisarmDisables" }) : nullptr;
						done = GoTo(ref, kind, "TrapFired") && Call(ref, kind, "SetDestroyed", true);
						if (disables && disables->is<bool>() && RE::BSScript::get<bool>(*disables)) {
							ref->Disable();
						}
						break;
					}
				case Kind::kBearTrap:
					done = GoTo(ref, kind, "Disarming");
					break;
				case Kind::kPlate:
					// How its DisarmTrigger leaves it, without the reward and the XP.
					done = Call(ref, kind, "SetDestroyed", true);
					ref->Disable();
					break;
				case Kind::kNone:
					break;
				}
				break;
			}
			Log(std::format("{:08X} ({}) {} for player {}", a_id, TrapRules::NameOf(kind),
				a_action == Action::kFireLive ? "set off as it went off in their game" : a_action == Action::kFireQuiet ? "spent (it went off in their game)" :
				a_action == Action::kDisarm   ? "disarmed (in their game)" : "taken away (they took it)",
				a_from));
			return done;
		}

		void Discover(RE::PlayerCharacter* a_player, Clock::time_point a_now)
		{
			const auto tes = RE::TES::GetSingleton();
			if (!tes) {
				return;
			}
			// What was looked at in cells no longer loaded is forgotten (looked at afresh when they are back): else every
			// reference a long run passes stays here.
			std::unordered_map<std::uint32_t, bool> attached;
			std::erase_if(classified, [&](const auto& a_entry) {
				const auto [it, added] = attached.try_emplace(a_entry.second.cell, false);
				if (added) {
					it->second = a_entry.second.cell != 0 && CellAttached(a_entry.second.cell);
				}
				return !it->second;
			});
			std::vector<RE::TESObjectREFR*> found;
			std::vector<RE::TESObjectREFR*> laid;  // a mine a player or an NPC laid here: this game's alone, no trap of the world's
			tes->ForEachReferenceInRange(a_player->data.location, WATCH_RANGE, [&](RE::TESObjectREFR* a_ref) {
				if (a_ref && Protocol::IsShareableRef(a_ref->GetFormID())) {
					if (!watched.contains(a_ref->GetFormID())) {
						found.push_back(a_ref);
					}
				} else if (a_ref && a_ref->Is(RE::ENUM_FORM_ID::kPGRE)) {
					laid.push_back(a_ref);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			for (const auto ref : laid) {
				WeaponFire::NoteLaidExplosive(ref);  // after the walk; its blast is reported when it goes off (WeaponFire)
			}
			for (const auto ref : found) {
				const auto id = ref->GetFormID();
				if (ref->IsDeleted() || ref->IsDisabled() || !ref->Get3D() || !ref->GetParentCell()) {
					continue;
				}
				const auto kind = KindOf(ref, a_now);
				if (kind == Kind::kNone) {
					continue;
				}
				const auto cell = ref->GetParentCell();
				Watch watch;
				watch.kind = kind;
				watch.seenSince = a_now;
				watch.at = ref->data.location;
				watch.cell = cell->GetFormID();
				watch.interior = cell->IsInterior() ? cell->GetFormID() : 0;
				watch.worldspace = !cell->IsInterior() && cell->worldSpace ? cell->worldSpace->GetFormID() : 0;
				watch.last = Read(id, watch);
				watched.emplace(id, watch);
			}
		}

		// A spot the engine hands us as no number is told as the world's origin: friends' games refuse the report
		// with it, and what the trap did matters more (far from their copy, it is taken as a state, not replayed).
		Protocol::TrapState ReportOf(std::uint32_t a_id, const Watch& a_watch, std::uint8_t a_state)
		{
			const bool spot = Protocol::InWorld(a_watch.at.x) && Protocol::InWorld(a_watch.at.y) && Protocol::InWorld(a_watch.at.z);
			return { 0, a_id, a_state, a_watch.interior, a_watch.worldspace, spot ? a_watch.at.x : 0.0f, spot ? a_watch.at.y : 0.0f, spot ? a_watch.at.z : 0.0f };
		}

		void Poll(Clock::time_point a_now)
		{
			mines.clear();
			std::erase_if(activatedByUs, [&](const auto& a_entry) { return a_now - a_entry.second > TrapRules::TAKE_WINDOW; });
			std::erase_if(fired, [&](const auto& a_entry) { return a_now - a_entry.when > TrapRules::CLAIM_WINDOW; });
			std::erase_if(steps, [&](const auto& a_entry) { return a_now - a_entry.second.arrived > TrapRules::LIVE_WINDOW; });
			std::erase_if(shields, [&](const auto& a_entry) { return a_now > a_entry.until; });
			for (const auto& shield : shields) {
				WeaponFire::ShieldCopiesNear(shield.at, TrapRules::CLAIM_RADIUS, shield.from);  // its grenades, its shots, for a while
			}
			const bool settledWorld = inWorldSince.has_value();
			for (auto it = watched.begin(); it != watched.end();) {
				const auto id = it->first;
				auto&      watch = it->second;
				if (!CellAttached(watch.cell)) {
					it = watched.erase(it);  // out of the loaded area: looked at afresh when it is back
					continue;
				}
				const auto phase = Read(id, watch);
				const auto entry = known.find(id);
				const auto session = entry != known.end() ? std::optional{ entry->second.state.state } : std::nullopt;
				const bool takenByUs = activatedByUs.contains(id);
				const bool settled = settledWorld && TrapRules::Settled(watch.seenSince, *inWorldSince, a_now);
				if (const auto state = settled ? TrapRules::Change(watch.kind, watch.last, phase, takenByUs, session) : std::nullopt) {
					const auto report = ReportOf(id, watch, *state);
					outgoing.push_back(Protocol::Encode(report));
					TrapRules::Take(known, report, false, a_now);
					known[id].applied = true;
					++reported;
					Log(std::format("{:08X} ({}) {} here: reported", id, TrapRules::NameOf(watch.kind),
						*state == Protocol::TrapState::kFired ? "went off" : *state == Protocol::TrapState::kDisarmed ? "was disarmed" : "was taken"));
				}
				const bool wentOff = (watch.last == Phase::kArmed || watch.last == Phase::kGoing) &&
				                     (phase == Phase::kFired || (phase == Phase::kGone && watch.kind == Kind::kMine && !takenByUs));
				if (wentOff) {
					fired.push_back({ SpotOf(watch.at), a_now });
				}
				if (phase != Phase::kUnknown) {
					watch.last = phase;
				}
				if (watch.kind == Kind::kMine && phase == Phase::kArmed) {
					mines.push_back(SpotOf(watch.at));
				}
				if (const auto it2 = known.find(id); it2 != known.end() && !it2->second.applied && settledWorld) {
					auto&       entry2 = it2->second;
					const auto& state = entry2.state;
					const float distance = watch.at.GetDistance(RE::NiPoint3{ state.x, state.y, state.z });
					const bool  live = TrapRules::Live(entry2.live, entry2.arrived, a_now, distance);
					const auto  action = TrapRules::Decide(state.state, phase, live, TrapRules::Settled(watch.seenSince, *inWorldSince, a_now));
					if (action != Action::kWait && Act(id, watch, action, state.playerId)) {
						entry2.applied = true;
					}
				}
				++it;
			}
		}
	}

	namespace
	{
		float GameSettingFloat(const char* a_name, float a_default)
		{
			const auto settings = RE::GameSettingCollection::GetSingleton();
			const auto setting = settings ? settings->GetSetting(a_name) : nullptr;
			return setting && setting->GetType() == RE::Setting::SETTING_TYPE::kFloat ? setting->GetFloat() : a_default;
		}

		// Who is within the mine's reach, as its countdown starts (TrapRules::MineReach).
		TrapRules::MineReach ReachOf(RE::TESObjectREFR* a_mine, const RE::BGSProjectile& a_record, const RE::PlayerCharacter* a_player)
		{
			constexpr float SLACK = 64.0f;  // the engine measured a stand-in at 96 to 101 units of a frag mine (proximity 100)
			const auto      cell = a_mine->GetParentCell();
			const float     mult = cell && !cell->IsInterior() ? GameSettingFloat("fMineExteriorRadiusMult", 1.6f) : 1.0f;
			const float     reach = a_record.data.explosionProximity * mult + SLACK;
			TrapRules::MineReach found;
			RE::TES::GetSingleton()->ForEachReferenceInRange(a_mine->data.location, reach, [&](RE::TESObjectREFR* a_ref) {
				const auto actor = a_ref && a_ref->Is(RE::ENUM_FORM_ID::kACHR) ? static_cast<RE::Actor*>(a_ref) : nullptr;
				if (!actor || actor == a_player || actor->IsDisabled() || actor->IsDead(false)) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				(Puppets::IsPuppet(actor) ? found.standIn : found.other) = true;
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return found;
		}

		// Each frame: a mine whose countdown has just started here, by a friend's stand-in, is given the countdown the
		// friend's own game runs (TrapRules::MineCountdown). The engine gives the stand-in an NPC's 0.2 s; it has to be
		// seen within that, so every frame.
		void Countdowns(const RE::PlayerCharacter* a_player)
		{
			for (auto& [id, watch] : watched) {
				if (watch.kind != Kind::kMine) {
					continue;
				}
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(id);
				if (!ref || ref->IsDeleted() || ref->IsDisabled() || !ref->Is(RE::ENUM_FORM_ID::kPGRE)) {
					continue;
				}
				const auto projectile = static_cast<RE::Projectile*>(ref);
				const bool counting = projectile->explosionTimer < TrapRules::MINE_IDLE;
				if (!counting || std::exchange(watch.counting, true)) {
					watch.counting = counting;
					continue;
				}
				const auto base = ref->GetObjectReference();
				const auto record = base ? base->As<RE::BGSProjectile>() : nullptr;
				if (!record) {
					continue;
				}
				const float started = projectile->explosionTimer;
				const auto  reach = ReachOf(ref, *record, a_player);
				const auto  countdown = TrapRules::MineCountdown(started, record->data.explosionTimer, GameSettingFloat("fMinesDelayMin", 0.2f), reach);
				if (countdown) {
					projectile->explosionTimer = *countdown;
					++lengthened;
				}
				Log(std::format("{:08X} (mine) counting down here from {:.2f} s{}", id, started,
					countdown ? std::format(": a friend's stand-in set it off, given their game's {:.2f} s", *countdown) :
					reach.standIn ? " (a friend's stand-in in reach, and someone else)" : ""));
			}
		}

		// Whose step holds down a plate that is down (TrapRules::OnPlate).
		TrapRules::Steppers SteppersOf(const RE::TESObjectREFR* a_plate, const RE::PlayerCharacter* a_player)
		{
			std::vector<TrapRules::NearPlate> found;
			const auto                        at = a_plate->data.location;
			const float                       scale = a_plate->refScale / 100.0f;
			RE::TES::GetSingleton()->ForEachReferenceInRange(at, TrapRules::PLATE_REACH * (std::max)(scale, 1.0f), [&](RE::TESObjectREFR* a_ref) {
				const auto actor = a_ref && a_ref->Is(RE::ENUM_FORM_ID::kACHR) ? static_cast<RE::Actor*>(a_ref) : nullptr;
				if (!actor || actor->IsDisabled()) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				const auto session = actor == a_player || Puppets::IsPuppet(actor) ? 0 : NpcSync::SessionId(actor->GetFormID());
				const bool theirs = Puppets::IsPuppet(actor) || (session != 0 && !NpcSync::ActsHere(session));
				const auto& feet = actor->data.location;
				found.push_back({ feet.x - at.x, feet.y - at.y, feet.z - at.z, actor->IsDead(false), theirs });
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return TrapRules::OnPlate(found, a_plate->data.angle.z, scale);
		}

		// Whether a plate is down, from its script; nullopt when that can't be read (yet). The variable holds nothing until
		// something first stepped on it.
		std::optional<bool> PlateDown(RE::TESObjectREFR* a_plate)
		{
			const auto object = ScriptObject(a_plate, TrapRules::ScriptOf(Kind::kPlate));
			const auto lowered = object ? Papyrus::Variable(*object, "PlateLoweredActual") : nullptr;
			if (!lowered) {
				return std::nullopt;
			}
			return lowered->is<bool>() && RE::BSScript::get<bool>(*lowered);
		}

		// Plays one of the plate's two animations, by the property that names it.
		void PlatePlays(RE::TESObjectREFR* a_plate, std::string_view a_property, std::string_view a_default)
		{
			const auto object = ScriptObject(a_plate, TrapRules::ScriptOf(Kind::kPlate));
			const auto name = object ? Papyrus::Variable(*object, a_property) : nullptr;
			Call(a_plate, Kind::kPlate, "PlayAnimation", name && name->is<RE::BSFixedString>() ? RE::BSScript::get<RE::BSFixedString>(*name) : RE::BSFixedString{ a_default });
		}

		// What the plate's own script does as it comes up: Activate(self, True). Default processing only: ActivateRef (+5144B0,
		// ID 2201147) then sends the plate no OnActivate (the jump at +5147D8, past SendActivate), which would press it again,
		// and goes on to activate each reference linked to it (+5650F0, ID 2202689).
		bool SetOffLinked(RE::TESObjectREFR* a_plate)
		{
			const auto self = ScriptObject(a_plate, TrapRules::ScriptOf(Kind::kPlate));
			return self && Papyrus::CallOn(self, "Activate", [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
				a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 2 };
				a_out[0] = self;
				a_out[1] = true;
			});
		}

		// Each frame, as somebody running over a plate is on it for less than a poll: which of ours went off, told to the
		// others, and friends' that went off set off here (the rules: TrapRules::PlateWatch).
		void Plates(const RE::PlayerCharacter* a_player, Clock::time_point a_now, bool a_poll)
		{
			for (auto& [id, watch] : watched) {
				if (watch.kind != Kind::kPlate) {
					continue;
				}
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(id);
				if (!ref || ref->IsDeleted() || ref->IsDisabled() || known.contains(id)) {
					watch.plate = {};  // disarmed: it goes off no more
					continue;
				}
				const auto down = PlateDown(ref);
				if (!down) {
					continue;
				}
				const bool settled = TrapRules::Settled(watch.seenSince, *inWorldSince, a_now);
				const auto near = *down && (a_poll || !watch.plate.down) ? SteppersOf(ref, a_player) : TrapRules::Steppers{};
				if (TrapRules::SeePlate(watch.plate, *down, near, settled, a_now)) {
					outgoing.push_back(Protocol::Encode(ReportOf(id, watch, Protocol::TrapState::kSprung)));
					++plates;
					Log(std::format("{:08X} (pressure plate) went off here: reported", id));
				}
				if (!settled) {
					continue;
				}
				if (const auto step = steps.find(id); step != steps.end()) {
					const auto& state = step->second.state;
					if (TrapRules::Live(true, step->second.arrived, a_now, watch.at.GetDistance(RE::NiPoint3{ state.x, state.y, state.z }))) {
						TrapRules::TellPlate(watch.plate, a_now);
						watch.plateFrom = state.playerId;
					}
					steps.erase(step);
				}
				const auto action = TrapRules::PlateDue(watch.plate, a_now);
				if (action == TrapRules::PlateAction::kNothing) {
					continue;
				}
				if (action == TrapRules::PlateAction::kLower) {
					PlatePlays(ref, "TriggerAnim", "Stage2");
					continue;
				}
				if (action == TrapRules::PlateAction::kRaise) {
					PlatePlays(ref, "ResetAnim", "Stage1");
				}
				// What it sets off is the friend's, as a trap set off for theirs (Act).
				shields.push_back({ watch.at, a_now + TrapRules::CLAIM_WINDOW, watch.plateFrom });
				WeaponFire::ShieldCopiesNear(watch.at, TrapRules::CLAIM_RADIUS, watch.plateFrom);
				const bool done = SetOffLinked(ref);
				++platesFor;
				Log(std::format("{:08X} (pressure plate) {} for player {}", id, done ? "set off as it went off in their game" : "could not be set off", watch.plateFrom));
			}
		}

		void ProbeFrame(RE::PlayerCharacter* a_player)
		{
			for (const auto& [id, watch] : watched) {
				if (watch.kind != Kind::kMine) {
					continue;
				}
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(id);
				Probed     now;
				float      timer = 0.0f, blink = 0.0f, age = 0.0f;
				if (!ref || ref->IsDeleted() || ref->IsDisabled() || !ref->Is(RE::ENUM_FORM_ID::kPGRE)) {
					now.gone = true;
				} else {
					const auto projectile = static_cast<RE::Projectile*>(ref);
					timer = projectile->explosionTimer;
					blink = projectile->blinkTimer;
					age = projectile->age;
					now.counting = timer < TrapRules::MINE_IDLE;
					now.sound = projectile->sndCountdown.soundID;
					now.flags = projectile->flags;
				}
				auto [it, added] = probed.try_emplace(id, now);
				const auto& was = it->second;
				if (!added && !now.counting && was.gone == now.gone && was.counting == now.counting && was.sound == now.sound && was.flags == now.flags) {
					continue;
				}
				it->second = now;
				if (probeLogged >= 400) {
					continue;
				}
				++probeLogged;
				std::string near;
				if (!now.gone) {
					RE::TES::GetSingleton()->ForEachReferenceInRange(ref->data.location, 1500.0f, [&](RE::TESObjectREFR* a_ref) {
						if (a_ref && a_ref->Is(RE::ENUM_FORM_ID::kACHR)) {
							near += std::format(" {:08X}@{:.0f}", a_ref->GetFormID(), a_ref->data.location.GetDistance(ref->data.location));
						}
						return RE::BSContainer::ForEachResult::kContinue;
					});
				}
				REX::INFO("Traps: probe {:08X}{} gone={} timer={:.3f} blink={:.3f} age={:.2f} sound={:X} flags={:X} player@{:.0f} actors:{}", id, added ? " (first)" : "", now.gone,
					timer, blink, age, now.sound, now.flags, a_player->data.location.GetDistance(watch.at), near.empty() ? " none" : near);
			}
		}
	}

	std::string Probe(bool a_on)
	{
		probing = a_on;
		probed.clear();
		probeLogged = 0;
		REX::INFO("Traps: probe {}", a_on ? "on" : "off");  // a mark in each game's log, sent to both at once (clock offset)
		return a_on ? "probing the watched mines each frame" : "probe off";
	}

	void Frame()
	{
		MainThread::Assert("Traps::Frame");
		const auto now = Clock::now();
		if (!inWorldSince) {
			inWorldSince = now;
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->GetParentCell()) {
			return;
		}
		Countdowns(player);
		if (probing) {
			ProbeFrame(player);
		}
		if (now >= nextDiscover) {
			nextDiscover = now + DISCOVER_EVERY;
			Discover(player, now);
		}
		Plates(player, now, now >= nextPoll);
		if (now >= nextPoll) {
			nextPoll = now + POLL_EVERY;
			Poll(now);
		}
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void Apply(const Protocol::TrapStates& a_traps)
	{
		const auto now = Clock::now();
		for (const auto& trap : a_traps.traps) {
			if (trap.state == Protocol::TrapState::kSprung) {
				++received;
				if (!known.contains(trap.refId)) {
					steps.insert_or_assign(trap.refId, Step{ trap, now });
				}
				continue;
			}
			if (TrapRules::Take(known, trap, a_traps.live, now)) {
				++received;
				if (a_traps.live) {
					Log(std::format("{:08X} {} in player {}'s game", trap.refId,
						trap.state == Protocol::TrapState::kFired ? "went off" : trap.state == Protocol::TrapState::kDisarmed ? "was disarmed" : "was taken", trap.playerId));
				}
			}
		}
	}

	void OnPlayerActivated(std::uint32_t a_ref)
	{
		activatedByUs[a_ref] = Clock::now();
	}

	bool IsTrap(RE::TESObjectREFR* a_ref)
	{
		if (!a_ref) {
			return false;
		}
		if (!a_ref->Get3D() || a_ref->IsDeleted()) {
			return false;
		}
		const auto kind = KindOf(a_ref, Clock::now());
		return kind != Kind::kNone && kind != Kind::kMine;
	}

	bool Claims(const RE::NiPoint3& a_at, bool a_byActor)
	{
		if (!TrapRules::Claims(fired, mines, SpotOf(a_at), Clock::now(), a_byActor)) {
			return false;
		}
		++claimed;
		return true;
	}

	void OnGameLoaded()
	{
		// The loaded world's traps are the save's: every spent one is looked at again, and nothing just seen is a change.
		watched.clear();
		classified.clear();
		activatedByUs.clear();
		fired.clear();
		mines.clear();
		shields.clear();
		steps.clear();
		inWorldSince.reset();
		for (auto& [id, entry] : known) {
			entry.applied = false;
			entry.live = false;
		}
	}

	void Reset()
	{
		OnGameLoaded();
		known.clear();
		outgoing.clear();
	}

	std::string Describe()
	{
		return std::format("traps={}/{} sent={} got={} live={} quiet={} disarmed={} taken={} blasts={} countdowns={} plates={}/{}", watched.size(), known.size(), reported, received, setOffLive,
			spentQuietly, disarmed, taken, claimed, lengthened, plates, platesFor);
	}

	std::string List()
	{
		std::string out;
		const auto  phaseName = [](Phase a_phase) {
			switch (a_phase) {
			case Phase::kArmed:
				return "armed";
			case Phase::kGoing:
				return "going";
			case Phase::kFired:
				return "fired";
			case Phase::kDisarmed:
				return "disarmed";
			case Phase::kGone:
				return "gone";
			case Phase::kUnknown:
				break;
			}
			return "unknown";
		};
		for (const auto& [id, watch] : watched) {
			const auto entry = known.find(id);
			out += std::format("{}{:08X} {} {} at ({:.0f},{:.0f},{:.0f}){}", out.empty() ? "" : "; ", id, TrapRules::NameOf(watch.kind), watch.plate.down ? "down" : phaseName(watch.last), watch.at.x, watch.at.y,
				watch.at.z, entry == known.end() ? "" : std::format(" session: {} by player {}{}", entry->second.state.state, entry->second.state.playerId, entry->second.applied ? " (done)" : ""));
		}
		return out.empty() ? "no traps watched" : out;
	}

	std::string Why(std::uint32_t a_ref)
	{
		const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
		if (!ref) {
			return std::format("{:08X}: no such reference", a_ref);
		}
		const auto  base = ref->GetObjectReference();
		std::string out = std::format("{:08X} base={:08X} type={} 3d={} disabled={}", a_ref, base ? base->GetFormID() : 0, base ? static_cast<int>(base->GetFormType()) : -1,
			ref->Get3D() != nullptr, ref->IsDisabled());
		if (const auto it = classified.find(a_ref); it != classified.end()) {
			out += std::format(" taken for {} ({}, first looked {} s ago)", TrapRules::NameOf(it->second.kind), it->second.final ? "final" : "looked at again",
				std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - it->second.firstLooked).count());
		} else {
			out += " not looked at";
		}
		out += watched.contains(a_ref) ? ", watched" : ", not watched";
		const auto game = RE::GameVM::GetSingleton();
		const auto vm = game ? game->GetVM() : nullptr;
		if (!vm) {
			return out + "; no script VM";
		}
		const auto& handles = vm->GetObjectHandlePolicy();
		const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), ref);
		if (handle == handles.EmptyHandle()) {
			return out + "; no script handle";
		}
		// The bound scripts walked twice, the walker answering kContinue, then kStop (how many each walk sees), and each trap
		// script looked up by name.
		std::string scripts;
		int         seen = 0;
		auto        result = RE::BSContainer::ForEachResult::kContinue;
		const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
			++seen;
			if (result == RE::BSContainer::ForEachResult::kContinue) {
				std::string chain;
				for (RE::BSTSmartPointer type{ a_object ? a_object->type.get() : nullptr }; type; type = type->parentTypeInfo) {
					const char* name = type->GetName();
					chain += std::format("{}{}", chain.empty() ? "" : "<", name ? name : "?");
				}
				const char* state = a_object ? a_object->currentState.c_str() : nullptr;
				scripts += std::format("{}{} [{}]", scripts.empty() ? "" : ", ", chain, state ? state : "");
			}
			return result;
		} };
		vm->ForEachBoundObject(handle, visit);
		const int seenContinuing = std::exchange(seen, 0);
		result = RE::BSContainer::ForEachResult::kStop;
		vm->ForEachBoundObject(handle, visit);
		std::string found;
		for (const auto& script : TrapRules::SCRIPTS) {
			found += std::format(" {}={}", script.name, ScriptObject(ref, script.name) ? "bound" : "no");
		}
		return out + std::format("; handle {:X}, walk (kContinue) saw {}: {}; walk (kStop) saw {}; looked up:{}", handle, seenContinuing, scripts.empty() ? "none" : scripts, seen,
			found);
	}
}
