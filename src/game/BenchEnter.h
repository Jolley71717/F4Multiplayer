#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// Our player's way into a crafting bench (a weapons, armor, cooking or chemistry bench, a power armor station, a robot
// bench), watched from their E to the bench's menu, and what ended it when no menu came (GitHub #816: the player shown
// in third person for a moment, then let go with no menu). Kept free of the game so it can be tested.
//
// The engine's way in, read in 1.11.240's code:
//  - TESFurniture::Activate (+44CA40, ID 2198054). With our player's sit state 0 it calls the player's furniture use
//    (+D5D6B0, ID 2232956), and only when that use took them, PlayerCamera::StartFurnitureMode (+1027C20, ID 2248373): the
//    third person the player sees. The use gives them a package (procedure 6, the bench its place) that walks them to
//    a free marker. With the sit state not 0 (getting in, or in), Activate instead takes them out: SitWaitMenu's exit
//    (+107BDB0, ID 2249504) and the player's vfunc 0xF9. A second activation of the bench while getting in lets them go.
//  - The furniture procedure's step (+D34950, ID 2232356) reads the chosen marker's user (GetMarkerUser +55EA40, ID 2202566,
//    reservations not counted). Another actor on it: the sit state goes back to 0 and the player is let go. Else the
//    marker is set used by them (+55EB70, ID 2202567), the enter idle starts, the state goes to 2 (or 6) and, for the
//    player at a workbench, UIUtils::ShowCraftingMenu (+1086F30, ID 2249718) is called: the menu opens as the idle starts,
//    after the walk, not on the spot.
//  - ShowCraftingMenu reads marker 0's user (reservations not counted). A handle that is not null and not our player's
//    (one naming nothing too) and it returns with no menu, whatever the bench.
// So the menu comes the walk and the idle's start after the E, and the way in ends with no menu if the bench is activated
// again, if another actor is on its marker, or if marker 0 is someone else's. The watch tells which.
namespace BenchEnter
{
	using Clock = std::chrono::steady_clock;

	// How long after the E the menu may take: the walk to the marker and the enter idle's start.
	inline constexpr auto MENU_WAIT = std::chrono::seconds(10);
	// A menu that closes this soon after it opened did not stay: told with what closed it.
	inline constexpr auto QUICK_CLOSE = std::chrono::seconds(2);
	// The sit states kept in a report (a way in goes 0, 1, 2, 3; a few more say a bounce).
	inline constexpr std::size_t MAX_STATES = 12;

	// The engine's sit and sleep states (StandInSeat::SitState): 1 to 3 and 5 to 7 are on the way in or in.
	[[nodiscard]] constexpr bool GettingIn(std::int32_t a_state)
	{
		return (a_state >= 1 && a_state <= 3) || (a_state >= 5 && a_state <= 7);
	}

	// One look at our player and the bench, each frame while watched.
	struct Sample
	{
		std::int32_t  sitState = 0;
		bool          menuOpen = false;    // a crafting menu is up (ExamineMenu, CookingMenu, PowerArmorModMenu, RobotModMenu)
		std::uint32_t otherUser = 0;       // the first of the bench's markers used by an actor not our player (its form ID)
		bool          marker0Other = false;  // marker 0's user is not null and not our player: ShowCraftingMenu opens nothing
		std::uint32_t closedByUs = 0;      // menus the plugin has closed so far (QuestSync's catch-up guard), a running count
	};

	enum class End : std::uint8_t
	{
		kOpened,            // the menu opened and stayed, or was closed by the player
		kClosedByUs,        // the menu opened and the plugin closed it within QUICK_CLOSE
		kClosedQuickly,     // the menu opened and went within QUICK_CLOSE, nothing of the plugin's counted
		kSecondActivation,  // the bench was activated again while our player got in: TESFurniture::Activate let them go
		kMarkerTaken,       // let go with another actor on the bench's marker: the procedure's step dropped the sit
		kMarker0Other,      // in it, no menu: marker 0 is someone else's, and ShowCraftingMenu opened nothing
		kLetGo,             // let go before the menu, none of the above seen
		kNoMenu,            // still in it MENU_WAIT after the E, and no menu
		kNeverIn,           // never started getting in: the engine's use did not take them (its own message says why)
	};

	[[nodiscard]] constexpr std::string_view Name(End a_end)
	{
		switch (a_end) {
		case End::kOpened:
			return "its menu opened";
		case End::kClosedByUs:
			return "its menu opened and the plugin closed it at once (QuestSync's catch-up guard)";
		case End::kClosedQuickly:
			return "its menu opened and closed at once";
		case End::kSecondActivation:
			return "no menu: the bench was activated again while our player got in, and the engine let them go (TESFurniture::Activate +44CA40)";
		case End::kMarkerTaken:
			return "no menu: let go with another actor on the bench's marker (the furniture step +D34950)";
		case End::kMarker0Other:
			return "no menu: in the bench, but its marker 0 is someone else's (UIUtils::ShowCraftingMenu +1086F30 opens nothing)";
		case End::kLetGo:
			return "no menu: let go before it, by nothing the watch saw";
		case End::kNoMenu:
			return "no menu: still in the bench and none came";
		case End::kNeverIn:
			return "never got in (the engine's use refused)";
		}
		return "?";
	}

