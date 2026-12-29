#include "game/CopyWatch.h"
#include "game/EventTap.h"

#include "game/CopyHealth.h"
#include "game/GameClock.h"
#include "game/GroupHits.h"
#include "game/LinkedTargets.h"
#include "game/NpcSync.h"
#include "game/Puppets.h"
#include "game/RemoteEdits.h"
#include "game/RemotePlayers.h"
#include "game/RollingLog.h"
#include "game/SaveGuard.h"
#include "game/SessionDeaths.h"
#include "game/Spawns.h"
#include "game/WeaponFire.h"
#include "game/WorkshopSync.h"
#include "game/WorldSync.h"

#include "Protocol.h"

namespace CopyWatch
{
	namespace
	{
		// The book's time is the world's (GameClock: the game's frame time, the time multiplier in it), so its windows are
		// the world's seconds under the group's VATS slow motion or Jet: a missile's flight is 0.4 s of it however long the
		// wall clock took. The wall clock (Clock::now) is for the logs, the send rate (SEND_EVERY) and how long a copy is
		// remembered (COPY_SEEN_KEPT, LAST_HIT_KEPT).
		using Clock = CopyHealth::Clock;

		struct Hit
		{
			std::uint32_t     target = 0;
			std::uint32_t     cause = 0;
			bool              byPlayer = false;
			std::uint32_t     weapon = 0;
			std::uint32_t     source = 0;
			std::uint32_t     projectile = 0;
			float             damage = 0.0f;
			bool              usesHitData = false;
			bool              explosion = false;
			CopyHealth::Blow  blow;                 // what it was, for CopyHealth::OwnersToDeal (its explosion judged in Frame)
			bool              inHand = false;        // a weapon in hand that is no throwable (CopyHealth::Blow::inHand)
			std::uint32_t     flags = 0;             // HitData's flags as read, for the log: what the rig checks the throw rules against
			std::uint32_t     sourceRef = 0;         // HitData's source reference: an explosion's names it (WeaponFire::BlastAt)
			Clock::time_point at{};                  // the world's time (GameClock), as the book keeps it
		};

		struct Death
		{
			std::uint32_t id = 0;
			std::uint32_t killer = 0;
		};

		struct LastHit
		{
			std::string       what;
			Clock::time_point at{};
		};

		constexpr std::size_t MAX_INBOX = 512;
		constexpr auto        LAST_HIT_KEPT = 30s;
		// The death event comes when the dying is done, 3 s after the killing blow in the 2026-10-15 test (a copy is last seen
		// alive at the blow): 2 s took every copy's death for a takeover's.
		constexpr auto        COPY_SEEN_KEPT = 5s;

		std::mutex         inboxLock;
		std::vector<Hit>   hitInbox;
		std::vector<Death> deathInbox;

		CopyHealth::Book                          book;
		std::unordered_map<std::uint32_t, LastHit> lastHits;  // the last hit on each copy, for the logs
		// When each copy was last seen alive as one (for COPY_SEEN_KEPT): a death is a copy's only if it was one just
		// before. An NPC our game ran that a friend's game took over as it died (their player's blow claimed it) dies
		// here as theirs, but no copy of ours died.
		std::unordered_map<std::uint32_t, Clock::time_point> copiesSeen;
		// The health maximum each NPC has in the game that runs it, as its health reports say (RunnersMaximum), beside
		// our copy's: a copy whose maximum stands apart is said once (CopyHealth::Maxima), at most 20 lines a
		// RollingLog::WINDOW.
		CopyHealth::Maxima maxima;
		RollingLog::Budget maximaLog{ 20 };

		std::uint32_t hitsOnCopies = 0;
		std::uint32_t allyHits = 0;       // hits on copies by actors our game runs (our companion, our NPCs), kept as ours
		std::uint32_t restores = 0;       // times a copy was given back what something else took
		float         healthRestored = 0.0f;
		std::uint32_t copiesDied = 0;
		std::uint32_t reportsSet = 0;
		std::vector<Damage> damageOut;  // what our hits took off copies, by session id, to send
		std::unordered_map<std::uint32_t, Clock::time_point> lastDamageSent;  // when each copy's last went out (CopyHealth::SEND_EVERY)
		std::uint32_t damageSent = 0;
		std::uint32_t answersTaken = 0;    // answers to our damage heard (applied, ours to run, or refused; a late one for nothing in flight too)
		std::uint32_t refundsGiven = 0;    // ... refused: the copy got the health back
		float         healthRefunded = 0.0f;
		std::uint32_t lostGiven = 0;       // damage of ours never answered (CopyHealth::LOST_AFTER), given back
		float         healthLost = 0.0f;
		std::uint32_t owedGiven = 0;       // refunds a copy couldn't take as they came (no 3D), given back later (Book::Park)
		std::uint32_t leftToOwner = 0;  // throws' blows of ours on copies, left to the NPC's own game (OwnersToDeal)
		std::uint32_t blastsThere = 0, blastsOurs = 0;  // explosions' blows on copies judged: its owner's game sets it off too / ours alone
		std::uint32_t effectHits = 0;     // hits of ours on copies that put an effect on them (an enchantment's, a spell's: Book::OurEffect)
		std::uint32_t friendsBlasts = 0;  // blows on copies by explosions set off here for a friend, or a trap's, booked as the owner's
		float         damageTotal = 0.0f;
		std::uint32_t gainsTaken = 0;  // times a copy's gain of its own (no report behind it) was taken back
		float         healthTaken = 0.0f;
		std::uint32_t unseenHits = 0;  // drops on copies taken for our player's shots that no hit event came for (Book::Unseen)
		std::uint32_t unseenTold = 0;  // ... of the book's, told to hitEvents so far
		// Whether our game's hit events reach the mod (CopyHealth::HitEvents): while they don't, a shot books every copy in
		// its cone and an explosion of ours here alone every copy it reached. The warning is logged once a run.
		CopyHealth::HitEvents hitEvents;
		bool                  missingWarned = false;
		RollingLog::Budget    eventsLog{ 10 };
		std::uint32_t fallsSent = 0;   // damages sent for copies dead or dying here (Book::Fell: the killing blow, or what was booked before it)
		// Our player's aim as their last shot left (OurShots), for the next Frame to book on the copies it points at.
		std::optional<std::pair<CopyHealth::Aim, Clock::time_point>> shotAim;
		// Lines of each kind a RollingLog::WINDOW (they were for the whole run: a long session's log had none of its
		// later fights), and the counters every WINDOW.
		RollingLog::Budget hitLog{ 100 };
		RollingLog::Budget restoreLog{ 60 };
		RollingLog::Budget reportLog{ 40 };
		RollingLog::Budget deathLog{ 40 };
		RollingLog::Budget gainLog{ 40 };
		RollingLog::Budget unseenLog{ 20 };
		RollingLog::Budget answerLog{ 60 };
		RollingLog::Budget fallLog{ 40 };
		RollingLog::Every  summary;
		// One copy's gains come one a second while it is hurt (its own regeneration): its first is a line, the rest are
		// counted on its next one (RollingLog::Repeats), so one copy doesn't take the window's gain lines from the others.
		RollingLog::Repeats gainRepeats;

