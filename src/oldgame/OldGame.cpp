#include "oldgame/OldGame.h"

#include "Config.h"
#include "FrameDriver.h"
#include "IniFile.h"
#include "JoinProof.h"
#include "Log.h"
#include "MainThread.h"
#include "Name.h"
#include "NestedPump.h"
#include "Platform.h"
#include "Protocol.h"
#include "Redact.h"
#include "Startup.h"
#include "Text.h"
#include "WelcomeGate.h"
#include "game/DrawMatch.h"
#include "game/Drop3D.h"
#include "game/Hud.h"
#include "game/MirrorGait.h"
#include "game/MoveSync.h"
#include "game/StateBuffer.h"
#include "game/UiAddressEntry.h"
#include "game/UiKeyNames.h"
#include "game/WeaponOut.h"
#include "net/Identity.h"
#include "net/NameChoice.h"
#include "net/NetClient.h"
#include "net/Refusals.h"
#include "oldgame/Activate.h"
#include "oldgame/Enemies.h"
#include "oldgame/Engine.h"
#include "oldgame/Gear.h"
#include "oldgame/HostOptions.h"
#include "oldgame/Menu.h"
#include "oldgame/OldGameRules.h"
#include "oldgame/Parts.h"
#include "oldgame/Rolls.h"
#include "steam/Steam.h"
#include "steam/SteamTransport.h"

#include <Windows.h>

#include <map>
#include <mutex>

// wingdi.h defines ERROR, which collides with REX::ERROR.
#undef ERROR

namespace OldGame
{
	namespace
	{
		using Clock = OldGameRules::Clock;
		using namespace std::chrono_literals;

		constexpr auto          SEND_INTERVAL = 33ms;
		constexpr auto          GEAR_INTERVAL = 1s;  // between two looks at what our player wears
		constexpr auto          RECONNECT_DELAY = 5s;
		constexpr auto          FRAME_GAP = 4ms;      // at most one frame's work in this long (the driver ticks every millisecond)
		constexpr auto          REPOST_AFTER = 2s;    // a frame message that got lost
		constexpr auto          IDLE_REFRESH = 2s;    // the engine picks an actor's package anew now and then
		constexpr auto          PLACE_AGAIN = 5s;     // between two tries at one friend's stand-in
		constexpr auto          DELETE_AFTER = 2s;    // a disable is queued: the reference is marked deleted once its 3D is gone
		constexpr auto          SAVE_LIMIT = 30s;     // a save whose end was never told
		constexpr auto          LOCK_LIMIT = 2s;      // a save on another thread waits this long for a frame of ours to end
		constexpr std::uint32_t SETTLER_FEMALE = 0x0020A578;
		constexpr std::uint32_t SETTLER_MALE = 0x0020A57B;

		struct Friend
		{
			std::string         name;
			std::uint32_t       appearance = 0;
			StateBuffer::Buffer states;
			RE::ObjectRefHandle actor;
			std::uint32_t       formId = 0;
			std::string         shownName;  // what the stand-in is called in the game
			OldGameRules::Legs  legs;
			Gear::Worn          worn;
			Clock::time_point   nextIdle{};
			Clock::time_point   nextTry{};
			std::uint32_t       crouchLines = 0;  // changes and resends seen, for the log's limit
			std::uint32_t       resendLines = 0;
		};

		// A stand-in on its way out: disabled, then marked deleted.
		struct Grave
		{
			RE::ObjectRefHandle actor;
			std::uint32_t       formId = 0;
			Clock::time_point   since{};
		};

		// One of ours kept out of the save under way (BeforeSave).
		struct Kept
		{
			RE::NiPointer<RE::TESObjectREFR> ref;
			std::uint32_t                    formId = 0;
		};

		// The session and the stand-ins are under this lock: a frame's work holds it, and so do the save and load messages
		// (which may come on another thread) and the end. Recursive, because an engine call in a frame may send such a message.
		std::recursive_timed_mutex lock;

		std::map<std::uint32_t, Friend> friends;
		std::vector<Grave>              graves;
		std::vector<Kept>               kept;

		// Never deleted: their destructors wait for a thread, which can't be done while the game unloads our DLL. Done() disconnects.
		NetClient*        byAddress = nullptr;
		SteamClient*      overSteam = nullptr;
		ClientConnection* client = nullptr;  // the one of the two that target needs
		// The server in this game while we host, or null. Deleted only by StopServer, for the same reason.
		Server*  hosted = nullptr;
		bool     steamOn = false;  // sTransport wants it. Whether it is there: Steam::Available
		Refusals refusals;

		Protocol::Hello   sentHello;
		JoinProof::Joiner joiner;
		std::uint32_t     contentHash = 0;
		std::uint32_t     localId = 0;
		std::uint32_t     sequence = 0;
		bool              welcomed = false;
		bool              removed = false;  // turned away for good: not tried again this run
		bool              unproven = false;  // the server did not prove the password: left after the poll
		bool              failureTold = false;
		bool              loading = false;  // from a load's start to its end
		Clock::time_point savingSince{};    // a save under way, or zero
		Clock::time_point nextConnect{};
		Clock::time_point nextSend{};
		Clock::time_point nextGear{};
		std::optional<Protocol::Equipment> toldGear;  // what the others in this session were told our player wears
		std::string       target;             // the server to be in: the ini's, one joined from the menu, a friend's game over Steam, or our own
		bool              fromMenu = false;   // that one is kept among the recent addresses once it lets us in
		bool              menuOn = false;     // the parts beside the core, set at load
		bool              namesOn = false;
		bool              useKeyOn = false;
		bool              gearOn = false;
		bool              enemiesOn = false;
		bool              rollsOn = false;
		RE::NiPoint3      lastPosition;
		Clock::time_point lastPositionAt{};

		std::atomic<HWND>              window{ nullptr };
		std::atomic<LONG_PTR>          originalProc{ 0 };
		std::atomic<UINT>              frameMessage{ 0 };
		std::atomic<bool>              posted{ false };
		std::atomic<Clock::time_point> postedAt{};
		std::atomic<Clock::time_point> workedAt{};
		std::atomic<bool>              ended{ false };
		bool                           inFrame = false;   // main thread only
		bool                           loopSeen = false;  // main thread only
		std::uint32_t                  strangers = 0;     // main thread only: frame messages from outside the game's own loop
		OldGameRules::HoldLog          holdLog;
		std::uint32_t                  holds = 0;  // times it began, for the log's limit

		RE::PlayerCharacter* Player()
		{
			return RE::PlayerCharacter::GetSingleton();
		}

		// Our player is in the world: a cell, and a body in it (neither at the main menu, no body in a loading screen).
		bool InWorld()
		{
			const auto player = Player();
			return player && player->parentCell && player->Get3D();
		}

		OldGameRules::Spot SpotOf(const RE::TESObjectREFR& a_ref)
		{
			const auto  cell = a_ref.parentCell;
			const auto& at = a_ref.data.location;
			if (!cell) {
				return {};
			}
			const bool inside = cell->IsInterior();
			return { inside ? cell->GetFormID() : 0, !inside && cell->worldSpace ? cell->worldSpace->GetFormID() : 0, at.x, at.y, at.z };
		}

