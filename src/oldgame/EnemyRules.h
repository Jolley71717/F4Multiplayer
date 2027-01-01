#pragma once

#include "Protocol.h"
#include "game/CopyHealth.h"
#include "game/CopyKill.h"
#include "game/DamageHold.h"
#include "game/HealthShare.h"
#include "game/NpcClaims.h"
#include "game/NpcHold.h"
#include "game/RollingLog.h"
#include "game/SessionDeaths.h"
#include "oldgame/OldGameRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// Shared deaths and health of enemies on old Fallout 4: what is decided, with no game needed, so it is unit tested against the
// real server (tests/OldGameEnemyTests.cpp). The game side is oldgame/Enemies.cpp.
//
// The books are the current game's own (the headers above), and so are the messages and the server. What is left of the
// ordinary session here is small: one game runs an enemy, which only says whose health for it is the truth. Each game still
// moves its own copy, so nothing here asks or tells where an enemy stands (a death goes out with no place, which the server knows).
//
// Damage counts once, by the ordinary rules:
//  - What our player takes off an enemy another game runs goes there as numbered damage and nowhere else (CopyHealth::Book).
//  - That game takes it off once, whatever is told twice (Applied below), and says where the health stands (HealthShare).
//  - An enemy that falls here because the session has it dead is no news, so a friend's report never goes back as ours.
//  - A corpse that was dead when first seen (a save's) is never reported.
//
// Left out: taking an enemy over from the game that runs it, hits of companions and turrets on one another game runs (given back,
// as on the current game when nothing of ours explains a drop), corpses found in the host's save, and enemies made as the game runs.
namespace EnemyRules
{
	using Clock = std::chrono::steady_clock;

	constexpr auto        RELEASE_AFTER = std::chrono::seconds(5);   // one we run and no longer see is let go of for another game
	constexpr auto        LET_GO_KEPT = std::chrono::seconds(30);    // damage that crossed our release is refused, not held (NpcSync)
	constexpr auto        GAP = std::chrono::seconds(1);             // no frame for this long: a load or a save, which counts for nothing
	constexpr std::size_t MAX_APPLIED = 1024;                        // numbers of a friend's hits remembered
	constexpr std::size_t MAX_WORDS = 4096;                          // healths told of enemies not loaded here
	constexpr std::uint32_t LINES = 40;                              // lines of a kind in the log before they thin out

	// Whether an enemy is shared, or why it is left alone.
	enum class Why : std::uint8_t
	{
		kShared,
		kNotPlaced,
		kEssential,
		kProtected,
		kUnique,
		kNotHostile,
		kNoHealth,
	};

	struct Traits
	{
		bool placed = false;  // by a plugin, so it has the same number in every game (Protocol::IsShareableRef)
		bool essential = false;
		bool guarded = false;  // protected
		bool unique = false;
		bool hostile = false;  // to our player
		bool hasHealth = false;
	};

	[[nodiscard]] constexpr Why Judge(const Traits& a_traits)
	{
		return !a_traits.placed    ? Why::kNotPlaced :
		       a_traits.essential  ? Why::kEssential :
		       a_traits.guarded    ? Why::kProtected :
		       a_traits.unique     ? Why::kUnique :
		       !a_traits.hostile   ? Why::kNotHostile :
		       !a_traits.hasHealth ? Why::kNoHealth :
		                             Why::kShared;
	}

	[[nodiscard]] constexpr std::string_view Name(Why a_why)
	{
		switch (a_why) {
		case Why::kShared:
			return "shared";
		case Why::kNotPlaced:
			return "no plugin placed it";
		case Why::kEssential:
			return "it is essential here";
		case Why::kProtected:
			return "it is protected here";
		case Why::kUnique:
			return "it is unique";
		case Why::kNotHostile:
			return "it is not hostile to our player";
		case Why::kNoHealth:
			return "it has no health to read";
		}
		return "?";
	}

	[[nodiscard]] constexpr bool Dead(std::int32_t a_life)
	{
		return a_life == SessionDeaths::LIFE_DYING || a_life == SessionDeaths::LIFE_DEAD;
	}

