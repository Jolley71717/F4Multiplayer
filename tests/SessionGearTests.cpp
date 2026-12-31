// Session layout 62 (common/SessionFile.h): what the numbers of weapons and armor stand for, the gifts taken into the pile and who
// may use a container; and a server that goes on from such a file.

#include "SessionBack.h"
#include "SessionFile.h"
#include "StorageGearGame.h"

#include <cstring>
#include <filesystem>
#include <functional>
#include <random>
#include <span>

using namespace GearTest;

namespace
{
	constexpr std::uint32_t FIRST = GearTable::FIRST;
	constexpr std::uint32_t WATER = 0x0024'9F01;

	struct Folder
	{
		std::filesystem::path path = std::filesystem::temp_directory_path() / ("f4mp-gear-" + std::to_string(std::random_device{}()));

		Folder() { std::filesystem::create_directories(path); }
		~Folder()
		{
			std::error_code error;
			std::filesystem::remove_all(path, error);
		}
	};

	// Without a pile (layout 60 or older), or with one.
	SessionFile::Snapshot Before(bool a_pile = false)
	{
		SessionFile::Snapshot snapshot;
		snapshot.sessionId = 77;
		snapshot.nextId = 4;
		snapshot.identities = { { HOST_ID, 1 }, { FRIEND_ID, 2 } };
		snapshot.containerChanges = { { 0, 2, { CHEST, STIMPAK, 1 } }, { 1, 0, { CHEST, WATER, 3 } } };
		snapshot.storageOwners = { { CHEST, 1 } };
		if (a_pile) {
			snapshot.pileMarks = { { 1, Protocol::PileKind::kMerge, 2, 3 } };
			snapshot.pile = { { .container = CHEST, .item = WATER, .shares = { { 2, 3 } }, .in = 3 } };
			snapshot.pileRecords = { { .index = 1, .flags = Protocol::PileRecord::kUndone } };
		}
		return snapshot;
	}

	void AddGear(SessionFile::Snapshot& a_snapshot)
	{
		a_snapshot.gear = { Gun(BARREL), Gun(SIGHT) };
		a_snapshot.containerChanges.push_back({ 2, 2, { CHEST, FIRST + 1, 1 } });
	}

	void AddMarks(SessionFile::Snapshot& a_snapshot)
	{
		a_snapshot.giftMarks = { { 5, CHEST, STIMPAK, 0 }, { 9, CHEST, WATER, 1 } };
	}

	void AddAccess(SessionFile::Snapshot& a_snapshot)
	{
		a_snapshot.access = { { CHEST, HOST_ID, SessionFile::AccessMode::kChosen, { FRIEND_ID, OTHER_ID } }, { LOOSE, FRIEND_ID, SessionFile::AccessMode::kOwner, {} } };
	}

	SessionFile::Snapshot All()
	{
		auto snapshot = Before(true);
		AddGear(snapshot);
		AddMarks(snapshot);
		AddAccess(snapshot);
		return snapshot;
	}

	std::uint16_t LayoutIn(const std::vector<std::uint8_t>& a_bytes)
	{
		std::uint16_t layout = 0;
		std::memcpy(&layout, a_bytes.data() + 4, sizeof(layout));
		return layout;
	}

	// All() with one thing changed.
	bool Refused(const std::function<void(SessionFile::Snapshot&)>& a_damage)
	{
		auto snapshot = All();
		a_damage(snapshot);
		return !SessionFile::Decode(SessionFile::Encode(snapshot));
	}

	bool OlderReads(const std::filesystem::path& a_path)
	{
		const auto layout = SessionFile::LayoutOf(a_path);
		return layout != 0 && layout < SessionFile::GEAR;
	}
}