		const RE::ActorValueInfo* HealthInfo()
		{
			const auto values = RE::ActorValue::GetSingleton();
			return values ? values->health : nullptr;
		}

		float HealthOf(RE::Actor* a_actor)
		{
			const auto info = HealthInfo();
			return info ? static_cast<RE::ActorValueOwner*>(a_actor)->GetActorValue(*info) : -1.0f;
		}

		// The id the session knows one of our game's NPCs by (NpcSync::SessionId; 0: none). Our copy of a friend's spawn
		// is a copy like any other: a FF000F8B of the host's, its copy of the VM's raider, lay dead in the host's game
		// while the raider fought on in the VM's, and nothing here had watched it.
		std::uint32_t WireOf(std::uint32_t a_local)
		{
			return NpcSync::SessionId(a_local);
		}

		// " (spawn X)" when our NPC goes by a spawn id, for the logs.
		std::string SpawnNote(std::uint32_t a_local, std::uint32_t a_wire)
		{
			return a_wire != 0 && a_wire != a_local ? std::format(" (spawn {:08X})", a_wire) : std::string{};
		}

		// The player whose game runs the NPC (by its session id: WireOf), when it is not ours (0 otherwise, or out of a session).
		std::uint32_t OtherOwner(std::uint32_t a_id)
		{
			const auto local = NpcSync::LocalPlayer();
			const auto owner = NpcSync::Owner(a_id);
			return local != 0 && owner != 0 && owner != local ? owner : 0;
		}

		std::string KindOf(std::uint32_t a_id, bool a_byPlayer)
		{
			if (a_byPlayer) {
				return "our player";
			}
			if (a_id == 0) {
				return "nothing";
			}
			const auto form = RE::TESForm::GetFormByID(a_id);
			const auto actor = form ? form->As<RE::Actor>() : nullptr;
			if (!actor) {
				return form ? std::format("a reference, not an actor ({:08X})", form->As<RE::TESObjectREFR>() && form->As<RE::TESObjectREFR>()->GetObjectReference() ?
				                                                                      form->As<RE::TESObjectREFR>()->GetObjectReference()->GetFormID() :
				                                                                      0) :
				              "gone";
			}
			if (actor->IsPlayerRef()) {
				return "our player";
			}
			if (Puppets::IsPuppet(actor)) {
				return "a friend's stand-in";
			}
			const auto companion = NpcSync::IsOurCompanion(actor) ? ", our companion" : "";
			const auto wire = WireOf(a_id);
			if (wire == 0) {
				return std::format("an NPC of our game's own{}", companion);
			}
			const auto owner = NpcSync::Owner(wire);
			if (owner == 0) {
				return std::format("an NPC nobody runs{}", companion);
			}
			if (owner == NpcSync::LocalPlayer()) {
				return std::format("an NPC we run{}", companion);
			}
			return std::format("player {}'s NPC{}", owner, companion);
		}

		std::string Describe(const Hit& a_hit, bool a_ours)
		{
			return std::format("by {:08X} ({}{}), weapon {:08X}, source {:08X}, projectile {:08X}{}{}{}, damage {}, flags {:08X}{}", a_hit.cause, KindOf(a_hit.cause, a_hit.byPlayer),
				a_ours ? "; ours, reported" : "", a_hit.weapon, a_hit.source, a_hit.projectile, a_hit.explosion ? ", an explosion's" : "", a_hit.inHand ? ", in hand" : "",
				a_hit.blow.enchantment ? ", an enchantment's" : a_hit.blow.spellAlone ? ", a spell's" : "",
				a_hit.usesHitData ? std::format("{:.1f}", a_hit.damage) : std::string{ "unknown" }, a_hit.flags, a_hit.usesHitData ? "" : " (no hit data)");
		}

		std::string LastHitOn(std::uint32_t a_id, Clock::time_point a_now)
		{
			const auto it = lastHits.find(a_id);
			if (it == lastHits.end()) {
				return "none seen";
			}
			return std::format("{}, {} ms ago", it->second.what, std::chrono::duration_cast<std::chrono::milliseconds>(a_now - it->second.at).count());
		}

