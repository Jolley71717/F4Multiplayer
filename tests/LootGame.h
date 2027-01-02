#pragma once

// One player's game as far as loot goes, driven against a real Server (ServerFixture). The plugin's own
// loot code runs in it: LootSync::Loot, as WorldSync owns it (the scope rule on both ends, the ledger, the
// queue of changes waiting for a container or a death, the save's record), and StorageView::Client, as
// Storage.cpp runs it. What stands in for the engine is only what WorldSync and Storage read from it and
// change in it (LootSync::World, StorageView::Engine): what the containers hold, what is loaded, what is
// alive. The calls come in the plugin's order (Session's packet loop, WorldSync::Frame, FlushLoot before a
// save or a load, the co-save records, Session::OnGameLoaded); the test plays the player, and the server's
// packets go through Protocol as they do in a game.

#include "ServerFixture.h"

#include "game/CompanionRules.h"
#include "game/GearMoves.h"
#include "game/GearRecord.h"
#include "game/GearWire.h"
#include "game/LootSync.h"
#include "game/PileStacks.h"
#include "game/ResyncRecord.h"
#include "game/ShareRecord.h"
#include "game/StashWorld.h"
#include "game/StorageRecord.h"
#include "game/StorageView.h"
#include "game/SupplyLines.h"

#include <array>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

namespace LootTest
{
	using namespace TestServer;
	using Clock = LootSync::Clock;
	using Packets = std::vector<std::vector<std::uint8_t>>;

	constexpr Clock::duration APPLY_INTERVAL = std::chrono::milliseconds{ 250 };  // WorldSync's retry interval

	inline bool IsType(const std::vector<std::uint8_t>& a_packet, MT a_type)
	{
		return Protocol::PeekType(a_packet) == a_type;
	}

