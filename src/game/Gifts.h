#pragma once

#include "Protocol.h"

#include "game/GiftBook.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Giving weapons and armor through a container (the host's bContainerGifts). GiftBook.h holds the rules (what a put, a
// take, an offer, a grant and a reload do); this is its engine: what a container and our player hold, a gift's copy put
// in or taken out of the container whose menu is open, and our player's take held back until the server grants it.
//
// The engine's own inventory changes made here are kept out of WorldSync's watch (Applying), and judged by OwnGear (a
// gift's copy only ever in a container, our player's take only ever theirs). Our player's moves come from WorldSync's
// event watch (OnMoved) and wait in an inbox for the main thread, which reads it before anything else here looks at the
// container. Main thread only, but for the entry points that say otherwise.
namespace Gifts
{
	// a_ref's weapons and armor, stack by stack in the engine's order (a_base 0: every base's); null: it has no inventory to read.
	// Any thread: whether one was lent (Stack::lent) is left out, which only the main thread knows (FrameLoans::IsLentItem).
	[[nodiscard]] std::optional<std::vector<GiftBook::Stack>> ReadStacks(RE::TESObjectREFR* a_ref, std::uint32_t a_base);

	// Main thread: a_holder's weapons and armor without our copies of gifts, and with what a friend lent marked. None: it has no
	// inventory to read, or which are copies can't be told yet.
	[[nodiscard]] std::optional<std::vector<GiftBook::Stack>> OwnStacks(std::uint32_t a_holder);

	// Main thread: all of a_holder's stacks of a base (0: every base) in the engine's order, copies of gifts too.
	[[nodiscard]] std::optional<std::vector<GiftBook::Stack>> AllStacks(std::uint32_t a_holder, std::uint32_t a_base);

	// Main thread: how many of that kind a_holder has without our copies of gifts. None: it can't be told now.
	[[nodiscard]] std::optional<std::int64_t> OwnCount(std::uint32_t a_holder, const Protocol::GearEntry& a_entry);

	// Main thread: GiftBook::Client::Touches.
	[[nodiscard]] bool Touches(std::uint32_t a_holder, const GiftBook::Class& a_class);

	// ---- the session (Session.cpp) ------------------------------------------------------------------------

	// We were welcomed as a_playerId in a_sessionId; a_rule: the host's bContainerGifts.
	void OnWelcome(std::uint32_t a_playerId, std::uint64_t a_sessionId, bool a_rule);

	// What our player gave and nobody has taken yet, and all of it asked back at once, wherever it lies (the menu's button).
	[[nodiscard]] std::size_t Own();
	void                      TakeHome();

	// Every frame in the world outside a session: a container that holds gifts in our player's session says so when they
	// look into it (GiftNotes.h), as its menu does.
	void AloneFrame();

	// The server's messages about gifts (a drop with a holder; a loose drop's are Drops'). OnPlaced: false when the drop is
	// Drops' to handle (a loose one, a gift whose container went among them, unless our take of it waits: Claiming). OnGone:
	// false when the drop is no gift we know of (Drops' to handle).
	bool OnPlaced(const Protocol::DroppedItem& a_drop);
	bool OnGone(const Protocol::DropGone& a_gone);
	void OnList(const Protocol::DropList& a_list);

	// Our take of the gift waits for its answer: the drop is ours to settle, even lying loose (Session keeps it from Drops).
	[[nodiscard]] bool Claiming(std::uint32_t a_dropId);

	// Once, with the game's data ready: the view closes as its container's cell detaches.
	void Install();

	// Main thread: we are about to move our player far away: our copies leave the container the quick list shows.
	void Travelling();

	// Every frame while welcomed and in the game.
	void Frame();

	std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// Before a save or a load (no copy is saved), and after a load.
	void BeforeSaveOrLoad();
	void OnGameLoaded();

	// The session ended: our copies leave the container, and all but our record (Drops') is forgotten. Nothing is given back.
	void Reset();

	// ---- the container menu and WorldSync (any thread: posted or kept for the main thread) ---------------------

	void OnMenuShown(RE::ObjectRefHandle a_container);
	void OnMenuClosed();

	// Our player moved a_count of a_base between their inventory and a_holder (+: put in, -: taken out).
	void OnMoved(std::uint32_t a_holder, std::uint32_t a_base, std::int32_t a_count);

	// Someone or something else took a_count of a_base out of a_holder (the event comes before the item has left, with the
	// container's inventory locked: only noted here).
	void OnMovedAway(std::uint32_t a_holder, std::uint32_t a_base, std::int32_t a_count);

	// Whether this thread is making one of Gifts' own inventory changes (WorldSync's ContainerWatcher leaves them out).
	[[nodiscard]] bool Applying();

	// Main thread: a_ref, a container, is about to go from our world, or to have what it holds moved out (our copy of a
	// friend's built piece deleted, our own piece scrapped at a friend's request, a piece of the world a friend scrapped): if
	// our view shows it, our copies of the gifts in it leave it first, so none of them goes with what it holds (to our
	// player's pockets, or to a workbench).
	void ContainerGoing(std::uint32_t a_ref);

	// Main thread: a weapon or armor our player puts in a_holder is given (the host's rule on, and a gift's place): WorldSync
	// says no "stays in your game only" hint for it.
	[[nodiscard]] bool GivesIn(std::uint32_t a_holder);

	// For `net status`.
	[[nodiscard]] std::string Describe();

	// The dev channel's `gifts` (docs/DEV-CHANNEL.md): status; list; `view <ref>` / `close` (what the container menu's show
	// and close do, without the menu); `count <ref> <item>`; `take <ref> <item> [count]` / `put <ref> <item> [count]` (a
	// transfer between our player and the container, as the menu makes one).
	[[nodiscard]] std::string Command(std::string_view a_args);
}
