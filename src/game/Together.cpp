#include "game/Together.h"

#include "Config.h"
#include "Text.h"
#include "game/ArmPose.h"
#include "game/Downed.h"
#include "game/Emotes.h"
#include "game/Equipment.h"
#include "game/Hud.h"
#include "game/IdleFile.h"
#include "game/Kiss.h"
#include "game/OpenMenus.h"
#include "game/Party.h"
#include "game/RemotePlayers.h"
#include "game/Rides.h"
#include "game/SafeSpots.h"
#include "game/SaveGuard.h"
#include "game/TogetherPose.h"
#include "game/UiKeyNames.h"
#include "game/WeaponFire.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <map>
#include <utility>
#include <vector>

namespace Together
{
	namespace
	{
		using Clock = TogetherRules::Clock;
		using Protocol::TogetherKind;
		using Protocol::TogetherWord;
		using TogetherPose::Pose;
		using TogetherPose::Vec;

		// The game's own hug, two files of a pair of furniture nobody could be put into (IdleFile.h).
		constexpr const char* HUG_RIGHT_FILE = R"(Actors\Character\Animations\Furniture\CoupleHolding\NPC1\SyncIdle.hkx)";
		constexpr const char* HUG_LEFT_FILE = R"(Actors\Character\Animations\Furniture\CoupleHolding\NPC2\SyncIdle.hkx)";

		const char* HugFile(Pose a_pose) { return TogetherPose::IsRightSide(a_pose) ? HUG_RIGHT_FILE : HUG_LEFT_FILE; }

		constexpr auto  AWAY_WAIT = std::chrono::milliseconds{ 1500 };  // for a weapon to be put away, at most
		constexpr auto  WALK_ON = std::chrono::milliseconds{ 1000 };
		constexpr float FIVE_REST = 0.5f;      // seconds after ours: the friend's may have begun later
		constexpr float PUSHED = 0.25f;        // of the movement input, as StandInPass has it
		constexpr float HURT = 0.5f;           // points of health
		constexpr float AIR_FOR = 0.3f;        // seconds off the ground: a step down is none

		float Seconds(Clock::duration a_time) { return std::chrono::duration<float>(a_time).count(); }
		const Clock::time_point STARTED = Clock::now();
		float Now(Clock::time_point a_now) { return Seconds(a_now - STARTED); }  // for StopAgain

		TogetherRules::View                view;
		std::vector<Protocol::Together>    outgoing;
		std::uint32_t                      localId = 0;
		std::uint32_t                      looked = 0;  // the friend of the last Look

		// The one our player is in, as it plays here.
		struct Own
		{
			TogetherRules::With            with;
			Clock::time_point              since{};
			std::optional<Clock::time_point> stood;  // both are in place: the pose began
			TogetherPose::Meeting          meeting;
			Vec                            from;       // our player as it began
			float                          fromHeading = 0.0f;
			Vec                            theirFrom;  // and the friend's figure
			float                          theirHeading = 0.0f;
			bool                           wasFirstPerson = false;
			bool                           walking = false;  // the keys they came with are still held: that is no wish to go
			bool                           armed = false;  // a weapon was out, and isn't put away yet
			float                          health = 0.0f;
			Pose                           pose = Pose::kNone;
			Clock::time_point              toldAt{};
			std::optional<Clock::time_point> airSince;
		};
		std::optional<Own> own;

		// Our player's animation is asked to stop some times more.
		TogetherPose::StopAgain stopOurs;

		// What each friend's figure shows.
		struct Shown
		{
			Pose              pose = Pose::kNone;
			Clock::time_point since{};
			Clock::time_point heard{};
			std::uint32_t     actor = 0;  // the figure it plays on
			TogetherPose::StopAgain stop;  // of the hug it was in
		};
		std::map<std::uint32_t, Shown> shown;

		std::uint32_t begun = 0;
		std::string   lastEnd = "-";

