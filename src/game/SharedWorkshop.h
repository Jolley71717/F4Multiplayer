#pragma once

#include "Protocol.h"
#include "game/UnlinkedPiece.h"
#include "game/WorkshopMove.h"
#include "game/WorkshopPower.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <utility>
#include <vector>

// The shared workshop (the host's bSharedWorkshop, SessionRules::sharedWorkshop): at a settlement the host owns, what a
// friend builds or wires is made by the host's game as the host's own piece, and the friend's game shows it as a copy, as it
// shows any of the host's pieces. One grid, one engine computing it, one set of scripts running a machine. The game-free
// half (WorkshopSync.cpp runs it against the engine, tests/SharedWorkshopTests.cpp against stand-ins):
//
// - The friend's side. Its workshop mode places the piece as ever (so the friend paid for it, from the shared workbench
//   when bSharedStorage is on); the placed event becomes a numbered request (Requests) instead of a report, and the answer
//   decides (Judge): applied, the friend's piece is adopted as its copy of the host's (unlinked from the friend's workbench,
//   off its grids, blocked from workshop mode: what every copy is); refused, the piece is reported as the friend's own, as
//   before the rule. A wire the friend strings between two copies is taken off in the same frame it was placed (nothing of
//   it may reach a save) and asked of the host instead; the host's wire comes back as a copy, drawn from its shape. A scrap
//   of a copy (the Scrap key, the engine's own confirmation) is asked of the host instead of done (ScrapKey): the friend's
//   engine never scraps the copy; the host's scrap of its piece comes back as the usual scrapped report, which takes the
//   copy away. A store of a copy (the Store key, the engine's own yes/no box) goes the same way (OnStoreKey): the host's
//   stored list gains the piece, the friend's never does, and the host's destroyed report takes the copy away.
// - The host's side. A request is checked (Refusal), the piece made where the friend's stood, and finished with the engine's
//   own placement steps, each a plain function, in the engine's order (FINISH_STEPS, Finish): what workshop mode does after
//   the ghost is confirmed, minus the cost and XP (the friend paid), the stacking and the move bookkeeping.
// - The friend's grids. No in-session piece of the friend's at a host-owned settlement may stay on them: an adopted piece is
//   a copy (the copy audit, WorkshopPower::Audit, takes it off), and the ids of what was adopted or detached are checked
//   besides (Strays), before every save and every few seconds.
namespace SharedWorkshop
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;
	using Why = Protocol::WorkshopAnswer::Why;

	// ---- The rule --------------------------------------------------------------------------------------

	// Whether a game hands its builds over: the host's rule on (or the dev override), in a session, and not the host's own game
	// (whose pieces are its own already). The host's game takes requests under the same rule.
	[[nodiscard]] constexpr bool HandsOver(bool a_ruleOn, bool a_inSession, bool a_host)
	{
		return a_ruleOn && a_inSession && !a_host;
	}

	[[nodiscard]] constexpr bool Serves(bool a_ruleOn, bool a_inSession, bool a_host)
	{
		return a_ruleOn && a_inSession && a_host;
	}

	// Whether the console's ScrapAll is refused: in a session, on any game but the host's. Its execute (+5FA9A0, ID 2205648)
	// scraps (Workshop::ScrapReference, +393F30) or stores (Workshop::DestroyItem, +393220) every scrappable reference in the
	// loaded cells around the nearest workbench (+37D070, ID 2194876), with none of the scrap or store hooks hearing it: on a
	// friend's game every copy of the host's pieces there would go, here only. The host's game, or a game out of a session,
	// runs it as the game does (the host's scraps are its own, reported by their destroyed events). Whatever the rule.
	[[nodiscard]] constexpr bool RefusesScrapAll(bool a_inSession, bool a_host)
	{
		return a_inSession && !a_host;
	}

	// ---- A friend's E at the host's workbench --------------------------------------------------------------

	// What a friend's game knows as its player activates a reference (TESObjectREFR::ActivateRef, as it sends the scripts' event).
	struct BenchUse
	{
		bool byPlayer = false;           // our player activates it
		bool workbench = false;          // a settlement's workbench (WorkshopSync::IsWorkbenchAnchor)
		bool activationBlocked = false;  // its activation blocked here: WorkshopScript.OnLoad blocks it while our game doesn't own the settlement
		bool ownedHere = false;          // our game owns the settlement (the workbench's owner is our player or PlayerFaction)
		bool handsOver = false;          // the rule hands builds over to a host's game in this session (HandsOver, the host's game there)
		bool taughtNotOwned = false;     // an answer said this workbench isn't the host's (Benches)
		bool hostSaysOwned = false;      // the host's game named it among the settlements its player owns now (kHostSettlements)
		bool inWorkshopMode = false;     // workshop mode is open already
	};

	// Whether our player's E at a workbench opens workshop mode there as the host's (Workshop::StartWorkshop), instead of the
	// vanilla refusal: the settlement is the host's, by its own game's word now, and ours doesn't own it. Vanilla refuses
	// there (WorkshopScript.OnActivate: CheckOwnership's "clear the enemies" or "not allied" message, and no workshop mode), and
	// the shared workshop makes every build there the host's piece, so nothing is claimed in our game: its scripts never see the
	// activation (no message, and none of CheckOwnership's own claim of a cleared location), and its ownership is never touched.
	// A settlement neither player owns, one our game owns (activation not blocked: the engine's own path, unchanged), and one
	// the host's game no longer names (lost, or refused as not the host's) are vanilla's.
	[[nodiscard]] constexpr bool OpensHostBench(const BenchUse& a_use)
	{
		return a_use.byPlayer && a_use.workbench && a_use.activationBlocked && !a_use.ownedHere && a_use.handsOver && !a_use.taughtNotOwned && a_use.hostSaysOwned &&
		       !a_use.inWorkshopMode;
	}

	// ---- Who may build at the host's settlements (Protocol::BuildRule) --------------------------------------

	// What a friend's game knows as workshop mode is about to start at a workbench, however it was asked for.
	struct BenchDoor
	{
		bool friendsGame = false;    // in a session, and not the host's own game
		bool mayBuild = true;        // our player may build at the host's settlements (kBuildRight, the server's word)
		bool hostSaysOwned = false;  // the host's game named the workbench's settlement among those its player owns now
	};

	// Whether workshop mode is kept shut there: the settlement is the host's by its own game's word, and the host hasn't let our
	// player build. Whoever owns it in our own game, since what is built there is seen by everyone at the host's. Everywhere
	// else, out of a session and in the host's game it opens as ever.
	[[nodiscard]] constexpr bool RefusesBench(const BenchDoor& a_door)
	{
		return a_door.friendsGame && !a_door.mayBuild && a_door.hostSaysOwned;
	}

	// ---- What the answers taught about each workbench ---------------------------------------------------

	// A workbench the host's game refused as not the host's settlement: further builds there stay ours without asking (and
	// the host's copies there aren't offered for wiring); one it applied at is the host's. Cleared when the session ends.
	class Benches
	{
	public:
		void NotOwned(std::uint32_t a_bench)
		{
			owned.erase(a_bench);
			notOwned.insert(a_bench);
		}

		void Owned(std::uint32_t a_bench)
		{
			notOwned.erase(a_bench);
			owned.insert(a_bench);
		}

		// What the answers said there is out of date.
		void Forget(std::uint32_t a_bench)
		{
			owned.erase(a_bench);
			notOwned.erase(a_bench);
		}

		[[nodiscard]] bool IsNotOwned(std::uint32_t a_bench) const { return notOwned.contains(a_bench); }
		[[nodiscard]] bool IsOwned(std::uint32_t a_bench) const { return owned.contains(a_bench); }
		[[nodiscard]] std::size_t Size() const { return owned.size() + notOwned.size(); }

		void Clear()
		{
			owned.clear();
			notOwned.clear();
		}

	private:
		std::set<std::uint32_t> owned;
		std::set<std::uint32_t> notOwned;
	};

	// ---- The friend's requests ---------------------------------------------------------------------------

	inline constexpr auto        ANSWER_WAIT = 15s;   // no answer in this long: taken as refused (the host's game is gone or stuck)
	inline constexpr std::size_t MAX_PENDING = 256;   // requests waiting for an answer at once
	inline constexpr std::size_t MAX_LATE = 64;       // builds taken as refused whose late answer is still matched (the oldest forgotten first)

	struct Pending
	{
		std::uint8_t      op = Protocol::WorkshopRequestOp::kBuild;
		std::uint32_t     piece = 0;  // a build: our own piece as workshop mode placed it (a wire: 0, it is gone already; a scrap or a store: our copy)
		std::uint32_t     bench = 0;
		Clock::time_point sentAt{};
		bool              dropped = false;   // a build whose piece went before its answer came (a save): kept open, so the answer is matched
		bool              reported = false;  // a build kept as ours once (no answer in time) and so reported as ours: that report is
		                                     // withdrawn when the host's answer makes the piece its copy after all
		bool              resend = false;    // kept open through a link failure: asked again after the next welcome
		std::optional<Protocol::WorkshopRequest> asked;  // the request as it was sent (asked again as it was); none for a settler's job
		std::optional<Protocol::WorkshopItem> known;  // a scrap, a store, a move or a repair: what the session had last said of its piece
		std::uint32_t     withdrawFor = 0;  // a scrap of the host's piece, asked so that our kept piece (this one) stands alone (OpenWithdraw)
		bool              waited = false;   // a build told to wait for the host (kWaits, WaitingOwn.h), its late answer come: ChangedWhileWaiting judges it
		std::uint32_t     handle = 0;       // the piece's reference's: another may have its ID once it is gone (UsedIds.h); 0: not known
	};

	// Whether what has the ID of a request's piece now is that piece still. a_handle: its handle (0: nothing has the ID). A piece
	// whose cell unloaded and loaded again has a new handle: a_same, it is of the same object and on the same workbench (the next
	// thing's preview in the build menu is on none; one placed there since has had the request marked: Requests::Replaced).
	[[nodiscard]] constexpr bool StillThat(const Pending& a_pending, std::uint32_t a_handle, bool a_same)
	{
		return a_handle != 0 && (a_pending.handle == 0 || a_pending.handle == a_handle || a_same);
	}

	// A piece kept as ours (no answer in time), as it stood then: what the host's late answer may still take over.
	struct KeptAs
	{
		WorkshopMove::Transform at{};
		bool                    tied = false;   // on a power grid already (snapped to a powered piece as it was placed)
		bool                    links = false;  // with wires already
		bool                    stacked = false;  // with pieces snapped onto it already
		std::uint32_t           handle = 0;       // its reference's: another may have its ID once it is gone (RefSet.h)
	};

	// Whether the reference with the ID of a piece kept as ours is that piece still (a_handle: the one that has it now's, 0 for
	// none): scrapped, its ID goes to a piece built later, which the host's late answer isn't about.
	[[nodiscard]] constexpr bool StillThat(const KeptAs& a_kept, std::uint32_t a_handle)
	{
		return a_handle != 0 && a_kept.handle == a_handle;
	}

	// Whether a piece kept as ours has been made more of ours since: moved or turned, wired (a wire, or a grid that names it,
	// that it didn't have when it was kept), or built on (pieces snapped onto it). Such a piece is not taken over by the host's
	// late answer: our wires to it would be left hanging from a copy, what stands on it on a piece that is not ours, and the
	// player's move undone. The host's piece is asked to go instead (OnHostsMade).
	[[nodiscard]] inline bool ChangedSinceKept(const KeptAs& a_kept, const WorkshopMove::Transform& a_now, bool a_tiedNow, bool a_linksNow, bool a_stackedNow)
	{
		return !WorkshopMove::Same(a_kept.at, a_now) || (a_tiedNow && !a_kept.tied) || (a_linksNow && !a_kept.links) || (a_stackedNow && !a_kept.stacked);
	}

	// A piece standing on one of ours.
	struct StackedChild
	{
		bool copy = false;   // a copy of somebody's piece
		bool waits = false;  // ours, and waiting for the host's game too
	};

	// The same for a piece that waited for the host (WaitingOwn.h), however long. Its moves went to the server, so the host's
	// game built it where it stands: no change. No wire of ours is on it (KindOfWire). What stands on it is a change only if that
	// is ours for good: one that waits too becomes the host's in its turn, and a copy is the host's already.
	[[nodiscard]] constexpr bool ChangedWhileWaiting(std::span<const StackedChild> a_onIt)
	{
		return std::ranges::any_of(a_onIt, [](const StackedChild& a_child) { return !a_child.copy && !a_child.waits; });
	}

	// How a piece kept as ours stands when the host's game turns out to have made it after all (a late answer, or one to a
	// build asked again after a link failure).
	enum class KeptNow : std::uint8_t
	{
		kGone,     // scrapped, stored or taken over since (ours reported so): the host's piece is the only one
		kAsKept,   // as it was kept
		kChanged,  // moved, turned, wired or built on since (ChangedSinceKept)
	};

	enum class HostsMade : std::uint8_t
	{
		kAdopt,     // ours becomes the copy of the host's piece, our report withdrawn (the server keeps the piece once, the host's)
		kWithdraw,  // the host's piece is asked to go (a scrap of it, OpenWithdraw), ours stays ours: the server keeps ours once
		kNothing,   // ours is gone: the host's piece is the only one
	};

	// What the host's piece made for a build we kept as ours comes to, whatever its age: never both standing.
	[[nodiscard]] constexpr HostsMade OnHostsMade(KeptNow a_ours)
	{
		switch (a_ours) {
		case KeptNow::kAsKept:
			return HostsMade::kAdopt;
		case KeptNow::kChanged:
			return HostsMade::kWithdraw;
		case KeptNow::kGone:
			break;
		}
		return HostsMade::kNothing;
	}

	// The answer to a withdraw (OpenWithdraw): whether the host's piece is gone. Scrapped, or gone already: ours stands alone.
	// Refused (the host's game lets no friend scrap there, the piece busy) or never answered: both stand, said.
	[[nodiscard]] constexpr bool Withdrawn(Protocol::WorkshopAnswer::Why a_why)
	{
		return a_why == Protocol::WorkshopAnswer::Why::kApplied || a_why == Protocol::WorkshopAnswer::Why::kNoSuchPiece;
	}

	// Whether a request kept through a link failure is checked before it is asked again: one that changes a piece of the host's
	// (a withdraw is not: it is asked again at once, like the build it is of).
	[[nodiscard]] inline bool IsChecked(const Pending& a_pending)
	{
		using namespace Protocol::WorkshopRequestOp;
		return a_pending.asked && a_pending.withdrawFor == 0 && (a_pending.op == kScrap || a_pending.op == kStore || a_pending.op == kMove || a_pending.op == kRepair);
	}

	// A link failure (Requests::LinkLost): what of the open requests is kept, to be asked again after the welcome, and what goes.
	struct LinkLoss
	{
		std::vector<Pending> dropBuilds;  // builds never sent (kept back for their components): their pieces go, as before
		std::size_t          kept = 0;    // builds, wires, scraps, stores, moves and repairs kept open
		std::size_t          reasked = 0; // builds taken as refused, their pieces still ours: asked again
		std::size_t          forgotten = 0;  // settlers' jobs: nothing of ours is lost with them
	};

	class Requests
	{
	public:
		// The numbers start anywhere in [1, 2^30] each time the game starts: the host remembers what it made for each friend's
		// number for the whole hosting session (Served), and a friend whose game started again (same player) would otherwise
		// ask its first builds under numbers the host made pieces for already. No protocol change: any number but 0 is valid.
		Requests() : last(FirstNumber()) {}
		explicit Requests(std::uint32_t a_last) : last(a_last) {}  // (tests: a known start)

		[[nodiscard]] static std::uint32_t FirstNumber()
		{
			std::random_device device;
			return std::uniform_int_distribution<std::uint32_t>{ 0, (1u << 30) - 1 }(device);
		}

		// A request sent: its number, or none when too many wait.
		std::optional<std::uint32_t> Open(std::uint8_t a_op, std::uint32_t a_piece, std::uint32_t a_bench, Clock::time_point a_now, std::uint32_t a_handle = 0)
		{
			if (pending.size() >= MAX_PENDING) {
				return std::nullopt;
			}
			const auto seq = ++last;
			Pending request{ a_op, a_piece, a_bench, a_now };
			request.handle = a_handle;
			pending.emplace(seq, std::move(request));
			return seq;
		}

		// Our player placed a piece, a_handle its reference's, whose ID an open request's piece had: that one is gone (scrapped
		// before its answer came). Its requests are marked dropped, as at a save: kept open, so the answer is matched, and nothing
		// waits on the new piece. How many there were.
		std::size_t Replaced(std::uint32_t a_piece, std::uint32_t a_handle)
		{
			std::size_t replaced = 0;
			for (auto& [seq, request] : pending) {
				if (a_piece != 0 && request.piece == a_piece && !request.dropped && request.handle != 0 && request.handle != a_handle) {
					request.dropped = true;
					++replaced;
				}
			}
			return replaced;
		}

		// A request opened earlier goes out only now (a build held back until its components were paid: Storage's
		// BuildPlaced): its answer is waited for from here. False when it isn't open any more.
		bool Sent(std::uint32_t a_seq, Clock::time_point a_now)
		{
			const auto it = pending.find(a_seq);
			if (it == pending.end()) {
				return false;
			}
			it->second.sentAt = a_now;
			return true;
		}

		// A scrap of the host's piece a_hostsPiece (made for a build we kept as ours, a_ours, and changed since: OnHostsMade),
		// asked so that ours stands alone. Its number, or none when too many wait. It names no piece of ours as waiting (ours
		// stays free to move or scrap), and is kept through a link failure like a build (asked again: the host's game answers
		// "no such piece" if it scrapped it already, which is as good).
		std::optional<std::uint32_t> OpenWithdraw(std::uint32_t a_ours, std::uint32_t a_hostsPiece, std::uint32_t a_bench, Clock::time_point a_now)
		{
			const auto seq = Open(Protocol::WorkshopRequestOp::kScrap, 0, a_bench, a_now);
			if (seq) {
				auto& request = pending.at(*seq);
				request.withdrawFor = a_ours;
				request.asked = Protocol::WorkshopRequest{ .seq = *seq, .op = Protocol::WorkshopRequestOp::kScrap, .workshop = a_bench, .target = a_hostsPiece };
			}
			return seq;
		}

		// The request as it went to the host: what a link failure asks again, unchanged, under its number. a_known: what the
		// session had last said of the piece, for one checked before it is asked again (IsChecked).
		void Asked(std::uint32_t a_seq, const Protocol::WorkshopRequest& a_request, std::optional<Protocol::WorkshopItem> a_known = {})
		{
			if (const auto it = pending.find(a_seq); it != pending.end()) {
				it->second.asked = a_request;
				it->second.known = std::move(a_known);
			}
		}

		// The open request under this number, or none (looked at, not taken).
		[[nodiscard]] std::optional<Pending> Find(std::uint32_t a_seq) const
		{
			const auto it = pending.find(a_seq);
			return it == pending.end() ? std::nullopt : std::optional<Pending>{ it->second };
		}

		// The answer to this number came: what was asked, or none (answered already, or never asked).
		std::optional<Pending> Take(std::uint32_t a_seq)
		{
			const auto it = pending.find(a_seq);
			if (it == pending.end()) {
				return std::nullopt;
			}
			auto taken = it->second;
			pending.erase(it);
			return taken;
		}

		// The requests no answer came for in ANSWER_WAIT: each taken out, for the caller to treat as refused. A build sent
		// whose piece stands is remembered (TakeLate): the host's game may have been slow, not gone, and its answer still come.
		std::vector<std::pair<std::uint32_t, Pending>> Expire(Clock::time_point a_now)
		{
			std::vector<std::pair<std::uint32_t, Pending>> expired;
			for (auto it = pending.begin(); it != pending.end();) {
				if (a_now - it->second.sentAt >= ANSWER_WAIT && !(it->second.resend && IsChecked(it->second))) {
					expired.emplace_back(it->first, it->second);
					if (IsBuild(it->second) && it->second.asked) {
						late.insert_or_assign(it->first, it->second);
						while (late.size() > MAX_LATE) {
							late.erase(late.begin());
						}
					}
					it = pending.erase(it);
				} else {
					++it;
				}
			}
			return expired;
		}

		// An answer to no open request: the build it answers, if it was taken as refused (Expire), once. However late: the
		// host's piece stands either way, and only matching it keeps the piece from standing twice (OnHostsMade).
		std::optional<Pending> TakeLate(std::uint32_t a_seq)
		{
			const auto it = late.find(a_seq);
			if (it == late.end()) {
				return std::nullopt;
			}
			auto taken = it->second;
			late.erase(it);
			return taken;
		}

		// The link failed (we stay in the session: the game joins again). What was asked may have been lost on the way, or its
		// answer: a build or a wire that was sent stays open and is asked again after the welcome (Resend), and the host's game
		// answers a request it made already without making it twice. So does a scrap, a store, a move or a repair, but only once
		// the session's building has said that its piece stands as it did (ResendChecked): it may have run already, or the piece
		// be another's work by now. A build taken as refused whose piece a_stillOurs says
		// still stands as ours (as kept or changed since) is asked again too, as reported: the host may have built it after all, its answer lost, or our
		// report of it may have been. A settler's job loses nothing of
		// ours and goes, as before; a build never sent (kept back for its components) goes with its piece.
		template <class StillOurs>
		LinkLoss LinkLost(StillOurs&& a_stillOurs)
		{
			LinkLoss loss;
			for (auto it = pending.begin(); it != pending.end();) {
				auto& request = it->second;
				const bool keeps = request.asked && (request.op == Protocol::WorkshopRequestOp::kBuild || request.op == Protocol::WorkshopRequestOp::kWire ||
				                                     request.withdrawFor != 0 || IsChecked(request));
				if (keeps) {
					request.resend = true;
					if (IsChecked(request) && !Protocol::IsShareableRef(request.piece)) {
						request.piece = 0;  // our copy goes with the link, and its ID may be another's after
					}
					++loss.kept;
					++it;
					continue;
				}
				if (IsBuildWaiting(request)) {
					loss.dropBuilds.push_back(request);
				} else {
					++loss.forgotten;
				}
				it = pending.erase(it);
			}
			for (auto& [seq, request] : late) {
				if (pending.size() < MAX_PENDING && a_stillOurs(request.piece)) {
					request.reported = true;
					request.resend = true;
					pending.insert_or_assign(seq, request);
					++loss.reasked;
				}
			}
			late.clear();
			return loss;
		}

		// After the welcome: each request kept through a link failure, its wait started anew, to be sent again as it was.
		std::vector<std::pair<std::uint32_t, Protocol::WorkshopRequest>> Resend(Clock::time_point a_now)
		{
			std::vector<std::pair<std::uint32_t, Protocol::WorkshopRequest>> again;
			for (auto& [seq, request] : pending) {
				if (request.resend && request.asked && !IsChecked(request)) {
					request.resend = false;
					request.sentAt = a_now;
					again.emplace_back(seq, *request.asked);
				}
			}
			return again;
		}

		// Once the session's building has come after the welcome: the scraps, stores, moves and repairs kept through the link
		// failure, those a_stands says of may still be asked, their wait started anew. The others are over (a_dropped).
		template <class Stands>
		std::vector<std::pair<std::uint32_t, Protocol::WorkshopRequest>> ResendChecked(Clock::time_point a_now, Stands&& a_stands, std::size_t& a_dropped)
		{
			std::vector<std::pair<std::uint32_t, Protocol::WorkshopRequest>> again;
			a_dropped = 0;
			for (auto it = pending.begin(); it != pending.end();) {
				auto& request = it->second;
				if (!request.resend || !IsChecked(request)) {
					++it;
				} else if (a_stands(std::as_const(request))) {
					request.resend = false;
					request.sentAt = a_now;
					again.emplace_back(it->first, *request.asked);
					++it;
				} else {
					++a_dropped;
					it = pending.erase(it);
				}
			}
			return again;
		}

		// Those are asked no more: the link was down for too long, or the session is another. How many there were.
		std::size_t ForgetChecked()
		{
			return std::erase_if(pending, [](const auto& a_entry) { return a_entry.second.resend && IsChecked(a_entry.second); });
		}

		// Whether this piece waits for an answer (a build of ours: its moves and scraps are not reported meanwhile; a copy
		// whose scrap or store was asked: not asked again, not grabbed). A dropped build's piece is gone: it waits for nothing.
		[[nodiscard]] bool IsPending(std::uint32_t a_piece) const
		{
			return PendingOp(a_piece).has_value();
		}

		// Whether this piece waits as a build asked again that we had kept and reported as ours (LinkLost): its scrap is reported.
		[[nodiscard]] bool IsReported(std::uint32_t a_piece) const
		{
			return a_piece != 0 && std::ranges::any_of(pending, [&](const auto& a_entry) { return a_entry.second.piece == a_piece && a_entry.second.reported && !a_entry.second.dropped; });
		}

		// What is asked of this piece and still waits (the op of its open request), or none.
		[[nodiscard]] std::optional<std::uint8_t> PendingOp(std::uint32_t a_piece) const
		{
			if (a_piece == 0) {
				return std::nullopt;
			}
			for (const auto& [seq, request] : pending) {
				if (request.piece == a_piece && !request.dropped) {
					return request.op;
				}
			}
			return std::nullopt;
		}

		// Every piece something waits on, with what is asked of it (as PendingOp answers for that piece): for AskedView.
		[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint8_t>> PendingPieces() const
		{
			std::vector<std::pair<std::uint32_t, std::uint8_t>> pieces;
			for (const auto& [seq, request] : pending) {
				if (request.piece != 0 && !request.dropped &&
					std::ranges::none_of(pieces, [&](const auto& a_piece) { return a_piece.first == request.piece; })) {
					pieces.emplace_back(request.piece, request.op);
				}
			}
			return pieces;
		}

		// The builds' pieces still waiting (leaving the session: none may stay ours). A scrap's piece is a copy: not ours to drop.
		[[nodiscard]] std::vector<std::uint32_t> Pieces() const
		{
			std::vector<std::uint32_t> pieces;
			for (const auto& [seq, request] : pending) {
				if (IsBuildWaiting(request)) {
					pieces.push_back(request.piece);
				}
			}
			return pieces;
		}

		// The builds still waiting, with their workbenches (a save, or leaving: each piece goes, told to its workbench's scripts).
		[[nodiscard]] std::vector<Pending> Builds() const
		{
			std::vector<Pending> builds;
			for (const auto& [seq, request] : pending) {
				if (IsBuildWaiting(request)) {
					builds.push_back(request);
				}
			}
			return builds;
		}

		// The builds still waiting, each marked dropped (its piece goes now: a save) and returned for the caller to delete. The
		// requests stay open: the host may have built them already, and its answer is matched when it comes (the host's copy
		// then comes on its own); they no longer count as waiting. A scrap's copy stays as it is: the host's report takes it.
		std::vector<Pending> DropBuilds()
		{
			std::vector<Pending> dropped;
			for (auto& [seq, request] : pending) {
				if (IsBuildWaiting(request)) {
					request.dropped = true;
					dropped.push_back(request);
				}
			}
			return dropped;
		}

		// Requests whose answer we wait for with something of ours waiting on it: every wire, and the builds not dropped.
		[[nodiscard]] std::size_t Waiting() const
		{
			return static_cast<std::size_t>(std::ranges::count_if(pending, [](const auto& a_entry) { return !a_entry.second.dropped; }));
		}
		[[nodiscard]] std::size_t Dropped() const { return pending.size() - Waiting(); }

		[[nodiscard]] std::size_t   Size() const { return pending.size(); }
		[[nodiscard]] std::uint32_t Last() const { return last; }
		[[nodiscard]] std::size_t   Late() const { return late.size(); }
		void                        Clear()
		{
			pending.clear();
			late.clear();
		}

	private:
		// A build whose piece stands (not dropped at a save).
		[[nodiscard]] static bool IsBuild(const Pending& a_request)
		{
			return a_request.op == Protocol::WorkshopRequestOp::kBuild && a_request.piece != 0 && !a_request.dropped;
		}

		// A build whose piece is not ours until the answer comes. One asked again as reported is ours (kept as ours once): it
		// stays, as any piece of ours, at a save and as we leave.
		[[nodiscard]] static bool IsBuildWaiting(const Pending& a_request)
		{
			return IsBuild(a_request) && !a_request.reported;
		}

		std::map<std::uint32_t, Pending> pending;
		std::map<std::uint32_t, Pending> late;  // builds taken as refused (Expire), by number: a late answer is still matched
		std::uint32_t                    last = 0;
	};

	// What the workshop keys' hooks may know of the requests: workshop mode's Scrap key, its Store key and its Accept (the grab,
	// a repair) run on the UI's thread, while the requests, the builds answered but not yet adopted and the grids are the main
	// thread's. The main thread sets this view every frame (and as it opens a request); the hooks read only the view. A key
	// whose ask is handed to the main thread marks its piece at once (Mark), so a second press before that ask runs is
	// refused as pending; the next Set forgets the mark, and the main thread's own check (IsPendingPiece) then decides.
	// Not locked: the caller holds its lock around each call.
	class AskedView
	{
	public:
		// a_later: our pieces whose build was answered and waits to be adopted (asked, no request open: no op of their own).
		void Set(const Requests& a_requests, std::span<const std::uint32_t> a_later, bool a_handsOver)
		{
			asked.clear();
			for (const auto& [piece, op] : a_requests.PendingPieces()) {
				// A settler's job, supply line or move waits under the settler: no piece of the keys'. Its second command or pick
				// is refused where it is given, with its own notice (SettlerRequests::OnGive, SettlerTransfers::OnPick); the keys
				// on the settler (Accept: Command) go on.
				if (!Protocol::WorkshopRequestOp::IsSettler(op)) {
					asked.emplace(piece, op);
				}
			}
			for (const auto piece : a_later) {
				asked.emplace(piece, std::nullopt);  // (a request's own op wins: emplace keeps the first)
			}
			handsOver = a_handsOver;
		}

		void Mark(std::uint32_t a_piece, std::uint8_t a_op)
		{
			if (a_piece != 0) {
				asked.insert_or_assign(a_piece, a_op);
			}
		}

		// What this game's grids name (WorkshopSync's GridNamed), as last set.
		void SetGridNamed(std::set<std::uint32_t> a_named) { gridNamed = std::move(a_named); }

		[[nodiscard]] bool IsAsked(std::uint32_t a_piece) const { return a_piece != 0 && asked.contains(a_piece); }

		// What is asked of the piece (none: nothing, or a build waiting to be adopted).
		[[nodiscard]] std::optional<std::uint8_t> Op(std::uint32_t a_piece) const
		{
			const auto it = asked.find(a_piece);
			return it == asked.end() ? std::nullopt : it->second;
		}

		// The Scrap and Store keys' a_pending: a copy something is asked of, or (while pieces are handed over) a piece of
		// ours whose build waits.
		[[nodiscard]] bool PendingFor(bool a_copy, std::uint32_t a_piece) const { return (a_copy || handsOver) && IsAsked(a_piece); }

		[[nodiscard]] bool HandsOver() const { return handsOver; }
		[[nodiscard]] bool GridNames(std::uint32_t a_piece) const { return gridNamed.contains(a_piece); }

	private:
		std::map<std::uint32_t, std::optional<std::uint8_t>> asked;
		std::set<std::uint32_t>                              gridNamed;
		bool                                                 handsOver = false;
	};

	// What the friend's game does with an answer (or with no answer in time).
	enum class Outcome : std::uint8_t
	{
		kAdopt,    // our piece becomes our copy of the host's (the answer names it)
		kKeepOwn,  // our piece is reported as our own, as before the rule
		kDrop,     // our piece goes: the host's game made it (asked again, Requests::LinkLost) and its piece is gone since
		kNothing,  // a wire: ours went when it was asked; the host's comes back as a copy, or nothing does. A scrap or a store:
		           // applied, the host's destroyed report takes our copy; refused, the copy stands as it did (nothing was done to it)
	};

	struct Verdict
	{
		Outcome     outcome = Outcome::kNothing;
		bool        benchNotOwned = false;  // the workbench is not the host's: remembered (Benches)
		const char* notice = nullptr;       // the text key shown to the player
		const char* sound = nullptr;        // the engine's menu sound played with it (in workshop mode), if any
	};

	// The engine's own store sound (Workshop::DestroyItem plays it through UIUtils::PlayMenuSound unless told to be quiet). A
	// friend's store of the host's copy skips that call (the store is asked of the host), so nothing played it: the friend's
	// game plays it when the host's answer says the piece was stored. One answer, one sound: a request is answered once.
	inline constexpr const char* STORE_SOUND = "UIWorkshopModeItemStore";

	// The notice for anything but a build that names what the host's game lacks (kNoSuchForm): a job, a repair, a wire. As
	// "workshop.shared.no_form" (a build's), it says the plugin file ({file}).
	inline constexpr const char* NO_FORM_HERE = "workshop.shared.no_form_here";

	// Whether what the host's game lacks is the workbench itself: the settlement is of a DLC or mod the host doesn't have, so it
	// is not the host's, and nothing more need be asked there. Both in our numbering.
	[[nodiscard]] constexpr bool LacksBench(Why a_why, std::uint32_t a_lacked, std::uint32_t a_bench)
	{
		return a_why == Why::kNoSuchForm && a_lacked != 0 && a_lacked == a_bench;
	}

	// The answer our own game gives a request that can't be sent, as it names a form of a plugin the session's table has no room
	// for (WorkshopSync::Unsent): what the server says of one the host's game lacks. a_lacked: that form.
	[[nodiscard]] inline Protocol::WorkshopAnswer UnsentAnswer(const Protocol::WorkshopRequest& a_request, std::uint32_t a_lacked)
	{
		return { a_request.seq, 0, a_request.op, Why::kNoSuchForm, a_request.workshop, a_lacked };
	}

	[[nodiscard]] constexpr Verdict Judge(std::uint8_t a_op, Why a_why)
	{
		const bool wire = a_op == Protocol::WorkshopRequestOp::kWire;
		const bool scrap = a_op == Protocol::WorkshopRequestOp::kScrap;
		const bool store = a_op == Protocol::WorkshopRequestOp::kStore;
		if (a_why == Why::kApplied) {
			if (scrap || store) {
				// The engine's own UI said scrapped (its confirmation's sound played at the Yes); a store's sound is ours to play
				// now. The copy goes with the host's report.
				return { Outcome::kNothing, false, nullptr, store ? STORE_SOUND : nullptr };
			}
			return { wire ? Outcome::kNothing : Outcome::kAdopt, false, wire ? "workshop.shared.wired" : "workshop.shared.built" };
		}
		if (a_op == Protocol::WorkshopRequestOp::kBuild && a_why == Why::kNoSuchPiece) {
			// A build asked again (after a link failure) that the host's game made the first time and has scrapped or stored
			// since: ours goes, as the host's piece went.
			return { Outcome::kDrop, false, nullptr };
		}
		Verdict verdict{ wire || scrap || store ? Outcome::kNothing : Outcome::kKeepOwn, a_why == Why::kNotHostOwned, nullptr };
		if (a_why == Why::kNoSuchForm) {
			verdict.notice = verdict.outcome == Outcome::kKeepOwn ? "workshop.shared.no_form" : NO_FORM_HERE;
			return verdict;
		}
		if (scrap || store) {
			switch (a_why) {
			case Why::kNotAllowed:
				verdict.notice = "workshop.shared.edit_off";
				break;
			case Why::kPieceBusy:
				verdict.notice = "workshop.shared.piece_busy";
				break;
			case Why::kNoSuchPiece:
				verdict.notice = store ? "workshop.shared.store_no_piece" : "workshop.shared.scrap_no_piece";
				break;
			default:
				verdict.notice = store ? "workshop.shared.store_refused" : "workshop.shared.scrap_refused";
				break;
			}
			return verdict;
		}
		if (wire) {
			// The friend's game can't see the host's grid (copies are on none of its grids), so its workshop mode lets a friend
			// string a second wire between two pieces the host's grid already joins, which the host's own wire filter never
			// offers. The answer says so, not "couldn't be strung": a friend told that kept stringing the same wire (a player's
			// report: seven times, each refused as wired already, the first one strung and powering the piece all along).
			switch (a_why) {
			case Why::kNoSuchPiece:
				verdict.notice = "workshop.shared.wire_no_piece";
				break;
			case Why::kAlreadyWired:
				verdict.notice = "workshop.shared.wire_already";
				break;
			case Why::kNotWireEnd:
				verdict.notice = "workshop.shared.wire_no_end";
				break;
			case Why::kPieceBusy:
				verdict.notice = "workshop.shared.piece_busy";  // the host carries one of its ends
				break;
			case Why::kNotAllowed:
				verdict.notice = "workshop.shared.no_right";
				break;
			default:
				verdict.notice = "workshop.shared.wire_refused";
				break;
			}
			return verdict;
		}
		switch (a_why) {
		case Why::kNotHostOwned:
			verdict.notice = "workshop.shared.not_owned";
			break;
		case Why::kBenchNotLoaded:
			verdict.notice = "workshop.shared.host_away";
			break;
		case Why::kHostBusy:
			verdict.notice = "workshop.shared.host_busy";
			break;
		case Why::kBenchUnopened:
			verdict.notice = "workshop.shared.bench_unopened";
			break;
		case Why::kHostAway:
		case Why::kOff:
			verdict.notice = "workshop.shared.no_host";
			break;
		case Why::kNotAllowed:
			verdict.notice = "workshop.shared.no_right_kept";  // the right was taken as the piece was placed
			break;
		case Why::kNoAnswer:
			verdict.notice = "workshop.shared.no_answer";
			break;
		default:
			verdict.notice = "workshop.shared.refused";
			break;
		}
		return verdict;
	}

	// ---- The Scrap key on a copy ---------------------------------------------------------------------------

	// What the friend's workshop mode does when its Scrap key (or the Scrap hint's test) meets a reference: the engine's own
	// test and scrap (not a copy of the host's, or the rule off here), a request of the host (a copy, the host allowing it, no
	// wire, no scrap of it asked already), or a refusal with its notice. A piece of the friend's own that still waits for the
	// host's answer to its build (a_pending and no copy yet) is refused too: scrapped or stored here in that window it would
	// pay the friend back (or go to the friend's stored list) while the host's game builds its own, which then comes back as
	// a copy: one piece paid for, two had.
	enum class ScrapKey : std::uint8_t
	{
		kEngine,            // not the host's copy: the engine's own scrap test, and its own scrap if it says yes
		kAsk,               // the host's copy: the engine's test and confirmation open as for any piece, and Yes asks the host
		kAskWire,           // the host's wire: no recipe makes it, so the engine's test refuses it and its confirmation never opens: asked of the host at the key
		kRefuseEditOff,     // the host's copy, and the host's bSharedWorkshopEdit is off: refused with a notice
		kRefusePending,     // the host's copy, its scrap asked already: refused with a notice until the answer comes
		kRefuseOwnPending,  // our own piece, its build still asked of the host: refused with a notice until the answer comes
	};

	[[nodiscard]] constexpr ScrapKey OnScrapKey(bool a_hostsCopy, bool a_editAllowed, bool a_wire, bool a_pending)
	{
		if (!a_hostsCopy) {
			return a_pending ? ScrapKey::kRefuseOwnPending : ScrapKey::kEngine;
		}
		if (!a_editAllowed) {
			return ScrapKey::kRefuseEditOff;
		}
		if (a_wire) {
			return a_pending ? ScrapKey::kRefusePending : ScrapKey::kAskWire;
		}
		return a_pending ? ScrapKey::kRefusePending : ScrapKey::kAsk;
	}

	// What the confirmation's Yes does with the reference it resolved (Workshop::RequestScrapCallback::OnAccept's call of
	// Workshop::ScrapReference, hooked in both games). The confirmation is modal and can stay open for as long as the player
	// likes, so the reference is judged again now, not as it was when the key was pressed: one gone meanwhile (disabled or
	// deleted: the host's scrap of it for a friend, the host's scrapped report taking the friend's copy) is never scrapped
	// again (the host would yield twice; the friend would make items from nothing and delete a copy outside the plugin's
	// bookkeeping); a copy, or a reference that was one (the block-interaction keyword, the copy sets, the graveyard), is
	// asked of the host if it is still admitted, else refused (the host left, the server said the rule is off, the bench was
	// learned not the host's); anything else is the player's own piece, scrapped by the engine as ever.
	enum class ScrapAccept : std::uint8_t
	{
		kEngine,       // the player's own piece: the engine's scrap
		kAsk,          // an admitted copy of the host's piece: asked of the host, nothing scrapped here
		kRefuseGone,   // disabled or deleted since the key: nothing to scrap (a notice says it went already)
		kRefuseCopy,   // a copy (or once one) no longer admitted: refused with a notice; it stands as it is
	};

	[[nodiscard]] constexpr ScrapAccept OnScrapAccept(bool a_gone, bool a_copy, bool a_admitted)
	{
		if (a_gone) {
			return ScrapAccept::kRefuseGone;
		}
		if (a_copy || a_admitted) {
			return a_admitted ? ScrapAccept::kAsk : ScrapAccept::kRefuseCopy;
		}
		return ScrapAccept::kEngine;
	}

	// The Store key (Cancel with nothing held, the highlighted piece) decides as the Scrap key does: the engine's own test and
	// its yes/no box for anything but the host's copy; for the host's copy, the same test and box with Yes asking the host
	// (the host's setting on, no wire, nothing asked of that copy yet), else refused with a notice; and the friend's own piece
	// still waiting for its build's answer is refused as the Scrap key refuses it. The box's Yes is judged as the scrap
	// confirmation's is (OnScrapAccept: gone, a copy no longer admitted, or the player's own piece).
	[[nodiscard]] constexpr ScrapKey OnStoreKey(bool a_hostsCopy, bool a_editAllowed, bool a_wire, bool a_pending)
	{
		return OnScrapKey(a_hostsCopy, a_editAllowed, a_wire, a_pending);
	}

	// The notice for a key pressed on a copy something is asked of already: what is asked of it (the scrap or the store waits).
	[[nodiscard]] constexpr const char* PendingNotice(std::uint8_t a_pendingOp)
	{
		return a_pendingOp == Protocol::WorkshopRequestOp::kStore ? "workshop.shared.store_pending" : "workshop.shared.scrap_pending";
	}

	// ---- The settlement's own pieces at a host's settlement --------------------------------------------------

	// A settlement comes with pieces of its own (a bed, a water pump, a row of crops): references a plugin places, with the
	// same form id in every game, linked to the workbench as its workshop items. They are no copies (nothing made them
	// here), so the keys above send them the engine's way: a friend's Store put the host's settlement's bed into the friend's
	// own stored list (and its save), and a Scrap paid the friend for it, while it stood on in the host's game. Under the rule
	// they follow the host's pieces instead: the confirmation's Yes asks the host's game, naming the piece by its form id,
	// and nothing is stored or scrapped here; the host's game stores or scraps its own (its own tests deciding), and its
	// report takes ours away. Decided at the Yes, on the main thread, where the workbench's link and what is known of the
	// host's settlements can be read; the key and the confirmation before it are the engine's own, as for any piece.
	//
	// The junk a settlement starts with (a tyre, a fallen tree: only ever scrapped, linked to no workbench) is no such
	// piece: scrapped by whoever gets to it, as ever, and shared as a scrap of the world. Nor is an actor (a turret a plugin
	// placed): the host's game scraps no actor for a request.
	struct WorldPiece
	{
		bool plugin = false;       // a reference a plugin places (Protocol::IsShareableRef), and no actor
		bool linked = false;       // linked to a settlement's workbench as one of its workshop items
		bool loose = false;        // ...or linked to none, with a script on it, and one the host's game takes in (UnlinkedPiece.h)
		bool handsOver = false;    // the rule hands requests to a host's game (HandsOver, a host in the session)
		bool hostRuns = false;     // that settlement is known to be run by the host's game (SettlerRequests::HostRuns)
		bool editAllowed = false;  // the host's bSharedWorkshopEdit
		bool wire = false;         // a wire (the host's game serves no scrap or store of one)
		bool pending = false;      // something asked of it still waits for its answer
	};

	enum class WorldAccept : std::uint8_t
	{
		kEngine,         // not a piece of a settlement the host runs: the engine's own scrap or store, as before the rule
		kAsk,            // asked of the host's game; nothing is scrapped or stored here
		kRefuseEditOff,  // the host's bSharedWorkshopEdit is off: refused with a notice
		kRefuseWire,     // a wire: refused with a notice
		kRefusePending,  // asked already: refused with a notice until the answer comes
	};

	// What the confirmation's Yes does with a reference OnScrapAccept left to the engine (neither gone nor a copy). A loose piece
	// with a script (the dog house) is asked too: scrapped here, the host's game would leave it standing (OnWorldScrapped), as
	// only its own engine's scrap tells the scripts. Loose junk without one is the engine's, and goes everywhere by its report.
	[[nodiscard]] constexpr WorldAccept OnWorldAccept(const WorldPiece& a_piece)
	{
		if (!a_piece.plugin || !(a_piece.linked || a_piece.loose) || !a_piece.handsOver || !a_piece.hostRuns) {
			return WorldAccept::kEngine;
		}
		if (!a_piece.editAllowed) {
			return WorldAccept::kRefuseEditOff;
		}
		if (a_piece.wire) {
			return WorldAccept::kRefuseWire;
		}
		return a_piece.pending ? WorldAccept::kRefusePending : WorldAccept::kAsk;
	}

	// ---- A scrap of the world, in another game ------------------------------------------------------------------

	// A game told that a piece of the world itself was scrapped (or stored) in another game takes it from its own world
	// (WorkshopSync's TryScrapWorldRef). Junk goes by being switched off. A piece with a script on it (a crop, a bed, a water
	// pump: the workshop scripts count it) was left standing, since a bare switch-off tells those scripts nothing: so a
	// pre-placed crop the host stored stood on in the friend's game. Under the rule the host's world decides for the
	// settlements its game runs: what the host's game reports of a piece linked to the very workbench the report names is
	// taken out here in full, as our own engine's store would take it (the workbench's scripts told, off the grids, the
	// budget and the workbench, then switched off), scripted or not, and whether our engine's scrap test or only its store
	// test passes it (the host stored it; our Scrap may refuse a piece no recipe makes). Anyone else's report of a scripted
	// piece is left standing as before: only the host's game speaks for a settlement.
	enum class WorldScrapped : std::uint8_t
	{
		kSwitchOff,       // junk, or an unscripted piece: switched off, as ever
		kTakeOut,         // the host's settlement's own piece: taken out in full
		kNotScrappable,   // the game lets no player scrap (or, the host's, store) it: left standing
		kScripted,        // a script is on it and the report is not the host's of its settlement's piece: left standing
	};

	// a_hostsReport: the report is the host's game's, and the rule hands pieces over. Its settlement's own piece is one
	// linked here to the workbench the report names; a_canStore is asked only for such a piece. One loose here (the dog
	// house: UnlinkedPiece.h) is junk, switched off, unless a script is on it: then the host's word takes it out in full too.
	[[nodiscard]] constexpr WorldScrapped OnWorldScrapped(bool a_hostsReport, UnlinkedPiece::Link a_link, bool a_canScrap, bool a_canStore, bool a_scripted)
	{
		const bool hostsPiece = a_hostsReport && a_link == UnlinkedPiece::Link::kThisBench;
		if (!a_canScrap && !(hostsPiece && a_canStore)) {
			return WorldScrapped::kNotScrappable;
		}
		if (hostsPiece) {
			return WorldScrapped::kTakeOut;
		}
		if (a_scripted && a_hostsReport && a_link == UnlinkedPiece::Link::kNone) {
			return WorldScrapped::kTakeOut;
		}
		return a_scripted ? WorldScrapped::kScripted : WorldScrapped::kSwitchOff;
	}

	// ---- A wire's ends -----------------------------------------------------------------------------------

	// What a wire the friend's workshop mode just strung is: ours as ever (both ends our own pieces: reported as before), a
	// request (both ends copies of one builder's pieces, so the host's game can string it between its pieces), or mixed (one
	// end ours: nothing can string it in one game; taken off and refused). An end of ours that waits for the host's game
	// (WaitingOwn.h) becomes the host's piece: a wire of ours on it would be cut as it is taken over, so none is left on it, and
	// the player is told it can be strung once the host has been there (kWaits). To a piece that is ours for good it is mixed.
	// A piece the plugins placed at the host's settlement (kPlaced: the Castle's radio transmitter) is the same reference in
	// every game and the host's there, so a wire to it from one of the host's pieces is asked of the host too.
	enum class WireKind : std::uint8_t
	{
		kOwn,
		kRequest,
		kMixed,
		kWaits,
	};

	enum class WireEnd : std::uint8_t
	{
		kOurs,
		kWaits,
		kCopy,
		kPlaced,
	};

	// Whose a piece the plugins placed is at a settlement another player's game runs: that friend's (SettlementRunners.h), or with
	// none named the host's. A wire to it, or its id among their pieces, is never taken for the host's at a friend's.
	[[nodiscard]] constexpr std::uint32_t OwnerOfPlaced(std::uint32_t a_runner, std::uint32_t a_host) { return a_runner != 0 ? a_runner : a_host; }

	// a_sameBuilder: both ends one builder's (the host's: a placed piece at the host's settlement counts as the host's).
	[[nodiscard]] constexpr WireKind KindOfWire(WireEnd a_from, WireEnd a_to, bool a_sameBuilder)
	{
		if (a_from == WireEnd::kWaits || a_to == WireEnd::kWaits) {
			return a_from == WireEnd::kOurs || a_to == WireEnd::kOurs ? WireKind::kMixed : WireKind::kWaits;
		}
		const bool fromCopy = a_from == WireEnd::kCopy, toCopy = a_to == WireEnd::kCopy;
		if (!fromCopy && !toCopy && (a_from == WireEnd::kOurs || a_to == WireEnd::kOurs || !a_sameBuilder)) {
			return WireKind::kOwn;
		}
		return a_from != WireEnd::kOurs && a_to != WireEnd::kOurs && a_sameBuilder ? WireKind::kRequest : WireKind::kMixed;
	}

	// ---- The host's side -------------------------------------------------------------------------------------

	// The builds and wires the host's game made for friends, by the request they answered (who asked, its number, and what it
	// asked, all of it: a friend's game started anew numbers from 1 again, and its new request is not the old one). A friend's
	// game asks again a request whose answer it never heard (a link failure: Requests::LinkLost), and the request or its
	// answer may be the one that was lost: one made already is answered again with the piece it made, never made twice. A
	// refusal is not kept: asked again, it is judged again (nothing was made). The oldest go first past MAX_SERVED.
	class Served
	{
	public:
		static constexpr std::size_t MAX_SERVED = 1024;

		void Made(const Protocol::WorkshopRequest& a_request, std::uint32_t a_made)
		{
			if (a_made != 0) {
				Keep(a_request, Protocol::WorkshopAnswer::Why::kApplied, a_made);
			}
		}

		// The piece made for this very request before, or none.
		[[nodiscard]] std::optional<std::uint32_t> MadeFor(const Protocol::WorkshopRequest& a_request) const
		{
			const auto it = made.find(std::make_pair(a_request.playerId, a_request.seq));
			if (it == made.end() || !(it->second.request == a_request)) {
				return std::nullopt;
			}
			return it->second.piece;
		}

		// A scrap, a store, a move or a repair that ran, and how it went: asked again, it is answered so (one refused did not run,
		// and is judged again).
		struct Answer
		{
			Protocol::WorkshopAnswer::Why why = Protocol::WorkshopAnswer::Why::kApplied;
			std::uint32_t                 piece = 0;
		};

		void Ran(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why, std::uint32_t a_piece) { Keep(a_request, a_why, a_piece); }

		[[nodiscard]] std::optional<Answer> AnswerFor(const Protocol::WorkshopRequest& a_request) const
		{
			const auto it = made.find(std::make_pair(a_request.playerId, a_request.seq));
			if (it == made.end() || !(it->second.request == a_request)) {
				return std::nullopt;
			}
			return Answer{ it->second.why, it->second.piece };
		}

		// Whether the piece was made for another request: a second build like it, close by, is not that one.
		[[nodiscard]] bool GaveToAnother(std::uint32_t a_piece, const Protocol::WorkshopRequest& a_request) const
		{
			return std::ranges::any_of(made, [&](const auto& a_entry) {
				return a_entry.second.piece == a_piece && a_entry.second.request.op == Protocol::WorkshopRequestOp::kBuild && a_entry.first != std::make_pair(a_request.playerId, a_request.seq);
			});
		}

		[[nodiscard]] std::size_t Size() const { return made.size(); }

		void Clear()
		{
			made.clear();
			order.clear();
		}

	private:
		struct Entry
		{
			Protocol::WorkshopRequest     request;
			Protocol::WorkshopAnswer::Why why = Protocol::WorkshopAnswer::Why::kApplied;
			std::uint32_t                 piece = 0;
		};

		void Keep(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why, std::uint32_t a_piece)
		{
			const auto key = std::make_pair(a_request.playerId, a_request.seq);
			if (!made.contains(key)) {
				order.push_back(key);
			}
			made.insert_or_assign(key, Entry{ a_request, a_why, a_piece });
			while (order.size() > MAX_SERVED) {
				made.erase(order.front());
				order.erase(order.begin());
			}
		}

		std::map<std::pair<std::uint32_t, std::uint32_t>, Entry> made;
		std::vector<std::pair<std::uint32_t, std::uint32_t>>    order;
	};

	// What the host's game finds as a build or a wire is asked of it, before it makes one (WorkshopSync's OnRequest), for
	// AskedAgain.
	struct AgainFacts
	{
		bool                         beingMade = false;  // an equal request waits to be made (making)
		std::optional<std::uint32_t> served;             // Served::MadeFor: the piece made for this very request before
		bool                         servedStands = false;  // a reference stands under that id (not deleted, not disabled)...
		bool                         servedFits = false;    // ...of the request's base, at its workbench and its spot (a build; a wire: any)
		std::uint32_t                atSpot = 0;  // a build: a piece of ours (not a copy) of its base, at its workbench, at its spot
	};

	enum class Again : std::uint8_t
	{
		kNew,       // made now
		kWait,      // being made: answered once it is
		kMadeThen,  // answered applied with `piece`, never made twice
		kGone,      // made before and scrapped or stored since: answered "no such piece" (the friend's piece goes)
	};

	struct AgainVerdict
	{
		Again         what = Again::kNew;
		std::uint32_t piece = 0;
	};

	// A request asked again (the friend's link failed before the answer reached it, or before the request reached us), or
	// asked once more after our game reloaded or started again (Served is empty then). One being made is answered once it is.
	// One made already is answered with the piece made then, if a reference of its base still stands under that id at its
	// workbench and spot; one that does not (the id went to another piece after ours was deleted, or ours was moved) is gone.
	// A build with no memory of it whose piece of ours already stands at its spot (made before a reload or a restart, its
	// answer lost) is answered with that piece. Anything else is new.
	[[nodiscard]] constexpr AgainVerdict AskedAgain(std::uint8_t a_op, const AgainFacts& a_facts)
	{
		if (a_facts.beingMade) {
			return { Again::kWait, 0 };
		}
		if (a_facts.served) {
			return a_facts.servedStands && a_facts.servedFits ? AgainVerdict{ Again::kMadeThen, *a_facts.served } : AgainVerdict{ Again::kGone, 0 };
		}
		if (a_op == Protocol::WorkshopRequestOp::kBuild && a_facts.atSpot != 0) {
			return { Again::kMadeThen, a_facts.atSpot };
		}
		return { Again::kNew, 0 };
	}

	// What the host's game finds of a request, in the order it looks.
	struct Facts
	{
		bool benchKnown = false;   // the workbench is a workbench here
		bool hostOwned = false;    // ...of a settlement the host owns (the player's NPC or faction owns the workbench)
		bool benchLoaded = false;  // ...whose cell at the spot is loaded here
		bool benchOpened = false;  // ...with its workshop data (the engine makes it when its workshop is first opened: grids, deleted items)
		bool inWorkshopMode = false;
		bool objectKnown = false;  // a build: the object is in this game
		bool buildable = false;    // ...and one workshop mode builds
		bool inReach = false;      // ...and the spot within the workbench's reach
		bool endsKnown = false;    // a wire: both ends are references here
		bool endsAtBench = false;  // ...each one of this workbench's pieces, and neither a wire
		bool endsTakeWire = false;  // ...each one a piece a wire can end on (TakesWire)
		bool alreadyWired = false;  // ...and the workbench's grids already join the two (Joined)
		bool editAllowed = false;       // a scrap: the host's bSharedWorkshopEdit is on
		bool otherBenchOpen = false;    // ...workshop mode is open here at another workbench (its own build list would show this one's)
		bool targetKnown = false;       // ...the piece is a reference here, neither deleted nor disabled
		bool targetAtBench = false;     // ...one of this workbench's own pieces (not a copy, not the workbench, not a wire)
		bool targetScrappable = false;  // ...no actor, and one the engine's own scrap test lets a player scrap (WorkshopCanScrapRef)
		bool targetLoaded = false;      // ...with its 3D in (FinishDestroyItem takes a piece off the grids only then)
		bool targetStorable = false;    // a store: no actor, and one the engine's own store test lets a player store (CanStoreRef); scrappable is the scrap's
		bool targetHeld = false;        // ...and the host holds it in workshop mode (the placement item, grabbed)
		bool askerAway = false;         // the friend who asks is not at that settlement (AskerNear: where their game says they are)
		bool budgetFull = false;        // a build: the settlement's build budget is spent here (BudgetFull: the engine's own bar full)
	};

	// Whether a wire can end on a piece, by the engine's own rule (Workshop's wire filter, 2195584 in 1.11.240: the reference's
	// workshopPowerConnection actor value, else the WorkshopPowerConnection keyword). Both are its base's, so a copy reads as
	// its builder's piece. A light bulb (000560DF) has neither: no player strings a wire to one.
	[[nodiscard]] constexpr bool TakesWire(float a_powerConnection, bool a_powerKeyword)
	{
		return a_powerConnection != 0.0f || a_powerKeyword;
	}

	// Whether a workbench's grids already join two pieces: an edge between them, either way round (a wire, or a snap). The wire
	// filter refuses such a second end, so workshop mode never strings a second wire between the same two pieces.
	[[nodiscard]] inline bool Joined(std::span<const WorkshopPower::Grid> a_grids, std::uint32_t a_one, std::uint32_t a_other)
	{
		for (const auto& grid : a_grids) {
			for (const auto& edge : grid.edges) {
				if ((edge.node == a_one && edge.connection == a_other) || (edge.node == a_other && edge.connection == a_one)) {
					return true;
				}
			}
		}
		return false;
	}

	// What joins two pieces a workbench's grids join (Joined): each edge's connector between them, either way round, each
	// once (0, a snap's edge, included). A friend's wire refused as wired already is explained by these (#590's player strung
	// the same wire seven times, each refused so: what their game showed of the first one is the question).
	[[nodiscard]] inline std::vector<std::uint32_t> Joining(std::span<const WorkshopPower::Grid> a_grids, std::uint32_t a_one, std::uint32_t a_other)
	{
		std::vector<std::uint32_t> connectors;
		for (const auto& grid : a_grids) {
			for (const auto& edge : grid.edges) {
				if (((edge.node == a_one && edge.connection == a_other) || (edge.node == a_other && edge.connection == a_one)) && std::ranges::find(connectors, edge.connector) == connectors.end()) {
					connectors.push_back(edge.connector);
				}
			}
		}
		return connectors;
	}

	// What an edge's connector between two wired pieces is in the host's game, read for a wire refused as wired already.
	enum class Connector : std::uint8_t
	{
		kSnap,      // no connector: the two are snapped together, no wire between them
		kGone,      // a reference no more (missing, deleted or switched off): the grid names a wire that went (a stale edge)
		kNotWire,   // a reference that is no wire
		kCopy,      // our copy of a friend's piece (never on the host's grids: the audits' business)
		kUnshaped,  // our wire, its shape not readable yet (still being drawn, or an end loose): no friend's game takes it yet
		kWire,      // our wire, standing and drawn: reported again, so a friend's game that lost its copy draws it again
	};

	[[nodiscard]] constexpr Connector WhatJoins(std::uint32_t a_connector, bool a_found, bool a_gone, bool a_wire, bool a_copy, bool a_shaped)
	{
		if (a_connector == 0) {
			return Connector::kSnap;
		}
		if (!a_found || a_gone) {
			return Connector::kGone;
		}
		if (!a_wire) {
			return Connector::kNotWire;
		}
		if (a_copy) {
			return Connector::kCopy;
		}
		return a_shaped ? Connector::kWire : Connector::kUnshaped;
	}

	// A wire's report is sent again only for a standing wire of ours a friend's game can draw.
	[[nodiscard]] constexpr bool ReportsAgain(Connector a_what) { return a_what == Connector::kWire; }

	[[nodiscard]] constexpr const char* Name(Connector a_what)
	{
		switch (a_what) {
		case Connector::kSnap:
			return "snapped";
		case Connector::kGone:
			return "gone";
		case Connector::kNotWire:
			return "no wire";
		case Connector::kCopy:
			return "a copy";
		case Connector::kUnshaped:
			return "our wire, not drawn yet";
		case Connector::kWire:
			return "our wire";
		}
		return "?";
	}

	// A friend asks from the settlement itself: workshop mode opens only at its workbench, and a settlement's build area reaches
	// a few thousand units from it at most. A request whose asker is farther than this from the workbench, or somewhere we
	// can't place (another cell or worldspace, or not yet said), comes only from a modified game: refused (kOutOfReach). Judged
	// by where the asker's game says its player is, as every position check is.
	inline constexpr float PRESENCE_REACH = 16384.0f;

	[[nodiscard]] inline bool AskerNear(const std::optional<std::array<float, 3>>& a_asker, const std::array<float, 3>& a_bench)
	{
		if (!a_asker) {
			return false;
		}
		const float dx = (*a_asker)[0] - a_bench[0], dy = (*a_asker)[1] - a_bench[1], dz = (*a_asker)[2] - a_bench[2];
		return dx * dx + dy * dy + dz * dz <= PRESENCE_REACH * PRESENCE_REACH;  // NaN fails
	}

	// Whether a settlement's build budget is spent: either running total (triangles, draws) at its maximum, as the engine's own
	// bar shows it full and its workshop mode then builds nothing more. A maximum of 0 is none read: not judged.
	[[nodiscard]] constexpr bool BudgetFull(std::uint32_t a_triangles, std::uint32_t a_draws, std::uint32_t a_maxTriangles, std::uint32_t a_maxDraws)
	{
		return (a_maxTriangles != 0 && a_triangles >= a_maxTriangles) || (a_maxDraws != 0 && a_draws >= a_maxDraws);
	}

	// Why the request is refused, or none: it can be made.
	[[nodiscard]] constexpr std::optional<Why> Refusal(std::uint8_t a_op, const Facts& a_facts)
	{
		if (!a_facts.benchKnown || !a_facts.hostOwned) {
			return Why::kNotHostOwned;
		}
		if (!a_facts.benchLoaded) {
			return Why::kBenchNotLoaded;
		}
		if (!a_facts.benchOpened) {
			return Why::kBenchUnopened;  // no workshop data to add the piece to: the host opens the workshop once (it is made then)
		}
		if (a_facts.askerAway) {
			return Why::kOutOfReach;  // a friend asks from the settlement itself (workshop mode opens at its workbench): never from afar
		}
		if (a_op == Protocol::WorkshopRequestOp::kScrap) {
			if (!a_facts.editAllowed) {
				return Why::kNotAllowed;
			}
			if (a_facts.otherBenchOpen) {
				// The engine's scrap ends by filling workshop mode's own build list from the current workbench, which the bench scope
				// makes this one: the host's menu at the other settlement would then show this one's stock (and build from it for
				// free). Refused outright, not kept waiting: the friend presses again once the host is out of workshop mode.
				return Why::kHostBusy;
			}
			if (!a_facts.targetKnown || !a_facts.targetAtBench) {
				return Why::kNoSuchPiece;
			}
			if (!a_facts.targetScrappable) {
				return Why::kNotWorkshopItem;  // a settler, a companion, a piece with the scrap-block keyword: never from a request (crafted or mistranslated)
			}
			if (!a_facts.targetLoaded) {
				return Why::kBenchNotLoaded;  // the piece's 3D not in yet: its grid would keep naming a deleted reference
			}
			if (a_facts.targetHeld) {
				return Why::kPieceBusy;  // the engine's own scrap of a held piece cancels the hold first; a friend's request waits instead
			}
			return std::nullopt;
		}
		if (a_op == Protocol::WorkshopRequestOp::kStore) {
			if (!a_facts.editAllowed) {
				return Why::kNotAllowed;
			}
			if (a_facts.otherBenchOpen) {
				return Why::kHostBusy;  // as for a scrap: the engine's store ends by filling workshop mode's build list from this bench
			}
			if (!a_facts.targetKnown || !a_facts.targetAtBench) {
				return Why::kNoSuchPiece;
			}
			if (!a_facts.targetStorable) {
				return Why::kNotWorkshopItem;  // a settler, a companion: what the engine's own Store refuses, a request never stores
			}
			if (!a_facts.targetLoaded) {
				return Why::kBenchNotLoaded;  // its 3D not in yet: FinishDestroyItem takes a piece off the grids only then
			}
			if (a_facts.targetHeld) {
				return Why::kPieceBusy;
			}
			return std::nullopt;
		}
		if (a_op == Protocol::WorkshopRequestOp::kWire) {
			if (!a_facts.endsKnown || !a_facts.endsAtBench) {
				return Why::kNoSuchPiece;
			}
			if (!a_facts.endsTakeWire) {
				return Why::kNotWireEnd;  // workshop mode never strings one there: a friend's dev path or a modded game asked
			}
			if (a_facts.alreadyWired) {
				return Why::kAlreadyWired;  // two requests for the same wire (the friend's game asked twice before the first came back)
			}
			if (a_facts.targetHeld) {
				return Why::kPieceBusy;  // the host carries one of the ends: the wire would be strung to where that end happens to be now
			}
			return std::nullopt;
		}
		if (!a_facts.objectKnown || !a_facts.buildable) {
			return Why::kNotWorkshopItem;
		}
		if (!a_facts.inReach) {
			return Why::kOutOfReach;
		}
		if (a_facts.budgetFull) {
			return Why::kOverBudget;  // the settlement's build budget is spent: workshop mode builds nothing more there, for the host either
		}
		return std::nullopt;
	}

	// A piece made for a request is finished once its 3D is there. Nothing of the host's workshop mode holds a finish off
	// (building together is the point): the engine's "new item mode" byte, which MakeReferenceStatic reads, is 0 only while
	// a new piece is being placed and 1 otherwise, at idle too (read in 1.11.240: QNewItemMode is "byte == 0"), so it says
	// nothing about the host's hands, and the finish sets it to 0 for its own steps and puts it back (NewItemScope). One
	// whose 3D never comes is refused.
	inline constexpr auto MODEL_WAIT = 10s;  // the piece's 3D not there in this long: kFailed

	enum class Readiness : std::uint8_t
	{
		kReady,
		kWait,
		kNoModel,  // refused: the piece never got its 3D
	};

	[[nodiscard]] constexpr Readiness Ready(bool a_hasModel, Clock::duration a_waited)
	{
		if (!a_hasModel) {
			return a_waited >= MODEL_WAIT ? Readiness::kNoModel : Readiness::kWait;
		}
		return Readiness::kReady;
	}

	// The engine's own finish of a placed piece (Workshop::PlaceCurrentReference after the ghost is confirmed, 1.11.240), as
	// plain functions in its order. Skipped on purpose: the cost and the XP (the friend paid in its own workshop mode), the
	// stack parent (moving stacks only) and the moving-stack commit.
	enum class Step : std::uint8_t
	{
		kLink,       // Workshop::SetIsWorkshopItem(piece, true, bench): linked to the workbench, a special ref of its location
		kBudget,     // Workshop::Budget::AddObject: its triangles and draws into the settlement's budget
		kStatic,     // Workshop::MakeReferenceStatic: its havok body in the cell's world, scripts initialised, the loaded event, the power's initial state
		kFurniture,  // Workshop::SetFurnitureUsed(piece, false): its furniture markers free
		kSnap,       // Workshop::CheckSnappedPowerConnections: a conduit or a pylon snapped to a powered neighbour is connected
		kAddItem,    // Workshop::ExtraData::AddItem: its wireless connections (radiators)
		kTerminals,  // TerminalUtils::EstablishTerminalLinks: a terminal's links to its turrets
		kNavmesh,    // TESObjectREFR::UpdateDynamicNavmesh(true): its embedded navmesh in the settlement's
		kPower,      // Workshop::CalculatePowerRating(bench)
		kResources,  // Workshop::RecalculateResources(bench): food, water, defense, beds, power recounted
		kEvent,      // ItemPlacedEvent{bench, piece}: Papyrus registers it (OnWorkshopObjectPlaced), and our sink reports it as the host's own
	};

	inline constexpr std::array<Step, 11> FINISH_STEPS{ Step::kLink, Step::kBudget, Step::kStatic, Step::kFurniture, Step::kSnap, Step::kAddItem, Step::kTerminals,
		Step::kNavmesh, Step::kPower, Step::kResources, Step::kEvent };

	[[nodiscard]] constexpr const char* Name(Step a_step)
	{
		switch (a_step) {
		case Step::kLink:
			return "link";
		case Step::kBudget:
			return "budget";
		case Step::kStatic:
			return "static";
		case Step::kFurniture:
			return "furniture";
		case Step::kSnap:
			return "snap";
		case Step::kAddItem:
			return "addItem";
		case Step::kTerminals:
			return "terminals";
		case Step::kNavmesh:
			return "navmesh";
		case Step::kPower:
			return "power";
		case Step::kResources:
			return "resources";
		case Step::kEvent:
			return "event";
		}
		return "?";
	}

	// Runs the steps in order, with the workbench set as workshop mode's current one for all of them (the engine's steps read
	// it) and put back after, whatever happens in between. The Engine gives:
	//
	//   auto Bench()        an object that sets the current workbench and restores it when it goes out of scope
	//   void Do(Step)       one step (may throw: the rest are skipped, the bench restored)
	//
	// How many steps ran.
	template <class Engine>
	std::size_t Finish(Engine& a_engine)
	{
		std::size_t done = 0;
		[[maybe_unused]] const auto scope = a_engine.Bench();
		for (const auto step : FINISH_STEPS) {
			a_engine.Do(step);
			++done;
		}
		return done;
	}

	// ---- The host's wire for a friend -----------------------------------------------------------------------

	// The host's game strings a wire a friend asked for between two of its pieces: the rig-proven wswire path (the spline, the
	// grid connection, the bench link, the spline's 3D) plus what the engine's own wiring adds (the wire static, the bench's
	// power and resources, the placed event, and a radiator end's receivers gathered). The connection decides the ends' power:
	// Workshop::ExtraData::AddConnection merges the two grids and evaluates them at once, so a wired light is lit by it.
	//
	// The engine's own wiring does one more thing: Workshop::PlaceCurrentReference (1.11.240), for a placed spline, runs
	// PowerUtils::UpdateMovingWirelessItem on both ends right after AddConnection, then the totals. The call has two halves:
	//
	// - On a receiver end (a light, a beacon: PowerUtils::ItemIsPowerReceiver) it reconnects the end's wireless link. The
	//   engine runs it inside workshop mode, where a wired light still ends up lit; the host strings a friend's wire outside
	//   it, and there, on a receiver no radiator reaches, the call takes the end out of its grid's powered set and fires its
	//   PowerOff (the wired edge stays), and nothing turns it back on: the light a friend wired stayed dark on the host and on
	//   the friend's copy, with the grid saying powered (the rig, with the first version, which copied the engine's order).
	//   So a receiver end never gets the call (kEndWireless is never in WIRE_STEPS).
	// - On a radiator end (a pylon, a conduit: a PowerRadiation value) that takes no power itself, it gathers the receivers
	//   in its range that it doesn't reach yet (PowerUtils::GatherPotentialConnectionsAroundRadiator) and connects each one
	//   (ConnectToRadiator). A receiver placed in range of a radiator that stood on an unpowered grid with another receiver
	//   isn't always connected when it is placed; in the host's own workshop mode the wire to the radiator connects it. Left
	//   out, the host's light under a pylon a friend wired stayed dark in both games (the rig's sharedws-power check,
	//   2026-11-24: the light was on no grid while a bulb placed earlier was on the pylon's). So a radiator end gets the call
	//   (kRadiatorWireless), after the connection: it adds receivers and their power and decides nothing of the end's own.
	enum class WireStep : std::uint8_t
	{
		kLink,              // Workshop::SetIsWorkshopItem(wire, true, bench): the bench link, a special ref of its location
		kSpline,            // SplineUtils::ConnectSpline(from, to, wire): the wire's ends
		kShape,             // the workshop's wire shaping (+38DB50): placed between its ends, its spline set from them
		kConnect,           // Workshop::ExtraData::AddConnection(from, to, wire): the grids merged and their power evaluated
		kRadiatorWireless,  // PowerUtils::UpdateMovingWirelessItem on each end that radiates and takes no power (GathersReceivers)
		kCount,             // its budget counted once its spline is drawn (WorkshopSync's CountWiresLater: no 3D yet)
		kRebuild,           // the spline's 3D rebuilt (queued)
		kStatic,            // Workshop::MakeReferenceStatic(wire)
		kResources,         // Workshop::CalculatePowerRating and RecalculateResources(bench): the totals recounted (no grid evaluated)
		kEvent,             // ItemPlacedEvent{bench, wire}
		kEndWireless,       // PowerUtils::UpdateMovingWirelessItem on a receiver end: here it unpowers the light (never in WIRE_STEPS)
	};

	inline constexpr std::array<WireStep, 10> WIRE_STEPS{ WireStep::kLink, WireStep::kSpline, WireStep::kShape, WireStep::kConnect, WireStep::kRadiatorWireless,
		WireStep::kCount, WireStep::kRebuild, WireStep::kStatic, WireStep::kResources, WireStep::kEvent };

	[[nodiscard]] constexpr const char* Name(WireStep a_step)
	{
		switch (a_step) {
		case WireStep::kLink:
			return "link";
		case WireStep::kSpline:
			return "spline";
		case WireStep::kShape:
			return "shape";
		case WireStep::kConnect:
			return "connect";
		case WireStep::kRadiatorWireless:
			return "radiators";
		case WireStep::kCount:
			return "count";
		case WireStep::kRebuild:
			return "rebuild";
		case WireStep::kStatic:
			return "static";
		case WireStep::kResources:
			return "resources";
		case WireStep::kEvent:
			return "event";
		case WireStep::kEndWireless:
			return "endWireless";
		}
		return "?";
	}

	// A host's wire for a friend taken off the budget (scrapped, stored, or off its ends for a while) before CountWiresLater
	// counted it: Workshop::Budget::RemoveObject (+3905A0, ID 2195108) takes off what the wire's drawn 3D holds whether or not
	// Budget::AddObject (+3903E0, ID 2195107) ever added it, so a wire still waiting to be counted would drift the settlement's
	// budget down by one wire each time. What the budget gets, by whether the wire still waits (a_waiting) and whether the
	// removal is the engine's own (a_engine: Workshop::DestroyItem, +393220, ID 2195122, as the engine's scrap and store take a
	// piece's wires with it (+393660, ID 2195123), notifies the destroyed event and then removes the wire from the budget, which
	// we can't skip):
	enum class WireUncount : std::uint8_t
	{
		kRemove,      // counted already: taken out
		kSkip,        // never counted, and the removal is ours (Unbuild): nothing taken out, and the wait for it dropped
		kCountFirst,  // never counted, and the engine removes it: counted at its destroyed event, so the removal after nets to nothing
	};

	[[nodiscard]] constexpr WireUncount Uncount(bool a_waiting, bool a_engine)
	{
		if (!a_waiting) {
			return WireUncount::kRemove;
		}
		return a_engine ? WireUncount::kCountFirst : WireUncount::kSkip;
	}

	// Whether a wire's destroyed event counts it in the budget (kCountFirst). Not while our own removal of that very wire runs
	// (a_ours: WorkshopSync's RemoveWire raises the event itself, then takes the wire out with Unbuild): the wire stays waiting
	// for Unbuild's kSkip, so nothing is added to one set of totals and taken from another.
	[[nodiscard]] constexpr bool CountsAtDestroyed(bool a_waiting, bool a_ours)
	{
		return !a_ours && Uncount(a_waiting, true) == WireUncount::kCountFirst;
	}

	// Whether a wire's end gets the engine's wireless update after the connection (kRadiatorWireless): one that radiates power
	// (a pylon, a conduit) and takes none itself, so the call's receiver half, which unpowers a wired receiver outside
	// workshop mode, never runs on it. A generator (no radiation), a light or a beacon (receivers) is left as the connection
	// left it.
	[[nodiscard]] constexpr bool GathersReceivers(bool a_radiates, bool a_receiver)
	{
		return a_radiates && !a_receiver;
	}

	// Whether a step decides an end's power on its own (after the connection, it undoes what the connection decided).
	[[nodiscard]] constexpr bool DecidesEndPower(WireStep a_step)
	{
		return a_step == WireStep::kEndWireless;
	}

	// Whether an order strings a wire that keeps the power the connection gave its ends: the spline before the connection, the
	// connection once, and nothing after it that decides an end's power; the radiators' receivers, the totals and the event
	// after the connection.
	[[nodiscard]] constexpr bool KeepsEndPower(std::span<const WireStep> a_steps)
	{
		bool spline = false;
		bool connected = false;
		for (const auto step : a_steps) {
			if (step == WireStep::kSpline) {
				spline = true;
			} else if (step == WireStep::kConnect) {
				if (connected || !spline) {
					return false;
				}
				connected = true;
			} else if ((step == WireStep::kResources || step == WireStep::kEvent || step == WireStep::kRadiatorWireless) && !connected) {
				return false;
			} else if (DecidesEndPower(step) && connected) {
				return false;
			}
		}
		return connected;
	}

	// Whether an order gathers a radiator end's receivers as the engine's own wiring does: once, after the connection (before
	// it the radiator's grid isn't the generator's yet) and before the totals (so the bench's power counts what it gathered).
	[[nodiscard]] constexpr bool GathersAfterConnect(std::span<const WireStep> a_steps)
	{
		bool connected = false;
		bool gathered = false;
		for (const auto step : a_steps) {
			if (step == WireStep::kConnect) {
				connected = true;
			} else if (step == WireStep::kRadiatorWireless) {
				if (!connected || gathered) {
					return false;
				}
				gathered = true;
			} else if (step == WireStep::kResources && !gathered) {
				return false;
			}
		}
		return gathered;
	}

	// How thick a wire is drawn. The engine's own wiring makes each at 1.5 (+384013 as a wire is loaded between its ends, +392ACB as
	// one is taken in hand). The workshop's shaping (+38DB50) names no thickness, and a wire with no spline data yet then keeps what
	// its constructor gives it, 10 (ExtraBendableSplineParams, +2B0F40, ID 2191391): a thick bar (GitHub #1521).
	inline constexpr float WIRE_THICKNESS = 1.5f;
	inline constexpr float UNSET_WIRE_THICKNESS = 10.0f;

	// How thick to draw a wire that says a_thickness: one nobody gave a thickness, as a friend's wire had before #1521, as any other.
	[[nodiscard]] constexpr float WireThickness(float a_thickness)
	{
		return a_thickness == UNSET_WIRE_THICKNESS ? WIRE_THICKNESS : a_thickness;
	}

	// Whether an order gives the wire its shape as the engine's own wiring does: once, after its ends are known (the spline)
	// and before its 3D is rebuilt and it is made static (MakeReferenceStatic moves it into the cell where the shaping put
	// it). ConnectSpline (+38DFE0) only links the ends; with no spline extra the wire's half-extent is zero and
	// RebuildBendableSpline (+512700) builds nothing: a wire strung outside workshop mode whose 3D loaded before its links
	// got no shape ever (the engine's Load3D fallback, +50B284, shapes only one whose links already resolve).
	[[nodiscard]] constexpr bool ShapesBetweenEnds(std::span<const WireStep> a_steps)
	{
		bool spline = false;
		bool shaped = false;
		for (const auto step : a_steps) {
			if (step == WireStep::kSpline) {
				spline = true;
			} else if (step == WireStep::kShape) {
				if (!spline || shaped) {
					return false;
				}
				shaped = true;
			} else if ((step == WireStep::kRebuild || step == WireStep::kStatic) && !shaped) {
				return false;
			}
		}
		return shaped;
	}

	// Strings the wire: WIRE_STEPS in order, with the workbench set as workshop mode's current one for all of them and put
	// back after (the Engine as for Finish, its Do taking a WireStep). How many steps ran.
	template <class Engine>
	std::size_t StringWire(Engine& a_engine)
	{
		static_assert(KeepsEndPower(WIRE_STEPS));
		static_assert(GathersAfterConnect(WIRE_STEPS));
		static_assert(ShapesBetweenEnds(WIRE_STEPS));
		std::size_t done = 0;
		[[maybe_unused]] const auto scope = a_engine.Bench();
		for (const auto step : WIRE_STEPS) {
			a_engine.Do(step);
			++done;
		}
		return done;
	}

	// ---- The host's scrap for a friend --------------------------------------------------------------------

	// The host's game scraps its piece for a friend with the engine's own scrap, Workshop::ScrapReference (1.11.240: 2195125),
	// one call: it disables the piece, takes it off the workbench's grids and destroys the wires strung to it, each with its
	// own destroyed event (what the host's sink reports, so the friends' copies go), clears its snaps and stacked children,
	// works the yield out from the piece's recipe (half its components, floored, more with Scrapper: the host's perks) and puts
	// it in the workbench, unlinks the piece, recounts the bench, takes it out of the budget, notifies ItemDestroyedEvent
	// (Papyrus) and deletes it. It reads workshop mode's current workbench for the yield's container, the grids and the
	// recount, and the budget's globals: so the call sits inside the bench scope and the budget scope (as the finish does),
	// with the yield left to the engine (a null rewards pointer makes it compute them; an empty array would give nothing).
	enum class ScrapStep : std::uint8_t
	{
		kBench,   // the bench scope: workshop mode's current workbench set to the piece's
		kBudget,  // the budget scope: the bench's own totals loaded, and written back after
		kScrap,   // Workshop::ScrapReference(context, piece, nullptr)
	};

	inline constexpr std::array<ScrapStep, 3> SCRAP_STEPS{ ScrapStep::kBench, ScrapStep::kBudget, ScrapStep::kScrap };

	[[nodiscard]] constexpr const char* Name(ScrapStep a_step)
	{
		switch (a_step) {
		case ScrapStep::kBench:
			return "bench";
		case ScrapStep::kBudget:
			return "budget";
		case ScrapStep::kScrap:
			return "scrap";
		}
		return "?";
	}

	// ---- The host's store for a friend --------------------------------------------------------------------

	// The host's game stores its piece for a friend with the engine's own store, Workshop::DestroyItem (1.11.240: 2195122) with
	// its store flag, one call: it adds the piece's base to the current workbench's stored list (ExtraData::AddDeletedItem: what
	// the build menu shows as "stored", placed again free), takes the piece off the grids and destroys the wires strung to it
	// (FinishDestroyItem, as a scrap), puts a container piece's contents in the workbench, unlinks the piece, recounts the
	// bench, notifies ItemDestroyedEvent (Papyrus; the host's sink reports it, so the friends' copies go), takes it out of the
	// budget and deletes it. It reads workshop mode's current workbench for the stored list, the grids and the recount, and the
	// budget's globals: so the call sits inside the bench scope and the budget scope, as a scrap does. Quiet: the store's sound
	// is the friend's to hear, not the host's (the friend's game plays it when the host's answer comes). Before it, what the
	// engine's own store does first (the store box's Yes, Workshop::RequestStoreCallback::Run): a terminal's holotape is taken
	// out and given to the player (Workshop::FindAndRemoveHolotapeFromTerminal, 1.11.240: 2195190; nothing for a piece that is
	// no terminal or holds none), or the tape would go with the terminal; the host's own scrap does the same inside
	// Workshop::ScrapReference.
	enum class StoreStep : std::uint8_t
	{
		kBench,     // the bench scope: workshop mode's current workbench set to the piece's
		kBudget,    // the budget scope: the bench's own totals loaded, and written back after
		kHolotape,  // Workshop::FindAndRemoveHolotapeFromTerminal(piece): a terminal's holotape to the host's player
		kStore,     // Workshop::DestroyItem(context, piece, store = true, onlyDisconnect = false, quiet = true)
	};

	inline constexpr std::array<StoreStep, 4> STORE_STEPS{ StoreStep::kBench, StoreStep::kBudget, StoreStep::kHolotape, StoreStep::kStore };

	[[nodiscard]] constexpr const char* Name(StoreStep a_step)
	{
		switch (a_step) {
		case StoreStep::kBench:
			return "bench";
		case StoreStep::kBudget:
			return "budget";
		case StoreStep::kHolotape:
			return "holotape";
		case StoreStep::kStore:
			return "store";
		}
		return "?";
	}

	// ---- A held wire's status -----------------------------------------------------------------------------

	// What the engine's spline status (1.11.240: Workshop's 2195059, run by the placement update each frame a wire is held)
	// left in the byte Workshop::CanPlaceItem reads: 1, the wire may be put down; else why not. Named for the logs and the rig.
	[[nodiscard]] constexpr const char* WireStatusName(std::uint8_t a_status)
	{
		switch (a_status) {
		case 1:
			return "ok";
		case 2:
			return "no-end";  // no second end the wire pick's filter passed, or it is the first end
		case 3:
			return "blocked";  // the engine's cast along the wire met something between the ends
		case 6:
			return "too-long";
		case 8:
			return "already-wired";  // the first end's power links already hold the target
		default:
			return "other";
		}
	}

	// ---- The engine's scrap test -------------------------------------------------------------------------

	// WorkshopCanScrapRef (1.11.240: 2194959, +384910) as the engine reads it, for the logs and `wsmode scraptest`: what it
	// finds of the reference, and which test refused it. Read in full with cdb; the order below is the engine's.
	struct ScrapFacts
	{
		bool base = false;            // the reference has a base object
		bool blockKeyword = false;    // ...the scrap block keyword (the engine's [430f7400]): never scrapped
		bool inventoryType = false;   // the base is an armor, a misc item or a weapon
		bool loose = false;           // not a projectile, and TESContainer::ContainerCanHoldForm(base): a thing one carries
		bool recipe = false;          // the base's inGameFormFlags bit 0 (an actor's: its actor base's). The only setter is
		                              // BGSConstructibleObject::InitItemImpl: a recipe makes it (or a form list one makes)
		bool miscComponents = false;  // a misc item with components
		bool objectInstance = false;  // the reference's extra data has an object instance (kObjectInstance, 0x35)
	};

	enum class ScrapFail : std::uint8_t
	{
		kNone,          // scrapped: the engine's confirmation opens
		kNoBase,
		kBlockKeyword,
		kLoose,         // asked with the flag: a thing one carries is never scrapped that way
		kLooseNotItem,  // asked without it: a thing one carries that is no armor, misc item or weapon
		kNoRecipe,      // nothing makes the base (no recipe, no components, no object instance): every wire's case, in any game
	};

	[[nodiscard]] constexpr ScrapFail ScrapRefusal(const ScrapFacts& a_facts, bool a_flag)
	{
		if (!a_facts.base) {
			return ScrapFail::kNoBase;
		}
		if (a_facts.blockKeyword) {
			return ScrapFail::kBlockKeyword;
		}
		if (a_flag ? a_facts.loose : (a_facts.loose && !a_facts.inventoryType)) {
			return a_flag ? ScrapFail::kLoose : ScrapFail::kLooseNotItem;
		}
		if (a_facts.recipe || a_facts.miscComponents) {
			return ScrapFail::kNone;
		}
		if (a_facts.loose && !a_flag && a_facts.objectInstance) {
			return ScrapFail::kNone;
		}
		return ScrapFail::kNoRecipe;
	}

	[[nodiscard]] constexpr const char* ScrapFailName(ScrapFail a_fail)
	{
		switch (a_fail) {
		case ScrapFail::kNone:
			return "none";
		case ScrapFail::kNoBase:
			return "base";
		case ScrapFail::kBlockKeyword:
			return "blockKeyword";
		case ScrapFail::kLoose:
			return "loose";
		case ScrapFail::kLooseNotItem:
			return "looseNotItem";
		case ScrapFail::kNoRecipe:
			return "recipe";
		}
		return "?";
	}

	// ---- The budget's totals -----------------------------------------------------------------------------

	// Whether the engine's budget totals are the workbench's own right now, so an add or remove may use them as they are:
	// workshop mode is open, and the workbench the engine itself holds as current (a_engineBench: what it had before any
	// scope of ours set the piece's bench there; 0 outside workshop mode) is this one. Otherwise the totals are another
	// settlement's, or 0 after a load, and must be loaded from the bench first (WorkshopSync's BudgetScope).
	[[nodiscard]] constexpr bool BudgetLive(std::uint32_t a_engineBench, std::uint32_t a_bench, bool a_menuOpen)
	{
		return a_menuOpen && a_engineBench != 0 && a_engineBench == a_bench;
	}

	// ---- The friend's grids -------------------------------------------------------------------------------

	// The in-session pieces of ours (adopted as copies, or wires taken off) that the grids still name: none may. Sorted, each
	// once.
	[[nodiscard]] inline std::vector<std::uint32_t> Strays(std::span<const WorkshopPower::Grid> a_grids, const std::set<std::uint32_t>& a_made)
	{
		return WorkshopPower::NamedWhere(a_grids, [&](std::uint32_t a_id) { return a_made.contains(a_id); });
	}
}
