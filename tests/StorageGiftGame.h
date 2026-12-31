#pragma once

// Players' games around gifts and the host's shared containers, against a real server: StorageGearGame.h's games, with what each does
// with gifts, for sessions that end and go on from their file too.

#include "SessionFile.h"
#include "StorageGearGame.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace GearTest
{
	using Protocol::DroppedItem;
	using Protocol::DropClaim;
	using std::chrono::seconds;

	// A gift as a player's game reports it: one gun of the class.
	inline DroppedItem GiftOf(const GearEntry& a_gun, std::uint64_t a_nonce, std::uint32_t a_holder = CHEST)
	{
		DroppedItem item;
		item.nonce = a_nonce;
		item.base = a_gun.base;
		item.count = 1;
		item.templateIndex = a_gun.templateIndex;
		item.mods = a_gun.mods;
		item.health = static_cast<float>(a_gun.percent) / 100.0f;
		item.name = a_gun.name;
		item.worldspace = 0x3C;
		item.x = 100.0f;
		item.holder = a_holder;
		return item;
	}

	// A player's game with what it does with gifts (src/game/GiftBook.h): an item leaves its giver's world as the offer comes, a taken
	// one comes as the grant does, and the save's record says which.
	struct Side
	{
		Game                                 game;
		std::set<std::uint64_t>              made;
		std::set<std::uint32_t>              took;
		std::map<std::uint32_t, DroppedItem> lying;   // as this game shows them
		std::map<std::uint64_t, DroppedItem> puts;    // reported, and not offered yet
		std::set<std::uint32_t>              claims;
		std::vector<Protocol::DropGone>      gone;
		std::uint64_t                        character = 0;
		bool                                 answers = true;  // false: the offer is heard, and the game does nothing yet

		Side(Fixture& a_f, PeerId a_peer, std::uint64_t a_identity) :
			game(a_f, a_peer, a_identity)
		{}

		struct Save
		{
			Game::Save              world;
			std::set<std::uint64_t> made;
			std::set<std::uint32_t> took;
			std::uint64_t           character = 0;
		};
		[[nodiscard]] Save Saved() const { return { game.Saved(), made, took, character }; }

		void Give(const DroppedItem& a_item)
		{
			StandAt(game.f, game.peer, a_item.cell, a_item.worldspace, a_item.x, a_item.y, a_item.z);  // (a gift is given from beside its container)
			puts[a_item.nonce] = a_item;
			game.Send(Protocol::Encode(a_item, MT::kReportDrop));
			Hear();
		}

		void Claim(std::uint32_t a_id, DropClaim a_op) { game.Send(Protocol::Encode(Protocol::ClaimDrop{ a_id, a_op })); }

		void Take(std::uint32_t a_id)
		{
			claims.insert(a_id);
			Claim(a_id, DropClaim::kTake);
			Hear();
		}

		void Record()
		{
			game.f.Advance(seconds{ 11 });  // (the list of what lies there comes at most every ten)
			game.Send(Protocol::Encode(Protocol::DropRecord{ game.session, { made.begin(), made.end() }, { took.begin(), took.end() }, character }));
			Hear();
		}

		// Loads a save: its record first, as its game says it, then its moves and what its chest holds.
		void Load(const Save& a_save)
		{
			Hear();
			made = a_save.made;
			took = a_save.took;
			character = a_save.character;
			puts.clear();
			claims.clear();
			Record();
			game.Load(a_save.world);
			Hear();
		}

		void Hear()
		{
			const auto from = game.heard.size();
			game.Hear();
			for (std::size_t i = from; i < game.heard.size(); ++i) {
				const auto type = Protocol::PeekType(game.heard[i]);
				if (type == MT::kDropPlaced) {
					const auto drop = Protocol::DecodeDroppedItem(game.heard[i]);
					REQUIRE(drop);
					Placed(*drop);
				} else if (type == MT::kDropGone) {
					const auto told = Protocol::DecodeDropGone(game.heard[i]);
					REQUIRE(told);
					Gone(*told);
				} else if (type == MT::kDropList) {
					const auto list = Protocol::DecodeDropList(game.heard[i]);
					REQUIRE((list && list->last));
					lying.clear();
					for (const auto& drop : list->drops) {
						lying[drop.dropId] = drop;
					}
				}
			}
		}

	private:
		void Placed(const DroppedItem& a_drop)
		{
			const auto put = a_drop.ownerId == game.id ? puts.find(a_drop.nonce) : puts.end();
			if (a_drop.dropId == 0) {
				puts.erase(put);
				return;
			}
			if (put == puts.end()) {
				lying[a_drop.dropId] = a_drop;
				return;
			}
			if (answers) {
				game.carried.Add(GearTable::EntryOf(put->second), -put->second.count);
				made.insert(a_drop.nonce);
				lying[a_drop.dropId] = a_drop;
				puts.erase(put);
				Claim(a_drop.dropId, DropClaim::kPlaced);
			}
		}

		void Gone(const Protocol::DropGone& a_gone)
		{
			gone.push_back(a_gone);
			const auto drop = lying.find(a_gone.dropId);
			if (claims.erase(a_gone.dropId) != 0 && a_gone.takerId == game.id) {
				REQUIRE(drop != lying.end());
				game.carried.Add(GearTable::EntryOf(drop->second), drop->second.count);
				took.insert(a_gone.dropId);
			}
			if (drop != lying.end()) {
				lying.erase(drop);
			}
		}
	};

	struct States
	{
		std::uint64_t session = 0;
		Side::Save    host, guest, other;
		bool          guestIn = true;  // false: the friend is away as it goes on
		bool          hostTells = true;  // false: the host's game doesn't say yet how far it is
	};

	// The host and two friends in a session; or, from the states of their games, in one that goes on from a file.
	struct Play
	{
		Fixture f;
		Side    host{ f, HOST_PEER, HOST_ID };
		Side    guest{ f, FRIEND_PEER, FRIEND_ID };
		Side    other{ f, OTHER_PEER, OTHER_ID };

		explicit Play(Server::Options a_options = Options(), std::vector<std::string> a_hosts = {}, std::vector<std::string> a_guests = {}) :
			f(std::move(a_options))
		{
			f.fake->SetLocal(HOST_PEER);
			host.game.Join(std::move(a_hosts));
			guest.game.Join(a_guests);
			other.game.Join(std::move(a_guests));
			guest.game.Settle();
			other.game.Settle();
			Hear();
		}

		// a_listsFirst: the host's chest is listed before the friends' records come, or only after them.
		Play(Server::Options a_options, const States& a_states, bool a_listsFirst = false) :
			f(std::move(a_options))
		{
			f.fake->SetLocal(HOST_PEER);
			host.game.tellsDone = a_states.hostTells;
			for (auto [side, save] : { std::pair{ &host, &a_states.host }, std::pair{ &guest, &a_states.guest }, std::pair{ &other, &a_states.other } }) {
				if (side == &guest && !a_states.guestIn) {
					Restored(guest, a_states.session, *save);
					continue;
				}
				Restored(*side, a_states.session, *save);
				side->game.Join({}, save->world.next);
				CHECK(side->game.session == a_states.session);
			}
			Hear();
			if (a_listsFirst) {
				host.game.List();
			}
			for (auto* side : Sides()) {
				if (side != &guest || a_states.guestIn) {
					side->Record();
				}
			}
			if (!a_listsFirst) {
				host.game.List();
			}
			if (a_states.guestIn) {
				guest.game.SettleUp();
			}
			other.game.SettleUp();
			Hear();
		}

		static void Restored(Side& a_side, std::uint64_t a_session, const Side::Save& a_save)
		{
			a_side.game.session = a_session;
			a_side.game.Restore(a_save.world);
			a_side.made = a_save.made;
			a_side.took = a_save.took;
			a_side.character = a_save.character;
		}

		std::array<Side*, 3> Sides() { return { &host, &guest, &other }; }

		void Hear()
		{
			for (int i = 0; i < 3; ++i) {
				for (auto* side : Sides()) {
					side->Hear();
				}
			}
			CHECK(host.game.unknown + guest.game.unknown + other.game.unknown == 0u);
			CHECK(guest.game.leaks + other.game.leaks == 0u);
		}

		[[nodiscard]] States Now() { return { host.game.session, host.Saved(), guest.Saved(), other.Saved(), true }; }

		// The chest is the pile's, with a_count of a_gun that were there before anybody came.
		void Ready(const GearEntry& a_gun = Gun(STIMPAK), std::int32_t a_count = 1)
		{
			host.game.chest.Add(a_gun, a_count);
			host.game.List();
			Hear();
		}

		// The friend gives a gun they carry. Its drop ID.
		std::uint32_t Gives(const GearEntry& a_gun = Gun(BARREL), std::uint64_t a_nonce = 11)
		{
			guest.game.carried.Add(a_gun, 1);
			guest.Give(GiftOf(a_gun, a_nonce));
			Hear();
			return LastId();
		}

		[[nodiscard]] std::uint32_t LastId()
		{
			std::uint32_t id = 0;
			for (const auto& packet : guest.game.heard) {
				if (const auto drop = Protocol::PeekType(packet) == MT::kDropPlaced ? Protocol::DecodeDroppedItem(packet) : std::nullopt) {
					id = (std::max)(id, drop->dropId);
				}
			}
			return id;
		}

		[[nodiscard]] std::int32_t Lying(const GearEntry& a_gun)
		{
			CHECK((host.lying == guest.lying && host.lying == other.lying));  // every game shows the same
			std::int32_t count = 0;
			for (const auto& [id, drop] : host.lying) {
				count += GearTable::EntryOf(drop) == a_gun ? drop.count : 0;
			}
			return count;
		}

		[[nodiscard]] std::int32_t Total(const GearEntry& a_gun)
		{
			auto total = host.game.chest.Of(a_gun) + Lying(a_gun);
			for (const auto* side : Sides()) {
				total += side->game.carried.Of(a_gun) + side->game.stash.Of(a_gun);
				for (const auto& [gun, count] : side->game.onWay) {
					total += gun == a_gun ? count : 0;
				}
			}
			return total;
		}

		// What a friend who looks into the chest is shown.
		std::int32_t Booked(const GearEntry& a_gun)
		{
			f.Advance(seconds{ 2 });
			const auto from = other.game.heard.size();
			other.game.View();
			Hear();
			std::optional<std::int32_t> count;
			for (std::size_t i = from; i < other.game.heard.size(); ++i) {
				if (Protocol::PeekType(other.game.heard[i]) != MT::kStorageContents) {
					continue;
				}
				const auto listing = Protocol::DecodeStorageListing(other.game.heard[i]);
				REQUIRE(listing);
				count = 0;
				for (const auto& stack : listing->stacks) {
					const auto gun = other.game.Stands(stack.item);
					*count += gun && *gun == a_gun ? stack.count : 0;
				}
			}
			REQUIRE(count);
			return *count;
		}

		void Move(Side& a_side, const GearEntry& a_gun, std::int32_t a_count)
		{
			f.Advance(seconds{ 2 });
			if (a_gun != Ammo() && std::ranges::find(a_side.game.named, a_gun) == a_side.game.named.end()) {
				a_side.game.Name({ a_gun });
			}
			if (!a_side.game.Host()) {
				a_side.game.View();
			}
			a_side.game.Move(a_gun, a_count);
			Hear();
		}

		void Turn(bool a_on)
		{
			Protocol::LiveRules rules;
			rules.rules.sharedStorage = a_on;
			rules.rules.containerGifts = true;
			host.game.Send(Protocol::Encode(Protocol::HostCommand{ .action = Protocol::HostAction::kSetRules, .rules = rules }));
			Hear();
		}
	};

	// In the pile: a_chest of the gun in the chest, by every count, none lying, a_total in all.
	inline void Piled(Play& a_p, const GearEntry& a_gun, std::int32_t a_chest, std::int32_t a_total)
	{
		CHECK(a_p.Lying(a_gun) == 0);
		CHECK(a_p.host.game.chest.Of(a_gun) == a_chest);
		CHECK(a_p.Booked(a_gun) == a_chest);
		CHECK(a_p.Total(a_gun) == a_total);
	}

	inline std::size_t Marks(const std::filesystem::path& a_file)
	{
		const auto saved = SessionFile::Load(a_file);
		REQUIRE(saved);
		return saved->giftMarks.size();
	}

	// The file as it is at one moment, for a server that stops right then: what it writes as it ends is undone.
	struct Kept
	{
		std::filesystem::path path;
		std::vector<char>     bytes;

		explicit Kept(const std::filesystem::path& a_path) :
			path(a_path)
		{
			std::ifstream in{ path, std::ios::binary };
			REQUIRE(in);
			bytes.assign(std::istreambuf_iterator<char>{ in }, {});
		}

		void Back() const
		{
			std::error_code error;
			for (const auto* suffix : { ".tmp", ".bak" }) {
				std::filesystem::remove(path.string() + suffix, error);
			}
			std::ofstream out{ path, std::ios::binary | std::ios::trunc };
			out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
			REQUIRE(out.good());
		}
	};

	inline Server::Options Saved(const TempSessionFile& a_file)
	{
		auto options = Options();
		options.sessionFile = a_file.path.string();
		return options;
	}
}