	// One loaded actor as a frame reads it.
	struct Reading
	{
		std::uint32_t id = 0;
		Why           why = Why::kNotPlaced;  // judged while it lives
		std::int32_t  life = 0;               // the engine's ACTOR_LIFE_STATE
		float         health = 0.0f;
		float         maximum = 0.0f;
		bool          byPlayer = false;  // dead, and the game names our player as the killer
	};

	// What is done in the game, on the main thread between frames.
	class World
	{
	public:
		virtual ~World() = default;
		// Moves its health by a_by. Its health after, or none when it can't be reached.
		virtual std::optional<float> Change(std::uint32_t a_id, float a_by) = 0;
		// Kills it, naming nobody. Judged once more first, and not done unless it is still shared.
		virtual Why Kill(std::uint32_t a_id) = 0;
	};

	class Share
	{
	public:
		// ---- the session ----

		void Welcomed(std::uint32_t a_local, std::uint64_t a_session, Clock::time_point a_now)
		{
			Left(a_now);
			local = a_local;
			session = a_session;
		}

		void Left(Clock::time_point a_now)
		{
			local = 0;
			owners.clear();
			owned.clear();
			letGo.clear();
			applied.clear();
			held.Clear();
			out.clear();
			ForgetWorld(a_now);
			for (auto& [id, one] : seen) {
				one.falling = false;  // a death outside a session is not told later
				one.gaveUp = one.keptSaid = false;
			}
		}

		// The world goes with a load, and what was known of it. Who runs what is the server's, which does not tell it again.
		void BeforeLoad(Clock::time_point a_now)
		{
			ForgetWorld(a_now);
			seen.clear();
		}

		// The loaded world is another one: the session's dead are asked for again, and nothing is claimed until they came.
		void Loaded(Clock::time_point a_now)
		{
			dead.Expect(a_now);
			if (local != 0) {
				out.push_back(Protocol::Encode(Protocol::WorldRequest{ session, 0, Protocol::WorldRequest::kLoad }));
			}
		}

		void Hear(std::span<const std::uint8_t> a_data, Clock::time_point a_now)
		{
			using enum Protocol::MessageType;
			if (local == 0) {
				return;
			}
			const auto type = Protocol::PeekType(a_data);
			if (!type) {
				return;
			}
			switch (*type) {
			case kActorOwners:
				if (const auto list = Protocol::DecodeOwners(a_data)) {
					for (const auto& one : *list) {
						HearOwner(one.refId, one.playerId, a_now);
					}
				}
				break;
			case kActorDied:
				if (const auto death = Protocol::DecodeActorDeath(a_data); death && death->playerId != local) {
					HearDeath(*death, a_now);
				}
				break;
			case kWorldState:
				if (const auto state = Protocol::DecodeWorldState(a_data)) {
					for (const auto id : state->deadActors) {
						if (Protocol::IsShareableRef(id)) {
							dead.Add(id, a_now);
						}
					}
					dead.Settle();
					Note(Line::kWorld, "the session has {} dead", dead.Size());
				}
				break;
			case kActorHealth:
				if (const auto word = Protocol::DecodeActorHealth(a_data); word && Protocol::IsShareableRef(word->refId) && Owner(word->refId) != local) {
					if (words.size() < MAX_WORDS || words.contains(word->refId)) {
						words[word->refId] = std::clamp(word->health, 0.0f, 1.0f);  // set as it is next seen here (Follow)
					}
				}
				break;
			case kActorDamaged:
				if (const auto hit = Protocol::DecodeActorHealth(a_data)) {
					HearDamage(*hit, a_now);
				}
				break;
			case kDamageAnswer:
				if (const auto answer = Protocol::DecodeDamageAnswer(a_data)) {
					HearAnswer(*answer);
				}
				break;
			case kPlayerJoined:  // a number used again is another player, whose hits are counted from 1 again
				if (const auto msg = Protocol::DecodePlayerJoined(a_data)) {
					applied.erase(msg->playerId);
				}
				break;
			case kPlayerLeft:
				if (const auto msg = Protocol::DecodePlayerLeft(a_data)) {
					applied.erase(msg->playerId);
				}
				break;
			default:
				break;
			}
		}

