#pragma once

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// The play-along bots (docs/PLAY-ALONG.md): test tooling for the dev channel (bDevChannel), never a player's feature. A
// person plays a session as a client while two bot games (the host's and a joiner's) follow them around through the
// world, doors and quests, so sync is judged by a person on a client's game. The bots are the friend bot (FriendBotPlan.h:
// the player AI-driven on a package the engine makes for the player itself, the navmesh's own path) with a play-along
// layer on it: a follow distance kept by the package's own radius, the package's speed chosen by how far behind the bot
// is, a way out of being stuck, the mod's own travel to a friend after a fast travel, and fights on the leader's side.
// Besides: a patrol course walked in a loop for the movement comparison, and marks that every game in the session writes
// to its log at once.
//
// What is decided here is free of the game, so it is unit tested: the dev commands' words, the follow distance and speed,
// stuck detection, the assist target and the trigger's bursts, the patrol loop and its course file, and the mark's line.
namespace PlayAlongPlan
{
	using Clock = std::chrono::steady_clock;

	inline constexpr std::string_view FOLLOW_USAGE = "usage: follow <player N | N> [travel] [follow] | follow off | follow (travel: the mod's travel to the leader where no walk reaches them; follow: the engine's Follow procedure, unsafe)";
	inline constexpr std::string_view ASSIST_USAGE = "usage: assist on|off | assist";
	inline constexpr std::string_view PATROL_USAGE =
		"usage: patrol <course> | patrol off | patrol record [walk|run|sprint|jump|swim] | patrol save <name> | patrol clear | patrol list | patrol";
	inline constexpr std::string_view MARK_USAGE = "usage: mark [note]";

	inline std::vector<std::string_view> Words(std::string_view a_text)
	{
		std::vector<std::string_view> out;
		std::size_t                   at = 0;
		while (at < a_text.size()) {
			while (at < a_text.size() && (a_text[at] == ' ' || a_text[at] == '\t')) {
				++at;
			}
			const auto start = at;
			while (at < a_text.size() && a_text[at] != ' ' && a_text[at] != '\t') {
				++at;
			}
			if (at > start) {
				out.push_back(a_text.substr(start, at - start));
			}
		}
		return out;
	}

	inline std::optional<std::uint32_t> PlayerNumber(std::string_view a_word)
	{
		std::uint32_t id = 0;
		const auto [end, ec] = std::from_chars(a_word.data(), a_word.data() + a_word.size(), id);
		if (a_word.empty() || ec != std::errc{} || end != a_word.data() + a_word.size() || id == 0) {
			return std::nullopt;
		}
		return id;
	}

	// ---- follow <player N | off> ----

	struct FollowCommand
	{
		enum class Kind : std::uint8_t
		{
			kStatus,
			kOn,
			kOff,
		};
		Kind          kind = Kind::kStatus;
		std::uint32_t player = 0;
		bool          followProcedure = false;  // the engine's Follow procedure instead of Travel (FriendBotPlan::Mode)
		bool          allowTravel = false;      // the mod's travel to a friend where no walk reaches the leader (off: it pauses)
	};

	inline std::variant<FollowCommand, std::string> ParseFollow(std::string_view a_args)
	{
		const auto    words = Words(a_args);
		const auto    error = [](std::string_view a_what) { return std::format("error: {}; {}", a_what, FOLLOW_USAGE); };
		FollowCommand command;
		if (words.empty() || words[0] == "status") {
			return words.size() <= 1 ? std::variant<FollowCommand, std::string>{ command } : error("too many words");
		}
		if (words[0] == "off") {
			if (words.size() != 1) {
				return error("too many words");
			}
			command.kind = FollowCommand::Kind::kOff;
			return command;
		}
		std::size_t next = 0;
		if (words[0] == "player") {
			if (words.size() < 2) {
				return error("which player");
			}
			next = 1;
		}
		const auto id = PlayerNumber(words[next]);
		if (!id) {
			return error(std::format("'{}' is not a player number", words[next]));
		}
		command.kind = FollowCommand::Kind::kOn;
		command.player = *id;
		++next;
		// What follows the player, in any order: "travel" lets it use the mod's travel to a friend (the teleport key's
		// hold) where no walk can reach the leader; "follow" gives the engine's Follow procedure instead of Travel.
		bool seenTravel = false;
		bool seenFollow = false;
		for (; next < words.size(); ++next) {
			if (words[next] == "travel" && !seenTravel) {
				seenTravel = true;
				command.allowTravel = true;
			} else if (words[next] == "follow" && !seenFollow) {
				seenFollow = true;
				command.followProcedure = true;
			} else {
				return error(std::format("'{}' is neither travel nor follow, or said twice", words[next]));
			}
		}
		return command;
	}

	// assist on|off; nothing for the status. The answer is on or off, or an error.
	inline std::variant<std::optional<bool>, std::string> ParseAssist(std::string_view a_args)
	{
		const auto words = Words(a_args);
		if (words.empty() || (words.size() == 1 && words[0] == "status")) {
			return std::optional<bool>{};
		}
		if (words.size() == 1 && (words[0] == "on" || words[0] == "off")) {
			return std::optional<bool>{ words[0] == "on" };
		}
		return std::format("error: assist takes on or off; {}", ASSIST_USAGE);
	}

	// ---- the follow distance and the package's speed ----

	struct Point
	{
		float x = 0.0f, y = 0.0f, z = 0.0f;
	};