		RE::PlayerCharacter* Player()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && player->GetParentCell() && player->Get3D(false) ? player : nullptr;
		}
		Vec At(const RE::TESObjectREFR* a_ref)
		{
			const auto& at = a_ref->data.location;
			return { at.x, at.y, at.z };
		}
		RE::Actor* FigureOf(std::uint32_t a_player)
		{
			const auto id = RemotePlayers::ActorIdOf(a_player);
			const auto actor = id ? SaveGuard::LookUp<RE::Actor>(id) : nullptr;
			return actor && actor->Get3D(false) && !actor->IsDisabled() && !actor->IsDeleted() && !actor->IsDead(false) ? actor : nullptr;
		}
		float HealthOf(RE::PlayerCharacter* a_player)
		{
			const auto values = RE::ActorValue::GetSingleton();
			return values && values->health ? static_cast<RE::ActorValueOwner&>(*a_player).GetActorValue(*values->health) : 0.0f;
		}
		std::string NameOf(std::uint32_t a_player)
		{
			auto name = RemotePlayers::NameOf(a_player);
			return name.empty() ? Text::Get("together.someone") : name;
		}
		std::string KeyName() { return UiKeyNames::Display(Config::Get().keyTogether); }

		void Send(const std::optional<Protocol::Together>& a_word)
		{
			if (a_word) {
				outgoing.push_back(*a_word);
			}
		}

		TogetherPose::Facts FactsOf(RE::PlayerCharacter* a_player, Clock::time_point a_now, Own* a_own)
		{
			using CharacterState = RE::IMovementState::CHARACTER_STATE;
			TogetherPose::Facts facts;
			facts.there = a_player != nullptr;
			if (!a_player) {
				return facts;
			}
			const auto controls = RE::PlayerControls::GetSingleton();
			const auto input = controls && !controls->blockPlayerInput ? controls->data.moveInputVec : RE::NiPoint2{};
			const auto state = static_cast<const RE::IMovementState&>(*a_player).DoGetCharacterState();
			facts.down = Downed::IsDown() || a_player->IsDead(false);
			facts.fighting = a_player->IsInCombat();
			facts.powerArmor = Equipment::InPowerArmor(a_player);
			facts.walks = std::hypot(input.x, input.y) >= PUSHED;
			facts.sneaks = a_player->IsSneaking();
			facts.seated = static_cast<int>(a_player->DoGetSitSleepState()) != 0;
			facts.tumbling = static_cast<RE::ActorState&>(*a_player).knockState != 0;
			facts.scene = a_player->GetCurrentScene() != nullptr;
			facts.inAir = state == CharacterState::kJumping || state == CharacterState::kInAir || state == CharacterState::kSwimming;
			using enum OpenMenus::Menu;
			facts.menu = OpenMenus::AnyOpen({ kDialogue, kLooks, kPause, kPipboy, kPowerArmorMod, kVats, kWorkshop, kBarter, kBook, kContainer, kCooking, kExamine, kHolotape, kLevelUp, kLockpicking,
				kMessageBox, kSleepWait, kTerminal, kTerminalHolotape, kCaravan, kRobotMod });
			if (a_own) {
				const float health = HealthOf(a_player);
				facts.hurt = health < a_own->health - HURT;
				a_own->health = health;
				a_own->walking = a_own->walking && facts.walks && a_now - a_own->since < WALK_ON;
				facts.walks = facts.walks && !a_own->walking;
				const bool out = a_player->GetWeaponMagicDrawn();
				facts.drawn = out && !a_own->armed;
				a_own->armed = a_own->armed && out && a_now - a_own->since < AWAY_WAIT * 2;
				facts.friendGone = FigureOf(a_own->with.playerId) == nullptr;
				if (!facts.inAir || !a_own->stood) {  // our own steps to the friend are none
					a_own->airSince.reset();
				} else if (!a_own->airSince) {
					a_own->airSince = a_now;
				}
				facts.inAir = facts.inAir && a_own->airSince && Seconds(a_now - *a_own->airSince) >= AIR_FOR;
			}
			return facts;
		}

		// Why our player can't begin one now, or none. Asked as they ask, as they say yes, and as it begins: the asker may have done
		// anything since.
		const char* Hindrance()
		{
			auto facts = FactsOf(Player(), Clock::now(), nullptr);
			facts.walks = false;  // they stop for it
			// Hand in hand they may walk, but it begins standing on their own feet as the others do.
			return TogetherPose::Ends(TogetherKind::kHug, facts);
		}

