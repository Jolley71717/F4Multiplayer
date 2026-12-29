// The rules the host changes as the session runs (Protocol::LiveRules, HostAction::kSetRules): the host's game alone may, the
// server plays by them from there and tells every game, and the rules that need a new session stay as they were.

#include "ServerFixture.h"

#include "game/DownRules.h"
#include "game/HostRules.h"
#include "game/UiSettingsRows.h"

#include "SessionFile.h"

#include <fstream>
#include <limits>

namespace
{
	using namespace TestServer;
	using Protocol::HostAction;
	using Protocol::LiveRules;
	using Protocol::RadioState;

	constexpr std::uint64_t HOST_ID = 0x0000'A11C'E000'0001;
	constexpr std::uint64_t FRIEND_ID = 0x0000'B0B0'0000'0002;
	constexpr std::uint64_t OTHER_ID = 0x0000'C0C0'0000'0003;
	constexpr PeerId        HOST_PEER = 1;
	constexpr PeerId        FRIEND_PEER = 2;
	constexpr PeerId        OTHER_PEER = 3;

	Server::Options Hosted()
	{
		Server::Options options;
		options.hostIdentity = HOST_ID;
		options.maxPlayers = 4;
		options.seats = 8;
		return options;
	}

	std::uint32_t JoinHost(Fixture& a_f)
	{
		a_f.fake->SetLocal(HOST_PEER);
		return JoinAs(a_f, HOST_PEER, "Host", HOST_ID);
	}

	void Set(Fixture& a_f, PeerId a_peer, const LiveRules& a_rules)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::HostCommand{ .action = HostAction::kSetRules, .rules = a_rules }));
		Sync(a_f, a_peer);
	}

	std::vector<Protocol::SessionRulesChanged> Rules(const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		return Decoded(a_packets, MT::kSessionRules, [](auto a_data) { return Protocol::DecodeSessionRules(a_data); });
	}

	std::vector<RadioState> Radios(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kRadio, [](auto a_data) { return Protocol::DecodeRadioState(a_data); });
	}

	// Whether a shot of the player at a_from's reaches the one at a_to.
	bool Hurts(Fixture& a_f, PeerId a_from, PeerId a_to, std::uint32_t a_victim)
	{
		Received(a_f, a_to);
		a_f.fake->Deliver(a_from, Protocol::Encode(Protocol::PlayerHit{ a_victim, 10.0f, true, 0 }, MT::kPlayerHit));
		Sync(a_f, a_from);
		return Count(Received(a_f, a_to), MT::kPlayerDamaged) == 1;
	}

	// a_peer's game reports a wall it built.
	void Build(Fixture& a_f, PeerId a_peer, std::uint32_t a_ref)
	{
		Protocol::WorkshopItem item;
		item.refId = a_ref;
		item.base = 0x0001F2A1;
		item.workshop = 0x000250FE;
		item.position[0] = static_cast<float>(a_ref & 0xFFF);
		a_f.fake->Deliver(a_peer, Protocol::Encode(item, MT::kReportWorkshopItem));
		Sync(a_f, a_peer);
	}

	// The pieces the session file at a_path keeps, by their builder's reference IDs; empty with no file that can be read.
	std::set<std::uint32_t> KeptIn(const std::filesystem::path& a_path)
	{
		std::set<std::uint32_t> out;
		if (const auto saved = SessionFile::Load(a_path)) {
			for (const auto& item : saved->workshopItems) {
				out.insert(item.refId);
			}
		}
		return out;
	}

	// Returns once the server has gone through a whole tick since everything delivered so far. It writes the session file at
	// a tick's end, after it told the host's game where Bob is, so the second telling comes after the first tick's write.
	void Ticks(Fixture& a_f)
	{
		static std::uint32_t sequence = 0;
		for (int i = 0; i < 2; ++i) {
			Received(a_f, HOST_PEER);
			Protocol::PlayerState state;
			state.sequence = ++sequence;
			state.worldspace = 0x0000003C;
			a_f.fake->Deliver(FRIEND_PEER, Protocol::Encode(state));
			REQUIRE(a_f.fake->WaitFor(HOST_PEER, Type(MT::kPlayerStates)));
		}
	}

	// The host's game saves, and the server has had the time to write.
	void HostSaves(Fixture& a_f)
	{
		Sync(a_f, HOST_PEER);
		a_f.server.RequestSave();
		Ticks(a_f);
	}

	std::string Bytes(const std::filesystem::path& a_path)
	{
		std::ifstream in{ a_path, std::ios::binary };
		return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
	}

	// Both stand at the Commonwealth's origin: the server judges a hit by where the two are.
	void StandTogether(Fixture& a_f, std::initializer_list<PeerId> a_peers)
	{
		for (const auto peer : a_peers) {
			Protocol::PlayerState state;
			state.sequence = 1;
			state.worldspace = 0x0000003C;
			a_f.fake->Deliver(peer, Protocol::Encode(state));
			Sync(a_f, peer);
		}
	}
}