	inline float Distance(const Point& a_a, const Point& a_b)
	{
		return std::sqrt((a_a.x - a_b.x) * (a_a.x - a_b.x) + (a_a.y - a_b.y) * (a_a.y - a_b.y) + (a_a.z - a_b.z) * (a_a.z - a_b.z));
	}

	inline float Flat(const Point& a_a, const Point& a_b)
	{
		return std::hypot(a_a.x - a_b.x, a_a.y - a_b.y);
	}

	// A package's preferred speed (PACKAGE_DATA::maxSpeed, TESPackage+0x26: the engine's own setter +759990 (id 2211699) and
	// getter +759980 (id 2211698)). A new package's is 2 (TESPackage::InitializeData +7599A0, id 2211700: a package made at
	// run time, as the friend bot's, runs), and one read from a plugin older than form version 0x15 gets 2 too (its load,
	// +759AE0). The running package copies it into its data (+CEA9B0, id 2231448) for the movement to read. Walk 0, jog 1,
	// run 2; the engine's packages have no sprint (the Follow procedure's own speed-up, fFollowRunMaxSpeedupMultiplier, is
	// the nearest it comes). For the player the Travel procedure never applies it (FriendBot.cpp, "the speed"): the bot
	// applies it itself, with the engine's own call.
	enum class Speed : std::int8_t
	{
		kWalk = 0,
		kJog = 1,
		kRun = 2,
	};

	inline std::string_view Name(Speed a_speed)
	{
		switch (a_speed) {
		case Speed::kWalk:
			return "walk";
		case Speed::kJog:
			return "jog";
		case Speed::kRun:
			return "run";
		}
		return "?";
	}

	struct KeepSettings
	{
		float gap = 200.0f;            // the follow distance: the package's location radius, where the engine stops the player
		float powerArmorGap = 350.0f;  // the leader in a power armor frame: room for its bulk
		float airborneGap = 1200.0f;   // the leader in the air (a vertibird): stay near on the ground below, measured flat
		float jogFrom = 300.0f;        // this far behind or more: jog
		float runFrom = 450.0f;        // this far behind or more: run
		float slowAfter = 100.0f;      // a speed is kept until this much nearer than where it began (no flicker at an edge)
	};

	// The leader runs (and does not sneak), from their latest state: the kRunning flag, the sprinting bit of their moveMode,
	// or its running bit at a run's pace. The running bit alone is not enough: it is the run toggle (and any game with a
	// gamepad sets it, PlayerControls' per-frame gait +DDC640, id 2234818), set at a walk's pace too (Gait.h, WalkPace).
	// Senders today leave kRunning unset (net/Session.cpp sends the moveMode, the speed and kSneaking instead); it counts
	// if one sets it.
	inline constexpr std::uint16_t LEADER_RUNNING_BIT = 0x80;    // ActorState::moveMode's run (Gait::MOVE_RUNNING)
	inline constexpr std::uint16_t LEADER_SPRINTING_BIT = 0x100;  // and sprint (Gait::MOVE_SPRINTING)
	inline constexpr float         LEADER_RUN_PACE = 175.0f;      // a run's pace and over (Gait::RUN_PACE)

	inline bool LeaderRuns(bool a_runningFlag, bool a_sneaking, std::uint16_t a_moveMode, float a_speed)
	{
		if (a_sneaking) {
			return false;
		}
		return a_runningFlag || (a_moveMode & LEADER_SPRINTING_BIT) != 0 || ((a_moveMode & LEADER_RUNNING_BIT) != 0 && a_speed >= LEADER_RUN_PACE);
	}

	inline float GapFor(const KeepSettings& a_settings, bool a_powerArmor, bool a_airborne)
	{
		if (a_airborne) {
			return a_settings.airborneGap;
		}
		return a_powerArmor ? a_settings.powerArmorGap : a_settings.gap;
	}

	// The package's speed for this distance behind the leader: faster at once, slower only a_settings.slowAfter inside the
	// band's edge. A running leader (LeaderRuns) is run after from anywhere past the follow distance (a_gap, GapFor's).
	inline Speed ChooseSpeed(float a_distance, Speed a_now, const KeepSettings& a_settings, bool a_leaderRuns = false, float a_gap = 0.0f)
	{
		const auto band = [&](float a_d) { return a_d >= a_settings.runFrom ? Speed::kRun : a_d >= a_settings.jogFrom ? Speed::kJog : Speed::kWalk; };
		if (!std::isfinite(a_distance)) {
			return a_now;
		}
		if (a_leaderRuns && a_distance > a_gap) {
			return Speed::kRun;
		}
		const auto up = band(a_distance);
		if (static_cast<int>(up) > static_cast<int>(a_now)) {
			return up;
		}
		const auto down = band(a_distance + a_settings.slowAfter);
		return static_cast<int>(down) < static_cast<int>(a_now) ? down : a_now;
	}

	// The leader is in the air for good (a vertibird), not jumping or falling: their state's in-air flag held this long.
	class Airborne
	{
	public:
		static constexpr auto HELD = std::chrono::milliseconds(2500);

		bool Step(Clock::time_point a_now, bool a_inAir)
		{
			if (!a_inAir) {
				since.reset();
				return false;
			}
			if (!since) {
				since = a_now;
			}
			return a_now - *since >= HELD;
		}

	private:
		std::optional<Clock::time_point> since;
	};

	// ---- stuck: jump, then sidestep ----