		// Hazards (a fire, gas, radiation a grenade or a mine leaves) within reach of the actor: their records.
		std::string HazardsNear(RE::Actor* a_actor)
		{
			std::string out;
			const auto  tes = RE::TES::GetSingleton();
			if (!tes) {
				return out;
			}
			tes->ForEachReferenceInRange(a_actor->data.location, 800.0f, [&](RE::TESObjectREFR* a_ref) {
				const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
				if (base && base->Is(RE::ENUM_FORM_ID::kHAZD) && out.size() < 200) {
					out += std::format(" {:08X}({:08X})", a_ref->GetFormID(), base->GetFormID());
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return out.empty() ? " none" : out;
		}
	}

	std::string GhostState(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return "?";
		}
		// The engine's own answer, then the flag after the extra data's header as it holds it.
		const auto  extra = a_actor->extraList ? a_actor->extraList->GetByType(RE::EXTRA_DATA_TYPE::kGhost) : nullptr;
		const char* held = !extra ? "none" : *reinterpret_cast<const bool*>(reinterpret_cast<std::uintptr_t>(extra) + sizeof(RE::BSExtraData)) ? "on" : "off";
		return std::format("{} (extra {})", a_actor->GetGhost() ? "on" : "off", held);
	}

	// Whether a reference is linked to a workbench as one of its settlement's items (WorkshopItemKeyword, as WorkshopSync
	// and NpcSync read it): a turret or a robot built there, WorkshopSync's copy of a friend's (unless its Detach took it
	// off: WorkshopSync::IsCopyMarked tells those), or a settler assigned there, one recruited at runtime among them.
	static bool LinkedToWorkshop(const RE::TESObjectREFR& a_ref)
	{
		// Read as every linked ref is (LinkedTargets): an entry holding the bench's form ID still names it.
		constexpr std::uint32_t WORKSHOP_ITEM_KEYWORD = 0x00054BA6;
		return LinkedTargets::IdUnder(a_ref, WORKSHOP_ITEM_KEYWORD) != 0;
	}

	CopyHealth::Cause CauseOf(std::uint32_t a_refId)
	{
		CopyHealth::Cause cause;
		const auto        form = a_refId != 0 ? RE::TESForm::GetFormByID(a_refId) : nullptr;
		const auto        actor = form ? form->As<RE::Actor>() : nullptr;
		if (!actor || actor->IsDeleted()) {
			return cause;
		}
		cause.actor = true;
		cause.player = actor->IsPlayerRef();
		cause.standIn = Puppets::IsPuppet(actor);
		cause.shareable = Protocol::IsShareableRef(a_refId);
		cause.owner = cause.shareable ? NpcSync::Owner(a_refId) : 0;
		cause.ourCompanion = NpcSync::IsOurCompanion(actor);
		// A runtime NPC of ours shared as a spawn and run by our game (CopyHealth::Judge): its copies in friends' games only
		// play its shots. Not one of a workshop's (WorkshopSync's turrets and robots fire for real in every game, a
		// friend's copy here too), nor a settler recruited at runtime (CopyHealth::OurSpawn).
		if (!cause.shareable && !cause.player && !cause.standIn) {
			const auto spawn = Spawns::OwnIdOf(a_refId);
			cause.ourSpawn = CopyHealth::OurSpawn({ .spawn = spawn, .owner = spawn != 0 ? NpcSync::Owner(spawn) : 0, .linkedToBench = LinkedToWorkshop(*actor),
													  .workshopCopy = WorkshopSync::IsCopyMarked(*actor) },
				NpcSync::LocalPlayer());
		}
		return cause;
	}

	CopyHealth::Blow BlowOf(const RE::TESHitEvent& a_event)
	{
		// A weapon's form: whether it is a throwable (a grenade, a Molotov, a mine), or one held in the hand.
		const auto weaponOf = [](const RE::TESForm* a_form) {
			return a_form && a_form->GetFormType() == RE::ENUM_FORM_ID::kWEAP ? a_form->As<RE::TESObjectWEAP>() : nullptr;
		};
		const auto throwable = [&](const RE::TESForm* a_form) {
			const auto weapon = weaponOf(a_form);
			const auto type = weapon ? weapon->weaponData.type.get() : RE::WEAPON_TYPE::kHandToHand;
			return weapon && (type == RE::WEAPON_TYPE::kGrenade || type == RE::WEAPON_TYPE::kMine);
		};
		const auto inHand = [&](const RE::TESForm* a_form) {
			return weaponOf(a_form) && !throwable(a_form);
		};
		const auto weapon = a_event.hitData.weapon.object;
		const auto source = a_event.sourceFormID != 0 ? RE::TESForm::GetFormByID(a_event.sourceFormID) : nullptr;
		// The thrower's own watch (our player's is PLAYER_REF_ID, its form id): another's throw says nothing of its fire.
		const auto cause = a_event.cause.get();
		const auto thrower = cause ? cause->GetFormID() : 0u;
		return {
			.explosion = a_event.hitData.flags.any(RE::HitData::Flag::kExplosion),
			.throwable = throwable(weapon) || throwable(source),
			.spellAlone = !weapon && source && source->IsMagicItem(),
			// A weapon's enchantment (a legendary effect's record is an ENCH); what a throw leaves burning is a hazard's SPEL.
			.enchantment = !weapon && source && source->GetFormType() == RE::ENUM_FORM_ID::kENCH,
			.inHand = inHand(weapon) || inHand(source),
			.explosionsShared = WeaponFire::ExplosionsShared(thrower),
			.threwLately = WeaponFire::ThrewLately(thrower),
		};
	}

	std::uint32_t SourceOf(const RE::TESHitEvent& a_event)
	{
		const auto ref = a_event.hitData.sourceRef.get();
		return ref ? ref->GetFormID() : 0u;
	}

	// Whether the explosion that dealt a blow on a copy goes off in the NPC's own game too (RemoteEdits::DealtThere: one we
	// reported, a trap's, a destructible object's own, a friend's set off here), told by the explosion the hit names
	// (a_sourceRef) or else the nearest that reached it (WeaponFire::BlastAt).
	static bool BlastThere(std::uint32_t a_target, std::uint32_t a_sourceRef)
	{
		const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_target);
		const auto seen = WeaponFire::BlastAt(target, a_sourceRef);
		const bool there = seen && RemoteEdits::DealtThere(*seen);
		++(there ? blastsThere : blastsOurs);
		return there;
	}

	// An explosion's blow on a copy is the NPC's own game's to deal when that explosion goes off there too (BlastThere).
	bool OwnersToDeal(CopyHealth::Blow a_blow, std::uint32_t a_target, std::uint32_t a_owner, std::uint32_t a_sourceRef)
	{
		if (a_blow.explosion && a_owner != 0) {
			a_blow.blastThere = BlastThere(a_target, a_sourceRef);
		}
		return CopyHealth::OwnersToDeal(a_blow);
	}

	namespace
	{
		std::atomic<bool> dropPlayerHits{ false };  // the rig's `hitevents off`
	}

	void DropPlayerHits(bool a_drop)
	{
		dropPlayerHits = a_drop;
	}

	bool DroppingPlayerHits()
	{
		return dropPlayerHits;
	}