		// a_logged names nobody: players attach the log to public bug reports.
		void Say(const std::string& a_shown, std::string_view a_logged)
		{
			REX::INFO("Old game: {}", Redact::OneLine(a_logged));
			Hud::Notify(a_shown);
		}

		void Notify(std::string_view a_key, std::initializer_list<Text::Arg> a_args = {})
		{
			Say(Text::Format(a_key, a_args), Text::FormatEnglish(a_key, a_args));
		}

		// ---- stand-ins ----

		RE::Actor* ActorOf(const RE::NiPointer<RE::TESObjectREFR>& a_ref)
		{
			return a_ref && a_ref->GetFormType() == RE::ENUM_FORM_ID::kACHR ? static_cast<RE::Actor*>(a_ref.get()) : nullptr;
		}

		// Takes a friend's stand-in out of the world.
		void Bury(Friend& a_friend, Clock::time_point a_now)
		{
			if (const auto ref = a_friend.actor.get(); ref && ref->GetFormID() == a_friend.formId) {
				Drop3D::Hold(ref.get());  // the engine drops its 3D in a task of its own (Parts.h)
				ref->Disable();
				graves.push_back({ a_friend.actor, a_friend.formId, a_now });
			} else {
				Activate::Remove(a_friend.formId);
			}
			a_friend.actor = {};
			a_friend.formId = 0;
			a_friend.legs = {};
		}

		void Graves(Clock::time_point a_now)
		{
			std::erase_if(graves, [&](const Grave& a_grave) {
				const auto ref = a_grave.actor.get();
				if (!ref || ref->GetFormID() != a_grave.formId) {
					Activate::Remove(a_grave.formId);  // the number may be another's by now
					return true;
				}
				if (a_now - a_grave.since < DELETE_AFTER || ref->Get3D()) {
					Drop3D::Hold(ref.get());  // for as long as it has any
					return false;
				}
				ref->SetDelete(true);
				Engine::ClearChanges(a_grave.formId);  // marking it deleted made a record of the change
				Activate::Remove(a_grave.formId);
				return true;
			});
		}

		// It neither walks off nor fights, can't be killed for good, and says nothing. The engine may set any of these again.
		void Settle(RE::Actor& a_actor, Friend& a_friend, Clock::time_point a_now)
		{
			using Flag = RE::Actor::BOOL_FLAGS;
			a_actor.boolFlags.set(Flag::kMovementBlocked, Flag::kAttackingDisabled, Flag::kEssential);
			a_actor.boolFlags.reset(Flag::kCanSpeak);
			if (a_now >= a_friend.nextIdle) {
				a_friend.nextIdle = a_now + IDLE_REFRESH;
				a_actor.InitiateDoNothingPackage();
			}
		}

		void Place(std::uint32_t a_id, Friend& a_friend, const Protocol::PlayerState& a_state, Clock::time_point a_now)
		{
			if (a_now < a_friend.nextTry) {
				return;
			}
			a_friend.nextTry = a_now + PLACE_AGAIN;
			// Only the two settlers the mod itself uses are placed on a friend's word.
			const auto look = a_friend.appearance == SETTLER_MALE ? SETTLER_MALE : SETTLER_FEMALE;
			const auto base = Engine::FormById(look);
			if (!base || base->GetFormType() != RE::ENUM_FORM_ID::kNPC_) {
				REX::WARN("Old game: the settler {:08X} is not in this game, so player {} can't be shown", look, a_id);
				return;
			}
			const auto cell = Player()->parentCell;
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!cell || !handler) {
				return;
			}
			RE::NEW_REFR_DATA data;
			data.location = { a_state.x, a_state.y, a_state.z };
			data.direction = { 0.0f, 0.0f, a_state.heading };
			data.object = static_cast<RE::TESNPC*>(base);
			data.interior = cell->IsInterior() ? cell : nullptr;
			data.world = cell->IsInterior() ? nullptr : cell->worldSpace;
			data.clearStillLoadingFlag = true;
			const auto handle = handler->CreateReferenceAtLocation(data);
			const auto ref = handle.get();
			const auto actor = ActorOf(ref);
			if (!actor) {
				REX::WARN("Old game: player {}'s stand-in could not be placed", a_id);
				return;
			}
			a_friend.actor = handle;
			a_friend.formId = actor->GetFormID();
			a_friend.legs = {};
			a_friend.nextIdle = {};
			a_friend.shownName.clear();
			Gear::Placed(a_friend.worn);
			if (const auto placedFrom = actor->GetObjectReference(); useKeyOn && placedFrom) {
				Activate::Add(a_friend.formId, *placedFrom);
			}
			Settle(*actor, a_friend, a_now);
			REX::INFO("Old game: player {}'s stand-in is {:08X}", a_id, a_friend.formId);
		}

