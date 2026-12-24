#pragma once

#include "Protocol.h"
#include "game/UsedIds.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// Pieces a script builds. A mod that builds settlements by itself places and removes pieces from its scripts, linked to the
// workbench as any other, and the workshop's placed and scrapped events never tell of them: a friend saw them only once the
// host's area had loaded again (BuiltWalk), and the ones taken away stayed. So the host's game compares what each loaded
// workbench lists with what it has reported, a few times a minute and a few pieces a frame: new pieces are reported placed,
// gone ones scrapped. It knows no mod: whatever puts a piece on a workbench's list is seen.
//
// A piece is never called gone because the list lacks it (a list can't always be read, and pieces leave memory with their
// cell): each piece we reported is looked at itself. One there but deleted, switched off or no longer the workbench's is
// scrapped; one not in memory is handed to WorkshopAudit, which tells "gone" from "not loaded". Nothing is acted on at one
// look: a script may be halfway, and a piece built by hand has its own event on the way.
//
// Free of the game; the engine (WorkshopSync.cpp's, or a test's stand-in) gives:
//
//   bool Settled(bench)                       the world, and the workbench's cell, are loaded and quiet enough to look
//   std::optional<std::vector<uint32>> List(bench)   the run-time IDs it lists; none if the list can't be read
//   Look Look(id)                             what stands under that ID now
//   void New(id)                              to be reported placed
//   bool Scrapped(const WorkshopItem&, handle)       reported scrapped; false if it couldn't be now
//   void Missing(const WorkshopItem&)         not in memory: for the audit to judge
namespace BenchCompare
{
	using Clock = std::chrono::steady_clock;

	inline constexpr auto        ROUND_EVERY = std::chrono::seconds(15);  // each workbench
	inline constexpr auto        LOOK_AGAIN = std::chrono::seconds(1);    // the second look, before anything is reported
	inline constexpr std::size_t LOOKS_PER_FRAME = 64;
	inline constexpr std::size_t MAX_KNOWN = 20000;  // the server keeps no more built pieces than this
	inline constexpr float       SAME_PLACE = 1.0f;  // game units: a piece made again as its area loads stands where it stood

	enum class Seen : std::uint8_t
	{
		kMissing,  // no reference with that ID in memory
		kBusy,     // held by our player, or not ours to judge now
		kStands,   // a piece our game built (BuiltWalk::Built), on a workbench's list
		kGone,     // a reference that is no such piece: deleted, switched off, unlinked, something else
	};

	struct Look
	{
		Seen          seen = Seen::kMissing;
		std::uint32_t handle = 0;
		std::uint32_t base = 0;
		float         position[3]{};
		bool          loose = false;  // it moves by itself (a turret, a loose item): its place says nothing
	};

	class Compare
	{
	public:
		// We reported it (placed, moved or scrapped), whoever noticed it: an event, the walk, this. Only what our game built.
		void Reported(const Protocol::WorkshopItem& a_item, std::uint32_t a_handle)
		{
			if (a_item.refId == 0 || Protocol::IsShareableRef(a_item.refId)) {
				return;
			}
			if (a_item.op != Protocol::WorkshopOp::kPlaced) {
				Forget(a_item.refId);
			} else if (known.size() < MAX_KNOWN || known.contains(a_item.refId)) {
				known[a_item.refId] = { .item = a_item, .handle = a_handle };
				doubts.erase(a_item.refId);
			}
		}

		// Scrapped, or the audit found it gone.
		void Forget(std::uint32_t a_ref)
		{
			known.erase(a_ref);
			doubts.erase(a_ref);
		}

		[[nodiscard]] bool Knows(std::uint32_t a_ref) const { return known.contains(a_ref); }

		// The cells around us changed: what was under way is dropped, and that workbench has its round afresh.
		void Drop()
		{
			round.clear();
			again.clear();
			doubts.clear();
			if (bench != 0) {
				next.erase(bench);
				bench = 0;
			}
		}

		// A new session, a load.
		void Clear()
		{
			known.clear();
			next.clear();
			idleUntil = {};
			bench = 0;
			Drop();
		}

		// A frame's part: a_benches, the workbenches there are. At most LOOKS_PER_FRAME looks.
		template <class Engine, class Benches>
		void Frame(Engine& a_engine, const Benches& a_benches, Clock::time_point a_now)
		{
			if (bench != 0 && !a_engine.Settled(bench)) {
				Drop();
				return;
			}
			std::size_t looks = 0;
			while (looks < LOOKS_PER_FRAME && !again.empty() && again.front().second <= a_now) {
				const auto id = again.front().first;
				again.pop_front();
				Judge(a_engine, id, a_now);
				++looks;
			}
			while (looks < LOOKS_PER_FRAME && !round.empty()) {
				const auto id = round.front();
				round.pop_front();
				Judge(a_engine, id, a_now);
				++looks;
			}
			if (round.empty() && again.empty() && looks == 0) {
				bench = 0;
				Start(a_engine, a_benches, a_now);
			}
		}

