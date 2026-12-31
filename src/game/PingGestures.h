// Shared with SkyrimCoop, taken from its commit df7404fecb741ff752b7fe3290083ba57cec5ced and changed here since: a tap on a friend's mark (Do::kAnswer), not there yet. A change to a rule goes to both.
#pragma once

#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>

// The ping key by touch, and the arrow by a name: which meaning a tap, a double tap and a hold have, what our own game
// says and shows for each, and when a friend counts as above or below. No game, no protocol and no units of either in
// it, so that both sister projects use the same file: what differs between them is in Rules, distances are metres.
// tests/PingGestureTests.cpp.
namespace PingGestures
{
	using Clock = std::chrono::steady_clock;

	// ---- what a ping means ------------------------------------------------------------------------------------------

	enum class Meaning : std::uint8_t
	{
		kLook = 0,   // look here
		kEnemy = 1,  // enemy here
		kGoing = 2,  // going here
	};

	// A number from another game: one this version does not know is a plain ping.
	[[nodiscard]] constexpr Meaning MeaningOf(std::uint8_t a_number)
	{
		return a_number <= static_cast<std::uint8_t>(Meaning::kGoing) ? static_cast<Meaning>(a_number) : Meaning::kLook;
	}

	// How a ping reads. a_lyingAbout: it is at an item that lies in the world; a container or a body is not one, however
	// much is in it.
	enum class Reading : std::uint8_t
	{
		kLook,
		kLoot,
		kEnemy,
		kGoing,
	};
	[[nodiscard]] constexpr Reading ReadingOf(Meaning a_meaning, bool a_lyingAbout)
	{
		switch (a_meaning) {
		case Meaning::kEnemy:
			return Reading::kEnemy;
		case Meaning::kGoing:
			return Reading::kGoing;
		default:
			return a_lyingAbout ? Reading::kLoot : Reading::kLook;
		}
	}

	// ---- the key ----------------------------------------------------------------------------------------------------

	// What a touch of the key comes to. again: the second tap of a double tap, which turns the first one's ping into its
	// meaning rather than making another.
	struct Touch
	{
		Meaning meaning = Meaning::kLook;
		bool    again = false;
		bool    operator==(const Touch&) const = default;
	};

	// The key's own times. A tap is known on release, a hold once it has lasted HOLD, so neither is said before it is
	// known. The second tap of a double tap counts as it goes down, within AGAIN of the first one's release: nothing else
	// can come of it. More taps in the same quick series do nothing.
	class Key
	{
	public:
		static constexpr auto HOLD = std::chrono::milliseconds{ 400 };
		static constexpr auto AGAIN = std::chrono::milliseconds{ 350 };

		// Down while it is down already: its release was never seen (the window lost the keyboard), so this is a new touch.
		[[nodiscard]] std::optional<Touch> Down(Clock::time_point a_at)
		{
			const bool series = released && a_at - *released <= AGAIN;
			taps = series ? taps + 1 : 1;
			released.reset();
			if (taps == 1) {
				down = a_at;
				return std::nullopt;
			}
			down.reset();
			return taps == 2 ? std::optional{ Touch{ Meaning::kEnemy, true } } : std::nullopt;
		}

		// a_held: how long it was down, where the game's own event says so. It decides then, not our clock: a frame that hangs
		// puts a tap's press and release far apart.
		[[nodiscard]] std::optional<Touch> Up(Clock::time_point a_at, std::optional<Clock::duration> a_held = {})
		{
			if (!a_held || *a_held >= HOLD) {
				if (const auto held = Held(a_at)) {
					return held;  // before a frame could say so
				}
			}
			if (taps == 0) {
				return std::nullopt;  // the end of a hold, or of a touch that was called off
			}
			released = a_at;
			if (!down) {
				return std::nullopt;  // a later tap of a series
			}
			down.reset();
			return Touch{ Meaning::kLook, false };
		}

		// Each time the game says that the key is still down: after a frame that hung, a clock alone would take a tap whose
		// release is not read yet for a hold.
		[[nodiscard]] std::optional<Touch> Held(Clock::time_point a_now)
		{
			if (!down || a_now - *down < HOLD) {
				return std::nullopt;
			}
			Cancel();
			return Touch{ Meaning::kGoing, false };
		}

		// The key is not ours any more (a menu, a loading screen, another window): what it began comes to nothing.
		void Cancel()
		{
			down.reset();
			released.reset();
			taps = 0;
		}

	private:
		std::optional<Clock::time_point> down;      // the first tap of a series, not known yet
		std::optional<Clock::time_point> released;  // the last tap's end
		int                              taps = 0;  // of this series
	};

	// ---- our own ping -----------------------------------------------------------------------------------------------

	// What the two projects have of their own.
	struct Rules
	{
		Clock::duration lifetime{};  // how long a ping is up
		Clock::duration gap{};       // the least time between two of ours: no less than the server passes on for good
	};