		void Move(RE::Actor& a_actor, Friend& a_friend, const Protocol::PlayerState& a_state, Clock::time_point a_now)
		{
			a_actor.SetPosition({ a_state.x, a_state.y, a_state.z }, true);
			a_actor.SetHeading(a_state.heading);

			// The legs. The engine writes a graph's Speed and Direction from the actor's process on every animation update
			// (game/GraphChannels.h), so both are told: the process, which the engine reads, and the graph for this frame.
			const float speed = std::clamp(a_state.speed, 0.0f, OldGameRules::JUMPED);
			const bool  moving = speed >= OldGameRules::MOVING;
			const float direction = moving ? Protocol::UnpackDirection(a_state.direction) : 0.0f;
			// Crouched with the weapon away, the Speed their own graph plays at that pace (Gait::GraphSpeed), or the legs all
			// but stop.
			const bool  sneaking = (a_state.flags & Protocol::kSneaking) != 0;
			const auto  weapon = DrawMatch::StateOf(std::to_underlying(static_cast<const RE::ActorState&>(a_actor).weaponState));
			const bool  weaponAway = weapon == DrawMatch::State::kSheathed || weapon == DrawMatch::State::kWantToDraw;
			const float graphSpeed = moving ? Gait::GraphSpeed(speed, Gait::OwnersSneak(true, false, true, sneaking, weaponAway)) : 0.0f;
			if (const auto process = a_actor.currentProcess; process && process->middleHigh) {
				process->middleHigh->desiredSpeed = graphSpeed;
				process->middleHigh->rotation.z = direction * 2.0f * std::numbers::pi_v<float>;
			}
			if (!a_actor.Get3D()) {
				return;  // no graph yet
			}
			// Never destroyed: a string let go of as the game exits would call into an engine that is gone.
			static const RE::BSFixedString& speedVar = *new RE::BSFixedString{ "Speed" };
			static const RE::BSFixedString& directionVar = *new RE::BSFixedString{ "Direction" };
			static const RE::BSFixedString& moveStart = *new RE::BSFixedString{ "moveStart" };
			static const RE::BSFixedString& moveStop = *new RE::BSFixedString{ "moveStop" };
			const auto graph = static_cast<RE::IAnimationGraphManagerHolder*>(&a_actor);
			graph->SetGraphVariableFloat(speedVar, graphSpeed);
			graph->SetGraphVariableFloat(directionVar, direction);

			// The gait and the stance, which a graph enters by its sync variables and nothing else tells it (as
			// Puppets::DriveAnimation has it for 1.11): walk or run, standing or crouched, facing the way it goes. Set before the start.
			auto&      legs = a_friend.legs;
			const bool otherGait = legs.Pace(speed, a_state.moveMode, a_now);
			static const RE::BSFixedString& gaitVar = *new RE::BSFixedString{ MirrorGait::GAIT_VARIABLE };
			static const RE::BSFixedString& weaponGaitVar = *new RE::BSFixedString{ MirrorGait::WEAPON_GAIT_VARIABLE };
			static const RE::BSFixedString& sneakGaitVar = *new RE::BSFixedString{ MirrorGait::SNEAK_GAIT_VARIABLE };
			static const RE::BSFixedString& inSneakVar = *new RE::BSFixedString{ "iIsInSneak" };
			static const RE::BSFixedString& isSneakingVar = *new RE::BSFixedString{ "bIsSneaking" };
			static const RE::BSFixedString& idleVar = *new RE::BSFixedString{ MirrorGait::IDLE_VARIABLE };
			static const RE::BSFixedString& walkRate = *new RE::BSFixedString{ MirrorGait::WALK_RATE };
			static const RE::BSFixedString& runRate = *new RE::BSFixedString{ MirrorGait::RUN_RATE };
			static const RE::BSFixedString& weaponWalkRate = *new RE::BSFixedString{ MirrorGait::WEAPON_WALK_RATE };
			static const RE::BSFixedString& weaponRunRate = *new RE::BSFixedString{ MirrorGait::WEAPON_RUN_RATE };

			// Told first, so the engine's own update means the same as the graph (Legs::Stance). For the log, what was there
			// before this frame's writes.
			const auto crouch = legs.Stance(sneaking);
			const auto tell = legs.Next(speed, a_now);
			const bool resends = sneaking && tell == OldGameRules::Legs::Tell::kStillMoving;
			const bool logged = (crouch.tell && OldGameRules::Loggable(++a_friend.crouchLines, 40)) || (resends && OldGameRules::Loggable(++a_friend.resendLines, 20));
			std::string line;
			if (logged) {
				std::int32_t inSneak = 0;
				bool         isSneaking = false;
				const bool   hasInSneak = graph->GetGraphVariableImplInt(inSneakVar, inSneak);
				const bool   hasIsSneaking = graph->GetGraphVariableImplBool(isSneakingVar, isSneaking);
				const auto&  state = static_cast<const RE::ActorState&>(a_actor);
				line = std::format("before: iIsInSneak={} bIsSneaking={} stance={} forceSneak={}; sent:", hasInSneak ? std::to_string(inSneak) : "none",
					!hasIsSneaking ? "none" : isSneaking ? "1" : "0", std::uint32_t{ state.stance }, std::uint32_t{ state.forceSneak });
			}
			// Every event goes through here, so that the line has what the graph answered.
			const auto send = [&](const RE::BSFixedString& a_event) {
				const bool taken = graph->NotifyAnimationGraphImpl(a_event);
				if (logged) {
					line += std::format(" {}={}", a_event.c_str(), taken ? "taken" : "refused");
				}
				return taken;
			};
			static_cast<RE::ActorState&>(a_actor).forceSneak = crouch.meant ? 1 : 0;
			graph->SetGraphVariableInt(gaitVar, Gait::SyncValue(legs.gait));
			graph->SetGraphVariableInt(weaponGaitVar, Gait::WeaponState(legs.gait));
			graph->SetGraphVariableInt(sneakGaitVar, Gait::WeaponState(legs.gait));
			graph->SetGraphVariableInt(inSneakVar, sneaking ? 1 : 0);
			graph->SetGraphVariableInt(idleVar, moving ? 1 : 0);
			if (moving) {
				graph->SetGraphVariableFloat(walkRate, Gait::Playback(legs.gaitSpeed, Gait::WALK_CLIP));
				graph->SetGraphVariableFloat(runRate, Gait::Playback(legs.gaitSpeed, Gait::RUN_CLIP));
				graph->SetGraphVariableFloat(weaponWalkRate, Gait::Playback(legs.gaitSpeed, Gait::WEAPON_WALK_CLIP));
				graph->SetGraphVariableFloat(weaponRunRate, Gait::Playback(legs.gaitSpeed, Gait::WEAPON_RUN_CLIP));
			}
			bool taken = false;
			if (tell != OldGameRules::Legs::Tell::kNothing) {
				if (tell == OldGameRules::Legs::Tell::kStart && sneaking) {
					static const RE::BSFixedString& setOff = *new RE::BSFixedString{ MoveSync::NamesOf(MoveSync::Event::kStart, true).first };
					send(setOff);  // what the weapon-away crouch sets off on, moveStart does not (MoveSync.h)
				}
				taken = send(moving ? moveStart : moveStop);
			}
			if (OldGameRules::Legs::SendGait(tell, taken, moving, otherGait)) {
				static const RE::BSFixedString& walk = *new RE::BSFixedString{ Gait::Event(Gait::Kind::kWalk) };
				static const RE::BSFixedString& run = *new RE::BSFixedString{ Gait::Event(Gait::Kind::kRun) };
				static const RE::BSFixedString& weaponWalk = *new RE::BSFixedString{ Gait::WeaponEvent(Gait::Kind::kWalk) };
				static const RE::BSFixedString& weaponRun = *new RE::BSFixedString{ Gait::WeaponEvent(Gait::Kind::kRun) };
				const bool                      walks = legs.gait == Gait::Kind::kWalk;
				send(walks ? walk : run);  // the graph in use takes its own one and refuses the other
				send(walks ? weaponWalk : weaponRun);
				if (sneaking) {
					static const RE::BSFixedString& sneakWalk = *new RE::BSFixedString{ Gait::SneakEvent(Gait::Kind::kWalk) };
					static const RE::BSFixedString& sneakRun = *new RE::BSFixedString{ Gait::SneakEvent(Gait::Kind::kRun) };
					send(walks ? sneakWalk : sneakRun);
				}
			}
			// After the legs, so a crouch taken on the move goes on moving (iSyncIdleLocomotion above).
			if (crouch.tell) {
				static const RE::BSFixedString& sneakStart = *new RE::BSFixedString{ "sneakStart" };
				static const RE::BSFixedString& sneakStop = *new RE::BSFixedString{ "sneakStop" };
				send(sneaking ? sneakStart : sneakStop);
			}
			if (logged) {
				REX::INFO("Old game: stand-in {:08X} {} ({}); {}", a_actor.GetFormID(), sneaking ? "crouches" : "stands", crouch.tell ? "changed" : "told again", line);
			}
		}

		void StandIns(Clock::time_point a_now)
		{
			const auto us = SpotOf(*Player());
			for (auto& [id, other] : friends) {
				other.states.Frame(a_now);
				const auto at = other.states.Sample(a_now);
				const auto ref = other.actor.get();
				auto       actor = ActorOf(ref);
				if (other.formId != 0 && (!actor || actor->GetFormID() != other.formId)) {
					REX::INFO("Old game: player {}'s stand-in {:08X} is gone (its cell unloaded)", id, other.formId);
					Activate::Remove(other.formId);
					other.actor = {};
					other.formId = 0;
					actor = nullptr;
				}
				if (actor && other.worn.hold.Holds(a_now)) {
					Drop3D::Hold(actor);
				}
				const bool show = at && OldGameRules::ShowsHere(us, { at->state.cell, at->state.worldspace, at->state.x, at->state.y, at->state.z }, actor != nullptr);
				if (!show) {
					Bury(other, a_now);
				} else if (!actor) {
					Place(id, other, at->state, a_now);
				} else {
					Settle(*actor, other, a_now);
					// As RemotePlayers names one on the current game: what the crosshair says over it.
					if (namesOn && other.shownName != other.name && actor->extraList) {
						actor->extraList->SetOverrideName(other.name.c_str());
						other.shownName = other.name;
					}
					if (gearOn) {
						Gear::Frame(*actor, other.worn, (at->state.flags & Protocol::kWeaponDrawn) != 0, a_now);
					}
					Move(*actor, other, at->state, a_now);
				}
			}
		}

