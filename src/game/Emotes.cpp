#include "game/Emotes.h"

#include "Text.h"
#include "game/Equipment.h"
#include "game/Hud.h"
#include "game/IdleFile.h"
#include "game/RemotePlayers.h"
#include "game/Rides.h"
#include "game/SaveGuard.h"
#include "game/Together.h"
#include "game/TogetherPose.h"
#include "game/VehicleModels.h"
#include "game/WeaponFire.h"
#include "game/WeaponOut.h"

#include <chrono>
#include <format>
#include <map>
#include <optional>
#include <utility>

namespace Emotes
{
	namespace
	{
		using EmoteRules::Act;
		using EmoteRules::Emote;
		namespace ShotAction = Protocol::ShotAction;

		constexpr float AWAY_WAIT = 1.5f;  // seconds for a weapon to be put away, at most
		constexpr float WALK_ON = 1.0f;    // the keys still held as it begins are no wish to go
		constexpr float HURT = 0.5f;       // points of health

		float Now()
		{
			static const auto started = std::chrono::steady_clock::now();
			return std::chrono::duration<float>(std::chrono::steady_clock::now() - started).count();
		}

		struct Own
		{
			Act   act;
			float since = 0.0f;
			float toldAt = 0.0f;
			float health = 0.0f;
			bool  begun = false;    // its first file was asked for
			bool  armed = false;    // a weapon was out, and isn't put away yet
			bool  walking = true;   // the movement keys are held since before it began
			bool  behind = false;   // the view was put behind them for it
			std::optional<float> viewZ;  // the height the view was given for a pose near the ground
		};
		std::optional<Own>      own;
		TogetherPose::StopAgain stopOurs;

		struct Shown
		{
			std::optional<Act>      act;
			float                   heard = 0.0f;
			float                   ended = 0.0f;
			std::uint32_t           actor = 0;
			TogetherPose::StopAgain stop;
		};
		std::map<std::uint32_t, Shown> shown;

		std::uint32_t begun = 0;
		std::string   lastEnd = "-";

		RE::Actor* FigureOf(std::uint32_t a_player)
		{
			const auto id = RemotePlayers::ActorIdOf(a_player);
			const auto actor = id ? SaveGuard::LookUp<RE::Actor>(id) : nullptr;
			return actor && actor->Get3D(false) && !actor->IsDisabled() && !actor->IsDeleted() && !actor->IsDead(false) ? actor : nullptr;
		}

		bool Female(RE::Actor* a_actor)
		{
			const auto npc = a_actor ? a_actor->GetNPC() : nullptr;
			return npc && npc->IsFemale();
		}

		RE::ThirdPersonState* ViewState()
		{
			const auto camera = RE::PlayerCamera::GetSingleton();
			return camera ? static_cast<RE::ThirdPersonState*>(camera->cameraStates[RE::CameraStates::k3rdPerson].get()) : nullptr;
		}

		// The view glides to its shoulder offset by itself (+102EED0, ID 2248474); y is along the look, z up (+102E8A0, ID 2248472).
		// The game sets the offset anew as a weapon is drawn or put away, so this is looked at each frame.
		void MoveView(Own& a_own)
		{
			const auto view = EmoteRules::ViewOf(a_own.act.What());
			const auto state = view.up > 0.0f ? ViewState() : nullptr;
			if (!state || state->targetShoulderOffset.z == a_own.viewZ) {
				return;
			}
			state->targetShoulderOffset.z += view.up;
			state->targetShoulderOffset.y -= view.back;
			a_own.viewZ = state->targetShoulderOffset.z;
		}

		// The game's own offset again, by what it runs as a weapon is drawn or put away (+102DAD0, ID 2248461). The offset is
		// saved with the game: a save ends the emote first (Together's), so ours is never in one.
		void PutViewBack(RE::PlayerCharacter* a_player, Own& a_own)
		{
			const auto was = std::exchange(a_own.viewZ, std::nullopt);
			const auto state = was && a_player ? ViewState() : nullptr;
			if (state && state->targetShoulderOffset.z == was) {
				state->ProcessWeaponDrawnChange(WeaponOut(*a_player));
			}
		}