		// ---- one frame in the world ----

		// a_readings: every actor loaded here. a_hits: whom our player hit since the last one.
		void Frame(std::span<const Reading> a_readings, std::span<const std::uint32_t> a_hits, Clock::time_point a_now, World& a_world)
		{
			if (const auto gap = a_now - lastFrame; gap >= GAP) {
				held.BackInWorld(a_now);
				if (lastFrame != Clock::time_point{}) {
					for (auto& [id, one] : seen) {
						one.at = (std::min)(a_now, one.at + gap);
					}
					for (auto& [id, at] : owned) {
						at = (std::min)(a_now, at + gap);
					}
				}
			}
			lastFrame = a_now;
			++frame;
			for (const auto& reading : a_readings) {
				Look(reading, a_now);
			}
			if (local == 0) {
				std::erase_if(seen, [&](const auto& a_entry) { return a_now - a_entry.second.at >= RELEASE_AFTER; });
				return;
			}
			for (const auto id : a_hits) {
				if (const auto it = seen.find(id); it != seen.end() && it->second.why == Why::kShared && Owner(id) != local) {
					book.OurHit(id, a_now);
				}
			}
			for (auto& [id, one] : seen) {
				if (one.falling) {
					Fall(id, one, a_now);
				}
			}
			for (auto& [id, one] : seen) {
				if (Here(one) && !one.dead && dead.Contains(id)) {
					KillHere(id, one, a_now, a_world);
				}
			}
			held.Retry([&](DamageHold::Held& a_held) { return TakeDamage(a_held, a_now, a_world); });
			for (const auto& late : held.Expire(a_now)) {
				Refuse(late, DamageHold::Why::kExpired);
			}
			std::vector<Protocol::ActorClaim> offers;
			for (auto& [id, one] : seen) {
				if (Here(one) && !one.dead && one.why == Why::kShared && one.health > 0.0f && !dead.Contains(id)) {
					Follow(id, one, a_now, a_world, offers);
				}
			}
			for (std::size_t at = 0; at < offers.size(); at += Protocol::MAX_ACTORS_PER_PACKET) {
				const auto end = (std::min)(offers.size(), at + Protocol::MAX_ACTORS_PER_PACKET);
				out.push_back(Protocol::Encode(std::vector<Protocol::ActorClaim>(offers.begin() + static_cast<std::ptrdiff_t>(at), offers.begin() + static_cast<std::ptrdiff_t>(end))));
			}
			Tidy(a_now);
		}

