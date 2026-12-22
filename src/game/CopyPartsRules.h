#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

// The parts a piece's own script places at it, on a copy of another player's piece: an elevator's buttons.
//
// DLC05WorkshopElevatorScript places its buttons (PlaceButtons, once: buttonsPlaced) in OnCellAttach and in
// OnWorkshopObjectPlaced, and blocks its car's own activation there. A copy got neither event. The engine sends OnCellAttach
// for the references a cell holds as the cell attaches (the attach job +4C7940, ID 2200231, over the cell's list, each through
// +4DAFB0, ID 2200448, to TESCellAttachDetachEvent, +52BD50), and a copy is made in a cell that is attached already.
// OnWorkshopObjectPlaced is the workshop's word that our player built it, and places nav cuts too, so no copy is told that.
//
// So a copy whose script waits for that event is given it here once its 3D is in (PlaceAtNode reads the 3D's nodes), if the
// script hasn't had it. What it placed is the copy's own and goes with it: the script would only delete the buttons on the
// scrap's event, which no copy is sent. SetLinkedRef (+5648D0, ID 2202684) makes both ends persistent, and a persistent
// reference stays in the save when it is deleted, so the links are undone first (the engine's DemoteReference, +3383F0).
// The buttons at the floors aren't attached to the car, so a copy that is moved has its script move them.
//
// Kept free of the game (CopyParts.h is its side) so it can be tested.
namespace CopyParts
{
	using Clock = std::chrono::steady_clock;

	// A script that places such parts, or one extending it.
	inline constexpr const char* SCRIPT = "DLC05:DLC05WorkshopElevatorScript";
	inline constexpr const char* PLACED = "buttonsPlaced";     // its variable: they are placed (set as the placing starts)
	inline constexpr const char* ATTACH = "OnCellAttach";      // places them if they aren't, and blocks the car's activation
	inline constexpr const char* MOVED = "SetCallButtonsOff";  // (false): puts those not on the car back at their nodes

	constexpr auto LOOK_EVERY = std::chrono::milliseconds(250);
	// A placing the VM hasn't finished (or said it dropped) after this long is taken as over: a copy waits for it no longer.
	constexpr auto PLACING_AT_MOST = std::chrono::seconds(15);

	struct Facts
	{
		bool here = false;    // the copy is in memory, neither deleted nor disabled
		bool has3D = false;
		bool bound = false;   // the script's object is bound to it
		bool placed = false;  // it has placed its parts (a save's copy, a cell attached since)
	};

	// The copies whose script is to be given the event, and those whose script is at it. The VM says it has run on a thread of
	// its own.
	class Book
	{
	public:
		// A copy whose base carries the script, made or found.
		void Note(std::uint32_t a_copy)
		{
			std::scoped_lock l{ lock };
			if (a_copy != 0) {
				waiting.try_emplace(a_copy);
			}
		}

		// The copy is kept no more. One whose script is placing parts now is still waited for (Placing).
		void Forget(std::uint32_t a_copy)
		{
			std::scoped_lock l{ lock };
			if (const auto it = waiting.find(a_copy); it != waiting.end() && it->second.token == 0) {
				waiting.erase(it);
			}
		}

		void ForgetAll()
		{
			std::scoped_lock l{ lock };
			std::erase_if(waiting, [](const auto& a_entry) { return a_entry.second.token == 0; });
		}

		// Another world: no script of this one runs on.
		void Clear()
		{
			std::scoped_lock l{ lock };
			waiting.clear();
		}

		// The VM ran the call a_token of a_copy, or dropped it.
		void Ran(std::uint32_t a_copy, std::uint32_t a_token)
		{
			std::scoped_lock l{ lock };
			if (const auto it = waiting.find(a_copy); it != waiting.end() && it->second.token == a_token) {
				waiting.erase(it);
			}
		}

		// Whether the copy's script is placing parts now: a copy deleted meanwhile would leave those it places after.
		[[nodiscard]] bool Placing(std::uint32_t a_copy, Clock::time_point a_now) const
		{
			std::scoped_lock l{ lock };
			const auto       it = waiting.find(a_copy);
			return it != waiting.end() && it->second.token != 0 && a_now - it->second.at < PLACING_AT_MOST;
		}

		[[nodiscard]] std::size_t Waiting() const
		{
			std::scoped_lock l{ lock };
			return waiting.size();
		}

