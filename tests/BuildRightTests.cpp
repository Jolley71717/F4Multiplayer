// Who may build at the host's settlements (Protocol::BuildRule, SetBuilders, BuildRight): the host's game sets the rule and
// chooses friends, the server keeps them by identity, tells each player whether they may, and refuses the rest.

#include "ServerFixture.h"

#include "SessionFile.h"

#include <cstring>

namespace
{
	using namespace TestServer;
	using Protocol::BuildRight;
	using Protocol::BuildRule;
	using Protocol::SetBuilders;
	using Protocol::WorkshopAnswer;
	using Protocol::WorkshopRequest;
	namespace Op = Protocol::WorkshopRequestOp;

	constexpr std::uint64_t HOST_ID = 0x0000'A11C'E000'0001;
	constexpr std::uint64_t FRIEND_ID = 0x0000'B0B0'0000'0002;
	constexpr std::uint64_t OTHER_ID = 0x0000'C0C0'0000'0003;
	constexpr PeerId        HOST_PEER = 1;
	constexpr PeerId        FRIEND_PEER = 2;
	constexpr PeerId        OTHER_PEER = 3;
	constexpr std::uint32_t BENCH = 0x0002'50FE;
	constexpr std::uint32_t LAMP = 0x0005'60DF;
	constexpr std::uint32_t PIECE = 0xFF00'0123;
	constexpr std::uint32_t SETTLER = 0x0001'D162;
	constexpr std::uint32_t PLACE = 0x0001'F222;

	Server::Options Hosted(BuildRule a_rule = BuildRule::kEveryone)
	{
		Server::Options options;
		options.hostIdentity = HOST_ID;
		options.rules.whoBuilds = a_rule;
		return options;
	}

	std::uint32_t JoinHost(Fixture& a_f)
	{
		a_f.fake->SetLocal(HOST_PEER);
		return JoinAs(a_f, HOST_PEER, "Host", HOST_ID);
	}

	std::vector<BuildRight> Rights(const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		return Decoded(a_packets, MT::kBuildRight, [](auto a_data) { return Protocol::DecodeBuildRight(a_data); });
	}

	void Set(Fixture& a_f, PeerId a_peer, BuildRule a_rule, std::vector<SetBuilders::Change> a_changes = {})
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(SetBuilders{ a_rule, std::move(a_changes) }));
		Sync(a_f, a_peer);
	}

	WorkshopRequest Request(std::uint8_t a_op, std::uint32_t a_seq)
	{
		WorkshopRequest request;
		request.seq = a_seq;
		request.op = a_op;
		request.workshop = BENCH;
		if (a_op == Op::kBuild) {
			request.base = LAMP;
		} else if (a_op == Op::kWire) {
			request.wireFrom = PIECE;
			request.wireTo = PIECE + 1;
		} else if (Op::IsTransfer(a_op)) {
			request.target = PLACE;
			request.settler = SETTLER;
		} else {
			request.target = PIECE;
			request.settler = a_op == Op::kAssign ? SETTLER : 0;
		}
		return request;
	}

	// a_peer asks for a_op. Whether the host's game was asked; if not, the server refused it as not allowed.
	bool Asks(Fixture& a_f, PeerId a_peer, std::uint8_t a_op = Op::kBuild)
	{
		static std::uint32_t seq = 100;
		const auto           request = Request(a_op, ++seq);
		REQUIRE(Protocol::DecodeWorkshopRequest(Protocol::Encode(request, MT::kReportWorkshopRequest)));  // a request the server reads
		Clear(a_f, { HOST_PEER, a_peer });
		a_f.fake->Deliver(a_peer, Protocol::Encode(request, MT::kReportWorkshopRequest));
		const auto answers = Decoded(Received(a_f, a_peer), MT::kWorkshopAnswer, [](auto a_data) { return Protocol::DecodeWorkshopAnswer(a_data); });
		const auto asked = Count(Received(a_f, HOST_PEER), MT::kWorkshopRequest);
		CHECK(asked + answers.size() == 1);
		for (const auto& answer : answers) {
			CHECK(answer.why == WorkshopAnswer::Why::kNotAllowed);
			CHECK(answer.seq == request.seq);
			CHECK(answer.op == a_op);
			CHECK(answer.playerId == 0);  // the server's own answer
		}
		return asked == 1;
	}
}