		// The line for the HUD if our player can't now, or nothing.
		std::optional<std::string> CannotNow()
		{
			if (const auto player = Player(); player && Equipment::InPowerArmor(player)) {
				return Text::Get("party.no_emote_armor");
			}
			return Hindrance() ? std::optional{ Text::Get("together.not_now") } : std::nullopt;
		}

		std::uint32_t FriendLookedAt()
		{
			const auto player = Player();
			if (!player) {
				return 0;
			}
			std::vector<TogetherPose::Near> near;
			for (const auto& info : RemotePlayers::List()) {
				if (info.actor && info.state && !info.loading && RemotePlayers::Up(info.id) && FigureOf(info.id)) {
					near.push_back({ info.id, At(info.actor) });
				}
			}
			const auto look = Party::LookNow(player);
			return TogetherPose::FriendLookedAt(At(player), { look.from.x, look.from.y, look.from.z }, { look.direction.x, look.direction.y, look.direction.z }, near);
		}

		void AskOf(std::uint32_t a_friend, TogetherKind a_kind)
		{
			if (a_friend == 0 || !RemotePlayers::Has(a_friend)) {
				Hud::Notify(Text::Format("together.nobody", { { "key", KeyName() } }));
				return;
			}
			if (const auto why = CannotNow()) {
				Hud::Notify(*why);
				return;
			}
			if (Rides::FriendRides(a_friend)) {  // their game would say so a moment later
				Hud::Notify(Text::Format("together.cant", { { "player", NameOf(a_friend) } }));
				return;
			}
			if (RemotePlayers::InPowerArmor(a_friend)) {
				Hud::Notify(Text::Format("together.friend_armor", { { "player", NameOf(a_friend) } }));
				return;
			}
			const auto player = Player();
			const auto figure = FigureOf(a_friend);
			const bool there = own && own->with.playerId == a_friend && Protocol::GoesOver(own->with.kind, a_kind);  // in each other's arms
			if (!player || !figure || (!there && !SafeSpots::WayTo(player, { figure->data.location.x, figure->data.location.y, figure->data.location.z }))) {
				Hud::Notify(Text::Get("together.no_way"));
				return;
			}
			if (const auto word = view.Ask(a_friend, a_kind, Clock::now())) {
				outgoing.push_back(*word);
				Hud::Notify(Text::Format("together.asked", { { "player", NameOf(a_friend) } }));
			}
		}

		// ---- our own player -----------------------------------------------------------------------------------------

		// The game's own, as its scripts' Game.ForceThirdPerson and ForceFirstPerson call them (+1026DD0, +1026AE0).
		void ThirdPerson(RE::PlayerCamera* a_camera)
		{
			static REL::Relocation<void (*)(RE::PlayerCamera*)> go{ REL::ID(2248348) };
			go(a_camera);
		}
		void FirstPerson(RE::PlayerCamera* a_camera)
		{
			static REL::Relocation<void (*)(RE::PlayerCamera*)> go{ REL::ID(2248340) };
			go(a_camera);
		}

		void Tell(Pose a_pose) { WeaponFire::QueueAction(TogetherPose::ActionOf(a_pose)); }

		void ShowOn(std::uint32_t a_player, Pose a_pose, Clock::time_point a_now)
		{
			auto& one = shown[a_player];
			if (one.pose != a_pose) {
				if (TogetherPose::GoesOn(one.pose, a_pose)) {
					one.pose = a_pose;
				} else {
					if (const auto figure = TogetherPose::IsHug(one.pose) ? FigureOf(a_player) : nullptr) {
						static_cast<void>(IdleFile::Stop(figure));
					}
					auto stop = one.stop;
					if (a_pose != Pose::kNone) {
						Emotes::Forget(a_player);  // the figure is this one's now
					}
					if (TogetherPose::IsHug(a_pose)) {
						stop.Cancel();
					} else if (TogetherPose::IsHug(one.pose)) {
						stop.Begin(Now(a_now));
					}
					ArmPose::Forget(one.actor);
					// A new hug begins on the figure even if it is the same one.
					one = { .pose = a_pose, .since = a_now, .actor = stop.Waiting() ? one.actor : 0, .stop = stop };
				}
			}
			one.heard = a_now;
		}