	void NoteHit(const RE::TESHitEvent& a_event)
	{
		const auto target = a_event.target.get();
		const auto actor = target ? target->As<RE::Actor>() : nullptr;
		// A spawn's id is looked up on the main thread (Frame).
		if (!actor || actor->IsPlayerRef() || !Protocol::IsActorRef(actor->GetFormID())) {
			return;
		}
		const auto cause = a_event.cause.get();
		if (dropPlayerHits && cause && cause->IsPlayerRef()) {
			return;
		}
		const auto weapon = a_event.hitData.weapon.object;
		const auto blow = BlowOf(a_event);
		Hit hit{
			.target = actor->GetFormID(),
			.cause = cause ? cause->GetFormID() : 0,
			.byPlayer = cause && cause->IsPlayerRef(),
			.weapon = weapon ? weapon->GetFormID() : 0,
			.source = a_event.sourceFormID,
			.projectile = a_event.projectileFormID,
			.damage = a_event.hitData.healthDamage > 0.0f ? a_event.hitData.healthDamage : a_event.hitData.totalDamage,
			.usesHitData = a_event.usesHitData,
			.explosion = a_event.hitData.flags.any(RE::HitData::Flag::kExplosion),
			.blow = blow,
			.inHand = blow.inHand,
			.flags = a_event.hitData.flags.underlying(),
			.sourceRef = SourceOf(a_event),
			.at = GameClock::Now(),
		};
		std::scoped_lock l{ inboxLock };
		if (hitInbox.size() < MAX_INBOX) {
			hitInbox.push_back(hit);
		}
	}

	void NoteDeath(std::uint32_t a_refId, std::uint32_t a_killer)
	{
		std::scoped_lock l{ inboxLock };
		if (deathInbox.size() < MAX_INBOX) {
			deathInbox.push_back({ a_refId, a_killer });
		}
	}

	float HealthToSet(std::uint32_t a_refId, float a_before, float a_health)
	{
		// The book goes by the session's id, as Frame checks it: our copy of a friend's spawn has a form id of our game's
		// own. Set under that, a friend's report on it was taken back the next frame as a drop with no hit of ours, and
		// our player's next shot reported the copy's untouched health to its owner, healing the NPC there.
		const auto wire = WireOf(a_refId);
		if (wire == 0) {
			return a_health;  // one of our game's own, never shared: no copy of anyone's
		}
		// A copy of anyone's, or of nobody's (a hand-off window: the release heard, the grant not yet, and any game's
		// word passed on meanwhile): our hits on their way stay off it. Only one we run ourselves is the truth here.
		const auto  owner = OtherOwner(wire);
		const auto  local = NpcSync::LocalPlayer();
		const bool  ours = owner == 0 && local != 0 && NpcSync::Owner(wire) == local;
		const float health = book.Heard(wire, a_before, a_health, GameClock::Now(), !ours);
		if (owner != 0) {
			++reportsSet;
			if (reportLog.Take(Clock::now())) {
				if (health < a_health - CopyHealth::SLACK) {
					REX::INFO("CopyWatch: a report of {:.1f} health for our copy {:08X}{} (player {}'s), with {:.1f} of our hits on their way: set to {:.1f} (from {:.1f})", a_health, a_refId,
						SpawnNote(a_refId, wire), owner, book.OnWay(wire), health, a_before);
				} else {
					REX::INFO("CopyWatch: a report set our copy {:08X}{} (player {}'s) to {:.1f} health (from {:.1f})", a_refId, SpawnNote(a_refId, wire), owner, health, a_before);
				}
			}
		}
		return health;
	}

	void HealthSet(std::uint32_t a_refId, float a_health)
	{
		if (const auto wire = WireOf(a_refId); wire != 0) {
			book.Set(wire, a_health);
		}
	}

	float OnWay(std::uint32_t a_wire)
	{
		return book.OnWay(a_wire);
	}

	std::optional<float> WordBeforeLateBlow(std::uint32_t a_wire)
	{
		return book.WordBeforeLateBlow(a_wire);
	}

	void Raised(std::uint32_t a_refId)
	{
		if (const auto wire = WireOf(a_refId); wire != 0) {
			// The fall's damage sent to its game (TakeOurs at the fall) is answered to nobody: refused, it would be given back
			// to a copy that stands at full, so its flight goes with the book. The next Frame's Check sees the copy first.
			book.Forget(wire);
			lastDamageSent.erase(wire);
		}
	}

	void OurShots()
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		// The eyes of a standing player (a crouch is lower: AIM_SLACK and the actor's height cover it).
		constexpr float EYES = 120.0f;
		const auto&     at = player->data.location;
		const auto&     angle = player->data.angle;
		shotAim = { CopyHealth::Aim{ .x = at.x, .y = at.y, .z = at.z + EYES, .yaw = angle.z, .pitch = angle.x }, GameClock::Now() };
	}

	void FriendsBlast(std::uint32_t a_wire)
	{
		if (a_wire != 0 && OtherOwner(a_wire) != 0) {
			book.OwnersBlow(a_wire, GameClock::Now());
		}
	}

	// Tells hitEvents of the drops taken for our player's shots with no hit event since it was last told (Book::Unseen):
	// enough in a row with none of our player's hit events between, and our game's hit events are judged missing.
	static void TellUnseen(Clock::time_point a_now)
	{
		for (; unseenTold < book.Unseen(); ++unseenTold) {
			if (!hitEvents.Unseen()) {
				continue;
			}
			book.EventsMissing(true);
			if (!missingWarned) {
				missingWarned = true;
				REX::WARN("CopyWatch: {} drops in a row on friends' NPCs here followed our player's shots and no hit event came for any of them, nor for any other hit of "
				          "our player's: this game's hit events don't reach the mod (another plugin may stop them first). Until one comes, every friend's NPC a shot points "
				          "near and every one an explosion of ours reaches here alone takes the drop that follows as ours (hitEvents= in `net status`).{}",
					CopyHealth::HitEvents::MISSING_AFTER, EventTap::CauseNote());
			} else if (eventsLog.Take(a_now)) {
				REX::INFO("CopyWatch: our player's hit events are missing again ({} times this run)", hitEvents.Spells());
			}
		}
	}

	// Gives the copy a_amount of health back (a refused hit, one never answered, one owed): the engine's figure before and
	// after, and the book told where it stands now.
	static std::pair<float, float> GiveBack(RE::Actor* a_actor, const RE::ActorValueInfo& a_info, std::uint32_t a_wire, float a_amount)
	{
		auto&       values = static_cast<RE::ActorValueOwner&>(*a_actor);
		const float before = values.GetActorValue(a_info);
		values.RestoreActorValue(a_info, a_amount);
		const float after = values.GetActorValue(a_info);
		book.Set(a_wire, after);
		return { before, after };
	}