		// ---- the session ----

		void ReadLoadOrder()
		{
			std::vector<std::string> full;
			std::vector<std::string> light;
			if (const auto data = RE::TESDataHandler::GetSingleton()) {
				for (const auto file : data->compiledFileCollection.files) {
					full.emplace_back(file->GetFilename());
				}
				for (const auto file : data->compiledFileCollection.smallFiles) {
					light.emplace_back(file->GetFilename());
				}
			}
			REX::INFO("Old game: {} plugins and {} light plugins", full.size(), light.size());
			contentHash = OldGameRules::SessionHash(Protocol::ComparedLoadOrder(std::move(full), light));
			REX::INFO("Old game: load order hash {:08X}", contentHash);
		}

		std::string OurName()
		{
			const auto& ini = Config::Get().playerName;
			const char* character = NameChoice::WantsCharacter(ini) ? Player()->GetDisplayFullName() : nullptr;
			auto        chosen = NameChoice::Choose(ini, character ? character : "", steamOn ? Steam::PersonaName() : "");
			auto        shown = Name::Sanitize(chosen);
			return shown.empty() ? chosen : shown;
		}

		// As on the current game: one number for each Steam account that plays here, and one without Steam.
		std::uint64_t OurIdentity()
		{
			return Identity::Get(steamOn ? Steam::LocalId() : 0);
		}

		void Forget(std::uint32_t a_id, Clock::time_point a_now)
		{
			if (const auto it = friends.find(a_id); it != friends.end()) {
				Bury(it->second, a_now);
				friends.erase(it);
			}
		}

		void OnReject(const Protocol::Reject& a_message, Clock::time_point a_now)
		{
			const auto answer = refusals.OnReject(a_message.reason);
			if (answer.notify) {
				Say(Text::Format("session.notice", { { "text", Text::Reject(a_message.reason) } }), a_message.reason);
				if (a_message.reason.starts_with(Protocol::REJECT_LOAD_ORDER)) {
					REX::WARN("Old game: the session has other plugins");
				} else if (GameCheck::ReadRefusal(a_message.reason)) {
					REX::WARN("Old game: the session is another game version's. {} and the current game never share a session (docs/OLDGEN.md)", OldGameRules::GAME_NAME);
				}
			}
			nextConnect = a_now + answer.retryIn;
			for (const auto final : { Protocol::REJECT_BANNED, Protocol::REJECT_JOIN_REFUSED, Protocol::REJECT_JOIN_TIMEOUT, Protocol::REJECT_FAULT, std::string_view{ "Wrong password" } }) {
				removed = removed || a_message.reason == final;
			}
		}

		void Handle(std::span<const std::uint8_t> a_data, Clock::time_point a_now)
		{
			using Protocol::MessageType;
			const auto type = Protocol::PeekType(a_data);
			if (!type || !OldGameRules::Hears(*type) || (!welcomed && !WelcomeGate::ClientReads(*type))) {
				return;
			}
			if (enemiesOn) {
				Enemies::Hear(a_data, a_now);  // the welcome itself is told below
			}
			if (rollsOn) {
				Rolls::Hear(a_data);
			}
			switch (*type) {
			case MessageType::kWelcome:
				if (const auto msg = Protocol::DecodeWelcome(a_data); msg && !welcomed) {
					if (!joiner.MayEnter(!Config::Get().password.empty())) {
						unproven = true;
						break;
					}
					welcomed = true;
					localId = msg->playerId;
					toldGear.reset();
					nextGear = {};
					refusals.Clear();
					REX::INFO("Old game: in the session as player {}", localId);
					if (enemiesOn) {
						Enemies::Welcomed(localId, msg->sessionId, a_now);
					}
					if (rollsOn) {
						Rolls::Welcomed(msg->sessionId);
					}
					Notify("session.connected_own");
					if (std::exchange(fromMenu, false)) {
						Config::RememberAddress(target);
					}
					if (InWorld()) {
						// For a test with one player: what F4MPBot is started with to walk beside them (docs/OLDGEN.md).
						const auto spot = SpotOf(*Player());
						REX::INFO("Old game: a bot beside us: --game-version {} --content-hash {:08X} --cell {:X} --worldspace {:X} --x {:.0f} --y {:.0f} --z {:.0f}", OldGameRules::GAME_VERSION, contentHash, spot.cell,
							spot.worldspace, spot.x, spot.y, spot.z);
					}
				}
				break;
			case MessageType::kReject:
				if (const auto msg = Protocol::DecodeReject(a_data)) {
					OnReject(*msg, a_now);
				}
				break;
			case MessageType::kChallenge:
				if (const auto msg = Protocol::DecodeChallenge(a_data); msg && !welcomed) {
					// Tied to this connection, and the server must prove the password back (kPasswordProof), as in Session.cpp.
					if (const auto answer = joiner.Answer(Config::Get().password, msg->salt, msg->nonce, client->ChannelBinding())) {
						auto hello = sentHello;
						hello.proof.assign(answer->begin(), answer->end());
						client->Send(Protocol::Encode(hello), true);
					} else {
						REX::WARN("Old game: the password challenge could not be answered");
						unproven = unproven || joiner.AskedTooOften();
					}
				}
				break;
			case MessageType::kPasswordProof:
				if (const auto msg = Protocol::DecodePasswordProof(a_data); msg && !welcomed && !joiner.OnServerProof(msg->proof)) {
					unproven = true;
				}
				break;
			case MessageType::kJoinWait:
				if (!joiner.MayEnter(!Config::Get().password.empty())) {
					unproven = true;
					break;
				}
				Notify("session.join_waiting");
				break;
			case MessageType::kRemoved:
				if (Protocol::DecodeRemoved(a_data)) {
					Notify("session.kicked");
					removed = true;
				}
				break;
			case MessageType::kPlayerJoined:
				if (const auto msg = Protocol::DecodePlayerJoined(a_data); msg && msg->playerId != localId) {
					Forget(msg->playerId, a_now);  // a reused id is a new player
					auto& other = friends[msg->playerId];
					other.name = Name::Shown(msg->name, msg->playerId);
					other.appearance = msg->appearance;
					Say(Text::Format("session.player_joined", { { "player", other.name } }), std::format("player {} joined", msg->playerId));
				}
				break;
			case MessageType::kRenamed:
				if (const auto msg = Protocol::DecodeRename(a_data)) {
					if (const auto it = friends.find(msg->playerId); it != friends.end()) {
						it->second.name = Name::Shown(msg->name, msg->playerId);
					}
				}
				break;
			case MessageType::kPlayerLeft:
				if (const auto msg = Protocol::DecodePlayerLeft(a_data)) {
					if (const auto it = friends.find(msg->playerId); it != friends.end()) {
						Say(Text::Format("session.player_left", { { "player", it->second.name } }), std::format("player {} left", msg->playerId));
						Forget(msg->playerId, a_now);
					}
				}
				break;
			case MessageType::kPlayerLoading:
				if (const auto msg = Protocol::DecodeLoading(a_data)) {
					if (const auto it = friends.find(msg->playerId); it != friends.end()) {
						Bury(it->second, a_now);
						it->second.states = {};
					}
				}
				break;
			case MessageType::kPlayerStates:
				if (const auto msg = Protocol::DecodePlayerStates(a_data)) {
					for (const auto& entry : msg->players) {
						if (const auto it = friends.find(entry.playerId); it != friends.end() && entry.state.IsFinite()) {
							it->second.states.Push(entry.state, a_now);
						}
					}
				}
				break;
			case MessageType::kPlayerEquipment:
				if (auto msg = Protocol::DecodeEquipment(a_data)) {
					if (const auto it = friends.find(msg->playerId); it != friends.end()) {
						StandInGear::Report(it->second.worn.gear, std::move(msg->items), std::move(msg->mods));
					}
				}
				break;
			default:
				break;
			}
		}