	// Whether the bot should be moving: the engine drives it after the leader and it is past the follow distance by
	// STUCK_MARGIN. Within the gap the package's own radius stops the player (the engine's Travel is done there), so no
	// ground is gained and none is owed: a bot standing at its stop distance is never stuck.
	inline constexpr float STUCK_MARGIN = 150.0f;

	inline bool ShouldMove(bool a_driving, float a_behind, float a_gap)
	{
		return a_driving && std::isfinite(a_behind) && a_behind > a_gap + STUCK_MARGIN;
	}

	// While the bot should be moving (ShouldMove), it is stuck when, by its own body, it has gone nowhere: less than
	// STUCK_MOVE of flat ground in STUCK_AFTER (an average horizontal speed under 12 u/s), judged once at the end of each
	// window, so a frame's spike or a jump's rise neither counts as ground nor starts the window over. How far behind the
	// leader it is says nothing here: a bot that walks while a leader outpaces it is not stuck. Each time it is stuck: a
	// jump, but only when the way ahead is blocked low and clear higher up (a_blockedAhead, asked then: something to jump
	// onto or over), otherwise a sidestep; four moves (left, right, left, right on open ground; jump, left, jump, right at
	// an obstacle), then it gives up (Move::kGiveUp: the glue travels to the leader when it may, otherwise pauses a while)
	// and starts over. A window with ground gained starts the count over, and so does not being meant to move, except
	// within MOVE_SETTLE of a move: the move's own hold (the glue lets the package go while it plays) and the package's
	// return are part of the move, not a reason to forget it.
	class Unstick
	{
	public:
		enum class Move : std::uint8_t
		{
			kNone,
			kJump,
			kSidestepLeft,
			kSidestepRight,
			kGiveUp,
		};

		static constexpr auto  STUCK_AFTER = std::chrono::seconds(4);
		static constexpr float STUCK_MOVE = 48.0f;
		static constexpr auto  MOVE_SETTLE = std::chrono::seconds(3);  // past the glue's 0.9 s hold and the package's return
		static constexpr int   MOVES = 4;
		// After a travel lands (Landed): this long with no judging, the path the package asks for given time to start from
		// the new spot. The live rig: a first stuck 2 s after the landing, the window having begun before it. Short, as the
		// travel itself is never judged (FriendBot.cpp: no window until it lands) and a bot lost again at once should move.
		static constexpr auto AFTER_TRAVEL = std::chrono::seconds(6);

		// a_blockedAhead: bool(), called only when a move is due.
		template <class BlockedAhead>
		Move Step(Clock::time_point a_now, const Point& a_us, bool a_shouldMove, BlockedAhead&& a_blockedAhead)
		{
			if (settleUntil && a_now < *settleUntil) {
				since.reset();  // the window starts once the travel has settled
				return Move::kNone;
			}
			if (!a_shouldMove) {
				since.reset();
				if (moves > 0 && lastMove && a_now - *lastMove < MOVE_SETTLE) {
					return Move::kNone;  // a move playing out: the count stays
				}
				moves = 0;  // not meant to move (at the gap, follow off, the leader elsewhere): the count starts over
				return Move::kNone;
			}
			if (!since) {
				since = a_now;
				anchor = a_us;
				return Move::kNone;
			}
			if (a_now - *since < STUCK_AFTER) {
				return Move::kNone;
			}
			const bool gained = Flat(a_us, anchor) > STUCK_MOVE;  // flat: a jump's rise is no ground gained
			since = a_now;
			anchor = a_us;
			if (gained) {
				moves = 0;
				return Move::kNone;
			}
			lastMove = a_now;
			if (moves >= MOVES) {
				moves = 0;
				++giveUps;
				return Move::kGiveUp;
			}
			++stuckTimes;
			const int move = moves++;
			if (move == 3) {
				return Move::kSidestepRight;
			}
			const bool blocked = static_cast<bool>(a_blockedAhead());
			switch (move) {
			case 0:
				return blocked ? Move::kJump : Move::kSidestepLeft;
			case 1:
				return blocked ? Move::kSidestepLeft : Move::kSidestepRight;
			default:
				return blocked ? Move::kJump : Move::kSidestepLeft;
			}
		}

		void Reset()
		{
			since.reset();
			lastMove.reset();
			settleUntil.reset();
			moves = 0;
		}

		// A travel to the leader (or a load) is on its way: no window runs, and the count starts over.
		void Travelling()
		{
			since.reset();
			lastMove.reset();
			moves = 0;
		}

		// The travel landed (a_now): the count starts over, and nothing is judged for AFTER_TRAVEL; the first window starts
		// then, never before the landing.
		void Landed(Clock::time_point a_now)
		{
			Travelling();
			settleUntil = a_now + AFTER_TRAVEL;
		}

		[[nodiscard]] int Times() const { return stuckTimes; }
		[[nodiscard]] int GiveUps() const { return giveUps; }

	private:
		std::optional<Clock::time_point> since;
		std::optional<Clock::time_point> lastMove;     // the last stuck move (or give-up): MOVE_SETTLE
		std::optional<Clock::time_point> settleUntil;  // Landed: nothing judged before this
		Point                            anchor;
		int                              moves = 0;
		int                              stuckTimes = 0;
		int                              giveUps = 0;
	};