TEST("build right: the messages come back as sent, and a bad one is refused")
{
	const SetBuilders set{ BuildRule::kChosen, { { 2, true }, { 3, false } } };
	CHECK(Protocol::DecodeSetBuilders(Protocol::Encode(set)) == set);
	CHECK((Protocol::DecodeSetBuilders(Protocol::Encode(SetBuilders{ BuildRule::kHostOnly, {} })) == SetBuilders{ BuildRule::kHostOnly, {} }));
	const BuildRight right{ 2, false, true };
	CHECK(Protocol::DecodeBuildRight(Protocol::Encode(right)) == right);

	auto bytes = Protocol::Encode(set);
	bytes[1] = Protocol::BUILD_RULES;
	CHECK(!Protocol::DecodeSetBuilders(bytes));
	bytes = Protocol::Encode(set);
	bytes[2] = 3;  // more than follow
	CHECK(!Protocol::DecodeSetBuilders(bytes));
	bytes[2] = 1;  // fewer
	CHECK(!Protocol::DecodeSetBuilders(bytes));
	CHECK(!Protocol::DecodeSetBuilders(Protocol::Encode(SetBuilders{ BuildRule::kChosen, { { 0, true } } })));
	CHECK(!Protocol::DecodeBuildRight(Protocol::Encode(BuildRight{ 0, true, true })));

	// The most there may be, and no more than that written.
	const SetBuilders most{ BuildRule::kChosen, std::vector<SetBuilders::Change>(SetBuilders::MAX_CHANGES, { 2, true }) };
	CHECK(Protocol::DecodeSetBuilders(Protocol::Encode(most)) == most);
	const SetBuilders past{ BuildRule::kChosen, std::vector<SetBuilders::Change>(SetBuilders::MAX_CHANGES + 1, { 2, true }) };
	CHECK(Protocol::DecodeSetBuilders(Protocol::Encode(past)) == most);
}

