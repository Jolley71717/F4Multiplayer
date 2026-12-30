#include "game/Drops.h"

#include "game/CharacterBinding.h"
#include "game/DropBook.h"
#include "game/EngineRefs.h"
#include "game/Equipment.h"
#include "game/FrameLoans.h"
#include "game/Hud.h"
#include "game/ItemCopies.h"
#include "game/OpenMenus.h"
#include "game/Papyrus.h"
#include "game/RecordHistory.h"
#include "game/RefTag.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/Spawns.h"
#include "game/StandInGear.h"
#include "net/Identity.h"
#include "IniFile.h"
#include "Text.h"

#include <algorithm>
#include <iterator>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace Drops
{
	namespace
	{
		using namespace std::chrono_literals;
		using Clock = DropBook::Clock;

		// A copy stands while our player is this near where its item lies (well inside the cells the game has loaded
		// around them), and goes once they are farther than REMOVE_RANGE (it is placed again when they come back).
		constexpr float PLACE_RANGE = 5000.0f;
		constexpr float REMOVE_RANGE = 7000.0f;
		// Where an item our player dropped is looked for when the engine's event names no reference.
		constexpr float FIND_RADIUS = 400.0f;
		// A copy is placed hidden and shown once the script call blocking its activation has run (it is queued to the script
		// VM, which says when it has): never a moment in which Take would pick it up without asking. One whose call hasn't
		// run by BLOCK_WAIT goes (it is placed again).
		constexpr auto  BLOCK_WAIT = 5s;
		constexpr auto  PLACE_EVERY = 500ms;
		constexpr int   PLACE_PER_FRAME = 2;
		// A granted take is checked the frames after: our player's inventory has the item, or it is tried again, then given
		// back to the session.
		constexpr int TAKE_TRIES = 4;
		constexpr auto TAKE_EVERY = 250ms;
		constexpr std::size_t MAX_PENDING = 32;
		constexpr std::size_t MAX_INBOX = 64;
		constexpr std::uint32_t LOGGED = 40;  // lines about single drops a session (the counters go on)

		// ---- the engine's events (any thread) ----

		struct Left
		{
			std::uint32_t base = 0;
			std::int32_t  count = 0;
			std::uint32_t ref = 0;
			bool          inMenu = false;  // the Pip-Boy or the console was open: where items are dropped
		};
		std::mutex                 inboxLock;
		std::vector<Left>          leftInbox;
		std::vector<std::uint32_t> activatedInbox;
		std::vector<std::uint32_t> equippedInbox;  // bases our player equipped, or used up (food, a stim)
		std::vector<std::uint32_t> blockedInbox;   // our copies (form IDs) whose activation is blocked now (the VM's threads)
		std::vector<std::uint32_t> scrappedInbox;  // our copies (form IDs) the workshop's scrap event named
		// What the workshop took away (any reference, with its workbench), and what came into a container from nothing while
		// workshop mode was up: what a scrap of our copy put in the workbench (DropBook::ScrapYields).
		struct Destroyed
		{
			std::uint32_t     ref = 0;
			std::uint32_t     bench = 0;
			Clock::time_point at{};
		};
		struct Added
		{
			std::uint32_t     container = 0;
			std::uint32_t     base = 0;
			std::int32_t      count = 0;
			Clock::time_point at{};
		};
		std::vector<Destroyed>     destroyedInbox;
		std::vector<Added>         addedInbox;
		std::atomic<bool>          workshopUp{ false };  // workshop mode up, or closed within SCRAP_GRACE (the main thread says)
		// Our copies' form IDs as of the last frame, for the workshop's event sinks (any thread): a copy is never reported as
		// a workshop piece, and its scrap comes here.
		std::unordered_set<std::uint32_t> copyRefIds;  // under inboxLock
		std::atomic<bool>          listening{ false };  // welcomed: our player's drops are the session's
		std::atomic<bool>          keptInContainer{ false };
		std::atomic<bool>          devDrop{ false };

		// ---- the record (the co-save's thread too) ----

		std::mutex                recordLock;
		DropBook::Record          record;
		CharacterBinding::World   world;  // whose world it is: said with the record, kept in the co-save ('CHAR')
		RecordHistory             history;           // what each of this world's saves held (its file: historyPath; empty: none kept)
		std::filesystem::path     historyPath;
		std::optional<std::int64_t> loadedWritten;   // when the save being loaded was written

		std::int64_t UnixNow() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

		// Under recordLock: our world is saved, or loaded, as it is now.
		void NoteHistory()
		{
			if (!historyPath.empty() && history.Note(UnixNow(), record.Save()) && !IniFile::WriteWhole(historyPath, history.Save())) {
				REX::WARN("Drops: can't write {}: a save made without the mod won't know of the items given", historyPath.filename().string());
			}
		}

		// A random number for a fresh world key (under recordLock).
		std::uint64_t WorldRandom()
		{
			static std::mt19937_64 random{ (std::uint64_t{ std::random_device{}() } << 32) | std::random_device{}() };
			return random();
		}

		// ---- main thread ----

		std::uint32_t localId = 0;

		// An item our player dropped, from the drop until the server's answer.
		struct Pending
		{
			RE::ObjectRefHandle ref;
			std::uint32_t       refId = 0;
			std::uint32_t       base = 0;
			std::int32_t        count = 0;
			std::uint64_t       nonce = 0;
			Clock::time_point   droppedAt{};
			Clock::time_point   movedAt{};
			RE::NiPoint3        last{};
			bool                reported = false;
			bool                pickedUp = false;  // a plugin's reference our player picked up this session (PlacedPickups): it makes way by OwnGear kOwnDrop
			// Made way already, before the server's answer, as our player left it (DropBook::SettleOf): `item` is what was
			// reported, given back to our world if the server refuses it or the session ends first.
			bool                   madeWay = false;
			Protocol::DroppedItem  item{};
			bool                   cellSeenAttached = false;  // its cell read as attached at some look (DropBook::Leaving)
		};
		std::vector<Pending> pending;

		// What lies in the session, as the server says.
		std::map<std::uint32_t, Protocol::DroppedItem> lying;
		std::vector<Protocol::DroppedItem>             listing;  // a kDropList's packets until its last

		// Our copies of what lies there, by drop ID.
		struct Copy
		{
			RE::ObjectRefHandle ref;
			std::uint32_t       refId = 0;
			Clock::time_point   placedAt{};
			bool                blocked = false;  // its activation is (the VM ran the call)
			bool                shown = false;
		};
		std::unordered_map<std::uint32_t, Copy> copies;
		std::unordered_set<std::uint32_t>       unplaceable;  // an item with a base or a mod this game lacks
		std::set<std::pair<std::uint32_t, std::uint8_t>> refusedKinds;  // (player, item kind) of drops no drop gives, said once each

		DropBook::Claims claims;
		// Copies our player scrapped in workshop mode, claimed as their take until the server answers.
		DropBook::Scraps  scraps;
		Clock::time_point lastWorkshop{};  // when workshop mode was last seen up
		// What our scraps put in their workbenches, to take back out of one lost to a friend's claim: yields known while the
		// answer waits, and scraps lost before their yield was known.
		DropBook::ScrapYields                                     yields;
		std::unordered_map<std::uint32_t, DropBook::ScrapYields::Yield> yieldsKept;
		std::unordered_set<std::uint32_t>                         lostScraps;
		// ... and each lost scrap's item, as the session had it: an item stored whole comes out of the workbench as that item.
		std::unordered_map<std::uint32_t, Protocol::DroppedItem>  lostItems;
		constexpr auto                                            SCRAP_GRACE = std::chrono::seconds(1);  // the menu may close in the frame of the scrap
		// Our drops swapped for a copy that the server hasn't said lie there yet: given back to our world if we leave first.
		DropBook::Unconfirmed unconfirmed;
		bool                  devLosePlaced = false;  // dev only: the next kPlaced isn't sent (as one lost with the link)
		// Copies our player picked up although their activation should have been blocked: claimed as any take, and taken
		// out of their inventory again if someone else gets it.
		std::unordered_set<std::uint32_t> pickedUnblocked;

		// A take the server granted us, being finished.
		struct Take
		{
			std::uint32_t       dropId = 0;
			RE::ObjectRefHandle ref;
			std::uint32_t       refId = 0;
			std::uint32_t       base = 0;
			std::int32_t        count = 0;
			std::uint32_t       before = 0;
			int                 tries = 0;
			Clock::time_point   placedAt{};
			Clock::time_point   triedAt{};
			bool                pickedUp = false;  // our copy left the world inside our player's own pickup of it (PickUp): in their inventory
		};
		std::optional<Take> taking;
		// Grants to our player that came while `taking` held another drop's take: each started once the take before it is over
		// (DropBook::GrantsWaiting). Their copies stay placed (and blocked) meanwhile.
		DropBook::GrantsWaiting grantsWaiting;

		// What lay near our player as the menu items are dropped from opened, for a drop whose event names no reference.
		DropBook::LooseSeen seenLoose;
		// Plugin references our player picked up and hasn't dropped since: the engine puts such an item back into the world as
		// that same reference, which the scan may then take for their drop (DropBook::MayBeOurs).
		DropBook::PlacedPickups placedPickups;
		// Our player's count of each base they carry, a frame before the events at hand (DropBook::MayScan): kept while the
		// Pip-Boy or the console is open, where items are dropped.
		std::optional<std::unordered_map<std::uint32_t, std::uint32_t>> carriedBefore;
		// Bases our player used up (an equip event) or we took out of their inventory, since the last frame: not scanned for.
		std::unordered_set<std::uint32_t> usedNow;

		std::vector<std::vector<std::uint8_t>> outgoing;
		Clock::time_point                      nextPlace{};
		bool                                   hinted = false;     // the container hint, once a session
		bool                                   refusalSaid = false;  // the refusal, once a session
		bool                                   standInMissSaid = false;  // a press on a friend's stand-in that found no copy at its feet, once a session

		std::uint32_t dropped = 0, notGiven = 0, reported = 0, refused = 0, swapped = 0, received = 0, placed = 0, placeFailed = 0, removed = 0;
		std::uint32_t claimed = 0, taken = 0, takeFailed = 0, givenBack = 0, lost = 0, reclaimed = 0, unblocked = 0, dupRisk = 0, takenFirst = 0, foundByScan = 0;
		std::uint32_t notScanned = 0, blockLate = 0, takenBack = 0, restored = 0, restoreFailed = 0;
		std::uint32_t takenShort = 0;    // takes judged done by our player's pickup though their count of the base rose by less (TakeDone)
		std::uint32_t grantsWaited = 0;  // grants that waited for the take at hand to finish (GrantsWaiting)
		std::uint32_t scrapped = 0, scrapLost = 0;  // copies scrapped in workshop mode: granted to us / someone else had it first
		std::uint32_t scrapTakenBack = 0, scrapShort = 0;  // lost scraps whose yield was taken out of the workbench / with none seen
		std::uint32_t scrapRefused = 0;  // items of lost scraps left in the workbench: stored whole, not to be told from our player's own
		std::uint32_t droppedPlaced = 0;  // drops that put a plugin's reference back into the world (picked up from it before)
		std::uint32_t madeWayLeaving = 0, givenBackLeft = 0;  // drops that made way as our player left them / came back to our world after (refused, or the session ended)
		std::uint32_t standInPresses = 0, takesViaStandIn = 0;  // our player's presses on a friend's stand-in / of them, claims of the copy at its feet
		std::uint32_t logged = 0;

		bool Log() { return logged++ < LOGGED; }

		// The check of a real run against the TLA+ model of item pickups (specs/tla/README.md, "Checking a real run"): a line
		// "[tla] g <event> ..." for each step of specs/tla/ItemPickup.tla this game takes, read by tools/tla/logtrace.py. Not
		// capped as the lines above are: each is our player's action or the server's answer to one, a few a minute at most.
		// Players by number, drops by id and nonce: no names. Diagnostics only: nothing here changes what the game does.
		bool tlaResetting = false;  // Reset settles the take at hand: said in its own line, not as a take of our player's

		// Ids for a [tla] line: "-" for none, else comma-separated, the first 64 and "+<more>" (logtrace.py stops there).
		template <class Ids, class Format>
		std::string TlaIds(const Ids& a_ids, Format a_format)
		{
			std::string out;
			std::size_t n = 0;
			for (const auto& id : a_ids) {
				if (n++ == 64) {
					return out + std::format(",+{}", a_ids.size() - 64);
				}
				out += (out.empty() ? "" : ",") + a_format(id);
			}
			return out.empty() ? std::string{ "-" } : out;
		}
		std::string TlaNonce(std::uint64_t a_nonce) { return std::format("{:016X}", a_nonce); }
		std::string TlaDrop(std::uint32_t a_dropId) { return std::to_string(a_dropId); }

		RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

		std::uint64_t NewNonce()
		{
			static std::mt19937_64 random{ (std::uint64_t{ std::random_device{}() } << 32) | std::random_device{}() };
			std::uint64_t          nonce = 0;
			while (nonce == 0) {
				nonce = random();
			}
			return nonce;
		}

		void Send(std::vector<std::uint8_t> a_packet)
		{
			outgoing.push_back(std::move(a_packet));
		}

		void Claim(std::uint32_t a_dropId, Protocol::DropClaim a_op)
		{
			Send(Protocol::Encode(Protocol::ClaimDrop{ a_dropId, a_op }));
		}

		std::uint32_t Carried(std::uint32_t a_base)
		{
			const auto player = Player();
			const auto form = RE::TESForm::GetFormByID(a_base);
			std::uint32_t count = 0;
			if (player && form) {
				player->GetItemCount(count, form, false);
			}
			return count;
		}

		bool Loose(RE::TESObjectREFR* a_ref)
		{
			return a_ref && !a_ref->IsDeleted() && a_ref->GetParentCell() != nullptr;
		}

		// An item lies there: loose and switched on. Workshop mode's scrap may only switch it off until the game deletes it,
		// and a scrapped item is no drop to swap for a copy (the player has its components).
		bool Lies(RE::TESObjectREFR* a_ref)
		{
			return Loose(a_ref) && !a_ref->IsDisabled();
		}

		// Our player's count of every base they carry.
		std::unordered_map<std::uint32_t, std::uint32_t> CarriedAll()
		{
			std::unordered_map<std::uint32_t, std::uint32_t> out;
			const auto                                       player = Player();
			const auto                                       list = player ? player->inventoryList : nullptr;
			if (!list) {
				return out;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& item : list->data) {
				if (!item.object) {
					continue;
				}
				auto& count = out[item.object->GetFormID()];
				for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
					count += stack->count;
				}
			}
			return out;
		}

		// A reference another of our systems placed or keeps (a stand-in's, a copy of a friend's NPC or frame, a light): never
		// taken for an item our player dropped, nor swapped out for a copy.
		bool OtherSystems(const RE::TESObjectREFR* a_ref)
		{
			return SaveGuard::Placed(a_ref) || Spawns::IdOf(a_ref->GetFormID()) != 0;
		}

		using ItemCopies::KindOf;

		const RE::BGSObjectInstanceExtra* InstanceOf(RE::TESObjectREFR* a_ref)
		{
			return a_ref->extraList ? a_ref->extraList->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
		}

		DropBook::ItemFacts FactsOf(RE::TESObjectREFR* a_ref, std::int32_t a_count)
		{
			DropBook::ItemFacts facts;
			const auto          base = a_ref->GetObjectReference();
			facts.kind = KindOf(base);
			facts.count = a_count;
			if (base) {
				facts.featured = ItemCopies::Featured(base);
				facts.runtimeBase = base->IsCreated();
			}
			facts.questItem = a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
			if (const auto instance = InstanceOf(a_ref); instance && instance->values) {
				for (const auto& data : instance->GetIndexData()) {
					if (!data.disabled && (data.objectID >> 24) == 0xFF) {
						facts.runtimeMod = true;
					}
				}
			}
			return facts;
		}

		// The item as it lies, for the others to place theirs: its mods and template combination (as Equipment reads a
		// worn item's), a power armor piece's condition and a name the player gave it.
		std::optional<Protocol::DroppedItem> ItemOf(RE::TESObjectREFR* a_ref, std::int32_t a_count, std::uint64_t a_nonce)
		{
			const auto base = a_ref->GetObjectReference();
			const auto cell = a_ref->GetParentCell();
			if (!base || !cell) {
				return std::nullopt;
			}
			Protocol::DroppedItem item;
			item.nonce = a_nonce;
			item.base = base->GetFormID();
			item.count = a_count;
			item.templateIndex = StandInGear::NO_TEMPLATE;
			if (const auto instance = InstanceOf(a_ref); instance && instance->values) {
				item.templateIndex = instance->itemIndex;
				for (const auto& data : instance->GetIndexData()) {
					if (data.disabled || data.objectID == 0) {
						continue;
					}
					if (item.mods.size() >= Protocol::MAX_ITEM_MODS) {
						return std::nullopt;  // more than the wire carries: not that item
					}
					item.mods.push_back({ data.objectID, data.index, data.rank });
				}
			}
			if (a_ref->extraList) {
				if (a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kHealth)) {
					if (const auto health = a_ref->extraList->GetHealthPerc(); std::isfinite(health)) {
						item.health = std::clamp(health, 0.0f, 1.0f);
					}
				}
				if (const auto text = a_ref->extraList->GetByType<RE::ExtraTextDisplayData>();
					text && text->ownerInstance.get() == RE::ExtraTextDisplayData::DisplayDataType::kCustomName && !text->displayName.empty()) {
					item.name = Protocol::Utf8Prefix(text->displayName.c_str(), Protocol::MAX_ITEM_NAME_LENGTH);
				}
			}
			const auto& at = a_ref->data.location;
			item.x = at.x;
			item.y = at.y;
			item.z = at.z;
			if (cell->IsInterior()) {
				item.cell = cell->GetFormID();
			} else if (cell->worldSpace) {
				item.worldspace = cell->worldSpace->GetFormID();
			} else {
				return std::nullopt;
			}
			if (!Protocol::InWorld(item.x) || !Protocol::InWorld(item.y) || !Protocol::InWorld(item.z)) {
				return std::nullopt;
			}
			return item;
		}

		bool Known(std::uint32_t a_refId)
		{
			if (std::ranges::any_of(pending, [&](const Pending& a_pending) { return a_pending.refId == a_refId; })) {
				return true;
			}
			return std::ranges::any_of(copies, [&](const auto& a_entry) { return a_entry.second.refId == a_refId; });
		}

		DropBook::LooseSeen::Ref LyingRef(const RE::PlayerCharacter& a_player, RE::TESObjectREFR& a_ref)
		{
			return { a_ref.GetFormID(), a_ref.GetHandle().get_handle(), a_player.data.location.GetDistance(a_ref.data.location) };
		}

		// Notes the items lying near our player as the menu items are dropped from opens, before any is.
		void NoteLying()
		{
			const auto player = Player();
			if (!player || !player->GetParentCell()) {
				return;
			}
			std::vector<DropBook::LooseSeen::Ref> found;
			RE::TES::GetSingleton()->ForEachReferenceInRange(player->data.location, FIND_RADIUS, [&](RE::TESObjectREFR* a_ref) {
				if (a_ref && !a_ref->As<RE::Actor>() && DropBook::MayBeOurs(a_ref->IsCreated(), placedPickups.Has(a_ref->GetFormID())) && Lies(a_ref)) {
					found.push_back(LyingRef(*player, *a_ref));
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			seenLoose.Opened(found);
		}

		// The reference our player's item became: the one the event names, or else (in the Pip-Boy or the console only,
		// where items are dropped, and when it can only have been a drop: a_mayScan, DropBook::MayScan) the reference
		// of that item near them that has come since that menu opened (DropBook::LooseSeen). Made at runtime, or a plugin's they picked up (an item picked
		// up from where a plugin placed it goes back into the world as that reference: DropBook::MayBeOurs). Never one
		// another of our systems keeps.
		RE::TESObjectREFR* FindDropped(const Left& a_left, bool a_mayScan)
		{
			const auto player = Player();
			if (!player) {
				return nullptr;
			}
			if (a_left.ref != 0) {
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_left.ref);
				const auto base = ref ? ref->GetObjectReference() : nullptr;
				return ref && base && base->GetFormID() == a_left.base && DropBook::MayBeOurs(ref->IsCreated(), placedPickups.Has(a_left.ref)) && Loose(ref) && !Known(a_left.ref) &&
				               !OtherSystems(ref) ?
				           ref :
				           nullptr;
			}
			if (!a_left.inMenu) {
				return nullptr;  // an item used up (ammo fired, food eaten)
			}
			if (!a_mayScan) {
				++notScanned;  // used up in the Pip-Boy (food, a stim), or its count changed some other way too
				return nullptr;
			}
			std::vector<RE::TESObjectREFR*>       refs;
			std::vector<DropBook::LooseSeen::Ref> candidates;
			RE::TES::GetSingleton()->ForEachReferenceInRange(player->data.location, FIND_RADIUS, [&](RE::TESObjectREFR* a_ref) {
				const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
				if (base && base->GetFormID() == a_left.base && DropBook::MayBeOurs(a_ref->IsCreated(), placedPickups.Has(a_ref->GetFormID())) && Loose(a_ref) &&
					!a_ref->IsDisabled() && !Known(a_ref->GetFormID()) && !OtherSystems(a_ref)) {
					refs.push_back(a_ref);
					candidates.push_back(LyingRef(*player, *a_ref));
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			const auto found = seenLoose.Pick(candidates);
			if (!found) {
				return nullptr;
			}
			++foundByScan;
			return refs[*found];
		}

		// Bases whose drop was refused as made at runtime, said once each in a session (SayRuntime).
		std::unordered_set<std::uint32_t> runtimeSaid;
		constexpr std::size_t             MAX_RUNTIME_SAID = 32;

		// A drop refused because its base or one of its mods was made at runtime (DropBook::Givable::kNotEverywhere: no other
		// game has it), said with the plugins its base comes from and the mods made at runtime, once a base in a session and
		// outside the per-drop log's cap. Weapon replacers that swap the vanilla gun by script were reported dropped and never
		// seen by a friend: a gun carrying a mod the script made at runtime is one such, and the line names the mod behind it.
		void SayRuntime(RE::TESObjectREFR* a_ref, std::uint32_t a_base, std::int32_t a_count)
		{
			const auto base = a_ref->GetObjectReference();
			if (!base || runtimeSaid.size() >= MAX_RUNTIME_SAID || !runtimeSaid.insert(a_base).second) {
				return;
			}
			std::string runtimeMods;
			if (const auto instance = InstanceOf(a_ref); instance && instance->values) {
				for (const auto& data : instance->GetIndexData()) {
					if (!data.disabled && (data.objectID >> 24) == 0xFF) {
						runtimeMods += std::format("{}{:08X}", runtimeMods.empty() ? "" : ",", data.objectID);
					}
				}
			}
			const auto first = base->GetFile(0);
			const auto last = base->GetFile(-1);
			const auto from = !first ? std::string("made at runtime") :
			                  last && last != first ? std::format("from {}, last changed by {}", first->GetFilename(), last->GetFilename()) :
			                                          std::format("from {}", first->GetFilename());
			REX::WARN("Drops: {:08X} ({:08X} '{}' x{}, base {}{}{}) dropped is given to no one: its base or a mod was made at runtime, which no other game has", a_ref->GetFormID(),
				a_base, RE::TESFullName::GetFullName(*base), a_count, from, runtimeMods.empty() ? "" : "; mods made at runtime: ", runtimeMods);
		}

		void SayRefused()
		{
			if (!std::exchange(refusalSaid, true)) {
				Hud::Notify(Text::Get("drops.not_given"));
			}
		}

		// ---- copies ----

		// Made as a lent frame's pieces are (ItemCopies).
		using ItemCopies::ExtraFor;
		using ItemCopies::Placeable;

		// Told when the VM has run a copy's BlockActivation (on one of its threads): from then on Take only asks the server.
		// A cancelled call says nothing; the copy goes after BLOCK_WAIT.
		class Blocked final :
			public RE::BSScript::IStackCallbackFunctor
		{
		public:
			explicit Blocked(std::uint32_t a_refId) :
				refId(a_refId)
			{}

			void CallQueued() override {}
			void CallCanceled() override {}
			void StartMultiDispatch() override {}
			void EndMultiDispatch() override {}
			void operator()(RE::BSScript::Variable) override
			{
				std::scoped_lock l{ inboxLock };
				if (blockedInbox.size() < MAX_INBOX) {
					blockedInbox.push_back(refId);
				}
			}

		private:
			std::uint32_t refId;
		};

		RE::ObjectRefHandle PlaceCopy(const Protocol::DroppedItem& a_drop, RE::TESObjectCELL* a_cell)
		{
			const auto object = ItemCopies::InventoryObject(a_drop.base);
			if (!object) {
				return {};
			}
			RE::NEW_REFR_DATA data;
			data.location = { a_drop.x, a_drop.y, a_drop.z };
			data.object = object;
			data.interior = a_cell->IsInterior() ? a_cell : nullptr;
			data.world = a_cell->IsInterior() ? nullptr : a_cell->worldSpace;
			data.extra = ExtraFor(a_drop, object);
			data.clearStillLoadingFlag = true;
			data.initiallyDisabled = true;  // shown once its activation is blocked (ShowCopies)
			const auto handle = EngineRefs::CreateReferenceAtLocation(data);
			const auto ref = handle.get();
			if (!ref) {
				return {};
			}
			SaveGuard::Track(ref.get());
			REX::INFO("Drops: placed copy {}", RefTag::Of(ref.get()));
			// Take only asks the server (OnActivated); the engine's own pickup runs once the server grants it (StartTake).
			const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> blocked{ new Blocked(ref->GetFormID()) };
			if (!Papyrus::CallMethodThen(blocked, ref.get(), "ObjectReference", "BlockActivation", true, true, false)) {
				RemotePlayers::Discard(handle, Clock::now());
				return {};
			}
			return handle;
		}

		void RemoveCopy(std::uint32_t a_dropId)
		{
			const auto it = copies.find(a_dropId);
			if (it == copies.end()) {
				return;
			}
			if (const auto ref = it->second.ref.get(); ref && Loose(ref.get()) && Equipment::MayChange(ref.get(), OwnGear::Change::kDropCopy)) {
				RemotePlayers::Discard(it->second.ref, it->second.placedAt);
				++removed;
			}
			copies.erase(it);
		}

		// Whether a_drop lies within a_range of our player.
		bool Near(const Protocol::DroppedItem& a_drop, RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_at, float a_range)
		{
			if (a_cell->IsInterior()) {
				if (a_drop.cell != a_cell->GetFormID()) {
					return false;
				}
			} else if (!a_cell->worldSpace || a_drop.worldspace != a_cell->worldSpace->GetFormID()) {
				return false;
			}
			const float dx = a_drop.x - a_at.x;
			const float dy = a_drop.y - a_at.y;
			return dx * dx + dy * dy <= a_range * a_range;
		}

		void PlaceCopies(Clock::time_point a_now)
		{
			const auto player = Player();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell || a_now < nextPlace) {
				return;
			}
			nextPlace = a_now + PLACE_EVERY;
			const auto at = player->data.location;
			for (auto it = copies.begin(); it != copies.end();) {
				const auto drop = lying.find(it->first);
				const auto ref = it->second.ref.get();
				if (!ref) {
					++lost;  // the game took it from under us (its cell went)
					SaveGuard::Forget(it->second.refId);
					it = copies.erase(it);
					continue;
				}
				if (drop == lying.end() ? !grantsWaiting.Has(it->first) : !Near(drop->second, cell, at, REMOVE_RANGE)) {
					const auto id = it->first;
					++it;
					RemoveCopy(id);
					continue;
				}
				++it;
			}
			int placedNow = 0;
			for (const auto& [id, drop] : lying) {
				if (placedNow >= PLACE_PER_FRAME) {
					break;
				}
				if (copies.contains(id) || unplaceable.contains(id) || pickedUnblocked.contains(id) || scraps.Waiting(id) || (taking && taking->dropId == id) ||
					!Near(drop, cell, at, PLACE_RANGE)) {
					continue;
				}
				const auto form = RE::TESForm::GetFormByID(drop.base);
				if (const auto kind = KindOf(form); form && !DropBook::Receivable(kind, ItemCopies::Featured(form))) {
					// What a drop never gives (DropBook::Judge): an NPC, a projectile, an explosion, a key, a bobblehead. Only a
					// modified game reports one; never made here.
					unplaceable.insert(id);
					if (refusedKinds.insert({ drop.ownerId, static_cast<std::uint8_t>(kind) }).second) {
						REX::WARN("Drops: player {}'s drop {} is {:08X}, form type {}, which no drop gives; not placed (said once per player and kind)", drop.ownerId, id, drop.base,
							static_cast<int>(form->GetFormType()));
					}
					continue;
				}
				if (!Placeable(drop)) {
					unplaceable.insert(id);
					if (Log()) {
						REX::WARN("Drops: drop {} ({:08X} with {} mods) can't be placed here: its item or a mod is missing from this game", id, drop.base, drop.mods.size());
					}
					continue;
				}
				++placedNow;
				const auto handle = PlaceCopy(drop, cell);
				const auto ref = handle.get();
				if (!ref) {
					++placeFailed;
					unplaceable.insert(id);  // not tried every half second
					continue;
				}
				copies[id] = { handle, ref->GetFormID(), a_now, false };
				++placed;
				if (Log()) {
					REX::INFO("Drops: placed copy {:08X} of drop {} ({:08X} x{}, {} mods, player {}'s)", ref->GetFormID(), id, drop.base, drop.count, drop.mods.size(), drop.ownerId);
				}
			}
		}

		// A copy is shown once the VM has blocked its activation (Blocked), and goes if it hasn't by BLOCK_WAIT.
		void ShowCopies(const std::vector<std::uint32_t>& a_blocked, Clock::time_point a_now)
		{
			for (const auto refId : a_blocked) {
				if (const auto it = std::ranges::find_if(copies, [&](const auto& a_entry) { return a_entry.second.refId == refId; }); it != copies.end()) {
					it->second.blocked = true;
				}
			}
			std::vector<std::uint32_t> late;
			for (auto& [id, copy] : copies) {
				if (copy.shown) {
					continue;
				}
				if (!copy.blocked) {
					if (a_now - copy.placedAt >= BLOCK_WAIT) {
						late.push_back(id);
					}
					continue;
				}
				if (const auto ref = copy.ref.get()) {
					ref->Enable(false);
				}
				copy.shown = true;
			}
			for (const auto id : late) {
				++blockLate;
				if (Log()) {
					REX::WARN("Drops: copy of drop {} wasn't blocked in time; placed again", id);
				}
				RemoveCopy(id);
			}
		}

		// Our own drop the server may never have heard we swapped out (DropBook::Unconfirmed), as we leave the session: the
		// item goes back into our world as the ordinary item it was, lying where it lay if our player is near it (no block,
		// never removed), else into their inventory.
		bool GiveBackOwn(const Protocol::DroppedItem& a_drop)
		{
			const auto player = Player();
			const auto cell = player ? player->GetParentCell() : nullptr;
			const auto object = ItemCopies::InventoryObject(a_drop.base);
			if (!player || !object) {
				return false;
			}
			if (cell && Near(a_drop, cell, player->data.location, REMOVE_RANGE)) {
				RE::NEW_REFR_DATA data;
				data.location = { a_drop.x, a_drop.y, a_drop.z };
				data.object = object;
				data.interior = cell->IsInterior() ? cell : nullptr;
				data.world = cell->IsInterior() ? nullptr : cell->worldSpace;
				data.extra = ExtraFor(a_drop, object);
				data.clearStillLoadingFlag = true;
				if (EngineRefs::CreateReferenceAtLocation(data).get()) {
					return true;
				}
			}
			auto inInventory = a_drop;
			inInventory.count = 1;  // the stack's count is the container's, not its extra data's
			player->AddObjectToContainer(object, ExtraFor(inInventory, object), a_drop.count, nullptr, RE::ITEM_REMOVE_REASON::kNone);
			return true;
		}

		// Our drop that made way as our player left it (Pending::madeWay), and that the session won't have after all (the
		// server refused it, or the session ended before its answer): the item comes back to our world as it was.
		void GiveBackLeft(const Pending& a_pending, std::string_view a_why)
		{
			if (!GiveBackOwn(a_pending.item)) {
				++restoreFailed;
				REX::WARN("Drops: our drop ({:08X} x{}) made way as our player left it, and {}; it couldn't be given back", a_pending.item.base, a_pending.item.count, a_why);
				return;
			}
			{
				std::scoped_lock l{ recordLock };
				record.Unmade(a_pending.nonce);
			}
			++givenBackLeft;
			REX::INFO("Drops: our drop ({:08X} x{}) made way as our player left it, and {}; it is ours again", a_pending.item.base, a_pending.item.count, a_why);
		}

		// We are leaving the session: each of our drops the server never said lies there is given back to our world.
		void GiveBackUnconfirmed()
		{
			for (const auto& drop : unconfirmed.TakeAll()) {
				if (!GiveBackOwn(drop)) {
					++restoreFailed;
					REX::WARN("Drops: drop {} may not have reached the server before we left, and couldn't be given back", drop.dropId);
					continue;
				}
				{
					std::scoped_lock l{ recordLock };
					record.Unmade(drop.nonce);
				}
				++restored;
				REX::INFO("Drops: drop {} ({:08X} x{}) may not have reached the server before we left; it is ours again", drop.dropId, drop.base, drop.count);
			}
		}

		// ---- our player's drops ----

		void TakeInbox(std::vector<Left>& a_left, std::vector<std::uint32_t>& a_activated, std::vector<std::uint32_t>& a_blocked, std::vector<std::uint32_t>& a_scrapped,
			std::vector<Destroyed>& a_destroyed, std::vector<Added>& a_added)
		{
			std::scoped_lock l{ inboxLock };
			a_left.swap(leftInbox);
			a_activated.swap(activatedInbox);
			a_blocked.swap(blockedInbox);
			a_scrapped.swap(scrappedInbox);
			a_destroyed.swap(destroyedInbox);
			a_added.swap(addedInbox);
			usedNow.insert(equippedInbox.begin(), equippedInbox.end());
			equippedInbox.clear();
		}

		void NoticeDrops(const std::vector<Left>& a_left, Clock::time_point a_now)
		{
			// What left our player's inventory of each base, against their count of it a frame before: a reference the
			// events don't name is only looked for when that is all that changed (DropBook::MayScan).
			std::unordered_map<std::uint32_t, std::int64_t>                 leftOf;
			std::optional<std::unordered_map<std::uint32_t, std::uint32_t>> carriedNow;
			for (const auto& left : a_left) {
				leftOf[left.base] += left.count;
			}
			for (const auto& left : a_left) {
				bool mayScan = false;
				if (left.ref == 0 && left.inMenu) {
					if (!carriedNow) {
						carriedNow = CarriedAll();
					}
					std::optional<std::uint32_t> before;
					if (carriedBefore) {
						const auto it = carriedBefore->find(left.base);
						before = it != carriedBefore->end() ? it->second : 0;
					}
					const auto now = carriedNow->find(left.base);
					mayScan = DropBook::MayScan(before, now != carriedNow->end() ? now->second : 0, leftOf[left.base], usedNow.contains(left.base));
				}
				const auto ref = FindDropped(left, mayScan);
				if (!ref) {
					continue;
				}
				++dropped;
				const bool placedRef = !ref->IsCreated();  // a plugin's, picked up from the world this session (FindDropped: PlacedPickups)
				if (placedRef) {
					placedPickups.Dropped(ref->GetFormID());
					++droppedPlaced;
				}
				const auto verdict = DropBook::Judge(FactsOf(ref, left.count));
				if (verdict != DropBook::Givable::kGive) {
					if (verdict != DropBook::Givable::kNotItem) {
						++notGiven;
						SayRefused();
					}
					if (verdict == DropBook::Givable::kNotEverywhere) {
						SayRuntime(ref, left.base, left.count);
					}
					if (Log()) {
						REX::INFO("Drops: {:08X} ({:08X} x{}) dropped; not given (verdict {})", ref->GetFormID(), left.base, left.count, static_cast<int>(verdict));
					}
					continue;
				}
				if (pending.size() >= MAX_PENDING) {
					continue;
				}
				pending.push_back({ ref->GetHandle(), ref->GetFormID(), left.base, left.count, NewNonce(), a_now, a_now, ref->data.location, false, placedRef });
				REX::INFO("[tla] g drop nonce={} base={:08X} count={}", TlaNonce(pending.back().nonce), left.base, left.count);
				if (Log()) {
					REX::INFO("Drops: {:08X} ({:08X} x{}) dropped{}{}; reported once it rests", ref->GetFormID(), left.base, left.count, left.ref ? "" : " (found near the player)",
						placedRef ? " (a plugin's reference, picked up from the world)" : "");
				}
			}
			usedNow.clear();
		}

		// Our player's counts while a menu items are dropped from is open: the next frame's "before" (NoticeDrops).
		void NoteCarried()
		{
			if (OpenMenus::AnyOpen({ OpenMenus::Menu::kPipboy, OpenMenus::Menu::kConsole })) {
				carriedBefore = CarriedAll();
				if (!seenLoose.Noted()) {
					NoteLying();
				}
			} else {
				carriedBefore.reset();
				seenLoose.Closed();
			}
		}

		// Our drop's item makes way for the session's copy (on the server's answer, or as our player leaves it): one made at
		// runtime is deleted, a plugin's (an item picked up from where the plugin placed it) only disabled, as a friend's
		// pickup does it, so no load puts it back where the plugin placed it (DropBook::HowItMakesWay). Our record says it
		// left our world.
		void MakeWay(const Pending& a_pending, RE::TESObjectREFR* a_ref)
		{
			if (DropBook::HowItMakesWay(a_ref->IsCreated()) == DropBook::MakeWay::kDelete) {
				RemotePlayers::Discard(a_pending.ref, a_pending.droppedAt);
			} else {
				a_ref->Disable();
			}
			std::scoped_lock l{ recordLock };
			record.Made(a_pending.nonce);
		}

		// Our player leaves the drop before the server's answer (DropBook::SettleOf): it makes way now, while its cell is
		// still there. Its reference is forgotten (the game deletes it: its id may name the next item our player drops).
		// Which trigger it was is always said (the rig reads it), not capped as the single drops' lines are.
		void MakeWayLeaving(Pending& a_pending, RE::TESObjectREFR* a_ref, DropBook::LeaveWhy a_why)
		{
			MakeWay(a_pending, a_ref);
			++madeWayLeaving;
			const auto refId = std::exchange(a_pending.refId, 0);
			const bool out = a_ref->IsDisabled();
			a_pending.ref = {};
			a_pending.madeWay = true;
			if (!out) {
				REX::WARN("Drops: {:08X} ({:08X} x{}) made way as our player left it ({}), but it isn't switched off yet (its 3D not in?)", refId, a_pending.base,
					a_pending.count, DropBook::LeaveName(a_why));
			} else {
				REX::INFO("Drops: {:08X} ({:08X} x{}) makes way as our player leaves it ({}), before the server's answer", refId, a_pending.base, a_pending.count,
					DropBook::LeaveName(a_why));
			}
		}

		// The item as it is reported, or none (it is not given, and forgotten).
		std::optional<Protocol::DroppedItem> Reportable(const Pending& a_pending, RE::TESObjectREFR* a_ref)
		{
			const auto item = ItemOf(a_ref, a_pending.count, a_pending.nonce);
			if (!item) {
				++notGiven;
				REX::INFO("[tla] g unreported nonce={} why=notgiven", TlaNonce(a_pending.nonce));
				return std::nullopt;
			}
			// A copy of a friend's lent piece (FrameLoans): never given, as it is not ours. Left lying in our world, and
			// its owner takes theirs out at the return, as for one sold or stored.
			if (FrameLoans::IsLentItem(item->base, item->name)) {
				++notGiven;
				REX::INFO("[tla] g unreported nonce={} why=notgiven", TlaNonce(a_pending.nonce));
				if (Log()) {
					REX::INFO("Drops: {:08X} ({:08X}) dropped is a copy of a friend's lent piece; not given", a_ref->GetFormID(), item->base);
				}
				return std::nullopt;
			}
			return item;
		}

		// Our drops, each frame and right before a move of our player starts (a_moving: Drops::BeforeMove, its gate passed). Reported once
		// at rest; reported and made way at once as our player leaves them (DropBook::SettleOf).
		void SettleDrops(Clock::time_point a_now, bool a_moving)
		{
			const bool loading = Hud::LoadingScreenUp();
			std::erase_if(pending, [&](Pending& a_pending) {
				if (a_pending.madeWay) {
					return false;  // waiting for the server
				}
				const auto ref = a_pending.ref.get();
				if (!ref || !Lies(ref.get())) {
					if (a_pending.reported) {
						return false;  // waiting for the server, whose answer finds it gone
					}
					REX::INFO("[tla] g unreported nonce={} why=gone", TlaNonce(a_pending.nonce));
					return true;  // picked up again, or scrapped, before it was reported: nothing to tell anyone
				}
				if (!a_pending.reported) {
					const auto& at = ref->data.location;
					if (at.GetDistance(a_pending.last) > DropBook::SETTLE_MOVE) {
						a_pending.last = at;
						a_pending.movedAt = a_now;
					}
				}
				const auto cell = ref->GetParentCell();
				const bool attached = cell && cell->IsAttached();
				// A fresh drop's cell doesn't read as attached at first: gone only once it was seen attached.
				const auto why = DropBook::LeaveTrigger(a_moving, loading, attached, a_pending.cellSeenAttached);
				const bool leaving = why != DropBook::LeaveWhy::kNone;
				a_pending.cellSeenAttached = a_pending.cellSeenAttached || attached;
				// Asked only of one our player leaves (OwnGear counts its judgements).
				const bool mayMakeWay = leaving && Equipment::MayMakeWay(ref.get(), a_pending.pickedUp);
				const auto step = DropBook::SettleOf(a_pending.reported, false, leaving, mayMakeWay, a_now - a_pending.droppedAt, a_now - a_pending.movedAt);
				switch (step) {
				case DropBook::Settle::kWait:
				case DropBook::Settle::kAnswer:
					return false;
				case DropBook::Settle::kMakeWay:
					MakeWayLeaving(a_pending, ref.get(), why);
					return false;
				case DropBook::Settle::kReport:
				case DropBook::Settle::kReportLeft:
					break;
				}
				const auto item = Reportable(a_pending, ref.get());
				if (!item) {
					return true;
				}
				Send(Protocol::Encode(*item, Protocol::MessageType::kReportDrop));
				a_pending.reported = true;
				a_pending.item = *item;
				++reported;
				REX::INFO("[tla] g report nonce={}", TlaNonce(a_pending.nonce));
				if (step == DropBook::Settle::kReportLeft) {
					MakeWayLeaving(a_pending, ref.get(), why);
				}
				return false;
			});
		}

		// ---- takes ----

		void Activate(RE::TESObjectREFR* a_ref, std::int32_t a_count)
		{
			// As our player pressing Take, past the block (the default processing only, as Papyrus' Activate with it on).
			a_ref->ActivateRef(Player(), nullptr, a_count, true, false, false);
		}

		// Our player's own pickup of the take's copy, a_ref held by the caller (a_engine: the engine's PickUpObject, else as a
		// press), and whether the copy left the world inside it: the engine's pickup runs there and then (the rig's ~3500 takes
		// were all done within the frame that started them), so a copy gone after it is in our player's inventory, whatever
		// their count of its base says (DropBook::JudgeTake).
		void PickUp(Take& a_take, RE::TESObjectREFR* a_ref, bool a_engine)
		{
			if (a_engine) {
				Player()->PickUpObject(a_ref, a_take.count, true);
			} else {
				Activate(a_ref, a_take.count);
			}
			if (!Loose(a_ref)) {
				a_take.pickedUp = true;
			}
		}

		void SettleTakeNow();

		void StartTake(std::uint32_t a_dropId, const Protocol::DroppedItem* a_drop)
		{
			const auto it = copies.find(a_dropId);
			const auto ref = it != copies.end() ? it->second.ref.get() : RE::NiPointer<RE::TESObjectREFR>{};
			if (!ref || !Loose(ref.get()) || !a_drop || !Equipment::MayChange(ref.get(), OwnGear::Change::kDropCopy)) {
				// Our copy went in the meantime: it lies there again for anyone.
				Claim(a_dropId, Protocol::DropClaim::kGiveBack);
				++givenBack;
				REX::INFO("[tla] g take drop={} result=giveback", a_dropId);
				if (it != copies.end()) {
					copies.erase(it);
				}
				return;
			}
			if (taking) {
				// Never two takes at once (BeginTake waits for the one at hand): one replaced here would be left unjudged.
				REX::WARN("Drops: the take of drop {} starts while drop {}'s is being finished; that one is settled first", a_dropId, taking->dropId);
				SettleTakeNow();
			}
			REX::INFO("[tla] g take drop={} result=started replaced={}", a_dropId, taking ? taking->dropId : 0);
			taking = Take{ a_dropId, it->second.ref, it->second.refId, a_drop->base, a_drop->count, Carried(a_drop->base), 0, it->second.placedAt, Clock::now() };
			copies.erase(it);
			PickUp(*taking, ref.get(), false);
		}

		// Whether the take at hand is done: our copy left the world and came to our player (DropBook::JudgeTake). Every
		// judgement of a take goes through here (FinishTake, SettleTake, SettleTakeNow, and DiscardCopies before a save and at
		// a reset), so none gives back an item our player's pickup put in their inventory.
		bool TakeDone(const Take& a_take)
		{
			const auto ref = a_take.ref.get();
			const auto carried = Carried(a_take.base);
			const bool done = DropBook::JudgeTake(ref && Loose(ref.get()), a_take.pickedUp, a_take.before, carried, a_take.count) == DropBook::TakeState::kTaken;
			if (done && std::int64_t{ carried } - a_take.before < a_take.count) {
				++takenShort;
				REX::INFO("Drops: drop {} ({:08X} x{}) left the world in our player's pickup: taken, though their count of it went from {} to {} (some went out meanwhile)",
					a_take.dropId, a_take.base, a_take.count, a_take.before, carried);
			}
			return done;
		}

		void RecordTake(const Take& a_take)
		{
			SaveGuard::Release(a_take.refId);  // in our player's inventory: its id may name the next item they drop
			{
				std::scoped_lock l{ recordLock };
				record.Took(a_take.dropId);
			}
			++taken;
			if (!tlaResetting) {
				REX::INFO("[tla] g took drop={}", a_take.dropId);
			}
			if (Log()) {
				REX::INFO("Drops: took drop {} ({:08X} x{})", a_take.dropId, a_take.base, a_take.count);
			}
		}

		// The take at hand didn't finish: our copy goes, wherever it is, and the item lies there again for anyone (the
		// server tells every game, ours too, and a fresh copy is placed).
		void FailTake(const Take& a_take)
		{
			if (const auto ref = a_take.ref.get(); ref && Loose(ref.get())) {
				RemotePlayers::Discard(a_take.ref, a_take.placedAt);
			}
			Claim(a_take.dropId, Protocol::DropClaim::kGiveBack);
			++takeFailed;
			if (!tlaResetting) {
				REX::INFO("[tla] g takefail drop={}", a_take.dropId);
			}
		}

		// The take at hand recorded when the engine has finished it already: before a grant that would start another, so a take
		// done in this frame is never left unjudged.
		void SettleTake()
		{
			if (taking && TakeDone(*taking)) {
				RecordTake(*taking);
				taking.reset();
			}
		}

		// The take at hand over now, whatever its state: recorded if done, else given back (StartTake's guard only).
		void SettleTakeNow()
		{
			if (!taking) {
				return;
			}
			if (TakeDone(*taking)) {
				RecordTake(*taking);
			} else {
				FailTake(*taking);
			}
			taking.reset();
		}

		// A grant to our player that would start a take while another drop's take is being finished: it waits for that one
		// (OnGone). The model's grant waits on the link until then (ItemPickup.tla, fix "takequeue").
		[[nodiscard]] bool GrantWaits(const Protocol::DropGone& a_gone)
		{
			return taking && taking->dropId != a_gone.dropId && a_gone.takerId == localId && localId != 0 && claims.Waiting(a_gone.dropId) &&
			       !scraps.Waiting(a_gone.dropId) && !pickedUnblocked.contains(a_gone.dropId) && !grantsWaiting.Has(a_gone.dropId);
		}

		// A grant to our player (OnGone): its take starts now, or, while another drop's take is being finished, once that one
		// is over (GrantsWaiting). A grant that waits says its "[tla] g gone" line as its take starts (StartWaitingTakes).
		void BeginTake(std::uint32_t a_dropId, std::optional<Protocol::DroppedItem> a_item)
		{
			if (!taking) {
				StartTake(a_dropId, a_item ? &*a_item : nullptr);
				return;
			}
			if (grantsWaiting.Add(a_dropId, std::move(a_item))) {
				++grantsWaited;
				if (Log()) {
					REX::INFO("Drops: drop {} is ours while the take of drop {} is being finished; its take waits for that one", a_dropId, taking->dropId);
				}
				return;
			}
			// More grants waiting than any run of presses makes: this one lies there again for anyone.
			REX::WARN("Drops: drop {} is ours while {} grants wait for the take at hand already; it lies there again", a_dropId, grantsWaiting.Size());
			REX::INFO("[tla] g gone drop={} taker={} claimed=1 taking={}", a_dropId, localId, taking->dropId);
			REX::INFO("[tla] g take drop={} result=giveback", a_dropId);
			Claim(a_dropId, Protocol::DropClaim::kGiveBack);
			++givenBack;
			RemoveCopy(a_dropId);
		}

		// The grants that waited, started in the order they came once no take is being finished (a grant whose copy went
		// meanwhile is given back by StartTake, and the next one starts).
		void StartWaitingTakes()
		{
			while (!taking) {
				auto grant = grantsWaiting.Next();
				if (!grant) {
					return;
				}
				REX::INFO("[tla] g gone drop={} taker={} claimed=1 taking=0", grant->dropId, localId);
				StartTake(grant->dropId, grant->drop ? &*grant->drop : nullptr);
			}
		}

		void FinishTake(Clock::time_point a_now)
		{
			if (!taking) {
				StartWaitingTakes();
				return;
			}
			auto& take = *taking;
			if (TakeDone(take)) {
				RecordTake(take);
				taking.reset();
				StartWaitingTakes();
				return;
			}
			if (a_now - take.triedAt < TAKE_EVERY) {
				return;  // the engine's pickup may take a frame or two
			}
			take.triedAt = a_now;
			const auto ref = take.ref.get();
			if (++take.tries < TAKE_TRIES) {
				if (!ref || !Loose(ref.get())) {
					return;  // gone from the world, but not (yet) to us: looked at again
				}
				if (take.tries == TAKE_TRIES - 1) {
					PickUp(take, ref.get(), true);  // the engine's pickup itself, once
				} else {
					PickUp(take, ref.get(), false);
				}
				return;
			}
			REX::WARN("Drops: the take of drop {} ({:08X} x{}) didn't finish (copy {}, carried {} of {} before); it lies there again", take.dropId, take.base, take.count,
				ref && Loose(ref.get()) ? "still lying" : "gone", Carried(take.base), take.before);
			FailTake(take);
			taking.reset();
			StartWaitingTakes();
		}

		// a_count of the drop taken out of a_from: from the stack that is that item (its mods and name), never another of
		// its base (ItemCopies::TakeOut). False, and nothing taken, when none is. a_before runs just before the removal.
		template <class Before>
		bool RemoveDrop(RE::TESObjectREFR* a_from, const Protocol::DroppedItem& a_drop, std::int32_t a_count, Before&& a_before)
		{
			return ItemCopies::TakeOut(a_from, a_drop, a_count, std::forward<Before>(a_before));
		}

		// Our player has an item someone else was granted (picked up past a block that hadn't taken): it goes out of their
		// inventory again, from the stack that is that item (its mods and name) where one is, so it is in one inventory only.
		bool TakeBack(const Protocol::DroppedItem& a_drop)
		{
			return RemoveDrop(Player(), a_drop, a_drop.count, [&] {
				usedNow.insert(a_drop.base);  // its leaving their inventory is no drop
			});
		}

		// Whether a_ref lies in the same space as a_cell: that interior, or outside in its worldspace.
		bool SameSpace(RE::TESObjectREFR* a_ref, RE::TESObjectCELL* a_cell)
		{
			const auto cell = a_ref->GetParentCell();
			if (!cell || !a_cell) {
				return false;
			}
			if (a_cell->IsInterior() || cell->IsInterior()) {
				return cell == a_cell;
			}
			return cell->worldSpace && cell->worldSpace == a_cell->worldSpace;
		}

		// Our player pressed Take on a friend's stand-in (a_refId, of player a_playerId): a copy lying at its feet in their
		// reach, the friend's own drop first and never one of ours, is claimed as a press on it would claim it
		// (DropBook::UnderStandIn). The giver standing on the item they dropped hides it from the crosshair as an actor
		// would. 0: none there.
		std::uint32_t CopyUnderStandIn(std::uint32_t a_refId, std::uint32_t a_playerId)
		{
			const auto player = Player();
			const auto standIn = SaveGuard::LookUp<RE::TESObjectREFR>(a_refId);
			const auto cell = standIn ? standIn->GetParentCell() : nullptr;
			if (!player || !standIn || standIn->IsDeleted() || !cell) {
				return 0;
			}
			std::vector<DropBook::LyingCopy> shown;
			std::vector<std::uint32_t>       ids;
			for (const auto& [id, copy] : copies) {
				const auto ref = copy.ref.get();
				const auto drop = lying.find(id);
				if (!copy.shown || !ref || !Lies(ref.get()) || drop == lying.end() || !SameSpace(ref.get(), cell)) {
					continue;
				}
				const auto& at = ref->data.location;
				shown.push_back({ { at.x, at.y, at.z }, drop->second.ownerId });
				ids.push_back(id);
			}
			const auto& feet = standIn->data.location;
			const auto& us = player->data.location;
			const auto  pick = DropBook::UnderStandIn(shown, { feet.x, feet.y, feet.z }, { us.x, us.y, us.z }, a_playerId, localId);
			if (!pick) {
				// Counted (standInPresses); said once a session: a press on a friend is no rare thing.
				if (!std::exchange(standInMissSaid, true)) {
					REX::INFO("Drops: our player pressed player {}'s stand-in {:08X}; no copy of a friend's drop lies at its feet in reach ({} shown here)", a_playerId,
						a_refId, shown.size());
				}
				return 0;
			}
			if (Log()) {
				REX::INFO("Drops: our player pressed player {}'s stand-in {:08X}; the copy of drop {} (player {}'s) at its feet is claimed", a_playerId, a_refId, ids[*pick],
					shown[*pick].owner);
			}
			return ids[*pick];
		}

		void NoticeActivations(const std::vector<std::uint32_t>& a_activated, Clock::time_point a_now)
		{
			for (const auto refId : a_activated) {
				const auto it = std::ranges::find_if(copies, [&](const auto& a_entry) { return a_entry.second.refId == refId; });
				if (it == copies.end()) {
					// Not a copy: a friend's stand-in standing on one (DropBook::UnderStandIn)?
					const auto playerId = RemotePlayers::PlayerIdFor(refId);
					if (playerId == 0) {
						continue;
					}
					++standInPresses;
					if (const auto dropId = CopyUnderStandIn(refId, playerId); dropId != 0 && claims.Start(dropId, a_now)) {
						Claim(dropId, Protocol::DropClaim::kTake);
						++claimed;
						++takesViaStandIn;
						REX::INFO("[tla] g press drop={} unblocked=0 claim=1", dropId);
					}
					continue;
				}
				const auto dropId = it->first;
				bool       pickedUp = false;
				if (const auto ref = it->second.ref.get(); !ref || !Loose(ref.get())) {
					pickedUp = true;
					// Picked up all the same: its block hadn't taken. Claimed like any take; counted if someone else gets it.
					pickedUnblocked.insert(dropId);
					SaveGuard::Release(refId);
					copies.erase(it);
					++unblocked;
					REX::WARN("Drops: our player picked up copy {:08X} of drop {} although its activation was blocked", refId, dropId);
				}
				const bool claim = claims.Start(dropId, a_now);
				if (claim) {
					Claim(dropId, Protocol::DropClaim::kTake);
					++claimed;
				}
				if (claim || pickedUp) {
					REX::INFO("[tla] g press drop={} unblocked={} claim={}", dropId, pickedUp ? 1 : 0, claim ? 1 : 0);
				}
			}
		}

		// ---- scraps (see DropBook::Scraps) ----

		// Our copy of a_dropId was scrapped in workshop mode: our world consumed the item, so it is our take. Recorded as taken
		// at once (a link lost before the answer is settled by our next record), never given back to our world as we leave
		// (Unconfirmed: it is in it, as components), and not placed again while the claim waits.
		void ScrappedCopy(std::uint32_t a_dropId, Clock::time_point a_now)
		{
			const auto it = copies.find(a_dropId);
			if (it == copies.end()) {
				return;
			}
			const auto refId = it->second.refId;
			SaveGuard::Release(refId);  // the game deletes it: its id may name the next item our player drops
			copies.erase(it);
			if (!lying.contains(a_dropId) || !scraps.Scrapped(a_dropId)) {
				return;
			}
			unconfirmed.Heard(a_dropId);
			{
				std::scoped_lock l{ recordLock };
				record.Took(a_dropId);
			}
			if (claims.Start(a_dropId, a_now)) {
				Claim(a_dropId, Protocol::DropClaim::kTake);
				++claimed;
			}
			REX::INFO("[tla] g scrap drop={}", a_dropId);  // outside the model: logtrace.py leaves this drop out
			REX::INFO("Drops: our copy {:08X} of drop {} was scrapped in workshop mode; claimed as our take", refId, a_dropId);
		}

		// What a lost scrap put in its workbench taken back out: the item is a friend's, our player keeps nothing of it.
		void TakeBackYield(const DropBook::ScrapYields::Yield& a_yield)
		{
			const auto lostIt = lostItems.find(a_yield.dropId);
			const auto lostItem = lostIt != lostItems.end() ? std::optional{ lostIt->second } : std::nullopt;
			if (lostIt != lostItems.end()) {
				lostItems.erase(lostIt);
			}
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_yield.bench);
			if (!bench || a_yield.items.empty()) {
				++scrapShort;
				REX::WARN("Drops: drop {} went to someone else as our player scrapped our copy of it, and nothing it put in workbench {:08X} was seen; "
						  "our player keeps it", a_yield.dropId, a_yield.bench);
				return;
			}
			// What has no instance of its own comes out by base; an item stored whole as its own stack, never another of
			// its base, which may be our player's own modded or legendary one (DropBook::ScrapYields::PlanTakeBack).
			const auto plan = DropBook::ScrapYields::PlanTakeBack(a_yield, [](std::uint32_t a_base) {
				const auto form = RE::TESForm::GetFormByID(a_base);
				const auto type = form ? form->GetFormType() : RE::ENUM_FORM_ID::kNONE;
				return type == RE::ENUM_FORM_ID::kMISC || type == RE::ENUM_FORM_ID::kAMMO || type == RE::ENUM_FORM_ID::kALCH || type == RE::ENUM_FORM_ID::kINGR;
			});
			for (const auto& item : plan.out) {
				const auto object = RE::TESForm::GetFormByID<RE::TESBoundObject>(item.base);
				if (!object) {
					continue;
				}
				RE::TESObjectREFR::RemoveItemData data{ object, item.count };
				bench->RemoveItem(data);
				REX::INFO("Drops: {:08X} x{} taken back out of workbench {:08X}: the scrap of drop {} was someone else's", item.base, item.count, a_yield.bench,
					a_yield.dropId);
			}
			bool tookWhole = false;
			for (const auto& item : plan.whole) {
				if (lostItem && lostItem->base == item.base && RemoveDrop(bench, *lostItem, item.count, [] {})) {
					tookWhole = true;
					REX::INFO("Drops: {:08X} x{} stored whole taken back out of workbench {:08X}, as that item: drop {} went to someone else", item.base, item.count,
						a_yield.bench, a_yield.dropId);
					continue;
				}
				++scrapRefused;
				REX::WARN("Drops: {:08X} x{} left in workbench {:08X}, though drop {} went to someone else: no stack there is that item (its mods and name), and "
						  "our player's own of the same base is never taken",
					item.base, item.count, a_yield.bench, a_yield.dropId);
			}
			if (!plan.out.empty() || tookWhole) {
				++scrapTakenBack;
			}
		}

		// Our copies the workshop took away this frame (its destroyed event named them), and what our scraps put in their
		// workbenches.
		void NoticeScraps(const std::vector<std::uint32_t>& a_named, const std::vector<Destroyed>& a_destroyed, const std::vector<Added>& a_added, Clock::time_point a_now)
		{
			if (OpenMenus::Open(OpenMenus::Menu::kWorkshop)) {
				lastWorkshop = a_now;
			}
			workshopUp = lastWorkshop != Clock::time_point{} && a_now - lastWorkshop <= SCRAP_GRACE;
			for (const auto& added : a_added) {
				yields.Added(added.container, added.base, added.count, added.at);
			}
			for (const auto& destroyed : a_destroyed) {
				const auto copy = std::ranges::find_if(copies, [&](const auto& a_entry) { return a_entry.second.refId == destroyed.ref; });
				yields.Destroyed(copy != copies.end() ? copy->first : 0, destroyed.bench, destroyed.at);
			}
			if (!a_named.empty()) {
				std::vector<std::uint32_t> gone;
				for (const auto& [id, copy] : copies) {
					const bool named = std::ranges::find(a_named, copy.refId) != a_named.end();
					if (DropBook::JudgeCopy(static_cast<bool>(copy.ref.get()), named) == DropBook::CopyGone::kScrapped) {
						gone.push_back(id);
					}
				}
				for (const auto id : gone) {
					ScrappedCopy(id, a_now);
				}
			}
			for (auto& yield : yields.Due(a_now)) {
				if (lostScraps.erase(yield.dropId)) {
					TakeBackYield(yield);
				} else if (scraps.Waiting(yield.dropId) && yieldsKept.size() < DropBook::ScrapYields::MAX_SCRAPS) {
					yieldsKept[yield.dropId] = std::move(yield);
				}
			}
			if (yields.Waiting() == 0) {
				for (const auto id : lostScraps) {
					TakeBackYield({ id, 0, {} });  // its scrap's event was never noted: nothing to take back
				}
				lostScraps.clear();
			}
			// A claim whose answer went with a reconnect is made again (our next record settles it too).
			for (const auto id : scraps.Unanswered()) {
				if (lying.contains(id) && claims.Start(id, a_now)) {
					Claim(id, Protocol::DropClaim::kTake);
				}
			}
		}

		// The workshop's sinks read our copies' ids from another thread.
		void PublishCopyIds()
		{
			std::unordered_set<std::uint32_t> ids;
			for (const auto& [id, copy] : copies) {
				ids.insert(copy.refId);
			}
			std::scoped_lock l{ inboxLock };
			copyRefIds = std::move(ids);
		}

		// a_telling: it goes to the server, which tags what we build with its character from then on (SameWorldAsTold).
		Protocol::DropRecord RecordForServer(bool a_telling)
		{
			std::scoped_lock l{ recordLock };
			auto             out = record.ForServer();
			out.character = a_telling ? world.Tell(WorldRandom()) : world.Key(WorldRandom());
			return out;
		}
	}

	std::uint64_t WorldKey()
	{
		std::scoped_lock l{ recordLock };
		return world.Key(WorldRandom());
	}

	void OnLeftInventory(std::uint32_t a_base, std::int32_t a_count, std::uint32_t a_ref)
	{
		if (!listening || a_count <= 0) {
			return;
		}
		const bool inMenu = OpenMenus::AnyOpen({ OpenMenus::Menu::kPipboy, OpenMenus::Menu::kConsole }) || devDrop.exchange(false);
		if (a_ref == 0 && !inMenu) {
			return;
		}
		std::scoped_lock l{ inboxLock };
		if (leftInbox.size() < MAX_INBOX) {
			leftInbox.push_back({ a_base, a_count, a_ref, inMenu });
		}
	}

	void OnActivated(std::uint32_t a_ref)
	{
		if (!listening) {
			return;
		}
		std::scoped_lock l{ inboxLock };
		if (activatedInbox.size() < MAX_INBOX) {
			activatedInbox.push_back(a_ref);
		}
	}

	void OnPickedUp(std::uint32_t a_ref)
	{
		if (!listening) {
			return;  // not in a session: no friend's world heard of this pickup (DropBook::MayBeOurs)
		}
		placedPickups.PickedUp(a_ref);
	}

	void OnEquipped(std::uint32_t a_base)
	{
		if (!listening) {
			return;
		}
		std::scoped_lock l{ inboxLock };
		if (equippedInbox.size() < MAX_INBOX) {
			equippedInbox.push_back(a_base);
		}
	}

	bool IsCopyRef(std::uint32_t a_ref)
	{
		std::scoped_lock l{ inboxLock };
		return copyRefIds.contains(a_ref);
	}

	bool OnScrapped(std::uint32_t a_ref, std::uint32_t a_bench)
	{
		const auto now = Clock::now();
		std::scoped_lock l{ inboxLock };
		if (a_ref != 0 && a_bench != 0 && destroyedInbox.size() < MAX_INBOX) {
			destroyedInbox.push_back({ a_ref, a_bench, now });  // ours or not: what it put in the workbench is its own
		}
		if (!copyRefIds.contains(a_ref)) {
			return false;
		}
		if (scrappedInbox.size() < MAX_INBOX) {
			scrappedInbox.push_back(a_ref);
		}
		return true;
	}

	void OnAddedFromNowhere(std::uint32_t a_container, std::uint32_t a_base, std::int32_t a_count)
	{
		if (!workshopUp || a_container == 0 || a_container == Protocol::PLAYER_REF_ID || a_count <= 0) {
			return;
		}
		const auto now = Clock::now();
		std::scoped_lock l{ inboxLock };
		if (addedInbox.size() < DropBook::ScrapYields::MAX_ADDED) {
			addedInbox.push_back({ a_container, a_base, a_count, now });
		}
	}

	void RecordMade(std::uint64_t a_nonce)
	{
		std::scoped_lock l{ recordLock };
		record.Made(a_nonce);
	}

	bool HasMade(std::uint64_t a_nonce)
	{
		std::scoped_lock l{ recordLock };
		return record.HasMade(a_nonce);
	}

	void RecordTook(std::uint32_t a_dropId)
	{
		std::scoped_lock l{ recordLock };
		record.Took(a_dropId);
	}

	bool HasTaken(std::uint32_t a_dropId)
	{
		std::scoped_lock l{ recordLock };
		return record.HasTaken(a_dropId);
	}

	bool CanPlace(const Protocol::DroppedItem& a_item)
	{
		return Placeable(a_item);
	}

	bool AddOneTo(RE::TESObjectREFR* a_ref, const Protocol::DroppedItem& a_item)
	{
		const auto object = ItemCopies::InventoryObject(a_item.base);
		if (!a_ref || !object || !Placeable(a_item)) {
			return false;
		}
		auto one = a_item;
		one.count = 1;  // the stack's count is the container's, not its extra data's
		a_ref->AddObjectToContainer(object, ExtraFor(one, object), 1, nullptr, RE::ITEM_REMOVE_REASON::kNone);
		return true;
	}

	void DevDropNext()
	{
		devDrop = true;
	}

	void DevLoseNextPlaced()
	{
		devLosePlaced = true;
	}

	void OnKeptInContainer()
	{
		if (listening) {
			keptInContainer = true;
		}
	}

	void OnPlaced(const Protocol::DroppedItem& a_drop)
	{
		if (a_drop.holder != 0) {
			return;  // a gift's (Gifts')
		}
		++received;
		const auto mine = a_drop.ownerId == localId && localId != 0;
		const auto it = mine ? std::ranges::find(pending, a_drop.nonce, &Pending::nonce) : pending.end();
		if (a_drop.dropId == 0) {
			// Not kept by the server (the session has too many lying about): the item stays on our ground, ours alone.
			if (it != pending.end()) {
				REX::INFO("[tla] g placed drop=0 nonce={} owner={} result=refused", TlaNonce(a_drop.nonce), a_drop.ownerId);
				if (DropBook::AnswerOf(false, it->madeWay, false) == DropBook::Answer::kGiveBack) {
					// It made way as our player left it: back to our world, where it lay if our player is near it, else into their inventory.
					GiveBackLeft(*it, "the server didn't keep it");
				}
				pending.erase(it);
				++refused;
				SayRefused();
			}
			return;
		}
		if (it == pending.end()) {
			REX::INFO("[tla] g placed drop={} nonce={} owner={} result=lying", a_drop.dropId, TlaNonce(a_drop.nonce), a_drop.ownerId);
			lying[a_drop.dropId] = a_drop;
			unplaceable.erase(a_drop.dropId);
			unconfirmed.Heard(a_drop.dropId);  // one of ours: the server has our kPlaced
			return;
		}
		// Our drop, offered to us alone: the item we dropped makes way for a copy like everyone's, and only once it has
		// does the server tell the others (kPlaced), so nobody can take it while it is still in our world.
		const auto ref = it->madeWay ? RE::NiPointer<RE::TESObjectREFR>{} : it->ref.get();
		// Our player's own item, not a copy: OwnGear kOwnDrop, which also lets through a plugin's reference they picked up this
		// session (it->pickedUp), never any other (the copies' kDropCopy stays limited to references this game made). One
		// that made way as our player left it is out of our world already (DropBook::AnswerOf).
		const auto answer = DropBook::AnswerOf(true, it->madeWay, ref && Lies(ref.get()) && Equipment::MayMakeWay(ref.get(), it->pickedUp));
		if (answer != DropBook::Answer::kKept) {
			if (answer == DropBook::Answer::kSwap) {
				MakeWay(*it, ref.get());
			}
			if (!std::exchange(devLosePlaced, false)) {
				Claim(a_drop.dropId, Protocol::DropClaim::kPlaced);
			}
			unconfirmed.Swapped(a_drop);
			lying[a_drop.dropId] = a_drop;
			unplaceable.erase(a_drop.dropId);
			++swapped;
			REX::INFO("[tla] g placed drop={} nonce={} owner={} result=swapped", a_drop.dropId, TlaNonce(a_drop.nonce), a_drop.ownerId);
			if (Log()) {
				if (answer == DropBook::Answer::kSwap) {
					REX::INFO("Drops: drop {} is the session's: {:08X} makes way for a copy", a_drop.dropId, it->refId);
				} else {
					REX::INFO("Drops: drop {} is the session's: it made way already, as our player left it", a_drop.dropId);
				}
			}
		} else {
			// Our player picked it up again before the offer came (or scrapped it, or it is gone): it never lay there for anyone.
			Claim(a_drop.dropId, Protocol::DropClaim::kKept);
			++reclaimed;
			REX::INFO("[tla] g placed drop={} nonce={} owner={} result=kept", a_drop.dropId, TlaNonce(a_drop.nonce), a_drop.ownerId);
			if (Log()) {
				REX::INFO("Drops: drop {} kept: {:08X} was picked up again before the server's answer", a_drop.dropId, it->refId);
			}
		}
		pending.erase(it);
	}

	void OnGone(const Protocol::DropGone& a_gone)
	{
		// A take the engine finished already is recorded before anything else comes in: a grant in the same frame then finds
		// no take at hand.
		SettleTake();
		if (!GrantWaits(a_gone)) {  // one that waits says its line as its take starts (StartWaitingTakes)
			REX::INFO("[tla] g gone drop={} taker={} claimed={} taking={}", a_gone.dropId, a_gone.takerId, claims.Waiting(a_gone.dropId) ? 1 : 0, taking ? taking->dropId : 0);
		}
		unconfirmed.Heard(a_gone.dropId);
		const auto drop = lying.find(a_gone.dropId);
		std::optional<Protocol::DroppedItem> item;
		if (drop != lying.end()) {
			item = drop->second;
			lying.erase(drop);
		}
		const bool ours = claims.Answered(a_gone.dropId);
		switch (scraps.Answered(a_gone.dropId, a_gone.takerId, localId)) {
		case DropBook::Scraps::Outcome::kOurs:
			++scrapped;
			yieldsKept.erase(a_gone.dropId);
			if (Log()) {
				REX::INFO("Drops: drop {} scrapped here is ours; gone for everyone", a_gone.dropId);
			}
			return;
		case DropBook::Scraps::Outcome::kLost:
			// Our copy went in a scrap, but someone else's claim came first: the item is theirs, and not in our world. What
			// the scrap put in the workbench comes back out of it, now or once it is known (NoticeScraps).
			{
				std::scoped_lock l{ recordLock };
				record.Untook(a_gone.dropId);
			}
			++scrapLost;
			REX::WARN("Drops: drop {} went to player {} as our player scrapped our copy of it; the item is theirs, and the components go back", a_gone.dropId,
				a_gone.takerId);
			if (item && lostItems.size() < DropBook::ScrapYields::MAX_SCRAPS) {
				lostItems[a_gone.dropId] = *item;
			}
			if (const auto kept = yieldsKept.find(a_gone.dropId); kept != yieldsKept.end()) {
				TakeBackYield(kept->second);
				yieldsKept.erase(kept);
			} else {
				lostScraps.insert(a_gone.dropId);
			}
			return;
		case DropBook::Scraps::Outcome::kNotScrapped:
			break;
		}
		if (a_gone.takerId == localId && localId != 0) {
			if (pickedUnblocked.erase(a_gone.dropId)) {
				std::scoped_lock l{ recordLock };
				record.Took(a_gone.dropId);
				++taken;
				return;
			}
			if (taking && taking->dropId == a_gone.dropId) {
				return;  // already being taken
			}
			if (grantsWaiting.Has(a_gone.dropId)) {
				return;  // its take waits for the one at hand already (a repeated claim's answer)
			}
			if (!ours) {
				bool held = false;
				{
					std::scoped_lock l{ recordLock };
					held = record.HasTaken(a_gone.dropId);
				}
				RemoveCopy(a_gone.dropId);
				if (!held) {
					// Granted to a claim we no longer make (from before a load): it lies there again for anyone.
					Claim(a_gone.dropId, Protocol::DropClaim::kGiveBack);
					++givenBack;
				}
				return;  // else our record says our world has it (the server made the session agree with it)
			}
			BeginTake(a_gone.dropId, std::move(item));
			return;
		}
		// Someone else's now, or back with its owner: our copy goes, and the item too if our player picked it up all the same.
		if (pickedUnblocked.erase(a_gone.dropId)) {
			if (item && TakeBack(*item)) {
				++takenBack;
				REX::WARN("Drops: drop {} went to player {} while our player had picked it up; taken out of their inventory again", a_gone.dropId, a_gone.takerId);
			} else {
				++dupRisk;
				REX::WARN("Drops: drop {} went to player {} while our player had picked it up, and it isn't there to take back; both have it", a_gone.dropId,
					a_gone.takerId);
			}
		}
		RemoveCopy(a_gone.dropId);
		if (ours && a_gone.takerId != 0) {
			++takenFirst;
			Hud::Notify(Text::Get("drops.taken_first"));
		}
	}

	void OnList(const Protocol::DropList& a_list)
	{
		std::ranges::copy_if(a_list.drops, std::back_inserter(listing), [](const Protocol::DroppedItem& a_drop) { return a_drop.holder == 0; });  // the gifts are Gifts'
		if (!a_list.last) {
			return;
		}
		std::map<std::uint32_t, Protocol::DroppedItem> now;
		for (auto& drop : listing) {
			unconfirmed.Heard(drop.dropId);
			now[drop.dropId] = std::move(drop);
		}
		listing.clear();
		{
			std::vector<std::uint32_t> ids;
			for (const auto& [id, drop] : now) {
				ids.push_back(id);
			}
			REX::INFO("[tla] g list drops={}", TlaIds(ids, TlaDrop));
		}
		for (const auto& [id, drop] : lying) {
			if (!now.contains(id)) {
				RemoveCopy(id);
			}
		}
		lying = std::move(now);
	}

	void Frame()
	{
		if (!listening) {
			return;
		}
		const auto                 now = Clock::now();
		std::vector<Left>          left;
		std::vector<std::uint32_t> activated;
		std::vector<std::uint32_t> blocked;
		std::vector<std::uint32_t> scrappedNow;
		std::vector<Destroyed>     destroyed;
		std::vector<Added>         added;
		TakeInbox(left, activated, blocked, scrappedNow, destroyed, added);
		NoticeDrops(left, now);
		SettleDrops(now, false);
		NoticeActivations(activated, now);
		FinishTake(now);
		NoticeScraps(scrappedNow, destroyed, added, now);
		PlaceCopies(now);
		ShowCopies(blocked, now);
		PublishCopyIds();
		NoteCarried();
		if (keptInContainer.exchange(false) && !std::exchange(hinted, true)) {
			Hud::Notify(Text::Get("drops.container_hint"));
		}
	}

	// The flags HandlePositionPlayerRequest tests (1.11.240: player +940 and +9A0; DropBook::MoveStarting).
	static_assert(offsetof(RE::PlayerCharacter, queuedTargetLoc) + offsetof(RE::PLAYER_TARGET_LOC, isValid) == 0x940);
	static_assert(offsetof(RE::PlayerCharacter, queuedFlightLoc) + offsetof(RE::PLAYER_TARGET_LOC, isValid) == 0x9A0);

	void BeforeMove()
	{
		if (!listening || pending.empty()) {
			return;
		}
		// The hook runs every frame: only a frame whose call will move the player is a move (DropBook::MoveStarting).
		const auto player = Player();
		if (!player) {
			return;
		}
		const bool target = player->queuedTargetLoc.isValid;
		const bool flight = player->queuedFlightLoc.isValid;
		if (!DropBook::MoveStarting(target, flight)) {
			return;
		}
		const auto waiting = std::ranges::count_if(pending, [](const Pending& a_pending) { return !a_pending.madeWay; });
		REX::INFO("Drops: a move of our player starts ({} queued); {} drop(s) of ours waiting for the server make way now", target ? "a target" : "a flight", waiting);
		SettleDrops(Clock::now(), true);
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void OnWelcome(std::uint64_t a_session, std::uint32_t a_playerId)
	{
		localId = a_playerId;
		{
			std::scoped_lock l{ recordLock };
			record.Bind(a_session);
		}
		hinted = false;
		refusalSaid = false;
		standInMissSaid = false;
		listening = true;
		const auto told = RecordForServer(true);
		Send(Protocol::Encode(told));
		REX::INFO("[tla] g welcome me={} made={} took={}", a_playerId, TlaIds(told.made, TlaNonce), TlaIds(told.taken, TlaDrop));
		REX::INFO("Drops: welcomed; our record of this session sent");
	}

	void SendRecord()
	{
		if (listening) {
			Send(Protocol::Encode(RecordForServer(true)));
			REX::INFO("[tla] g record");  // after a load: outside the model (logtrace.py stops there)
		}
	}

	void DiscardCopies(bool a_save)
	{
		// Before a save, a copy lying switched on in a cell stays where it is, kept out of the save all the same
		// (SaveGuard::KeepThroughSave): taken out and placed anew, every item a friend dropped vanished for a moment at each
		// save. The rest go as before a load.
		std::uint32_t kept = 0;
		std::erase_if(copies, [&](auto& a_entry) {
			auto&      copy = a_entry.second;
			const auto ref = copy.ref.get();
			if (a_save && ref && Lies(ref.get()) && RemotePlayers::KeepCopyThroughSave(ref.get())) {
				++kept;
				return false;
			}
			if (ref && Loose(ref.get())) {
				RemotePlayers::Discard(copy.ref, copy.placedAt);
			}
			return true;
		});
		if (kept > 0) {
			REX::INFO("Drops: {} copy(ies) of friends' items stay where they lie through the save, kept out of it", kept);
		}
		PublishCopyIds();
		if (taking) {
			// A take not checked yet: settled now, so the save's record says what its inventory holds. In it, the take is
			// recorded; not, the item lies there again for anyone (our copy goes with the others).
			if (TakeDone(*taking)) {
				RecordTake(*taking);
			} else {
				REX::WARN("Drops: the take of drop {} ({:08X}) hadn't finished by the save; it lies there again", taking->dropId, taking->base);
				FailTake(*taking);
			}
			taking.reset();
		}
		// Grants whose take never started: the item never came to our world, so it lies there again for anyone (their copies
		// went with the others above, or stay through a save as the others do).
		for (const auto& grant : grantsWaiting.TakeAll()) {
			REX::WARN("Drops: drop {} was ours, its take waiting for another; it lies there again", grant.dropId);
			Claim(grant.dropId, Protocol::DropClaim::kGiveBack);
			++givenBack;
		}
	}

	void OnGameLoaded()
	{
		// Our references went with the world before the load. Our drops not answered yet are in the loaded save or not:
		// either way our record (the save's) says what our world holds now.
		copies.clear();
		pending.clear();
		taking.reset();
		grantsWaiting.Clear();
		pickedUnblocked.clear();
		claims.Clear();
		scraps.Clear();  // the loaded world's record says whether it took them
		lastWorkshop = {};
		workshopUp = false;
		yields.Clear();
		yieldsKept.clear();
		lostScraps.clear();
		lostItems.clear();
		unconfirmed.Clear();  // the loaded world's record says whether they left it
		seenLoose.Clear();
		unplaceable.clear();
		carriedBefore.reset();
		usedNow.clear();
		std::scoped_lock l{ inboxLock };
		leftInbox.clear();
		activatedInbox.clear();
		equippedInbox.clear();
		blockedInbox.clear();
		scrappedInbox.clear();
		destroyedInbox.clear();
		addedInbox.clear();
		copyRefIds.clear();
	}

	std::vector<std::uint8_t> SaveRecord()
	{
		std::scoped_lock l{ recordLock };
		NoteHistory();
		return record.Empty() ? std::vector<std::uint8_t>{} : record.Save();
	}

	void LoadRecord(std::span<const std::uint8_t> a_bytes)
	{
		auto loaded = DropBook::Record::Load(a_bytes);
		if (!loaded) {
			REX::WARN("Drops: ignoring an unreadable record of items given");
		}
		std::scoped_lock l{ recordLock };
		record.Replace(loaded ? std::move(*loaded) : DropBook::Record{});
	}

	void RevertRecord()
	{
		std::scoped_lock l{ recordLock };
		record.Replace(DropBook::Record{});
		world.Revert();
	}

	std::vector<std::uint8_t> SaveWorld()
	{
		std::scoped_lock l{ recordLock };
		return world.Save(WorldRandom());
	}

	void LoadWorld(std::span<const std::uint8_t> a_bytes)
	{
		std::scoped_lock l{ recordLock };
		world.Loaded(a_bytes);
	}

	void OnBeforeLoad(std::string_view a_name)
	{
		std::optional<std::int64_t> written;
		if (const auto folder = Identity::DataFolder(); folder && !a_name.empty()) {
			const auto      saves = folder->parent_path() / "Saves";
			auto            name = std::string{ a_name.substr(0, a_name.find('\0')) };
			std::error_code ec;
			if (!name.ends_with(".fos")) {
				name += ".fos";
			}
			if (const auto time = std::filesystem::last_write_time(saves / name, ec); !ec) {
				written = UnixNow() - std::chrono::duration_cast<std::chrono::seconds>(std::filesystem::file_time_type::clock::now() - time).count();
			}
		}
		std::scoped_lock l{ recordLock };
		loadedWritten = written;
	}

	void OnWorldStarted(bool a_newGame, std::uint64_t a_character, bool a_dev)
	{
		placedPickups.Clear();  // what the last world's player picked up: this one's inventory is the save's
		std::scoped_lock l{ recordLock };
		const bool unknown = !a_newGame && !world.HasSaved();  // a save the mod wrote nothing in
		world.Started(a_newGame, a_character, WorldRandom());
		const auto written = std::exchange(loadedWritten, std::nullopt);
		const auto key = world.Key(WorldRandom());
		history = {};
		historyPath.clear();
		// Only a world whose key is made from its character's ID: a save without a key can be told to be of that world.
		const auto folder = key == CharacterBinding::World::FromCharacter(a_character) ? Identity::DataFolder() : std::nullopt;
		if (!folder) {
			return;
		}
		historyPath = *folder / CharacterBinding::HistoryName(key, a_dev);
		if (std::ifstream in{ historyPath, std::ios::binary }) {
			if (auto kept = RecordHistory::Load(std::string{ std::istreambuf_iterator<char>{ in }, {} })) {
				history = std::move(*kept);
			} else {
				REX::WARN("Drops: {} can't be read: begun afresh", historyPath.filename().string());
			}
		}
		if (unknown && record.Bare()) {
			const auto bytes = written ? history.At(*written) : nullptr;
			if (auto was = bytes ? DropBook::Record::Load(*bytes) : std::nullopt; was && !was->Bare()) {
				record.Replace(std::move(*was));
				REX::INFO("Drops: the loaded save was made without the mod (or its .f4se file is gone): what it holds of the items given is what the save before it held");
			} else if (!written || history.Size() != 0) {
				REX::INFO("Drops: the loaded save says nothing of the items given ({}): read as a save from before them", written ? "none are kept for its time" : "its file wasn't found");
			}
		}
		NoteHistory();
	}

	bool SameWorldAsTold()
	{
		std::scoped_lock l{ recordLock };
		return world.SameAsTold();
	}

	void Reset()
	{
		const auto tlaTake = taking ? taking->dropId : 0;
		const auto tlaTaken = taken;
		const auto tlaRestored = restored;
		listening = false;
		placedPickups.Clear();  // the session's pickups: one from before the next session is no drop of it (DropBook::MayBeOurs)
		runtimeSaid.clear();
		tlaResetting = true;
		GiveBackUnconfirmed();  // before our copies go: the session may never have heard those left our world
		for (const auto& drop : pending) {
			if (drop.madeWay) {
				GiveBackLeft(drop, "the session ended before the server's answer");  // the server lets its offer go as we leave
			}
		}
		DiscardCopies();
		tlaResetting = false;
		REX::INFO("[tla] g reset take={} result={} restored={}", tlaTake, tlaTake == 0 ? "none" : taken != tlaTaken ? "took" : "failed", restored - tlaRestored);
		OnGameLoaded();
		lying.clear();
		listing.clear();
		outgoing.clear();
		localId = 0;
		std::scoped_lock l{ recordLock };
		record.Bind(0);
		world.Untold();  // the next session's server has heard of no world of ours
	}

	std::string List()
	{
		std::string out = std::format("lying={} copies={} pending={}", lying.size(), copies.size(), pending.size());
		for (const auto& [id, drop] : lying) {
			const auto copy = copies.find(id);
			out += std::format("; drop {} base={:08X} x{} mods={} tpl={} owner={} at {:08X}/{:08X} ({:.0f},{:.0f},{:.0f}) copy={}", id, drop.base, drop.count, drop.mods.size(),
				drop.templateIndex, drop.ownerId, drop.cell, drop.worldspace, drop.x, drop.y, drop.z, copy != copies.end() ? std::format("{:08X}", copy->second.refId) : "none");
		}
		for (const auto& entry : pending) {
			out += std::format("; pending {:08X} base={:08X} x{} {}", entry.refId, entry.base, entry.count, entry.madeWay ? "made way" : entry.reported ? "reported" : "settling");
		}
		const auto ours = RecordForServer(false);
		out += std::format("; record: session={:016X} made={} taken={} character={:016X}", ours.sessionId, ours.made.size(), ours.taken.size(), ours.character);
		return out;
	}

	std::string ItemMods(std::uint32_t a_base)
	{
		const auto player = Player();
		const auto list = player ? player->inventoryList : nullptr;
		if (!list) {
			return "error: no inventory";
		}
		std::string out;
		int         stacks = 0;
		RE::BSAutoReadLock l{ list->rwLock };
		for (auto& item : list->data) {
			if (!item.object || item.object->GetFormID() != a_base) {
				continue;
			}
			for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
				++stacks;
				out += std::format("; stack x{}", stack->count);
				const auto extra = stack->extra.get();
				const auto instance = extra ? extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
				if (instance && instance->values) {
					out += std::format(" tpl={} mods=", instance->itemIndex);
					for (const auto& data : instance->GetIndexData()) {
						if (!data.disabled && data.objectID != 0) {
							out += std::format("{:08X},", data.objectID);
						}
					}
				}
				if (extra && extra->HasType(RE::EXTRA_DATA_TYPE::kHealth)) {
					out += std::format(" health={:.2f}", extra->GetHealthPerc());
				}
				if (const auto text = extra ? extra->GetByType<RE::ExtraTextDisplayData>() : nullptr; text && !text->displayName.empty()) {
					out += std::format(" name='{}'", text->displayName.c_str());
				}
			}
		}
		return std::format("{:08X}: stacks={}", a_base, stacks) + out;
	}

	std::string Describe()
	{
		return std::format("drops: lying={} copies={} dropped={} notGiven={} reported={} refused={} swapped={} received={} placed={} placeFailed={} removed={} claimed={} taken={} "
		                   "takeFailed={} givenBack={} takenFirst={} reclaimed={} unblocked={} takenBack={} dupRisk={} lost={} byScan={} notScanned={} blockLate={} unconfirmed={} restored={} restoreFailed={} "
		                   "scrapped={} scrapLost={} scrapWaiting={} scrapTakenBack={} scrapShort={} scrapRefused={} droppedPlaced={} placedPickups={} standInPresses={} takesViaStandIn={} grantsWaited={} takenShort={} madeWayLeaving={} givenBackLeft={}",
			lying.size(), copies.size(), dropped, notGiven, reported, refused, swapped, received, placed, placeFailed, removed, claimed, taken, takeFailed, givenBack, takenFirst,
			reclaimed, unblocked, takenBack, dupRisk, lost, foundByScan, notScanned, blockLate, unconfirmed.Size(), restored, restoreFailed, scrapped, scrapLost, scraps.Size(), scrapTakenBack, scrapShort, scrapRefused,
			droppedPlaced, placedPickups.Size(), standInPresses, takesViaStandIn, grantsWaited, takenShort, madeWayLeaving, givenBackLeft);
	}
}