		std::string PlayFile(RE::Actor* a_actor, const EmoteRules::File& a_file)
		{
			return IdleFile::Play(a_actor, std::format(R"(Actors\Character\Animations\{})", a_file.path), a_file.loop);
		}

		void End(RE::PlayerCharacter* a_player, const char* a_why, bool a_stop)
		{
			auto was = *std::exchange(own, std::nullopt);
			PutViewBack(a_player, was);
			lastEnd = a_why;
			REX::INFO("Emotes: {} over after {:.1f} s: {}", EmoteRules::FilesOf(was.act.What()).text, Now() - was.since, a_why);
			if (a_stop && was.begun) {
				WeaponFire::QueueAction(ShotAction::kEmoteOver);
				if (a_player) {
					static_cast<void>(IdleFile::Stop(a_player));
					stopOurs.Begin(Now());
				}
			}
			if (was.behind && a_player) {
				Together::ViewBack(a_player);
			}
		}

		// Why it ends, or none. A fight elsewhere doesn't: a hit does.
		const char* Ends(RE::PlayerCharacter* a_player, Own& a_own, float a_now)
		{
			auto facts = Together::FactsNow(a_player);
			facts.fighting = false;
			const float health = Together::HealthNow(a_player);
			facts.hurt = health < a_own.health - HURT;
			a_own.health = health;
			a_own.walking = a_own.walking && facts.walks && a_now - a_own.since < WALK_ON;
			facts.walks = facts.walks && !a_own.walking;
			const bool out = a_player && WeaponOut(*a_player);
			facts.drawn = out && !a_own.armed;
			a_own.armed = a_own.armed && out && a_now - a_own.since < AWAY_WAIT * 2;
			return TogetherPose::Ends(Protocol::TogetherKind::kHug, facts);
		}

		void OwnFrame(RE::PlayerCharacter* a_player, float a_now)
		{
			if (const auto why = Ends(a_player, *own, a_now)) {
				End(a_player, why, true);
				return;
			}
			auto& one = *own;
			if (!one.begun && WeaponOut(*a_player) && a_now - one.since < AWAY_WAIT) {
				return;
			}
			if (const auto file = one.act.Step(a_now)) {
				REX::INFO("Emotes: our player plays {}: {}", file->path, PlayFile(a_player, *file));
			}
			if (one.act.Done()) {
				End(a_player, "it is done", false);
				return;
			}
			if (one.act.Leaving()) {
				PutViewBack(a_player, one);  // as they stand up
			} else {
				MoveView(one);
			}
			const auto action = EmoteRules::ActionOf(one.act.What());
			if (!one.begun || (EmoteRules::Held(one.act.What()) && !one.act.Leaving() && a_now - one.toldAt >= EmoteRules::TELL_AGAIN)) {
				one.begun = true;
				one.toldAt = a_now;
				WeaponFire::QueueAction(action);
			}
		}

		void StopFigure(Shown& a_one, RE::Actor* a_figure, float a_now)
		{
			if (std::exchange(a_one.act, std::nullopt) && a_figure) {
				static_cast<void>(IdleFile::Stop(a_figure));
				a_one.stop.Begin(a_now);
			}
			a_one.ended = a_now;
		}

		void FiguresFrame(float a_now)
		{
			for (auto it = shown.begin(); it != shown.end();) {
				auto&      one = it->second;
				const auto figure = FigureOf(it->first);
				const auto id = figure ? figure->GetFormID() : 0;
				if (one.act && EmoteRules::Held(one.act->What()) && !one.act->Leaving() && a_now - one.heard >= EmoteRules::LAPSE) {
					StopFigure(one, figure, a_now);
				}
				if (figure && one.act) {
					if (one.actor != 0 && one.actor != id) {  // a new figure of theirs: from the start
						one.act = Act{ one.act->What(), Female(figure), a_now };
					}
					one.actor = id;
					if (const auto file = one.act->Step(a_now)) {
						REX::INFO("Emotes: player {}'s figure plays {}: {}", it->first, file->path, PlayFile(figure, *file));
					}
					if (one.act->Done()) {
						one.act.reset();
						one.ended = a_now;
					}
				} else if (figure && one.actor == id && one.stop.Due(a_now) && IdleFile::Lingers(figure)) {
					static_cast<void>(IdleFile::Stop(figure));  // a file that came in late
				}
				const bool over = !one.act && a_now - one.ended >= EmoteRules::LATE && !(one.stop.Waiting() && figure && one.actor == id);
				if (over || !RemotePlayers::Has(it->first)) {
					it = shown.erase(it);
				} else {
					++it;
				}
			}
		}
	}