TEST("build right: everyone builds unless the host says otherwise, the chosen friends alone, or nobody but the host, whatever is asked")
{
	for (const auto rule : { BuildRule::kEveryone, BuildRule::kChosen, BuildRule::kHostOnly }) {
		Fixture    f{ Hosted(rule) };
		const auto host = JoinHost(f);
		const auto bob = JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
		const auto carol = JoinAs(f, OTHER_PEER, "Carol", OTHER_ID);
		Set(f, HOST_PEER, rule, { { bob, true } });
		const bool everyone = rule == BuildRule::kEveryone;
		for (std::uint8_t op = 0; op <= Op::LAST; ++op) {
			CHECK(Asks(f, FRIEND_PEER, op) == (rule != BuildRule::kHostOnly));
			CHECK(Asks(f, OTHER_PEER, op) == everyone);
		}

		// Someone who comes in then is told of themselves, and the host's game of them. The host always may.
		Clear(f, { HOST_PEER });
		const auto dave = JoinAs(f, 4, "Dave", 0x0000'DADA'0000'0004);
		CHECK((Rights(Received(f, 4)) == std::vector{ BuildRight{ dave, everyone, false } }));
		CHECK((Rights(Received(f, HOST_PEER)) == std::vector{ BuildRight{ dave, everyone, false } }));
		CHECK(host != bob && bob != carol);
	}
}

TEST("build right: the host's game sets the rule as the session runs, and every game is told of the rule and of its own right")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	const auto bob = JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
	const auto carol = JoinAs(f, OTHER_PEER, "Carol", OTHER_ID);
	Clear(f, { HOST_PEER, FRIEND_PEER, OTHER_PEER });

	Set(f, HOST_PEER, BuildRule::kChosen, { { bob, true } });
	const auto toBob = Received(f, FRIEND_PEER);
	CHECK((Rights(toBob) == std::vector{ BuildRight{ bob, true, true } }));
	const auto rules = Decoded(toBob, MT::kSessionRules, [](auto a_data) { return Protocol::DecodeSessionRules(a_data); });
	REQUIRE(rules.size() == 1);
	CHECK(rules[0].rules.whoBuilds == BuildRule::kChosen);
	CHECK(rules[0].rules.sharedWorkshopEdit);  // the other rules as they were
	CHECK((Rights(Received(f, OTHER_PEER)) == std::vector{ BuildRight{ carol, false, false } }));
	auto toHost = Rights(Received(f, HOST_PEER));  // of everyone, for its menu
	std::ranges::sort(toHost, {}, &BuildRight::playerId);
	auto all = std::vector{ BuildRight{ host, true, false }, BuildRight{ bob, true, true }, BuildRight{ carol, false, false } };
	std::ranges::sort(all, {}, &BuildRight::playerId);
	CHECK(toHost == all);

	// The same again changes nothing and tells nobody.
	Set(f, HOST_PEER, BuildRule::kChosen, { { bob, true } });
	CHECK(Rights(Received(f, FRIEND_PEER)).empty());

	// A later joiner's welcome carries the rule. A player nobody knows, or the host, can't be chosen, and the rest still is.
	Set(f, HOST_PEER, BuildRule::kChosen, { { 999, true }, { host, true }, { carol, true } });
	CHECK((Rights(Received(f, OTHER_PEER)) == std::vector{ BuildRight{ carol, true, true } }));
	const auto welcome = f.Join(4, Fixture::MakeHello("Dave", 0x0000'DADA'0000'0004));
	REQUIRE(welcome);
	CHECK(welcome->rules.whoBuilds == BuildRule::kChosen);
}

TEST("build right: a right taken away in the middle holds from the next thing asked, and the list outlives a change of rule")
{
	Fixture f{ Hosted(BuildRule::kChosen) };
	JoinHost(f);
	const auto bob = JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
	CHECK(!Asks(f, FRIEND_PEER));
	Set(f, HOST_PEER, BuildRule::kChosen, { { bob, true } });
	CHECK(Asks(f, FRIEND_PEER));
	Set(f, HOST_PEER, BuildRule::kChosen, { { bob, false } });
	CHECK((Rights(Received(f, FRIEND_PEER)).back() == BuildRight{ bob, false, false }));
	CHECK(!Asks(f, FRIEND_PEER));

	Set(f, HOST_PEER, BuildRule::kChosen, { { bob, true } });
	Set(f, HOST_PEER, BuildRule::kHostOnly);
	CHECK((Rights(Received(f, FRIEND_PEER)).back() == BuildRight{ bob, false, true }));
	CHECK(!Asks(f, FRIEND_PEER));
	Set(f, HOST_PEER, BuildRule::kChosen);
	CHECK(Asks(f, FRIEND_PEER));
}

TEST("build right: a friend's game can't set the rule or the list")
{
	Fixture f{ Hosted(BuildRule::kChosen) };
	JoinHost(f);
	const auto bob = JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
	Clear(f, { HOST_PEER, FRIEND_PEER });
	Set(f, FRIEND_PEER, BuildRule::kEveryone, { { bob, true } });
	CHECK(f.LoggedSoon("is not the host"));
	CHECK(Rights(Received(f, FRIEND_PEER)).empty());
	CHECK(Count(Received(f, HOST_PEER), MT::kSessionRules) == 0);
	CHECK(!Asks(f, FRIEND_PEER));

	// Nor anyone's where nobody hosts.
	Fixture dedicated;
	JoinAs(dedicated, FRIEND_PEER, "Bob", FRIEND_ID);
	Clear(dedicated, { FRIEND_PEER });
	Set(dedicated, FRIEND_PEER, BuildRule::kHostOnly);
	CHECK(dedicated.LoggedSoon("is not the host"));
	CHECK(Count(Received(dedicated, FRIEND_PEER), MT::kSessionRules) == 0);
}

TEST("build right: a chosen friend who leaves and comes back may still build, one the host changes while they are away too, and one with no identity is never chosen")
{
	Fixture f{ Hosted(BuildRule::kChosen) };
	JoinHost(f);
	const auto bob = JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
	Set(f, HOST_PEER, BuildRule::kChosen, { { bob, true } });
	f.fake->Drop(FRIEND_PEER);
	Sync(f, HOST_PEER);

	// By identity, on another connection; whoever else comes in meanwhile has no part of it.
	JoinAs(f, OTHER_PEER, "Carol", OTHER_ID);
	CHECK(!Asks(f, OTHER_PEER));
	CHECK(JoinAs(f, 4, "Bob", FRIEND_ID) == bob);
	CHECK((Rights(Received(f, 4)) == std::vector{ BuildRight{ bob, true, true } }));
	CHECK(Asks(f, 4));

	f.fake->Drop(4);
	Sync(f, HOST_PEER);
	Set(f, HOST_PEER, BuildRule::kChosen, { { bob, false } });
	CHECK(JoinAs(f, 5, "Bob", FRIEND_ID) == bob);
	CHECK(!Asks(f, 5));

	const auto nobody = JoinAs(f, 6, "Nobody");
	Set(f, HOST_PEER, BuildRule::kChosen, { { nobody, true } });
	CHECK(!Asks(f, 6));
}

TEST("build right: the chosen friends are there after the server restarts")
{
	TempSessionFile file;
	auto            options = Hosted(BuildRule::kChosen);
	options.sessionFile = file.path.string();
	std::uint32_t bob = 0;
	{
		Fixture f{ options };
		JoinHost(f);
		bob = JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID);
		JoinAs(f, OTHER_PEER, "Carol", OTHER_ID);
		Set(f, HOST_PEER, BuildRule::kChosen, { { bob, true } });
	}
	Fixture f{ options };
	JoinHost(f);
	CHECK(JoinAs(f, FRIEND_PEER, "Bob", FRIEND_ID) == bob);
	JoinAs(f, OTHER_PEER, "Carol", OTHER_ID);
	CHECK(Asks(f, FRIEND_PEER));
	CHECK(!Asks(f, OTHER_PEER));
}

TEST("session file: the friends chosen to build take layout 56, a session with none is written as before, and an older file has none")
{
	SessionFile::Snapshot s;
	s.contentHash = 0x1234;
	s.sessionId = 9;
	s.nextId = 3;
	s.identities = { { HOST_ID, 1 }, { FRIEND_ID, 2 } };
	s.deadActors = { 0x0001'D41F };
	const auto layoutOf = [](const std::vector<std::uint8_t>& a_bytes) {
		std::uint16_t layout = 0;
		std::memcpy(&layout, a_bytes.data() + 4, sizeof(layout));
		return layout;
	};

	// No friend chosen: an older layout, with accounts bound or not, which reads as one with none.
	CHECK(layoutOf(SessionFile::Encode(s)) < SessionFile::BOUND_ACCOUNTS);
	auto bound = s;
	bound.accountSalt = 0x5A17;
	bound.accounts = { { FRIEND_ID, 0x77 } };
	CHECK(layoutOf(SessionFile::Encode(bound)) == SessionFile::BOUND_ACCOUNTS);
	const auto old = SessionFile::Decode(SessionFile::Encode(bound));
	REQUIRE(old);
	CHECK(old->builders.empty());

	// Chosen ones come back, with accounts and without, and the rest of the file with them.
	for (auto snapshot : { s, bound }) {
		snapshot.builders = { FRIEND_ID, OTHER_ID };
		const auto bytes = SessionFile::Encode(snapshot);
		CHECK(layoutOf(bytes) == SessionFile::BUILDERS);
		const auto out = SessionFile::Decode(bytes);
		REQUIRE(out);
		CHECK(out->builders == snapshot.builders);
		CHECK(out->accounts == snapshot.accounts);
		CHECK(out->identities == s.identities);
		CHECK(out->deadActors == s.deadActors);

		// An identity of 0, or a count past the file's end, is a damaged file's.
		const std::size_t at = 4 + 2 + 4 + 8 + 4 + 2 + s.identities.size() * 12 + 4 + 4 + 4 + 8 + 4 + snapshot.accounts.size() * 16;
		std::uint32_t     count = 0;
		std::memcpy(&count, bytes.data() + at, sizeof(count));
		REQUIRE(count == 2);
		auto damaged = bytes;
		std::fill_n(damaged.begin() + at + 4, 8, std::uint8_t{ 0 });
		CHECK(!SessionFile::Decode(damaged));
		damaged = bytes;
		std::fill_n(damaged.begin() + at, 4, std::uint8_t{ 0xFF });
		CHECK(!SessionFile::Decode(damaged));
	}
}
