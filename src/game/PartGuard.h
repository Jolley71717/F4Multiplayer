#pragma once

#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "Protocol.h"

// Our work of a frame is a list of parts (Session::Frame, RunFrame in main.cpp), and each runs under a guard of its own:
// one that throws is logged by its name and the parts after it still run. Before, one catch around the whole frame
// left out everything after the part that failed, every frame for as long as it failed.
// A guard catches C++ exceptions only. An access violation still ends the game (CrashWatch writes it down).
// Pure rules, unit-tested (tests/PartGuardTests.cpp).
namespace PartGuard
{
	using Clock = std::chrono::steady_clock;

	constexpr auto          SAY_EVERY = std::chrono::seconds(60);  // the same part's failures are logged this often at most
	constexpr auto          GIVE_UP_AFTER = std::chrono::seconds(5);  // failing every time for this long: it won't mend itself
	constexpr std::uint32_t GIVE_UP_TIMES = 20;                       // ...and this often, so one slow frame doesn't count as 5 s

	struct Verdict
	{
		bool say = false;     // log this failure
		bool giveUp = false;  // the part has failed every time for GIVE_UP_AFTER; said again after each further GIVE_UP_AFTER

		bool operator==(const Verdict&) const = default;
	};

	// One part's failures.
	class Watch
	{
	public:
		Verdict Failed(Clock::time_point a_now)
		{
			++failures;
			if (streak++ == 0) {
				since = a_now;
			}
			Verdict out;
			if (!said || a_now - *said >= SAY_EVERY) {
				said = a_now;
				out.say = true;
			}
			if (streak >= GIVE_UP_TIMES && a_now - since >= GIVE_UP_AFTER) {
				streak = 0;  // counted afresh: what giving up asked for may not have worked
				out.giveUp = true;
			}
			return out;
		}

		void Worked() { streak = 0; }

		std::uint32_t Failures() const { return failures; }

	private:
		std::uint32_t                    failures = 0;  // this run of the game
		std::uint32_t                    streak = 0;    // in a row
		Clock::time_point                since{};       // the first of them
		std::optional<Clock::time_point> said;
	};

	// What was thrown, for the log. Called inside a catch.
	inline std::string What()
	{
		try {
			throw;
		} catch (const std::filesystem::filesystem_error& e) {
			return "a file error: " + e.code().message();  // (its own text holds the whole path, with the Windows user in it)
		} catch (const std::exception& e) {
			return e.what();
		} catch (...) {
			return "an unknown exception";
		}
	}

	// Runs a_work. a_say(what, failures) logs one that threw, when it is due. True: give up on it (Verdict::giveUp).
	template <class Work, class Say>
	bool Run(Watch& a_watch, Clock::time_point a_now, Work&& a_work, Say&& a_say)
	{
		try {
			std::forward<Work>(a_work)();
		} catch (...) {
			const auto verdict = a_watch.Failed(a_now);
			if (verdict.say) {
				a_say(What(), a_watch.Failures());
			}
			return verdict.giveUp;
		}
		a_watch.Worked();
		return false;
	}

	// What losing one message of a type asks for. Joining again sends the session's whole world, so it helps only where that
	// holds what was lost.
	enum class Loss
	{
		kNothing,    // of the moment, or said again: only logged
		kJoinAgain,  // stays wrong until the next join: joined again once a session, and gone on without if that didn't help
		kMustHave,   // the rules, the numbering, or who holds which items: without it the session is left
	};

