// Single moves of weapons and armor at the host's shared containers (Server::Options::storageGear), against a real server. Each
// Game here does what a player's game does with its own numbers and the session's, so a gun can be counted in every world at the end:
// the host's container, and what each player carries. What a viewer is told is in StorageGearGameTests.cpp.

#include "ServerFixture.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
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

	Server::Options Options(bool a_gear = true)
	{
		Server::Options options;
		options.hostIdentity = HOST_ID;
		options.rules.sharedStorage = true;
		options.storagePile = true;
		options.storageGear = a_gear;
		options.worldStateRefill = std::chrono::milliseconds{ 0 };
		return options;
	}

	// One base; a mod makes them different guns.
	GearEntry Gun(std::uint32_t a_mod)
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
		std::map<std::uint32_t, GearEntry>  known;    // what the session's numbers stand for, as told
		Guns                                carried;
		Guns                                chest;    // the host's: the true copy
		std::size_t                         unknown = 0;  // numbers in changes and refusals it was told nothing of before
		std::vector<StorageRefusal>         refused;
		std::vector<IndexedContainerChange> changes;  // live and in world states
		std::vector<std::vector<std::uint8_t>> heard;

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
			changes.clear();
			refused.clear();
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

		[[nodiscard]] std::uint32_t Own(const GearEntry& a_gun) const
		{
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
					stacks.push_back({ Own(gun), count });
				}
			}
			Send(Protocol::Encode(Protocol::StorageListing{ CHEST, 0, std::move(stacks) }, MT::kReportStorage));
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

		void Hear()
		{
			REQUIRE(f.fake->Settle());
			for (auto& packet : f.fake->Take(peer)) {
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
					for (const auto& change : world->containerChanges) {
						Changed(change);
					}
				} else if (type == MT::kStorageRefused) {
					const auto refusal = Protocol::DecodeStorageRefusal(packet);
					REQUIRE(refusal);
					Refused(*refusal);
				}
				heard.push_back(std::move(packet));
			}
		}

	private:
		// The host's game does what others did at its chest, and says what it was short of.
		void Changed(const IndexedContainerChange& a_change)
		{
			changes.push_back(a_change);
			if (!Protocol::IsGearNumber(a_change.change.item)) {
				return;
			}
			const auto gun = known.find(a_change.change.item);
			if (gun == known.end()) {
				++unknown;
				return;
			}
			if (!Host() || a_change.playerId == id || a_change.change.container != CHEST) {
				return;
			}
			const auto count = (std::max)(a_change.change.count, -chest.Of(gun->second));
			chest.Add(gun->second, count);
			if (count != a_change.change.count) {
				Send(Protocol::Encode(Protocol::StorageShort{ a_change.index, count - a_change.change.count }));
			}
		}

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
				if (const auto gun = known.find(a_refusal.item); gun != known.end()) {
					carried.Add(gun->second, a_refusal.count);
				} else {
					++unknown;
				}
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
		}

		[[nodiscard]] std::int32_t Total(const GearEntry& a_gun) const
		{
			return host.chest.Of(a_gun) + host.carried.Of(a_gun) + guest.carried.Of(a_gun) + other.carried.Of(a_gun);
		}

		// What the session has in the chest, as a friend who looks into it anew is told.
		std::int32_t Booked(const GearEntry& a_gun)
		{
			guest.View();
			guest.Hear();
			std::int32_t count = 0;
			for (auto it = guest.heard.rbegin(); it != guest.heard.rend(); ++it) {
				if (Protocol::PeekType(*it) == MT::kStorageContents) {
					const auto listing = Protocol::DecodeStorageListing(*it);
					REQUIRE(listing);
					for (const auto& stack : listing->stacks) {
						if (const auto gun = guest.known.find(stack.item); gun != guest.known.end() && gun->second == a_gun) {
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

TEST("storage gear moves: a friend takes one of two guns that differ in a mod: that one goes, and the host is told which first")
{
	Worlds w;
	w.host.chest.Add(Gun(BARREL), 1);
	w.host.chest.Add(Gun(SIGHT), 1);
	w.host.Name({ Gun(BARREL), Gun(SIGHT) });
	w.host.List();
	w.guest.View();
	w.guest.Name({ Gun(SIGHT) });
	w.guest.Move(Gun(SIGHT), -1);
	w.Hear();  // (a change before what its number stands for counts there)
	CHECK(w.host.chest.Of(Gun(BARREL)) == 1);
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
	CHECK(w.guest.carried.Of(Gun(SIGHT)) == 1);
	CHECK(w.Booked(Gun(BARREL)) == 1);
	CHECK(w.Booked(Gun(SIGHT)) == 0);
	CHECK(w.Total(Gun(BARREL)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
}

TEST("storage gear moves: a gun nobody named before goes in, and every player can say which it is")
{
	Worlds w;
	w.OtherComes();
	w.host.List();
	w.guest.View();
	w.guest.carried.Add(Gun(SIGHT), 1);
	w.guest.Name({ Gun(SIGHT) });
	w.guest.Move(Gun(SIGHT), 1);
	w.Hear();
	for (const auto* game : { &w.host, &w.guest, &w.other }) {
		REQUIRE(game->changes.size() == 1u);
		const auto gun = game->known.find(game->changes[0].change.item);
		CHECK((gun != game->known.end() && gun->second == Gun(SIGHT)));
	}
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.Booked(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
}

TEST("storage gear moves: two friends take the last gun: one has it, the other is refused by the number they used")
{
	Worlds w;
	w.OtherComes();
	w.host.chest.Add(Gun(SIGHT), 1);
	w.host.Name({ Gun(SIGHT) });
	w.host.List();
	w.guest.View();
	w.other.View();
	w.guest.Name({ Gun(SIGHT) });
	w.other.Name({ Gun(BARREL), Gun(SIGHT) });  // their second, the session's first
	w.guest.Move(Gun(SIGHT), -1);
	w.other.Move(Gun(SIGHT), -1);
	w.Hear();
	REQUIRE(w.other.refused.size() == 1u);
	CHECK((w.other.refused[0] == StorageRefusal{ CHEST, OwnGearItem(2), -1, STORAGE_NOT_NUMBERED, StorageReason::kNotHeld }));
	CHECK(w.guest.carried.Of(Gun(SIGHT)) == 1);
	CHECK(w.other.carried.Of(Gun(SIGHT)) == 0);
	CHECK(w.other.carried.Of(Gun(BARREL)) == 0);
	CHECK(w.Total(Gun(SIGHT)) == 1);
}

TEST("storage gear moves: own numbers that are other guns in the session: each move is of the right one, the host's own too")
{
	Worlds w;
	w.host.chest.Add(Gun(BARREL), 2);
	w.host.chest.Add(Gun(SIGHT), 2);
	w.guest.Name({ Gun(STIMPAK), Gun(SIGHT), Gun(BARREL) });  // the session's 1, 2, 3
	w.host.Name({ Gun(BARREL), Gun(SIGHT), Gun(STIMPAK) });   // ... are 3, 2, 1 to the host
	w.host.List();
	w.guest.View();
	w.host.Move(Gun(BARREL), -1);
	CHECK(w.Booked(Gun(BARREL)) == 1);  // (the host lists nothing again)
	CHECK(w.Booked(Gun(SIGHT)) == 2);
	w.host.Move(Gun(BARREL), 1);
	w.host.Move(Gun(SIGHT), -1);
	w.guest.Move(Gun(BARREL), -2);
	w.guest.Move(Gun(BARREL), 1);
	w.Hear();
	CHECK(w.host.refused.empty());
	CHECK(w.guest.refused.empty());
	CHECK(w.host.chest.Of(Gun(BARREL)) == 1);
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.guest.carried.Of(Gun(BARREL)) == 1);
	CHECK(w.Booked(Gun(BARREL)) == 1);
	CHECK(w.Booked(Gun(SIGHT)) == 1);
	CHECK(w.Booked(Gun(STIMPAK)) == 0);
	CHECK(w.Total(Gun(BARREL)) == 2);
	CHECK(w.Total(Gun(SIGHT)) == 2);
}

TEST("storage gear moves: a number never named, or named blank, is refused and never numbered: a take, a put and a late move; the host's is let go")
{
	Worlds w;
	w.host.chest.Add(Gun(SIGHT), 1);
	w.host.Name({ Gun(SIGHT) });
	w.host.List();
	w.guest.View();
	w.guest.Raw(CHEST, OwnGearItem(1), -1);  // the session's first is in there, but it isn't theirs
	w.guest.Raw(CHEST, OwnGearItem(1), 1);
	w.guest.Name({ GearEntry{} });
	w.guest.Raw(CHEST, OwnGearItem(1), -1);
	w.guest.Send(Protocol::Encode(Protocol::WorldRequest{ w.guest.session, 0, Protocol::WorldRequest::kLoad }));
	w.guest.Settle(2, 0, {}, { { CHEST, OwnGearItem(2), -1 }, { CHEST, OwnGearItem(2), 1 } });
	w.host.Raw(CHEST, OwnGearItem(7), -1);
	w.host.Raw(CHEST, OwnGearItem(7), 1);
	w.Hear();
	REQUIRE(w.guest.refused.size() == 5u);
	for (const auto& refusal : w.guest.refused) {
		CHECK((refusal.reason == StorageReason::kCantHold && refusal.index == STORAGE_NOT_NUMBERED));
	}
	CHECK(w.guest.refused[4].item == OwnGearItem(2));
	CHECK(w.host.refused.empty());
	CHECK(w.f.LoggedTimes("move of a weapon or armor it never named") == 1u);
	CHECK(w.host.changes.empty());
	CHECK(w.guest.changes.empty());
	CHECK(w.Booked(Gun(SIGHT)) == 1);
}

TEST("storage gear moves: a gun the host's game lacks the base or one mod of is refused, and one it has goes in")
{
	Worlds     w{ Options(), { "Fallout4.esm" }, { "Fallout4.esm", "Mod.esp" } };
	const auto base = GearEntry{ .base = MOD_FORM, .mods = { { BARREL, 0, 1 } }, .name = {} };
	const auto mod = GearEntry{ .base = 0x0000'4822, .mods = { { BARREL, 0, 1 }, { MOD_FORM + 1, 0, 1 } }, .name = {} };
	w.host.List();
	w.guest.View();
	w.guest.Name({ base, mod, Gun(BARREL) });
	for (const auto& gun : { base, mod, Gun(BARREL) }) {
		w.guest.carried.Add(gun, 1);
		w.guest.Move(gun, 1);
	}
	w.host.Hear();
	w.guest.Hear();
	REQUIRE(w.guest.refused.size() == 2u);
	CHECK((w.guest.refused[0] == StorageRefusal{ CHEST, OwnGearItem(1), 1, STORAGE_NOT_NUMBERED, StorageReason::kCantHold }));
	CHECK((w.guest.refused[1] == StorageRefusal{ CHEST, OwnGearItem(2), 1, STORAGE_NOT_NUMBERED, StorageReason::kCantHold }));
	CHECK(w.guest.carried.Of(base) == 1);
	CHECK(w.guest.carried.Of(mod) == 1);
	CHECK(w.host.chest.Of(Gun(BARREL)) == 1);
	CHECK(w.Total(Gun(BARREL)) == 1);
}

TEST("storage gear moves: at a container nobody keeps, or a built one, no gun is numbered, and other items are")
{
	Worlds w;
	w.host.Name({ Gun(SIGHT) });
	w.guest.Name({ Gun(SIGHT) });
	Protocol::WorkshopItem crate;
	crate.refId = CRATE;
	crate.base = 0x0001'F2A1;
	crate.workshop = 0x0002'50FE;
	w.host.Send(Protocol::Encode(crate, MT::kReportWorkshopItem));
	for (auto* game : { &w.host, &w.guest }) {
		game->Raw(LOOSE, OwnGearItem(1), 1);
		game->Raw(CRATE, OwnGearItem(1), 1, w.host.id);
		game->Raw(LOOSE, STIMPAK, 1);
		game->Raw(CRATE, STIMPAK, 1, w.host.id);
	}
	w.Hear();
	REQUIRE(w.guest.refused.size() == 2u);
	CHECK((w.guest.refused[0] == StorageRefusal{ LOOSE, OwnGearItem(1), 1, STORAGE_NOT_NUMBERED, StorageReason::kClosed }));
	CHECK((w.guest.refused[1] == StorageRefusal{ CRATE, OwnGearItem(1), 1, STORAGE_NOT_NUMBERED, StorageReason::kCantHold, w.host.id }));
	REQUIRE(w.host.refused.size() == 1u);  // no listing would put a built one right
	CHECK((w.host.refused[0] == StorageRefusal{ CRATE, OwnGearItem(1), 1, STORAGE_NOT_NUMBERED, StorageReason::kCantHold, w.host.id }));
	CHECK(w.f.LoggedTimes("move of a weapon or armor at a container nobody keeps") == 1u);
	REQUIRE(w.host.changes.size() == 4u);
	for (const auto& change : w.host.changes) {
		CHECK(change.change.item == STIMPAK);
	}
}

TEST("storage gear moves: a take the host's chest is short of is given back by the session's number, also to a friend who was away")
{
	for (const bool away : { false, true }) {
		Worlds w;
		w.host.chest.Add(Gun(SIGHT), 1);
		w.guest.Name({ Gun(SIGHT), Gun(BARREL) });
		w.host.Name({ Gun(BARREL), Gun(SIGHT) });
		w.host.List();
		w.host.chest.Add(Gun(SIGHT), -1);  // gone from there, and not told yet
		w.guest.View();
		w.guest.Move(Gun(SIGHT), -1);
		if (away) {
			w.host.Hear();
			w.guest.Rejoin(1);  // their world has the take already: no world state names the gun
			w.guest.Settle(1, 1);
		}
		w.Hear();
		REQUIRE(w.guest.refused.size() == 1u);
		CHECK((w.guest.refused[0] == StorageRefusal{ CHEST, OwnGearItem(1), -1, 0, StorageReason::kShort }));
		CHECK(w.Total(Gun(SIGHT)) == 0);
		CHECK(w.Total(Gun(BARREL)) == 0);
	}
}

TEST("storage gear moves: a joiner, and a player owed the world after loads, are told what the numbers stand for before its changes")
{
	auto options = Options();
	options.worldStateRefill = std::chrono::hours{ 1 };
	Worlds w{ options };
	w.host.chest.Add(Gun(SIGHT), 1);
	w.host.Name({ Gun(SIGHT), Gun(BARREL) });
	w.host.List();
	w.host.Move(Gun(SIGHT), -1);
	w.other.Join();  // (nothing viewed)
	w.Hear();
	REQUIRE(w.other.changes.size() == 1u);
	CHECK(w.other.known.size() == 1u);

	for (int i = 0; i < 100 && !w.f.Logged("has asked for the world too often"); ++i) {
		w.other.Send(Protocol::Encode(Protocol::WorldRequest{ w.other.session, 1, Protocol::WorldRequest::kLoad }));
	}
	REQUIRE(w.f.Logged("has asked for the world too often"));
	w.host.carried.Add(Gun(BARREL), 1);
	w.host.Move(Gun(BARREL), 1);
	w.Hear();
	CHECK(w.other.changes.size() == 1u);  // owed
	w.f.Advance(std::chrono::hours{ 2 });
	auto packets = std::vector<std::vector<std::uint8_t>>{};
	REQUIRE(Await(w.f, OTHER_PEER, MT::kWorldState, packets));
	std::optional<std::size_t> table;
	std::optional<std::size_t> world;
	for (std::size_t i = 0; i < packets.size(); ++i) {
		if (Protocol::PeekType(packets[i]) == MT::kGearTable) {
			table = i;
		} else if (const auto state = Protocol::PeekType(packets[i]) == MT::kWorldState ? Protocol::DecodeWorldState(packets[i]) : std::nullopt; state && !state->containerChanges.empty()) {
			world = i;
		}
	}
	REQUIRE(world);
	CHECK((table && *table < *world));
}

TEST("storage gear moves: a take undone for a loaded world names its gun to a player who came back since")
{
	Worlds w;
	w.OtherComes();
	w.host.chest.Add(Gun(SIGHT), 1);
	w.host.Name({ Gun(SIGHT) });
	w.host.List();
	w.guest.View();
	w.guest.Name({ Gun(SIGHT) });
	w.guest.Move(Gun(SIGHT), -1);
	w.Hear();
	w.other.Rejoin(1);  // has the take: told of no gun
	w.guest.carried.Add(Gun(SIGHT), -1);  // a save from before it
	w.guest.Send(Protocol::Encode(Protocol::WorldRequest{ w.guest.session, 0, Protocol::WorldRequest::kLoad }));
	w.guest.Settle(2, 1, { 0 });
	w.Hear();
	REQUIRE(w.other.changes.size() == 1u);
	CHECK((w.other.changes[0].playerId == 0 && w.other.changes[0].change.count == 1));
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.Booked(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
}

TEST("storage gear moves: a late put after a rejoin is refused until its gun is named anew, then goes in")
{
	Worlds w;
	w.host.Name({ Gun(BARREL) });
	w.host.List();
	w.guest.View();
	w.guest.Name({ Gun(BARREL), Gun(SIGHT) });
	w.guest.carried.Add(Gun(SIGHT), 1);

	// Put in as the connection goes. The game that comes back sends it with a number of before.
	w.guest.Rejoin(0);
	w.guest.Settle(1, 0, {}, { { CHEST, OwnGearItem(2), 1 } });
	w.Hear();
	REQUIRE(w.guest.refused.size() == 1u);
	CHECK((w.guest.refused[0] == StorageRefusal{ CHEST, OwnGearItem(2), 1, STORAGE_NOT_NUMBERED, StorageReason::kCantHold }));
	CHECK(w.host.changes.empty());
	CHECK(w.Total(Gun(SIGHT)) == 1);

	// ... and here named, by another number than before.
	w.guest.Rejoin(0);
	w.guest.Name({ Gun(SIGHT) });
	w.guest.carried.Add(Gun(SIGHT), -1);
	w.guest.Settle(1, 0, {}, { { CHEST, OwnGearItem(1), 1 } });
	w.Hear();
	CHECK(w.guest.refused.empty());
	CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
	CHECK(w.host.chest.Of(Gun(BARREL)) == 0);
	CHECK(w.Booked(Gun(SIGHT)) == 1);
	CHECK(w.Total(Gun(SIGHT)) == 1);
}

TEST("storage gear moves: switched off, such an item is what it was: refused to a friend at storage, numbered as it is elsewhere")
{
	Worlds w{ Options(false) };
	w.host.Name({ Gun(BARREL), Gun(SIGHT) });
	w.guest.Name({ Gun(SIGHT) });
	w.host.List();
	w.guest.View();
	w.guest.Raw(CHEST, OwnGearItem(1), 1);
	w.guest.Raw(CHEST, OwnGearItem(1), -1);
	w.guest.Raw(LOOSE, OwnGearItem(1), 1);
	w.host.Raw(CHEST, OwnGearItem(2), 1);
	w.host.Hear();
	w.guest.Hear();
	REQUIRE(w.guest.refused.size() == 2u);
	CHECK((w.guest.refused[0] == StorageRefusal{ CHEST, OwnGearItem(1), 1, STORAGE_NOT_NUMBERED, StorageReason::kCantHold }));
	CHECK((w.guest.refused[1] == StorageRefusal{ CHEST, OwnGearItem(1), -1, STORAGE_NOT_NUMBERED, StorageReason::kNotHeld }));
	REQUIRE(w.host.changes.size() == 2u);
	CHECK((w.host.changes[0].change == Protocol::ContainerChange{ LOOSE, OwnGearItem(1), 1 }));
	CHECK((w.host.changes[1].change == Protocol::ContainerChange{ CHEST, OwnGearItem(2), 1 }));
	CHECK(w.host.known.empty());
	CHECK(w.guest.known.empty());
}