		void OnDisconnected(ClientConnection::Failure a_failure, Clock::time_point a_now)
		{
			using Failure = ClientConnection::Failure;
			if (std::exchange(welcomed, false)) {
				REX::WARN("Old game: the connection to the server is lost{}", removed ? ", and it is not tried again this run" : "; trying again every few seconds");
				REX::INFO("Old game: {}", Drop3D::Describe());
				Notify("session.disconnected");
			} else if (a_failure == Failure::kResolve && !std::exchange(failureTold, true)) {
				Notify("session.bad_name");
			} else if (a_failure == Failure::kNoAnswer && !std::exchange(failureTold, true)) {
				Notify("session.no_answer", { { "port", Config::Get().port } });
			}
			localId = 0;
			for (auto& [id, other] : friends) {
				Bury(other, a_now);
			}
			friends.clear();
			if (enemiesOn) {
				Enemies::Left(a_now);
			}
			if (rollsOn) {
				Rolls::Left();
			}
		}

		void Leave();

		void Network(Clock::time_point a_now)
		{
			for (auto& event : client->Poll()) {
				if (unproven) {
					break;  // nothing more of this connection is taken
				}
				switch (event.type) {
				case ClientConnection::Event::Type::kConnected:
					joiner.Reset();
					sentHello = {};
					sentHello.gameVersion = OldGameRules::GAME_VERSION;
					sentHello.contentHash = contentHash;  // and no plugin list (OldGameRules::SessionHash)
					sentHello.name = OurName();
					sentHello.identity = OurIdentity();
					if (hosted) {
						// What makes us the host there, new each time it starts (Server::HostToken).
						const auto token = hosted->HostToken();
						sentHello.proof.assign(token.begin(), token.end());
					}
					client->Send(Protocol::Encode(sentHello), true);
					failureTold = false;
					break;
				case ClientConnection::Event::Type::kDisconnected:
					OnDisconnected(event.failure, a_now);
					break;
				case ClientConnection::Event::Type::kPacket:
					Handle(event.data, a_now);
					break;
				}
			}
			if (std::exchange(unproven, false)) {
				REX::WARN("Old game: the server did not prove it has the session's password; left, not reconnecting");
				client->Disconnect();
				removed = true;
				Notify("session.server_unproven");
			}
			if (!removed && !target.empty() && client->GetStatus() == ClientConnection::Status::kDisconnected && a_now >= nextConnect && InWorld()) {
				nextConnect = a_now + RECONNECT_DELAY;
				// Through the relays only, set and read back before each connection, or it is not made.
				if (const auto host = SteamTransport::ParseAddress(target); host != 0 && !Steam::Reach(host, true)) {
					Leave();
					Notify("session.no_relay");
					return;
				}
				client->Connect(target, Config::Get().port);
			}
		}

		// ---- what the menu asks (Menu::Core) ----

		// Out of the session, or of the try to get into one, and not back by itself. The Steam lobby is kept.
		void LeaveServer()
		{
			client->Disconnect();
			client->Poll();  // what came of it is no news
			removed = true;
			unproven = false;
			fromMenu = false;
			if (std::exchange(welcomed, false)) {
				REX::INFO("Old game: left the session");
				REX::INFO("Old game: {}", Drop3D::Describe());
				Notify("session.disconnected");
			}
			OnDisconnected(ClientConnection::Failure::kNone, Clock::now());
		}

		// The same, and out of a friend's Steam lobby.
		void Leave()
		{
			LeaveServer();
			if (steamOn && !hosted) {
				Steam::Leave();
			}
		}

		// The server to be in from now on. Left the one before already (Leave).
		void GoTo(std::string a_target)
		{
			target = std::move(a_target);
			client = SteamTransport::ParseAddress(target) != 0 ? static_cast<ClientConnection*>(overSteam) : byAddress;
			fromMenu = false;
			removed = false;
			failureTold = false;
			refusals.Clear();
			nextConnect = {};
		}

		void Join(std::string a_address)
		{
			Leave();
			REX::INFO("Old game: joining an address from the menu");  // never the address
			GoTo(std::move(a_address));
			fromMenu = target != Config::Get().serverAddress;
		}

		// ---- hosting ----

		// The server's thread writes the session file before it ends. True: there was one.
		bool StopServer()
		{
			if (!hosted) {
				return false;
			}
			hosted->Stop();
			delete std::exchange(hosted, nullptr);
			return true;
		}

		void StopHosting()
		{
			if (!hosted) {
				return;
			}
			REX::INFO("Old game: hosting stops");
			Leave();  // our own connection first, so the server's end doesn't count as a drop
			StopServer();
			Steam::StopHosting();
		}

		void Host()
		{
			if (hosted) {
				return;
			}
			const auto failed = [](std::string_view a_key, std::initializer_list<Text::Arg> a_args = {}) {
				Say(Text::Format("menu.host_failed", { { "error", Text::Format(a_key, a_args) } }), std::format("can't host: {}", Text::FormatEnglish(a_key, a_args)));
			};
			if (!InWorld()) {
				failed("host.err_main_menu");
				return;
			}
			if (!steamOn || !Steam::Available() || !Steam::HoldRelayOnly()) {
				REX::WARN("Old game: can't host: {}", steamOn && Steam::Available() ? "Steam could not be set to use its relays only" : "no Steam");
				Notify("session.no_steam");
				return;
			}
			Leave();
			const auto& settings = Config::Get();
			const auto  options = OldGameRules::HostOptions({ .port = settings.port,
				 .maxPlayers = settings.maxPlayers,
				 .password = settings.password,
				 .identity = OurIdentity(),
				 .folder = Identity::DataFolder(),
				 .saveSession = settings.saveSession });
			std::vector<std::unique_ptr<ServerTransport>> steam;
			steam.push_back(std::make_unique<SteamServerTransport>(options.Seats() + 2));
			hosted = new Server([](std::string_view a_line) { REX::INFO("{}", a_line); });
			if (!hosted->Start(options, std::move(steam))) {
				StopServer();
				failed("host.err_port", { { "port", settings.port } });
				return;
			}
			Steam::StartHosting(options.Seats(), true);
			REX::INFO("Old game: hosting for friends who come through Steam");
			GoTo(std::format("127.0.0.1:{}", settings.port));
		}