	void Answered(std::uint32_t a_wire, std::uint32_t a_seq, std::uint32_t a_from, Protocol::DamageAnswer::Why a_why)
	{
		using Why = Protocol::DamageAnswer::Why;
		// A refusal for an NPC ours to run since the hit (its claim took it over) keeps the drop: the health here is the
		// truth, and a refund would heal an NPC we share. The server says "the sender runs it" in that case, but a late
		// one from the game it went to can't. (Its book entry goes with the next frame anyway: Prune keeps copies only.)
		const auto localPlayer = NpcSync::LocalPlayer();
		const bool ours = localPlayer != 0 && NpcSync::Owner(a_wire) == localPlayer;
		const auto answer = a_why == Why::kApplied ? CopyHealth::Answer::kApplied : a_why == Why::kYouRunIt || ours ? CopyHealth::Answer::kOurs : CopyHealth::Answer::kRefused;
		const float give = book.Answered(a_wire, a_seq, answer);
		++answersTaken;
		if (give <= 0.0f) {
			return;
		}
		// Refused: nothing took it off anywhere, so the copy gets it back now, where the player can see it, and the log says
		// why. Up to 0.10.0 the copy kept the drop until the runner's next report healed it, a second or more later. A copy
		// that can't take it this frame (no 3D, or dead here) is owed it: parked, and given back when it is seen again.
		++refundsGiven;
		healthRefunded += give;
		const auto local = NpcSync::LocalRef(a_wire);  // our copy of a spawn, or of a plugin's NPC our game lacks (Spawns::Absent)
		const auto actor = local != 0 ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
		const auto info = HealthInfo();
		const bool takes = actor && info && actor->Get3D() && !actor->IsDead(false);
		std::pair<float, float> moved{};
		if (takes) {
			moved = GiveBack(actor, *info, a_wire, give);
		} else {
			book.Park(a_wire, give);
		}
		if (answerLog.Take(Clock::now())) {
			REX::INFO("CopyWatch: our hit on copy {:08X}{} ({:.1f} health, #{}) was refused by {}: {}; {}", local, SpawnNote(local, a_wire), give, a_seq,
				a_from != 0 ? std::format("player {}", a_from) : std::string{ "the server" }, Protocol::Name(a_why),
				takes ? std::format("given back ({:.1f} -> {:.1f})", moved.first, moved.second) : std::string{ "owed to it until it is seen again" });
		}
	}

	void TakeHits()
	{
		std::vector<Hit> hits;
		{
			std::scoped_lock l{ inboxLock };
			hits.swap(hitInbox);
		}
		const auto now = Clock::now();
		const auto local = NpcSync::LocalPlayer();

		// The book, the last hits and the copies seen go by the session's id (WireOf); the logs name our game's own too.
		for (const auto& hit : hits) {
			// Any hit event of our player's, on any NPC the session can name: this game's hit events reach the mod.
			if (hit.byPlayer && hitEvents.Seen()) {
				book.EventsMissing(false);
				if (eventsLog.Take(now)) {
					REX::INFO("CopyWatch: a hit event of our player's came again: shots on friends' NPCs go by their hit events again");
				}
			}
			const auto wire = WireOf(hit.target);
			if (wire == 0) {
				continue;  // one of our game's own, never shared: no copy of anyone's
			}
			const auto owner = OtherOwner(wire);
			// Our player's hit on anything, as it may become a copy of ours; another actor's matters only on a copy.
			const auto cause = !hit.byPlayer && owner != 0 ? CauseOf(hit.cause) : CopyHealth::Cause{};
			auto       hitter = hit.byPlayer ? CopyHealth::Hitter::kOurPlayer :
			                    owner != 0   ? CopyHealth::Judge(cause, local) :
			                                   CopyHealth::Hitter::kNotOurs;
			// A throw's blow on a copy: the NPC's own game deals it (the explosion goes off there too), so what it took
			// here is given back, and that game's health follows (HealthShare).
			const bool left = owner != 0 && hitter != CopyHealth::Hitter::kNotOurs && OwnersToDeal(hit.blow, hit.target, owner, hit.sourceRef);
			if (left) {
				hitter = CopyHealth::Hitter::kNotOurs;
				++leftToOwner;
				book.OwnersBlow(wire, hit.at);
			}
			if (hitter != CopyHealth::Hitter::kNotOurs) {
				// Our player's figure times the multiplier in effect (the difficulty's, divided by group difficulty): what
				// the hit took off, so a drop beside the owner's blast puts no more than that down to us.
				const auto figure = hit.usesHitData && hit.damage > 0.0f ? std::optional{ hit.damage } : std::nullopt;
				// Who struck it: the game that runs the NPC credits a felling blow to them (CopyHealth::Striker).
				const auto by = CopyHealth::StrikerOf(hitter, cause, hitter == CopyHealth::Hitter::kOurs ? WireOf(hit.cause) : 0);
				book.OurHit(wire, hit.at, CopyHealth::FigureDealt(figure, hit.byPlayer, hit.byPlayer ? GroupHits::PlayerHitMult() : 1.0f), by);
				// An enchantment's or a spell's hit of ours puts an effect on the copy whose ticks follow with no event:
				// ours for a while (CopyHealth::EFFECT_WINDOW), not something else's to give back.
				if (hit.blow.enchantment || hit.blow.spellAlone) {
					book.OurEffect(wire, hit.at);
					++effectHits;
				}
			} else if (owner != 0 && !left) {
				// Nobody's of ours (a hazard's, a friend's explosion's set off here, another game's actor's): an effect of
				// ours on the copy no longer accounts for its drops alone. A friend's explosion that goes off in the NPC's
				// own game too is that game's blow: what it took beyond our own hits' figures is given back (Check).
				book.OtherHit(wire, hit.at);
				if (hit.blow.explosion && BlastThere(hit.target, hit.sourceRef)) {
					book.OwnersBlow(wire, hit.at);
					++friendsBlasts;
				}
			}
			if (owner == 0) {
				continue;
			}
			++hitsOnCopies;
			if (hitter == CopyHealth::Hitter::kOurs) {
				++allyHits;
			}
			const auto what = Describe(hit, hitter != CopyHealth::Hitter::kNotOurs) + (left ? "; ours, but a throw's: its own game deals it" : "");
			lastHits[wire] = { what, now };
			if (hitLog.Take(now)) {
				const auto actor = SaveGuard::LookUp<RE::Actor>(hit.target);
				REX::INFO("CopyWatch: hit on our copy {:08X}{} (player {}'s) {}, source {:08X}; health now {:.1f}, ghost {}", hit.target, SpawnNote(hit.target, wire), owner, what, hit.sourceRef,
					actor ? HealthOf(actor) : -1.0f, GhostState(actor));
			}
		}

	}