	// Whether the end is one the player saw go wrong (a warning), not the menu.
	[[nodiscard]] constexpr bool Failed(End a_end)
	{
		return a_end != End::kOpened && a_end != End::kNeverIn;
	}

	struct Report
	{
		End              end = End::kOpened;
		std::uint32_t    bench = 0;
		Clock::duration  took{};            // from the E to the menu (opened) or to the end
		std::string      states;            // the sit states seen, in order: "0 1 2 3"
		std::uint32_t    otherUser = 0;     // the actor last seen on one of its markers, not our player
		bool             marker0Other = false;
		std::uint32_t    activations = 0;   // the bench's activations by our player after the first, while getting in
	};

	// One bench at a time: the last E at a bench starts a new watch. Main thread.
	class Watch
	{
	public:
		// Our player activated a reference. a_bench: it is a crafting bench. a_sitState: their sit state as the activation was
		// sent, before the engine's Activate ran.
		void Activated(std::uint32_t a_ref, bool a_bench, std::int32_t a_sitState, Clock::time_point a_now)
		{
			if (watching && a_ref == bench && (entered || GettingIn(a_sitState))) {
				++activations;  // TESFurniture::Activate's other branch: it takes them out
				return;
			}
			if (!a_bench) {
				return;
			}
			*this = Watch{};
			watching = true;
			bench = a_ref;
			startAt = a_now;
			Note(a_sitState);
		}

		// Each frame while Watching(): a report once the way in has ended.
		std::optional<Report> Look(const Sample& a_sample, Clock::time_point a_now)
		{
			if (!watching) {
				return std::nullopt;
			}
			Note(a_sample.sitState);
			if (a_sample.otherUser) {
				otherUser = a_sample.otherUser;
			}
			if (a_sample.menuOpen && !menuAt) {
				menuAt = a_now;
				closedAtOpen = a_sample.closedByUs;
			}
			if (menuAt) {
				if (!a_sample.menuOpen) {
					if (a_now - *menuAt > QUICK_CLOSE) {
						return Finish(End::kOpened, *menuAt);
					}
					return Finish(a_sample.closedByUs != closedAtOpen ? End::kClosedByUs : End::kClosedQuickly, a_now);
				}
				if (a_now - *menuAt > QUICK_CLOSE) {
					return Finish(End::kOpened, *menuAt);
				}
				return std::nullopt;
			}
			if (GettingIn(a_sample.sitState)) {
				entered = true;
				marker0Other = a_sample.marker0Other;
			} else if (entered) {
				// Let go before the menu: what was seen as it happened.
				if (activations > 0) {
					return Finish(End::kSecondActivation, a_now);
				}
				if (otherUser) {
					return Finish(End::kMarkerTaken, a_now);
				}
				return Finish(End::kLetGo, a_now);
			}
			if (a_now - startAt >= MENU_WAIT) {
				if (!entered) {
					return Finish(End::kNeverIn, a_now);
				}
				return Finish(marker0Other ? End::kMarker0Other : End::kNoMenu, a_now);
			}
			return std::nullopt;
		}

		[[nodiscard]] bool          Watching() const { return watching; }
		[[nodiscard]] std::uint32_t Bench() const { return watching ? bench : 0; }

	private:
		void Note(std::int32_t a_state)
		{
			if (lastState == a_state || count >= MAX_STATES) {
				return;
			}
			lastState = a_state;
			states += (states.empty() ? "" : " ") + std::to_string(a_state);
			++count;
		}

		Report Finish(End a_end, Clock::time_point a_at)
		{
			Report report{ a_end, bench, a_at - startAt, states, otherUser, marker0Other, activations };
			watching = false;
			return report;
		}

		bool                             watching = false;
		std::uint32_t                    bench = 0;
		Clock::time_point                startAt{};
		std::optional<Clock::time_point> menuAt;
		std::uint32_t                    closedAtOpen = 0;
		bool                             entered = false;
		bool                             marker0Other = false;
		std::uint32_t                    otherUser = 0;
		std::uint32_t                    activations = 0;
		std::int32_t                     lastState = -1;
		std::size_t                      count = 0;
		std::string                      states;
	};

	// Whether our player is at a bench as the catch-up guard (CatchUpMenus) counts it: on their way in from an E (the walk
	// before the sit state moves), or in a workbench. A crafting menu then is theirs, however long the walk took.
	[[nodiscard]] constexpr bool AtBench(bool a_watching, std::int32_t a_sitState, bool a_inWorkbench)
	{
		return a_watching || (GettingIn(a_sitState) && a_inWorkbench);
	}
}