TEST("session gear: the table, the gifts' marks and who may use a container each round trip, alone and together, as layout 62")
{
	for (int parts = 1; parts < 8; ++parts) {
		for (const bool pile : { false, true }) {
			auto in = Before(pile);
			if ((parts & 1) != 0) {
				AddGear(in);
			}
			if ((parts & 2) != 0) {
				AddMarks(in);
			}
			if ((parts & 4) != 0) {
				AddAccess(in);
			}
			const auto bytes = SessionFile::Encode(in);
			CHECK(LayoutIn(bytes) == SessionFile::GEAR);
			const auto out = SessionFile::Decode(bytes);
			REQUIRE(out);
			CHECK(!out->Empty());
			CHECK(out->gear == in.gear);
			CHECK(out->giftMarks == in.giftMarks);
			CHECK(out->access == in.access);
			CHECK(out->containerChanges == in.containerChanges);
			CHECK((out->pile == in.pile && out->pileMarks == in.pileMarks && out->pileRecords == in.pileRecords));
			CHECK(SessionFile::Encode(*out) == bytes);
		}
	}
	// A table of the most there may be, in many packets.
	SessionFile::Snapshot full;
	full.sessionId = 77;
	for (std::uint32_t i = 0; i < GearTable::MAX_ENTRIES; ++i) {
		full.gear.push_back(Gun(0x0002'0000 + i));
	}
	const auto back = SessionFile::Decode(SessionFile::Encode(full));
	REQUIRE(back);
	CHECK(back->gear == full.gear);
}

TEST("session gear: a session with none of it is the file it was, with a pile or without, and nobody is kept from anything")
{
	for (const bool pile : { false, true }) {
		const auto bytes = SessionFile::Encode(Before(pile));
		CHECK((pile ? LayoutIn(bytes) == SessionFile::PILE : LayoutIn(bytes) < SessionFile::PILE));
		const auto out = SessionFile::Decode(bytes);
		REQUIRE(out);
		CHECK(!out->HasGear());
		CHECK(SessionFile::Encode(*out) == bytes);
	}
	CHECK(SessionFile::Readable(SessionFile::GEAR));
	CHECK(!SessionFile::Readable(SessionFile::FORMAT + 1));
	auto newer = SessionFile::Encode(All());
	const std::uint16_t next = SessionFile::FORMAT + 1;
	std::memcpy(newer.data() + 4, &next, sizeof(next));
	CHECK(!SessionFile::Decode(newer));
}

TEST("session gear: a file cut short, or with gear in one that says it is older, is damaged")
{
	auto bytes = SessionFile::Encode(All());
	for (std::size_t size = 0; size < bytes.size(); ++size) {
		CHECK(!SessionFile::Decode(std::span{ bytes }.first(size)));
	}
	// (Before the end packet, as an encoder would put it.)
	const auto table = Before(true);
	const auto mixedFrom = SessionFile::Encode(table);
	REQUIRE(SessionFile::Decode(mixedFrom));
	const auto numbers = Protocol::Encode(Protocol::GearNumbers{ { { FIRST, Gun(BARREL) } } });
	auto       mixed = mixedFrom;
	const auto length = static_cast<std::uint32_t>(numbers.size());
	std::vector<std::uint8_t> packet(sizeof(length));
	std::memcpy(packet.data(), &length, sizeof(length));
	packet.insert(packet.end(), numbers.begin(), numbers.end());
	const auto end = Protocol::Encode(std::vector<Protocol::PileRecord>{}).size() + sizeof(length);
	mixed.insert(mixed.end() - static_cast<std::ptrdiff_t>(end), packet.begin(), packet.end());
	CHECK(!SessionFile::Decode(mixed));
}

TEST("session gear: a damaged table, mark or setting is a damaged file")
{
	using SessionFile::Access;
	using SessionFile::AccessMode;
	using SessionFile::GiftMark;
	using SessionFile::Snapshot;
	CHECK(!Refused([](Snapshot&) {}));
	// The table: a class twice, one that is none, and one lost off its end that the log, the pile or a mark still has.
	CHECK(Refused([](Snapshot& a_s) { a_s.gear[1] = a_s.gear[0]; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.gear[1].base = 0; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.gear.pop_back(); }));
	CHECK(Refused([](Snapshot& a_s) { a_s.pile.push_back({ .container = CHEST, .item = FIRST + 2, .shares = { { 2, 1 } } }); }));
	CHECK(!Refused([](Snapshot& a_s) { a_s.giftMarks.push_back({ 10, CHEST, FIRST + 1, 2 }); }));
	CHECK(Refused([](Snapshot& a_s) { a_s.giftMarks.push_back({ 10, CHEST, FIRST + 2, 2 }); }));
	// Marks: no gift, one twice, no such change, a change of something else, a container of one game alone, nothing.
	CHECK(Refused([](Snapshot& a_s) { a_s.giftMarks[0].dropId = 0; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.giftMarks[1].dropId = 5; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.giftMarks[1].index = 3; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.giftMarks[1].index = 0; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.giftMarks[1].container = LOOSE; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.giftMarks[1].container = CRATE; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.giftMarks[1].item = 0; }));
	// ... whose change came to nothing with others and left the log is still one.
	CHECK(!Refused([](Snapshot& a_s) { a_s.containerChanges[0] = Protocol::Blank(0); }));
	CHECK(Refused([](Snapshot& a_s) {
		a_s.containerChanges[0] = Protocol::Blank(0);
		a_s.giftMarks[0].item = 0xFF00'0000 + 0x10'0000;
	}));
	// Settings: a container of one game alone, twice, nobody's, a mode there isn't, and those chosen.
	CHECK(Refused([](Snapshot& a_s) { a_s.access[1].container = CRATE; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.access[1].container = CHEST; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.access[1].owner = 0; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.access[1].mode = AccessMode{ 0 }; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.access[1].mode = AccessMode{ 3 }; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.access[1].chosen = { OTHER_ID }; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.access[0].chosen = { 0 }; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.access[0].chosen = { OTHER_ID, OTHER_ID }; }));
	CHECK(Refused([](Snapshot& a_s) { a_s.access[0].chosen = { HOST_ID }; }));
	CHECK(!Refused([](Snapshot& a_s) { a_s.access[0].chosen.clear(); }));

	// As many as there may be, and one more.
	for (const std::size_t more : { 0u, 1u }) {
		CHECK(Refused([&](Snapshot& a_s) {
			a_s.giftMarks.clear();
			for (std::uint32_t i = 0; i < SessionFile::MAX_GIFT_MARKS + more; ++i) {
				a_s.giftMarks.push_back(GiftMark{ i + 1, CHEST, STIMPAK, 0 });
			}
		}) == (more != 0));
		CHECK(Refused([&](Snapshot& a_s) {
			a_s.access.clear();
			for (std::uint32_t i = 0; i < SessionFile::MAX_ACCESS + more; ++i) {
				a_s.access.push_back(Access{ CHEST + i, HOST_ID, AccessMode::kOwner, {} });
			}
		}) == (more != 0));
		CHECK(Refused([&](Snapshot& a_s) {
			a_s.access[0].chosen.clear();
			for (std::uint64_t i = 0; i < SessionFile::MAX_ACCESS_CHOSEN + more; ++i) {
				a_s.access[0].chosen.push_back(i + 1);
			}
		}) == (more != 0));
	}
}

TEST("session gear: in a file without a table what looks like one of its numbers is left out, wherever it is, and the places in the log stay")
{
	auto in = Before(true);
	in.containerChanges.push_back({ 2, 2, { CHEST, FIRST, 2 } });
	in.containerChanges.push_back({ 3, 2, { CHEST, STIMPAK, 1 } });
	in.pileMarks.push_back({ 2, Protocol::PileKind::kMerge, 2, 2 });
	in.pile.push_back({ .container = CHEST, .item = FIRST, .shares = { { 2, 2 } }, .in = 2 });
	in.pileRecords.push_back({ .index = 2, .flags = Protocol::PileRecord::kUndone });
	in.storageReversals = { { 0, 2, 1 }, { 2, 2, 1 } };
	in.builtContents = { { 2, CRATE, 0, true, 0, { { FIRST, 1 }, { STIMPAK, 4 } } } };
	const auto out = SessionFile::Decode(SessionFile::Encode(in));
	REQUIRE(out);
	REQUIRE(out->containerChanges.size() == 4u);
	CHECK(out->containerChanges[2] == Protocol::Blank(2));
	CHECK(out->containerChanges[3] == in.containerChanges[3]);
	CHECK((out->pileMarks == Before(true).pileMarks && out->pile == Before(true).pile && out->pileRecords == Before(true).pileRecords));
	CHECK((out->storageReversals == std::vector<Protocol::StorageReversal>{ { 0, 2, 1 } }));
	REQUIRE(out->builtContents.size() == 1u);
	CHECK((out->builtContents[0].items == std::vector<Protocol::StorageStack>{ { STIMPAK, 4 } }));

	// With a table they are its guns.
	const auto kept = SessionFile::Decode(SessionFile::Encode(All()));
	REQUIRE(kept);
	CHECK(kept->containerChanges == All().containerChanges);
}

TEST("session gear: the session from before is kept aside once, and no older version finds a file it opens")
{
	for (const bool pile : { false, true }) {
		Folder                   folder;
		const auto               path = folder.path / "session.f4mp";
		std::vector<std::string> told;
		const auto               log = [&](const std::string& a_line) { told.push_back(a_line); };
		REQUIRE(SessionFile::Save(path, Before(pile), log));
		REQUIRE(SessionFile::Save(path, Before(pile), log));
		told.clear();
		for (int i = 0; i < 2; ++i) {
			REQUIRE(SessionFile::Save(path, All(), log));
			CHECK((SessionFile::Load(path) && !OlderReads(path)));
			CHECK((SessionFile::Load(SessionFile::BackupOf(path)) && !OlderReads(SessionFile::BackupOf(path))));
			const auto kept = SessionFile::Load(SessionFile::BeforeGearOf(path));
			REQUIRE(kept);
			CHECK((!kept->HasGear() && kept->HasPile() == pile));
			CHECK(!std::filesystem::exists(SessionFile::BeforePileOf(path)));
			REQUIRE(told.size() == 1u);
			CHECK(told[0].find("session.f4mp.before-gear") != std::string::npos);
		}
	}
}

TEST("session gear: going back to a save keeps the numbers, the gifts' marks and who may use what as they are now")
{
	const auto copy = Before();
	auto       now = Before();
	AddGear(now);
	AddMarks(now);
	AddAccess(now);
	std::string why;
	const auto  merged = SessionBack::Merge(copy, now, HOST_ID, [] { return std::uint64_t{ 1 }; }, why);
	REQUIRE(merged);
	CHECK(merged->session.gear == now.gear);
	CHECK(merged->session.giftMarks == now.giftMarks);
	CHECK(merged->session.access == now.access);
	CHECK(SessionFile::Decode(SessionFile::Encode(merged->session)));
}

// ---- a server that goes on from a file ------------------------------------------------------------------------------------

namespace
{
	// The players' games as they are, at a server started again on the same file. a_from: a run before.
	struct Again
	{
		Fixture f;
		Game    host{ f, HOST_PEER, HOST_ID };
		Game    guest{ f, FRIEND_PEER, FRIEND_ID };

		Again(Server::Options a_options, std::uint64_t a_session, const Game::Save& a_host, const Game::Save& a_guest) :
			f(std::move(a_options))
		{
			f.fake->SetLocal(HOST_PEER);
			for (auto [game, save] : { std::pair{ &host, &a_host }, std::pair{ &guest, &a_guest } }) {
				game->session = a_session;
				game->Restore(*save);
				game->Join({}, save->next);
				CHECK(game->session == a_session);
			}
			Hear();
			host.List();
			guest.SettleUp();
			Hear();
		}

		void Hear()
		{
			for (int i = 0; i < 2; ++i) {
				host.Hear();
				guest.Hear();
			}
			CHECK(host.unknown + guest.unknown == 0u);
		}

		[[nodiscard]] std::int32_t Total(const GearEntry& a_gun) const
		{
			return host.chest.Of(a_gun) + host.carried.Of(a_gun) + host.stash.Of(a_gun) + guest.carried.Of(a_gun) + guest.stash.Of(a_gun);
		}
	};
}

TEST("session gear: a session saved with gear on goes on with every gun there once, by the number it had, and with it off none is lost")
{
	TempSessionFile file;
	auto            on = Options();
	on.sessionFile = file.path.string();
	auto off = Options(false);
	off.sessionFile = file.path.string();

	std::uint64_t                      session = 0;
	Game::Save                         host, guest;
	std::map<std::uint32_t, GearEntry> known;
	{
		Worlds w{ on };
		w.host.chest.Add(Gun(BARREL), 2);
		w.guest.carried.Add(Gun(SIGHT), 1);
		w.host.List();
		w.guest.Name({ Gun(SIGHT), Gun(BARREL) });  // (another order than the session's)
		w.guest.View();
		w.guest.Move(Gun(SIGHT), 1);
		w.guest.Move(Gun(BARREL), -1);
		w.Hear();
		CHECK(w.host.chest.Of(Gun(SIGHT)) == 1);
		CHECK(w.host.chest.Of(Gun(BARREL)) == 1);
		CHECK(w.guest.refused.empty());
		session = w.host.session;
		host = w.host.Saved();
		guest = w.guest.Saved();
		known = w.guest.known;
	}
	REQUIRE(known.size() == 2u);
	for (const auto& options : { on, on, off }) {
		const auto saved = SessionFile::Load(file.path);
		REQUIRE(saved);
		CHECK((saved->gear == std::vector<GearEntry>{ Gun(BARREL), Gun(SIGHT) }));

		std::ranges::reverse(host.chest.held);  // named in another order than the table has them
		Again w{ options, session, host, guest };
		w.guest.Name({ Gun(SIGHT), Gun(BARREL) });
		w.guest.View();
		w.Hear();
		if (!options.rules.storageGear) {
			CHECK(w.Total(Gun(BARREL)) == 2);
			CHECK(w.Total(Gun(SIGHT)) == 1);
			continue;  // (what a friend is shown then, and gets back: StorageGearPlayTests, "gear switch")
		}
		CHECK(w.guest.known == known);  // told anew, and the same guns
		w.guest.Move(Gun(BARREL), 1);
		w.guest.Move(Gun(SIGHT), -1);
		w.Hear();
		CHECK(w.guest.refused.empty());
		CHECK(w.host.chest.Of(Gun(BARREL)) == 2);
		CHECK(w.host.chest.Of(Gun(SIGHT)) == 0);
		w.guest.Move(Gun(SIGHT), 1);
		w.guest.Move(Gun(BARREL), -1);
		w.Hear();
		CHECK(w.guest.refused.empty());
		CHECK(w.Total(Gun(BARREL)) == 2);
		CHECK(w.Total(Gun(SIGHT)) == 1);
		CHECK((w.host.chest.Of(Gun(SIGHT)) == 1 && w.guest.carried.Of(Gun(BARREL)) == 1));
		host = w.host.Saved();
		guest = w.guest.Saved();
	}
}

TEST("session gear: what one game made at runtime, logged while gear was off, is no gun once it is on")
{
	TempSessionFile file;
	auto            off = Options(false);
	off.sessionFile = file.path.string();
	auto on = Options();
	on.sessionFile = file.path.string();
	{
		Worlds w{ off };
		w.guest.Raw(LOOSE, FIRST, 3);
		w.guest.Raw(LOOSE, STIMPAK, 1);
	}
	const auto bytes = SessionBack::detail::ReadBytes(file.path, 1u << 20);
	CHECK(LayoutIn(bytes) < SessionFile::GEAR);
	{
		Worlds w{ on };  // new worlds: they are told the whole log
		w.host.chest.Add(Gun(BARREL), 1);
		w.host.List();
		w.guest.View();
		w.Hear();
		CHECK((w.guest.known == std::map<std::uint32_t, GearEntry>{ { FIRST, Gun(BARREL) } }));
		CHECK(std::ranges::none_of(w.guest.changes, [](const IndexedContainerChange& a_change) { return a_change.change.item == FIRST; }));
		CHECK(std::ranges::any_of(w.guest.changes, [](const IndexedContainerChange& a_change) { return a_change.index == 1 && a_change.change.item == STIMPAK; }));
	}
	const auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	CHECK(saved->gear.size() == 1u);
	REQUIRE(saved->containerChanges.size() >= 2u);
	CHECK(saved->containerChanges[0] == Protocol::Blank(0));
}

TEST("session gear: a server keeps the gifts' marks and who may use what for the next one")
{
	TempSessionFile file;
	auto            in = Before();
	AddMarks(in);
	AddAccess(in);
	for (const auto& mark : in.giftMarks) {
		Protocol::DroppedItem gift;
		gift.dropId = mark.dropId;
		gift.ownerId = 2;
		gift.nonce = mark.dropId;
		gift.base = mark.item;
		gift.count = 1;
		gift.holder = mark.container;
		gift.worldspace = 0x3C;
		in.drops.push_back(gift);
	}
	REQUIRE(SessionFile::Save(file.path, in));
	auto options = Options(false);
	options.sessionFile = file.path.string();
	{
		Worlds w{ options };
		w.guest.Raw(LOOSE, STIMPAK, 1);  // something new to save
		w.Hear();
	}
	const auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	CHECK(saved->containerChanges.size() == 3u);
	CHECK(saved->giftMarks == in.giftMarks);
	CHECK(saved->drops == in.drops);
	CHECK(saved->access == in.access);
}