	void Frame()
	{
		std::vector<Death> deaths;
		{
			std::scoped_lock l{ inboxLock };
			deaths.swap(deathInbox);
		}
		const auto now = Clock::now();
		const auto game = GameClock::Now();  // the book's time: the world's (GameClock)
		const auto local = NpcSync::LocalPlayer();
		TakeHits();  // those that came since Session::Frame took them (the rest of the frame's engine work)

		// Every loaded copy: what something other than our hits took comes back, and what it gained of its own goes.
		const auto info = HealthInfo();
		const auto lists = RE::ProcessLists::GetSingleton();
		if (info && lists) {
			std::vector<std::pair<RE::Actor*, std::uint32_t>> copies;
			std::vector<std::pair<RE::Actor*, std::uint32_t>> fallen;  // copies of ours a moment ago, dead or dying here now
			for (const auto& handle : lists->highActorHandles) {
				const auto ptr = handle.get();
				const auto actor = ptr.get();
				if (!actor || actor->IsPlayerRef() || actor->IsDeleted() || !Protocol::IsActorRef(actor->GetFormID()) || Puppets::IsPuppet(actor) || !actor->Get3D()) {
					continue;
				}
				const auto wire = WireOf(actor->GetFormID());
				if (wire == 0 || OtherOwner(wire) == 0) {
					continue;
				}
				const auto lifeState = static_cast<RE::ActorState&>(*actor).lifeState;
				if (!actor->IsDead(false)) {
					copies.emplace_back(actor, wire);
				} else if (SessionDeaths::GetsUp(static_cast<std::int32_t>(lifeState), WorldSync::IsEssential(actor))) {
					// Down, not dead (essential down, bleeding out: the game's IsDead answers true for it too), and it gets up
					// again, as WorldSync's DeadHere has it. Not a fall: the blow that downed it is no kill of ours, and it is
					// checked again once it stands.
					continue;
				} else if (const auto seen = copiesSeen.find(wire); seen != copiesSeen.end()) {
					// Still a copy while it falls: its death event comes at the end of the fall, which for a robot was 10 s
					// after the killing blow, and COPY_SEEN_KEPT after the blow took its death for a takeover's. Only one
					// that was a copy alive: an NPC that became a friend's as it died is still none.
					if (lifeState == static_cast<std::uint32_t>(RE::ACTOR_LIFE_STATE::kDying)) {
						seen->second = now;
					}
					fallen.emplace_back(actor, wire);
				}
			}
			// The blow that killed a copy, if ours (CopyHealth::Book::Fell): sent now to the NPC's game, so it dies there too.
			// Check never sees it (it is for living copies), and the copy's own death report, at the end of the fall, can
			// come too late for the server to believe it. Not held back by SEND_EVERY: it is the last.
			for (const auto& [actor, id] : fallen) {
				auto&       values = static_cast<RE::ActorValueOwner&>(*actor);
				const float health = values.GetActorValue(*info);
				// Killed here for another game's word (the session's console kill: WorldSync's, or Spawns' for a spawn): no
				// blow of ours, though a hit of ours may still be in its window, and the NPC is dead there already. Nothing
				// is sent: it would only be refused.
				const bool toldDead = WorldSync::ToldDead(id) || Spawns::KilledHere(actor->GetFormID());
				const auto unseenBefore = book.Unseen();
				book.Fell(id, health, game, toldDead);
				if (book.Unseen() != unseenBefore) {
					++unseenHits;  // a killing shot no hit event came for
				}
				const float maximum = values.GetPermanentActorValue(*info);
				if (toldDead || !Protocol::SharableMaximum(maximum) || damageOut.size() >= MAX_INBOX) {
					continue;
				}
				if (const auto sent = book.TakeOurs(id, game)) {
					lastDamageSent[id] = now;
					// Damage that is no number is not sent (its game would refuse it); it stays in flight unanswered, given up
					// on as any lost one is.
					if (const auto share = Protocol::HealthFraction(sent->amount, maximum)) {
						damageOut.push_back({ id, *share, sent->seq, sent->by });
					}
					++damageSent;
					damageTotal += sent->amount;
					// Only a fall booked as ours is counted and logged as one: what else goes is earlier hits' damage.
					if (book.FellToUs(id)) {
						++fallsSent;
						if (fallLog.Take(now)) {
							REX::INFO("CopyWatch: our copy {:08X}{} (player {}'s) fell to a blow of ours ({:.1f} health now): {:.1f} health of damage sent to its game, so it dies there too. "
							          "Last hit on it: {}",
								actor->GetFormID(), SpawnNote(actor->GetFormID(), id), NpcSync::Owner(id), health, sent->amount, LastHitOn(id, now));
						}
					}
				}
			}
			// Our player's last shot is booked on the nearest copy it points at (one: a drop on a neighbour is not its, and
			// comes with its own hit event). With our game's hit events missing, on every copy in its cone (a shotgun's
			// spread: CopyHealth::AllAimed), as no event will tell which it hit.
			if (const auto aim = std::exchange(shotAim, std::nullopt); aim && !copies.empty()) {
				std::vector<std::array<float, 3>> at;
				at.reserve(copies.size());
				for (const auto& [actor, id] : copies) {
					at.push_back({ actor->data.location.x, actor->data.location.y, actor->data.location.z });
				}
				if (hitEvents.Missing()) {
					for (const auto i : CopyHealth::AllAimed(aim->first, at)) {
						book.OurShot(copies[i].second, aim->second);
					}
				} else if (const auto aimed = CopyHealth::NearestAimed(aim->first, at)) {
					book.OurShot(copies[*aimed].second, aim->second);
				}
			}
			for (const auto& [actor, id] : copies) {
				copiesSeen[id] = now;
				auto& values = static_cast<RE::ActorValueOwner&>(*actor);
				// A refund the copy couldn't take when its answer came (Answered parked it): given back now it is seen.
				if (const float owed = book.TakeParked(id); owed > 0.0f) {
					const auto [was, is] = GiveBack(actor, *info, id, owed);
					++owedGiven;
					if (answerLog.Take(now)) {
						REX::INFO("CopyWatch: our copy {:08X}{} (player {}'s) was owed {:.1f} health from a refused hit; given back ({:.1f} -> {:.1f})", actor->GetFormID(),
							SpawnNote(actor->GetFormID(), id), NpcSync::Owner(id), owed, was, is);
					}
				}
				// A damage of ours never answered (CopyHealth::LOST_AFTER: the runner crashed, the server restarted): given back,
				// logged as lost. The copy can't stand below the NPC for good.
				if (const float lost = book.TakeLost(id, game); lost > 0.0f) {
					const auto [was, is] = GiveBack(actor, *info, id, lost);
					++lostGiven;
					healthLost += lost;
					if (answerLog.Take(now)) {
						REX::INFO("CopyWatch: our hits on copy {:08X}{} (player {}'s) were never answered ({:.1f} health); given back ({:.1f} -> {:.1f})", actor->GetFormID(),
							SpawnNote(actor->GetFormID(), id), NpcSync::Owner(id), lost, was, is);
					}
				}
				const float health = values.GetActorValue(*info);
				const float maximum = values.GetPermanentActorValue(*info);
				// Its maximum beside the one its own game says for it: health and damage cross as shares of the sender's
				// maximum, so where the two differ a blow is another amount of health in each game. Said once for the copy:
				// with the log's budget for these used up, it waits (counted as differing) and is said when there is room.
				if (const auto apart = maxima.Seen(id, maximum, NpcSync::Owner(id), now, maximaLog.Open(now))) {
					if (maximaLog.Take(now)) {
						REX::INFO("CopyWatch: our copy {:08X}{} (player {}'s) has a health maximum of {:.0f} here and {:.0f} in its own game: health and damage are shared as a share "
						          "of the maximum, so a blow that takes 10 health off it here takes {:.1f} there, and its health reads the same share here, not the same amount "
						          "({} such copies now)",
							actor->GetFormID(), SpawnNote(actor->GetFormID(), id), NpcSync::Owner(id), apart->ours, apart->theirs, 10.0f * apart->theirs / apart->ours, maxima.Differing());
					}
				}
				// With our game's hit events missing, a drop's explosion is found by where it went off (WeaponFire::BlastAt), as
				// no hit names it, and booked as the owner's blow or ours (RemoteEdits::BlastBlowWithoutEvents).
				if (hitEvents.Missing()) {
					if (const auto stood = book.Health(id); stood && health < *stood - CopyHealth::SLACK) {
						if (const auto blast = WeaponFire::BlastAt(actor, 0)) {
							switch (RemoteEdits::BlastBlowWithoutEvents(*blast)) {
							case RemoteEdits::BlastBlow::kOwners:
								book.OwnersBlow(id, blast->when);
								break;
							case RemoteEdits::BlastBlow::kOurs:
								book.OurShot(id, blast->when);
								break;
							case RemoteEdits::BlastBlow::kNone:
								break;
							}
						}
					}
				}
				const auto  unseenBefore = book.Unseen();
				const float give = book.Check(id, health, game, maximum);
				if (book.Unseen() != unseenBefore) {
					// A drop no hit event came for, just after our player's shot at the copy: the shot's (SHOT_REACH).
					// Before, given back: the shot healed what it hit, and the NPC never took it in its own game.
					++unseenHits;
					if (unseenLog.Take(now)) {
						REX::INFO("CopyWatch: our copy {:08X}{} (player {}'s) lost health just after our player's shot at it, and no hit event came for it; "
						          "taken for the shot's and sent to its game, {:.1f} now ({} so far). Last hit on it: {}",
							actor->GetFormID(), SpawnNote(actor->GetFormID(), id), NpcSync::Owner(id), health, unseenHits, LastHitOn(id, now));
					}
				}
				// What our hits took off it, for the game that runs it (WorldSync sends it), numbered, in flight until answered;
				// at most every CopyHealth::SEND_EVERY for one copy (what lands meanwhile goes with the next). With no maximum
				// to take a share of (none, or one that is no finite number) there is nothing to send: forgotten, so it doesn't
				// weigh on every report.
				if (!Protocol::SharableMaximum(maximum)) {
					book.Discard(id);
				} else if (damageOut.size() < MAX_INBOX) {
					const auto last = lastDamageSent.find(id);
					if (last == lastDamageSent.end() || now - last->second >= CopyHealth::SEND_EVERY) {
						if (const auto sent = book.TakeOurs(id, game)) {
							lastDamageSent[id] = now;
							if (const auto share = Protocol::HealthFraction(sent->amount, maximum)) {  // none: no number, not sent
								damageOut.push_back({ id, *share, sent->seq, sent->by });
							}
							++damageSent;
							damageTotal += sent->amount;
						}
					}
				}
				if (give < 0.0f) {
					// A gain of its own, no report behind it (CopyHealth::Book::Check): taken back off, as damage.
					values.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *info, give);
					const float after = values.GetActorValue(*info);
					book.Set(id, after);
					++gainsTaken;
					healthTaken -= give;
					// Every one is counted (copyGains=); the log has a copy's first, then one every few minutes with the rest.
					if (const auto said = gainRepeats.Note(id, -give, now); said.say && gainLog.Take(now)) {
						const auto more = said.unsaid == 0 ? std::string{} :
						                                     std::format("; {} more gains like it on this copy since its last line ({:.1f} health in all), each taken back", said.unsaid, said.unsaidSum);
						REX::INFO("CopyWatch: our copy {:08X}{} (player {}'s) gained {:.1f} health with no report from its game ({:.1f} -> {:.1f} of {:.0f}); taken back, {:.1f} now: "
						          "its health is its own game's. Last hit on it: {}{}",
							actor->GetFormID(), SpawnNote(actor->GetFormID(), id), NpcSync::Owner(id), -give, health + give, health, maximum, after, LastHitOn(id, now), more);
					}
					continue;
				}
				if (give == 0.0f) {
					continue;
				}
				const auto [was, after] = GiveBack(actor, *info, id, give);
				++restores;
				healthRestored += give;
				if (restoreLog.Take(now)) {
					REX::INFO("CopyWatch: our copy {:08X}{} (player {}'s) lost {:.1f} health with no hit of ours on it ({:.1f} -> {:.1f}); given back, {:.1f} now. Last hit on it: {}; hazards near:{}",
						actor->GetFormID(), SpawnNote(actor->GetFormID(), id), NpcSync::Owner(id), give, health + give, was, after, LastHitOn(id, now), HazardsNear(actor));
				}
			}
		}
		// A maximum heard is kept while another game runs the NPC, loaded here or not (its copy may load later).
		maxima.Prune([](std::uint32_t a_id) { return OtherOwner(a_id) != 0; });
		TellUnseen(now);
		// A copy seen lately keeps its book: a frame without its 3D (moved in, gear changed, dropped by the engine) must
		// not lose the hit booked in it, the bleed's window, or a held report.
		book.Prune([&](std::uint32_t a_id) {
			const auto it = copiesSeen.find(a_id);
			// ... but not one our game runs now (or the session's end made nobody's): its health is not the book's to keep.
			return it != copiesSeen.end() && now - it->second <= COPY_SEEN_KEPT && OtherOwner(a_id) != 0;
		});
		std::erase_if(lastHits, [&](const auto& a_entry) { return now - a_entry.second.at > LAST_HIT_KEPT; });
		std::erase_if(lastDamageSent, [&](const auto& a_entry) { return now - a_entry.second > LAST_HIT_KEPT; });
		gainRepeats.Prune(now);