	constexpr Loss LossOf(Protocol::MessageType a_type)
	{
		using enum Protocol::MessageType;
		switch (a_type) {
		case kPluginTable:
		case kWelcome:
		case kSessionRules:
		case kRollLives:
		case kSessionWorld:
		case kWorldState:
		case kContainerChanged:
		case kRefPickedUp:
		case kStorageOwners:
		case kStorageAccess:
		case kStorageEarlier:
		case kStorageContents:
		case kStorageCaughtUp:
		case kStashRefused:  // (what no answer came for goes back to the stash with the next totals: PileStash::NeverNumbered)
		case kPileMarks:
		case kPileTotals:
		case kGearTable:
		case kDropPlaced:
		case kDropGone:
		case kDropList:
			return Loss::kMustHave;
		// Said once, and all of it told to a joiner. Not worth the session: one piece of a mod's that can't be placed here would
		// otherwise shut its player out for good.
		case kQuestStage:
		case kActorDied:
		case kActorOwners:
		case kSpawned:
		case kWorkshopItem:
		case kWorkshopItems:
		case kTakenPieces:
			return Loss::kJoinAgain;
		// Left out though said once: kQuestDone (a joiner isn't told it; the quest's stages are) and kQuestReward (given in part
		// before it failed, it would be given again; the server sends one not had at the next join anyway).
		default:
			return Loss::kNothing;
		}
	}

	// The same for a message a player's game sent the server (Server::Run): the server closes that player's connection, their
	// game joins again by itself, says afresh what it has, and is given the session's world.
	constexpr Loss ServerLossOf(Protocol::MessageType a_type)
	{
		using enum Protocol::MessageType;
		switch (a_type) {
		case kHello:
		case kRequestWorldState:
		case kWorldOrigin:
		case kReportContainer:
		case kReportMachineMoves:
		case kReportPickup:
		case kReportStorage:
		case kReportStorageShort:
		case kReportOthersTook:
		case kStorageSettle:
		case kReleaseStorage:
		case kReportPileDone:
		case kReportStash:
		case kNameGear:
		case kReportDrop:
		case kReportTrade:
		case kClaimDrop:
		case kDropRecord:
		case kLendFrame:
		case kBorrowFrame:
		case kReturnFrame:
			return Loss::kMustHave;
		case kReportQuestStage:
		case kReportRadiantStart:
		case kReportRadiantStage:
		case kReportQuestReward:
		case kReportStoryPlan:
		case kReportDeath:
		case kReportSpawn:
		case kClaimActors:
		case kReleaseActors:
		case kReportWorkshopItem:
		case kReportWorkshopGone:
		case kReportWorkshopRequest:
		case kReportWorkshopAnswer:
		case kReportTakenPieces:
			return Loss::kJoinAgain;
		default:
			return Loss::kNothing;
		}
	}

	// How often the server let one player go for a loss, so their game joined again. What fails at every join would go on for ever.
	class LetGo
	{
	public:
		static constexpr int  MOST = 3;
		static constexpr auto WITHIN = std::chrono::minutes(2);

		// They are to be let go once more. True: it didn't help MOST times WITHIN, and they are refused (and counted afresh).
		bool TooOften(Clock::time_point a_now)
		{
			if (times == 0 || a_now - since >= WITHIN) {
				since = a_now;
				times = 0;
			}
			if (times >= MOST) {
				times = 0;
				return true;
			}
			++times;
			return false;
		}

	private:
		Clock::time_point since{};
		int               times = 0;
	};

	enum class Remedy
	{
		kNone,
		kJoinAgain,
		kLeave,
	};

	// What to do about the messages that failed in one session.
	class Losses
	{
	public:
		static constexpr auto HELPED_AFTER = std::chrono::minutes(2);  // none lost for this long after joining again: it helped

		Remedy Lost(Loss a_loss, Clock::time_point a_now)
		{
			if (a_loss == Loss::kNothing) {
				return Remedy::kNone;
			}
			if (a_loss == Loss::kJoinAgain) {
				return std::exchange(joinedAgain, true) ? Remedy::kNone : Remedy::kJoinAgain;
			}
			const bool helped = !last || a_now - *last >= HELPED_AFTER;
			last = a_now;  // (these alone: a piece that fails again and again must not make the first of these leave)
			joinedAgain = true;
			return helped ? Remedy::kJoinAgain : Remedy::kLeave;
		}

		void NewSession() { *this = {}; }

	private:
		std::optional<Clock::time_point> last;  // of kMustHave
		bool                             joinedAgain = false;
	};
}
