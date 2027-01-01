#include "game/Party.h"

#include "game/ArmorFrames.h"

#include "game/ConsoleQueue.h"
#include "game/PassengerSeat.h"
#include "game/SaveGuard.h"
#include "game/WeaponFire.h"

#include "CatchUpXp.h"
#include "Config.h"
#include "game/AutoSave.h"
#include "game/AutoSaveRules.h"
#include "game/Compass.h"
#include "game/DownRules.h"
#include "game/Downed.h"
#include "game/Equipment.h"
#include "game/FadeWatch.h"
#include "game/FrameLoan.h"
#include "game/FrameLoans.h"
#include "game/GameStop.h"
#include "game/Gifts.h"
#include "game/GroupHits.h"
#include "game/HostRules.h"
#include "game/Hotkeys.h"
#include "game/Hud.h"
#include "game/KillFeed.h"
#include "game/KillMoveSync.h"
#include "game/MapShare.h"
#include "game/UiKeyNames.h"
#include "game/UiPages.h"
#include "game/MenuKinds.h"
#include "game/TeleportRules.h"
#include "game/NpcSync.h"
#include "game/OpenMenus.h"
#include "game/PingRules.h"
#include "game/PlayerOutOfWorld.h"
#include "game/QuestRewards.h"
#include "game/QuestSync.h"
#include "game/RemotePlayers.h"
#include "game/Rides.h"
#include "game/RollHook.h"
#include "game/Seats.h"
#include "game/StageRules.h"
#include "game/StandInSeat.h"
#include "game/Story.h"
#include "game/Together.h"
#include "game/WorldSync.h"
#include "game/XpClaim.h"
#include "Text.h"

#include <array>
#include <span>
#include <unordered_map>

namespace Party
{
	namespace
	{

		using Clock = std::chrono::steady_clock;

		constexpr auto STATUS_INTERVAL = 2s;
		constexpr auto STATUS_MIN_GAP = 250ms;
		constexpr auto HEARTBEAT_INTERVAL = 1s;
		constexpr auto UNSTABLE_AFTER = 4s;  // no heartbeat answer for this long
		constexpr auto KILL_XP_WINDOW = 2s;  // XP gained this soon after a kill counts as kill XP
		constexpr auto UNCLAIMED_XP_WINDOW = 5s;  // ... or this soon before its death event arrives
		// Kill XP waits this long before it's reported: a quest stage or a discovery seen in the
		// meantime means some of it was quest or discovery XP, which isn't shared (the quest
		// reaches the others by itself).
		constexpr auto XP_HOLD = 2500ms;
		constexpr auto XP_NOTICE_DELAY = 3s;
		constexpr std::uint32_t XP_LOGGED = 8;  // kill XP reported, withheld and shares taken: the first few of each logged
		constexpr auto TELEPORT_TIMEOUT = 30s;
		constexpr std::uint32_t HIGH_PING_MS = 400;
		constexpr float UNITS_TO_METERS = 0.0142875f;

		struct Known
		{
			Protocol::PlayerStatus status;
			bool                   hasStatus = false;
		};

		struct PendingTeleport
		{
			std::uint32_t     cell = 0;
			std::uint32_t     worldspace = 0;
			RE::NiPoint3      position;
			Clock::time_point deadline{};
			std::uint32_t     playerId = 0;  // the friend it goes to (0: back to a spot of our own, BringBack)
		};

		// Our player's last arrival beside a friend by the teleport key (TeleportedTo: QuestSync's follow offer).
		struct Arrival
		{
			std::uint32_t     playerId = 0;
			Clock::time_point at{};
		};

		std::uint32_t                          localId = 0;
		std::map<std::uint32_t, Known>         known;
		std::vector<std::vector<std::uint8_t>> outgoing;

		std::optional<Protocol::PlayerStatus> sentStatus;
		Clock::time_point                     nextStatus{};
		Clock::time_point                     lastStatusSent{};

		std::uint32_t                                       heartbeatToken = 0;
		std::map<std::uint32_t, Clock::time_point>          heartbeatsSent;
		Clock::time_point                                   nextHeartbeat{};
		Clock::time_point                                   lastAck{};
		std::uint32_t                                       roundTripMs = 0;
		bool                                                unstable = false;
		int                                                 slowAnswers = 0;
		Clock::time_point                                   nextPingWarning{};

		// The frame our player wears, as friends are told it (see ArmorFrames::OwnWear). Forgotten on a load.
		ArmorFrames::OwnWear ownWear;

		std::optional<float> lastXp;
		float                xpCredit = 0.0f;  // shares we applied, not to be reported as our own XP
		float                killXpUnseen = 0.0f;  // kill XP taken (WorldSync::TakeKillXp) not yet seen in our experience
		float                otherXp = 0.0f;  // XP gained last poll that no kill took (yet): no kill's unless the next take claims it
		Clock::time_point    killWindowEnd{};
		XpClaim              unclaimed{ UNCLAIMED_XP_WINDOW };  // XP that came before its kill was seen
		float                heldXp = 0.0f;  // kill XP waiting for XP_HOLD
		Clock::time_point    heldSince{};
		std::uint32_t        xpWithheld = 0;  // kill XP not reported: a quest stage or a discovery came in its window
		// For `net status` and the rig (the credit above is spent by the next poll, so it says nothing a moment later): what
		// our kills reported for the friends' shares, and what friends' shares gave us, since the game started.
		float                xpReported = 0.0f;
		std::uint32_t        xpReports = 0;
		float                xpShared = 0.0f;
		std::uint32_t        xpShares = 0;
		std::uint32_t        xpSharesSkipped = 0;  // shares that came while we could not take them (dead, the opening, out of the world)
		float                xpNotice = 0.0f;
		Clock::time_point    xpNoticeAt{};
		// Catch-up XP (common/CatchUpXp.h, the host's iCatchUpXp): our factors from our level among the players', the
		// percent last logged (a change is logged once), the extra given so far, and the notice waiting as xpNotice does.
		CatchUpXp::Factors catchUp;
		std::optional<std::int32_t> catchUpLogged;
		float                catchUpGiven = 0.0f;
		std::uint32_t        catchUpWithheld = 0;  // top-ups not given: a menu that earns XP was open in the window
		float                catchUpNotice = 0.0f;
		Clock::time_point    catchUpNoticeAt{};

		TeleportRules::StoryFollow     storyFollow;  // the friend a quest's stage took somewhere: followed in Survival too
		std::uint32_t                  teleportTarget = 0;
		std::optional<PendingTeleport> pendingTeleport;
		std::optional<Arrival>         arrival;
		// The landing after a teleport's last move: its autosave waits for the player on the ground (TeleportRules.h).
		TeleportRules::Landing landing;
		bool                   fallLogged = false;  // the held fall's start logged once a landing

		// The kill feed's limits: a few lines at a time, and a victim's kill once. One our game showed for its own report
		// (WorldSync's ShowFriendsKill: a friend's blow on an NPC we run) is not shown again when that friend's own report
		// of it crosses ours.
		KillFeed::Book killFeed;

		// Pings shown (ours and our friends'), what the next touch of the key does with ours, and for Describe what went out
		// and came in.
		PingRules::Board   pings;
		PingGestures::Own  ownPing{ { PingRules::LIFETIME, PingRules::MIN_GAP } };
		std::uint32_t      pingsTooSoon = 0;
		std::uint32_t      pingWordsSent = 0;
		std::uint32_t      pingWordsReceived = 0;
		std::uint32_t      pingsSent = 0;
		std::uint32_t      pingsReceived = 0;

		RE::PlayerCharacter* Player()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && player->GetParentCell() ? player : nullptr;
		}

		// Where an actor is, as in states: (interior cell, 0) or (0, worldspace).
		std::pair<std::uint32_t, std::uint32_t> SpaceOf(const RE::Actor* a_actor)
		{
			const auto cell = a_actor ? a_actor->GetParentCell() : nullptr;
			if (!cell) {
				return { 0, 0 };
			}
			if (cell->IsInterior()) {
				return { cell->GetFormID(), 0 };
			}
			return { 0, cell->worldSpace ? cell->worldSpace->GetFormID() : 0 };
		}

		// Whether a place as SpaceOf gives it (an interior cell, or a worldspace) is a memory's (StageRules::MEMORY_PLACES:
		// Kellogg's memory and the Memory Den's, DiMA's memories), by the master its form comes from.
		bool IsMemorySpace(std::uint32_t a_cell, std::uint32_t a_worldspace)
		{
			const auto fileOf = [](const RE::TESForm* a_form) -> std::optional<StageRules::File> {
				const auto file = a_form ? a_form->GetFile(0) : nullptr;
				return file ? StageRules::FileOf(file->GetFilename()) : std::nullopt;
			};
			const auto cell = a_cell ? RE::TESForm::GetFormByID(a_cell) : nullptr;
			const auto world = a_worldspace ? RE::TESForm::GetFormByID(a_worldspace) : nullptr;
			return StageRules::IsMemoryPlace(fileOf(cell), a_cell, fileOf(world), a_worldspace);
		}

		std::string NameOfForm(std::uint32_t a_id)
		{
			const auto form = a_id ? RE::TESForm::GetFormByID(a_id) : nullptr;
			return form ? std::string{ RE::TESFullName::GetFullName(*form) } : std::string{};
		}

		std::string PlaceName(std::uint32_t a_location, std::uint32_t a_cell)
		{
			auto name = NameOfForm(a_cell);
			if (name.empty()) {
				name = NameOfForm(a_location);
			}
			return name;
		}

		std::string Bearing(float a_dx, float a_dy)
		{
			static constexpr std::array names{ "compass.n", "compass.ne", "compass.e", "compass.se", "compass.s", "compass.sw", "compass.w", "compass.nw" };
			return Text::Get(names[PingRules::BearingIndex(a_dx, a_dy) % names.size()]);
		}

		// "230 m NE", or "" when they're somewhere else.
		std::string DistanceTo(std::uint32_t a_cell, std::uint32_t a_worldspace, float a_x, float a_y)
		{
			const auto player = Player();
			if (!player || SpaceOf(player) != std::pair{ a_cell, a_worldspace }) {
				return {};
			}
			const float dx = a_x - player->data.location.x;
			const float dy = a_y - player->data.location.y;
			const float meters = std::sqrt(dx * dx + dy * dy) * UNITS_TO_METERS;
			if (meters < 5.0f) {
				return Text::Get("player.right_here");
			}
			return Text::Format("player.distance", { { "m", std::format("{:.0f}", meters) }, { "dir", Bearing(dx, dy) } });
		}

		// --- Pings ---------------------------------------------------------------------------------------------

		std::string BaseName(std::uint32_t a_base)
		{
			return Protocol::IsShareableRef(a_base) ? NameOfForm(a_base) : std::string{};
		}

		// Our game's copy of what a ping names: the NPC under the session's id for it (NpcSync, the same NPC in every
		// game, a friend's spawn as our copy of it), or the item's own reference. None for a spot, a friend, or a target
		// our game has no copy of (or not loaded).
		RE::TESObjectREFR* LocalTarget(const Protocol::Ping& a_ping)
		{
			std::uint32_t id = 0;
			if (a_ping.kind == Protocol::PingKind::kActor && a_ping.target) {
				id = NpcSync::LocalRef(a_ping.target);
			} else if (a_ping.kind == Protocol::PingKind::kItem && Protocol::IsShareableRef(a_ping.target)) {
				id = a_ping.target;
			}
			const auto ref = id ? SaveGuard::LookUp<RE::TESObjectREFR>(id) : nullptr;
			return ref && ref->GetParentCell() && !ref->IsDeleted() && !ref->IsDisabled() ? ref : nullptr;
		}