TEST("live rules: the messages come back as sent, and one cut short, too long or with no sense in it is refused")
{
	for (const bool on : { true, false }) {
		const Protocol::HostCommand command{ .action = HostAction::kSetRules, .rules = { { .maxRevives = 3, .npcLevel = Protocol::NpcLevelRule::kHighest }, on, !on, 0.5f, 6, !on } };
		const auto                  asked = Protocol::Encode(command);
		CHECK(Protocol::DecodeHostCommand(asked) == command);
		const auto told = Protocol::Encode(Protocol::SessionRulesChanged{ { .maxRevives = 3 }, on });
		const auto back = Protocol::DecodeSessionRules(told);
		REQUIRE(back);
		CHECK(back->friendlyFire == on);
		CHECK(back->rules.maxRevives == 3);
		CHECK(!Protocol::DecodeSessionRules(std::span{ told }.first(told.size() - 1)));
		CHECK(!Protocol::DecodeHostCommand(std::span{ asked }.first(asked.size() - 1)));
		auto longer = asked;
		longer.push_back(0);
		CHECK(!Protocol::DecodeHostCommand(longer));
	}
	Protocol::HostCommand bad{ .action = HostAction::kSetRules };
	bad.rules.maxPlayers = 0;
	CHECK(!Protocol::DecodeHostCommand(Protocol::Encode(bad)));
	bad.rules.maxPlayers = 4;
	bad.rules.groupVatsSpeed = std::numeric_limits<float>::quiet_NaN();
	CHECK(!Protocol::DecodeHostCommand(Protocol::Encode(bad)));
}

TEST("live rules: friendly fire switched as the session runs judges the next hit, and every game is told once")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	const auto bob = JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
	StandTogether(f, { HOST_PEER, FRIEND_PEER });
	CHECK(!Hurts(f, HOST_PEER, FRIEND_PEER, bob));

	for (const bool on : { true, false, true }) {
		Clear(f, { HOST_PEER, FRIEND_PEER });
		Set(f, HOST_PEER, { .friendlyFire = on });
		for (const auto peer : { HOST_PEER, FRIEND_PEER }) {
			const auto told = Rules(Received(f, peer));
			REQUIRE(told.size() == 1);
			CHECK(told[0].friendlyFire == on);
		}
		CHECK(Hurts(f, HOST_PEER, FRIEND_PEER, bob) == on);
		CHECK(Hurts(f, FRIEND_PEER, HOST_PEER, host) == on);

		// The same again changes nothing and tells nobody.
		Set(f, HOST_PEER, { .friendlyFire = on });
		CHECK(Rules(Received(f, FRIEND_PEER)).empty());
	}

	// Another rule changed another way leaves it on, and a later joiner's welcome has it.
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::SetBuilders{ Protocol::BuildRule::kHostOnly, {} }));
	Sync(f, HOST_PEER);
	const auto told = Rules(Received(f, FRIEND_PEER));
	REQUIRE(told.size() == 1);
	CHECK(told[0].friendlyFire);
	const auto welcome = f.Join(OTHER_PEER, Fixture::MakeHello("Carol", OTHER_ID));
	REQUIRE(welcome);
	CHECK(welcome->friendlyFire);
}

TEST("live rules: the rules for being down go to every game, and those that need a new session stay as they were")
{
	auto options = Hosted();
	options.rules.perPlayerLoot = true;
	options.rules.whoBuilds = Protocol::BuildRule::kHostOnly;
	Fixture f{ options };
	JoinHost(f);
	JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
	Clear(f, { HOST_PEER, FRIEND_PEER });

	LiveRules asked;
	asked.rules.maxRevives = 2;
	asked.rules.bleedOutSeconds = 9999;  // held to its limits
	asked.rules.perPlayerLoot = false;
	asked.rules.sharedStorage = !options.rules.sharedStorage;
	asked.rules.sharedWorkshop = !options.rules.sharedWorkshop;
	asked.rules.quests = Protocol::QuestRule::kStory;
	Set(f, HOST_PEER, asked);
	const auto told = Rules(Received(f, FRIEND_PEER));
	REQUIRE(told.size() == 1);
	auto expected = options.rules;
	expected.maxRevives = 2;
	expected.sharedStorage = asked.rules.sharedStorage;  // turned as the session runs
	expected.storageKept = true;                         // and kept from then on, on or off
	expected.bleedOutSeconds = Protocol::SessionRules::MAX_BLEED_OUT;
	CHECK(told[0].rules == expected);
	const auto welcome = f.Join(OTHER_PEER, Fixture::MakeHello("Carol", OTHER_ID));
	REQUIRE(welcome);
	CHECK(welcome->rules == expected);
}