		[[nodiscard]] std::size_t   KnownPieces() const { return known.size(); }
		[[nodiscard]] std::uint32_t Rounds() const { return rounds; }
		[[nodiscard]] std::uint32_t Unread() const { return unread; }
		[[nodiscard]] std::uint32_t Found() const { return found; }
		[[nodiscard]] std::uint32_t Gone() const { return gone; }

	private:
		struct Known
		{
			Protocol::WorkshopItem item;  // as we reported it last
			std::uint32_t          handle = 0;
			bool                   asked = false;  // handed to the audit, not seen since
		};

		enum class Doubt : std::uint8_t
		{
			kNew,
			kGone,
			kOther,  // the ID is another piece's now
		};

		struct Doubted
		{
			Doubt             what;
			std::uint32_t     handle = 0;
			Clock::time_point since;
		};

		template <class Engine, class Benches>
		void Start(Engine& a_engine, const Benches& a_benches, Clock::time_point a_now)
		{
			if (a_now < idleUntil) {
				return;
			}
			// The one whose turn is longest due.
			std::uint32_t     pick = 0;
			Clock::time_point due{};
			for (const std::uint32_t id : a_benches) {
				const auto it = next.find(id);
				const auto at = it != next.end() ? it->second : Clock::time_point{};
				if (at <= a_now && (pick == 0 || at < due) && a_engine.Settled(id)) {
					pick = id;
					due = at;
				}
			}
			if (pick == 0) {
				idleUntil = a_now + LOOK_AGAIN;
				return;
			}
			next[pick] = a_now + ROUND_EVERY;
			++rounds;
			bench = pick;
			std::unordered_set<std::uint32_t> taken;
			if (const auto list = a_engine.List(pick)) {
				for (const auto id : *list) {
					if (taken.insert(id).second) {
						round.push_back(id);
					}
				}
			} else {
				++unread;  // it names nothing new, and says nothing of those we know: they are looked at themselves
			}
			for (const auto& [id, piece] : known) {
				if (piece.item.workshop == pick && taken.insert(id).second) {
					round.push_back(id);
				}
			}
		}

		// The same piece, as far as can be told. Its handle alone doesn't say: a piece made again as its area loads has a new
		// one, and stands where it stood.
		[[nodiscard]] static bool Same(const Known& a_known, const Look& a_look)
		{
			if (a_look.base != a_known.item.base) {
				return false;
			}
			if (a_look.handle == a_known.handle || a_look.loose) {
				return true;
			}
			for (int i = 0; i < 3; ++i) {
				if (!(std::abs(a_look.position[i] - a_known.item.position[i]) <= SAME_PLACE)) {
					return false;
				}
			}
			return true;
		}

		template <class Engine>
		void Judge(Engine& a_engine, std::uint32_t a_id, Clock::time_point a_now)
		{
			const auto look = a_engine.Look(a_id);
			const auto it = known.find(a_id);
			const bool had = it != known.end();
			if (look.seen == Seen::kMissing) {
				doubts.erase(a_id);
				if (had && !std::exchange(it->second.asked, true)) {
					a_engine.Missing(it->second.item);
				}
				return;
			}
			if (had) {
				it->second.asked = false;
			}
			std::optional<Doubt> doubt;
			if (look.seen == Seen::kStands) {
				if (!had) {
					doubt = Doubt::kNew;
				} else if (Same(it->second, look)) {
					it->second.handle = look.handle;
				} else {
					doubt = Doubt::kOther;
				}
			} else if (look.seen == Seen::kGone && had) {
				doubt = Doubt::kGone;
			}
			if (!doubt) {
				doubts.erase(a_id);
				return;
			}
			const auto before = doubts.find(a_id);
			if (before == doubts.end() || before->second.what != *doubt || before->second.handle != look.handle) {
				doubts[a_id] = { *doubt, look.handle, a_now };
				again.emplace_back(a_id, a_now + LOOK_AGAIN);
				return;
			}
			if (a_now - before->second.since < LOOK_AGAIN) {
				return;  // its second look is in line
			}
			doubts.erase(before);
			if (*doubt != Doubt::kNew) {
				auto scrap = it->second.item;
				scrap.op = Protocol::WorkshopOp::kScrapped;
				if (!a_engine.Scrapped(scrap, it->second.handle)) {
					return;  // still known: the next round has it again
				}
				known.erase(a_id);  // (by its ID: the report may have taken it out already)
				++gone;
			}
			if (*doubt != Doubt::kGone) {
				a_engine.New(a_id);
				++found;
			}
		}

		std::unordered_map<std::uint32_t, Known>             known;   // by our reference ID
		std::unordered_map<std::uint32_t, Doubted>           doubts;  // seen once
		std::unordered_map<std::uint32_t, Clock::time_point> next;    // each workbench's next round
		Clock::time_point                                    idleUntil{};  // no workbench was due: asked again then
		std::uint32_t                                        bench = 0;  // whose round this is (0: none)
		std::deque<std::uint32_t>                            round;      // what it still looks at
		std::deque<std::pair<std::uint32_t, Clock::time_point>> again;   // second looks, the first due first
		std::uint32_t                                        rounds = 0, unread = 0, found = 0, gone = 0;  // ever
	};
}