		// Gives the event to the copies that are ready for it. a_engine:
		//   Facts Of(std::uint32_t copy)
		//   bool  Give(std::uint32_t copy, std::uint32_t token)   queued: Ran(copy, token) is called once it has run
		// Returns how many were given it.
		template <class Engine>
		std::size_t Look(Engine& a_engine, Clock::time_point a_now)
		{
			std::vector<std::uint32_t> ready;
			{
				std::scoped_lock l{ lock };
				if (a_now < nextLook) {
					return 0;
				}
				nextLook = a_now + LOOK_EVERY;
				std::erase_if(waiting, [&](const auto& a_entry) { return a_entry.second.token != 0 && a_now - a_entry.second.at >= PLACING_AT_MOST; });
				for (const auto& [copy, entry] : waiting) {
					if (entry.token == 0) {
						ready.push_back(copy);
					}
				}
			}
			std::size_t given = 0;
			for (const auto copy : ready) {
				const Facts facts = a_engine.Of(copy);
				if (!facts.here || !facts.has3D || !facts.bound) {
					continue;
				}
				if (facts.placed) {
					Forget(copy);
					continue;
				}
				std::uint32_t token = 0;
				{
					std::scoped_lock l{ lock };
					token = ++tokens != 0 ? tokens : ++tokens;
					waiting[copy] = { token, a_now };  // before the call: the VM may be done with it at once
				}
				if (a_engine.Give(copy, token)) {
					++given;
				} else {
					std::scoped_lock l{ lock };
					waiting[copy] = {};  // asked again at the next look
				}
			}
			return given;
		}

	private:
		struct Entry
		{
			std::uint32_t     token = 0;  // 0: not given yet
			Clock::time_point at{};
		};

		mutable std::mutex             lock;
		std::map<std::uint32_t, Entry> waiting;
		std::uint32_t                  tokens = 0;
		Clock::time_point              nextLook{};
	};

	// The copies whose builder's game says they have power, with the piece's key (its builder, their reference), as the main
	// thread last said: a press on one's part goes to that game. The engine activates what the player presses on another thread
	// than the main one (a console's activate comes on the main one), and what the press does must be settled there and then,
	// so the press is judged by this and never by the main thread's own lists.
	class Pressable
	{
	public:
		using Key = std::pair<std::uint32_t, std::uint32_t>;

		// Main thread, now and then (Due): all of them.
		void Publish(std::unordered_map<std::uint32_t, Key> a_copies)
		{
			std::scoped_lock l{ lock };
			copies.swap(a_copies);
		}

		[[nodiscard]] bool Due(Clock::time_point a_now)
		{
			if (a_now < next) {
				return false;
			}
			next = a_now + LOOK_EVERY;
			return true;
		}

		// Any thread.
		[[nodiscard]] std::optional<Key> Of(std::uint32_t a_copy) const
		{
			std::scoped_lock l{ lock };
			const auto       it = copies.find(a_copy);
			return it == copies.end() ? std::nullopt : std::optional{ it->second };
		}

		void Forget(std::uint32_t a_copy)
		{
			std::scoped_lock l{ lock };
			copies.erase(a_copy);
		}

	private:
		mutable std::mutex                     lock;
		std::unordered_map<std::uint32_t, Key> copies;
		Clock::time_point                      next{};
	};

	// Our player pressed a_part, on whatever thread the engine activates. Whether the press is taken from the copy's scripts and
	// asked of the builder's game, told to a_engine once if so. a_engine:
	//   std::uint32_t PieceOf(Ref&)                         the piece whose script placed it (0: no part)
	//   bool          Shared(Ref&)                          its press acts on the machine alone
	//   void          Ask(Ref&, std::uint32_t copy, Key)    the main thread sends it
	template <class Engine, class Ref>
	bool TakePress(Engine& a_engine, const Pressable& a_pressable, Ref& a_part)
	{
		const auto copy = a_engine.PieceOf(a_part);
		const auto key = copy != 0 ? a_pressable.Of(copy) : std::nullopt;
		if (!key || !a_engine.Shared(a_part)) {
			return false;
		}
		a_engine.Ask(a_part, copy, *key);
		return true;
	}

	// Takes a copy's parts away before the copy is deleted. a_engine:
	//   std::vector<Part> Of(Ref&)     its parts
	//   void Unlink(Ref&, Part&)       the links between them, both ways
	//   void Bury(Part&)               the part deleted, out of saves
	// All links go first, so no part is still persistent through another's as it is deleted. Returns how many went.
	template <class Engine, class Ref>
	std::size_t TakeAway(Engine& a_engine, Ref& a_copy)
	{
		auto parts = a_engine.Of(a_copy);
		for (auto& part : parts) {
			a_engine.Unlink(a_copy, part);
		}
		for (auto& part : parts) {
			a_engine.Bury(part);
		}
		return parts.size();
	}
}