	inline std::string_view Name(Unstick::Move a_move)
	{
		switch (a_move) {
		case Unstick::Move::kNone:
			return "none";
		case Unstick::Move::kJump:
			return "jump";
		case Unstick::Move::kSidestepLeft:
			return "sidestep left";
		case Unstick::Move::kSidestepRight:
			return "sidestep right";
		case Unstick::Move::kGiveUp:
			return "give up";
		}
		return "?";
	}

	// ---- the engine's path to the leader ----

	// What the engine says of the path the player's package asked for, read each frame the bot drives (FriendBot.cpp,
	// PathStateOf). The movement path arbiter's state (+0x48 of MovementPathManagerArbiter; its interface's readers +1E53D50
	// to +1E53EA0, IDs 2301987 to 2301991, read under its lock): 1 searching (set by +1E54650, ID 2301996), 2 following a
	// path found (+1E54450, ID 2301995, from the search's result +1E54180, ID 2301993: a full path, or a partial one where
	// the request allows it), 3 at its end (+1E54920, ID 2301998), 0 with the request still there: the search failed
	// (+1E54A60, ID 2301999, called with 1 by +1E54180 on a failed search; it tells the listeners, as ForcePathFailure
	// +5F74F0, ID 2205580, does).
	enum class PathState : std::uint8_t
	{
		kNone,       // no request
		kSearching,  // 1
		kFollowing,  // 2
		kDone,       // 3: the end of the path reached (of a partial one too: not the leader)
		kFailed,     // 0 with a request
	};

	// Whether the engine's path to the leader fails, while the bot is driven after them and behind by more than the gap
	// (ShouldMove). The live rig: the host's bot stood on the upper floor of an interior, the leader below, under 48 u in
	// 4 s again and again (24 stucks), the package making no way down. The Travel procedure's own update (+7478E0, ID
	// 2211366) drops a failed request and asks again later, so a failure shows as a moment of kFailed, not a held state:
	// FAILS of them within WINDOW with no path followed in FOLLOWED_LATELY, or kFailed or kDone held for HELD (a partial
	// path's end reached, the leader still far), is a path that fails. Says why, once; Reset after acting on it.
	class PathWatch
	{
	public:
		using Clock = std::chrono::steady_clock;

		static constexpr auto WINDOW = std::chrono::seconds(4);
		static constexpr int  FAILS = 2;
		static constexpr auto FOLLOWED_LATELY = std::chrono::seconds(2);
		static constexpr auto HELD = std::chrono::milliseconds(1500);

		[[nodiscard]] std::optional<std::string> Step(Clock::time_point a_now, PathState a_state, bool a_shouldMove)
		{
			if (!a_shouldMove) {
				Reset();
				return std::nullopt;
			}
			if (a_state == PathState::kSearching || a_state == PathState::kFollowing) {
				sawPath = true;
			}
			if (a_state == PathState::kFollowing) {
				lastFollowing = a_now;
			}
			if (a_state == PathState::kFailed && last != PathState::kFailed) {
				fails.push_back(a_now);
			}
			std::erase_if(fails, [&](Clock::time_point a_at) { return a_now - a_at > WINDOW; });
			if (!sameSince || a_state != last) {
				sameSince = a_now;
				last = a_state;
			}
			if (lastFollowing && a_now - *lastFollowing < FOLLOWED_LATELY) {
				return std::nullopt;
			}
			if (static_cast<int>(fails.size()) >= FAILS) {
				Reset();
				return std::format("the engine's path search failed {} times in {} s", FAILS, WINDOW.count());
			}
			// kDone only after a path was asked for and searched or followed in this watch: the reader of it says true with no
			// arbiter at all (+DC24F0, ID 2234308).
			const bool held = a_state == PathState::kFailed || (a_state == PathState::kDone && sawPath);
			if (held && a_now - *sameSince >= HELD) {
				const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(a_now - *sameSince).count();
				Reset();
				return a_state == PathState::kFailed ? std::format("the engine's path search failed and was not asked again for {} ms", ms) :
				                                       std::format("the engine's path ended {} ms ago with the leader still beyond the gap", ms);
			}
			return std::nullopt;
		}

		void Reset()
		{
			fails.clear();
			lastFollowing.reset();
			sameSince.reset();
			last = PathState::kNone;
			sawPath = false;
		}

	private:
		std::vector<Clock::time_point>   fails;
		std::optional<Clock::time_point> lastFollowing;
		std::optional<Clock::time_point> sameSince;
		PathState                        last = PathState::kNone;
		bool                             sawPath = false;  // kSearching or kFollowing seen since Reset
	};

	inline std::string_view Name(PathState a_state)
	{
		switch (a_state) {
		case PathState::kNone:
			return "none";
		case PathState::kSearching:
			return "searching";
		case PathState::kFollowing:
			return "following";
		case PathState::kDone:
			return "done";
		case PathState::kFailed:
			return "failed";
		}
		return "?";
	}

	// The fallback when the path to the leader fails (PathWatch): the package aimed at the navmesh's nearest point under the
	// leader instead (FriendBot.cpp, NearestNavmeshPoint, the same find a travel's landing uses), only where that point is
	// within POINT_FLAT and POINT_DOWN of them (farther, it is another floor or the other side of a wall), for at most
	// POINT_FOR, or until the bot is within POINT_REACHED of it, or the leader is POINT_LEFT from it; then the leader again.
	inline constexpr float POINT_FLAT = 256.0f;
	inline constexpr float POINT_DOWN = 160.0f;
	inline constexpr float POINT_REACHED = 96.0f;
	inline constexpr float POINT_LEFT = 384.0f;
	inline constexpr auto  POINT_FOR = std::chrono::seconds(15);