		// Everything put on our player comes off. a_player: none if there is nobody to take it off.
		void EndOwn(RE::PlayerCharacter* a_player, const char* a_why)
		{
			if (!own) {
				return;
			}
			const auto was = *std::exchange(own, std::nullopt);
			lastEnd = a_why;
			REX::INFO("Together: {} with player {} over after {:.1f} s: {}", static_cast<int>(was.with.kind), was.with.playerId, Seconds(Clock::now() - was.since), a_why);
			if (was.pose != Pose::kNone) {
				Tell(Pose::kNone);
			}
			ShowOn(was.with.playerId, Pose::kNone, Clock::now());
			if (!a_player) {
				return;
			}
			static_cast<void>(ArmPose::Release(a_player));
			if (TogetherPose::IsHug(was.pose)) {
				static_cast<void>(IdleFile::Stop(a_player));
				stopOurs.Begin(Now(Clock::now()));
			}
			if (was.wasFirstPerson) {
				ViewBack(a_player);
			}
		}

		void Begin(RE::PlayerCharacter* a_player, const TogetherRules::With& a_with, Clock::time_point a_now)
		{
			const auto figure = a_player ? FigureOf(a_with.playerId) : nullptr;
			if (!figure) {
				lastEnd = "the friend isn't to be seen";
				Send(view.Stop());
				return;
			}
			if (const auto why = Hindrance()) {  // before the camera or the weapon is touched
				lastEnd = why;
				REX::INFO("Together: {} with player {} can't begin: {}", static_cast<int>(a_with.kind), a_with.playerId, why);
				Hud::Notify(Text::Get("together.not_now"));
				Send(view.Stop());
				return;
			}
			Emotes::Stop("a friend and they do something together");  // first: it puts the view back
			Own one{ .with = a_with, .since = a_now, .from = At(a_player), .fromHeading = a_player->data.angle.z, .theirFrom = At(figure), .theirHeading = figure->data.angle.z };
			one.health = HealthOf(a_player);
			one.armed = a_player->GetWeaponMagicDrawn();
			one.walking = true;
			if (a_with.kind == TogetherKind::kHands) {
				one.stood = a_now;
			} else {
				const auto meeting = TogetherPose::Meet(a_with.kind, localId, one.from, a_with.playerId, one.theirFrom);
				if (!meeting || std::abs(one.theirFrom.z - one.from.z) > TogetherPose::LEVEL || !SafeSpots::WayTo(a_player, { meeting->us.x, meeting->us.y, meeting->us.z })) {
					lastEnd = "no way to each other";
					Hud::Notify(Text::Get("together.no_way"));
					Send(view.Stop());
					return;
				}
				one.meeting = *meeting;
				one.wasFirstPerson = ViewFromBehind();
			}
			if (one.armed) {
				a_player->DrawWeaponMagicHands(false);
			}
			stopOurs.Cancel();
			++begun;
			REX::INFO("Together: {} with player {} begins, {:.0f} units apart", static_cast<int>(a_with.kind), a_with.playerId, TogetherPose::Flat(one.theirFrom - one.from));
			own = one;
		}