		// What a ping names, as our player reads it: our own game's name for the NPC or item ("Raider", "Stimpak"),
		// else the one the pinger's game sent; the friend's name ("you" for us); nothing for a spot.
		std::string WhatOf(const Protocol::Ping& a_ping)
		{
			switch (a_ping.kind) {
			case Protocol::PingKind::kSpot:
				return {};
			case Protocol::PingKind::kPlayer:
				{
					if (a_ping.target == localId) {
						return Text::Get("party.ping_you");
					}
					const auto name = RemotePlayers::NameOf(a_ping.target);
					return name.empty() ? Text::Get("party.a_friend") : name;
				}
			case Protocol::PingKind::kActor:
			case Protocol::PingKind::kItem:
				{
					std::string name;
					if (const auto ref = LocalTarget(a_ping); ref && ref->GetObjectReference()) {
						name = RE::TESFullName::GetFullName(*ref->GetObjectReference());
					}
					if (name.empty()) {
						name = BaseName(a_ping.base);
					}
					if (name.empty()) {
						name = a_ping.name;
					}
					return name.empty() ? Text::Get("party.ping_something") : name;
				}
			}
			return Text::Get("party.ping_something");
		}

		// What a ping says, on the HUD's line: "Enemy here: Raider", "Loot: Stimpak", "Look here".
		std::string SaysOf(const PingRules::Mark& a_mark)
		{
			using enum PingGestures::Reading;
			const auto reading = PingRules::ReadingOf(a_mark);
			const auto word = Text::Get(reading == kEnemy ? "party.ping_enemy" : reading == kGoing ? "party.ping_going" : reading == kLoot ? "party.ping_loot" : "party.ping_look");
			const auto name = WhatOf(a_mark.ping);
			return name.empty() ? word : Text::Format("party.ping_named", { { "word", word }, { "name", name } });
		}

		// How far and which way a ping is from our player, or where it is when that's elsewhere.
		std::string WhereOf(const Protocol::Ping& a_ping)
		{
			auto where = DistanceTo(a_ping.cell, a_ping.worldspace, a_ping.x, a_ping.y);
			if (where.empty()) {
				const auto it = known.find(a_ping.playerId);
				const auto place = it != known.end() && it->second.hasStatus ? PlaceName(it->second.status.location, a_ping.cell) : NameOfForm(a_ping.cell);
				where = place.empty() ? Text::Get("party.somewhere_else") : Text::Format("party.at_place", { { "place", place } });
			}
			return where;
		}

		// Moves the pings that follow something to where it is now: an NPC or an item our game has (it walks, or is
		// thrown about), a friend (their stand-in's last place), ourselves. The rest stay where they were pinged.
		void FollowPings()
		{
			for (auto& [pinger, mark] : pings.Marks()) {
				auto& ping = mark.ping;
				if (ping.kind == Protocol::PingKind::kPlayer) {
					if (ping.target == localId) {
						if (const auto player = Player()) {
							std::tie(ping.cell, ping.worldspace) = SpaceOf(player);
							ping.x = player->data.location.x;
							ping.y = player->data.location.y;
							ping.z = player->data.location.z;
						}
					} else if (const auto state = RemotePlayers::LastStateOf(ping.target)) {
						ping.cell = state->cell;
						ping.worldspace = state->worldspace;
						ping.x = state->x;
						ping.y = state->y;
						ping.z = state->z;
					}
					continue;
				}
				const auto ref = LocalTarget(ping);
				const auto cell = ref ? ref->GetParentCell() : nullptr;
				if (!cell) {
					continue;
				}
				ping.cell = cell->IsInterior() ? cell->GetFormID() : 0;
				ping.worldspace = cell->IsInterior() ? 0 : (cell->worldSpace ? cell->worldSpace->GetFormID() : 0);
				ping.x = ref->data.location.x;
				ping.y = ref->data.location.y;
				ping.z = ref->data.location.z;
			}
		}

		// Whether a reference is something lying in the world that can be picked up.
		bool IsItem(RE::TESObjectREFR* a_ref)
		{
			const auto base = a_ref->GetObjectReference();
			if (!base) {
				return false;
			}
			using enum RE::ENUM_FORM_ID;
			switch (base->GetFormType()) {
			case kWEAP:
			case kARMO:
			case kAMMO:
			case kALCH:
			case kMISC:
			case kBOOK:
			case kKEYM:
			case kNOTE:
			case kINGR:
				return true;
			default:
				return false;
			}
		}

		// How far along a ray the world's surface is, by the engine's own pick through the cell's physics world (the
		// call DevCommands' spawnenemies grounds NPCs with). What can't be seen (PingRules::Seen) and our own player's body (the
		// camera sits in it in first person and behind it in third) are passed through. Nothing: the sky, or nothing within reach.
		std::optional<float> SurfaceAlong(RE::TESObjectCELL* a_cell, const PingRules::Ray& a_ray, const RE::NiPoint3& a_feet)
		{
			float start = PingRules::MIN_ALONG;
			for (int tries = 0; tries < PingRules::PASSED && start < PingRules::REACH; ++tries) {
				const auto from = PingRules::Along(a_ray, start);
				const auto to = PingRules::Along(a_ray, PingRules::REACH);
				RE::bhkPickData pick;
				pick.SetStartEnd({ from.x, from.y, from.z }, { to.x, to.y, to.z });
				pick.castQuery.m_filterData.m_collisionFilterInfo = PingRules::PICK_LAYER;  // in no collision group
				static_cast<void>(a_cell->Pick(pick));  // what it hit is read from the result below
				if (!pick.HasHit()) {
					return std::nullopt;
				}
				const float fraction = pick.GetHitFraction();
				if (!std::isfinite(fraction)) {
					return std::nullopt;
				}
				const float along = start + std::clamp(fraction, 0.0f, 1.0f) * (PingRules::REACH - start);
				if (!PingRules::Seen(static_cast<std::uint32_t>(pick.result.hitBodyInfo.shapeCollisionFilterInfo.val().GetCollisionLayer()))) {
					start = along + PingRules::PAST;
					continue;
				}
				const auto  hit = PingRules::Along(a_ray, along);
				const float dx = hit.x - a_feet.x;
				const float dy = hit.y - a_feet.y;
				if (dx * dx + dy * dy > 60.0f * 60.0f || hit.z < a_feet.z - 10.0f || hit.z > a_feet.z + 150.0f) {
					return along;
				}
				start = along + 20.0f;  // our own body: look past it
			}
			return std::nullopt;
		}