	// Whether a point found under the leader is near enough to stand for them: its flat distance and how far it is below.
	inline bool PointStandsFor(float a_flat, float a_below)
	{
		return a_flat <= POINT_FLAT && a_below >= -POINT_FLAT / 4.0f && a_below <= POINT_DOWN;
	}

	// The plan's kFollowHost while the package aims at the point under the leader (FriendBotPlan::Decision::fresh): the
	// routine renewal (every TRAVEL_RENEW) leaves the aim alone, or no aim would outlast 3 s; a fresh one (the follow begun,
	// a new leader), or one with the player not driven, makes the package to the leader again.
	inline bool RenewalKeepsAim(bool a_aiming, bool a_fresh, bool a_driven)
	{
		return a_aiming && a_driven && !a_fresh;
	}

	// Why an aim at the point ends (empty: it goes on).
	inline std::string PointAimEnds(std::chrono::steady_clock::duration a_for, float a_toPoint, float a_leaderFromPoint)
	{
		if (a_toPoint <= POINT_REACHED) {
			return std::format("reached the point under the leader ({:.0f} away)", a_toPoint);
		}
		if (a_leaderFromPoint >= POINT_LEFT) {
			return std::format("the leader left the point ({:.0f} from it)", a_leaderFromPoint);
		}
		if (a_for >= POINT_FOR) {
			return std::format("{} s at the point under the leader", std::chrono::duration_cast<std::chrono::seconds>(POINT_FOR).count());
		}
		return {};
	}

	// ---- assist: the leader's fight ----

	struct AssistCandidate
	{
		std::uint32_t ref = 0;
		float         toUs = 0.0f;
		float         toLeader = 0.0f;
		bool          alive = false;
		bool          hostile = false;        // hostile to our player
		bool          inCombat = false;
		bool          seen = false;           // in our line of sight
		bool          attacksLeader = false;  // its combat target is the leader's stand-in (Actor::currentCombatTarget, +0x380)
		bool          attacksUs = false;      // its combat target is our player
		float         leaderAimOff = -1.0f;   // degrees between the leader's aim and it (-1: not known)
	};

	inline constexpr float ASSIST_RANGE = 3000.0f;
	inline constexpr float AIM_CONE = 8.0f;  // degrees: the leader aims at it

	// What the bot shoots at, when the leader fights: what the leader aims at (their weapon out, within AIM_CONE of their
	// aim, nearest to it), else the nearest to the leader of those attacking them, else the nearest of those attacking us.
	// Nothing otherwise: the bot starts no fight of its own.
	inline std::optional<std::size_t> PickAssistTarget(const std::vector<AssistCandidate>& a_candidates, bool a_leaderAiming)
	{
		const auto ok = [](const AssistCandidate& c) { return c.alive && c.hostile && c.seen && std::min(c.toUs, c.toLeader) <= ASSIST_RANGE; };
		std::optional<std::size_t> best;
		if (a_leaderAiming) {
			for (std::size_t i = 0; i < a_candidates.size(); ++i) {
				const auto& c = a_candidates[i];
				if (ok(c) && (c.inCombat || c.attacksLeader) && c.leaderAimOff >= 0.0f && c.leaderAimOff <= AIM_CONE &&
					(!best || c.leaderAimOff < a_candidates[*best].leaderAimOff)) {
					best = i;
				}
			}
			if (best) {
				return best;
			}
		}
		for (std::size_t i = 0; i < a_candidates.size(); ++i) {
			const auto& c = a_candidates[i];
			if (ok(c) && c.attacksLeader && (!best || c.toLeader < a_candidates[*best].toLeader)) {
				best = i;
			}
		}
		if (best) {
			return best;
		}
		for (std::size_t i = 0; i < a_candidates.size(); ++i) {
			const auto& c = a_candidates[i];
			if (ok(c) && c.attacksUs && (!best || c.toUs < a_candidates[*best].toUs)) {
				best = i;
			}
		}
		return best;
	}

	// Degrees between where someone at a_eye aims (a_heading: the game's heading in radians, clockwise from north (+y);
	// a_pitchUp: degrees up, as PlayerState::pitch) and a_target.
	inline float AimOff(const Point& a_eye, float a_heading, float a_pitchUp, const Point& a_target)
	{
		const float dx = a_target.x - a_eye.x;
		const float dy = a_target.y - a_eye.y;
		const float dz = a_target.z - a_eye.z;
		const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
		if (!(length > 1.0f) || !std::isfinite(a_heading) || !std::isfinite(a_pitchUp)) {
			return -1.0f;
		}
		const float pitch = a_pitchUp * std::numbers::pi_v<float> / 180.0f;
		const float ax = std::sin(a_heading) * std::cos(pitch);
		const float ay = std::cos(a_heading) * std::cos(pitch);
		const float az = std::sin(pitch);
		const float dot = std::clamp((ax * dx + ay * dy + az * dz) / length, -1.0f, 1.0f);
		return std::acos(dot) * 180.0f / std::numbers::pi_v<float>;
	}

	// The trigger in bursts while the aim is on: held ON, let go OFF, again; a semi-automatic weapon fires once a pull, so
	// a trigger held for good fires it once.
	class Burst
	{
	public:
		static constexpr auto ON = std::chrono::milliseconds(600);
		static constexpr auto OFF = std::chrono::milliseconds(350);