		// Our player's pose this frame, and the friend's figure's with it.
		void Play(RE::PlayerCharacter* a_player, Clock::time_point a_now)
		{
			auto&      one = *own;
			const auto friendId = one.with.playerId;
			auto       pose = one.pose;
			auto       theirs = Pose::kNone;
			if (one.with.kind == TogetherKind::kHands) {
				const auto figure = FigureOf(friendId);
				pose = TogetherPose::HandOn(TogetherPose::RightOf(At(a_player), a_player->data.angle.z, At(figure)), one.pose);
				const auto it = shown.find(friendId);
				theirs = TogetherPose::HandOn(TogetherPose::RightOf(At(figure), figure->data.angle.z, At(a_player)), it != shown.end() ? it->second.pose : Pose::kNone);
				const auto hand = TogetherPose::Held(At(a_player), At(figure), Seconds(a_now - *one.stood));
				static_cast<void>(ArmPose::Hold(a_player, pose == Pose::kHandLeft, hand.at.x, hand.at.y, hand.at.z, hand.weight));
			} else {
				const float seconds = Seconds(a_now - one.since);
				const bool  there = seconds >= TogetherPose::STEP_LASTS;
				const auto  to = TogetherPose::Between(one.from, one.meeting.us, seconds);
				// On the way across the ground; its height is the ground's, which the game keeps them on.
				const auto& at = a_player->data.location;
				if (!there || std::hypot(at.x - to.x, at.y - to.y) > 2.0f) {
					a_player->SetPosition({ to.x, to.y, at.z }, true);
				}
				const float heading = TogetherPose::Turned(one.fromHeading, one.meeting.ourHeading, seconds);
				if (std::abs(TogetherPose::Wrapped(a_player->data.angle.z - heading)) > 0.01f) {
					a_player->SetHeading(heading);
				}
				if (!one.stood) {
					if (!there || (a_player->GetWeaponMagicDrawn() && a_now - one.since < AWAY_WAIT)) {
						return;
					}
					one.stood = a_now;
					if (TogetherPose::InHug(one.with.kind)) {
						REX::INFO("Together: our player's hug: {}", IdleFile::Play(a_player, HugFile(TogetherPose::HugOf(one.with.kind, localId, friendId)), true));
					} else {
						pose = Pose::kHighFive;
					}
				}
				if (TogetherPose::InHug(one.with.kind)) {
					pose = TogetherPose::HugOf(one.with.kind, localId, friendId);  // each frame: a hug may become a kiss
					theirs = TogetherPose::HugOf(one.with.kind, friendId, localId);
				} else {
					const auto hand = TogetherPose::HighFive(At(a_player), a_player->data.angle.z, Seconds(a_now - *one.stood));
					if (hand) {
						static_cast<void>(ArmPose::Hold(a_player, false, hand->at.x, hand->at.y, hand->at.z, hand->weight));
						theirs = Pose::kHighFive;
					} else {
						static_cast<void>(ArmPose::Release(a_player));
						if (Seconds(a_now - *one.stood) >= TogetherPose::FIVE_DONE + FIVE_REST) {
							Send(view.Stop());
							EndOwn(a_player, "the high five is done");
							return;
						}
						theirs = Pose::kHighFive;  // it ended by itself: nothing begins anew
					}
				}
			}
			ShowOn(friendId, theirs, a_now);
			// Everyone else, again and again; the high five once.
			if (pose != one.pose || (pose != Pose::kHighFive && Seconds(a_now - one.toldAt) >= TogetherPose::TELL_AGAIN)) {
				Tell(pose);
				one.toldAt = a_now;
			}
			one.pose = pose;
		}

		// ---- friends' figures ---------------------------------------------------------------------------------------

		// The figure whose hand a friend's holds, when it isn't our player's: the nearest other one that holds a hand.
		RE::Actor* HandsWith(std::uint32_t a_player, RE::Actor* a_figure)
		{
			RE::Actor* best = nullptr;
			float      nearest = Protocol::HANDS_APART;
			for (const auto& [id, one] : shown) {
				const auto other = id != a_player && TogetherPose::IsHand(one.pose) ? FigureOf(id) : nullptr;
				const float apart = other ? TogetherPose::Flat(At(other) - At(a_figure)) : nearest;
				if (apart < nearest) {
					nearest = apart;
					best = other;
				}
			}
			return best;
		}