	// What a touch asks of the game.
	enum class Do : std::uint8_t
	{
		kNothing,
		kPlace,     // look what the crosshair is on, then say how that went: Placed or Missed
		kChange,    // say the new meaning of the ping that is up; its target and its place stay the first tap's
		kTakeAway,  // say it is gone
		kAnswer,    // say we are on our way to the friend's ping the crosshair is on
	};

	// Our own ping as the others have it. Our screen shows this and nothing else, so it never shows what they did not get.
	class Own
	{
	public:
		explicit constexpr Own(Rules a_rules) : rules(a_rules) {}

		// a_on: the crosshair is on our own ping's mark. a_wordsGo: the server passes on what a ping means and that it is
		// gone. One of an older version doesn't: then every ping is a plain one, on our screen too. a_onFriends: it is on the
		// mark of a friend's ping. A tap there answers it and places nothing, but our own mark comes first; a second tap or a
		// hold pings there as anywhere.
		[[nodiscard]] Do Touched(const Touch& a_touch, Clock::time_point a_now, bool a_on, bool a_wordsGo, bool a_onFriends = false)
		{
			const auto meaning = a_wordsGo ? a_touch.meaning : Meaning::kLook;
			if (a_touch.again) {
				if (looking) {
					looking = meaning;  // the first tap's look is still under way: its ping is one of this meaning from the start
					return Do::kNothing;
				}
				if (fresh && Up(a_now)) {
					fresh = false;
					if (!a_wordsGo) {
						return Do::kNothing;
					}
					up->meaning = meaning;
					return Do::kChange;
				}
				// The first tap made no ping (too soon, nothing there, or it took one away): this one does, if it may.
			} else if (a_touch.meaning == Meaning::kLook && a_on && a_wordsGo && Up(a_now)) {
				up.reset();
				fresh = false;
				return Do::kTakeAway;
			} else if (a_touch.meaning == Meaning::kLook && a_onFriends && a_wordsGo) {
				fresh = false;  // a second tap makes a ping of its own, and changes none from before
				return Do::kAnswer;
			}
			if (!a_touch.again) {
				fresh = false;  // whatever becomes of this touch, the ping before it is not its own
			}
			if (looking || (last && a_now - *last < rules.gap)) {
				return Do::kNothing;
			}
			looking = meaning;
			return Do::kPlace;
		}

		// The look found something, and its ping is said: with which meaning.
		[[nodiscard]] Meaning Placed(Clock::time_point a_now)
		{
			const auto meaning = looking.value_or(Meaning::kLook);
			looking.reset();
			last = a_now;
			up = { a_now + rules.lifetime, meaning };
			fresh = meaning == Meaning::kLook;
			return meaning;
		}
		void Missed() { looking.reset(); }

		[[nodiscard]] bool                   Looking() const { return looking.has_value(); }
		[[nodiscard]] bool                   Up(Clock::time_point a_now) const { return up && a_now < up->until; }
		[[nodiscard]] std::optional<Meaning> Shown(Clock::time_point a_now) const { return Up(a_now) ? std::optional{ up->meaning } : std::nullopt; }
		void                                 Reset() { *this = Own{ rules }; }

	private:
		struct Ping
		{
			Clock::time_point until{};
			Meaning           meaning = Meaning::kLook;
		};

		Rules                            rules;
		std::optional<Meaning>           looking;        // a look is under way, for a ping of this meaning
		std::optional<Ping>              up;             // the last one the others got
		std::optional<Clock::time_point> last;           // when that was, also once it is taken away
		bool                             fresh = false;  // it is the last tap's, and a second tap may still change it
	};

	// ---- above or below ---------------------------------------------------------------------------------------------

	enum class Level : std::uint8_t
	{
		kSame,
		kAbove,
		kBelow,
	};

	inline constexpr float LEVEL_ON = 2.5f;    // metres up or down: another floor, not a step
	inline constexpr float LEVEL_OFF = 1.75f;  // and no arrow again under this, so that it does not flicker between

	// Whether a friend is above or below us. a_was: what it said last. a_metres: how much higher than ours their feet are;
	// none in another interior or world, where heights have nothing to do with each other.
	[[nodiscard]] inline Level LevelOf(Level a_was, std::optional<float> a_metres)
	{
		if (!a_metres || !std::isfinite(*a_metres)) {
			return Level::kSame;
		}
		const float up = *a_metres;
		if (up >= LEVEL_ON || (a_was == Level::kAbove && up >= LEVEL_OFF)) {
			return Level::kAbove;
		}
		if (up <= -LEVEL_ON || (a_was == Level::kBelow && up <= -LEVEL_OFF)) {
			return Level::kBelow;
		}
		return Level::kSame;
	}
}