		bool Fire(Clock::time_point a_now, bool a_aimed)
		{
			if (!a_aimed) {
				start.reset();
				return false;
			}
			if (!start) {
				start = a_now;
			}
			const auto cycle = (a_now - *start) % (ON + OFF);
			return cycle < ON;
		}

	private:
		std::optional<Clock::time_point> start;
	};

	// ---- patrol: a fixed course walked in a loop ----

	// How the bot goes to a point (the leg that ends there): the pad's push, sprint held, a jump on the way in, or a swim
	// (pushed on through water; the game swims by itself).
	enum class Leg : std::uint8_t
	{
		kWalk,
		kRun,
		kSprint,
		kJump,
		kSwim,
	};

	inline std::string_view Name(Leg a_leg)
	{
		switch (a_leg) {
		case Leg::kWalk:
			return "walk";
		case Leg::kRun:
			return "run";
		case Leg::kSprint:
			return "sprint";
		case Leg::kJump:
			return "jump";
		case Leg::kSwim:
			return "swim";
		}
		return "?";
	}

	inline std::optional<Leg> ParseLeg(std::string_view a_word)
	{
		for (const auto leg : { Leg::kWalk, Leg::kRun, Leg::kSprint, Leg::kJump, Leg::kSwim }) {
			if (Name(leg) == a_word) {
				return leg;
			}
		}
		return std::nullopt;
	}

	struct LegSteer
	{
		float push = 1.0f;          // the left stick's push (the game walks at a small push and runs at a full one)
		float radius = 120.0f;      // arrived within this far (flat)
		bool  sprint = false;       // the pad's sprint button held
		float jumpWithin = -1.0f;   // a jump pressed once this near the point (-1: none)
	};

	inline LegSteer SteerFor(Leg a_leg)
	{
		switch (a_leg) {
		case Leg::kWalk:
			return { 0.4f, 90.0f, false, -1.0f };
		case Leg::kRun:
			return { 1.0f, 120.0f, false, -1.0f };
		case Leg::kSprint:
			return { 1.0f, 160.0f, true, -1.0f };
		case Leg::kJump:
			return { 1.0f, 120.0f, false, 180.0f };
		case Leg::kSwim:
			return { 1.0f, 160.0f, false, -1.0f };
		}
		return {};
	}

	struct PatrolPoint
	{
		Leg   leg = Leg::kWalk;
		Point at;
	};

	struct Course
	{
		std::string              name;
		std::uint32_t            cell = 0;        // an interior cell, or 0
		std::uint32_t            worldspace = 0;  // the worldspace outside, or 0
		std::vector<PatrolPoint> points;
	};

	inline bool CourseName(std::string_view a_name)
	{
		return !a_name.empty() && a_name.size() <= 32 &&
		       std::ranges::all_of(a_name, [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; });
	}

	struct PatrolCommand
	{
		enum class Kind : std::uint8_t
		{
			kStatus,
			kStart,
			kOff,
			kRecord,
			kSave,
			kClear,
			kList,
		};
		Kind        kind = Kind::kStatus;
		std::string name;
		Leg         leg = Leg::kWalk;
	};

	inline std::variant<PatrolCommand, std::string> ParsePatrol(std::string_view a_args)
	{
		const auto    words = Words(a_args);
		const auto    error = [](std::string_view a_what) { return std::format("error: {}; {}", a_what, PATROL_USAGE); };
		PatrolCommand command;
		if (words.empty() || (words.size() == 1 && words[0] == "status")) {
			return command;
		}
		const auto verb = words[0];
		if (verb == "off" || verb == "clear" || verb == "list") {
			if (words.size() != 1) {
				return error("too many words");
			}
			command.kind = verb == "off" ? PatrolCommand::Kind::kOff : verb == "clear" ? PatrolCommand::Kind::kClear : PatrolCommand::Kind::kList;
			return command;
		}
		if (verb == "record") {
			if (words.size() > 2) {
				return error("too many words");
			}
			command.kind = PatrolCommand::Kind::kRecord;
			if (words.size() == 2) {
				const auto leg = ParseLeg(words[1]);
				if (!leg) {
					return error(std::format("'{}' is no leg", words[1]));
				}
				command.leg = *leg;
			}
			return command;
		}
		if (verb == "save") {
			if (words.size() != 2 || !CourseName(words[1])) {
				return error("save takes a name of letters, digits, _ and -, up to 32");
			}
			command.kind = PatrolCommand::Kind::kSave;
			command.name = std::string{ words[1] };
			return command;
		}
		if (words.size() != 1 || !CourseName(verb)) {
			return error(std::format("'{}' is no course name", verb));
		}
		command.kind = PatrolCommand::Kind::kStart;
		command.name = std::string{ verb };
		return command;
	}

	// The course file (F4Multiplayer-patrol.txt next to the plugin's ini): '#' starts a comment; "course <name> cell <hex>
	// world <hex>" starts a course; "<leg> <x> <y> <z>" adds its next point. A line it can't read is skipped and counted.
	struct CourseFile
	{
		std::vector<Course> courses;
		int                 skipped = 0;
	};

	inline std::optional<float> Number(std::string_view a_word)
	{
		float value = 0.0f;
		const auto [end, ec] = std::from_chars(a_word.data(), a_word.data() + a_word.size(), value);
		if (a_word.empty() || ec != std::errc{} || end != a_word.data() + a_word.size() || !std::isfinite(value)) {
			return std::nullopt;
		}
		return value;
	}