		// What is to be sent, and what is to be logged, since it was last asked.
		[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOut() { return std::exchange(out, {}); }
		[[nodiscard]] std::vector<std::string>               TakeLines() { return std::exchange(lines, {}); }

		[[nodiscard]] std::uint32_t Owner(std::uint32_t a_id) const
		{
			const auto it = owners.find(a_id);
			return it != owners.end() ? it->second : 0;
		}
		// Our game runs it.
		[[nodiscard]] bool Runs(std::uint32_t a_id) const { return local != 0 && Owner(a_id) == local; }
		[[nodiscard]] bool KnowsDead(std::uint32_t a_id) const { return dead.Contains(a_id); }

	private:
		struct Seen
		{
			Why               why = Why::kNotPlaced;
			bool              dead = false;
			bool              falling = false;   // it lived when we last looked, and its death is not dealt with yet
			bool              byPlayer = false;  // our player killed it
			bool              killBooked = false;
			bool              gaveUp = false;    // the session has it dead and the kill never landed
			bool              keptSaid = false;  // ... or it is not one we may kill
			float             health = 0.0f;
			float             maximum = 0.0f;
			std::uint64_t     frame = 0;
			Clock::time_point at{};
			Clock::time_point sent{};  // our damage to it
		};

		enum class Line : std::uint8_t
		{
			kWorld,
			kDeathSent,
			kDeathHeard,
			kDeathKept,
			kDamageSent,
			kDamageTaken,
			kDamageRefused,
			kAnswer,
			kHealthSet,
			kPutBack,
			kRuns,
			kCount,
		};

		template <class... Args>
		void Note(Line a_line, std::format_string<Args...> a_text, Args&&... a_args)
		{
			if (const auto count = ++said[static_cast<std::size_t>(a_line)]; OldGameRules::Loggable(count, LINES)) {
				lines.push_back(std::format(a_text, std::forward<Args>(a_args)...) + (count > LINES ? std::format(" ({} of these)", count) : ""));
			}
		}

		[[nodiscard]] bool Here(const Seen& a_one) const { return a_one.frame == frame; }

		void ForgetWorld(Clock::time_point a_now)
		{
			dead.Reset(a_now);
			claims.Clear();
			book.Clear();
			shares.Clear();
			kills.Clear();
			blows.Clear();
			words.clear();
			putBack.Clear();
		}

		void Look(const Reading& a_reading, Clock::time_point a_now)
		{
			const auto id = a_reading.id;
			if (!Protocol::IsShareableRef(id)) {
				return;
			}
			const auto [it, fresh] = seen.try_emplace(id);
			auto&      one = it->second;
			const bool isDead = Dead(a_reading.life);
			if (isDead) {
				if (fresh) {
					one.dead = true;  // a corpse from the save, or one that fell out of our sight: no news of ours
				} else if (!one.dead) {
					one.dead = one.falling = true;
				}
				one.byPlayer = one.byPlayer || a_reading.byPlayer;
				dead.SawDead(id);
			} else {
				if (one.dead) {
					one = {};
				}
				if ((fresh || one.frame == 0) && dead.OnLoaded(id, true, false, a_now)) {
					kills.Forget(id);
					Note(Line::kWorld, "{:08X} is alive again here, its place filled anew", id);
				}
				one.why = a_reading.why;
				one.maximum = a_reading.maximum;
			}
			one.health = a_reading.health;
			one.frame = frame;
			one.at = a_now;
			if (const auto ours = owned.find(id); ours != owned.end()) {
				ours->second = a_now;
			}
		}

		// ---- deaths ----

		// One that lived has fallen here.
		void Fall(std::uint32_t a_id, Seen& a_one, Clock::time_point a_now)
		{
			if (dead.Contains(a_id)) {
				a_one.falling = false;  // for the session's word: a friend's report is never told again as ours
				static_cast<void>(book.Fell(a_id, a_one.health, a_now, true));
				kills.Forget(a_id);
				return;
			}
			if (a_one.why != Why::kShared) {
				a_one.falling = false;
				Note(Line::kDeathKept, "the death of {:08X} is not told, because {}", a_id, Name(a_one.why));
				return;
			}
			const auto       owner = Owner(a_id);
			NpcHold::Credit credit;
			if (owner != 0 && owner != local) {
				if (a_one.byPlayer && !std::exchange(a_one.killBooked, true)) {
					book.OurHit(a_id, a_now);  // the game names our player, whether or not a hit was told
				}
				if (book.Fell(a_id, a_one.health, a_now)) {
					return;  // a hit's event can come after it
				}
				SendDamage(a_id, a_one, a_now);  // ahead of the death, so the server knows we fought it
				credit.killed = a_one.byPlayer || book.FellToUs(a_id);
			} else {
				credit = NpcHold::CreditOf(a_one.byPlayer, blows.On(a_id, a_now), blows.FelledByTheirNpc(a_id, a_now));
			}
			a_one.falling = false;
			dead.Add(a_id, a_now);
			dead.Reported(a_id);
			dead.SawDead(a_id);
			blows.Forget(a_id);
			Protocol::ActorDeath death;  // no place: each game has its own where it stood
			death.refId = a_id;
			death.killed = credit.killed;
			death.killerId = credit.killerId;
			out.push_back(Protocol::Encode(death, Protocol::MessageType::kReportDeath));
			Note(Line::kDeathSent, "told the death of {:08X} ({})", a_id,
				credit.killed ? std::string{ "our player's kill" } : credit.killerId != 0 ? std::format("player {}'s kill", credit.killerId) : std::string{ "nobody's kill" });
		}

		void HearDeath(const Protocol::ActorDeath& a_death, Clock::time_point a_now)
		{
			if (!Protocol::IsShareableRef(a_death.refId)) {
				return;  // one a game made as it ran, not shared here
			}
			const bool news = dead.Add(a_death.refId, a_now, a_death.playerId);
			owners.erase(a_death.refId);
			owned.erase(a_death.refId);
			words.erase(a_death.refId);
			const auto it = seen.find(a_death.refId);
			if (it != seen.end()) {
				it->second.gaveUp = it->second.keptSaid = false;  // told again: tried again if it lives here
			}
			if (news) {
				Note(Line::kDeathHeard, "{:08X} is dead ({}), {}", a_death.refId, a_death.playerId != 0 ? std::format("from player {}", a_death.playerId) : std::string{ "from the session" },
					it == seen.end() ? "not seen here now" : it->second.dead ? "dead here too" : "alive here");
			}
		}

		// The session has it dead and it lives here.
		void KillHere(std::uint32_t a_id, Seen& a_one, Clock::time_point a_now, World& a_world)
		{
			const auto keep = [&](Why a_why) {
				if (!std::exchange(a_one.keptSaid, true)) {
					Note(Line::kDeathKept, "{:08X} is dead for the session and left alive here, because {}", a_id, Name(a_why));
				}
			};
			if (a_one.why != Why::kShared) {
				keep(a_one.why);
				return;
			}
			if (a_one.gaveUp) {
				return;
			}
			kills.Add(a_id);
			switch (kills.Judge(a_id, { .there = true, .deadHere = false, .inWorld = true, .loaded = true }, a_now)) {
			case CopyKill::Verdict::kKill:
				if (const auto why = a_world.Kill(a_id); why != Why::kShared) {
					keep(why);
				} else {
					Note(Line::kDeathHeard, "killed {:08X} here, as the session has it dead (try {})", a_id, kills.Tries(a_id));
				}
				break;
			case CopyKill::Verdict::kGiveUp:
				a_one.gaveUp = true;
				Note(Line::kDeathKept, "{:08X} is dead for the session and still stands here after every try", a_id);
				break;
			default:
				break;
			}
		}

		// ---- damage and health ----

		void SendDamage(std::uint32_t a_id, Seen& a_one, Clock::time_point a_now)
		{
			if (!Protocol::SharableMaximum(a_one.maximum)) {
				book.Discard(a_id);
				return;
			}
			const auto sent = book.TakeOurs(a_id, a_now);
			if (!sent) {
				return;
			}
			a_one.sent = a_now;
			Protocol::ActorHealth hit;
			hit.refId = a_id;
			hit.health = Protocol::HealthFraction(sent->amount, a_one.maximum).value_or(0.0f);
			hit.seq = sent->seq;
			out.push_back(Protocol::Encode(hit, Protocol::MessageType::kReportDamage));
			Note(Line::kDamageSent, "our hit #{} on {:08X} ({:.1f} of {:.0f}) goes to player {}, who runs it", sent->seq, a_id, sent->amount, a_one.maximum, Owner(a_id));
		}

		void HearDamage(const Protocol::ActorHealth& a_hit, Clock::time_point a_now)
		{
			const DamageHold::Held hit{ .id = a_hit.refId, .fraction = a_hit.health, .since = a_now, .seq = a_hit.seq, .from = a_hit.playerId, .byKind = a_hit.byKind, .by = a_hit.by };
			const auto             done = applied.find(hit.from);
			const bool             again = hit.seq != 0 && ((done != applied.end() && done->second.contains(hit.seq)) ||
                                                 std::ranges::any_of(held.HeldFor(hit.id), [&](const auto& a_held) { return a_held.seq == hit.seq && a_held.from == hit.from; }));
			if (again || !(hit.fraction > 0.0f && hit.fraction <= 1.0f)) {
				Note(Line::kDamageRefused, "player {}'s hit #{} on {:08X} changes nothing, because {}", hit.from, hit.seq, hit.id, again ? "it was told before" : "it is no share of a health");
				return;
			}
			if (!held.Hold(hit)) {
				Answer(hit, Protocol::DamageAnswer::Why::kHoldFull);
			}
		}

		void Answer(const DamageHold::Held& a_hit, Protocol::DamageAnswer::Why a_why)
		{
			if (a_hit.seq != 0) {
				out.push_back(Protocol::Encode(Protocol::DamageAnswer{ a_hit.id, a_hit.seq, a_hit.from, a_why, a_hit.fraction }, Protocol::MessageType::kReportDamageAnswer));
			}
		}

		void Refuse(const DamageHold::Held& a_hit, DamageHold::Why a_why)
		{
			Answer(a_hit, DamageHold::Answer(a_why));
			const auto it = seen.find(a_hit.id);
			const bool ours = a_why == DamageHold::Why::kNoActor && it != seen.end();
			Note(Line::kDamageRefused, "player {}'s hit #{} on {:08X} is refused, because {}", a_hit.from, a_hit.seq, a_hit.id, ours ? Name(it->second.why) : std::string_view{ DamageHold::Name(a_why) });
		}

		// A friend's hit on one we run. True: done with, taken off or refused.
		bool TakeDamage(DamageHold::Held& a_hit, Clock::time_point a_now, World& a_world)
		{
			const auto        it = seen.find(a_hit.id);
			const auto        one = it != seen.end() ? &it->second : nullptr;
			const auto        gone = letGo.find(a_hit.id);
			DamageHold::Facts facts;
			facts.known = Protocol::IsShareableRef(a_hit.id) && (!one || one->why == Why::kShared || one->dead);
			facts.inWorld = true;
			facts.deadHere = one && (one->dead || (Here(*one) && one->health <= 0.0f));
			facts.ledgerDead = dead.Contains(a_hit.id);
			facts.local = local;
			facts.owner = Owner(a_hit.id);
			facts.letGo = gone != letGo.end() && a_now - gone->second < LET_GO_KEPT;
			facts.loaded = one && Here(*one);
			facts.hasHealth = one && Protocol::SharableMaximum(one->maximum);
			const auto decision = DamageHold::Decide(facts);
			if (decision.verdict == DamageHold::Verdict::kDrop) {
				Refuse(a_hit, decision.why);
				return true;
			}
			const float before = one ? one->health : 0.0f;
			const auto  after = decision.verdict == DamageHold::Verdict::kApply ? a_world.Change(a_hit.id, -a_hit.fraction * one->maximum) : std::nullopt;
			if (!after) {
				a_hit.why = decision.verdict == DamageHold::Verdict::kApply ? DamageHold::Why::kNotLoaded : decision.why;
				return false;
			}
			one->health = *after;
			if (a_hit.seq != 0) {
				auto& numbers = applied[a_hit.from];
				numbers.insert(a_hit.seq);
				if (numbers.size() > MAX_APPLIED) {
					numbers.erase(numbers.begin());
				}
			}
			Answer(a_hit, Protocol::DamageAnswer::Why::kApplied);  // ahead of the health that has it (Follow)
			Note(Line::kDamageTaken, "player {}'s hit #{} on {:08X} taken off ({:.1f} -> {:.1f})", a_hit.from, a_hit.seq, a_hit.id, before, *after);
			if (blows.Took(a_hit.id, a_hit.from, before, *after, a_now, a_hit.byKind != Protocol::BlowBy::kNpc)) {
				if (const auto why = a_world.Kill(a_hit.id); why != Why::kShared) {
					Note(Line::kDeathKept, "{:08X} is left to the game after player {}'s last hit, because {}", a_hit.id, a_hit.from, Name(why));
				}
			}
			return true;
		}

		void HearAnswer(const Protocol::DamageAnswer& a_answer)
		{
			using In = Protocol::DamageAnswer::Why;
			const bool  ours = a_answer.why == In::kYouRunIt || Owner(a_answer.refId) == local;
			const float back = book.Answered(a_answer.refId, a_answer.seq,
				a_answer.why == In::kApplied ? CopyHealth::Answer::kApplied : ours ? CopyHealth::Answer::kOurs : CopyHealth::Answer::kRefused);
			book.Park(a_answer.refId, back);  // given back in the next frame that sees it (Follow)
			if (a_answer.why != In::kApplied) {
				Note(Line::kAnswer, "our hit #{} on {:08X} was refused ({}), {:.1f} health goes back", a_answer.seq, a_answer.refId, Protocol::Name(a_answer.why), back);
			}
		}

		// The health of a living one, by who runs it.
		void Follow(std::uint32_t a_id, Seen& a_one, Clock::time_point a_now, World& a_world, std::vector<Protocol::ActorClaim>& a_offers)
		{
			const auto owner = Owner(a_id);
			if (owner == local) {
				book.Forget(a_id);  // its health here is the truth
				words.erase(a_id);
				if (const auto fraction = Protocol::HealthFraction(a_one.health, a_one.maximum); fraction && shares.Due(a_id, *fraction, a_now, a_one.maximum)) {
					SendHealth(a_id, *fraction, a_one.maximum);
				}
				return;
			}
			if (owner == 0) {
				// Nobody's yet. What our player takes off it is booked already, for whoever is to run it, and nothing is put right.
				if (book.Check(a_id, a_one.health, a_now, a_one.maximum) != 0.0f) {
					book.Set(a_id, a_one.health);
				}
				if (const auto reason = claims.Offer(a_id, 0, local, false, dead.MayClaim(a_id, a_now), a_now)) {
					a_offers.push_back({ a_id, *reason, false });
				}
				return;
			}
			const auto move = [&](float a_by) {
				if (const auto after = a_world.Change(a_id, a_by)) {
					a_one.health = *after;
					book.Set(a_id, *after);
					return true;
				}
				return false;
			};
			if (const auto word = words.find(a_id); word != words.end()) {
				// Never its last health: that is a death, which is told as one.
				const float told = (std::max)(CopyHealth::MIN_LEFT, word->second * a_one.maximum);
				const float before = a_one.health;
				const float to = book.Heard(a_id, before, told, a_now, true);
				if (std::abs(to - before) <= CopyHealth::SLACK) {
					book.Set(a_id, before);
				} else if (move(to - before)) {
					Note(Line::kHealthSet, "{:08X} stands at {:.1f} for player {}, who runs it ({:.1f} -> {:.1f} here)", a_id, told, owner, before, a_one.health);
				}
				words.erase(word);
			}
			if (const float back = book.TakeParked(a_id) + book.TakeLost(a_id, a_now); back > 0.0f) {
				move(back);
			}
			if (const float other = book.Check(a_id, a_one.health, a_now, a_one.maximum); other != 0.0f) {
				const float before = a_one.health;
				// The engine heals a wounded enemy in every game by itself, on each of its updates (old +DF6270, ID 90360, current
				// +CC8990, ID 2230971), at a rate made of its HealRate and its health at most. The runner's own healing comes as
				// its reports, so ours is taken off again about four times a second for as long as the enemy is hurt, as the
				// current game does for a copy (CopyWatch). Said once for each enemy, and what followed is counted.
				if (move(other)) {
					if (const auto line = putBack.Note(a_id, std::abs(other), a_now); line.say) {
						Note(Line::kPutBack, "{:08X} {} here by nothing of our player's, put back for player {}, who runs it ({:.1f} -> {:.1f}{})", a_id, other < 0.0f ? "healed" : "was hurt", owner, before, a_one.health,
							line.unsaid != 0 ? std::format(", and {} times before, {:.1f} in all", line.unsaid, line.unsaidSum) : std::string{ ", said once in a while" });
					}
				}
			}
			if (a_now - a_one.sent >= CopyHealth::SEND_EVERY) {
				SendDamage(a_id, a_one, a_now);
			}
		}

		void SendHealth(std::uint32_t a_id, float a_fraction, float a_maximum)
		{
			Protocol::ActorHealth health;
			health.refId = a_id;
			health.health = a_fraction;
			health.maximum = a_maximum;
			out.push_back(Protocol::Encode(health, Protocol::MessageType::kReportHealth));
		}

		// ---- who runs it ----

		void HearOwner(std::uint32_t a_id, std::uint32_t a_player, Clock::time_point a_now)
		{
			if (!Protocol::IsShareableRef(a_id)) {
				return;
			}
			claims.Answered(a_id, a_player, local, a_now);
			if (a_player == 0) {
				owners.erase(a_id);
			} else {
				owners[a_id] = a_player;
				if (dead.OnOwned(a_id, a_now)) {
					kills.Forget(a_id);
				}
			}
			if (a_player == local) {
				owned[a_id] = a_now;
				letGo.erase(a_id);
				shares.Forget(a_id);  // its first reading is told
				Note(Line::kRuns, "our game runs {:08X}", a_id);
			} else {
				owned.erase(a_id);
			}
		}

		void Tidy(Clock::time_point a_now)
		{
			std::vector<std::uint32_t> released;
			for (const auto& [id, at] : owned) {
				const auto it = seen.find(id);
				const bool isDead = it != seen.end() && it->second.dead;
				const bool other = it != seen.end() && !isDead && it->second.why != Why::kShared;
				if (other || a_now - at >= (isDead ? NpcHold::DYING : RELEASE_AFTER)) {
					released.push_back(id);
				}
			}
			for (const auto id : released) {
				if (const auto last = shares.Final(id)) {
					SendHealth(id, last->fraction, last->maximum);
				}
				owners.erase(id);
				owned.erase(id);
				letGo[id] = a_now;
				Note(Line::kRuns, "our game lets go of {:08X}", id);
			}
			for (std::size_t at = 0; at < released.size(); at += Protocol::MAX_ACTORS_PER_PACKET) {
				const auto end = (std::min)(released.size(), at + Protocol::MAX_ACTORS_PER_PACKET);
				out.push_back(Protocol::EncodeRelease(std::vector<std::uint32_t>(released.begin() + static_cast<std::ptrdiff_t>(at), released.begin() + static_cast<std::ptrdiff_t>(end))));
			}
			for (const auto id : dead.StillRun(a_now, [&](std::uint32_t a_id) { return Owner(a_id) != 0 && Owner(a_id) != local; })) {
				Note(Line::kDeathKept, "the death of {:08X} was not taken, player {} still runs it alive", id, Owner(id));
			}
			std::erase_if(letGo, [&](const auto& a_entry) { return a_now - a_entry.second >= LET_GO_KEPT; });
			std::erase_if(seen, [&](const auto& a_entry) { return a_now - a_entry.second.at >= RELEASE_AFTER && !a_entry.second.falling; });
			book.Prune([&](std::uint32_t a_id) { return seen.contains(a_id); });
			shares.Prune([&](std::uint32_t a_id) { return owned.contains(a_id); }, a_now);
			claims.Expire(a_now);
			putBack.Prune(a_now);
		}

		std::uint32_t     local = 0;
		std::uint64_t     session = 0;
		std::uint64_t     frame = 0;
		Clock::time_point lastFrame{};

		std::unordered_map<std::uint32_t, Seen>              seen;
		std::unordered_map<std::uint32_t, std::uint32_t>     owners;  // who runs it, as the server says
		std::unordered_map<std::uint32_t, Clock::time_point> owned;   // ours, and when last seen
		std::unordered_map<std::uint32_t, Clock::time_point> letGo;
		std::unordered_map<std::uint32_t, float>             words;    // the last health told, until it is set here
		std::map<std::uint32_t, std::set<std::uint32_t>>     applied;  // by player: the numbers of their hits taken off

		SessionDeaths::Ledger dead;
		NpcClaims::Book       claims;
		CopyHealth::Book      book;
		HealthShare::Book     shares;
		DamageHold::Book      held;
		CopyKill::Book        kills;
		NpcHold::FriendsBlows blows;
		RollingLog::Repeats   putBack;

		std::vector<std::vector<std::uint8_t>>                          out;
		std::vector<std::string>                                        lines;
		std::array<std::uint32_t, static_cast<std::size_t>(Line::kCount)> said{};
	};
}
