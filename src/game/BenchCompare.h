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
// cell): each piece we reported is looked at itself. Nothing is acted on at one look: a script may be halfway, and a piece
// built by hand has its own event on the way.
//
// A scrap empties a container for every game, and gifts in it fall loose. So one piece too many at a friend's is nothing, and
// one wrongly called gone may be somebody's gear, or the house our player just built. Which rule a piece has goes by who
// placed it (Origin):
//   - our player, by hand: its scrap has an event of its own, so the look over the list adds nothing but what no event tells.
//     It is gone only once the engine's own flag says deleted, at two looks. Switched off, unlinked, an object we don't know,
//     another base, its ID in our books of friends' copies and drops, not in memory: whatever we read, or fail to read, it
//     stays, and that is said once. Stands another object under its ID, that is told placed in its stead, never a scrap;
//   - somebody, before the session (the walk told of it: Walked): the same, but not in memory is the audit's to judge;
//   - a script (a look found it): as below.
// What a script placed:
//   - deleted, or another reference under its ID: scrapped after a second look. That it was seen deleted is forgotten as the
//     cells around us change: a piece made again with its area has a new handle too, and would pass for another. A container
//     whose object alone changed (its handle did not) is the same reference: it stays. So does any piece our books call a
//     copy while it has the handle we reported it with;
//   - switched off or unlinked (a script may be in the middle of a rebuild): scrapped once seen so for OFF_FOR, and
//     still so as the round ends. A container never: it stays reported until it is deleted;
//   - not in memory: handed to WorkshopAudit, which tells "gone" from "not loaded". A container isn't, unless it was seen deleted: it stays reported;
//   - the same object under its ID in another place: a move, never a scrap, unless the old one was seen deleted before;
//   - more than half of a settlement's pieces switched off or unlinked at once (BRAKE_FROM or more, those that stay counted): something else is
//     going on, and none is scrapped that round.
//
// Free of the game; the engine (WorkshopSync.cpp's, or a test's stand-in) gives:
//
//   bool Settled(bench)                       the world, and the workbench's cell, are loaded and quiet enough to look
//   std::optional<std::vector<uint32>> List(bench)   the run-time IDs it lists; none if the list can't be read
//   Look Look(id)                             what stands under that ID now
//   void New(id)                              to be reported placed
//   bool Moved(id)                            reported placed again, where it stands; false if it couldn't be now
//   bool Container(const WorkshopItem&)       whether players keep things in it
//   void Stays(const WorkshopItem&, handle)   it reads as gone in a way that isn't enough for it, and stays reported (once each)
//   void Braked(bench, off, of)               ... (once, until a round isn't)
//   bool Scrapped(const WorkshopItem&, handle)       reported scrapped; false if it couldn't be now
//   void Missing(const WorkshopItem&)         not in memory: for the audit to judge
namespace BenchCompare
{
	using Clock = std::chrono::steady_clock;

	inline constexpr auto        ROUND_EVERY = std::chrono::seconds(15);  // each workbench
	inline constexpr auto        LOOK_AGAIN = std::chrono::seconds(1);    // the second look, before anything is reported
	inline constexpr auto        OFF_FOR = std::chrono::seconds(10);      // switched off or unlinked this long (WorkshopAudit::CONFIRM)
	inline constexpr std::size_t BRAKE_FROM = 10;                         // fewer pieces than this off at once are never too many
	inline constexpr std::size_t LOOKS_PER_FRAME = 64;
	inline constexpr std::size_t MAX_KNOWN = 20000;  // the server keeps no more built pieces than this
	inline constexpr float       SAME_PLACE = 1.0f;  // game units: a piece made again as its area loads stands where it stood

	enum class Seen : std::uint8_t
	{
		kMissing,  // no reference with that ID in memory
		kBusy,     // held by our player, on its way out of memory with its cell, or it can't be told now
		kStands,   // a piece our game built (BuiltWalk::Built), linked to a workbench
		kOff,      // there, but switched off or linked to no workbench
		kDeleted,  // deleted, or no piece of ours at all (a copy of a friend's)
	};

	struct Look
	{
		Seen          seen = Seen::kMissing;
		std::uint32_t handle = 0;
		std::uint32_t base = 0;
		float         position[3]{};
		bool          loose = false;  // it moves by itself (a turret, a loose item): its place says nothing
		bool          deleted = false;  // by the engine's own flag; kDeleted without it is our books' word (a copy of a friend's piece or drop)
	};