TEST("live rules: only the host's game may change them")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
	StandTogether(f, { HOST_PEER, FRIEND_PEER });
	Clear(f, { HOST_PEER, FRIEND_PEER });
	Set(f, FRIEND_PEER, { .friendlyFire = true });
	CHECK(Rules(Received(f, HOST_PEER)).empty());
	CHECK(!Hurts(f, FRIEND_PEER, HOST_PEER, host));
	CHECK(f.Logged("is not the host"));

	// A dedicated server has no host's game.
	Fixture dedicated;
	JoinAs(dedicated, 1, "Alice", HOST_ID);
	JoinAs(dedicated, 2, "Bob", FRIEND_ID);
	Clear(dedicated, { 1, 2 });
	Set(dedicated, 1, { .friendlyFire = true });
	CHECK(Rules(Received(dedicated, 2)).empty());
}

TEST("live rules: group VATS slow motion turned on and off is told to every game at once")
{
	Fixture f{ Hosted() };
	JoinHost(f);
	JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
	Clear(f, { HOST_PEER, FRIEND_PEER });
	for (const float speed : { 0.5f, 0.0f }) {
		Set(f, HOST_PEER, { .groupVatsSpeed = speed });
		for (const auto peer : { HOST_PEER, FRIEND_PEER }) {
			const auto told = Decoded(Received(f, peer), MT::kTimeScales, [](auto a_data) { return Protocol::DecodeTimeScales(a_data); });
			REQUIRE(told.size() == 1);
			CHECK(told[0].groupSpeed == speed);
		}
	}
}