		void Invite()
		{
			static_cast<void>(Steam::OpenInviteDialog());
		}

		// An invite accepted or Join Game (as Session's HandleSteamJoin), and why one came to nothing.
		void SteamJoins()
		{
			const auto hosting = [] { Notify("session.hosting_cant_join", { { "key", UiKeyNames::Display(Config::Get().keyMenu) } }); };
			if (Steam::TakeRefusedJoin()) {
				hosting();
			}
			if (Steam::TakeFailedJoin()) {
				Notify("session.cant_enter");
			}
			if (const auto game = Steam::TakeOtherGame()) {
				const auto refusal = GameCheck::Refusal(*game, OldGameRules::GAME_VERSION);
				Say(Text::Format("session.notice", { { "text", Text::Reject(refusal) } }), refusal);
			}
			const auto friendHost = Steam::TakeJoinTarget();
			if (!friendHost) {
				return;
			}
			if (hosted) {
				hosting();
				return;
			}
			auto address = SteamTransport::FormatAddress(*friendHost);
			if (address == target && !removed) {
				return;  // on the way there, or in
			}
			// Not Leave: it would leave the lobby just entered.
			LeaveServer();
			Notify("session.joining_friend");
			GoTo(std::move(address));
		}

		Menu::Facts Now()
		{
			Menu::Facts facts;
			facts.hosting = hosted != nullptr;
			facts.canHost = steamOn && Steam::Available();
			facts.canInvite = facts.hosting && Steam::LobbyOpen();
			facts.active = !removed && !target.empty();
			const std::string_view key = !facts.active ? "party.not_in_session" : welcomed ? "menu.in_session" : client->GetStatus() == ClientConnection::Status::kConnected ? "menu.connected" : "menu.connecting";
			if (facts.hosting) {
				facts.status = Text::Get(facts.canInvite ? "menu.hosting_steam" : "menu.hosting_steam_opening");
				if (!welcomed) {
					facts.status += "\n" + Text::Get("menu.own_game_connecting");
				}
			} else if (facts.active) {
				// A friend's game over Steam by the friend's name, which is only shown, never logged.
				const auto friendHost = SteamTransport::ParseAddress(target);
				const auto name = friendHost != 0 ? Steam::NameOf(friendHost) : std::string{};
				facts.status = Text::Format(key, { { "address", friendHost == 0 ? UiAddressEntry::Masked(target, Config::Get().port) : name.empty() ? "Steam" : name } });
			} else {
				facts.status = Text::Get(key);
			}
			for (const auto& [id, other] : friends) {
				facts.players.push_back(other.name);
			}
			return facts;
		}

		void SendOurState(Clock::time_point a_now)
		{
			if (!welcomed || a_now < nextSend) {
				return;
			}
			nextSend = (std::max)(nextSend + SEND_INTERVAL, a_now);
			const auto  player = Player();
			const auto  spot = SpotOf(*player);
			const float seconds = lastPositionAt != Clock::time_point{} ? std::chrono::duration<float>(a_now - lastPositionAt).count() : 0.0f;
			float       vx = 0.0f;
			float       vy = 0.0f;
			if (seconds > 0.0f && seconds < 1.0f) {
				vx = (spot.x - lastPosition.x) / seconds;
				vy = (spot.y - lastPosition.y) / seconds;
			}
			lastPosition = { spot.x, spot.y, spot.z };
			lastPositionAt = a_now;
			float speed = std::sqrt(vx * vx + vy * vy);
			if (!(speed < OldGameRules::JUMPED)) {
				speed = vx = vy = 0.0f;
			}

			Protocol::PlayerState state;
			state.sequence = ++sequence;
			state.cell = spot.cell;
			state.worldspace = spot.worldspace;
			state.x = spot.x;
			state.y = spot.y;
			state.z = spot.z;
			state.heading = player->data.angle.z;
			state.speed = speed;
			state.sentMs = Protocol::SentMs(a_now);
			state.direction = Protocol::PackDirection(OldGameRules::Direction(vx, vy, state.heading));
			const auto& bits = static_cast<const RE::ActorState&>(*player);
			state.moveMode = static_cast<std::uint16_t>(bits.moveMode);
			if (bits.stance == 1) {  // as Actor::IsSneaking tests it (+243E0, ID 1173627)
				state.flags |= Protocol::kSneaking;
			}
			if (WeaponOut(bits)) {
				state.flags |= Protocol::kWeaponDrawn;
			}
			using CharacterState = RE::IMovementState::CHARACTER_STATE;
			switch (static_cast<const RE::IMovementState&>(*player).DoGetCharacterState()) {
			case CharacterState::kJumping:
				state.flags |= Protocol::kInAir | Protocol::kJumping;
				break;
			case CharacterState::kInAir:
				state.flags |= Protocol::kInAir;
				break;
			case CharacterState::kSwimming:
				state.flags |= Protocol::kSwimming;
				break;
			default:
				break;
			}
			if (state.IsFinite()) {
				client->Send(Protocol::Encode(state), false);
			}
		}

		void SendOurGear(Clock::time_point a_now)
		{
			if (!gearOn || !welcomed || a_now < nextGear) {
				return;
			}
			nextGear = a_now + GEAR_INTERVAL;
			if (auto news = Gear::News(toldGear)) {
				client->Send(Protocol::Encode(*news, Protocol::MessageType::kEquipment), true);
				REX::INFO("Old game: told the others what our player wears ({} items)", news->items.size());
				toldGear = std::move(news);
			}
		}

		// ---- saves and loads ----

		// The save's flag off what was kept out of it. One the engine let go of meanwhile (its cell unloaded: its form id is no
		// longer the one it was kept under) stays in the forms' map, because the flag kept it from being taken out. Our hold
		// on it is then never let go of, so the map never names freed memory (ThroughSave.h, public issue #810).
		void LetGoOfKept()
		{
			for (auto& one : kept) {
				if (one.ref->GetFormID() == one.formId) {
					one.ref->formFlags &= ~Engine::TEMPORARY;
				} else {
					REX::WARN("Old game: {:08X} was let go of by the engine during a save, and its memory is kept", one.formId);
					static auto& held = *new std::vector<RE::NiPointer<RE::TESObjectREFR>>();
					held.push_back(std::move(one.ref));
				}
			}
			kept.clear();
			savingSince = {};
		}

		// No stand-in is written into a save: its record of changes is dropped, and with the engine's temporary flag it gets no
		// other until the save is written (LetGoOfKept). Nothing of ours touches the world meanwhile (Frame).
		void BeforeSave()
		{
			LetGoOfKept();
			savingSince = Clock::now();
			if (hosted) {
				hosted->RequestSave();  // so the session's file is never older than the save
			}
			const auto keep = [](const RE::ObjectRefHandle& a_handle, std::uint32_t a_formId) {
				if (auto ref = a_handle.get(); ref && ref->GetFormID() == a_formId) {
					Engine::ClearChanges(a_formId);
					ref->formFlags |= Engine::TEMPORARY;
					kept.push_back({ std::move(ref), a_formId });
				}
			};
			for (const auto& [id, other] : friends) {
				keep(other.actor, other.formId);
			}
			for (const auto& grave : graves) {
				keep(grave.actor, grave.formId);
			}
		}

