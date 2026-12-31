// Gifts that lie in the host's shared containers and are taken into the one pile (common/DropStore.h, Server::Options::storageGear),
// against a real server: every gun is counted in every world, and as a gift that lies in the session, at the end. The model is
// specs/tla/GiftIntake.tla.

#include "SessionFile.h"
#include "StorageGearGame.h"

#include <filesystem>
#include <memory>

using namespace GearTest;

namespace
{
	using Protocol::DroppedItem;
	using Protocol::DropClaim;
	using std::chrono::seconds;

	// A gift as a player's game reports it: one gun of the class.
	DroppedItem GiftOf(const GearEntry& a_gun, std::uint64_t a_nonce, std::uint32_t a_holder = CHEST)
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
			for (auto [side, save] : { std::pair{ &host, &a_states.host }, std::pair{ &guest, &a_states.guest }, std::pair{ &other, &a_states.other } }) {
				side->game.session = a_states.session;
				side->game.Restore(save->world);
				side->made = save->made;
				side->took = save->took;
				side->character = save->character;
				side->game.Join({}, save->world.next);
				CHECK(side->game.session == a_states.session);
			}
			Hear();
			if (a_listsFirst) {
				host.game.List();
			}
			for (auto* side : Sides()) {
				side->Record();
			}
			if (!a_listsFirst) {
				host.game.List();
			}
			guest.game.SettleUp();
			other.game.SettleUp();
			Hear();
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
		}

		[[nodiscard]] States Now() { return { host.game.session, host.Saved(), guest.Saved(), other.Saved() }; }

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
					const auto gun = other.game.known.find(stack.item);
					*count += gun != other.game.known.end() && gun->second == a_gun ? stack.count : 0;
				}
			}
			REQUIRE(count);
			return *count;
		}

		void Move(Side& a_side, const GearEntry& a_gun, std::int32_t a_count)
		{
			f.Advance(seconds{ 2 });
			if (std::ranges::find(a_side.game.named, a_gun) == a_side.game.named.end()) {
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
	void Piled(Play& a_p, const GearEntry& a_gun, std::int32_t a_chest, std::int32_t a_total)
	{
		CHECK(a_p.Lying(a_gun) == 0);
		CHECK(a_p.host.game.chest.Of(a_gun) == a_chest);
		CHECK(a_p.Booked(a_gun) == a_chest);
		CHECK(a_p.Total(a_gun) == a_total);
	}

	std::size_t Marks(const std::filesystem::path& a_file)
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

	Server::Options Saved(const TempSessionFile& a_file)
	{
		auto options = Options();
		options.sessionFile = a_file.path.string();
		return options;
	}
}

// ---- taken in --------------------------------------------------------------------------------------------------------------

TEST("storage gift intake: a gift laid in the host's shared chest is one of its own things: told as gone with no taker first, and there is one gun")
{
	Play p;
	p.Ready();
	p.host.game.heard.clear();
	const auto id = p.Gives();
	Piled(p, Gun(BARREL), 1, 1);
	for (const auto* side : p.Sides()) {
		REQUIRE(side->gone.size() == 1u);
		CHECK((side->gone[0] == Protocol::DropGone{ id, 0 }));
	}
	CHECK(p.guest.made.contains(11));
	// Gone, then what the number stands for, then the change.
	const auto place = [&](MT a_type) { return std::ranges::find(p.host.game.heard, a_type, [](const auto& a_packet) { return *Protocol::PeekType(a_packet); }) - p.host.game.heard.begin(); };
	CHECK(place(MT::kDropPlaced) < place(MT::kDropGone));
	CHECK(place(MT::kDropGone) < place(MT::kGearTable));
	CHECK(place(MT::kGearTable) < place(MT::kContainerChanged));
	CHECK(place(MT::kContainerChanged) < std::ssize(p.host.game.heard));
	// Nobody can take it as a gift any more, and it is in the chest for a friend to take.
	p.other.Take(id);
	CHECK(p.other.game.carried.Of(Gun(BARREL)) == 0);
	p.Move(p.other, Gun(BARREL), -1);
	CHECK(p.other.game.carried.Of(Gun(BARREL)) == 1);
	Piled(p, Gun(BARREL), 0, 1);
	// Their records change nothing: the giver's world gave it.
	p.guest.Record();
	p.other.Record();
	Piled(p, Gun(BARREL), 0, 1);
	CHECK(p.Total(Gun(STIMPAK)) == 1);
}

TEST("storage gift intake: two alike, two put in as a stack, and one of a kind the chest has: each is counted, and the template tells none apart")
{
	Play p;
	p.Ready(Gun(BARREL), 1);
	p.Gives(Gun(BARREL), 11);
	auto second = GiftOf(Gun(BARREL), 12);
	second.templateIndex = 5;
	p.guest.game.carried.Add(GearTable::EntryOf(second), 1);
	p.guest.Give(second);
	p.Hear();
	// (a stack is a gift for each: a gift in a container is always one item, ReadDrop)
	p.guest.game.carried.Add(Gun(SIGHT), 2);
	for (const std::uint64_t nonce : { 13, 14 }) {
		p.guest.puts[nonce] = GiftOf(Gun(SIGHT), nonce);
		p.guest.game.Send(Protocol::Encode(p.guest.puts[nonce], MT::kReportDrop));
	}
	p.Hear();
	Piled(p, Gun(SIGHT), 2, 2);
	CHECK(p.host.game.chest.Of(Gun(BARREL)) == 3);
	CHECK(p.Booked(Gun(BARREL)) == 3);
	CHECK(p.other.game.known.size() == 2u);
	CHECK(p.guest.game.carried.Of(GearTable::EntryOf(second)) == 0);
}

TEST("storage gift intake: a gift in a container that isn't the pile's and a loose drop stay what they are")
{
	Play p;
	p.Ready();
	p.guest.game.carried.Add(Gun(BARREL), 2);
	p.guest.Give(GiftOf(Gun(BARREL), 11, LOOSE));
	p.guest.Give(GiftOf(Gun(BARREL), 12, 0));
	p.Hear();
	CHECK(p.Lying(Gun(BARREL)) == 2);
	CHECK(p.host.game.chest.Of(Gun(BARREL)) == 0);
	CHECK(p.Total(Gun(BARREL)) == 2);
}

TEST("storage gift intake: a gift given before the chest is claimed goes in as it is, and one whose taker gives it back, or loads a save from before")
{
	for (const bool loads : { false, true }) {
		Play       p;
		const auto id = p.Gives();
		CHECK(p.Lying(Gun(BARREL)) == 1);
		if (loads) {
			const auto before = p.other.Saved();
			p.other.Take(id);
			p.Hear();
			CHECK(p.other.game.carried.Of(Gun(BARREL)) == 1);
			p.Ready();
			Piled(p, Gun(BARREL), 0, 1);
			p.other.Load(before);
		} else {
			// Taken, and what the grant gave can't be placed: back.
			p.other.Claim(id, DropClaim::kTake);
			p.Hear();
			p.Ready();
			p.other.Claim(id, DropClaim::kGiveBack);
		}
		p.Hear();
		Piled(p, Gun(BARREL), 1, 1);
	}
	Play p;
	p.Gives();
	p.Ready();
	Piled(p, Gun(BARREL), 1, 1);
}

TEST("storage gift intake: a gift whose giver's game said it was placed only in its next record goes in")
{
	Play p;
	p.Ready();
	p.guest.answers = false;
	p.guest.game.carried.Add(Gun(BARREL), 1);
	p.guest.Give(GiftOf(Gun(BARREL), 11));
	p.Hear();
	Piled(p, Gun(BARREL), 0, 1);
	p.guest.game.carried.Add(Gun(BARREL), -1);  // out of their world; the word of it is lost
	p.guest.made.insert(11);
	p.guest.puts.clear();
	p.guest.Record();
	p.Hear();
	Piled(p, Gun(BARREL), 1, 1);
}

TEST("storage gift intake: the rule turned on takes in what lies there, turned off and on again changes nothing, and the chest given back and claimed again neither")
{
	auto options = Options();
	options.rules.sharedStorage = false;
	options.rules.storageKept = true;
	{
		Play p{ options };
		p.Ready();
		p.Gives();
		CHECK(p.Lying(Gun(BARREL)) == 1);
		CHECK(p.host.game.chest.Of(Gun(BARREL)) == 0);
		p.Turn(true);
		Piled(p, Gun(BARREL), 1, 1);
	}
	Play p;
	p.Ready();
	p.Gives();
	p.Turn(false);
	p.Gives(Gun(SIGHT), 12);
	CHECK(p.Lying(Gun(SIGHT)) == 1);
	CHECK(p.Total(Gun(BARREL)) == 1);
	p.Turn(true);
	Piled(p, Gun(BARREL), 1, 1);
	Piled(p, Gun(SIGHT), 1, 1);

	p.host.game.Send(Protocol::Encode(Protocol::StorageRelease{ CHEST }));
	REQUIRE(p.f.LoggedSoon("given back by the host's game"));
	p.Hear();
	p.Gives(Gun(SIGHT), 13);
	CHECK(p.Lying(Gun(SIGHT)) == 1);
	p.host.game.List();
	p.Hear();
	Piled(p, Gun(BARREL), 1, 1);
	Piled(p, Gun(SIGHT), 2, 2);
}

// ---- a server that stops ---------------------------------------------------------------------------------------------------

// The file and each game's save as they are at every step, and a server that goes on from there.
TEST("storage gift intake: a server stopped at any step between the gift and the host's saved chest: one gun, whoever is heard first")
{
	enum Step { kOffered, kSwapped, kLying, kWritten, kTold, kSaved, kEnd };
	for (int step = kOffered; step < kEnd; ++step) {
		for (const bool listsFirst : { false, true }) {
			TempSessionFile     file;
			States              states;
			std::optional<Kept> kept;
			{
				Play p{ Saved(file) };
				p.Ready();
				const auto written = [&] { REQUIRE(p.f.fake->Settle()); return Kept{ file.path }; };
				p.guest.game.carried.Add(Gun(BARREL), 1);
				if (step == kLying) {
					// Laid, and numbered in memory alone: the file has it lying (a write that failed is what shows that here).
					std::filesystem::create_directory(file.path.string() + ".tmp");
					p.guest.Give(GiftOf(Gun(BARREL), 11));
					p.Hear();
					CHECK(p.Lying(Gun(BARREL)) == 1);
					std::filesystem::remove(file.path.string() + ".tmp");
					p.Turn(false);  // (the session is saved with the gift lying)
					p.f.Advance(seconds{ 120 });
					REQUIRE(p.f.LoggedSoon("the session is saved again"));
					kept = written();
					CHECK(Marks(file.path) == 0u);
					states = p.Now();
				} else {
					p.guest.answers = false;
					p.guest.Give(GiftOf(Gun(BARREL), 11));
					REQUIRE(p.f.fake->Settle());
					REQUIRE(p.f.fake->Settle());
					p.f.Advance(seconds{ 1 });
					REQUIRE(p.f.fake->Settle());
					kept = written();
					states = p.Now();
					if (step == kSwapped) {  // the gun has left the giver's world, and the server never heard
						states.guest.world.carried.Add(Gun(BARREL), -1);
						states.guest.made.insert(11);
					} else if (step >= kWritten) {
						p.guest.game.carried.Add(Gun(BARREL), -1);
						p.guest.made.insert(11);
						const auto id = p.LastId();
						p.guest.Claim(id, DropClaim::kPlaced);
						kept = written();
						CHECK(Marks(file.path) == 1u);
						states = p.Now();  // nobody heard yet
						if (step >= kTold) {
							p.guest.Hear();
							p.other.Hear();
							states = p.Now();
						}
						if (step == kSaved) {
							p.Hear();
							states = p.Now();
							CHECK(states.host.world.chest.Of(Gun(BARREL)) == 1);
						}
					}
				}
			}
			kept->Back();
			Play p{ Saved(file), states, listsFirst };
			if (step == kOffered) {
				CHECK(p.guest.game.carried.Of(Gun(BARREL)) == 1);
				Piled(p, Gun(BARREL), 0, 1);
			} else {
				Piled(p, Gun(BARREL), 1, 1);
			}
			CHECK(p.Total(Gun(STIMPAK)) == 1);
			// ... and once more, as it was left.
			p.host.Load(p.host.Saved());
			p.guest.Load(p.guest.Saved());
			CHECK(p.Total(Gun(BARREL)) == 1);
		}
	}
}

TEST("storage gift intake: the file can't be written: the gift lies there for anyone, no game was told, and the next occasion takes it in")
{
	for (const bool taken : { false, true }) {
		TempSessionFile file;
		Play            p{ Saved(file) };
		p.Ready();
		p.f.Advance(seconds{ 1 });
		REQUIRE(p.f.fake->Settle());
		const auto blocked = file.path.string() + ".tmp";
		std::filesystem::create_directory(blocked);
		const auto id = p.Gives();
		CHECK(p.f.LoggedSoon("could not save the session"));
		CHECK(p.Lying(Gun(BARREL)) == 1);
		CHECK(p.host.game.chest.Of(Gun(BARREL)) == 0);
		for (const auto* side : p.Sides()) {
			CHECK(side->gone.empty());
			CHECK(side->game.changes.empty());
		}
		CHECK(p.Booked(Gun(BARREL)) == 0);  // (an occasion too)
		CHECK(p.Lying(Gun(BARREL)) == 1);
		if (taken) {
			p.other.Take(id);
			p.Hear();
			CHECK(p.other.game.carried.Of(Gun(BARREL)) == 1);
			std::filesystem::remove(blocked);
			Piled(p, Gun(BARREL), 0, 1);
			continue;
		}
		std::filesystem::remove(blocked);
		p.guest.game.carried.Add(Gun(SIGHT), 1);
		p.Move(p.guest, Gun(SIGHT), 1);  // a view: the next occasion. What is numbered after it has the right place
		Piled(p, Gun(BARREL), 1, 1);
		Piled(p, Gun(SIGHT), 1, 1);
		CHECK(Marks(file.path) == 1u);
	}
}

TEST("storage gift intake: a gift that couldn't be written in leaves nothing behind: an old save then takes nothing out of a friend's share")
{
	TempSessionFile file;
	Play            p{ Saved(file) };
	p.guest.game.carried.Add(Gun(BARREL), 1);
	const auto before = p.guest.Saved();
	p.guest.game.carried.Add(Gun(BARREL), -1);
	p.Ready();
	p.Gives();
	p.other.game.Name({ Gun(BARREL) });
	p.other.game.stash.Add(Gun(BARREL), 1);
	p.other.game.Share();
	p.Hear();
	p.Move(p.host, Gun(BARREL), -1);  // the gift's one: what is left is the friend's own
	Piled(p, Gun(BARREL), 1, 2);
	p.f.Advance(seconds{ 1 });
	REQUIRE(p.f.fake->Settle());
	const auto blocked = file.path.string() + ".tmp";
	std::filesystem::create_directory(blocked);
	p.Gives(Gun(BARREL), 12);
	CHECK(p.Lying(Gun(BARREL)) == 1);
	std::filesystem::remove(blocked);
	p.guest.Load(before);  // has both: the second one lay there, the first is the one the host took
	p.Hear();
	Piled(p, Gun(BARREL), 1, 3);
}

TEST("storage gift intake: a gift laid while the host's world loads waits for its chest to be listed")
{
	Play p;
	p.Ready();
	++p.host.game.asked;
	p.f.Advance(seconds{ 2 });
	p.host.game.Send(Protocol::Encode(Protocol::WorldRequest{ p.host.game.session, p.host.game.next, Protocol::WorldRequest::kLoad }));
	p.Hear();
	p.Gives();
	CHECK(p.Lying(Gun(BARREL)) == 1);
	CHECK(p.host.game.chest.Of(Gun(BARREL)) == 0);
	p.host.game.List();
	p.Hear();
	Piled(p, Gun(BARREL), 1, 1);
}

// ---- loads -----------------------------------------------------------------------------------------------------------------

TEST("storage gift intake: the host loads a save from before the gift, and one from before it went in: the chest has it again")
{
	Play p;
	const auto start = p.host.Saved();
	p.Ready();
	const auto before = p.host.Saved();
	p.host.game.Hear();
	p.Gives();
	const auto after = p.host.Saved();
	for (const auto& save : { before, after, before }) {
		p.host.Load(save);
		p.Hear();
		Piled(p, Gun(BARREL), 1, 1);
	}
	// Taken out by a friend: gone from the chest after a load too.
	p.Move(p.other, Gun(BARREL), -1);
	p.host.Load(before);
	p.Hear();
	Piled(p, Gun(BARREL), 0, 1);
}

TEST("storage gift intake: the giver loads a save from before the gift, and then the later one again: one gun each time")
{
	// Lying in a container that isn't the pile's yet; in the pile; and in it with the host's chest not listed yet.
	for (int state = 0; state < 3; ++state) {
		Play p;
		p.guest.game.carried.Add(Gun(BARREL), 1);
		const auto before = p.guest.Saved();
		p.guest.game.carried.Add(Gun(BARREL), -1);
		if (state != 0) {
			p.Ready();
		}
		p.Gives();
		const auto after = p.guest.Saved();
		const auto host = p.host.Saved();
		if (state == 2) {
			// The host's world is asked for, and its chest not listed: nobody knows what it holds.
			p.host.game.Restore(host.world);
			++p.host.game.asked;
			p.f.Advance(seconds{ 2 });
			p.host.game.Send(Protocol::Encode(Protocol::WorldRequest{ p.host.game.session, p.host.game.next, Protocol::WorldRequest::kLoad }));
			p.Hear();
		}
		p.guest.Load(before);
		p.Hear();
		CHECK(p.guest.game.carried.Of(Gun(BARREL)) == 1);
		if (state == 2) {
			CHECK(p.host.game.chest.Of(Gun(BARREL)) == 1);  // it waits
			p.host.game.List();
			p.Hear();
		}
		if (state == 0) {
			p.Ready();
		}
		Piled(p, Gun(BARREL), 0, 1);
		p.guest.Record();  // (says the same again)
		Piled(p, Gun(BARREL), 0, 1);
		p.guest.Load(after);
		p.Hear();
		CHECK(p.guest.game.carried.Of(Gun(BARREL)) == 0);
		Piled(p, Gun(BARREL), 1, 1);
		CHECK(p.Total(Gun(STIMPAK)) == 1);
	}
}

TEST("storage gift intake: the giver's old save, and the later one again before the host's chest is listed: it was never taken out")
{
	Play p;
	p.guest.game.carried.Add(Gun(BARREL), 1);
	const auto before = p.guest.Saved();
	p.guest.game.carried.Add(Gun(BARREL), -1);
	p.Ready();
	p.Gives();
	const auto after = p.guest.Saved();
	++p.host.game.asked;
	p.f.Advance(seconds{ 2 });
	p.host.game.Send(Protocol::Encode(Protocol::WorldRequest{ p.host.game.session, p.host.game.next, Protocol::WorldRequest::kLoad }));
	p.Hear();
	const auto changes = p.host.game.changes.size();
	p.guest.Load(before);
	p.guest.Load(after);
	p.host.game.List();
	p.Hear();
	CHECK(p.host.game.changes.size() == changes);
	Piled(p, Gun(BARREL), 1, 1);
}

TEST("storage gift intake: the giver's old save waits for the host's chest over a server's restart: their next record says it again")
{
	TempSessionFile file;
	States          states;
	{
		Play p{ Saved(file) };
		p.guest.game.carried.Add(Gun(BARREL), 1);
		const auto before = p.guest.Saved();
		p.guest.game.carried.Add(Gun(BARREL), -1);
		p.Ready();
		p.Gives();
		states = p.Now();
		states.guest = before;
	}
	for (const bool listsFirst : { false, true }) {
		const Kept kept{ file.path };
		{
			Play p{ Saved(file), states, listsFirst };
			CHECK(p.guest.game.carried.Of(Gun(BARREL)) == 1);
			Piled(p, Gun(BARREL), 0, 1);
			CHECK(p.Total(Gun(STIMPAK)) == 1);
		}
		CHECK(Marks(file.path) == 0u);
		kept.Back();
	}
}

TEST("storage gift intake: the giver's old save has a gun another took out of the chest since: both have one, and nobody's share pays for it")
{
	Play p;
	p.guest.game.carried.Add(Gun(BARREL), 1);
	const auto before = p.guest.Saved();
	p.guest.game.carried.Add(Gun(BARREL), -1);
	p.Ready();
	p.Gives();
	const auto after = p.guest.Saved();
	p.Move(p.other, Gun(BARREL), -1);
	p.other.game.stash.Add(Gun(BARREL), 1);  // and one of their own goes in
	p.other.game.Share();
	p.Hear();
	Piled(p, Gun(BARREL), 1, 2);
	p.guest.Load(before);
	p.Hear();
	CHECK(p.f.Logged("are in two worlds now"));
	Piled(p, Gun(BARREL), 1, 3);
	// The later save gave it: it is in the pile again, and the one too many stays.
	p.guest.Load(after);
	p.Hear();
	Piled(p, Gun(BARREL), 2, 3);
}

TEST("storage gift intake: the giver's old save takes the gift out of the pile, and another friend's own gun of its kind stays theirs")
{
	Play p;
	p.guest.game.carried.Add(Gun(BARREL), 1);
	const auto before = p.guest.Saved();
	p.guest.game.carried.Add(Gun(BARREL), -1);
	p.Ready();
	p.other.game.Name({ Gun(BARREL) });
	p.other.game.stash.Add(Gun(BARREL), 1);
	p.other.game.Share();
	p.Hear();
	Piled(p, Gun(BARREL), 1, 1);
	p.Gives();
	Piled(p, Gun(BARREL), 2, 2);
	// The gift's one is taken by the host first: only the friend's own is left, and it isn't touched.
	for (const bool used : { false, true }) {
		if (used) {
			p.Gives(Gun(BARREL), 12);
			p.Move(p.host, Gun(BARREL), -1);
		}
		p.guest.Load(before);
		p.Hear();
		Piled(p, Gun(BARREL), 1, used ? 3 : 2);
	}
	p.other.game.Send(Protocol::EncodeLeaving());
	const auto by = std::chrono::steady_clock::now() + seconds{ 5 };
	while (!p.other.game.goodbye && std::chrono::steady_clock::now() < by) {
		p.Hear();
	}
	REQUIRE(p.other.game.goodbye);
	CHECK(p.other.game.goodbye->all);
	CHECK(p.other.game.stash.Of(Gun(BARREL)) == 1);
	CHECK(p.host.game.chest.Of(Gun(BARREL)) == 0);
}

TEST("storage gift intake: a taker's save from before the take, and one from after it, with the gift in the pile")
{
	Play       p;
	const auto id = p.Gives();
	const auto before = p.other.Saved();
	p.other.Take(id);
	p.Hear();
	const auto after = p.other.Saved();
	p.Ready();
	Piled(p, Gun(BARREL), 0, 1);
	for (int i = 0; i < 2; ++i) {
		p.other.Load(before);
		p.Hear();
		Piled(p, Gun(BARREL), 1, 1);
		p.other.Load(before);
		p.Hear();
		Piled(p, Gun(BARREL), 1, 1);
		p.other.Load(after);
		p.Hear();
		CHECK(p.other.game.carried.Of(Gun(BARREL)) == 1);
		Piled(p, Gun(BARREL), 0, 1);
	}
}

TEST("storage gift intake: another character of the giver's says nothing of a gift in the pile")
{
	Play p;
	p.guest.character = 7;
	p.guest.Record();
	p.Ready();
	p.Gives();
	auto another = p.guest.Saved();
	another.made.clear();
	another.character = 8;
	p.guest.Load(another);
	p.Hear();
	Piled(p, Gun(BARREL), 1, 1);
}

// ---- a gift that stays one -------------------------------------------------------------------------------------------------

TEST("storage gift intake: the log full, the table full, or a mod the host's game lacks: the gift stays, and anyone may take it")
{
	for (int reason = 0; reason < 3; ++reason) {
		TempSessionFile file;
		auto            options = Saved(file);
		auto            gun = Gun(BARREL);
		std::vector<std::string> hosts, guests;
		if (reason == 0) {
			options.maxWorldEntries = 1;
		} else if (reason == 1) {
			SessionFile::Snapshot full;
			full.sessionId = 77;
			full.identities = { { HOST_ID, 1 }, { FRIEND_ID, 2 }, { OTHER_ID, 3 } };
			full.nextId = 4;
			full.gear.push_back(Gun(STIMPAK));
			for (std::uint32_t i = 1; i < GearTable::MAX_ENTRIES; ++i) {
				full.gear.push_back(Gun(0x0002'0000 + i));
			}
			REQUIRE(SessionFile::Save(file.path, full));
		} else {
			gun.mods.push_back({ MOD_FORM, 0, 1 });
			hosts = { "Fallout4.esm" };
			guests = { "Fallout4.esm", "Mod.esp" };
		}
		Play p{ options, hosts, guests };
		p.Ready();
		if (reason == 0) {
			p.guest.game.Raw(LOOSE, BARREL, 1);  // the one change there is room for
		}
		const auto id = p.Gives(gun);
		const auto shown = [&](Side& a_side) { return a_side.lying.contains(id) ? 1 : 0; };
		CHECK((shown(p.guest) == 1 && shown(p.other) == 1));
		CHECK(p.f.LoggedCount("stays a gift") == 1);
		p.guest.Record();
		CHECK(p.f.LoggedCount("stays a gift") == 1);  // once
		CHECK(p.host.game.chest.Of(gun) == 0);
		p.other.Take(id);
		CHECK(p.other.game.carried.Of(gun) == 1);
		CHECK(p.guest.game.carried.Of(gun) == 0);
	}
}

TEST("storage gift intake: switched off, a gift lies in the chest as it always did")
{
	Play p{ Options(false) };
	p.host.game.Send(Protocol::Encode(Protocol::StorageListing{ CHEST, 0, { { STIMPAK, 1 } } }, MT::kReportStorage));
	const auto id = p.Gives();
	CHECK(p.Lying(Gun(BARREL)) == 1);
	p.other.Take(id);
	p.Hear();
	CHECK(p.Total(Gun(BARREL)) == 1);
	CHECK(p.other.game.carried.Of(Gun(BARREL)) == 1);
}

TEST("storage gift intake: a file with numbers and a gift in the pile, started without the pile, and with it again: every gun is there once")
{
	TempSessionFile file;
	States          states;
	{
		Play p{ Saved(file) };
		p.Ready();
		p.Gives();
		p.guest.game.Name({ Gun(SIGHT) });
		p.guest.game.stash.Add(Gun(SIGHT), 1);
		p.guest.game.Share();
		p.Hear();
		Piled(p, Gun(BARREL), 1, 1);
		Piled(p, Gun(SIGHT), 1, 1);
		states = p.Now();
	}
	auto off = Saved(file);
	off.storagePile = false;
	{
		Play p{ off, states };
		p.guest.game.carried.Add(Gun(BARREL), 1);
		p.guest.Give(GiftOf(Gun(BARREL), 12));  // another, while it is off
		p.Hear();
		CHECK(p.Lying(Gun(BARREL)) == 1);
		CHECK(p.Total(Gun(BARREL)) == 2);
		CHECK(p.Total(Gun(SIGHT)) == 1);
		states = p.Now();
	}
	CHECK(Marks(file.path) == 1u);
	Play p{ Saved(file), states };
	Piled(p, Gun(BARREL), 2, 2);
	CHECK(p.Total(Gun(SIGHT)) == 1);
	CHECK(p.Total(Gun(STIMPAK)) == 1);
}