TEST("live rules: more players may join once the host says so, and fewer sends nobody away")
{
	auto options = Hosted();
	options.maxPlayers = 2;
	Fixture f{ options };
	JoinHost(f);
	JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
	const auto refused = [&](PeerId a_peer, const Protocol::Hello& a_hello) {
		f.fake->Connect(a_peer);
		f.fake->Deliver(a_peer, Protocol::Encode(a_hello));
		return f.fake->WaitFor(a_peer, Type(MT::kReject)).has_value();
	};
	CHECK(refused(OTHER_PEER, Fixture::MakeHello("Carol", OTHER_ID)));
	Set(f, HOST_PEER, { .maxPlayers = 3 });
	CHECK(f.Join(4, Fixture::MakeHello("Carol", OTHER_ID)));
	Set(f, HOST_PEER, { .maxPlayers = 2 });
	Sync(f, 4);
	CHECK(!f.fake->Disconnected(4));
	CHECK(refused(5, Fixture::MakeHello("Dave", 0x0000'DADA'0000'0004)));
}

TEST("live rules: the shared radio turned off silences friends' Pip-Boys, and turned on they play again")
{
	Fixture    f{ Hosted() };
	JoinHost(f);
	const auto bob = JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
	const auto tune = [&](float a_frequency) {
		const RadioState state{ .kind = RadioState::kPipBoy, .flags = RadioState::kOn, .frequency = a_frequency };
		f.fake->Deliver(FRIEND_PEER, Protocol::Encode(state, MT::kReportRadio));
		Sync(f, FRIEND_PEER);
	};
	tune(95.0f);
	CHECK(Radios(f, HOST_PEER).size() == 1);

	Set(f, HOST_PEER, { .sharedRadio = false });
	auto told = Radios(f, HOST_PEER);
	REQUIRE(told.size() == 1);
	CHECK(told[0].playerId == bob);
	CHECK((told[0].flags & RadioState::kOn) == 0);

	// Another station meanwhile is told to nobody, a joiner included, until it is on again.
	tune(97.0f);
	CHECK(Radios(f, HOST_PEER).empty());
	REQUIRE(f.Join(OTHER_PEER, Fixture::MakeHello("Carol", OTHER_ID)));
	CHECK(Radios(f, OTHER_PEER).empty());
	Set(f, HOST_PEER, { .sharedRadio = true });
	told = Radios(f, HOST_PEER);
	REQUIRE(told.size() == 1);
	CHECK(told[0].playerId == bob);
	CHECK(told[0].frequency == 97.0f);
	CHECK(Radios(f, FRIEND_PEER).empty());  // their own
}

TEST("live rules: each host's setting the menu says counts at once goes to the running session, and no other does")
{
	const auto live = [](const Config::Settings& a_settings) {
		auto out = HostRules::LiveFrom(a_settings);
		out.rules = Protocol::SessionRules{}.WithLive(out.rules);
		return out;
	};
	for (const auto& row : UiSettingsRows::ROWS) {
		const std::string_view key = row.key;
		if (!UiSettingsRows::IsHost(row.page) || key == "sWhoBuilds" || key == "bSharedAttacks") {
			continue;  // those two have ways of their own (Session::SendBuilders, SettlementAttacks)
		}
		bool moves = false;
		for (const auto& option : row.options) {
			for (const auto& other : row.options) {
				Config::Settings one;
				one.groupVatsSlowdown = key != "bGroupVatsSlowdown";  // its speed counts with it alone
				auto two = one;
				UiSettingsRows::ApplyValue(row, option.value, one);
				UiSettingsRows::ApplyValue(row, other.value, two);
				moves |= !(live(one) == live(two));
			}
		}
		if (moves != (row.applies == UiSettingsRows::Applies::kNow)) {
			Test::Fail(__FILE__, __LINE__, std::format("the setting '{}' {} the running session, but the menu says otherwise", key, moves ? "changes" : "doesn't change"));
		}
	}
}

TEST("live rules: revive turned off while a friend is down, they can still be helped up")
{
	using DownRules::MayHelp;
	using Phase = DownRules::Self::Phase;
	const auto        start = std::chrono::steady_clock::time_point{} + std::chrono::hours{ 1 };
	DownRules::Helper helper;
	helper.SetFriendDown(7, true);
	helper.SetRules({ .revive = false });  // the helper is up: the new rules count for them at once
	const std::vector<DownRules::Helper::Near> close{ { 7, 50.0f } };
	bool                                       helped = false;
	for (auto now = start; now < start + std::chrono::seconds{ 30 } && !helped; now += std::chrono::milliseconds{ 100 }) {
		helped = helper.Frame(MayHelp(true, Phase::kUp, false, false), close, now, false).helped == 7;
	}
	CHECK(helped);
	CHECK(!MayHelp(false, Phase::kUp, false, false));
	CHECK(!MayHelp(true, Phase::kDown, false, false));
	CHECK(!MayHelp(true, Phase::kUp, true, false));
	CHECK(!MayHelp(true, Phase::kUp, false, true));
}

TEST("live rules: a friend is told of changed rules, of the usual ones too, and of nothing when what they read is the same")
{
	const Protocol::SessionRules usual;
	Protocol::SessionRules       off;
	off.revive = false;
	const auto offText = HostRules::Summary(off);
	REQUIRE(!offText.empty());
	CHECK(HostRules::ChangeNotice("", off) == offText);
	CHECK(HostRules::ChangeNotice(offText, usual) == "Host's rules: the usual ones");
	CHECK(HostRules::ChangeNotice("", usual).empty());
	CHECK(HostRules::ChangeNotice(offText, off).empty());
}

TEST("live rules: keeping the session turned on saves all of it at once, turned off leaves the file as it was, and on again saves what came between")
{
	TempSessionFile file;
	auto            options = Hosted();
	options.sessionFile = file.path.string();
	options.saveSession = false;
	options.saveInterval = std::chrono::hours{ 1 };  // only what the switch or the host's game asks for is written
	{
		Fixture f{ options };
		JoinHost(f);
		JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
		Build(f, FRIEND_PEER, 0xFF000001);
		HostSaves(f);
		CHECK(!std::filesystem::exists(file.path));

		Set(f, HOST_PEER, { .saveSession = true });
		Ticks(f);
		CHECK((KeptIn(file.path) == std::set<std::uint32_t>{ 0xFF000001 }));  // built before the switch

		Set(f, HOST_PEER, { .saveSession = false });
		const auto before = Bytes(file.path);
		Build(f, FRIEND_PEER, 0xFF000002);
		HostSaves(f);
		CHECK(Bytes(file.path) == before);

		// One who joins after the switch gets all of it, kept or not.
		const auto carol = JoinAs(f, OTHER_PEER, "Carol", OTHER_ID);
		CHECK(carol != 0);

		Set(f, HOST_PEER, { .saveSession = true });
		Ticks(f);
		CHECK((KeptIn(file.path) == std::set<std::uint32_t>{ 0xFF000001, 0xFF000002 }));
		const auto saved = SessionFile::Load(file.path);
		REQUIRE(saved);
		CHECK(std::ranges::any_of(saved->identities, [&](const auto& a_entry) { return a_entry.second == carol; }));

		Set(f, HOST_PEER, { .saveSession = false });
		Build(f, FRIEND_PEER, 0xFF000003);
	}
	// Nor does the server write as it stops.
	CHECK((KeptIn(file.path) == std::set<std::uint32_t>{ 0xFF000001, 0xFF000002 }));
	CHECK(!std::filesystem::exists(file.path.string() + ".earlier"));  // it was this session's own file all along

	// The next time they host, it is carried on.
	options.saveSession = true;
	Fixture f{ options };
	JoinHost(f);
	JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
	CHECK(f.Logged("loaded the saved session"));
}

TEST("live rules: a friend can't turn off keeping the session")
{
	TempSessionFile file;
	auto            options = Hosted();
	options.sessionFile = file.path.string();
	options.saveInterval = std::chrono::hours{ 1 };
	Fixture f{ options };
	JoinHost(f);
	JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
	Set(f, FRIEND_PEER, { .saveSession = false });
	Build(f, FRIEND_PEER, 0xFF000001);
	HostSaves(f);
	CHECK((KeptIn(file.path) == std::set<std::uint32_t>{ 0xFF000001 }));
}

TEST("live rules: a session kept before one that began unsaved is not read, and is set aside whole before the new one is saved")
{
	TempSessionFile file;
	const auto      keep = [&](const std::filesystem::path& a_path, std::uint64_t a_session) {
		SessionFile::Snapshot old;
		old.contentHash = 1;
		old.sessionId = a_session;
		REQUIRE(SessionFile::Save(a_path, old));
	};
	keep(file.path, 70);
	keep(file.path, 71);  // the one before it is its backup now
	auto options = Hosted();
	options.sessionFile = file.path.string();
	options.saveSession = false;
	options.saveInterval = std::chrono::hours{ 1 };
	const auto idAt = [&](std::string_view a_suffix) {
		const auto saved = SessionFile::Load(file.path.string() + std::string{ a_suffix });
		return saved ? saved->sessionId : 0;
	};
	for (const auto* aside : { ".earlier", ".earlier2" }) {
		const auto was = idAt("");
		const auto wasBackup = idAt(".bak");
		Fixture    f{ options };
		JoinHost(f);
		JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
		CHECK(!f.Logged("loaded the saved session"));
		HostSaves(f);
		CHECK(idAt("") == was);
		Set(f, HOST_PEER, { .saveSession = true });
		Ticks(f);
		for (int saves = 0; saves < 3; ++saves) {
			HostSaves(f);
		}
		CHECK(idAt("") != was);
		CHECK(idAt("") != 0);
		CHECK(idAt(aside) == was);
		CHECK(idAt(std::string{ aside } + ".bak") == wasBackup);
		// Off and on again it is this session's own file, and moves nothing.
		Set(f, HOST_PEER, { .saveSession = false });
		Set(f, HOST_PEER, { .saveSession = true });
		Ticks(f);
		CHECK(idAt(aside) == was);
	}
	CHECK(idAt(".earlier") == 71);
	CHECK(!std::filesystem::exists(file.path.string() + ".earlier3"));
}

TEST("live rules: friends' earlier building turned on and off is told to every game and later joiners, and no piece goes with it, not in the saved session either")
{
	TempSessionFile file;
	auto            options = Hosted();
	options.sessionFile = file.path.string();
	{
		Fixture f{ options };
		JoinHost(f);
		JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
		Clear(f, { HOST_PEER, FRIEND_PEER });
		LiveRules asked;
		for (const bool on : { true, false, true, false }) {
			asked.rules.shareGuestBuilds = on;
			Set(f, HOST_PEER, asked);
			const auto told = Rules(Received(f, FRIEND_PEER));
			REQUIRE(told.size() == 1);
			CHECK(told[0].rules.shareGuestBuilds == on);
			if (on) {
				Build(f, FRIEND_PEER, 0xFF000001);  // his game reports what he built before
			}
		}
		const auto welcome = f.Join(OTHER_PEER, Fixture::MakeHello("Carol", OTHER_ID));
		REQUIRE(welcome);
		CHECK(!welcome->rules.shareGuestBuilds);
	}
	CHECK((KeptIn(file.path) == std::set<std::uint32_t>{ 0xFF000001 }));
}