		// A load throws the world away, and lets go of each created reference that has a record of changes. Ours are given one,
		// so the engine takes them with the rest, and are forgotten here. A friend's next state places another.
		void BeforeLoad()
		{
			LetGoOfKept();
			loading = true;
			constexpr std::uint32_t MOVED = 2;  // what TESObjectREFR::SetAngleOnReference (+40BD70, ID 1049748) records
			const auto hand = [](const RE::ObjectRefHandle& a_handle, std::uint32_t a_formId) {
				if (const auto ref = a_handle.get(); ref && ref->GetFormID() == a_formId) {
					ref->AddChange(MOVED);
				}
			};
			for (auto& [id, other] : friends) {
				hand(other.actor, other.formId);
				other.actor = {};
				other.formId = 0;
				other.legs = {};
				other.states = {};
			}
			for (const auto& grave : graves) {
				hand(grave.actor, grave.formId);
			}
			graves.clear();
			Activate::Clear();
			Gear::BeforeLoad();
			if (enemiesOn) {
				Enemies::BeforeLoad(Clock::now());
			}
		}

		// ---- the frame ----

		// Lets go of what the last frames held of stand-ins' 3D (Drop3D::Hold). In a load and with no world too: nothing is held
		// anew then, so all of it is let go of within HOLD_FRAMES of our frames.
		void LetGoOfNodes()
		{
			Drop3D::Frame();
			const auto held = Drop3D::Held();
			const auto say = holdLog.Look(held);
			if (say == OldGameRules::HoldLog::Say::kHolds) {
				++holds;
			}
			if (say != OldGameRules::HoldLog::Say::kNothing && OldGameRules::Loggable(holds, 10)) {
				REX::INFO("Old game: {} ({}; {})", say == OldGameRules::HoldLog::Say::kHolds ? "stand-ins' 3D is held until the game is done with it" : "all held 3D is let go of again", holds, Drop3D::Describe());
			}
		}

		void Frame()
		{
			const auto now = Clock::now();
			if (savingSince != Clock::time_point{}) {
				if (now - savingSince < SAVE_LIMIT) {
					return;
				}
				REX::WARN("Old game: a save's end was never told, going on");
				LetGoOfKept();
			}
			LetGoOfNodes();
			if (loading) {
				return;
			}
			if (InWorld()) {
				SendOurState(now);
				SendOurGear(now);
			}
			if (steamOn) {
				Steam::Frame();
				SteamJoins();
			}
			Network(now);
			if (menuOn) {
				MainThread::RunPosted();  // what the panel hands over from the game's own menu update and input
				Menu::Frame(InWorld());
			}
			if (enemiesOn) {
				if (InWorld()) {
					Enemies::Frame(now);
				}
				for (const auto& packet : Enemies::TakeOut()) {
					if (welcomed) {
						client->Send(packet, true);
					}
				}
			}
			if (rollsOn) {
				if (InWorld()) {
					Rolls::Frame(enemiesOn);
				}
				for (const auto& packet : Rolls::TakeOut()) {
					if (welcomed) {
						client->Send(packet, true);
					}
				}
			}
			if (!InWorld()) {
				return;
			}
			StandIns(now);
			Graves(now);
			Hud::ShowNext();  // the next notice, once the HUD has settled after a load (no hook of the HUD's own update here)
		}

		NestedPump::Range FunctionAt(std::uintptr_t a_address)
		{
			DWORD64    base = 0;
			const auto entry = a_address ? RtlLookupFunctionEntry(a_address, &base, nullptr) : nullptr;
			return entry && base + entry->BeginAddress == a_address ? NestedPump::Range{ base + entry->BeginAddress, base + entry->EndAddress } : NestedPump::Range{};
		}

		// Our message came through the game's own message loop, which runs between frames. The engine also hands messages out
		// from inside its frame (a loading screen, a move of the player): the loop is not on the stack then, and no game work
		// may run there. So the answer is no as well when the stack can't be read.
		bool BetweenFrames()
		{
			static const auto loop = FunctionAt(Runtime::TryAddress(Engine::MESSAGE_LOOP).value_or(0));
			void*             frames[48];
			const auto        count = RtlCaptureStackBackTrace(1, static_cast<DWORD>(std::size(frames)), frames, nullptr);
			for (unsigned short i = 0; i < count; ++i) {
				if (loop.Has(reinterpret_cast<std::uintptr_t>(frames[i]))) {
					if (!std::exchange(loopSeen, true)) {
						REX::INFO("Old game: game work runs on the main thread, between frames");
						if (!MainThread::IsMain()) {
							REX::ERROR("Old game: the plugin was loaded on another thread than this one, so stand-ins' 3D can't be held, and the game may crash as they change clothes");
						}
					}
					return true;
				}
			}
			if (!loopSeen && ++strangers == 2000) {
				REX::ERROR("Old game: the game's message loop was never found on the stack, so nothing runs");
			}
			return false;
		}

		bool Quitting()
		{
			const auto main = RE::Main::GetSingleton();
			return !main || std::atomic_ref{ main->quitGame }.load(std::memory_order_relaxed);
		}

		LRESULT CALLBACK WndProc(HWND a_window, UINT a_message, WPARAM a_wparam, LPARAM a_lparam)
		{
			if (a_message != frameMessage.load(std::memory_order_relaxed)) {
				return CallWindowProcW(reinterpret_cast<WNDPROC>(originalProc.load(std::memory_order_relaxed)), a_window, a_message, a_wparam, a_lparam);
			}
			posted = false;
			if (inFrame || ended || Quitting()) {
				return 0;
			}
			workedAt = Clock::now();
			inFrame = true;
			// An exception must never escape into the game's message loop.
			try {
				if (BetweenFrames()) {
					if (const std::unique_lock l{ lock, std::try_to_lock }; l) {
						Frame();
					}
				}
			} catch (const std::exception& e) {
				REX::ERROR("Old game: frame: {}", e.what());
			}
			inFrame = false;
			return 0;
		}