		for (const auto& death : deaths) {
			const auto wire = WireOf(death.id);
			const auto owner = wire != 0 ? OtherOwner(wire) : 0;
			if (owner == 0) {
				continue;
			}
			const auto actor = SaveGuard::LookUp<RE::Actor>(death.id);
			const auto killer = RE::TESForm::GetFormByID(death.killer);
			const auto killedBy = KindOf(death.killer, killer && killer->As<RE::Actor>() && killer->As<RE::Actor>()->IsPlayerRef());
			if (!copiesSeen.contains(wire)) {
				// Not a copy of ours a moment ago: player N's game took it over as it died (ours ran it, or nobody).
				if (deathLog.Take(now)) {
					REX::INFO("CopyWatch: {:08X}{} died here just as it became player {}'s (no copy of ours a moment before): killer {:08X} ({}); not a copy's death", death.id,
						SpawnNote(death.id, wire), owner, death.killer, killedBy);
				}
				continue;
			}
			++copiesDied;
			if (deathLog.Take(now)) {
				REX::INFO("CopyWatch: our copy {:08X}{} (player {}'s) died here: killer {:08X} ({}), health {:.1f}, ghost {}. Last hit on it: {}; hazards near:{}", death.id,
					SpawnNote(death.id, wire), owner, death.killer, killedBy, actor ? HealthOf(actor) : -1.0f, GhostState(actor), LastHitOn(wire, now),
					actor ? HazardsNear(actor) : std::string{ " ?" });
			}
		}
		std::erase_if(copiesSeen, [&](const auto& a_entry) { return now - a_entry.second > COPY_SEEN_KEPT; });