	void Play(Emote a_emote)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (player && Equipment::InPowerArmor(player)) {
			Hud::Notify(Text::Get("party.no_emote_armor"));
			return;
		}
		auto facts = Together::FactsNow(player);
		facts.fighting = false;
		facts.walks = false;  // they stop for it
		if (Together::In() || TogetherPose::Ends(Protocol::TogetherKind::kHug, facts)) {
			Hud::Notify(Text::Get("together.not_now"));
			return;
		}
		const auto now = Now();
		const bool behind = own && own->behind;  // one after the other: the view stays
		if (own) {
			PutViewBack(player, *own);
		}
		own = Own{ .act = Act{ a_emote, Female(player), now }, .since = now, .health = Together::HealthNow(player), .armed = WeaponOut(*player) };
		own->behind = Together::ViewFromBehind() || behind;
		if (own->armed) {
			player->DrawWeaponMagicHands(false);
		}
		stopOurs.Cancel();
		++begun;
	}

	bool Ours() { return own.has_value(); }

	void Leave()
	{
		if (!own) {
			return;
		}
		const bool already = own->act.Leaving();
		if (!own->act.Leave(Now())) {
			End(RE::PlayerCharacter::GetSingleton(), "our player let go", true);
		} else if (!already) {
			WeaponFire::QueueAction(ShotAction::kEmoteUp);
		}
	}

	void Frame(RE::PlayerCharacter* a_player)
	{
		const auto now = Now();
		if (own) {
			OwnFrame(a_player, now);
		}
		if (!own && a_player && stopOurs.Due(now) && !Together::In() && IdleFile::Lingers(a_player)) {
			static_cast<void>(IdleFile::Stop(a_player));
		}
		if (!shown.empty()) {
			FiguresFrame(now);
		}
	}

	void Stop(const char* a_why)
	{
		if (own) {
			const auto player = RE::PlayerCharacter::GetSingleton();
			End(player && player->Get3D(false) ? player : nullptr, a_why, true);
		}
	}

	bool Show(std::uint32_t a_player, std::uint8_t a_action)
	{
		const auto emote = EmoteRules::EmoteOf(a_action);
		if (!emote && a_action != ShotAction::kEmoteUp && a_action != ShotAction::kEmoteOver) {
			return false;
		}
		if (Rides::FriendRides(a_player) || VehicleModels::Sits(a_player)) {
			return true;  // late: it would take their figure out of its seat's pose
		}
		const auto now = Now();
		const auto figure = FigureOf(a_player);
		const auto it = shown.find(a_player);
		if (!emote) {
			if (it != shown.end() && it->second.act && (a_action == ShotAction::kEmoteOver || !it->second.act->Leave(now))) {
				StopFigure(it->second, figure, now);
			}
			if (it != shown.end()) {
				it->second.ended = now;
			}
			return true;
		}
		auto& one = shown[a_player];
		one.heard = now;
		if (EmoteRules::Held(*emote)) {
			if (one.act && one.act->What() == *emote && !one.act->Leaving()) {
				return true;  // said again
			}
			if (one.ended != 0.0f && now - one.ended < EmoteRules::LATE) {
				return true;  // from before it ended
			}
		}
		one.act = Act{ *emote, Female(figure), now };
		one.actor = 0;
		one.stop.Cancel();
		return true;
	}

	bool On(std::uint32_t a_player)
	{
		const auto it = shown.find(a_player);
		return it != shown.end() && it->second.act;
	}

	void Forget(std::uint32_t a_player) { shown.erase(a_player); }

	void Clear()
	{
		own.reset();
		shown.clear();
		stopOurs.Cancel();
	}

	std::string Describe()
	{
		return std::format("emotes: ours={} figures={} begun={} last end='{}'", own ? EmoteRules::FilesOf(own->act.What()).text : "-", shown.size(), begun, lastEnd);
	}
}