		// The ping our player means: what the crosshair is on (an NPC, a friend, an item lying there), else the surface
		// under it, else where they stand. The ray goes from the camera along the player's look; the targets near it
		// are the loaded references within reach (PingRules::ChooseTarget picks one).
		Protocol::Ping AimedPing(RE::PlayerCharacter* a_player)
		{
			const auto [cell, worldspace] = SpaceOf(a_player);
			const auto& feet = a_player->data.location;
			Protocol::Ping ping{ 0, cell, worldspace, feet.x, feet.y, feet.z };

			const auto  ray = LookNow(a_player);
			const auto& eye = ray.from;
			const auto surface = SurfaceAlong(a_player->GetParentCell(), ray, feet);

			std::vector<PingRules::Candidate>  candidates;
			std::vector<RE::TESObjectREFR*>    refs;
			if (const auto tes = RE::TES::GetSingleton()) {
				tes->ForEachReferenceInRange(RE::NiPoint3{ eye.x, eye.y, eye.z }, PingRules::REACH, [&](RE::TESObjectREFR* a_ref) {
					if (!a_ref || a_ref == a_player || a_ref->IsDisabled() || a_ref->IsDeleted() || !a_ref->Get3D() || candidates.size() >= 2048) {
						return RE::BSContainer::ForEachResult::kContinue;
					}
					const auto& at = a_ref->data.location;
					if (const auto actor = a_ref->As<RE::Actor>()) {
						const auto friendId = RemotePlayers::PlayerIdFor(actor->GetFormID());
						candidates.push_back({ friendId ? Protocol::PingKind::kPlayer : Protocol::PingKind::kActor, friendId, { at.x, at.y, at.z + PingRules::ACTOR_MIDDLE }, PingRules::ACTOR_RADIUS });
						refs.push_back(a_ref);
					} else if (IsItem(a_ref)) {
						candidates.push_back({ Protocol::PingKind::kItem, 0, { at.x, at.y, at.z + 5.0f }, PingRules::ITEM_RADIUS });
						refs.push_back(a_ref);
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
			}

			const auto chosen = PingRules::ChooseTarget(ray, surface, candidates);
			if (!chosen) {
				const auto spot = PingRules::SpotFor(ray, surface, { feet.x, feet.y, feet.z });
				ping.x = spot.x;
				ping.y = spot.y;
				ping.z = spot.z;
				return ping;
			}
			const auto& candidate = candidates[*chosen];
			const auto  ref = refs[*chosen];
			const auto  base = ref->GetObjectReference();
			ping.kind = candidate.kind;
			ping.x = ref->data.location.x;
			ping.y = ref->data.location.y;
			ping.z = ref->data.location.z;
			if (candidate.kind == Protocol::PingKind::kPlayer) {
				ping.target = candidate.id;
				return ping;
			}
			ping.base = base && Protocol::IsShareableRef(base->GetFormID()) ? base->GetFormID() : 0;
			ping.name = base ? std::string{ RE::TESFullName::GetFullName(*base) } : std::string{};
			if (ping.name.size() > Protocol::MAX_PING_NAME_LENGTH) {
				auto cut = Protocol::MAX_PING_NAME_LENGTH;
				while (cut > 0 && (static_cast<unsigned char>(ping.name[cut]) & 0xC0) == 0x80) {
					--cut;  // not in the middle of a character
				}
				ping.name.resize(cut);
			}
			ping.target = candidate.kind == Protocol::PingKind::kActor ? NpcSync::SessionId(ref->GetFormID()) :
			              Protocol::IsShareableRef(ref->GetFormID())   ? ref->GetFormID() :
			                                                             0;
			return ping;
		}

		std::string NameOrFriend(std::uint32_t a_playerId)
		{
			const auto name = RemotePlayers::NameOf(a_playerId);
			return name.empty() ? Text::Get("party.a_friend") : name;
		}

		void TellPing(std::uint32_t a_pinger, PingRules::Mark& a_mark)
		{
			if (std::exchange(a_mark.told, true)) {
				return;
			}
			const auto what = SaysOf(a_mark);
			const auto where = WhereOf(a_mark.ping);
			if (a_pinger == localId) {
				Hud::Notify(Text::Format("party.called", { { "what", what }, { "where", where } }));
				return;
			}
			Hud::Notify(Text::Format("party.ping", { { "player", NameOrFriend(a_pinger) }, { "what", what }, { "where", where } }));
		}

		// Who is on their way to a ping: one line for each, ours as well once the server passed it on.
		void TellAnswers(std::uint32_t a_pinger, PingRules::Mark& a_mark)
		{
			for (auto& answer : a_mark.answers) {
				if (std::exchange(answer.told, true)) {
					continue;
				}
				if (answer.playerId == localId) {
					Hud::Notify(Text::Format("party.ping_answer_ours", { { "pinger", NameOrFriend(a_pinger) } }));
				} else if (a_pinger == localId) {
					Hud::Notify(Text::Format("party.ping_answer_to_us", { { "player", NameOrFriend(answer.playerId) } }));
				} else {
					Hud::Notify(Text::Format("party.ping_answer", { { "player", NameOrFriend(answer.playerId) }, { "pinger", NameOrFriend(a_pinger) } }));
				}
			}
		}

		// The HUD's line for each ping that hasn't had one, or means something else since: ours and our friends'. Then those of
		// who is on their way.
		void TellPings()
		{
			for (auto& [pinger, mark] : pings.Marks()) {
				TellPing(pinger, mark);
				TellAnswers(pinger, mark);
			}
		}

		// Once, ever (bPingHintShown): what the ping key does, a little after the first friend is in the world with us.
		std::optional<Clock::time_point> friendHereSince;
		void HintAtPing(Clock::time_point a_now)
		{
			static bool shown = false;  // this run: the setting is read at the start
			const auto& settings = Config::Get();
			if (shown || settings.pingHintShown || settings.keyPing == 0) {
				return;
			}
			if (localId == 0 || !Player() || std::ranges::none_of(RemotePlayers::List(), [](const auto& a_info) { return a_info.state.has_value(); })) {
				friendHereSince.reset();
				return;
			}
			if (!friendHereSince) {
				friendHereSince = a_now;
			}
			if (a_now - *friendHereSince < 10s || !Hud::IsSettled() || GameStop::Now()) {
				return;
			}
			shown = true;
			Config::Write("bPingHintShown", "true");
			Hud::NotifyToRead(Text::Format("party.ping_hint", { { "key", UiKeyNames::Display(settings.keyPing) } }));
		}

		const char* KindName(Protocol::PingKind a_kind)
		{
			switch (a_kind) {
			case Protocol::PingKind::kSpot:
				return "spot";
			case Protocol::PingKind::kActor:
				return "actor";
			case Protocol::PingKind::kItem:
				return "item";
			case Protocol::PingKind::kPlayer:
				return "player";
			}
			return "?";
		}

		// How a friend is and where, as it follows their name (" (100% HP, level 1) - Sanctuary Hills, 7 m"): each part "" when there's nothing to say.
		struct Details
		{
			std::string state;     // health and level, or that they are down or dead
			std::string place;     // the place they say they are in
			std::string position;  // how far off, or that they can't be reached or are loading
		};

		Details DetailsParts(const RemotePlayers::Info& a_player)
		{
			Details out;
			if (const auto it = known.find(a_player.id); it != known.end() && it->second.hasStatus) {
				const auto& status = it->second.status;
				out.state = status.downed ? Text::Get("player.down") : status.health == 0 ? Text::Get("player.dead") :
				                                                                            Text::Format("player.status", { { "hp", status.health }, { "level", status.level } });
				out.place = PlaceName(status.location, status.cell);
			}
			if (a_player.unreachable) {
				out.position = Text::Get("player.unreachable");  // not "loading" and not where they last were
			} else if (a_player.state) {
				out.position = DistanceTo(a_player.state->cell, a_player.state->worldspace, a_player.state->x, a_player.state->y);
			} else {
				out.position = Text::Get("player.loading");
			}
			return out;
		}

		std::string DetailsOf(const RemotePlayers::Info& a_player)
		{
			const auto  details = DetailsParts(a_player);
			std::string out;
			if (!details.state.empty()) {
				out += " (" + details.state + ")";
			}
			if (!details.place.empty()) {
				out += " - " + details.place;
			}
			if (!details.position.empty()) {
				out += ", " + details.position;
			}
			return out;
		}

		// A row of the panel's list of players: color, marker, name, how they are, where.
		std::string PanelRow(const RemotePlayers::Info& a_player)
		{
			const auto details = DetailsParts(a_player);
			const auto where = details.place.empty() || details.position.empty() ? details.place + details.position : details.place + ", " + details.position;
			return std::format("{:06X}\t{}\t{}\t{}\t{}", Compass::MarkerColor(a_player.id), Compass::MarkerShape(a_player.id), a_player.name, details.state, where);
		}

		std::string Describe(const RemotePlayers::Info& a_player)
		{
			return std::format("{} [{}]{}", a_player.name, Compass::MarkerName(a_player.id), DetailsOf(a_player));
		}

		// How far and which way a friend is ("30 m NE"), or where they are when that is elsewhere, or that they are loading.
		std::string WhereIs(const RemotePlayers::Info& a_player)
		{
			if (a_player.unreachable) {
				return Text::Get("player.unreachable");
			}
			if (!a_player.state) {
				return Text::Get("player.loading");
			}
			auto where = DistanceTo(a_player.state->cell, a_player.state->worldspace, a_player.state->x, a_player.state->y);
			if (where.empty()) {
				const auto it = known.find(a_player.id);
				const auto place = it != known.end() && it->second.hasStatus ? PlaceName(it->second.status.location, it->second.status.cell) : std::string{};
				where = place.empty() ? Text::Get("party.somewhere_else") : Text::Format("party.at_place", { { "place", place } });
			}
			return where;
		}

		// The frame our player got out of last, as the engine keeps it (PlayerCharacter::lastUsedPowerArmor).
		ArmorFrames::LastFrame LastFrameOf(RE::PlayerCharacter* a_player)
		{
			ArmorFrames::LastFrame last;
			const auto frame = a_player->lastUsedPowerArmor.get();
			if (!frame || frame->IsDeleted()) {
				return last;
			}
			const auto base = frame->GetObjectReference();
			const auto cell = frame->GetParentCell();
			last.found = true;
			last.disabled = frame->IsDisabled();
			last.frame = Equipment::IsPowerArmorFrame(base);
			last.ref = frame->GetFormID();
			last.base = base ? base->GetFormID() : 0;
			if (cell) {
				last.cell = cell->IsInterior() ? cell->GetFormID() : 0;
				last.worldspace = !cell->IsInterior() && cell->worldSpace ? cell->worldSpace->GetFormID() : 0;
			}
			last.x = frame->data.location.x;
			last.y = frame->data.location.y;
			last.z = frame->data.location.z;
			last.heading = frame->data.angle.z;
			return last;
		}

		std::optional<Protocol::PlayerStatus> SampleStatus()
		{
			const auto player = Player();
			const auto values = RE::ActorValue::GetSingleton();
			if (!player || !values || !values->health) {
				return std::nullopt;
			}
			const auto& owner = static_cast<const RE::ActorValueOwner&>(*player);
			const float maximum = owner.GetPermanentActorValue(*values->health);
			const float current = owner.GetActorValue(*values->health);
			Protocol::PlayerStatus status;
			status.location = player->currentLocation ? player->currentLocation->GetFormID() : 0;
			status.cell = SpaceOf(player).first;
			status.health = DownRules::StatusHealth(player->IsDead(false), Downed::IsDown() || Downed::DownForScript(), current, maximum);
			status.level = static_cast<std::uint16_t>((std::max)(player->GetLevel(), std::int16_t{ 0 }));
			// What the session's legendary chance is made of (sLegendaryDifficulty, docs/SHARED-ROLLS.md).
			const auto difficulty = RollHook::OwnDifficulty();
			status.difficulty = difficulty.level;
			status.legendaryMult = difficulty.legendaryMult;
			status.downed = Downed::WaitsForHelp();
			status.opening = Story::InOpening();
			status.talkingTo = NpcSync::TalkClaimed();  // only a conversation that is ours (NpcSync, TalkOwner)
			status.light = player->IsPipboyLightOn();
			// The kind of menu we are in (the Pip-Boy, paused, a container...), never what it shows: friends' stand-ins of us
			// raise their Pip-Boy, and show an icon over the head (MenuIcons).
			status.menu = MenuKinds::Of([](OpenMenus::Menu a_menu) { return OpenMenus::Open(a_menu); });
			// The engine's PlayerInPowerArmor said false on a player visibly in a frame (1.11.240); the
			// ExtraPowerArmor on the actor and the furniture it occupies are what the game itself keeps.
			status.powerArmor = Equipment::InPowerArmor(player);
			// The exit's states, 3 as it begins to 6 (its update, +98CF80, ID 2219457; 2 is in it, 7 out).
			const auto armorState = status.powerArmor ? Equipment::PowerArmorState(player) : std::uint8_t{ 7 };
			status.leavingArmor = armorState >= 3 && armorState <= 6;
			// The frame is the furniture occupied when the armor went on, or the engine's worn frame when the game was loaded
			// in it, remembered for as long as it stays on (see ArmorFrames::OwnWear and WornSeat).
			const auto wear = ownWear.Update(
				status.powerArmor,
				[&] {
					const auto seatOf = [](const RE::TESObjectREFR* a_ref) {
						const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
						return ArmorFrames::Seat{ .ref = a_ref ? a_ref->GetFormID() : 0, .base = base ? base->GetFormID() : 0, .frame = Equipment::IsPowerArmorFrame(base) };
					};
					const auto middle = player->currentProcess ? player->currentProcess->middleHigh : nullptr;
					const auto seat = middle ? middle->occupiedFurniture.get() : nullptr;
					// After a load in the armor nothing is sat in; the engine's own worn frame names it (see WornSeat).
					const auto held = Equipment::PowerArmorFrameOf(player);
					return ArmorFrames::WornSeat(seatOf(seat.get()), seatOf(held && !held->IsDeleted() ? held.get() : nullptr));
				},
				// A frame lent to us is our copy of a friend's: named by its spawn id, which their game and every other
				// resolve to their own (FrameLoans).
				[](std::uint32_t a_ref) { return FrameLoans::WornSpawnOf(a_ref); },
				Clock::now());
			status.powerArmorFrame = wear.frame;
			status.powerArmorFrameRef = wear.frameRef;
			// Out of it: the frame we got out of last, where it stands (see ArmorFrames::TellParked). Friends show a copy
			// there, in the station we parked it in or wherever we left it.
			// Not while it is lent (FrameLoans): it stands hidden here, and the borrower wears it. Nor the copy lent to us, which
			// we only just got out of: it is the owner's spawn, and every other game already stands it there.
			auto last = LastFrameOf(player);
			// One of ours given back far from where it was lent, waiting to be moved there (FrameLoans::MoveWaiting): told
			// where it waits to go, as its states tell (NpcSync's FrameState), where every friend's game has its copy. Told
			// where it still stands here, it matched no copy of theirs (Spawns::FrameCopyAt), and each placed a parked copy of
			// it there: a second suit at the spot it was lent from, for as long as the move waits.
			if (const auto waiting = FrameLoans::MoveWaiting(last.ref)) {
				last.cell = waiting->first.cell;
				last.worldspace = waiting->first.worldspace;
				last.x = waiting->first.x;
				last.y = waiting->first.y;
				last.z = waiting->first.z;
				last.heading = waiting->second;
			}
			status.parked =FrameLoan::TellsParked(FrameLoans::LentOut(last.ref), FrameLoans::BorrowedCopy(last.ref)) ? ArmorFrames::TellParked(status.powerArmor, last) : std::nullopt;
			// Whether we lend our own frames to friends who ask (bLendPowerArmor).
			status.lends = Config::Get().lendPowerArmor;
			// The chair, bed, workbench or terminal we use: friends put our stand-in in the same one (not a frame: above).
			// (Nor our invisible chair in a friend's vehicle: our state tells of that seat.)
			status.seat = PassengerSeat::Chair() != 0 ? std::nullopt : StandInSeat::Tell(Seats::Read(player, status.powerArmor).own);
			if (wear.unknown) {
				REX::WARN("Party: in power armor for a second and what we sit in ({:08X}) is no frame; friends are told we are in power armor with no frame, and see our pieces with no frame copy", wear.seat);
			}
			return status;
		}

		void SendStatus(Clock::time_point a_now)
		{
			const auto status = SampleStatus();
			if (!status) {
				return;
			}
			const bool changed = !sentStatus || *sentStatus != *status;
			// A conversation begun or over goes out this frame, past STATUS_MIN_GAP: it is what keeps friends' companion claims
			// and the server's takeovers off the NPC our player talks to (NpcSync, TalkOwner), and NpcSync's talk claim of it
			// leaves this same frame (Session runs NpcSync's frame first).
			const bool talk = sentStatus && sentStatus->talkingTo != status->talkingTo;
			if ((changed && (talk || a_now - lastStatusSent >= STATUS_MIN_GAP)) || a_now >= nextStatus) {
				outgoing.push_back(Protocol::Encode(*status, Protocol::MessageType::kReportStatus));
				sentStatus = status;
				lastStatusSent = a_now;
				nextStatus = a_now + STATUS_INTERVAL;
			}
		}

		void Heartbeat(Clock::time_point a_now)
		{
			// Loading screens stall the main thread; answers that waited meanwhile aren't the
			// connection's fault.
			static Clock::time_point lastFrame{};
			if (a_now - lastFrame > 1s || !WorldSync::InWorld()) {
				lastAck = (std::max)(lastAck, a_now - 1s);
			}
			lastFrame = a_now;
			if (lastAck == Clock::time_point{}) {
				lastAck = a_now;  // start the clock with the session
			}

			if (a_now >= nextHeartbeat) {
				nextHeartbeat = a_now + HEARTBEAT_INTERVAL;
				heartbeatsSent[++heartbeatToken] = a_now;
				while (heartbeatsSent.size() > 10) {
					heartbeatsSent.erase(heartbeatsSent.begin());
				}
				outgoing.push_back(Protocol::Encode(Protocol::Heartbeat{ heartbeatToken }, Protocol::MessageType::kHeartbeat));
			}
			if (!unstable && a_now - lastAck > UNSTABLE_AFTER) {
				unstable = true;
				REX::INFO("Party: connection to the host is unstable");
				Hud::Notify(Text::Get("party.unstable"));
			}
		}

		const RE::ActorValueInfo* ExperienceInfo()
		{
			const auto values = RE::ActorValue::GetSingleton();
			return values ? values->experience : nullptr;
		}

		// Our catch-up factors from the host's rule, our level and the levels of the players here (not those still in
		// the opening, nor any not heard from): CatchUpXp::Of. Off, or alone, they are 1. A change of a whole percent
		// is logged once.
		void UpdateCatchUp(RE::PlayerCharacter* a_player)
		{
			const auto percent = HostRules::Get().catchUpXp;
			if (percent == 0 || localId == 0) {
				catchUp = {};
				return;
			}
			const auto ownLevel = static_cast<std::uint16_t>((std::max)(a_player->GetLevel(), std::int16_t{ 0 }));
			// Every frame, so no allocation: the levels in a fixed buffer (a session holds far fewer players).
			std::array<std::uint16_t, 64> levels{ ownLevel };
			std::size_t                   count = 1;
			for (const auto& [id, entry] : known) {
				if (id != localId && entry.hasStatus && !entry.status.opening && count < levels.size()) {
					levels[count++] = entry.status.level;
				}
			}
			catchUp = CatchUpXp::Of(percent, ownLevel, std::span<const std::uint16_t>{ levels.data(), count });
			const auto now = CatchUpXp::Percent(catchUp);
			if (!catchUpLogged || *catchUpLogged != now) {
				catchUpLogged = now;
				REX::INFO("Party: catch-up XP: level {}, the players' average {}: {:+}% on our own XP, x{:.2f} on our share of friends' kills", ownLevel, catchUp.average, (std::max)(now, 0), catchUp.share);
			}
		}

		// The menus whose use earns XP (a lock picked, a terminal hacked, something crafted or built), as their events
		// timed them (OpenMenus::TimesOf): kill XP held over one gets no top-up (CatchUpXp::MenuEarnedXp).
		constexpr std::array<OpenMenus::Menu, 8> XP_MENUS{ OpenMenus::Menu::kLockpicking, OpenMenus::Menu::kTerminal, OpenMenus::Menu::kTerminalHolotape, OpenMenus::Menu::kExamine,
			OpenMenus::Menu::kCooking, OpenMenus::Menu::kWorkshop, OpenMenus::Menu::kPowerArmorMod, OpenMenus::Menu::kRobotMod };

		std::array<CatchUpXp::MenuSeen, XP_MENUS.size()> XpMenusSeen()
		{
			std::array<CatchUpXp::MenuSeen, XP_MENUS.size()> seen;
			for (std::size_t i = 0; i < XP_MENUS.size(); ++i) {
				const auto times = OpenMenus::TimesOf(XP_MENUS[i]);
				seen[i] = CatchUpXp::MenuSeen{ times.open, times.openedAt, times.closedAt };
			}
			return seen;
		}

		// For the log: a_at in seconds before a_now (the line's own time), as "-1.234 s".
		std::string Before(Clock::time_point a_at, Clock::time_point a_now)
		{
			return std::format("{:+.3f} s", -std::chrono::duration<float>(a_now - a_at).count());
		}

		// For the log: each XP menu open now or opened or closed in the last minute, with those times before a_now.
		std::string DescribeXpMenus(const std::array<CatchUpXp::MenuSeen, XP_MENUS.size()>& a_menus, Clock::time_point a_now)
		{
			std::string out;
			for (std::size_t i = 0; i < XP_MENUS.size(); ++i) {
				const auto& menu = a_menus[i];
				const auto  recent = [&](Clock::time_point a_at) { return a_at != Clock::time_point{} && a_at <= a_now && a_now - a_at < 60s; };
				const auto  when = [&](Clock::time_point a_at) { return recent(a_at) ? Before(a_at, a_now) : a_at == Clock::time_point{} ? "never" : "over a minute ago"; };
				if (!menu.open && !recent(menu.openedAt) && !recent(menu.closedAt)) {
					continue;
				}
				out += std::format("{}{} opened {} closed {}{}", out.empty() ? "" : ", ", OpenMenus::NAMES[static_cast<std::size_t>(XP_MENUS[i])], when(menu.openedAt),
					when(menu.closedAt), menu.open ? " (open now)" : "");
			}
			return out.empty() ? "no XP menu in the last minute" : out;
		}

		// Kill XP held to share (FlushHeldXp). The kill (death event) and its XP can come in either order: the death event
		// waits for the victim's next AI update.
		void HoldXp(float a_xp, Clock::time_point a_since)
		{
			if (heldXp <= 0.0f) {
				heldSince = a_since;
			}
			heldXp += a_xp;
		}

		// Kill XP as the engine's kill gives it (KillMoveSync's hook, WorldSync::TakeKillXp): exactly that is held to share,
		// and every other gain is no kill's (a quest's, a lock's, a terminal's, a discovery's), whenever it comes.
		void TrackXpExactly(RE::PlayerCharacter* a_player, const RE::ActorValueInfo& a_info, Clock::time_point a_now)
		{
			(void)WorldSync::TakePlayerKills();  // death events no longer tell which XP is a kill's
			const float xp = static_cast<const RE::ActorValueOwner&>(*a_player).GetActorValue(a_info);
			// The kill may run off the main thread, so its grant and its NoteKillXp can fall either side of this read: a take
			// with its XP not yet read comes off a later gain (killXpUnseen), and a gain read with its kill not yet told waits
			// one poll (otherXp) for it before it is called no kill's.
			float kill = WorldSync::TakeKillXp();
			if (kill > 0.0f) {
				HoldXp(kill, a_now);
				const float late = (std::min)(kill, otherXp);
				otherXp -= late;
				kill -= late;
				killXpUnseen += kill;
			}
			if (otherXp >= 1.0f) {
				QuestRewards::OnOwnXp(otherXp);  // no kill's: a turn-in stage's quest XP is claimed from these (QuestRewards)
			}
			otherXp = 0.0f;
			if (lastXp && xp > *lastXp) {
				float       gain = xp - *lastXp;
				const float ofKills = (std::min)(gain, killXpUnseen);
				killXpUnseen -= ofKills;
				gain -= ofKills;
				const float credited = (std::min)(gain, xpCredit);
				xpCredit -= credited;
				gain -= credited;
				otherXp = gain;
			}
			if (lastXp && xp < *lastXp) {
				killXpUnseen = 0.0f;  // our experience went down (a load, a console change): nothing of the kills to look for
			}
			lastXp = xp;
		}

		// Kill XP by timing, where the hook isn't in (another plugin's patch at the call): XP within KILL_XP_WINDOW after a
		// death event naming our player, or UNCLAIMED_XP_WINDOW before it.
		void TrackXpByTiming(RE::PlayerCharacter* a_player, const RE::ActorValueInfo& a_info, Clock::time_point a_now)
		{
			const auto player = a_player;
			const auto info = &a_info;
			const auto hold = [](float a_xp, Clock::time_point a_since) { HoldXp(a_xp, a_since); };
			// The window runs only while the game plays: a menu that stops it holds the victim's fall, and so the death
			// event that claims the XP, for as long as it is up (XpClaim).
			if (const auto expired = unclaimed.Tick(a_now, GameStop::Now())) {
				// Not a kill's (a quest's, a lock's, a discovery's): not reported or topped up.
				if (expired->xp >= 1.0f && catchUp.ownGain > 1.0f) {
					REX::DEBUG("Party: catch-up XP: {:.0f} XP gained at {} claimed by no kill of ours in {} s of play (the game stopped {:.1f} s of it): not reported, no top-up; {}",
						expired->xp, Before(expired->since, a_now), std::chrono::duration_cast<std::chrono::seconds>(UNCLAIMED_XP_WINDOW).count(),
						std::chrono::duration<float>(expired->stopped).count(), DescribeXpMenus(XpMenusSeen(), a_now));
				}
			}
			if (WorldSync::TakePlayerKills() > 0) {
				killWindowEnd = a_now + KILL_XP_WINDOW;
				if (const auto claimed = unclaimed.Claim(); claimed.xp >= 1.0f) {
					hold(claimed.xp, claimed.since);
				}
			}
			const float xp = static_cast<const RE::ActorValueOwner&>(*player).GetActorValue(*info);
			if (lastXp && xp > *lastXp) {
				float gain = xp - *lastXp;
				const float credited = (std::min)(gain, xpCredit);
				xpCredit -= credited;
				gain -= credited;
				if (gain >= 1.0f && a_now >= killWindowEnd) {
					QuestRewards::OnOwnXp(gain);  // no kill's: a turn-in stage's quest XP is claimed from these (QuestRewards)
				}
				if (gain >= 1.0f && a_now < killWindowEnd) {
					hold(gain, a_now);
				} else if (gain >= 1.0f) {
					// Held for a death event to come, unless the game stood stopped since the last frame: a terminal's or
					// a lock's XP then (told to QuestRewards above as no kill's), never claimed by a kill.
					unclaimed.Gain(gain, a_now);
				}
			}
			lastXp = xp;
		}

		// Kill XP held XP_HOLD, then reported for the friends' shares (or withheld), and topped up behind the party's level.
		void FlushHeldXp(RE::PlayerCharacter* a_player, Clock::time_point a_now)
		{
			const auto player = a_player;

			if (heldXp > 0.0f && a_now - heldSince >= XP_HOLD) {
				// By timing, a quest stage's or a discovery's XP in the hold's window may be in the hold: withheld then. Exact kill
				// XP (the hook) holds none but the kills', so it is never withheld (an encounter quest's stage at a kill took the
				// kill's share). The quest and map checks poll (every 0.5 s and 2 s), so look a little before too.
				const bool exact = KillMoveSync::XpHookInstalled();
				const auto from = heldSince - 1s;
				const bool byStage = !exact && QuestSync::LastStageChange() >= from;
				if (byStage || (!exact && MapShare::LastDiscovery() >= from)) {
					++xpWithheld;
					if (xpWithheld <= XP_LOGGED) {
						// Which quest's stage (or a discovery) made it so: an encounter's own stage at a kill would keep every
						// kill of that fight from the friends.
						const auto  quest = byStage ? QuestSync::LastStageChangeQuest() : 0;
						const auto  form = quest ? RE::TESForm::GetFormByID<RE::TESQuest>(quest) : nullptr;
						const char* name = form ? form->GetFullName() : nullptr;
						REX::INFO("Party: our kill XP {:.0f} (first gained at {}) is not shared: {} came in its window, so some of it may be that XP{}", heldXp, Before(heldSince, a_now),
							byStage ? std::format("a stage of {:08X} '{}' ({})", quest, name ? name : "", Before(QuestSync::LastStageChange(), a_now)) : std::string{ "a map discovery" },
							xpWithheld == XP_LOGGED ? " (no more such lines; xpWithheld counts them)" : "");
					}
				} else if (heldXp >= 1.0f) {
					const auto sent = (std::min)(heldXp, Protocol::MAX_XP_SHARE);
					outgoing.push_back(Protocol::Encode(Protocol::XpGain{ 0, sent }, Protocol::MessageType::kReportXp));
					xpReported += sent;
					if (++xpReports <= XP_LOGGED) {
						REX::INFO("Party: our kill XP {:.0f} (first gained at {}) is reported for the friends' shares{}", sent, Before(heldSince, a_now),
							xpReports == XP_LOGGED ? " (no more such lines; xpReported counts them)" : "");
					}
					// Behind the players' average level, our kill XP is topped up here, once it is known to be a kill's
					// (quest and discovery XP are never: kills only). Not when a menu that earns XP (a lock, a terminal,
					// a workbench, the workshop) was open at any point of the window, by the menus' own open and close
					// times (CatchUpXp::MenuEarnedXp): that XP is in the hold with the kill's and would be farmed at up
					// to twice. The extra is credited so the next poll neither reports it as a kill's nor tops it up again.
					const auto bonus = CatchUpXp::Bonus(catchUp, heldXp);
					if (bonus > 0) {
						const auto  menus = XpMenusSeen();
						const bool  withheld = !exact && CatchUpXp::MenuEarnedXp(menus, heldSince, a_now);  // exact: no menu's XP is held
						std::string decision;
						if (withheld) {
							++catchUpWithheld;
							decision = std::format("a menu that earns XP was open in the window: no top-up ({} withheld)", catchUpWithheld);
						} else if (!player->IsDead(false) && !Story::InOpening() && WorldSync::InWorld()) {
							ConsoleQueue::Run(std::format("player.modav experience {}", bonus));
							xpCredit += static_cast<float>(bonus);
							catchUpGiven += static_cast<float>(bonus);
							if (catchUpNotice < 1.0f) {
								catchUpNoticeAt = a_now + XP_NOTICE_DELAY;
							}
							catchUpNotice += static_cast<float>(bonus);
							decision = std::format("no menu that earns XP in the window: +{} given", bonus);
						} else {
							decision = std::format("+{} not given: dead, in the opening or out of the world", bonus);
						}
						// The hold flushed now (the line's time); its window and the XP menus' times are before it. A
						// withheld top-up is logged as it always was; the rest only at sLogLevel=debug.
						const auto line = std::format("Party: catch-up XP: {:.0f} kill XP first gained at {}, its window from {}, flushed now; {}; {}", heldXp, Before(heldSince, a_now),
							Before(heldSince - CatchUpXp::MENU_LOOKBACK, a_now), DescribeXpMenus(menus, a_now), decision);
						if (withheld) {
							REX::INFO("{}", line);
						} else {
							REX::DEBUG("{}", line);
						}
					}
				}
				heldXp = 0.0f;
			}

			if (xpNotice >= 1.0f && a_now >= xpNoticeAt) {
				Hud::Notify(Text::Format("party.xp", { { "xp", std::format("{:.0f}", xpNotice) } }));
				xpNotice = 0.0f;
			}
			if (catchUpNotice >= 1.0f && a_now >= catchUpNoticeAt) {
				Hud::Notify(Text::Format("party.catchup_xp", { { "xp", std::format("{:.0f}", catchUpNotice) } }));
				catchUpNotice = 0.0f;
			}
		}

		// Reports XP we got for kills, so the others get their share.
		void TrackXp(Clock::time_point a_now)
		{
			const auto player = Player();
			const auto info = ExperienceInfo();
			if (!player || !info) {
				return;
			}
			UpdateCatchUp(player);
			if (KillMoveSync::XpHookInstalled()) {
				TrackXpExactly(player, *info, a_now);
			} else {
				TrackXpByTiming(player, *info, a_now);
			}
			FlushHeldXp(player, a_now);
		}

		RE::bhkCharacterController* Controller(RE::Actor* a_actor)
		{
			const auto process = a_actor->currentProcess;
			return process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
		}

		std::string Where(const RE::NiPoint3& a_at)
		{
			return std::format("({:.0f},{:.0f},{:.0f})", a_at.x, a_at.y, a_at.z);
		}

		// Until the player has landed after a teleport: no fall damage, and then the travel autosave. Saved in the air,
		// a bleed-out loaded the fall again (TeleportRules.h).
		void Land(RE::PlayerCharacter* a_player, Clock::time_point a_now)
		{
			if (!landing.Active()) {
				return;
			}
			using CharacterState = RE::IMovementState::CHARACTER_STATE;
			const auto state = static_cast<const RE::IMovementState&>(*a_player).DoGetCharacterState();
			const bool inAir = state == CharacterState::kJumping || state == CharacterState::kInAir;
			if (inAir && landing.HoldsFall(a_now)) {
				// The fall counts from here, so landing from it does the damage of no fall. Never raised: a start the
				// engine already put lower stays.
				if (const auto controller = Controller(a_player)) {
					if (!fallLogged) {
						fallLogged = true;  // the field's units, once: the player's z beside it
						REX::INFO("Party: holding the fall after the teleport: fall start {:.0f}, player z {:.0f}", controller->fallStartHeight, a_player->data.location.z);
					}
					controller->fallStartHeight = (std::min)(controller->fallStartHeight, a_player->data.location.z);
					controller->fallTime = 0.0f;
				}
			}
			const TeleportRules::Footing footing{ .loaded = a_player->Get3D() != nullptr,
				.onGround = !inAir,
				.alive = !a_player->IsDead(false) && !Downed::IsDown(),
				.loading = Hud::LoadingScreenUp() };
			switch (landing.Update(a_now, footing)) {
			case TeleportRules::Step::kSave:
				REX::INFO("Party: landed after the teleport at {}", Where(a_player->data.location));
				// The engine does not count a coc, cow or SetPosition as travel, so it made none of the autosaves a load
				// door or fast travel makes, and the save a death loads was often many minutes old (AutoSaveRules.h).
				AutoSave::AfterTeleport();
				break;
			case TeleportRules::Step::kLanded:
				REX::INFO("Party: landed after the teleport at {}", Where(a_player->data.location));
				break;
			case TeleportRules::Step::kNoSave:
				REX::INFO("Party: no autosave after the teleport: the player {}", footing.alive ? "did not stand on the ground in 30 s" : "is down or dead");
				break;
			default:
				break;
			}
		}

		void FinishTeleport(Clock::time_point a_now)
		{
			const auto player = Player();
			if (player) {
				Land(player, a_now);
			}
			if (!pendingTeleport) {
				return;
			}
			if (!player && Hud::LoadingScreenUp()) {
				return;  // on the way, however long the load takes
			}
			// Asked of a player in no cell too: one who stays in none (PlayerOutOfWorld.h) had it pending for ever.
			if (a_now > pendingTeleport->deadline) {
				REX::INFO("Party: the teleport did not arrive in {} s; the player stays where they are", std::chrono::duration_cast<std::chrono::seconds>(TELEPORT_TIMEOUT).count());
				pendingTeleport.reset();
				return;
			}
			if (!player || SpaceOf(player) != std::pair{ pendingTeleport->cell, pendingTeleport->worldspace } || !player->Get3D() || Hud::LoadingScreenUp()) {
				return;
			}
			// A cow within the worldspace we are in already: the space matches before the load does. Not until the player
			// stands in the cell it loaded, beside the friend's spot (else this SetPosition is the far one again).
			const auto to = pendingTeleport->position;
			if (pendingTeleport->worldspace != 0 && TeleportRules::NeedsLoad(player->data.location.x, player->data.location.y, to.x, to.y)) {
				return;
			}
			// Down or dead since the friend's spot came: moved now, the bleed-out or death would play out there.
			if (player->IsDead(false) || Downed::IsDown()) {
				REX::INFO("Party: the teleport is called off: the player is down or dead");
				pendingTeleport.reset();
				return;
			}
			Rides::GetOurPlayerOff();  // boarded meanwhile: the seat's controller would put them back on it
			player->SetPosition(to, true);
			const auto friendId = pendingTeleport->playerId;
			pendingTeleport.reset();
			if (friendId != 0) {
				arrival = Arrival{ friendId, a_now };
				storyFollow.Done(friendId);
				REX::INFO("Party: arrived beside player {} at {}", friendId, Where(to));
			} else {
				REX::INFO("Party: arrived back at {}", Where(to));
			}
			landing.Begin(a_now, friendId != 0);  // a way back is no travel: no autosave of it
			fallLogged = false;
		}

		// The console command that loads a place, by its editor ID ("" = it has none, or there is no such place here).
		std::string LoadCommand(std::uint32_t a_cell, std::uint32_t a_worldspace, const RE::NiPoint3& a_position)
		{
			if (const auto cell = a_cell ? RE::TESForm::GetFormByID<RE::TESObjectCELL>(a_cell) : nullptr) {
				const std::string editorId = cell->GetFormEditorID();
				return editorId.empty() ? "" : std::format("coc {}", editorId);
			}
			if (const auto world = RE::TESForm::GetFormByID<RE::TESWorldSpace>(a_worldspace)) {
				const std::string editorId = world->GetFormEditorID();
				return editorId.empty() ? "" : std::format("cow {} {} {}", editorId, TeleportRules::GridOf(a_position.x), TeleportRules::GridOf(a_position.y));
			}
			return {};
		}

		// Loads a place by its command and has FinishTeleport put our player at the spot in it.
		void LoadThenMove(const std::string& a_command, std::uint32_t a_id, std::uint32_t a_cell, std::uint32_t a_worldspace, const RE::NiPoint3& a_position)
		{
			RemotePlayers::DespawnAll();
			Rides::WeTravel();
			Gifts::Travelling();
			ConsoleQueue::Run(a_command);
			pendingTeleport = PendingTeleport{ a_cell, a_worldspace, a_position, Clock::now() + TELEPORT_TIMEOUT, a_id };
		}

		// Our player to a place near a friend: straight there in the same place and a cell away at most, else their cell or
		// worldspace is loaded first and FinishTeleport does the rest. False: the place has no name to load it by.
		bool Bring(RE::PlayerCharacter* a_player, std::uint32_t a_id, const std::string& a_name, std::uint32_t a_cell, std::uint32_t a_worldspace, const RE::NiPoint3& a_position);

		// Why the player can't teleport right now (the key of the text saying so; "" = they can). Teleporting out of a
		// conversation, a scene or furniture (a workbench, a vertibird seat) can leave a quest
		// stuck, and Survival has no fast travel (but the way after a friend a quest took somewhere: TeleportRules::StoryFollow).
		std::string TeleportBlocked(RE::PlayerCharacter* a_player, std::uint32_t a_target)
		{
			if (Story::InOpening()) {
				return Story::Why() == Story::Opening::kUnnamed ? "party.cant_teleport_unnamed" : "party.cant_teleport_opening";
			}
			if (OpenMenus::Open(OpenMenus::Menu::kDialogue)) {
				return "party.cant_teleport_talking";
			}
			// A memory (Kellogg's, the Memory Den's, DiMA's) keeps what it took until its own way out brings the player back:
			// taken out of it, they could neither finish it nor get those back.
			if (const auto [cell, world] = SpaceOf(a_player); IsMemorySpace(cell, world)) {
				return "party.cant_teleport_memory";
			}
			// Not a scene a friend's stage started here: the friend is playing it, and their later stages end it.
			if (const auto scene = a_player->GetCurrentScene(); scene && scene->GetFormID() != QuestSync::SessionScene()) {
				return "party.cant_teleport_scene";
			}
			if (static_cast<int>(a_player->DoGetSitSleepState()) != 0) {
				return "party.cant_teleport_busy";
			}
			if (a_player->GetDifficultyLevel() >= RE::DifficultyLevel::kSurvival && !storyFollow.Allows(a_target, Clock::now())) {
				return "party.cant_teleport_survival";
			}
			return {};
		}

		void HandleHotkeys()
		{
			for (const auto action : Hotkeys::Poll()) {
				// The menu is how you get into a session, so it doesn't need one.
				if (action == Hotkeys::Action::kMenu) {
					UiPages::OpenFromKey();
					continue;
				}
				// The developer HUD is for testing a game alone too. Written to the ini as the About row does.
				if (action == Hotkeys::Action::kDevHud) {
					auto&      settings = Config::Mutable();
					const bool on = !settings.developerHud;
					settings.developerHud = on;
					Config::Write("bDeveloperHud", on ? "true" : "false");
					continue;
				}
				if (localId == 0) {
					Hud::Notify(Text::Get("party.not_in_session"));
					continue;
				}
				// While down, holding the teleport key gives up instead.
				if (action == Hotkeys::Action::kTeleportGo && Downed::IsDown()) {
					Downed::GiveUp();
					continue;
				}
				switch (action) {
				case Hotkeys::Action::kPlayerList:
					ShowPlayerList();
					break;
				case Hotkeys::Action::kTeleportPick:
					PickTeleportTarget();
					break;
				case Hotkeys::Action::kTeleportGo:
					TeleportToTarget();
					break;
				case Hotkeys::Action::kPing:
					TouchPing({ PingGestures::Meaning::kLook, false });
					break;
				case Hotkeys::Action::kPingEnemy:
					TouchPing({ PingGestures::Meaning::kEnemy, true });
					break;
				case Hotkeys::Action::kPingGoing:
					TouchPing({ PingGestures::Meaning::kGoing, false });
					break;
				case Hotkeys::Action::kWhere:
					ShowWhere();
					break;
				case Hotkeys::Action::kChat:
					UiPages::OpenChat();
					break;
				case Hotkeys::Action::kTogether:
					Together::Tap();
					break;
				case Hotkeys::Action::kTogetherList:
					UiPages::OpenTogether();
					break;
				case Hotkeys::Action::kEmotePoint:
				case Hotkeys::Action::kEmoteCheer:
				case Hotkeys::Action::kEmoteClap:
					Emote(action == Hotkeys::Action::kEmotePoint ? Protocol::ShotAction::kPoint : action == Hotkeys::Action::kEmoteCheer ? Protocol::ShotAction::kCheer : Protocol::ShotAction::kClap);
					break;
				case Hotkeys::Action::kMenu:
				case Hotkeys::Action::kDevHud:
					break;  // handled above
				}
			}
		}

		std::optional<RemotePlayers::Info> FindPlayer(std::uint32_t a_id)
		{
			for (auto& info : RemotePlayers::List()) {
				if (info.id == a_id) {
					return info;
				}
			}
			return std::nullopt;
		}

		// A bound key as the HUD names it: as the Controls page does, in the player's language (T, not "key 54").
		std::string KeyName(std::uint32_t a_vk)
		{
			return UiKeyNames::Display(a_vk);
		}
	}

	// An emote: our stand-in plays it for the others, and so do we (third person shows it).
	// (A frame has its own skeleton and animation graph: the human arm animation of a point, cheer or clap there slid the
	// player's view sideways. Refused with a line saying why.)
	void Emote(std::uint8_t a_action)
	{
		if (const auto player = Player(); player && Equipment::InPowerArmor(player)) {
			Hud::Notify(Text::Get("party.no_emote_armor"));
			return;
		}
		WeaponFire::QueueAction(a_action);
		if (const auto idle = WeaponFire::EmoteIdleName(a_action)) {
			ConsoleQueue::Run(std::format("player.playidle {}", idle));
		}
	}

	void SetLocalPlayer(std::uint32_t a_id)
	{
		localId = a_id;
	}

	void Frame()
	{
		const auto now = Clock::now();
		HandleHotkeys();
		FinishTeleport(now);
		PlayerOutOfWorld::Frame(now, localId != 0);
		AutoSave::Frame();
		pings.Expire(now);
		FollowPings();
		TellPings();
		HintAtPing(now);
		// Not in the opening: no friend could get there to help.
		Downed::Frame(localId != 0 && !RemotePlayers::List().empty() && !Story::InOpening());
		if (localId == 0) {
			GroupHits::Restore();  // out of a session (nothing when already the game's own)
			return;
		}
		SendStatus(now);
		Heartbeat(now);
		TrackXp(now);
		// Group difficulty (the host's iGroupDifficulty): our player's hits take less off NPCs the more players are
		// here (those in the opening left out), put back as they leave.
		std::size_t players = 1;
		for (const auto& [id, entry] : known) {
			players += id != localId && entry.hasStatus && !entry.status.opening;
		}
		GroupHits::Update(HostRules::Get().groupDifficulty, players);
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		auto packets = std::exchange(outgoing, {});
		for (auto& packet : Downed::TakeOutgoing()) {
			packets.push_back(std::move(packet));
		}
		return packets;
	}

	void ApplyStatus(const Protocol::PlayerStatus& a_status)
	{
		FrameLoans::OnStatus(a_status.playerId, a_status.lends);  // whether a press on their frame asks them for it
		auto&      entry = known[a_status.playerId];
		const auto name = RemotePlayers::NameOf(a_status.playerId);
		if (entry.hasStatus) {
			const auto& before = entry.status;
			const auto  news = DownRules::ReadFriendStatus(before.downed, before.health, a_status.downed, a_status.health);
			if (news == DownRules::FriendNews::kDown) {
				// Holding the teleport key goes to them.
				teleportTarget = a_status.playerId;
				const auto target = FindPlayer(a_status.playerId);
				const auto where = Rides::RidesWithUs(a_status.playerId) ? Text::Get("player.right_here") : target && target->state ? DistanceTo(target->state->cell, target->state->worldspace, target->state->x, target->state->y) : std::string{};
				REX::INFO("Party: player {} is down", a_status.playerId);
				Hud::Notify(where.empty() ? Text::Format("party.friend_down_far", { { "player", name }, { "key", KeyName(Config::Get().keyTeleport) } }) :
				                            Text::Format("party.friend_down_near", { { "player", name }, { "where", where } }));
			} else if (news == DownRules::FriendNews::kDied) {
				REX::INFO("Party: player {} died", a_status.playerId);
				Hud::Notify(Text::Format("party.friend_died", { { "player", name } }));
			} else if (news == DownRules::FriendNews::kBackUp) {
				REX::INFO("Party: player {} is back up", a_status.playerId);
				Hud::Notify(Text::Format("party.friend_back_up", { { "player", name } }));
			}
		}
		NpcSync::OnPeerTalk(a_status.playerId, a_status.talkingTo);
		entry.status = a_status;
		entry.hasStatus = true;
		RemotePlayers::SetLight(a_status.playerId, a_status.light);
		RemotePlayers::SetMenu(a_status.playerId, a_status.menu);
		RemotePlayers::SetPowerArmor(a_status.playerId, a_status.powerArmor, a_status.leavingArmor, a_status.powerArmorFrame, a_status.powerArmorFrameRef, a_status.parked);
		RemotePlayers::SetSeat(a_status.playerId, a_status.seat);
		RemotePlayers::SetHealth(a_status.playerId, a_status.health, a_status.downed);
		Downed::SetFriendDown(a_status.playerId, a_status.downed);
	}

	// A friend's ping: on our compass and in the world in their color for PingRules::LIFETIME (in place of their last one),
	// and a HUD line naming what it is and how far, from the next frame: a word that comes with it is in that line.
	void ApplyPing(const Protocol::Ping& a_ping)
	{
		++pingsReceived;
		pings.Add(a_ping, Clock::now());
		REX::INFO("Party: player {} pinged a {} (target {:08X}, ours {:08X})", a_ping.playerId, KindName(a_ping.kind), a_ping.target,
			LocalTarget(a_ping) ? LocalTarget(a_ping)->GetFormID() : 0);
	}

	void ApplyPingWord(const Protocol::PingWord& a_word)
	{
		++pingWordsReceived;
		pings.Word(a_word);
		if (a_word.about != 0) {
			REX::INFO("Party: player {} is on their way to player {}'s ping", a_word.playerId, a_word.about);
			return;
		}
		REX::INFO("Party: player {}'s ping: {}", a_word.playerId, a_word.word == Protocol::PingWord::GONE ? "gone" : std::format("meaning {}", a_word.word));
	}

	void ApplyXp(const Protocol::XpGain& a_gain)
	{
		const auto player = Player();
		// Ahead of the players' average level, less of a friend's kill (catch-up XP): CatchUpXp::Factors::share.
		const float share = a_gain.xp * Config::Get().xpShare * catchUp.share;
		if (!player || player->IsDead(false) || share < 1.0f || !WorldSync::InWorld() || Story::InOpening()) {
			if (++xpSharesSkipped <= XP_LOGGED) {
				REX::INFO("Party: player {}'s kill XP {:.0f} gives us no share: {}", a_gain.playerId, a_gain.xp,
					!player                ? "no player"
					: player->IsDead(false) ? "our player is dead"
					: share < 1.0f          ? std::format("our share {:.2f} (x{:.2f} the ini's, x{:.2f} catch-up) is under 1", share, Config::Get().xpShare, catchUp.share)
					                        : "out of the world or in the opening");
			}
			return;
		}
		const auto amount = std::lround(share);
		ConsoleQueue::Run(std::format("player.modav experience {}", amount));
		xpCredit += static_cast<float>(amount);
		xpShared += static_cast<float>(amount);
		if (++xpShares <= XP_LOGGED) {
			REX::INFO("Party: +{} XP, our share of player {}'s kill XP {:.0f}{}", amount, a_gain.playerId, a_gain.xp, xpShares == XP_LOGGED ? " (no more such lines; xpShared counts them)" : "");
		}
		if (xpNotice < 1.0f) {
			xpNoticeAt = Clock::now() + XP_NOTICE_DELAY;
		}
		xpNotice += static_cast<float>(amount);
	}

	void GiveQuestXp(std::uint32_t a_xp)
	{
		const auto player = Player();
		if (!player || a_xp == 0) {
			return;
		}
		ConsoleQueue::Run(std::format("player.modav experience {}", a_xp));
		xpCredit += static_cast<float>(a_xp);  // ours to give, not a kill of ours
	}

	void ApplyHeartbeatAck(const Protocol::Heartbeat& a_beat)
	{
		const auto now = Clock::now();
		const auto it = heartbeatsSent.find(a_beat.token);
		if (it == heartbeatsSent.end()) {
			return;
		}
		roundTripMs = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second).count());
		heartbeatsSent.erase(heartbeatsSent.begin(), std::next(it));
		lastAck = now;
		if (unstable) {
			unstable = false;
			REX::INFO("Party: connection to the host restored");
			Hud::Notify(Text::Get("party.restored"));
		}
		slowAnswers = roundTripMs > HIGH_PING_MS ? slowAnswers + 1 : 0;
		if (slowAnswers >= 5 && now >= nextPingWarning) {
			nextPingWarning = now + 60s;
			REX::INFO("Party: high ping to the host ({} ms)", roundTripMs);
			Hud::Notify(Text::Format("party.high_ping", { { "ms", roundTripMs } }));
		}
	}