	inline std::optional<std::uint32_t> Hex(std::string_view a_word)
	{
		if (a_word.starts_with("0x") || a_word.starts_with("0X")) {
			a_word.remove_prefix(2);
		}
		std::uint32_t value = 0;
		const auto [end, ec] = std::from_chars(a_word.data(), a_word.data() + a_word.size(), value, 16);
		if (a_word.empty() || ec != std::errc{} || end != a_word.data() + a_word.size()) {
			return std::nullopt;
		}
		return value;
	}

	inline CourseFile ParseCourses(std::string_view a_text)
	{
		CourseFile out;
		Course*    current = nullptr;
		while (!a_text.empty()) {
			const auto end = a_text.find('\n');
			auto       line = a_text.substr(0, end);
			a_text = end == std::string_view::npos ? std::string_view{} : a_text.substr(end + 1);
			if (const auto hash = line.find('#'); hash != std::string_view::npos) {
				line = line.substr(0, hash);
			}
			if (!line.empty() && line.back() == '\r') {
				line.remove_suffix(1);
			}
			const auto words = Words(line);
			if (words.empty()) {
				continue;
			}
			if (words[0] == "course") {
				const auto cell = words.size() == 6 && words[2] == "cell" ? Hex(words[3]) : std::nullopt;
				const auto world = words.size() == 6 && words[4] == "world" ? Hex(words[5]) : std::nullopt;
				if (!cell || !world || !CourseName(words[1])) {
					++out.skipped;
					current = nullptr;
					continue;
				}
				std::erase_if(out.courses, [&](const Course& c) { return c.name == words[1]; });  // the later one of a name wins
				out.courses.push_back({ std::string{ words[1] }, *cell, *world, {} });
				current = &out.courses.back();
				continue;
			}
			const auto leg = ParseLeg(words[0]);
			const auto x = words.size() == 4 ? Number(words[1]) : std::nullopt;
			const auto y = words.size() == 4 ? Number(words[2]) : std::nullopt;
			const auto z = words.size() == 4 ? Number(words[3]) : std::nullopt;
			if (!current || !leg || !x || !y || !z) {
				++out.skipped;
				continue;
			}
			current->points.push_back({ *leg, { *x, *y, *z } });
		}
		return out;
	}

	inline std::string WriteCourses(const std::vector<Course>& a_courses)
	{
		std::string out =
			"# F4Multiplayer play-along patrol courses (dev channel only; docs/PLAY-ALONG.md).\n"
			"# Written by the dev commands `patrol record` and `patrol save <name>`; `patrol <name>` walks one in a loop.\n"
			"# course <name> cell <interior cell, hex> world <worldspace, hex>, then one point a line: <walk|run|sprint|jump|swim> <x> <y> <z>\n";
		for (const auto& course : a_courses) {
			out += std::format("\ncourse {} cell {:08X} world {:08X}\n", course.name, course.cell, course.worldspace);
			for (const auto& point : course.points) {
				out += std::format("{} {:.1f} {:.1f} {:.1f}\n", Name(point.leg), point.at.x, point.at.y, point.at.z);
			}
		}
		return out;
	}

	// a_course into a_courses: in place of one of the same name, or added.
	inline void PutCourse(std::vector<Course>& a_courses, Course a_course)
	{
		const auto it = std::ranges::find(a_courses, a_course.name, &Course::name);
		if (it != a_courses.end()) {
			*it = std::move(a_course);
		} else {
			a_courses.push_back(std::move(a_course));
		}
	}

	// A course walked in a loop: each point in turn by its leg, back to the first after the last. A leg that gains no
	// ground (STUCK_GAIN in STUCK_AFTER) is helped by a jump once; stuck again, the point is skipped.
	class PatrolRun
	{
	public:
		enum class Do : std::uint8_t
		{
			kSteer,      // steer toward Target() by its leg (SteerFor)
			kJump,       // steer, and press jump now (the leg's jump, or a stuck one)
			kArrived,    // reached the point (log says which, and how long the leg took); the next is Target() now
			kSkip,       // stuck twice: on to the next point
		};

		struct Out
		{
			Do          what = Do::kSteer;
			std::string log;
		};

		static constexpr auto  STUCK_AFTER = std::chrono::seconds(5);
		static constexpr float STUCK_GAIN = 40.0f;

		PatrolRun(Course a_course, Clock::time_point a_now) :
			course(std::move(a_course)) { Begin(a_now); }

		Out Step(Clock::time_point a_now, const Point& a_us)
		{
			if (course.points.empty()) {
				return {};
			}
			const auto& point = course.points[index];
			const auto  steer = SteerFor(point.leg);
			const float distance = Flat(a_us, point.at);
			if (distance <= steer.radius) {
				const auto seconds = std::chrono::duration<float>(a_now - legStart).count();
				Out out{ Do::kArrived, std::format("patrol {} loop {} point {} of {} ({}) reached in {:.1f} s, {:.0f} off, at ({:.0f},{:.0f},{:.0f})", course.name, loops + 1,
										   index + 1, course.points.size(), Name(point.leg), seconds, distance, a_us.x, a_us.y, a_us.z) };
				Advance(a_now);
				return out;
			}
			if (!best || distance < *best) {
				best = distance;
			}
			Out out;
			if (steer.jumpWithin > 0.0f && !jumped && distance <= steer.jumpWithin) {
				jumped = true;
				out.what = Do::kJump;
			}
			if (a_now >= checkAt) {
				if (*checkBest - *best < STUCK_GAIN) {
					if (stuckJumped) {
						Out skip{ Do::kSkip, std::format("patrol {} loop {} point {} of {} ({}): stuck {:.0f} away, skipped", course.name, loops + 1, index + 1,
												  course.points.size(), Name(point.leg), distance) };
						Advance(a_now);
						return skip;
					}
					stuckJumped = true;
					out = { Do::kJump, std::format("patrol {} point {}: stuck {:.0f} away, a jump", course.name, index + 1, distance) };
				}
				checkBest = best;
				checkAt = a_now + STUCK_AFTER;
			}
			return out;
		}