		void ShowFrame(RE::PlayerCharacter* a_player, Clock::time_point a_now)
		{
			for (auto it = shown.begin(); it != shown.end();) {
				auto&      one = it->second;
				const auto figure = FigureOf(it->first);
				const auto id = figure ? figure->GetFormID() : 0;
				const auto seconds = Seconds(a_now - one.since);
				if (one.pose != Pose::kNone && Seconds(a_now - one.heard) >= TogetherPose::LAPSE) {
					ShowOn(it->first, Pose::kNone, a_now);
				}
				if (one.actor != 0 && one.actor != id) {
					ArmPose::Forget(one.actor);  // that figure is gone
				}
				if (figure && one.actor == id && one.stop.Due(Now(a_now)) && !Emotes::On(it->first) && IdleFile::Lingers(figure)) {
					REX::INFO("Together: player {}'s figure still plays the hug: stopped again", it->first);
					static_cast<void>(IdleFile::Stop(figure));
				}
				const bool stopping = one.stop.Waiting() && figure && one.actor == id;
				if ((one.pose == Pose::kNone && !stopping) || !RemotePlayers::Has(it->first)) {
					ArmPose::Forget(id);
					it = shown.erase(it);
					continue;
				}
				if (figure) {
					if (TogetherPose::IsHug(one.pose)) {
						if (one.actor != id) {  // it begins, or the figure is a new one
							REX::INFO("Together: player {}'s figure's hug: {}", it->first, IdleFile::Play(figure, HugFile(one.pose), true));
							one.since = a_now;  // a kiss waits until it has settled on this one
						}
					} else if (one.pose == Pose::kHighFive) {
						if (const auto hand = TogetherPose::HighFive(At(figure), figure->data.angle.z, seconds)) {
							static_cast<void>(ArmPose::Hold(figure, false, hand->at.x, hand->at.y, hand->at.z, hand->weight));
						} else {
							static_cast<void>(ArmPose::Release(figure));
						}
					} else if (TogetherPose::IsHand(one.pose)) {
						const bool with = own && own->with.kind == TogetherKind::kHands && own->with.playerId == it->first;
						const auto other = with ? static_cast<RE::Actor*>(a_player) : HandsWith(it->first, figure);
						if (other) {
							const auto hand = TogetherPose::Held(At(figure), At(other), seconds);
							static_cast<void>(ArmPose::Hold(figure, one.pose == Pose::kHandLeft, hand.at.x, hand.at.y, hand.at.z, hand.weight));
						} else {
							static_cast<void>(ArmPose::Release(figure));
						}
					}
				}
				one.actor = id;
				++it;
			}
		}