	void OnActorDied(const Protocol::ActorDeath& a_death)
	{
		// Whose kill: the reporter's own, or the friend's their game names (a blow of theirs on an NPC it runs).
		const auto by = Protocol::KillerOf(a_death);
		if (by == 0) {
			return;
		}
		const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_death.refId);
		const auto base = ref ? ref->GetObjectReference() : nullptr;
		const auto victim = base ? std::string{ RE::TESFullName::GetFullName(*base) } : std::string{};
		const auto killer = RemotePlayers::NameOf(by);  // none for our own player: no line for our own kills
		if (victim.empty() || killer.empty()) {
			return;
		}
		// Once per victim, and at most 3 kill messages per 5 s, so a big fight doesn't bury everything else (KillFeed.h).
		if (killFeed.Show(a_death.refId, Clock::now())) {
			REX::INFO("Party: player {} killed {:08X}", by, a_death.refId);
			Hud::Notify(Text::Format("party.killed", { { "killer", killer }, { "victim", victim } }));
		}
	}

	bool FriendInOpening()
	{
		return std::ranges::any_of(known, [](const auto& a_entry) { return a_entry.first != localId && a_entry.second.hasStatus && a_entry.second.status.opening; });
	}

	bool InMemory()
	{
		const auto [cell, world] = SpaceOf(Player());
		return IsMemorySpace(cell, world);
	}

	void OnPlayerLeft(std::uint32_t a_id)
	{
		known.erase(a_id);
		NpcSync::OnPeerGone(a_id);
		Downed::OnPlayerLeft(a_id);
		pings.Forget(a_id);
		storyFollow.Done(a_id);
		if (teleportTarget == a_id) {
			teleportTarget = 0;
		}
	}

	std::vector<std::string> PlayerLines()
	{
		std::vector<std::string> lines;
		for (const auto& player : RemotePlayers::List()) {
			lines.push_back(Describe(player));
		}
		return lines;
	}

	std::string PanelPlayer(std::uint32_t a_id)
	{
		const auto player = FindPlayer(a_id);
		return player ? PanelRow(*player) : std::string{};
	}

	std::vector<std::string> PanelPlayers()
	{
		std::vector<std::string> rows;
		for (const auto& player : RemotePlayers::List()) {
			rows.push_back(PanelRow(player));
		}
		return rows;
	}

	void ShowPlayerList()
	{
		const auto players = RemotePlayers::List();
		const auto ping = roundTripMs ? " (" + Text::Format("party.ping_info", { { "ms", roundTripMs } }) + ")" : std::string{};
		Hud::Notify(players.empty()        ? Text::Get("party.alone") :
		            players.size() == 1    ? Text::Format("party.count_one", { { "ping", ping } }) :
		                                     Text::Format("party.count_many", { { "n", players.size() }, { "ping", ping } }));
		for (const auto& player : players) {
			Hud::Notify(Describe(player));
		}
	}

	void ShowWhere()
	{
		const auto players = RemotePlayers::List();
		if (players.empty()) {
			Hud::Notify(Text::Get("party.alone"));
			return;
		}
		for (const auto& player : players) {
			Hud::Notify(Text::Format("party.where", { { "player", player.name }, { "where", WhereIs(player) } }));
		}
	}

	void PickTeleportTarget()
	{
		const auto players = RemotePlayers::List();
		if (players.empty()) {
			Hud::Notify(Text::Get("party.no_teleport_target"));
			return;
		}
		// The next player after the current pick (players are sorted by ID).
		auto next = std::ranges::find_if(players, [](const auto& a_player) { return a_player.id > teleportTarget; });
		if (next == players.end()) {
			next = players.begin();
		}
		teleportTarget = next->id;
		Hud::Notify(Text::Format("party.teleport_prompt", { { "player", Describe(*next) }, { "key", KeyName(Config::Get().keyTeleport) } }));
	}

	void TeleportTo(std::uint32_t a_id)
	{
		teleportTarget = a_id;
		TeleportToTarget();
	}

	std::string TeleportProblem()
	{
		const auto player = Player();
		const auto reason = player ? TeleportBlocked(player, teleportTarget) : std::string{};
		return reason.empty() ? std::string{} : Text::Get(reason);
	}

	std::string PlayerLine(std::uint32_t a_id)
	{
		const auto player = FindPlayer(a_id);
		return player ? Describe(*player) : std::string{};
	}

	void TeleportToTarget()
	{
		auto target = teleportTarget ? FindPlayer(teleportTarget) : std::nullopt;
		if (!target) {
			const auto players = RemotePlayers::List();
			if (players.size() != 1) {
				Hud::Notify(players.empty() ? Text::Get("party.no_teleport_target") :
				                              Text::Format("party.teleport_choose", { { "key", KeyName(Config::Get().keyTeleport) } }));
				return;
			}
			target = players.front();
		}
		const auto player = Player();
		if (!player || player->IsDead(false)) {
			return;
		}
		if (const auto reason = TeleportBlocked(player, target->id); !reason.empty()) {
			REX::INFO("Party: can't teleport to player {}: {}", target->id, Text::GetEnglish(reason));
			Hud::Notify(Text::Get(reason));
			return;
		}
		// In a DLC or mod our game does not have: their last state is where they were, not where they are.
		if (target->unreachable) {
			REX::INFO("Party: can't teleport to player {}: they are in a place our game does not have", target->id);
			Hud::Notify(Text::Format("party.cant_teleport_unreachable", { { "player", target->name } }));
			return;
		}
		if (!target->state) {
			REX::INFO("Party: can't teleport to player {}: no position from them yet", target->id);
			Hud::Notify(Text::Format("party.cant_find", { { "player", target->name } }));
			return;
		}
		// Their opening is a place (and a time) that doesn't exist in our game.
		if (const auto it = known.find(target->id); it != known.end() && it->second.hasStatus && it->second.status.opening) {
			REX::INFO("Party: can't teleport to player {}: they are still in the opening", target->id);
			Hud::Notify(Text::Format("party.still_in_vault", { { "player", target->name } }));
			return;
		}
		// A memory is its player's alone (StageRules::SOLO): one taken into another player's would be in it without its way in,
		// in that player's own memory.
		if (IsMemorySpace(target->state->cell, target->state->worldspace)) {
			REX::INFO("Party: can't teleport to player {}: they are in a memory", target->id);
			Hud::Notify(Text::Format("party.in_memory", { { "player", target->name } }));
			return;
		}
		const auto& state = *target->state;
		Bring(player, target->id, target->name, state.cell, state.worldspace, { state.x, state.y, state.z + 10.0f });
	}

	bool BringTo(std::uint32_t a_id, std::uint32_t a_cell, std::uint32_t a_worldspace, const RE::NiPoint3& a_position)
	{
		const auto player = Player();
		const auto name = RemotePlayers::NameOf(a_id);
		return player && Bring(player, a_id, name.empty() ? Text::Get("quest.a_friend") : name, a_cell, a_worldspace, { a_position.x, a_position.y, a_position.z + 10.0f });
	}

	bool BringBack(std::uint32_t a_cell, std::uint32_t a_worldspace, const RE::NiPoint3& a_position)
	{
		const auto command = LoadCommand(a_cell, a_worldspace, a_position);
		if (command.empty()) {
			return false;
		}
		landing.Cancel();  // as Bring: this one lands on its own
		FadeWatch::Arm("took the player back into the world");
		LoadThenMove(command, 0, a_cell, a_worldspace, a_position);
		return true;
	}

	bool Arriving()
	{
		return pendingTeleport.has_value();
	}

	namespace
	{
		bool Bring(RE::PlayerCharacter* player, std::uint32_t a_id, const std::string& a_name, std::uint32_t a_cell, std::uint32_t a_worldspace, const RE::NiPoint3& position)
		{
			landing.Cancel();  // an earlier teleport's: this one lands on its own
			pendingTeleport.reset();

			// Same place, a cell away at most: go straight there. Elsewhere, or farther across the worldspace we are in (a
			// SetPosition beyond the loaded cells put the player far from the friend, in the air: TeleportRules.h): load their
			// cell or worldspace first, then SetPosition once there (FinishTeleport). The stand-ins are taken out first
			// (RemotePlayers::DespawnAll, as before a save): disabled in this frame, before the engine clears the cells for the
			// coc or cow later in it, and deleted a second later, their records kept out of every save meanwhile (a stand-in
			// left with no cell crashed the next save). Not deleted at once: a physics job of the frames after still handles a
			// collision with one just beside the player (the crash a save's flush had). They are placed again where we arrive.
			const auto from = player->data.location;
			const bool sameSpace = SpaceOf(player) == std::pair{ a_cell, a_worldspace };
			if (sameSpace && (a_cell != 0 || !TeleportRules::NeedsLoad(from.x, from.y, position.x, position.y))) {
				const bool travel = AutoSaveRules::TeleportIsTravel(true, a_cell != 0, from.GetDistance(position));
				FadeWatch::Arm("moved the player to a friend");
				// SetPosition (+C60B50, ID 2229706) leaves a rider in a vertibird's seat, whose controller would have them back on it in
				// the next frame. So does the engine's own travel, by the coc or cow below (Rides::WeTravel).
				Rides::GetOurPlayerOff();
				player->SetPosition(position, true);
				landing.Begin(Clock::now(), travel);
				fallLogged = false;
				arrival = Arrival{ a_id, Clock::now() };
				storyFollow.Done(a_id);
				REX::INFO("Party: teleported to player {}, from {} to {}", a_id, Where(from), Where(position));
				Hud::Notify(Text::Format("party.teleported", { { "player", a_name } }));
				return true;
			}
			const auto command = LoadCommand(a_cell, a_worldspace, position);
			if (a_cell != 0 && RE::TESForm::GetFormByID<RE::TESObjectCELL>(a_cell)) {
				if (command.empty()) {
					REX::INFO("Party: can't teleport to player {}: cell {:08X} has no editor ID", a_id, a_cell);
					Hud::Notify(Text::Format("party.cant_teleport_into", { { "player", a_name } }));
					return false;
				}
			} else if (RE::TESForm::GetFormByID<RE::TESWorldSpace>(a_worldspace)) {
				if (command.empty()) {
					REX::INFO("Party: can't teleport to player {}: worldspace {:08X} has no editor ID", a_id, a_worldspace);
					Hud::Notify(Text::Format("party.cant_teleport_into", { { "player", a_name } }));
					return false;
				}
				if (sameSpace) {
					REX::INFO("Party: player {} is beyond the cells loaded here (from {} to {}): their cell loads first", a_id, Where(from), Where(position));
				}
			} else {
				REX::INFO("Party: can't teleport to player {}: no cell {:08X} or worldspace {:08X} here", a_id, a_cell, a_worldspace);
				Hud::Notify(Text::Format("party.cant_teleport_to", { { "player", a_name } }));
				return false;
			}
			FadeWatch::Arm("teleported the player to a friend");
			LoadThenMove(command, a_id, a_cell, a_worldspace, position);
			REX::INFO("Party: teleporting to player {}", a_id);
			Hud::Notify(Text::Format("party.teleporting", { { "player", a_name } }));
			return true;
		}
	}

	std::string OfferFollow(std::uint32_t a_id)
	{
		// Holding the teleport key goes to them, as for a friend who is down.
		teleportTarget = a_id;
		storyFollow.Offer(a_id, Clock::now());
		const auto player = Player();
		if (!player) {
			return {};
		}
		if (const auto reason = TeleportBlocked(player, a_id); !reason.empty()) {
			return Text::Get(reason);
		}
		if (const auto target = FindPlayer(a_id); target && target->unreachable) {
			return Text::Format("party.cant_teleport_unreachable", { { "player", target->name } });
		} else if (target && target->state && IsMemorySpace(target->state->cell, target->state->worldspace)) {
			return Text::Format("party.in_memory", { { "player", target->name } });
		}
		return {};
	}

	std::string TeleportKeyName()
	{
		return KeyName(Config::Get().keyTeleport);
	}

	std::optional<Clock::time_point> TeleportedTo(std::uint32_t a_id)
	{
		return arrival && arrival->playerId == a_id ? std::optional{ arrival->at } : std::nullopt;
	}

	bool TeleportingTo(std::uint32_t a_id)
	{
		return pendingTeleport && pendingTeleport->playerId == a_id;
	}

	// As the game's own crosshair: NiCamera::ViewPointToRay at the middle of the view (+16D1460 ID 2270338, asked for by
	// +DA6640 ID 2233959) is the world camera's place and the first row of its rotation. The marks are drawn with that
	// camera too, so a ping lies under the crosshair in first and third person.
	PingRules::Ray LookNow(RE::PlayerCharacter* a_player)
	{
		if (const auto drawn = RE::Main::WorldRootCamera()) {
			const auto& at = drawn->world.translate;
			const auto& forward = drawn->world.rotate.entry[0];
			if (const auto ray = PingRules::CameraRay({ at.x, at.y, at.z }, { forward.x, forward.y, forward.z })) {
				return *ray;
			}
		}
		// No camera to ask: the player's own heading.
		const auto&    feet = a_player->data.location;
		PingRules::Vec eye{ feet.x, feet.y, feet.z + 120.0f };
		if (const auto camera = RE::PlayerCamera::GetSingleton(); camera && camera->cameraRoot) {
			const auto& at = camera->cameraRoot->world.translate;
			if (std::isfinite(at.x) && std::isfinite(at.y) && std::isfinite(at.z) && (at.x != 0.0f || at.y != 0.0f || at.z != 0.0f)) {
				eye = { at.x, at.y, at.z };
			}
		}
		return PingRules::LookRay(eye, a_player->data.angle.z, a_player->data.angle.x);
	}

	void TouchPing(const PingGestures::Touch& a_touch)
	{
		const auto player = Player();
		if (!player) {
			return;
		}
		if (localId == 0) {
			Hud::Notify(Text::Get("party.not_in_session"));
			return;
		}
		const auto space = SpaceOf(player);
		if ((space.first == 0) == (space.second == 0)) {
			return;  // nowhere the others could place it
		}
		const auto sayWord = [](std::uint8_t a_word) {
			const Protocol::PingWord word{ localId, a_word };
			outgoing.push_back(Protocol::Encode(word, Protocol::MessageType::kPingWord));
			++pingWordsSent;
			pings.Word(word);
		};
		const auto now = Clock::now();
		const auto look = LookNow(player);
		const auto mine = pings.Marks().find(localId);
		const bool on = mine != pings.Marks().end() && std::pair{ mine->second.ping.cell, mine->second.ping.worldspace } == space &&
		                PingRules::OnMark(look, PingRules::MarkSpot(mine->second.ping));
		const auto theirs = PingRules::FriendsMark(look, pings.Marks(), localId, space.first, space.second);
		// Every server here passes the words on: one of another minor version lets nobody in.
		switch (ownPing.Touched(a_touch, now, on, true, theirs.has_value())) {
		case PingGestures::Do::kNothing:
			++pingsTooSoon;
			return;
		case PingGestures::Do::kChange:
			sayWord(std::to_underlying(a_touch.meaning));
			REX::INFO("Party: our ping means {} now", std::to_underlying(a_touch.meaning));
			return;
		case PingGestures::Do::kTakeAway:
			sayWord(Protocol::PingWord::GONE);
			REX::INFO("Party: our ping is taken away");
			return;
		case PingGestures::Do::kAnswer:
			// Shown once the server passed it on to everybody, us too: then it is about the ping the others have.
			if (theirs && !pings.Answered(localId, *theirs)) {
				outgoing.push_back(Protocol::Encode(Protocol::PingWord{ localId, Protocol::PingWord::ON_MY_WAY, *theirs }, Protocol::MessageType::kPingWord));
				++pingWordsSent;
				REX::INFO("Party: on our way to player {}'s ping", *theirs);
			}
			return;
		case PingGestures::Do::kPlace:
			break;
		}
		auto ping = AimedPing(player);
		if (!Protocol::InWorld(ping.x) || !Protocol::InWorld(ping.y) || !Protocol::InWorld(ping.z)) {
			ownPing.Missed();
			return;  // a spot the engine handed us as no number: friends' games would refuse it, and the next press may do
		}
		outgoing.push_back(Protocol::Encode(ping, Protocol::MessageType::kPing));
		++pingsSent;
		ping.playerId = localId;
		pings.Add(ping, now);
		const auto meaning = ownPing.Placed(now);
		REX::INFO("Party: pinged a {} (target {:08X}, base {:08X}), meaning {}", KindName(ping.kind), ping.target, ping.base, std::to_underlying(meaning));
		if (meaning != PingGestures::Meaning::kLook) {
			sayWord(std::to_underlying(meaning));
		}
	}

	std::vector<PingMarker> PingMarkers()
	{
		std::vector<PingMarker> markers;
		for (const auto& [pinger, mark] : pings.Marks()) {
			markers.push_back({ pinger, mark.ping.cell, mark.ping.worldspace, mark.ping.x, mark.ping.y, PingRules::ReadingOf(mark), PingRules::MarkSpot(mark.ping), mark.answers.size() });
		}
		return markers;
	}

	std::uint32_t RoundTripMs()
	{
		return roundTripMs;
	}

	void OnGameLoaded()
	{
		// The loaded save has its own XP: the difference isn't something we earned.
		lastXp.reset();
		killXpUnseen = 0.0f;
		otherXp = 0.0f;
		unclaimed.Reset();
		heldXp = 0.0f;
		killWindowEnd = {};
		ownWear.Forget();
		landing.Cancel();  // the teleport was in the game left behind: no autosave of the one just loaded
		pendingTeleport.reset();  // and no move into the one just loaded
		arrival.reset();
		storyFollow.Reset();
		PlayerOutOfWorld::Forget();  // the good spot was in the game left behind
	}

	void Reset()
	{
		localId = 0;
		known.clear();
		GroupHits::Restore();  // out of the session our hits are the game's own again
		catchUp = {};
		catchUpLogged.reset();
		outgoing.clear();
		sentStatus.reset();
		heartbeatsSent.clear();
		lastAck = {};
		roundTripMs = 0;
		unstable = false;
		slowAnswers = 0;
		OnGameLoaded();
		xpCredit = 0.0f;
		teleportTarget = 0;
		pendingTeleport.reset();
		landing.Cancel();
		Downed::Reset();
		pings.Clear();
		ownPing.Reset();
		friendHereSince.reset();
	}

	std::string Describe()
	{
		std::string out = std::format("party: rtt={}ms unstable={} xp={:.0f} xpCredit={:.0f} xpWithheld={} xpReported={:.0f}/{} xpShared={:.0f}/{} xpSharesSkipped={} catchUp={:+}%/x{:.2f} avg={} given={:.0f} withheld={}", roundTripMs, unstable, lastXp.value_or(-1.0f), xpCredit, xpWithheld, xpReported, xpReports, xpShared, xpShares, xpSharesSkipped,
			(std::max)(CatchUpXp::Percent(catchUp), 0), catchUp.share, catchUp.average, catchUpGiven, catchUpWithheld);
		out += " " + GroupHits::Describe();
		for (const auto& [id, entry] : known) {
			out += std::format(" [{} hp={} lvl={} loc={:08X} cell={:08X}{}]", id, entry.status.health, entry.status.level, entry.status.location, entry.status.cell, entry.status.downed ? " downed" : "");
		}
		for (const auto& info : RemotePlayers::List()) {
			out += info.unreachable ? std::format(" [friend {} unreachable]", info.id) : info.state ? std::format(" [friend {} cell={:08X} ws={:08X}]", info.id, info.state->cell, info.state->worldspace) : std::format(" [friend {} no state]", info.id);
		}
		out += std::format(" pings: sent={} received={} tooSoon={} words={}/{}", pingsSent, pingsReceived, pingsTooSoon, pingWordsSent, pingWordsReceived);
		for (const auto& [pinger, mark] : pings.Marks()) {
			const auto ref = LocalTarget(mark.ping);
			out += std::format(" [ping {} {} means={} target={:08X} ours={:08X} base={:08X} at={:.0f},{:.0f},{:.0f} left={}s coming={}]", pinger, KindName(mark.ping.kind), std::to_underlying(mark.meaning), mark.ping.target, ref ? ref->GetFormID() : 0,
				mark.ping.base, mark.ping.x, mark.ping.y, mark.ping.z, std::chrono::duration_cast<std::chrono::seconds>(mark.until - Clock::now()).count(), mark.answers.size());
		}
		return out + " " + PlayerOutOfWorld::Describe() + " " + Downed::Describe();
	}
}