		[[nodiscard]] const PatrolPoint& Target() const { return course.points[index]; }
		[[nodiscard]] const Course& Of() const { return course; }
		[[nodiscard]] std::size_t Index() const { return index; }
		[[nodiscard]] int Loops() const { return loops; }

	private:
		void Begin(Clock::time_point a_now)
		{
			legStart = a_now;
			best.reset();
			checkBest = std::numeric_limits<float>::max();
			checkAt = a_now + STUCK_AFTER * 2;  // a standing start, and the pad just plugged in
			jumped = false;
			stuckJumped = false;
		}

		void Advance(Clock::time_point a_now)
		{
			if (++index >= course.points.size()) {
				index = 0;
				++loops;
			}
			Begin(a_now);
		}

		Course                    course;
		std::size_t               index = 0;
		int                       loops = 0;
		Clock::time_point         legStart{};
		std::optional<float>      best;
		std::optional<float>      checkBest;
		Clock::time_point         checkAt{};
		bool                      jumped = false;
		bool                      stuckJumped = false;
	};

	// ---- mark: one tagged line in every game's log ----

	inline constexpr std::size_t MAX_NOTE = 120;  // bytes (Protocol::MAX_DEV_MARK_NOTE)

	// A note as the line carries it: printable, one line, no double quote (the line quotes it), cut at a_max bytes on a
	// UTF-8 character's start.
	inline std::string CleanNote(std::string_view a_note, std::size_t a_max = MAX_NOTE)
	{
		std::string out;
		for (const char c : a_note) {
			const auto u = static_cast<unsigned char>(c);
			out += u < 0x20 || u == 0x7F ? ' ' : c == '"' ? '\'' : c;
		}
		while (!out.empty() && out.back() == ' ') {
			out.pop_back();
		}
		while (!out.empty() && out.front() == ' ') {
			out.erase(out.begin());
		}
		if (out.size() > a_max) {
			std::size_t cut = a_max;
			while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) {
				--cut;
			}
			out.resize(cut);
		}
		return out;
	}

	struct MarkFriend
	{
		std::uint32_t        id = 0;
		std::optional<Point> standIn;      // their stand-in, if it is in our world
		std::optional<Point> reported;     // where their last state says they are, if it is our place
		std::uint32_t        cell = 0;     // their last state's place
		std::uint32_t        worldspace = 0;
		bool                 inPowerArmor = false;
	};

	struct MarkFacts
	{
		std::uint32_t                                       number = 0;
		std::uint32_t                                       by = 0;      // the player who marked (0: not in a session)
		bool                                                ours = true;  // this game marked (else it is another's, written here too)
		std::string                                         note;
		std::string                                         time;  // the wall clock, as the line shows it
		Point                                               at;
		std::uint32_t                                       cell = 0;
		std::uint32_t                                       worldspace = 0;
		std::vector<MarkFriend>                             friends;
		std::vector<std::pair<std::uint32_t, std::uint16_t>> stages;  // running quests' current stages
		std::string                                         session;
	};

	// The mark's line: "MARK <n> by player <p> (ours|theirs)" first, so a search for "MARK " finds every one in every log
	// and the number and player pair them up across the three logs.
	inline std::string FormatMark(const MarkFacts& a_mark)
	{
		std::string out = std::format("MARK {} by player {} ({}) note=\"{}\" time={} at=({:.0f},{:.0f},{:.0f}) cell={:08X} world={:08X}", a_mark.number, a_mark.by,
			a_mark.ours ? "ours" : "theirs", a_mark.note, a_mark.time, a_mark.at.x, a_mark.at.y, a_mark.at.z, a_mark.cell, a_mark.worldspace);
		for (const auto& f : a_mark.friends) {
			out += std::format(" | player {}:", f.id);
			if (f.standIn) {
				out += std::format(" standIn=({:.0f},{:.0f},{:.0f}) dist={:.0f}", f.standIn->x, f.standIn->y, f.standIn->z, Distance(*f.standIn, a_mark.at));
			} else {
				out += " standIn=none";
			}
			if (f.reported) {
				out += std::format(" reported=({:.0f},{:.0f},{:.0f})", f.reported->x, f.reported->y, f.reported->z);
				if (f.standIn) {
					out += std::format(" drift={:.0f}", Distance(*f.standIn, *f.reported));
				}
			} else {
				out += std::format(" reported=elsewhere(cell {:08X} world {:08X})", f.cell, f.worldspace);
			}
			if (f.inPowerArmor) {
				out += " pa";
			}
		}
		out += " | quests:";
		if (a_mark.stages.empty()) {
			out += " none";
		}
		for (const auto& [quest, stage] : a_mark.stages) {
			out += std::format(" {:08X}={}", quest, stage);
		}
		out += " | session: ";
		out += a_mark.session;
		return out;
	}
}