	struct Game final :
		LootSync::World,
		StorageView::Engine
	{
		using Stock = std::map<std::uint32_t, std::map<std::uint32_t, std::int64_t>>;  // holder -> item -> count

		PeerId        peer = 0;
		std::uint64_t identity = 0;
		// What the engine knows about the forms (WorldSync reads these): unknown items are junk, unknown
		// holders plain containers.
		std::unordered_map<std::uint32_t, LootScope::ItemFacts>   items;
		std::unordered_map<std::uint32_t, LootScope::HolderFacts> holderFacts;
		std::set<std::pair<std::uint32_t, std::uint32_t>>         questStacks;  // holder, item
		std::set<std::uint32_t>                                   away;         // holders not loaded here
		Stock                                 holders;
		std::map<std::uint32_t, std::int64_t> carried;
		std::map<std::uint32_t, std::uint32_t> companions;  // our player's (CurrentCompanionFaction) -> the player whose game runs them (0: nobody yet)
		std::set<std::uint32_t>               dead;  // actors dead here (WorldSync's dead set; the kill is applied)
		// Weapons and armor (Storage::SetGear): one counts in holders and carried by our game's own number for its class, which no other
		// game's is. gear: in the pile too. gearUntold: containers whose guns can't be told now.
		GearWire::Wire                        wire;
		bool                                  gear = false;
		std::set<std::uint32_t>               gearUntold;
		std::uint32_t                         gearSent = 0;  // names sent, and messages with a gun in them

		LootSync::Loot                        loot;
		Clock::time_point                     now{};  // the game's clock: tests move it on
		std::uint64_t                         sessionId = 0;
		std::uint32_t                         localId = 0;
		Protocol::SessionRules                rules;  // the welcome's
		std::vector<LootSync::Move>           moves;  // since the last frame (WorldSync's inbox)
		std::uint32_t                         applied = 0;   // other players' changes put into this world
		std::uint32_t                         requests = 0;  // world requests sent (after Hello)
		std::uint32_t                         caughtUp = 0;  // kStorageCaughtUp markers read
		// Shared storage, as Storage.cpp runs it: our game is the host's (its server's own game: the test sets the server's
		// hostIdentity to ours and marks our peer local).
		bool                                  host = false;
		StorageView::Client                   storage{ *this };
		bool                                  connected = false;
		std::optional<std::uint32_t>          menu;        // the container our menu is open on
		std::optional<std::uint32_t>          benchView;   // the workbench our workshop mode or crafting menu reads (Storage's bench)
		// The host's supply lines (SupplyLines.h): what the host's game told (its Reporter), what ours heard, and the
		// workbenches viewed with benchView (Storage's bench.supply, OpenSupply).
		SupplyLines::Reporter                 reporter;
		SupplyLines::Heard                    heard;
		std::vector<std::uint32_t>            supply;
		SupplyLines::Views                    supplyViews;
		std::function<void(std::uint32_t)>    whileListing;    // what happens in the game as a container is read, on another thread
		bool                                  playerHere = true;  // whether our player can be given things now
		std::set<std::uint32_t>               npcs;            // who IsNpc says yes for
		std::uint32_t                         listingNow = 0;  // the container being listed (Storage::SharedBench)
		std::set<std::uint32_t>               lost;  // the host's workbenches whose settlement its player owns no longer (GiveBack)
		// Our scripts' changes at a workbench another game keeps (Storage::LocalChange), handled before the view's next change.
		std::vector<LootSync::Move>           local;
		bool                                  hideAsked = false;
		std::array<std::uint32_t, static_cast<std::size_t>(StorageView::Notice::kCount)> notices{};
		// Items of ours that weren't moved where an engine call said (our player lacked them): see ChangePlayer.
		std::int64_t                          lacked = 0;
		// Refusals of our moves at containers players built (kStorageRefused naming a builder) heard.
		int builtRefusals = 0;
		// Moves the session's numbering can't carry (FormTranslate drops them at Session::SendOut): the items here.
		std::set<std::uint32_t>               untranslatable;
		// Containers players built that this game has (WorkshopSync's): a runtime reference -> its piece's key (builder 0:
		// our own piece).
		std::map<std::uint32_t, BuiltHolders::Key> built;

		struct Save
		{
			Stock                                  holders;
			std::map<std::uint32_t, std::int64_t>  carried;
			Protocol::WorldRequest                 point;  // the co-save record (session 0: none)
			std::vector<LootSync::Pending>         waiting;
			std::uint64_t                          movesSession = 0;  // Storage's record: our unanswered moves
			std::vector<Protocol::ContainerChange> unanswered;
			std::vector<std::uint32_t>             lacks;      // and our numbered moves its world lacks
			std::uint32_t                          lacksFrom = 0;
			std::vector<std::uint32_t>             gaveBack;   // and our takes whose shortfall it gave back
			StorageView::PileStash::Kept           pile;       // and our stash in the one pile
			std::map<StashWorld::Key, std::int64_t> stashLater;  // what waits for its container (StashWorld::Record)
			BuiltHolders::Book                     book;  // WorldSync's session record, version 2
			std::map<std::uint32_t, BuiltHolders::Key> built;
			std::uint32_t                          version = 0;  // the session record's (ResyncRecord::VersionFor)
			std::vector<std::uint8_t>              shares = {};    // our player's shares that wait (ShareRecord)
			StashWorld::Mirrored                   mirrored = {};  // what the session put into our copies (StashWorld::Record)
			std::vector<std::uint8_t>              gear = {};      // the weapons and armor of all of these (GearRecord)
			std::map<std::uint32_t, GearStacks::Entry> guns = {};  // what the world's own (holders, carried) are: the engine saves the things themselves
		};

		Game(PeerId a_peer, std::uint64_t a_identity) :
			peer(a_peer), identity(a_identity)
		{
			storage.SetOurs([this](std::uint32_t a_id) { return loot.Ours(a_id); });
		}

		// The one pile (StorageView::Engine, "the one pile"): off, our game has no part in it.
		bool                    pools = false;
		bool                    related = false;  // our save comes from the host's, or theirs from ours
		std::set<std::uint32_t> used;             // containers our player used

		// Storage's stash at a container that isn't in memory (a cell nobody is in): changed once it is.
		std::set<std::uint32_t> unloaded;
		StashWorld::Later       stashLater;
		StashWorld::Mirrored    mirrored;  // what the session put into our own copies

		void         CopyMoved(const Protocol::ContainerChange& a_change, bool a_ours) override { mirrored.Moved({ a_change.container, a_change.item }, a_change.count, a_ours); }
		std::int64_t MirroredIn(std::uint32_t a_container, std::uint32_t a_item) override { return mirrored.Of({ a_container, a_item }); }
		void         Unput(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count, bool a_ours) override { mirrored.Unput({ a_container, a_item }, a_count, a_ours); }
		std::optional<std::int64_t> PutThere(std::uint32_t a_container, std::uint32_t a_item) override { return mirrored.Now({ a_container, a_item }); }

		std::int64_t ChangeStash(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count) override
		{
			return stashLater.Change(
				a_container, a_item, a_count, !unloaded.contains(a_container), [this](auto a_c, auto a_i, auto a_n) { return ChangeCopy(a_c, a_i, a_n); },
				[this](auto a_c, auto a_i, auto a_n) { storage.StashShort(a_c, a_i, a_n); });
		}

		void SettleStash()
		{
			stashLater.Settle([this](std::uint32_t a_c) { return !unloaded.contains(a_c) && !storage.State().Views(a_c); },
				[this](auto a_c, auto a_i, auto a_n) { return ChangeCopy(a_c, a_i, a_n); }, [this](auto a_c, auto a_i, auto a_n) { storage.StashShort(a_c, a_i, a_n); });
		}

		bool Pools() override { return pools; }
		bool Related() override { return related; }
		bool Used(std::uint32_t a_container) override { return used.contains(a_container); }
		bool UsedByUs(std::uint32_t a_container) override { return used.contains(a_container); }
		bool Named(std::uint32_t a_item) override { return !untranslatable.contains(a_item); }
		bool PileChange(const Protocol::IndexedContainerChange& a_change) override { return storage.PileChange(a_change); }
		bool PileBack(std::uint32_t a_index) override { return storage.PileBack(a_index); }
		bool OwnShare(std::uint32_t a_index) override { return storage.OwnShare(a_index); }
		bool PlayerHere() override { return playerHere; }
		void Rewound(std::uint32_t a_next) override { storage.Rewound(a_next); }

		// Connects and says hello with what our world has, as Session does; returns the player ID.
		std::uint32_t Join(Fixture& a_f, const std::string& a_name)
		{
			auto hello = Fixture::MakeHello(a_name, identity);
			hello.world = loot.Hello(now);
			(void)wire.ToServer(Protocol::Encode(hello));  // (Session::SendOut)
			const auto welcome = a_f.Join(peer, hello);
			REQUIRE(welcome);
			sessionId = welcome->sessionId;
			localId = welcome->playerId;
			rules = welcome->rules;
			lootRule.OnWelcome(rules.perPlayerLoot);  // WorldSync::OnWelcome: the host's rule, never our own ini's
			connected = true;
			loot.OnWelcome(sessionId, localId);
			mirrored.Play(sessionId);  // Storage::OnWelcome
			storage.OnWelcome(welcome->rules.KeepsStorage(), host, sessionId);
			storage.SetShared(welcome->rules.sharedStorage, std::nullopt, false);
			gear = StorageGate::GearHalf::Of(rules, host).on;
			heard.Clear();  // Storage::OnWelcome
			reporter.Forget();
			supply.clear();
			supplyViews.Clear();
			return localId;
		}

		// The connection goes (Session: Storage first, then WorldSync forgets the frame's packets). What the server
		// sent and we hadn't read is lost with it.
		void Disconnect(Fixture& a_f)
		{
			storage.OnDisconnected();
			heard.Clear();
			supply.clear();
			supplyViews.Clear();
			loot.OnDisconnected();
			outbox.clear();
			connected = false;
			menu.reset();
			a_f.fake->Drop(peer);
			REQUIRE(a_f.fake->Settle());  // else what the server still sends the old link would come over the next one
			a_f.fake->Take(peer);
		}

		// The player takes from a holder in their own game (no more than it holds). The game sees the move
		// at once; a frame reports it (a_frame false: the frame never comes before the next save or load).
		void Take(Fixture& a_f, std::uint32_t a_holder, std::uint32_t a_item, std::int64_t a_count, bool a_frame = true)
		{
			const auto before = GunStacks(a_holder);
			auto&      have = holders[a_holder][a_item];
			const auto n = (std::min)(have, a_count);
			have -= n;
			carried[a_item] += n;
			if (Protocol::IsGearNumber(a_item) && gear) {
				GunMoved(a_f, a_holder, a_item, -static_cast<std::int32_t>(n), before, a_frame);
				return;
			}
			Moved(a_f, { a_holder, a_item, -static_cast<std::int32_t>(n) }, a_frame);
		}

		// ---- the engine's moves of guns, as StorageGuard notes them -----------------------------------------------

		std::vector<StorageGate::Note> notes;
		std::set<std::uint32_t>        unreadable;  // containers whose stacks can't be read as something moves
		std::set<std::uint32_t>        giftsAt;     // guns of which a gift's copy lies in the chest (Gifts::Touches)
		std::uint32_t                  unknown = 0;

		// A holder's guns, a stack for each class.
		std::vector<GearStacks::Stack> GunStacks(std::uint32_t a_holder)
		{
			std::vector<GearStacks::Stack> out;
			if (const auto h = holders.find(a_holder); h != holders.end()) {
				for (const auto& [item, count] : h->second) {
					if (const auto gun = wire.Find(item); gun && count > 0) {
						const auto made = GearStacks::ItemOf(*gun);
						out.push_back({ .base = made.base, .count = static_cast<std::int32_t>(count), .templateIndex = made.templateIndex, .mods = made.mods, .health = made.health, .name = made.name });
					}
				}
			}
			return out;
		}

		void GunMoved(Fixture& a_f, std::uint32_t a_holder, std::uint32_t a_item, std::int32_t a_count, const std::vector<GearStacks::Stack>& a_before, bool a_frame)
		{
			const auto        base = wire.Find(a_item)->base;
			StorageGate::Note note{ .container = a_holder, .base = base, .before = a_before, .after = GunStacks(a_holder), .events = { { base, a_count, true } } };
			if (unreadable.contains(a_holder)) {
				note.after.reset();
			}
			StorageGate::Trim(note);
			notes.push_back(std::move(note));
			if (a_frame) {
				Frame(a_f);
			}
		}

		// StorageGuard::Take, and what WorldSync does with it.
		std::set<std::uint32_t> TakeNotes()
		{
			std::set<std::uint32_t> again;
			const auto              made = std::exchange(notes, {});
			const auto              others = std::exchange(unnoted, {});
			for (const auto& note : made) {
				const auto told = GearMoves::Of(note, wire, [&](const auto& a_gun) { return giftsAt.contains(wire.Number(a_gun)); });
				moves.insert(moves.end(), told.moves.begin(), told.moves.end());
				unknown += static_cast<std::uint32_t>(told.unknown);
				if (told.again) {
					again.insert(note.container);
				}
			}
			if (!host) {
				for (const auto& [container, bases] : others.All()) {
					again.insert(container);
				}
				return again;
			}
			const auto by = [&](std::uint32_t a_who) {
				return a_who == Protocol::PLAYER_REF_ID ? PileStacks::By::kPlayer : OurCompanion(a_who) ? PileStacks::By::kCompanion : IsNpc(a_who) ? PileStacks::By::kNpc : PileStacks::By::kOther;
			};
			for (const auto& [container, told] : looked.Take(others, made, [&](auto a_c) { return ReadGuns(a_c); }, by, wire, [&](auto, const auto& a_gun) { return giftsAt.contains(wire.Number(a_gun)); })) {
				moves.insert(moves.end(), told.moves.begin(), told.moves.end());
				unknown += static_cast<std::uint32_t>(told.unknown);
				npcKnown += told.npcKnown;
				npcUnknown += told.npcUnknown;
				if (told.again) {
					again.insert(container);
				}
			}
			return again;
		}

		// Guns that moved at a container of the pile with no note of ours: StorageGuard's events, and what it looked at last.
		PileStacks::Events unnoted;
		PileStacks::Book   looked;
		std::int64_t       npcKnown = 0;
		std::int64_t       npcUnknown = 0;

		std::optional<PileStacks::Stacks> ReadGuns(std::uint32_t a_holder) { return unreadable.contains(a_holder) ? std::nullopt : std::optional{ GunStacks(a_holder) }; }

		[[nodiscard]] bool GunsMovedAt(std::uint32_t a_holder) const { return unnoted.At(a_holder) || std::ranges::contains(notes, a_holder, &StorageGate::Note::container); }

		// StorageGuard::Look.
		void Look(std::uint32_t a_holder, bool a_changed)
		{
			if (gear && (a_changed || !GunsMovedAt(a_holder))) {
				looked.Keep(a_holder, ReadGuns(a_holder));
			}
		}

		// Storage::GearUnknown.
		void GearUnknown(std::uint32_t a_container)
		{
			if (host) {
				storage.State().Unlist(a_container);
			} else {
				storage.CopyShort(a_container);
			}
		}

		// An NPC of this game takes from a holder (a companion told to loot it, or anyone else): WorldSync's NoteTaken.
		void NpcTakes(Fixture& a_f, std::uint32_t a_npc, std::uint32_t a_holder, std::uint32_t a_item, std::int64_t a_count, bool a_frame = true)
		{
			const auto n = -Change(holders[a_holder][a_item], -a_count);
			holders[a_npc][a_item] += n;
			if (Protocol::IsGearNumber(a_item) && gear) {
				unnoted.Moved(a_holder, wire.Find(a_item)->base, -n, a_npc);
				if (a_frame) {
					Frame(a_f);
				}
				return;
			}
			Moved(a_f, { a_holder, a_item, -static_cast<std::int32_t>(n), a_npc }, a_frame);
		}

		bool OurCompanion(std::uint32_t a_taker) override
		{
			const auto it = companions.find(a_taker);
			return CompanionRules::TakesForUs(it != companions.end(), it != companions.end() ? it->second : 0, localId);
		}

		void Put(Fixture& a_f, std::uint32_t a_holder, std::uint32_t a_item, std::int64_t a_count, bool a_frame = true)
		{
			const auto before = GunStacks(a_holder);
			auto&      have = carried[a_item];
			const auto n = (std::min)(have, a_count);
			have -= n;
			holders[a_holder][a_item] += n;
			if (Protocol::IsGearNumber(a_item) && gear) {
				GunMoved(a_f, a_holder, a_item, static_cast<std::int32_t>(n), before, a_frame);
				return;
			}
			Moved(a_f, { a_holder, a_item, static_cast<std::int32_t>(n) }, a_frame);
		}

		// A script moves things in a container our player built (a_count < 0: out of it, no more than it holds), told at once as
		// WorldSync tells a sum that is due (MachineShare::ScriptedMoves). a_told false: it isn't yet (the next one's to tell).
		void MachineScript(Fixture& a_f, std::uint32_t a_holder, std::uint32_t a_item, std::int64_t a_count, bool a_told = true)
		{
			const auto done = Change(holders[a_holder][a_item], a_count);
			if (a_told) {
				MachineTold(a_f, a_holder, a_item, static_cast<std::int32_t>(done));
			}
		}

		// The same, told late: a_count goes out though the holder has changed since.
		void MachineTold(Fixture& a_f, std::uint32_t a_holder, std::uint32_t a_item, std::int32_t a_count)
		{
			TellMachines({ { a_holder, a_item, a_count } });
			SendOut(a_f);
		}

		void TellMachines(const std::vector<LootSync::Move>& a_moves)
		{
			if (!loot.TellsMachines()) {
				return;
			}
			for (auto& packet : loot.ReportMachines(a_moves, *this)) {
				outbox.push_back(std::move(packet));
			}
		}

		// The player kills an actor in their game: WorldSync reports the death ahead of the frame's moves.
		void Kill(Fixture& a_f, std::uint32_t a_actor)
		{
			dead.insert(a_actor);
			a_f.fake->Deliver(peer, Protocol::Encode(Protocol::ActorDeath{ a_actor, 0, true }, MT::kReportDeath));
		}

		// A build from before the scope rule, or a changed one: the move goes out as it is.
		void SendRaw(Fixture& a_f, std::uint32_t a_holder, std::uint32_t a_item, std::int32_t a_count)
		{
			a_f.fake->Deliver(peer, Protocol::Encode(Protocol::ContainerChange{ a_holder, a_item, a_count }, MT::kReportContainer));
		}

		// Everything the server has sent us so far, in order (what Session's packet loop would get).
		Packets Fetch(Fixture& a_f)
		{
			Sync(a_f, peer);
			Packets out;
			for (auto& packet : a_f.fake->Take(peer)) {
				if (onWire) {
					onWire->push_back(packet);
				}
				if (auto in = wire.FromServer(packet); !in.dropped) {  // Session::Receive
					out.push_back(in.packet ? std::move(*in.packet) : std::move(packet));
				}
			}
			return out;
		}

		// Session's frame: the packets as Session::HandlePacket hands them to WorldSync and Storage, then the frame.
		void Handle(Fixture* a_f, const Packets& a_packets)
		{
			for (const auto& packet : a_packets) {
				if (IsType(packet, MT::kContainerChanged)) {
					if (const auto msg = Protocol::DecodeIndexedContainerChange(packet)) {
						loot.Live(*msg, now, *this);
					}
				} else if (IsType(packet, MT::kWorldState)) {
					// WorldSync::ApplyWorldState: the deaths, then the container changes.
					if (const auto msg = Protocol::DecodeWorldState(packet)) {
						dead.insert(msg->deadActors.begin(), msg->deadActors.end());
						loot.CatchUp(msg->containerFirstIndex, msg->containerChanges, now, *this);
					}
				} else if (IsType(packet, MT::kActorDied)) {
					if (const auto msg = Protocol::DecodeActorDeath(packet)) {
						dead.insert(msg->refId);
					}
				} else if (IsType(packet, MT::kStorageOwners)) {
					if (const auto msg = Protocol::DecodeStorageOwners(packet)) {
						storage.OnOwners(*msg, menu, [&](std::uint32_t a_id) { return loot.Ours(a_id); });
						LookAtKept();
						for (const auto& owner : msg->entries) {
							if (owner.ownerId == 0) {
								reporter.Forget(owner.container);  // Storage::OnOwners: one given back
							}
						}
					}
				} else if (IsType(packet, MT::kStorageEarlier)) {
					if (const auto msg = Protocol::DecodeStorageListing(packet)) {
						for (const auto& stack : msg->stacks) {
							mirrored.AtLeast({ msg->container, stack.item }, stack.count);  // Storage::OnEarlier
						}
					}
				} else if (IsType(packet, MT::kStorageContents)) {
					if (const auto msg = Protocol::DecodeStorageListing(packet)) {
						if (benchView && msg->container != *benchView && storage.State().Shows(msg->container)) {
							supplyViews.Shown(msg->container);  // Storage::OnContents
						}
						storage.OnContents(*msg);
					}
				} else if (IsType(packet, MT::kBenchLinks)) {
					if (const auto msg = Protocol::DecodeBenchLinks(packet)) {
						heard.Take(*msg);  // Storage::OnBenchLinks
					}
				} else if (IsType(packet, MT::kBuiltContents)) {
					if (const auto msg = Protocol::DecodeBuiltContents(packet)) {
						loot.Contents(*msg, *this);
					}
				} else if (IsType(packet, MT::kStorageRefused)) {
					if (const auto msg = Protocol::DecodeStorageRefusal(packet)) {
						if (Protocol::IsBuiltHolderRef(msg->container) && msg->builder != 0) {
							++builtRefusals;
							loot.BuiltRefused({ msg->container, msg->item, msg->count, msg->builder }, *this);  // WorldSync::OnBuiltRefused
						} else {
							storage.OnRefused(*msg);
						}
					}
				} else if (IsType(packet, MT::kPileMarks)) {
					if (const auto msg = Protocol::DecodePileMarks(packet)) {
						storage.OnMarks(*msg);
					}
				} else if (IsType(packet, MT::kPileTotals)) {
					if (const auto msg = Protocol::DecodePileTotals(packet)) {
						for (const auto& stack : storage.OnTotals(*msg, loot.Numbers().Numbers().Next(), loot.Numbers().Numbers().Waiting() != 0)) {
							loot.Correct({ stack.container, stack.item, stack.count }, *this);
						}
					}
				} else if (IsType(packet, MT::kStashRefused)) {
					if (const auto msg = Protocol::DecodeStashRefusal(packet)) {
						storage.OnStashRefused(*msg);
					}
				} else if (IsType(packet, MT::kSessionRules)) {
					if (const auto msg = Protocol::DecodeSessionRules(packet)) {
						OnRules(msg->rules);
					}
				} else if (IsType(packet, MT::kGoodbye)) {
					if (const auto msg = Protocol::DecodeGoodbye(packet)) {
						storage.OnGoodbye(*msg);
					}
				} else if (IsType(packet, MT::kStorageCaughtUp)) {
					// Storage::OnCaughtUp: our moves at a friend's storage settle once the world state answers our latest request.
					if (const auto msg = Protocol::DecodeStorageCaughtUp(packet)) {
						++caughtUp;
						storage.OnCaughtUp(msg->asked, loot.Asked(), loot.Numbers().Numbers().Next(), loot.Numbers().Numbers().Waiting() != 0);
					}
				}
			}
			// The menu Storage hid closes (the engine's close event, posted to the main thread).
			if (std::exchange(hideAsked, false) && menu) {
				menu.reset();
				storage.MenuClosed();
			}
			// A view of the host's workbench the server closed ends at once, its supply lines' too; workshop mode stays (Storage's
			// EndClosedBenchView). One of a supply line's workbench ends alone.
			if (benchView && storage.State().Views(*benchView) && !storage.State().Shows(*benchView)) {
				storage.MenuClosed();
				supply.clear();
				supplyViews.Clear();
			}
			for (const auto link : storage.State().Viewed()) {
				if (benchView && link != *benchView && !storage.State().Shows(link)) {
					storage.CloseOne(link);
					supplyViews.Closed(link, now);
					++supplyClosed;
				}
			}
			if (a_f) {
				Frame(*a_f);
			}
		}

		void Handle(Fixture& a_f, const Packets& a_packets) { Handle(&a_f, a_packets); }

		// Storage::ApplyGear: on waits for the menu to close (Frame).
		void ApplyGear()
		{
			const bool on = StorageGate::GearHalf::Of(rules, host).on;
			if (on && !gear && !menu) {
				gear = true;
				if (host) {
					storage.State().UnlistAll();
				}
			} else if (!on) {
				gear = false;
			}
		}

		// Storage::OnRuleChanged: the host turned shared storage on or off as the session runs.
		void OnRules(const Protocol::SessionRules& a_rules)
		{
			if (a_rules.KeepsStorage() != storage.State().Rule()) {
				storage.OnDisconnected();
				heard.Clear();
				reporter.Forget();
				supply.clear();
				supplyViews.Clear();
				storage.OnWelcome(a_rules.KeepsStorage(), host, sessionId);
			}
			storage.SetShared(a_rules.sharedStorage, menu, menu && Keeper(*menu) == StorageView::Keeper::kFriend);
			rules = a_rules;
			ApplyGear();
		}

		void Receive(Fixture& a_f) { Handle(a_f, Fetch(a_f)); }

		// WorldSync::Frame and Storage::Frame (and Session sending what they queued): the moves since the last frame are
		// reported, a gap that stayed open is asked for again, and what waits is tried again.
		void Frame(Fixture& a_f)
		{
			if (connected) {
				ApplyGear();
			}
			FlushLoot();
			if (const auto request = loot.Due(now, *this)) {
				outbox.push_back(Protocol::Encode(*request));
				++requests;
			}
			loot.Retry(*this, APPLY_INTERVAL);
			TellMachines(loot.Overtold(*this, [](std::uint32_t) {}));  // WorldSync::ShareScripted
			loot.ShowCopies(*this);  // our copies of built containers, made again or back, shown the book (every COPIES_SHOWN)
			if (!connected) {
				storage.HandsFrame();  // Storage's IdleFrame
			}
			if (connected) {
				storage.Frame();
				storage.RetryCaughtUp(loot.Asked(), loot.Numbers().Numbers().Next(), loot.Numbers().Numbers().Waiting() != 0);
				storage.TellDone(loot.PileDone(*this));
				OpenSupply();
			}
			ListStorage();
			SendOut(a_f);
		}

		// ---- shared storage (Storage.cpp) ----------------------------------------------------------------------

		std::vector<Protocol::MessageType> sent;  // what went out, in order
		Packets* onWire = nullptr;       // every packet to and from the server as it is there, in order, while this is set
		Packets outbox;  // what WorldSync and Storage queued, in order, sent with the frame (Session::SendOut)

		// The host's game lists the storage it has loaded that it hasn't listed since its world last loaded (Storage's scan).
		void ListStorage()
		{
			auto& side = storage.State();
			if (!host || !side.Rule()) {
				return;
			}
			for (const auto& [holder, facts] : holderFacts) {
				if (!facts.storage || away.contains(holder) || side.Listed(holder) || lost.contains(holder)) {
					continue;
				}
				listingNow = holder;
				const auto listing = loot.Listing(holder, *this);
				listingNow = 0;
				if (whileListing) {
					whileListing(holder);
				}
				Look(holder, false);
				if (listing && side.SendsListing(holder, GunsMovedAt(holder) || std::ranges::any_of(moves, [&](const auto& a_move) { return a_move.holder == holder; }))) {
					outbox.push_back(Protocol::Encode(*listing, MT::kReportStorage));
					side.MarkListed(holder);
				}
			}
		}

		// The host's player owns a workbench's settlement no longer: its game gives the pile back (Storage's ReleaseLost), its
		// moves there so far first, and the scan lists it no more (Storage's Listable) until OwnAgain.
		void GiveBack(Fixture& a_f, std::uint32_t a_bench)
		{
			lost.insert(a_bench);
			FlushLoot();
			outbox.push_back(Protocol::Encode(Protocol::StorageRelease{ a_bench }));
			SendOut(a_f);
		}

		void OwnAgain(std::uint32_t a_bench) { lost.erase(a_bench); }

		// The player opens the menu on a container (Equipment's show, posted): WorldSync::OnMenuShown, then
		// Storage::OnMenuShown.
		void OpenMenu(Fixture& a_f, std::uint32_t a_holder)
		{
			menu = a_holder;
			loot.Opened(a_holder, *this);
			storage.Open(a_holder, Keeper(a_holder) == StorageView::Keeper::kFriend);
			SendOut(a_f);
		}

		// The quick list shows a container another game keeps, and then doesn't (Storage's LookFrame).
		bool Look(Fixture& a_f, std::uint32_t a_holder)
		{
			const bool opened = storage.LookAt(a_holder);
			SendOut(a_f);
			return opened;
		}
		void LookAway(Fixture& a_f)
		{
			storage.LookEnds();
			SendOut(a_f);
		}

		// The menu closes (WorldSync's MenuWatcher, posted): Storage::OnMenuClosed.
		void CloseMenu(Fixture& a_f)
		{
			menu.reset();
			storage.MenuClosed();
			SendOut(a_f);
		}

		// ---- the host's workbench (Storage.h) -------------------------------------------------------------------

		std::uint32_t supplyClosed = 0;  // supply views the server closed

		// Storage's OpenSupply, each frame: once the workbench's own view shows the true copy, the workbenches the host's supply
		// lines link to it (another game keeps them) are viewed with it, a few, one at a time (SupplyLines::Views), and those
		// no longer linked end.
		void OpenSupply()
		{
			if (!benchView || !storage.State().Shows(*benchView)) {
				return;
			}
			const auto linked = heard.With(*benchView, [&](std::uint32_t a_id) { return Keeper(a_id) == StorageView::Keeper::kFriend; });
			auto       viewed = storage.State().Viewed();
			std::erase(viewed, *benchView);
			const auto step = supplyViews.Next(linked, viewed, now);
			for (const auto link : step.close) {
				storage.CloseOne(link);
			}
			if (step.open) {
				storage.OpenAlso(*step.open);
			}
			supply.clear();
			for (const auto link : step.wanted) {
				if (storage.State().Shows(link)) {
					supply.push_back(link);
				}
			}
		}

		// The host's game tells the session the workbenches its supply lines link to a_bench (Storage's ReportSupply).
		void ReportLinks(Fixture& a_f, std::uint32_t a_bench, std::vector<std::uint32_t> a_links)
		{
			if (auto report = reporter.Update(a_bench, std::move(a_links))) {
				outbox.push_back(Protocol::Encode(*report, MT::kReportBenchLinks));
			}
			SendOut(a_f);
		}

		// The engine's gather at benchView's settlement, as our hook makes it (SupplyLines::Gathered): the workbench, the
		// host's supply lines' workbenches, then a_own (our own world's).
		std::vector<std::uint32_t> Gather(std::vector<std::uint32_t> a_own = {}) const
		{
			std::vector<std::uint32_t> order{ *benchView };
			const auto                 rest = SupplyLines::Gathered(order, a_own, supply);
			order.insert(order.end(), rest.begin(), rest.end());
			return order;
		}

		// A build with a_count of a_item: Workshop::RemoveItemFromWorkshopContainers takes from each container of the gather
		// in its order, as much as each holds, then from our player.
		void BuildFrom(Fixture& a_f, const std::vector<std::uint32_t>& a_order, std::uint32_t a_item, std::int64_t a_count)
		{
			auto rest = a_count;
			for (const auto holder : a_order) {
				auto&      have = holders[holder][a_item];
				const auto n = (std::min)(have, rest);
				have -= n;
				rest -= n;
				if (n != 0 && Watches(holder)) {
					moves.push_back({ holder, a_item, -static_cast<std::int32_t>(n) });
				}
			}
			carried[a_item] -= (std::min)(Carried(a_item), rest);
			Frame(a_f);
		}

		// Workshop mode starts at a workbench, or a crafting menu that reads one opens (Storage::OnWorkshopMode, OpenBench).
		void OpenBench(Fixture& a_f, std::uint32_t a_bench)
		{
			benchView = a_bench;
			storage.Open(a_bench, Keeper(a_bench) == StorageView::Keeper::kFriend);
			SendOut(a_f);
		}

		void CloseBench(Fixture& a_f)
		{
			benchView.reset();
			supply.clear();
			supplyViews.Clear();
			storage.MenuClosed();
			SendOut(a_f);
		}

		// Whether WorldSync watches a workbench's changes (Storage::WatchesBench: one the owner table names, or ours listed).
		bool Watches(std::uint32_t a_bench) const { return storage.State().KeepsBench(a_bench); }

		// The engine builds or crafts: the components out of the workbench (Workshop::RemoveItemFromWorkshopContainers), as
		// much as it holds; the rest would come from our player (an ordinary use of their own, never reported).
		void Build(Fixture& a_f, std::uint32_t a_bench, std::uint32_t a_item, std::int64_t a_count, bool a_frame = true)
		{
			auto&      have = holders[a_bench][a_item];
			const auto n = (std::min)(have, a_count);
			have -= n;
			const auto rest = (std::min)(Carried(a_item), a_count - n);
			carried[a_item] -= rest;
			if (rest > 0 && BuildsFrom(a_bench)) {
				storage.PlayerUsed(a_item, rest);  // WorldSync's ContainerWatcher: Storage::PlayerUsed
			}
			EngineMoved(a_f, { a_bench, a_item, -static_cast<std::int32_t>(n) }, a_frame);
		}

		// ---- a build followed until its components are paid (Storage::BuildPlaced, WorkshopSync's kept-back request) ----

		StorageView::TakeBack      takeBack = StorageView::TakeBack::kDone;  // what WorkshopSync::TakeBackBuild answers
		std::uint32_t              takeBacksAsked = 0;
		std::vector<std::uint32_t> takenBack;  // pieces that went, unasked
		std::vector<std::uint32_t> settled;    // pieces asked of the host (WorkshopSync::BuildSettled)

		// Workshop mode's placed event for a piece at a workbench (WorkshopSync::HandOver): whether its request is kept back.
		// The engine's takes for it are Build's, before or after.
		bool Placed(std::uint32_t a_piece, std::uint32_t a_bench) { return storage.BuildPlaced(a_piece, a_bench); }

		bool BuildsFrom(std::uint32_t a_holder) override { return PaysFromStash(a_holder); }

		StorageView::TakeBack TakeBackBuild(std::uint32_t a_piece) override
		{
			++takeBacksAsked;
			if (takeBack == StorageView::TakeBack::kDone) {
				takenBack.push_back(a_piece);
			}
			return takeBack;
		}

		void BuildSettled(std::uint32_t a_piece) override { settled.push_back(a_piece); }

		// Storage's GameEngine::PutBack: into our copy, and told as the put it is (WorldSync::ReportBenchMove). At most
		// putBackRoom (the game's copy may change less than asked).
		std::int64_t putBackRoom = Protocol::MAX_ITEM_COUNT;

		std::int64_t PutBack(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count) override
		{
			const auto done = (std::min)(a_count, putBackRoom);
			if (done <= 0) {
				return 0;
			}
			holders[a_container][a_item] += done;
			moves.push_back({ a_container, a_item, static_cast<std::int32_t>(done) });
			return done;
		}

		// Storage's GameEngine::TakeOut: out of our copy, no more than it holds, and told as the take it is.
		std::int64_t TakeOut(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count) override
		{
			auto&      have = holders[a_container][a_item];
			const auto done = (std::min)(have, a_count);
			if (done <= 0) {
				return 0;
			}
			have -= done;
			moves.push_back({ a_container, a_item, -static_cast<std::int32_t>(done) });
			return done;
		}

		// Somebody of this game takes from any container (an NPC, or a script that moves it to another one): WorldSync's NoteTaken.
		void Takes(Fixture& a_f, std::uint32_t a_taker, std::uint32_t a_holder, std::uint32_t a_item, std::int64_t a_count, bool a_frame = true)
		{
			const auto n = -Change(holders[a_holder][a_item], -a_count);
			holders[a_taker][a_item] += n;
			Moved(a_f, { a_holder, a_item, -static_cast<std::int32_t>(n), a_taker }, a_frame);
		}

		// An NPC of this game takes from a workbench: WorldSync's OnBenchChanged.
		void NpcTakesAtBench(Fixture& a_f, std::uint32_t a_npc, std::uint32_t a_bench, std::uint32_t a_item, std::int64_t a_count)
		{
			const auto n = -Change(holders[a_bench][a_item], -a_count);
			holders[a_npc][a_item] += n;
			EngineMoved(a_f, LootSync::BenchMove(a_bench, a_item, -static_cast<std::int32_t>(n), a_npc, host), true);
		}

		// A scrap (or a recipe's leftovers) puts components into the workbench.
		void Scrap(Fixture& a_f, std::uint32_t a_bench, std::uint32_t a_item, std::int64_t a_count, bool a_frame = true)
		{
			holders[a_bench][a_item] += a_count;
			EngineMoved(a_f, { a_bench, a_item, static_cast<std::int32_t>(a_count) }, a_frame);
		}

		// Workshop mode scraps or stores a piece of our own, the engine's own way (WorkshopSync's ScrapAcceptHook and
		// StoreAcceptHook tell Storage::OwnScrap first): what it yields goes into the workbench.
		void ScrapPiece(Fixture& a_f, std::uint32_t a_bench, std::uint32_t a_item, std::int64_t a_count, bool a_frame = true)
		{
			storage.OwnScrap();
			Scrap(a_f, a_bench, a_item, a_count, a_frame);
		}

		// A script adds to (> 0) or takes from (< 0) the workbench: the day's production, the settlers' meals. The host's game
		// reports it (the keeper's world); a friend's keeps it out of the one pile (WorldSync's OnBenchChanged).
		void Script(Fixture& a_f, std::uint32_t a_bench, std::uint32_t a_item, std::int64_t a_count)
		{
			auto&      have = holders[a_bench][a_item];
			const auto done = a_count < 0 ? -(std::min)(have, -a_count) : a_count;
			have += done;
			if (done != 0 && Watches(a_bench)) {
				(host ? moves : local).push_back({ a_bench, a_item, static_cast<std::int32_t>(done) });
			}
			Frame(a_f);
		}

		// What our copy of a container holds of what the session shares (WorldSync::SharedIn).
		std::map<std::uint32_t, std::int64_t> SharedIn(std::uint32_t a_holder) override { return LootSync::SharedIn(*this, a_holder); }

		std::set<std::uint32_t> unmade;  // kinds of guns this game can't make

		std::optional<std::map<std::uint32_t, std::int64_t>> GearIn(std::uint32_t a_holder) override { return Gear(a_holder); }
		bool CanMake(std::uint32_t a_item) override { return !unmade.contains(a_item); }
		void ShowGear(const Protocol::ContainerChange& a_change) override
		{
			storage.ShowGear(a_change, StorageGate::GearHalf::Of(rules, host).open && gear);
			++applied;
		}
		std::int64_t GearShown(std::uint32_t a_holder, std::uint32_t a_item) override { return storage.Showing(a_holder, a_item); }

		// Storage's, at the host's own containers. A kind in `odd` is made as another and taken out again (Storage's MakeGear).
		std::set<std::uint32_t> odd;
		int                     stuck = 0;  // takes of guns the engine won't do
		int                     refuseHands = 0;  // changes of the player's inventory that are refused
		std::int64_t            refuseBut = 0;    // but for so many of each

		bool KeepsPile() override { return host; }
		std::optional<std::int64_t> GearHere(std::uint32_t a_holder, std::uint32_t a_item) override
		{
			return strayGuns.contains({ a_holder, a_item }) ? std::nullopt : std::optional{ In(a_holder, a_item) };
		}
		std::set<std::pair<std::uint32_t, std::uint32_t>> strayGuns;  // a container and a kind a gift's copy of can't be told from there now
		std::vector<std::uint32_t>                        tooFull;
		void TooManyKinds(std::uint32_t a_holder) override { tooFull.push_back(a_holder); }
		std::int64_t PutGear(const Protocol::ContainerChange& a_change) override
		{
			if (odd.contains(a_change.item)) {
				unmade.insert(a_change.item);
				return 0;
			}
			++applied;
			const auto done = Change(holders[a_change.container][a_change.item], a_change.count);
			Look(a_change.container, true);
			return done;
		}
		std::int64_t TakeGear(const Protocol::ContainerChange& a_change, bool a_toPlayer) override
		{
			if (stuck > 0) {
				--stuck;
				return 0;
			}
			const auto took = -Change(holders[a_change.container][a_change.item], a_change.count);
			carried[a_change.item] += a_toPlayer ? took : 0;
			Look(a_change.container, true);
			++applied;
			return took;
		}

		std::set<std::uint32_t> Aliased(std::uint32_t a_holder) override { return LootSync::Aliased(*this, a_holder); }

		bool PaysFromStash(std::uint32_t a_holder) override
		{
			return benchView && (*benchView == a_holder || std::ranges::find(supply, a_holder) != supply.end());
		}

		bool SharedItem(std::uint32_t a_holder, std::uint32_t a_item) override
		{
			return LootScope::Of(Holder(a_holder), Item(a_item), LootScope::Direction::kTake) == LootScope::Scope::kShared;
		}

		// ---- StorageView::Engine -----------------------------------------------------------------------------

		std::int64_t ChangeCopy(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count) override
		{
			return a_count > 0 && unmade.contains(a_item) ? 0 : Change(holders[a_container][a_item], a_count);
		}

		std::int64_t ChangePlayer(const StorageView::PlayerChange& a_change) override
		{
			if (refuseHands > 0) {
				--refuseHands;
				return refuseBut == 0 ? 0 : Change(carried[a_change.Item()], (std::min)(a_change.Count(), refuseBut));
			}
			if (!playerHere) {
				return 0;
			}
			const auto done = Change(carried[a_change.Item()], a_change.Count());
			lacked += done - a_change.Count();  // a take of more than our player had: what they no longer had
			return done;
		}

		void FlushLoot() override
		{
			const auto again = TakeNotes();
			for (auto& packet : loot.Report(moves, *this)) {
				outbox.push_back(std::move(packet));
			}
			moves.clear();
			for (const auto container : again) {
				GearUnknown(container);
			}
			for (const auto& change : std::exchange(local, {})) {
				storage.Local(change.holder, change.item, change.count);  // Storage's GameEngine::FlushLoot: DrainLocal
			}
			SettleStash();
		}

		bool Reported(const Protocol::ContainerChange& a_change) override { return loot.Unreport(a_change); }

		void Send(std::vector<std::uint8_t> a_packet) override { outbox.push_back(std::move(a_packet)); }

		void Notify(StorageView::Notice a_notice) override { ++notices[static_cast<std::size_t>(a_notice)]; }

		void HideMenu() override { hideAsked = menu.has_value(); }  // workshop mode isn't closed: Handle ends the bench's view

		Clock::time_point Now() override { return now; }

		std::uint32_t Noticed(StorageView::Notice a_notice) const { return notices[static_cast<std::size_t>(a_notice)]; }

		// ---- LootSync::World: storage ------------------------------------------------------------------------

		StorageView::Keeper Keeper(std::uint32_t a_holder) override
		{
			return storage.State().KeeperOf(a_holder, [&](std::uint32_t a_id) { return loot.Ours(a_id); });
		}

		std::optional<std::uint32_t> ViewFrom(std::uint32_t a_holder) override { return storage.State().ViewFrom(a_holder); }

		std::uint32_t KeptSince(std::uint32_t a_holder) override { return storage.State().KeptSince(a_holder); }

		bool Aliased(std::uint32_t a_holder, std::uint32_t a_item) override { return storage.State().Aliased(a_holder, a_item); }

		bool Reporting(const Protocol::ContainerChange& a_change) override { return storage.Reporting(a_change); }
		std::int32_t OwnTaken(const Protocol::ContainerChange& a_change) override { return storage.OwnTaken(a_change); }

		void OwnStorage(const Protocol::IndexedContainerChange& a_change, bool a_lacking) override { storage.OwnStorage(a_change, a_lacking); }

		void CopyShort(std::uint32_t a_holder) override { storage.CopyShort(a_holder); }

		void OwnPut(std::uint32_t a_holder) override { storage.State().OwnPut(a_holder, now); }

		bool IsNpc(std::uint32_t a_taker) override { return npcs.contains(a_taker); }

		void OthersTook(std::uint32_t a_holder) override { storage.State().Unlist(a_holder); }

		void Short(std::uint32_t a_index, const Protocol::ContainerChange& a_change, std::int32_t a_missing) override
		{
			outbox.push_back(Protocol::Encode(Protocol::StorageShort{ a_index, a_missing }));
			storage.State().Unlist(a_change.container);  // listed again, as it is now
			storage.State().NoteShort();
		}

		// Time passes in the game, one frame every APPLY_INTERVAL. Returns whether a request went out.
		bool Wait(Fixture& a_f, Clock::duration a_time)
		{
			const auto before = requests;
			for (Clock::duration passed{}; passed < a_time; passed += APPLY_INTERVAL) {
				now += APPLY_INTERVAL;
				Frame(a_f);
			}
			return requests != before;
		}

		// Saves: Session::OnBeforeSaveOrLoad (the last moves go out), then the co-save records are written.
		Save SaveGame(Fixture& a_f)
		{
			BeforeSaveOrLoad(a_f);
			// WorldSync's session record, as the co-save writes and reads it (SaveResyncPoint, LoadResyncPoint).
			GearRecord::Record guns;
			const auto         waits = GearRecord::Split(loot.Waiting(), &guns);
			const auto         version = ResyncRecord::VersionFor(waits, loot.Built());
			auto               record = ResyncRecord::Decode(version, ResyncRecord::Encode(loot.Point(), waits, loot.Built(), version));
			REQUIRE(record);
			REQUIRE(record->bookRead);
			auto point = loot.Point();
			point.sessionId = record->session;
			point.containerFrom = record->next;
			auto saved = StorageRecord::Of(storage.State(), storage.Stash());
			GearRecord::Split(saved, guns);
			const auto kept = StorageRecord::Decode(StorageRecord::VersionFor(saved), StorageRecord::Encode(saved));
			REQUIRE(kept);
			// Storage::SaveWorldRecord and SaveGear.
			StashWorld::Record world{ .characters = {}, .untouched = {}, .waiting = stashLater.Waiting(), .mirrored = mirrored.All(), .mirroredSession = mirrored.Session() };
			GearRecord::Split(world, guns);
			StashWorld::Mirrored copies;
			copies.Set(world.mirrored, world.mirroredSession);
			guns.lootSession = loot.Point().sessionId;
			guns.hands = storage.Hands();
			std::map<std::uint32_t, GearStacks::Entry> kinds;
			const auto                                 note = [&](std::uint32_t a_item) {
				if (const auto kind = Protocol::IsGearNumber(a_item) ? wire.Find(a_item) : nullptr) {
					kinds.emplace(a_item, *kind);
				}
			};
			for (const auto& [at, held] : holders) {
				std::ranges::for_each(held | std::views::keys, note);
			}
			std::ranges::for_each(carried | std::views::keys, note);
			return { holders, carried, point, std::move(record->waiting), kept->session, kept->unanswered, kept->lacks, kept->lacksFrom, kept->gaveBack, kept->pile, world.waiting,
				std::move(record->book), built, version, ShareRecord::Encode(loot.SharesWaiting()), copies, GearRecord::Encode(guns, wire), kinds };
		}

		// Loads a save while connected: Session::OnBeforeSaveOrLoad, the co-save records (F4SE reverts them
		// first), then Session::OnGameLoaded asks for what the loaded world lacks.
		void LoadGame(Fixture& a_f, const Save& a_save)
		{
			BeforeSaveOrLoad(a_f);
			Restore(a_save);
			mirrored.Play(sessionId);  // Storage::OnGameLoaded
			reporter.Forget();  // Storage::OnGameLoaded: our world's supply lines may differ
			outbox.push_back(Protocol::Encode(loot.AfterLoad(sessionId, localId, now)));
			++requests;
			SendOut(a_f);
		}

		// The game started again and loaded a_save before connecting (Join says hello from its record).
		void Restart(const Save& a_save)
		{
			moves.clear();
			outbox.clear();
			connected = false;
			Restore(a_save);
		}

		std::int64_t In(std::uint32_t a_holder, std::uint32_t a_item) const
		{
			const auto h = holders.find(a_holder);
			if (h == holders.end()) {
				return 0;
			}
			const auto i = h->second.find(a_item);
			return i != h->second.end() ? i->second : 0;
		}

		// The player's moves this game kept to itself, and other players' changes it left out.
		std::uint32_t KeptHere() const
		{
			std::uint32_t n = 0;
			for (std::size_t i = 0; i < LootScope::SCOPES; ++i) {
				n += loot.Stats().keptSent[i];
			}
			return n;
		}

		std::uint32_t LeftOut() const
		{
			std::uint32_t n = 0;
			for (std::size_t i = 0; i < LootScope::SCOPES; ++i) {
				n += loot.Stats().keptApplied[i];
			}
			return n;
		}

		std::int64_t Carried(std::uint32_t a_item) const
		{
			const auto it = carried.find(a_item);
			return it != carried.end() ? it->second : 0;
		}

		// ---- LootSync::World: what the engine says -------------------------------------------------------

		bool Loaded(std::uint32_t a_holder) override { return !away.contains(a_holder); }

		// A workbench WorldSync watches is changed wherever it is (WorldSync's FromAfar); other storage only once loaded.
		bool FromAfar(std::uint32_t a_holder) override
		{
			const auto it = holderFacts.find(a_holder);
			return it != holderFacts.end() && it->second.workshop && Watches(a_holder);
		}

		LootScope::HolderFacts Holder(std::uint32_t a_holder) override
		{
			++holderReads;
			const auto it = holderFacts.find(a_holder);
			auto       facts = it != holderFacts.end() ? it->second : LootScope::HolderFacts{ .kind = LootScope::Holder::kContainer };
			facts.sharedBench = facts.workshop && storage.State().KeepsBench(a_holder, listingNow == a_holder);  // WorldSync's ReadHolderFacts
			if (dead.contains(a_holder)) {
				facts.alive = false;
				facts.knownDead = true;
			}
			return facts;
		}

		LootScope::ItemFacts Item(std::uint32_t a_item) override
		{
			if (Protocol::IsGearNumber(a_item)) {
				const auto gun = wire.Find(a_item);
				if (!gun) {
					return {};
				}
				const auto known = items.find(gun->base);  // the base's facts, as the game's (WorldSync's EngineWorld)
				auto       facts = known != items.end() ? known->second : LootScope::ItemFacts{ .kind = LootScope::Item::kWeapon };
				facts.numbered = true;
				return facts;
			}
			const auto it = items.find(a_item);
			return it != items.end() ? it->second : LootScope::ItemFacts{ .kind = LootScope::Item::kMisc };
		}

		bool QuestAlias(std::uint32_t a_holder, std::uint32_t a_item) override { return questStacks.contains({ a_holder, a_item }); }

		// The game's (WorldSync's EngineWorld, InventoryNow): there and then; a take takes what is there.
		// queueApply: as the console's queued removeitem and additem did before, a change lands a moment later (Land), not
		// there and then (the tests that show what that cost).
		void Apply(const Protocol::ContainerChange& a_change) override
		{
			if (queueApply) {
				queued.push_back(a_change);
				return;
			}
			ApplyNow(a_change);
		}

		// There and then, queued console or not (it never went through the console).
		void TakeOutNow(const Protocol::ContainerChange& a_change) override { ApplyNow(a_change); }

		// What the console queued lands; a holder gone by then (RemoveCopy) takes none of it.
		void Land()
		{
			auto changes = std::move(queued);
			queued.clear();
			for (const auto& change : changes) {
				if (holders.contains(change.container)) {
					ApplyNow(change);
				}
			}
		}

		bool                                     queueApply = false;
		std::vector<Protocol::ContainerChange> queued;

		void ApplyNow(const Protocol::ContainerChange& a_change)
		{
			auto& have = holders[a_change.container][a_change.item];
			have = a_change.count < 0 ? have - (std::min<std::int64_t>)(have, -static_cast<std::int64_t>(a_change.count)) : have + a_change.count;
			++applied;
		}

		std::vector<LootSync::Stack> Stacks(std::uint32_t a_holder) override
		{
			std::vector<LootSync::Stack> stacks;
			if (const auto h = holders.find(a_holder); h != holders.end()) {
				for (const auto& [item, count] : h->second) {
					if (count > 0) {
						const auto gun = wire.Find(item);  // (the engine's lists know a gun by its base)
						stacks.push_back({ gun ? gun->base : item, static_cast<std::int32_t>(count), questStacks.contains({ a_holder, item }) });
					}
				}
			}
			return stacks;
		}

		// WorldSync's Gear: a holder's guns by our numbers.
		std::optional<std::map<std::uint32_t, std::int64_t>> Gear(std::uint32_t a_holder) override
		{
			std::map<std::uint32_t, std::int64_t> out;
			if (gear && gearUntold.contains(a_holder)) {
				return std::nullopt;
			}
			if (const auto h = holders.find(a_holder); gear && h != holders.end()) {
				std::ranges::copy_if(h->second, std::inserter(out, out.end()), [](const auto& a_entry) { return Protocol::IsGearNumber(a_entry.first) && a_entry.second > 0; });
			}
			return out;
		}

		std::uint32_t Number(const Protocol::GearEntry& a_gun) { return wire.Number(a_gun); }

		// A holder whose inventory this game hasn't made yet (never loaded here).
		std::set<std::uint32_t> unstocked;

		bool Stocked(std::uint32_t a_holder) override { return !unstocked.contains(a_holder); }

		// ---- containers players built (BuiltHolders) ------------------------------------------------------------

		std::optional<BuiltHolders::Key> BuiltKeyOf(std::uint32_t a_holder) override
		{
			const auto it = built.find(a_holder);
			return it != built.end() ? std::optional{ it->second } : std::nullopt;
		}

		// Friends' moves made at a workbench, their container scrapped before they came.
		std::vector<Protocol::ContainerChange> atScrapBench;

		void AtScrapBench(const Protocol::ContainerChange& a_change) override
		{
			atScrapBench.push_back(a_change);
			Apply(a_change);
		}

		std::uint32_t CopyOf(const BuiltHolders::Key& a_key) override
		{
			for (const auto& [ref, key] : built) {
				if (key == a_key && key.builder != 0 && !away.contains(ref)) {
					return ref;
				}
			}
			return 0;
		}

		// WorkshopSync makes our copy a_local of a_key's piece (empty, as a placed reference is).
		void MakeCopy(std::uint32_t a_local, const BuiltHolders::Key& a_key)
		{
			built[a_local] = a_key;
			holders.erase(a_local);
			away.erase(a_local);
		}

		// WorkshopSync::Delete removes our copy: WorldSync::CopyGoing, then WorkshopApply::Rescues hands what is left to our
		// player.
		void RemoveCopy(std::uint32_t a_local)
		{
			if (loot.CopyGoing(a_local, *this).known) {
				for (const auto& [item, count] : holders[a_local]) {
					carried[item] += count;
				}
			}
			holders.erase(a_local);
			built.erase(a_local);
		}
		// The session's per-player loot rule, as WorldSync has it (LootSync::SessionRule): the welcome's (the host's
		// bPerPlayerLoot, the server's Options::rules), kept through a moment disconnected, let go as we leave the session
		// (LeaveSession). No player's own ini is read for it.
		LootSync::SessionRule lootRule;

		bool PerPlayerLoot() override { return lootRule.PerPlayerLoot(); }

		// Session's SwitchServer: the connection goes, and our game is out of the session (WorldSync::OnSessionLeft).
		void LeaveSession(Fixture& a_f)
		{
			Disconnect(a_f);
			lootRule.OnSessionLeft();
		}

		// Holder facts read (WorldSync's ReadHolderFacts: actor reads, IsStorage's workbench search), and the holders whose
		// actor the engine doesn't have ready for item work (Equipment::ReadyForItems).
		std::uint32_t           holderReads = 0;
		std::set<std::uint32_t> busy;

		bool ReadyForItems(std::uint32_t a_holder) override { return !busy.contains(a_holder); }

	private:
		// Adds to or takes from a count (a take takes no more than there is): what was changed.
		static std::int64_t Change(std::int64_t& a_have, std::int64_t a_count)
		{
			const auto done = a_count < 0 ? -(std::min)(a_have, -a_count) : a_count;
			a_have += done;
			return done;
		}

		// An inventory change the engine made at a workbench (not our player's move): WorldSync reports it when it watches it.
		void EngineMoved(Fixture& a_f, const LootSync::Move& a_move, bool a_frame)
		{
			if (a_move.count != 0 && Watches(a_move.holder)) {
				moves.push_back(a_move);
			}
			if (a_frame) {
				Frame(a_f);
			}
		}

		void Moved(Fixture& a_f, const LootSync::Move& a_move, bool a_frame)
		{
			if (a_move.count != 0) {
				moves.push_back(a_move);
			}
			if (a_frame) {
				Frame(a_f);
			}
		}

		// Session::SendOut: what the session's numbering can't carry is dropped, and Storage hears of it (Storage::Unsent).
		void SendOut(Fixture& a_f)
		{
			for (auto& packet : std::exchange(outbox, {})) {
				if (!connected) {
					continue;
				}
				if (IsType(packet, MT::kReportContainer)) {
					if (const auto change = Protocol::DecodeContainerChange(packet); change && untranslatable.contains(change->item)) {
						if (Protocol::IsBuiltHolder(*change)) {
							loot.BuiltRefused(*change, *this);  // WorldSync::Unsent
						} else {
							storage.Unsent(*change);
						}
						continue;
					}
				}
				if (IsType(packet, MT::kReportContainer)) {
					if (const auto change = Protocol::DecodeContainerChange(packet)) {
						loot.Sent(*change);  // WorldSync::Sent
					}
				}
				auto out = wire.ToServer(packet);  // Session::SendOut
				if (const auto type = Protocol::PeekType(packet)) {
					sent.push_back(*type);
				}
				gearSent += static_cast<std::uint32_t>(out.names.size()) + (out.packet ? 1 : 0);
				if (onWire) {
					onWire->insert(onWire->end(), out.names.begin(), out.names.end());
					if (!out.dropped) {
						onWire->push_back(out.packet ? *out.packet : packet);
					}
				}
				for (auto& name : out.names) {
					a_f.fake->Deliver(peer, std::move(name));
				}
				if (!out.dropped) {
					a_f.fake->Deliver(peer, out.packet ? std::move(*out.packet) : std::move(packet));
				}
			}
			if (connected) {
				loot.AllSent();  // WorldSync::AllSent
			}
			// What an undo above queued (a view asked afresh) goes in the next frame.
		}

		void BeforeSaveOrLoad(Fixture& a_f)
		{
			FlushLoot();                // WorldSync::FlushLoot
			storage.BeforeSaveOrLoad();  // Storage::BeforeSaveOrLoad: no save holds the session's things in a friend's copy
			menu.reset();
			supply.clear();
			supplyViews.Clear();
			SendOut(a_f);
		}

		// The co-save records are read (F4SE reverts them first), then Session::OnGameLoaded: WorldSync forgets, and
		// Storage::OnGameLoaded takes the save's unanswered moves when the save is the session's we are in.
		void Restore(const Save& a_save)
		{
			// (A game started anew has other numbers for the guns.)
			const auto ours = [&](const std::map<std::uint32_t, std::int64_t>& a_items) {
				std::map<std::uint32_t, std::int64_t> out;
				for (const auto& [item, count] : a_items) {
					const auto gun = a_save.guns.find(item);
					out[gun != a_save.guns.end() ? wire.Number(gun->second) : item] += count;
				}
				return out;
			};
			holders.clear();
			for (const auto& [at, held] : a_save.holders) {
				holders[at] = ours(held);
			}
			carried = ours(a_save.carried);
			GearRecord::Record guns;
			if (!a_save.gear.empty()) {
				auto read = GearRecord::Decode(GearRecord::VERSION, a_save.gear, [](std::uint32_t a_id) { return std::optional{ a_id }; }, wire);
				REQUIRE(read);
				CHECK(read->gone == 0u);
				guns = std::move(read->record);
			}
			notes.clear();  // StorageGuard::OnLoad
			unnoted = {};
			looked.Clear();
			dead.clear();  // WorldSync::Reset
			loot.LoadRecord(0, 0, {});
			built = a_save.built;
			stashLater.Set(a_save.stashLater);  // Storage::LoadWorldRecord
			mirrored = a_save.mirrored;
			loot.LoadShares({});
			loot.LoadRecord(a_save.point.sessionId, a_save.point.containerFrom, a_save.waiting, a_save.book);
			if (!a_save.shares.empty()) {
				auto shares = ShareRecord::Decode(a_save.shares);
				REQUIRE(shares);
				loot.LoadShares(std::move(*shares));
			}
			// Storage::JoinGear.
			StorageRecord::Record savedMoves{ .session = a_save.movesSession, .unanswered = a_save.unanswered, .pile = a_save.pile };
			GearRecord::Join(guns, savedMoves);
			GearRecord::Join(guns, stashLater, mirrored);
			loot.AddWaiting(guns.lootSession, guns.waiting);
			const auto session = connected ? sessionId : savedMoves.session;
			const bool same = savedMoves.session == session;
			storage.OnLoad(session, same ? savedMoves.unanswered : std::vector<Protocol::ContainerChange>{}, same ? a_save.lacks : std::vector<std::uint32_t>{}, same ? a_save.lacksFrom : 0,
				loot.Point().sessionId == session ? loot.Point().containerFrom : 0, same ? a_save.gaveBack : std::vector<std::uint32_t>{},
				savedMoves.pile, same);
			storage.LoadHands(guns.hands);
			LookAtKept();
		}

		// StorageGuard::OnLoad and Storage::OnOwners: before the first listing.
		void LookAtKept()
		{
			for (const auto& [holder, facts] : holderFacts) {
				if (host && facts.storage && Keeper(holder) == StorageView::Keeper::kUs && !away.contains(holder)) {
					Look(holder, false);
				}
			}
		}
	};
}