		bool HookWindow()
		{
			if (window.load()) {
				return true;
			}
			const auto main = RE::Main::GetSingleton();
			const auto found = main ? reinterpret_cast<HWND>(main->hwnd) : nullptr;
			if (!found) {
				return false;
			}
			frameMessage = RegisterWindowMessageW(L"F4Multiplayer.Frame");
			originalProc = GetWindowLongPtrW(found, GWLP_WNDPROC);  // first: the main thread may call ours the moment it is in
			if (frameMessage == 0 || originalProc == 0 || SetWindowLongPtrW(found, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&WndProc)) == 0) {
				REX::ERROR("Old game: the game's window could not be hooked, so multiplayer is off this run");
				ended = true;
				return false;
			}
			window = found;
			return true;
		}

		// On the frame driver's thread, about once a millisecond.
		void Tick()
		{
			const auto now = Clock::now();
			if (!HookWindow() || now - workedAt.load() < FRAME_GAP) {
				return;
			}
			if (!posted.exchange(true) || now - postedAt.load() > REPOST_AFTER) {
				postedAt = now;
				if (!PostMessageW(window.load(), frameMessage, 0, 0)) {
					posted = false;
				}
			}
		}

		// Asked before each tick. It says yes once the game is quitting, and the connection is closed here, while threads can
		// still be waited for.
		bool Done()
		{
			if (ended) {
				return true;
			}
			if (!Quitting()) {
				return false;
			}
			ended = true;
			if (const std::unique_lock l{ lock, LOCK_LIMIT }; l) {
				if (welcomed) {
					REX::INFO("Old game: leaving the session, as the game closes");
					REX::INFO("Old game: {}", Drop3D::Describe());
				}
				client->Disconnect();
				if (StopServer()) {
					REX::INFO("Old game: the server has stopped");  // the lobby goes with the game's own Steam
				}
			}
			REX::INFO("Old game: the game is quitting");
			return true;
		}

		// Nothing may throw into F4SE's message, which comes from the middle of the engine's save or load.
		template <class Work>
		void Locked(std::string_view a_what, Work a_work)
		{
			try {
				if (const std::unique_lock l{ lock, LOCK_LIMIT }; l) {
					a_work();
				} else {
					REX::ERROR("Old game: {}: a frame of ours did not end in time, so it was not done", a_what);
				}
			} catch (const std::exception& e) {
				REX::ERROR("Old game: {}: {}", a_what, e.what());
			}
		}

		void OnMessage(F4SE::MessagingInterface::Message* a_message)
		{
			switch (a_message->type) {
			case F4SE::MessagingInterface::kGameDataReady:
				Locked("the game's data", [] {
					ReadLoadOrder();
					target = Config::Get().serverAddress;
					if (target.empty()) {
						REX::WARN("Old game: sServerAddress is empty in F4Multiplayer.ini{}", menuOn ? ", so a server is joined from the menu" : ", so there is no server to join");
					}
					if (menuOn) {
						Menu::Install({ .now = Now, .join = Join, .leave = Leave, .host = Host, .stopHosting = StopHosting, .invite = Invite });
					}
					if (enemiesOn) {
						enemiesOn = Enemies::Install();
					}
					if (!FrameDriver::Start(Tick, Done)) {
						ended = true;
					}
				});
				break;
			case F4SE::MessagingInterface::kPreSaveGame:
				Locked("before a save", BeforeSave);
				break;
			case F4SE::MessagingInterface::kPostSaveGame:
				Locked("after a save", LetGoOfKept);
				break;
			case F4SE::MessagingInterface::kPreLoadGame:
				Locked("before a load", BeforeLoad);
				break;
			case F4SE::MessagingInterface::kPostLoadGame:
			case F4SE::MessagingInterface::kNewGame:
				Locked("after a load", [] {
					loading = false;
					if (enemiesOn) {
						Enemies::Loaded(Clock::now());
					}
					Hud::OnGameLoaded();
				});
				break;
			default:
				break;
			}
		}
	}

	namespace
	{
		// Whether a part runs: it is meant to, and the installed Address Library has all it needs. Logged either way.
		bool Starts(const OldGameRules::Part& a_part)
		{
			auto why = std::string{ a_part.why };
			bool on = a_part.on;
			for (const auto& need : a_part.needs) {
				if (on && !Runtime::TryAddress(REL::ID{ need.id, need.current, need.current })) {
					on = false;
					why = std::format("this Address Library lacks {} ({})", need.name, need.id);
				}
			}
			REX::INFO("Old game: {} {}{}{}{}", on ? "ON " : "OFF", a_part.what, on ? "" : " (", on ? "" : why, on ? "" : ")");
			return on;
		}
	}

	bool Wanted(const F4SE::QueryInterface* a_f4se)
	{
		if (!a_f4se || a_f4se->IsEditor() || a_f4se->RuntimeVersion() != REL::Version{ GameVersions::OLD_GAME.major, GameVersions::OLD_GAME.minor, GameVersions::OLD_GAME.build, GameVersions::OLD_GAME.sub }) {
			return false;
		}
		try {
			const auto ini = IniFile::ReadText(Platform::GamePath("Data/F4SE/Plugins/F4Multiplayer.ini"));
			return ini.what == IniFile::Found::Read && OldGameRules::Enabled(ini.text);
		} catch (...) {
			return false;
		}
	}

	bool Load(const F4SE::LoadInterface* a_f4se)
	{
		// F4SE 0.6 names no save folder (GetSaveFolderName came with 0.7.1). No trampoline here: the one part that
		// patches code makes its own (Rolls.cpp).
		const auto notKept = Log::RotateBeforeInit("Fallout4");
		F4SE::Init(a_f4se, { .trampoline = false, .hook = false });
		Log::InstallScrubber();
		if (notKept) {
			REX::WARN("Log: could not keep the previous log ({}); it was overwritten", notKept.message());
		}
		REX::INFO("F4Multiplayer loaded");
		REX::WARN("EXPERIMENTAL: this is old Fallout 4 (1.10.163), which this mod does not support. {} = true in F4Multiplayer.ini turned on a small first part of it. "
				  "Expect crashes, keep copies of your saves, and play only with others on the same old game",
			OldGameRules::SETTING);
		if (!Startup::OldGameReady(a_f4se)) {
			return false;
		}
		REX::INFO("Runtime: {} (F4SE {})", Runtime::Describe(), a_f4se->F4SEVersion());
		if (!Engine::Known()) {
			REX::ERROR("Old game: this Address Library lacks addresses the mod needs, so multiplayer is off this run");
			return false;
		}
		for (const auto& part : OldGameRules::PARTS) {
			const bool on = Starts(part);
			menuOn = menuOn || (on && part.needs.data() == OldGameRules::MENU.data());
			namesOn = namesOn || (on && part.needs.data() == OldGameRules::NAME_TAGS.data());
			useKeyOn = useKeyOn || (on && part.needs.data() == OldGameRules::USE_KEY.data());
			gearOn = gearOn || (on && part.needs.data() == OldGameRules::GEAR.data());
			enemiesOn = enemiesOn || (on && part.needs.data() == OldGameRules::ENEMIES.data());
			rollsOn = rollsOn || (on && part.needs.data() == OldGameRules::ROLLS.data());
		}
		if (gearOn && !useKeyOn) {
			gearOn = false;  // or a player who sneaks could pick a stand-in's pockets, and keep a friend's gear
			REX::WARN("Old game: stand-ins' clothes and weapons are off too, because the use key can't be kept from them");
		}
		Config::Load();
		Text::Load();
		byAddress = new NetClient();
		overSteam = new SteamClient();
		client = byAddress;
		const auto& transport = Config::Get().transport;
		steamOn = transport == "steam" || transport == "auto";
		if (steamOn) {
			Steam::UseForOldGame(OldGameRules::GAME_VERSION);
		} else {
			REX::INFO("Old game: sTransport = {}: no Steam invites, Join Game or hosting this run", transport);
		}
		const auto messaging = F4SE::GetMessagingInterface();
		if (!messaging || !messaging->RegisterListener(OnMessage)) {
			REX::ERROR("Old game: F4SE's messages can't be heard, so multiplayer is off this run");
			return false;
		}
		if (rollsOn && !Config::Get().sharedRolls) {
			rollsOn = false;
			REX::INFO("Old game: rolls: OFF after all, because bSharedRolls = false in F4Multiplayer.ini");
		}
		rollsOn = rollsOn && Rolls::Install();  // last: F4SE unloads a plugin whose load fails, and the game's code leads here from then on
		return true;
	}
}
