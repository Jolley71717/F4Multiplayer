#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <set>
#include <span>

// Friends' stages whose script starts a job that is shared by its run (RadiantRules: each game would pick its own places
// for it). Sanctuary's 220 (MM01Misc 0005DEE4, Sturges's talk) starts The First Step (MinRecruit00 0011B36E) and sets its
// 50, which hands it out at once. Set in a friend's game as it came, it started a First Step of that game's own, with
// another settlement and other raiders, half a second before the run of the player who had the talk arrived; being handed
// out already, it was kept, and the two players did two different jobs (the rig, 2026-12-31).
//
// So the stage waits (its quest with it, other quests go on: QuestSync's kQuestWaits) for that run. Once it runs here with
// the other game's places, the stage is set: its script's Start does nothing to a quest that runs, and the stage it sets is
// done already or is the run's next. What a stage starts is read from StageTargets, so this holds for every job we share.
//
// A run may never come (that game doesn't share it, it is long over, this game can't start it): the stage is set after
// COMES_WITHIN as it always was, and no other stage waits for that job again until it has run here or the world is another.
// Kept free of the game so it can be tested.
namespace TheirRun
{
	using Clock = std::chrono::steady_clock;

	inline constexpr auto COMES_WITHIN = std::chrono::seconds(10);    // the run's start, told within a second of the stage
	inline constexpr auto STARTS_WITHIN = std::chrono::seconds(60);  // ...heard of: until it runs here

	// A shared job the stage's script starts or sets a stage of, as it stands here.
	struct Job
	{
		std::uint32_t quest = 0;
		bool          running = false;  // it runs here for good (Stands)
		bool          coming = false;   // a friend's run of it has come and is starting here
	};

	// Whether a job that runs here stands, so a stage that starts it has nothing to wait for: it is the run the players share, or our
	// player was given one of their own, which no friend's replaces. One this game only started isn't: Preston's first scene with the
	// player (SF_Min01PrestonIntroTransiti 0006BA3F) starts The First Step long before Sturges hands it out, in each game with its
	// own places, and the friend's run is still to take its place (RadiantRules::Replaces).
	[[nodiscard]] constexpr bool Stands(bool a_runs, bool a_shared, bool a_given, bool a_coming)
	{
		return a_runs && (a_shared || (a_given && !a_coming));
	}

	class Waits
	{
	public:
		// Whether a stage that starts these jobs waits now.
		bool Look(std::span<const Job> a_jobs, Clock::time_point a_now)
		{
			bool waits = false;
			for (const auto& job : a_jobs) {
				if (job.running) {
					since.erase(job.quest);
					without.erase(job.quest);
					continue;
				}
				if (without.contains(job.quest)) {
					continue;
				}
				const auto first = since.try_emplace(job.quest, a_now).first->second;
				if (a_now - first < (job.coming ? Clock::duration{ STARTS_WITHIN } : Clock::duration{ COMES_WITHIN })) {
					waits = true;
				} else {
					since.erase(job.quest);
					without.insert(job.quest);
				}
			}
			return waits;
		}

		void Clear()
		{
			since.clear();
			without.clear();
		}

	private:
		std::map<std::uint32_t, Clock::time_point> since;    // by job: when a stage first waited for its run
		std::set<std::uint32_t>                    without;  // jobs whose run didn't come: waited for once
	};
}