		// The damage counters, every RollingLog::WINDOW in a session: what `net status` would have said, for a log sent
		// from a long session whose fight's own lines were left out (logLeftOut: hits, give-backs, reports, deaths, gains).
		if (local == 0) {
			summary.Reset();
		} else if (summary.Due(now)) {
			REX::INFO("CopyWatch: damage so far: {} {} {} {} logLeftOut={}/{}/{}/{}/{}", Describe(),
				RollingLog::Pick(WorldSync::Describe(), { "dead", "revived", "settled", "healthShared", "damage", "puppetHitsOnUs" }),
				RollingLog::Pick(WeaponFire::Describe(), { "explosions", "shielded", "ghostsStuck", "ghostsHidden", "ghostsRepaired", "ghostsSpared", "ghostLedger" }),
				RollingLog::Pick(NpcSync::Describe(), { "owned", "mirrored", "fallbacks", "handOffs", "rolls" }), hitLog.LeftOut(), restoreLog.LeftOut(), reportLog.LeftOut(),
				deathLog.LeftOut(), gainLog.LeftOut());
		}
	}

	void Reset()
	{
		{
			std::scoped_lock l{ inboxLock };
			hitInbox.clear();
			deathInbox.clear();
		}
		shotAim.reset();
		book.Clear();
		maxima.Clear();
		hitEvents = {};  // judged again in the next session (the warning stays once a run)
		book.EventsMissing(false);
		unseenTold = book.Unseen();
		damageOut.clear();
		lastDamageSent.clear();
		lastHits.clear();
		copiesSeen.clear();
		gainRepeats.Clear();
	}

	std::string Describe()
	{
		return std::format("copies={} copyHits={} copyAllyHits={} copyRestores={}/{:.0f} copyGains={}/{:.0f} copyReports={} copyDamage={}/{:.0f} copyAnswers={}/{}/{:.0f} copyOwed={} copyLost={}/{:.0f} copyThrows={} copyBlasts={}/{} copyEffects={} copyFriendsBlasts={} copyDeaths={} copyUnseen={} copyFalls={}/{} hitEvents={}/{} copyMaxima={}/{}",
			book.Size(), hitsOnCopies, allyHits, restores, healthRestored, gainsTaken, healthTaken, reportsSet, damageSent, damageTotal, answersTaken, refundsGiven, healthRefunded, owedGiven, lostGiven,
			healthLost, leftToOwner, blastsThere, blastsOurs, effectHits, friendsBlasts, copiesDied, unseenHits, book.Lethal(), fallsSent,
			hitEvents.Missing() ? "missing" : "ok", hitEvents.Spells(), maxima.Differing(), maxima.Said());
	}

	void RunnersMaximum(std::uint32_t a_wire, float a_maximum)
	{
		// Kept whether or not our copy is loaded: the report that says it comes when the NPC's health changes, not when
		// our copy loads. One our game runs, or nobody, is no copy: Frame's prune drops it.
		if (a_wire != 0) {
			maxima.Heard(a_wire, a_maximum, OtherOwner(a_wire));
		}
	}

	std::vector<Damage> TakeDamage()
	{
		return std::exchange(damageOut, {});
	}
}
