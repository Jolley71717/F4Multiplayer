#pragma once

// Players' games around weapons and armor in the host's shared containers (SessionRules::storageGear), against a real server.
// Each Game does what a player's game does with its own numbers and the session's, and with its stash in the one pile, so a gun can
// be counted in every world at the end: the host's container, what each player carries, and each friend's own copy.

#include "ServerFixture.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace GearTest
{
	using namespace TestServer;
	using Protocol::GearEntry;
	using Protocol::IndexedContainerChange;
	using Protocol::OwnGearItem;
	using Protocol::OwnGearNumber;
	using Protocol::STORAGE_NOT_NUMBERED;
	using Protocol::StorageReason;
	using Protocol::StorageRefusal;

	constexpr std::uint64_t HOST_ID = 0x0000'A11C'E000'0001;
	constexpr std::uint64_t FRIEND_ID = 0x0000'B0B0'0000'0002;
	constexpr std::uint64_t OTHER_ID = 0x0000'C0C0'0000'0003;
	constexpr PeerId        HOST_PEER = 1;
	constexpr PeerId        FRIEND_PEER = 2;
	constexpr PeerId        OTHER_PEER = 3;
	constexpr std::uint32_t CHEST = 0x0001'2345;
	constexpr std::uint32_t LOOSE = 0x0001'2346;  // a container nobody keeps
	constexpr std::uint32_t CRATE = 0xFF00'0C01;  // ... and one a player built
	constexpr std::uint32_t STIMPAK = 0x0002'3736;
	constexpr std::uint32_t BARREL = 0x0001'0001;
	constexpr std::uint32_t SIGHT = 0x0001'0002;
	constexpr std::uint32_t MOD_FORM = 0x0100'0800;  // of a plugin only the friend has

	inline Server::Options Options(bool a_gear = true)
	{
		Server::Options options;
		options.hostIdentity = HOST_ID;
		options.rules.sharedStorage = true;
		options.storagePile = true;
		options.rules.storageGear = a_gear;
		options.worldStateRefill = std::chrono::milliseconds{ 0 };
		return options;
	}

	// Ammo, among the guns: an item its form ID names in every game.
	constexpr std::uint32_t AMMO = 0x0001'F276;
	inline GearEntry Ammo() { return { .base = AMMO, .mods = {}, .name = {}, .percent = 100 }; }

	// What only the host puts into the chest: no packet to a player who may not use it ever has either.
	constexpr std::uint32_t SECRET = 0x0061'7A51;       // a mod: Gun(SECRET)
	constexpr std::uint32_t SECRET_ITEM = 0x0061'7A52;  // an item of its own

	// One base; a mod makes them different guns.
	inline GearEntry Gun(std::uint32_t a_mod)
	{
		return { .base = 0x0000'4822, .mods = { { a_mod, 0, 1 } }, .name = {}, .percent = 80 };
	}

	struct Guns
	{
		std::vector<std::pair<GearEntry, std::int32_t>> held;

		void Add(const GearEntry& a_gun, std::int32_t a_count)
		{
			for (auto& [gun, count] : held) {
				if (gun == a_gun) {
					count += a_count;
					return;
				}
			}
			held.push_back({ a_gun, a_count });
		}

		[[nodiscard]] std::int32_t Of(const GearEntry& a_gun) const
		{
			for (const auto& [gun, count] : held) {
				if (gun == a_gun) {
					return count;
				}
			}
			return 0;
		}
	};

	struct Game
	{
		Fixture&                            f;
		PeerId                              peer;
		std::uint64_t                       identity;
		std::uint32_t                       id = 0;
		std::uint64_t                       session = 0;
		std::vector<GearEntry>              named;    // own number - 1 is the place
		std::map<std::uint32_t, GearEntry>  known;  // what the session's numbers stand for, as told
		// Who may use the chest, as told, and how many packets named a thing in it while its player might not.
		std::map<std::uint32_t, Protocol::StorageAccessRight> rights;
		bool                                accessCounts = true;  // false: shared storage is off, and the rules do nothing
		std::size_t                         leaks = 0;
		Guns                                carried;
		Guns                                stash;    // a friend's: their own copy of that chest
		Guns                                chest;    // the host's: the true copy
		std::size_t                         unknown = 0;  // numbers in changes and refusals it was told nothing of before
		std::vector<StorageRefusal>         refused;
		std::vector<IndexedContainerChange> changes;  // live and in world states
		std::vector<std::vector<std::uint8_t>> heard;
		// The one pile, as the plugin's PileStash and StorageView::Client count it, by gun.
		std::vector<std::pair<GearEntry, std::int32_t>> onWay;       // of the stash, sent and not answered
		Guns                                            in;          // of the stash in the pile, by this world's count; the host's: of the chest, from it
		Guns                                            owed;        // of the stash that went in: what this world could not give
		std::map<std::uint32_t, Protocol::PileMark>     marks;
		Guns                                            totals;      // the session's counts, until their last packet
		std::set<std::uint32_t>                         lacks;       // its own numbered moves this world lacks
		std::uint32_t                                   next = 0;    // the session's changes are in this world up to here
		std::uint32_t                                   asked = 1;   // for the world, since hello
		std::uint32_t                                   caughtUp = 0;
		std::uint32_t                                   toldDone = 0;
		bool                                            tellsDone = true;  // the host's game says how far it is
		std::vector<Protocol::StashRefusal>             stashRefused;
		std::optional<Protocol::Goodbye>                goodbye;

		Game(Fixture& a_f, PeerId a_peer, std::uint64_t a_identity) :
			f(a_f), peer(a_peer), identity(a_identity)
		{}

		[[nodiscard]] bool Host() const { return identity == HOST_ID; }

		void Join(std::vector<std::string> a_plugins = {}, std::uint32_t a_containerFrom = 0)
		{
			auto hello = Fixture::MakeHello("Player", identity);
			if (!a_plugins.empty()) {
				hello.contentHash = static_cast<std::uint32_t>(0x1000 + a_plugins.size());
				hello.plugins = std::move(a_plugins);
			}
			hello.world = { .sessionId = session, .containerFrom = a_containerFrom };
			const auto welcome = f.Join(peer, hello);
			REQUIRE(welcome);
			id = welcome->playerId;
			session = welcome->sessionId;
		}

		// Gone and back as a restarted game, that knows no name of before.
		void Rejoin(std::uint32_t a_containerFrom)
		{
			f.fake->Drop(peer);
			REQUIRE(f.fake->Settle());
			f.fake->Take(peer);
			named.clear();
			known.clear();
			rights.clear();
			changes.clear();
			refused.clear();
			marks.clear();
			goodbye.reset();
			asked = 1;
			caughtUp = 0;
			toldDone = 0;
			next = a_containerFrom;
			Join({}, a_containerFrom);
		}

		void Send(const std::vector<std::uint8_t>& a_packet)
		{
			f.fake->Deliver(peer, a_packet);
			REQUIRE(f.fake->Settle());
		}

		void Settle(std::uint32_t a_asked = 1, std::uint32_t a_next = 0, std::vector<std::uint32_t> a_lacking = {}, std::vector<Protocol::ContainerChange> a_late = {})
		{
			Send(Protocol::Encode(Protocol::StorageSettle{ a_asked, a_next, 0, std::move(a_lacking), std::move(a_late) }));
		}

		void Name(const std::vector<GearEntry>& a_guns)
		{
			Send(Protocol::Encode(Protocol::GearNames{ static_cast<std::uint32_t>(named.size() + 1), a_guns }));
			named.insert(named.end(), a_guns.begin(), a_guns.end());
		}

		// What an item in a message is, by the session's number or its own form ID; null: not one of these, or one it wasn't told of.
		[[nodiscard]] const GearEntry* Stands(std::uint32_t a_item) const
		{
			static const auto ammo = Ammo();
			const auto        it = known.find(a_item);
			return a_item == AMMO ? &ammo : it != known.end() ? &it->second : nullptr;
		}

		[[nodiscard]] std::uint32_t Own(const GearEntry& a_gun) const
		{
			if (a_gun == Ammo()) {
				return AMMO;
			}
			for (std::size_t i = 0; i < named.size(); ++i) {
				if (named[i] == a_gun) {
					return OwnGearItem(static_cast<std::uint32_t>(i + 1));
				}
			}
			REQUIRE(false);
			return 0;
		}

		// The host's game says what its chest holds.
		void List()
		{
			std::vector<Protocol::StorageStack> stacks;
			for (const auto& [gun, count] : chest.held) {
				if (count > 0) {
					if (gun != Ammo() && std::ranges::find(named, gun) == named.end()) {
						Name({ gun });
					}
					stacks.push_back({ Own(gun), count });
				}
			}
			Send(Protocol::Encode(Protocol::StorageListing{ CHEST, next, std::move(stacks) }, MT::kReportStorage));
		}

		void View() { Send(Protocol::Encode(Protocol::StorageView{ CHEST, true })); }

		// Out of the chest (< 0) or into it: done in their own game first, as the engine does it.
		void Move(const GearEntry& a_gun, std::int32_t a_count)
		{
			carried.Add(a_gun, -a_count);
			if (Host()) {
				chest.Add(a_gun, a_count);
			}
			Raw(CHEST, Own(a_gun), a_count);
		}

		void Raw(std::uint32_t a_container, std::uint32_t a_item, std::int32_t a_count, std::uint32_t a_builder = 0)
		{
			Send(Protocol::Encode(Protocol::ContainerChange{ a_container, a_item, a_count, a_builder }, MT::kReportContainer));
		}

		// ---- the one pile ------------------------------------------------------------------------------------------------

		// Looks into the chest, and all of its own copy goes in.
		void Share()
		{
			f.Advance(std::chrono::seconds{ 2 });  // (views are only so many a second)
			View();
			Hear();
			Protocol::StashReport report{ CHEST, {} };
			for (auto& [gun, count] : stash.held) {
				if (count > 0) {
					if (gun != Ammo() && std::ranges::find(named, gun) == named.end()) {
						Name({ gun });
					}
					report.stacks.push_back({ Own(gun), count });
					onWay.push_back({ gun, std::exchange(count, 0) });
				}
			}
			if (!report.stacks.empty()) {
				Send(Protocol::Encode(report));
			}
		}

		// The settle its game sends once it caught up: its moves this world lacks, and what it owes, by its own numbers.
		[[nodiscard]] Protocol::StorageSettle Settling() const
		{
			Protocol::StorageSettle settle{ asked, next, 0, { lacks.begin(), lacks.end() }, {}, {} };
			for (const auto& [gun, count] : owed.held) {
				if (count > 0) {
					settle.debts.push_back({ CHEST, Own(gun), count });
				}
			}
			return settle;
		}

		void SettleUp() { Send(Protocol::Encode(Settling())); }

		struct Save
		{
			Guns                                            carried, stash, chest, in, owed;
			std::vector<std::pair<GearEntry, std::int32_t>> onWay;
			std::set<std::uint32_t>                         lacks;
			std::uint32_t                                   next = 0;
		};

		[[nodiscard]] Save Saved() const { return { carried, stash, chest, in, owed, onWay, lacks, next }; }

		void Restore(const Save& a_save)
		{
			carried = a_save.carried;
			stash = a_save.stash;
			chest = a_save.chest;
			in = a_save.in;
			owed = a_save.owed;
			onWay = a_save.onWay;
			lacks = a_save.lacks;
			next = a_save.next;
			marks.clear();
		}

		// Loads a save while connected, and hears what its world lacks. The host's game then lists its chest again; a friend's
		// settles, unless a_settles is false.
		void Load(const Save& a_save, bool a_settles = true)
		{
			Hear();
			Restore(a_save);
			toldDone = 0;
			++asked;
			f.Advance(std::chrono::seconds{ 2 });
			Send(Protocol::Encode(Protocol::WorldRequest{ session, next, Protocol::WorldRequest::kLoad }));
			Hear();
			if (Host()) {
				List();
			} else if (a_settles) {
				CHECK(caughtUp == asked);
				SettleUp();
			}
		}

		void Hear()
		{
			REQUIRE(f.fake->Settle());
			for (auto& packet : f.fake->Take(peer)) {
				if (!Host() && accessCounts && rights.contains(CHEST) && !rights.at(CHEST).mayUse && !Harmless(packet)) {
					++leaks;
				}
				if (Protocol::PeekType(packet) == MT::kStorageAccess) {
					const auto right = Protocol::DecodeStorageAccessRight(packet);
					REQUIRE(right);
					rights[right->container] = *right;
				}
				if (const auto type = Protocol::PeekType(packet); type == MT::kGearTable) {
					const auto numbers = Protocol::DecodeGearNumbers(packet);
					REQUIRE(numbers);
					for (const auto& [number, entry] : numbers->entries) {
						known[number] = entry;
					}
				} else if (type == MT::kContainerChanged) {
					const auto change = Protocol::DecodeIndexedContainerChange(packet);
					REQUIRE(change);
					Changed(*change);
				} else if (type == MT::kWorldState) {
					const auto world = Protocol::DecodeWorldState(packet);
					REQUIRE(world);
					inWorldState = true;
					for (const auto& change : world->containerChanges) {
						Changed(change);
					}
					inWorldState = false;
				} else if (type == MT::kPileMarks) {
					const auto told = Protocol::DecodePileMarks(packet);
					REQUIRE(told);
					for (const auto& mark : told->entries) {
						marks[mark.index] = mark;
					}
				} else if (type == MT::kPileTotals) {
					const auto told = Protocol::DecodePileTotals(packet);
					REQUIRE(told);
					Totals(*told);
				} else if (type == MT::kStorageEarlier) {
					const auto listing = Protocol::DecodeStorageListing(packet);
					REQUIRE(listing);
					for (const auto& stack : listing->stacks) {
						unknown += Protocol::IsGearNumber(stack.item) && !known.contains(stack.item) ? 1 : 0;
					}
				} else if (type == MT::kStorageCaughtUp) {
					const auto marker = Protocol::DecodeStorageCaughtUp(packet);
					REQUIRE(marker);
					caughtUp = marker->asked;
				} else if (type == MT::kStashRefused) {
					const auto refusal = Protocol::DecodeStashRefusal(packet);
					REQUIRE(refusal);
					StashRefused(*refusal);
				} else if (type == MT::kGoodbye) {
					goodbye = Protocol::DecodeGoodbye(packet);
					REQUIRE(goodbye);
					Send(Protocol::Encode(*goodbye));
				} else if (type == MT::kStorageRefused) {
					const auto refusal = Protocol::DecodeStorageRefusal(packet);
					REQUIRE(refusal);
					Refused(*refusal);
				}
				heard.push_back(std::move(packet));
			}
			if (Host() && tellsDone && next != toldDone) {
				toldDone = next;
				Send(Protocol::Encode(Protocol::PileDone{ next, {} }));
			}
		}

		// The check on every packet sent to one who may not use the chest: it names nothing that is in it but their own.
		[[nodiscard]] bool Harmless(const std::vector<std::uint8_t>& a_packet)
		{
			const auto own = [&](const IndexedContainerChange& a_change) {
				return a_change.change.container != CHEST || a_change.playerId == id || ownMarks.contains(a_change.index);
			};
			for (const auto secret : { SECRET, SECRET_ITEM }) {  // whatever message it is, a new one too
				const std::array bytes{ static_cast<std::uint8_t>(secret), static_cast<std::uint8_t>(secret >> 8), static_cast<std::uint8_t>(secret >> 16), static_cast<std::uint8_t>(secret >> 24) };
				if (!std::ranges::search(a_packet, bytes).empty()) {
					return false;
				}
			}
			switch (*Protocol::PeekType(a_packet)) {
			case MT::kStorageContents:
			case MT::kStorageEarlier:
				return Protocol::DecodeStorageListing(a_packet)->container != CHEST;
			case MT::kContainerChanged:
				return own(*Protocol::DecodeIndexedContainerChange(a_packet));
			case MT::kWorldState:
				return std::ranges::all_of(Protocol::DecodeWorldState(a_packet)->containerChanges, own);
			case MT::kPileMarks:
			{
				const auto decoded = Protocol::DecodePileMarks(a_packet);
				for (const auto& mark : decoded->entries) {
					if (mark.playerId != id) {
						return false;
					}
					ownMarks.insert(mark.index);
				}
				return true;
			}
			case MT::kDropPlaced:
				{
					const auto drop = Protocol::DecodeDroppedItem(a_packet);
					return drop->holder != CHEST || drop->ownerId == id;
				}
			case MT::kDropList:
				return std::ranges::all_of(Protocol::DecodeDropList(a_packet)->drops, [&](const auto& a_drop) { return a_drop.holder != CHEST || a_drop.ownerId == id; });
			case MT::kStorageAccess:
				{
					const auto right = Protocol::DecodeStorageAccessRight(a_packet);
					return right->owner || right->chosen.empty();
				}
			default:
				return true;
			}
		}

	private:
		std::set<std::uint32_t> ownMarks;  // changes of the pile's that are about their own share

		// The host's game does what others did at its chest, and says what it was short of.
		void Changed(const IndexedContainerChange& a_change)
		{
			changes.push_back(a_change);
			next = (std::max)(next, a_change.index + 1);
			if (!Protocol::IsGearNumber(a_change.change.item) && a_change.change.item != AMMO) {
				return;
			}
			const auto gun = Stands(a_change.change.item);
			if (!gun) {
				++unknown;
				return;
			}
			if (a_change.change.container != CHEST) {
				return;
			}
			if (!Host() && a_change.playerId == id && inWorldState) {
				lacks.insert(a_change.index);
			}
			if (const auto mark = marks.find(a_change.index); mark != marks.end()) {
				Marked(*gun, mark->second);
			}
			if (const auto mark = marks.find(a_change.index); Host() && a_change.playerId == id && mark != marks.end() && mark->second.kind == Protocol::PileKind::kBack) {
				// Their own share out of the chest, into their hands: one change does both, after a load again.
				const auto out = (std::min)(-a_change.change.count, chest.Of(*gun));
				chest.Add(*gun, -out);
				carried.Add(*gun, out);
				return;
			}
			if (!Host() || a_change.playerId == id) {
				return;
			}
			const auto count = (std::max)(a_change.change.count, -chest.Of(*gun));
			chest.Add(*gun, count);
			if (count != a_change.change.count) {
				Send(Protocol::Encode(Protocol::StorageShort{ a_change.index, count - a_change.change.count }));
			}
		}

		// A change of the pile's own (StorageView::Client::PileChange).
		void Marked(const GearEntry& a_gun, const Protocol::PileMark& a_mark)
		{
			using Protocol::PileKind;
			if (Host()) {
				in.Add(a_gun, a_mark.kind == PileKind::kMerge ? a_mark.count : a_mark.kind == PileKind::kBack ? -a_mark.count : 0);
			} else if (a_mark.playerId != id) {
				return;
			} else if (a_mark.kind == PileKind::kGive) {
				FromPile(a_gun, a_mark.count);
			} else if (a_mark.kind == PileKind::kMerge) {
				if (const auto sent = std::ranges::find(onWay, std::pair{ a_gun, a_mark.count }); sent != onWay.end()) {
					onWay.erase(sent);
					in.Add(a_gun, a_mark.count);
				} else {
					IntoPile(a_gun, a_mark.count);  // by a world it no longer has
				}
			}
		}

		void IntoPile(const GearEntry& a_gun, std::int32_t a_count)
		{
			const auto gone = (std::min)(a_count, stash.Of(a_gun));
			stash.Add(a_gun, -gone);
			in.Add(a_gun, a_count);
			owed.Add(a_gun, a_count - gone);
		}

		void FromPile(const GearEntry& a_gun, std::int32_t a_count)
		{
			in.Add(a_gun, -a_count);
			const auto paid = owed.Of(a_gun) - (std::min)(owed.Of(a_gun), (std::max)(in.Of(a_gun), 0));
			owed.Add(a_gun, -paid);
			stash.Add(a_gun, a_count - paid);
		}

		// The session's counts after a world state: this world does what differs.
		void Totals(const Protocol::PileTotals& a_told)
		{
			for (const auto& entry : a_told.entries) {
				if (const auto gun = Stands(entry.item)) {
					totals.Add(*gun, static_cast<std::int32_t>(entry.count));
				} else {
					++unknown;
				}
			}
			if (!a_told.last) {
				return;
			}
			CHECK(a_told.next == next);
			for (const auto& [gun, count] : std::exchange(onWay, {})) {
				stash.Add(gun, count);  // sent before it asked, and never numbered
			}
			auto differs = std::exchange(totals, {});
			for (const auto& [gun, count] : in.held) {
				differs.Add(gun, -count);
			}
			for (const auto& [gun, count] : differs.held) {
				if (Host()) {
					in.Add(gun, count);
					chest.Add(gun, (std::max)(count, -chest.Of(gun)));
				} else if (count > 0) {
					IntoPile(gun, count);
				} else if (count < 0) {
					FromPile(gun, -count);
				}
			}
		}

		// Some of the stash didn't go in: back into its own copy, by its own number.
		void StashRefused(const Protocol::StashRefusal& a_refusal)
		{
			stashRefused.push_back(a_refusal);
			for (const auto& stack : a_refusal.stacks) {
				if (stack.item == AMMO) {
					if (const auto sent = std::ranges::find(onWay, std::pair{ Ammo(), stack.count }); sent != onWay.end()) {
						onWay.erase(sent);
						stash.Add(Ammo(), stack.count);
					}
					continue;
				}
				const auto own = OwnGearNumber(stack.item);
				if (own == 0 || own > named.size()) {
					++unknown;
					continue;
				}
				if (const auto sent = std::ranges::find(onWay, std::pair{ named[own - 1], stack.count }); sent != onWay.end()) {
					onWay.erase(sent);
					stash.Add(named[own - 1], stack.count);
				}
			}
		}

		bool inWorldState = false;  // the change at hand comes with one: a move of its own there is one this world lacks

		// Their game undoes the move: by its own number, or by the session's for a numbered one.
		void Refused(const StorageRefusal& a_refusal)
		{
			if (a_refusal.item == 0) {
				return;  // a closed view
			}
			refused.push_back(a_refusal);
			if (a_refusal.container != CHEST) {
				return;
			}
			if (a_refusal.index != STORAGE_NOT_NUMBERED) {
				if (const auto gun = Stands(a_refusal.item)) {
					carried.Add(*gun, a_refusal.count);
				} else {
					++unknown;
				}
			} else if (a_refusal.item == AMMO) {
				carried.Add(Ammo(), a_refusal.count);
			} else if (const auto own = OwnGearNumber(a_refusal.item); own != 0 && own <= named.size()) {
				carried.Add(named[own - 1], a_refusal.count);
			}
		}
	};

	struct Worlds
	{
		Fixture f;
		Game    host{ f, HOST_PEER, HOST_ID };
		Game    guest{ f, FRIEND_PEER, FRIEND_ID };
		Game    other{ f, OTHER_PEER, OTHER_ID };

		explicit Worlds(Server::Options a_options = Options(), std::vector<std::string> a_hosts = {}, std::vector<std::string> a_guests = {}) :
			f(std::move(a_options))
		{
			f.fake->SetLocal(HOST_PEER);
			host.Join(std::move(a_hosts));
			guest.Join(std::move(a_guests));
			guest.Settle();
		}

		// The server's own work (shares out, a goodbye) is done on its ticks: heard and answered until a_done, a second at most.
		template <class Done>
		bool Until(Done a_done)
		{
			const auto by = std::chrono::steady_clock::now() + std::chrono::seconds{ 1 };
			for (Hear(); !a_done() && std::chrono::steady_clock::now() < by; Hear()) {
				std::this_thread::sleep_for(std::chrono::milliseconds{ 2 });
			}
			return a_done();
		}

		void OtherComes()
		{
			other.Join();
			other.Settle();
		}

		void Hear()
		{
			for (int i = 0; i < 2; ++i) {  // (what the host's game answers reaches the friends)
				host.Hear();
				guest.Hear();
				if (other.id != 0) {
					other.Hear();
				}
			}
			CHECK(host.unknown + guest.unknown + other.unknown == 0u);
			CHECK(guest.leaks + other.leaks == 0u);
		}

		[[nodiscard]] std::int32_t Total(const GearEntry& a_gun) const
		{
			auto total = host.chest.Of(a_gun);
			for (const auto* game : { &host, &guest, &other }) {
				total += game->carried.Of(a_gun) + game->stash.Of(a_gun);
				for (const auto& [gun, count] : game->onWay) {
					total += gun == a_gun ? count : 0;
				}
			}
			return total;
		}

		// What the session has in the chest, as a friend who looks into it anew is told.
		std::int32_t Booked(const GearEntry& a_gun)
		{
			f.Advance(std::chrono::seconds{ 2 });  // (views are only so many a second)
			guest.View();
			guest.Hear();
			std::int32_t count = 0;
			for (auto it = guest.heard.rbegin(); it != guest.heard.rend(); ++it) {
				if (Protocol::PeekType(*it) == MT::kStorageContents) {
					const auto listing = Protocol::DecodeStorageListing(*it);
					REQUIRE(listing);
					for (const auto& stack : listing->stacks) {
						if (const auto gun = guest.Stands(stack.item); gun && *gun == a_gun) {
							count += stack.count;
						}
					}
					return count;
				}
			}
			REQUIRE(false);
			return count;
		}
	};
}