		// Everyone who kisses, our own player with their friend first.
		void KissFrame(RE::PlayerCharacter* a_player, Clock::time_point a_now)
		{
			std::vector<Kiss::Couple> couples;
			// How long the hug has played on the friend's figure, or none if it plays on none of now.
			const auto playsFor = [&](std::uint32_t a_id, const RE::Actor* a_figure) -> std::optional<float> {
				const auto it = shown.find(a_id);
				return it != shown.end() && TogetherPose::IsHug(it->second.pose) && it->second.actor == a_figure->GetFormID() ? std::optional{ Seconds(a_now - it->second.since) } : std::nullopt;
			};
			if (own && a_player && own->stood && TogetherPose::InHug(own->with.kind)) {
				const auto figure = FigureOf(own->with.playerId);
				if (const auto plays = figure ? playsFor(own->with.playerId, figure) : std::nullopt) {
					couples.push_back({ a_player, figure, std::min(Seconds(a_now - *own->stood), *plays), own->with.kind == TogetherKind::kKiss });
				}
			}
			std::vector<TogetherPose::Kisser> others;
			for (const auto& [id, one] : shown) {
				const auto figure = TogetherPose::IsKiss(one.pose) && !(own && own->with.playerId == id) ? FigureOf(id) : nullptr;
				if (figure && playsFor(id, figure)) {
					others.push_back({ id, TogetherPose::IsRightSide(one.pose), At(figure) });
				}
			}
			for (const auto& [right, left] : TogetherPose::CouplesOf(others)) {
				const auto one = FigureOf(right);
				const auto other = FigureOf(left);
				couples.push_back({ one, other, std::min(*playsFor(right, one), *playsFor(left, other)), true });
			}
			Kiss::Frame(couples);
		}
	}

	void Tap()
	{
		if (Emotes::Ours()) {
			Emotes::Leave();
			return;
		}
		if (view.AskedBy()) {  // first: in a hug the friend may ask for a kiss, and their line says this key is the yes
			Answer(true);
			return;
		}
		if (view.Now()) {
			LetGo();
			return;
		}
		if (const auto& asking = view.Asking()) {
			Hud::Notify(Text::Format("together.asked", { { "player", NameOf(asking->playerId) } }));
			return;
		}
		AskOf(FriendLookedAt(), TogetherKind::kHug);
	}

	Choices Look()
	{
		Choices out;
		const auto& now = view.Now();
		out.in = now.has_value();
		out.mayKiss = now && Protocol::GoesOver(now->kind, TogetherKind::kKiss);
		if (const auto asks = view.AskedBy()) {
			looked = asks->playerId;
			out.askedFor = asks->kind;
		} else if (now) {
			looked = now->playerId;
		} else {
			looked = FriendLookedAt();
		}
		out.friendName = looked ? NameOf(looked) : std::string{};
		return out;
	}

	void Ask(TogetherKind a_kind) { AskOf(looked, a_kind); }

	void Answer(bool a_yes)
	{
		const auto asks = view.AskedBy();
		if (!asks) {
			return;
		}
		if (const auto why = a_yes ? CannotNow() : std::nullopt) {
			Hud::Notify(*why);  // the question stands: they may put their armor off
			return;
		}
		Send(view.Answer(a_yes, Clock::now()));
	}

	void LetGo()
	{
		Send(view.Stop());
		EndOwn(Player(), "our player let go");
	}

	void Hear(const Protocol::Together& a_message)
	{
		const auto name = NameOf(a_message.playerId);
		const bool ours = view.Asking() && a_message.ask != 0 && view.Asking()->ask == a_message.ask;
		switch (a_message.word) {
		case TogetherWord::kAsked:
			Hud::NotifyToRead(Text::Format(TogetherRules::AsksText(a_message.kind), { { "player", name }, { "key", KeyName() } }));
			break;
		case TogetherWord::kNo:
		case TogetherWord::kNoAnswer:
			if (ours) {
				Hud::Notify(Text::Format("together.said_no", { { "player", name } }));
			}
			break;
		case TogetherWord::kCant:
			if (ours) {
				Hud::Notify(Text::Format("together.cant", { { "player", name } }));
			}
			break;
		default:
			break;
		}
		Send(view.Hear(a_message, Clock::now()));
	}

	void Frame(std::uint32_t a_localId)
	{
		const auto now = Clock::now();
		localId = a_localId;
		const auto player = Player();
		view.Tick(now);
		// Our hug has become a kiss: it goes on where it is.
		if (const auto& with = view.Now(); own && with && with->playerId == own->with.playerId && Protocol::GoesOver(own->with.kind, with->kind)) {
			REX::INFO("Together: the hug with player {} is a kiss now", with->playerId);
			own->with = *with;
		}
		// Begun or ended by a word that came.
		if (own && (!view.Now() || view.Now()->number != own->with.number)) {
			EndOwn(player, "the other let go, or the server ended it");
		}
		if (!own && view.Now()) {
			Begin(player, *view.Now(), now);
		}
		if (own) {
			if (const auto why = TogetherPose::Ends(own->with.kind, FactsOf(player, now, &*own))) {
				Send(view.Stop());
				EndOwn(player, why);
			} else {
				Play(player, now);
			}
		}
		if (stopOurs.Due(Now(now)) && player && !own && !Emotes::Ours() && IdleFile::Lingers(player)) {
			REX::INFO("Together: our player's hug still plays: stopped again");
			static_cast<void>(IdleFile::Stop(player));
		}
		if (!shown.empty()) {
			ShowFrame(player, now);
		}
		KissFrame(player, now);
		Emotes::Frame(player);
	}

	std::vector<Protocol::Together> TakeOutgoing() { return std::exchange(outgoing, {}); }

	bool Show(std::uint32_t a_player, std::uint8_t a_action)
	{
		const auto pose = TogetherPose::PoseOf(a_action);
		if (!pose) {
			return Emotes::Show(a_player, a_action);
		}
		if (Rides::FriendRides(a_player)) {
			return true;  // late: it would take their figure out of its seat's pose
		}
		// With our own player it goes by what we are in ourselves, not by when their word comes.
		if (own && own->with.playerId == a_player) {
			return true;
		}
		if (*pose == Pose::kNone && !shown.contains(a_player)) {
			return true;
		}
		ShowOn(a_player, *pose, Clock::now());
		return true;
	}

	std::optional<Place> PlaceOf(std::uint32_t a_player)
	{
		if (!own || own->with.playerId != a_player || own->with.kind == TogetherKind::kHands) {
			return std::nullopt;
		}
		const auto  player = RE::PlayerCharacter::GetSingleton();
		const float seconds = Seconds(Clock::now() - own->since);
		// On our own ground once there: a hug holds no two heights.
		auto from = own->theirFrom;
		auto to = own->meeting.them;
		to.z = player ? player->data.location.z : from.z;
		if (const float closer = Kiss::Closer(RemotePlayers::ActorIdOf(a_player)); closer != 0.0f && TogetherPose::InHug(own->with.kind)) {
			// Toward our own player, who stays: each game does it with its friend's figure, so both see the two as near.
			auto way = own->meeting.us - own->meeting.them;
			way.z = 0.0f;
			if (const float apart = TogetherPose::Flat(way); apart > 1.0f) {
				to = to + way * (closer / apart);
			}
		}
		const auto at = TogetherPose::Between(from, to, seconds);
		return Place{ at.x, at.y, at.z, TogetherPose::Turned(own->theirHeading, own->meeting.theirHeading, seconds) };
	}

	void OnPlayerLeft(std::uint32_t a_player)
	{
		view.Gone(a_player);
		Emotes::Forget(a_player);
		if (own && own->with.playerId == a_player) {
			EndOwn(Player(), "the friend left");
		}
		if (const auto it = shown.find(a_player); it != shown.end()) {
			ArmPose::Forget(it->second.actor);
			shown.erase(it);
		}
	}

	void OnFriendRides(std::uint32_t a_player)
	{
		const auto figure = FigureOf(a_player);
		const auto it = shown.find(a_player);
		if (figure && (Emotes::On(a_player) || (it != shown.end() && (TogetherPose::IsHug(it->second.pose) || it->second.stop.Waiting())))) {
			REX::INFO("Together: player {} rides: what their figure plays ends ({})", a_player, IdleFile::Stop(figure));
		}
		Emotes::Forget(a_player);
		if (it != shown.end()) {
			if (figure) {
				static_cast<void>(ArmPose::Release(figure));
			}
			ArmPose::Forget(it->second.actor);
			shown.erase(it);
		}
	}

	void BeforeSaveOrLoad()
	{
		Send(view.Stop());
		EndOwn(Player(), "a save or a load comes");
		Kiss::Clear();
		Emotes::Stop("a save or a load comes");
	}

	void OnGameLoaded()
	{
		// Another world: nothing of it is on this one's player.
		Send(view.Stop());
		view.Reset();
		own.reset();
		Kiss::Clear();
		for (const auto& [id, one] : shown) {
			ArmPose::Forget(one.actor);
		}
		shown.clear();
		stopOurs.Cancel();
		Emotes::Clear();
	}

	void Reset()
	{
		EndOwn(Player(), "the session ended");
		Kiss::Clear();
		Emotes::Stop("the session ended");
		Emotes::Clear();
		for (const auto& [id, one] : shown) {
			ArmPose::Forget(one.actor);
		}
		shown.clear();
		view.Reset();
		outgoing.clear();
		looked = 0;
	}

	bool In() { return own.has_value(); }

	TogetherPose::Facts FactsNow(RE::PlayerCharacter* a_player)
	{
		return FactsOf(a_player && a_player->GetParentCell() && a_player->Get3D(false) ? a_player : nullptr, Clock::now(), nullptr);
	}

	float HealthNow(RE::PlayerCharacter* a_player) { return a_player ? HealthOf(a_player) : 0.0f; }

	bool ViewFromBehind()
	{
		const auto camera = RE::PlayerCamera::GetSingleton();
		if (!camera || !camera->QCameraEquals(RE::CameraStates::kFirstPerson)) {
			return false;
		}
		ThirdPerson(camera);
		return true;
	}

	void ViewBack(RE::PlayerCharacter* a_player)
	{
		const auto camera = RE::PlayerCamera::GetSingleton();
		if (camera && a_player && !Downed::IsDown() && !a_player->IsDead(false) && camera->QCameraEquals(RE::CameraStates::k3rdPerson)) {
			FirstPerson(camera);
		}
	}

	std::string Describe()
	{
		return Emotes::Describe() + " " + std::format("together: in={} asking={} asked={} pose={} figures={} begun={} last end='{}'", own ? static_cast<int>(own->with.kind) : 0,
			view.Asking().has_value(), view.AskedBy() != nullptr, own ? static_cast<int>(own->pose) : 0, shown.size(), begun, lastEnd);
	}
}