	class Compare
	{
		enum class Origin : std::uint8_t
		{
			kHand,    // our player's: the workshop's own event told of it
			kWalk,    // built before the session: the walk did
			kScript,  // a look at the workbench's list did
		};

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
				// The same reference, moved, is whose it was. One neither a look nor the walk offered had its own event: by hand.
				const auto before = known.find(a_item.refId);
				const auto offer = offered.find(a_item.refId);
				const auto origin = offer != offered.end() && offer->second.first == a_handle         ? offer->second.second :
				                    before != known.end() && before->second.handle == a_handle ? before->second.origin :
				                                                                                 Origin::kHand;
				known[a_item.refId] = { .item = a_item, .handle = a_handle, .origin = origin };
				offered.erase(a_item.refId);
				doubts.erase(a_item.refId);
			}
		}

		// The walk over what was built before the session reports it next: by hand or by a script, nobody knows.
		void Walked(std::uint32_t a_ref, std::uint32_t a_handle) { offered[a_ref] = { a_handle, Origin::kWalk }; }

		// What WorkshopAudit is to think of a piece the engine hasn't deleted, whatever else it reads there (a_handle: what stands
		// under the ID, 0 if nothing is in memory). It judges by the same signs, over the same ten seconds.
		enum class Keep : std::uint8_t
		{
			kNo,      // nothing we reported since the load: the audit's own look counts
			kStands,  // the piece we reported
			kUnseen,  // our player placed it, and it isn't in memory: never gone for that
		};
		[[nodiscard]] Keep Keeps(std::uint32_t a_ref, std::uint32_t a_handle) const
		{
			const auto it = known.find(a_ref);
			if (it == known.end() || it->second.deleted || it->second.wasDeleted) {
				return Keep::kNo;
			}
			const auto& piece = it->second;
			if (a_handle != 0) {
				return piece.origin == Origin::kHand || piece.handle == a_handle ? Keep::kStands : Keep::kNo;
			}
			return piece.origin == Origin::kHand ? Keep::kUnseen : Keep::kNo;
		}

		// Scrapped, or the audit found it gone.
		void Forget(std::uint32_t a_ref)
		{
			known.erase(a_ref);
			offered.erase(a_ref);
			doubts.erase(a_ref);
		}

		// Everything we reported at the workbench, however it was built, is out of the session (SettlementRunners): not looked
		// after any more, or a move of one would tell the others of it again.
		void ForgetAt(std::uint32_t a_bench)
		{
			std::vector<std::uint32_t> there;
			for (const auto& [id, piece] : known) {
				if (piece.item.workshop == a_bench) {
					there.push_back(id);
				}
			}
			for (const auto id : there) {
				Forget(id);
			}
			if (bench == a_bench) {
				Drop();  // its round holds them still
			}
		}

		[[nodiscard]] bool Knows(std::uint32_t a_ref) const { return known.contains(a_ref); }

		// The workbench we reported that very piece at (0: none we know). For a piece that stands though its link to the
		// workbench is gone (issue 1458): the same reference, by its handle and base, never another that has the ID now.
		[[nodiscard]] std::uint32_t BenchTold(std::uint32_t a_ref, std::uint32_t a_handle, std::uint32_t a_base) const
		{
			const auto it = known.find(a_ref);
			if (it == known.end() || it->second.deleted || it->second.wasDeleted || a_handle == 0 || a_base == 0 || it->second.handle != a_handle || it->second.item.base != a_base) {
				return 0;
			}
			return it->second.item.workshop;
		}

		// The cells around us changed: what was under way is dropped, and that workbench has its round afresh. So is what was
		// seen of a deletion: a piece that comes back with its area has a new handle, and is no other piece for that.
		void Drop()
		{
			for (auto& [id, piece] : known) {
				if (std::exchange(piece.deleted, false)) {
					piece.wasDeleted = true;
				}
			}
			round.clear();
			again.clear();
			againOff.clear();
			off.clear();
			staysOff = 0;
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
			offered.clear();
			next.clear();
			braked.clear();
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
			for (auto* line : { &again, &againOff }) {
				while (looks < LOOKS_PER_FRAME && !line->empty() && line->front().second <= a_now) {
					const auto id = line->front().first;
					line->pop_front();
					Judge(a_engine, id, a_now);
					++looks;
				}
			}
			while (looks < LOOKS_PER_FRAME && !round.empty()) {
				const auto id = round.front();
				round.pop_front();
				Judge(a_engine, id, a_now);
				++looks;
			}
			if (looks > 0 || !again.empty() || !againOff.empty()) {
				return;
			}
			if (bench != 0 && !TakeOff(a_engine)) {
				return;  // the rest next frame
			}
			bench = 0;
			Start(a_engine, a_benches, a_now);
		}

		[[nodiscard]] std::size_t   KnownPieces() const { return known.size(); }
		[[nodiscard]] std::uint32_t Rounds() const { return rounds; }
		[[nodiscard]] std::uint32_t Unread() const { return unread; }
		[[nodiscard]] std::uint32_t Found() const { return found; }
		[[nodiscard]] std::uint32_t Gone() const { return gone; }
		[[nodiscard]] std::uint32_t MovedPieces() const { return moved; }
		[[nodiscard]] std::size_t   BrakedBenches() const { return braked.size(); }

	private:
		struct Known
		{
			Protocol::WorkshopItem item;  // as we reported it last
			std::uint32_t          handle = 0;
			bool                   asked = false;    // handed to the audit, not seen since
			bool                   deleted = false;  // seen deleted: what stands under the ID next is another
			bool                   wasDeleted = false;  // ... before the cells around us changed: if it isn't in memory now, the audit may judge it
			bool                   said = false;     // it stays, and that was said (Engine::Stays)
			Origin                 origin = Origin::kHand;
		};

		enum class Doubt : std::uint8_t
		{
			kNew,
			kDeleted,
			kOther,  // the ID is another piece's now
			kOff,
			kMoved,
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

		// Whether the piece stands where we said. A loose one's place says nothing.
		[[nodiscard]] static bool InPlace(const Known& a_known, const Look& a_look)
		{
			if (a_look.loose) {
				return true;
			}
			for (int i = 0; i < 3; ++i) {
				if (!(std::abs(a_look.position[i] - a_known.item.position[i]) <= SAME_PLACE)) {
					return false;
				}
			}
			return true;
		}

		// What a look says of a piece, if anything is to be done.
		[[nodiscard]] static std::optional<Doubt> DoubtOf(Known* a_known, const Look& a_look)
		{
			if (!a_known) {
				return a_look.seen == Seen::kStands ? std::optional{ Doubt::kNew } : std::nullopt;
			}
			if (a_look.seen == Seen::kDeleted) {
				a_known->deleted = true;
				return Doubt::kDeleted;
			}
			if (a_look.base != a_known->item.base || (a_known->deleted && a_look.handle != a_known->handle)) {
				return a_look.seen == Seen::kStands ? Doubt::kOther : Doubt::kDeleted;
			}
			a_known->deleted = a_known->wasDeleted = false;
			if (a_look.seen == Seen::kOff) {
				return Doubt::kOff;
			}
			// A new handle alone says nothing: a piece made again as its area loads has one.
			if (!InPlace(*a_known, a_look)) {
				return Doubt::kMoved;
			}
			a_known->handle = a_look.handle;
			a_known->said = false;
			return std::nullopt;
		}

		template <class Engine>
		void Stays(Engine& a_engine, Known& a_known)
		{
			if (!std::exchange(a_known.said, true)) {
				a_engine.Stays(a_known.item, a_known.handle);
			}
		}

		template <class Engine>
		bool Scrap(Engine& a_engine, std::uint32_t a_id)
		{
			const auto it = known.find(a_id);
			if (it == known.end()) {
				return false;
			}
			auto scrap = it->second.item;
			scrap.op = Protocol::WorkshopOp::kScrapped;
			if (!a_engine.Scrapped(scrap, it->second.handle)) {
				return false;  // still known: the next round has it again
			}
			known.erase(a_id);  // (by its ID: the report may have taken it out already)
			++gone;
			return true;
		}

		template <class Engine>
		void Judge(Engine& a_engine, std::uint32_t a_id, Clock::time_point a_now)
		{
			const auto look = a_engine.Look(a_id);
			const auto it = known.find(a_id);
			const auto piece = it != known.end() ? &it->second : nullptr;
			if (look.seen == Seen::kMissing || look.seen == Seen::kBusy) {
				doubts.erase(a_id);
				if (piece && look.seen == Seen::kMissing) {
					const bool byHand = piece->origin == Origin::kHand && !piece->deleted;
					if (!piece->wasDeleted && (byHand || a_engine.Container(piece->item))) {
						Stays(a_engine, *piece);
					} else if (!std::exchange(piece->asked, true)) {
						a_engine.Missing(piece->item);
					}
				}
				return;
			}
			if (piece) {
				piece->asked = false;
			}
			const bool full = !piece && known.size() >= MAX_KNOWN;  // it couldn't be kept in mind, and would be new again each round
			// Its object changed, and it is the same reference: what is in it is still there.
			const bool changed = piece && look.seen != Seen::kDeleted && look.handle != 0 && look.handle == piece->handle && look.base != piece->item.base;
			if (changed && a_engine.Container(piece->item)) {
				doubts.erase(a_id);
				Stays(a_engine, *piece);
				return;
			}
			// Our books' word is no deletion of the very reference we reported, whoever placed it.
			const bool booksOnly = look.seen == Seen::kDeleted && !look.deleted;
			const bool same = piece && look.handle != 0 && look.handle == piece->handle;
			// No script's: it stays, unless the engine deleted it (now, or what was there before this).
			if (piece && !look.deleted && !piece->deleted && (piece->origin != Origin::kScript || (booksOnly && same))) {
				if (look.seen == Seen::kOff || booksOnly) {
					doubts.erase(a_id);
					staysOff += look.seen == Seen::kOff ? 1 : 0;
					Stays(a_engine, *piece);
					return;
				}
				if (look.base != piece->item.base && a_engine.Container(piece->item)) {
					doubts.erase(a_id);
					Stays(a_engine, *piece);
					return;
				}
			}
			auto doubt = full ? std::nullopt : DoubtOf(piece, look);
			if (doubt == Doubt::kOther && piece->origin != Origin::kScript && !piece->deleted) {
				doubt = Doubt::kMoved;  // another object there now: told placed in the old one's stead
			}
			if (!doubt) {
				doubts.erase(a_id);
				return;
			}
			if (*doubt == Doubt::kOff && a_engine.Container(piece->item)) {
				doubts.erase(a_id);
				++staysOff;
				Stays(a_engine, *piece);
				return;
			}
			const auto wait = *doubt == Doubt::kOff ? Clock::duration{ OFF_FOR } : Clock::duration{ LOOK_AGAIN };
			const auto before = doubts.find(a_id);
			if (before == doubts.end() || before->second.what != *doubt || before->second.handle != look.handle) {
				doubts[a_id] = { *doubt, look.handle, a_now };
				(*doubt == Doubt::kOff ? againOff : again).emplace_back(a_id, a_now + wait);
				return;
			}
			if (a_now - before->second.since < wait) {
				return;  // its second look is in line
			}
			doubts.erase(before);
			switch (*doubt) {
			case Doubt::kOff:
				off.push_back(a_id);  // the round's end says whether they are too many
				break;
			case Doubt::kMoved:
				if (piece->origin != Origin::kHand) {
					offered[a_id] = { look.handle, piece->origin };
				}
				if (a_engine.Moved(a_id)) {
					++moved;
				}
				break;
			case Doubt::kDeleted:
				Scrap(a_engine, a_id);
				break;
			case Doubt::kOther:
				if (!Scrap(a_engine, a_id)) {
					break;
				}
				[[fallthrough]];
			case Doubt::kNew:
				offered[a_id] = { look.handle, Origin::kScript };
				a_engine.New(a_id);
				++found;
				break;
			}
		}

		// The round's end: what was switched off or unlinked all along, and still is, goes, unless it is most of the
		// settlement. A frame's looks at most; false if some are left. (Taking some out never makes the rest too many.)
		template <class Engine>
		bool TakeOff(Engine& a_engine)
		{
			const auto of = static_cast<std::size_t>(std::ranges::count_if(known, [&](const auto& a_entry) { return a_entry.second.item.workshop == bench; }));
			const auto away = off.size() + staysOff;
			if (away >= BRAKE_FROM && away * 2 > of) {
				if (braked.insert(bench).second) {
					a_engine.Braked(bench, away, of);
				}
				off.clear();
				staysOff = 0;
				return true;
			}
			braked.erase(bench);
			for (std::size_t looks = 0; looks < LOOKS_PER_FRAME && !off.empty(); ++looks) {
				const auto id = off.back();
				off.pop_back();
				// Its second look may be seconds old: the round waits for the others'.
				const auto it = known.find(id);
				if (it != known.end() && DoubtOf(&it->second, a_engine.Look(id)) == Doubt::kOff) {
					Scrap(a_engine, id);
				}
			}
			if (!off.empty()) {
				return false;
			}
			staysOff = 0;
			return true;
		}

		std::unordered_map<std::uint32_t, Known>             known;   // by our reference ID
		std::unordered_map<std::uint32_t, std::pair<std::uint32_t, Origin>> offered;  // whose each is that a look or the walk is about to report: its handle, by ID
		std::unordered_map<std::uint32_t, Doubted>           doubts;  // seen once
		std::unordered_map<std::uint32_t, Clock::time_point> next;    // each workbench's next round
		Clock::time_point                                    idleUntil{};  // no workbench was due: asked again then
		std::uint32_t                                        bench = 0;  // whose round this is (0: none)
		std::deque<std::uint32_t>                            round;      // what it still looks at
		std::deque<std::pair<std::uint32_t, Clock::time_point>> again, againOff;  // second looks, the first due first
		std::vector<std::uint32_t>                           off;     // switched off or unlinked at both looks, this round
		std::size_t                                          staysOff = 0;  // pieces that stay, switched off or unlinked, this round: they count
		std::unordered_set<std::uint32_t>                    braked;  // workbenches whose last round was held back
		std::uint32_t                                        rounds = 0, unread = 0, found = 0, gone = 0, moved = 0;  // ever
	};
}
