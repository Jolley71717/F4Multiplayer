#include "Test.h"

#include "Protocol.h"
#include "ProtocolSamples.h"
#include "SourceTree.h"
#include "WelcomeGate.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <random>
#include <regex>
#include <span>
#include <string>
#include <vector>

// Tests for the wire format in common/Protocol.h: every message round trips, truncated or padded
// packets are rejected, the documented validation rules hold, and random input never crashes.

namespace
{
	using namespace ProtocolSamples;

	constexpr float NaN = std::numeric_limits<float>::quiet_NaN();
	constexpr float Inf = std::numeric_limits<float>::infinity();

	Bytes WithTrailingByte(Bytes a_packet)
	{
		a_packet.push_back(0);
		return a_packet;
	}

	std::string Text(std::size_t a_length, char a_fill = 'x')
	{
		return std::string(a_length, a_fill);
	}
}

// ---- framing -------------------------------------------------------------------

TEST("protocol: every sample packet decodes")
{
	for (const auto& sample : Samples()) {
		if (!sample.decode(sample.packet)) {
			Test::Fail(__FILE__, __LINE__, sample.name + " did not decode");
		}
	}
}

TEST("protocol: every message type has a sample packet")
{
	const auto samples = Samples();
	int        types = 0;
	for (int number = 0; number <= 0xFFFF; ++number) {
		if (!IsMessageType(static_cast<std::uint16_t>(number))) {
			continue;
		}
		++types;
		const auto has = std::ranges::any_of(samples, [&](const Sample& a_s) { return TypeNumber(a_s.packet) == number; });
		if (!has) {
			Test::Fail(__FILE__, __LINE__, std::format("message type {} has no entry in Samples()", number));
		}
	}
	for (const auto& sample : samples) {
		if (!IsMessageType(TypeNumber(sample.packet))) {
			Test::Fail(__FILE__, __LINE__, sample.name + ": its type is not a message type");
		}
	}
	CHECK(types > 0);
}

TEST("protocol: PeekType reads the type of every message, one byte up to 254 and three from 256")
{
	CHECK(!PeekType({}));
	for (const auto& sample : Samples()) {
		const auto type = PeekType(sample.packet);
		const auto& p = sample.packet;
		const int   number = p[0] != 255 ? p[0] : p[1] | p[2] << 8;  // the bytes themselves
		if (!type || std::to_underlying(*type) != number || (p[0] == 255) != (number >= 256)) {
			Test::Fail(__FILE__, __LINE__, sample.name + ": PeekType mismatch");
		}
	}
	CHECK(PeekType(Encode(MakeHello())) == MT::kHello);
	CHECK(PeekType(Encode(Welcome{})) == MT::kWelcome);
	CHECK(PeekType(Encode(WorldState{})) == MT::kWorldState);
	CHECK(PeekType(Encode(IndexedContainerChange{})) == MT::kContainerChanged);
	CHECK(PeekType(EncodeRelease({})) == MT::kReleaseActors);
	CHECK(PeekType(Encode(std::vector<ActorClaim>{})) == MT::kClaimActors);
	CHECK(PeekType(Encode(std::vector<ActorOwner>{})) == MT::kActorOwners);
	CHECK(PeekType(Encode(Heartbeat{}, MT::kHeartbeatAck)) == MT::kHeartbeatAck);
	CHECK(PeekType(Encode(Ping{}, MT::kPinged)) == MT::kPinged);
	const std::uint8_t one[] = { 200 };
	CHECK(PeekType(one) == static_cast<MT>(200));
}

TEST("protocol: a type up to 254 is one byte, and one from 256 follows 255 in two")
{
	for (int number = 0; number <= 254; ++number) {
		CHECK((Writer{ static_cast<MT>(number) }.Data() == Bytes{ static_cast<std::uint8_t>(number) }));
	}
	CHECK((Writer{ static_cast<MT>(256) }.Data() == Bytes{ 255, 0, 1 }));
	CHECK((Writer{ static_cast<MT>(0x1234) }.Data() == Bytes{ 255, 0x34, 0x12 }));
	CHECK((Writer{ static_cast<MT>(0xFFFF) }.Data() == Bytes{ 255, 255, 255 }));
	for (int number = 0; number <= 0xFFFF; ++number) {
		const auto type = PeekType(Writer{ static_cast<MT>(number) }.Data());
		CHECK(number == 255 ? !type : type == static_cast<MT>(number));
	}
}

TEST("protocol: a type has one way to be written, and any other is refused")
{
	CHECK(PeekType(Bytes{ 254 }) == static_cast<MT>(254));
	CHECK(!PeekType(Bytes{ 255 }));
	CHECK(!PeekType(Bytes{ 255, 0 }));
	for (int number = 0; number <= 255; ++number) {  // each has its own byte, and 255 is none
		CHECK(!PeekType(Bytes{ 255, static_cast<std::uint8_t>(number), 0 }));
		CHECK(!PeekType(Bytes{ 255, static_cast<std::uint8_t>(number), 0, 1, 2, 3 }));
	}
	CHECK(PeekType(Bytes{ 255, 0, 1 }) == static_cast<MT>(256));

	// A decoder too: every message of today, its type written the long way.
	for (const auto& sample : Samples()) {
		Bytes packet{ 255, sample.packet[0], 0 };
		packet.insert(packet.end(), sample.packet.begin() + 1, sample.packet.end());
		if (sample.decode(packet)) {
			Test::Fail(__FILE__, __LINE__, sample.name + " is read with its type written the long way");
		}
	}
	const Bytes none;
	Reader      r{ none };
	CHECK(r.Type() == MT{});
	CHECK(!r.Ok());
}

TEST("protocol: a message whose type is past one byte goes round, and nobody who doesn't know it takes it")
{
	constexpr auto LATER = static_cast<MT>(300);  // no type yet
	REQUIRE(!IsMessageType(300));
	const auto packet = Encode(Heartbeat{ 0x01020304 }, LATER);
	REQUIRE(packet.size() == Encode(Heartbeat{ 0x01020304 }, MT::kHeartbeat).size() + 2);
	CHECK(PeekType(packet) == LATER);
	CHECK(TypeNumber(packet) == 300);
	const auto back = DecodeHeartbeat(packet);
	CHECK(back && back->token == 0x01020304);
	for (std::size_t length = 0; length < packet.size(); ++length) {
		CHECK(!DecodeHeartbeat(std::span{ packet }.first(length)));
	}
	CHECK(!WelcomeGate::ServerReads(LATER));
	CHECK(!WelcomeGate::ClientReads(LATER));
}

// Only Writer, Reader::Type and PeekType know how a type is written. A peek at the first byte works for the types of
// today and misses the later ones without a word.
TEST("protocol: no source reads a message's type byte itself")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const std::regex first{ R"(Reader\s+(\w+)\{ a_data \};[^.]*\b\1\.U8\(\))" };  // a decoder's first read
	const std::regex peek{ R"(uint8_t>\(\s*(Protocol::)?MessageType|static_cast<(Protocol::)?MessageType>\(\s*\w+\[0\]|uint8_t>\((a_)?type\))" };
	std::size_t      files = 0;
	for (const auto folder : { "common", "server", "bot", "src/net", "src/game", "tools/fuzz" }) {
		for (const auto& entry : std::filesystem::recursive_directory_iterator{ *root / folder }) {
			const auto extension = entry.path().extension().string();
			if (extension != ".h" && extension != ".cpp") {
				continue;
			}
			++files;
			const auto text = SourceTree::Read(entry.path());
			if (std::regex_search(text, first)) {
				Test::Fail(__FILE__, __LINE__, entry.path().filename().string() + " has a decoder that begins with U8, not Type");
			}
			std::istringstream in{ text };
			int                number = 0;
			for (std::string line; std::getline(in, line);) {
				++number;
				if (line.find("essageType") != std::string::npos && std::regex_search(line, peek)) {
					Test::Fail(__FILE__, __LINE__, std::format("{}:{} reads a type itself", entry.path().filename().string(), number));
				}
			}
		}
	}
	CHECK(files > 100);
}

TEST("protocol: values are little-endian after the type byte")
{
	CHECK(Encode(Heartbeat{ 0x11223344 }, MT::kHeartbeat) == (Bytes{ 20, 0x44, 0x33, 0x22, 0x11 }));
	const auto hello = Encode(MakeHello());
	REQUIRE(hello.size() > 7);
	CHECK(hello[0] == 1);
	CHECK(hello[1] == 'F' && hello[2] == '4' && hello[3] == 'M' && hello[4] == 'P');
	CHECK(hello[5] == HELLO_NUMBER && hello[6] == 0);
	CHECK(hello[7] == VersionCheck::OWN.size());  // the mod version follows the number, for good
	CHECK(std::string(hello.begin() + 8, hello.begin() + 8 + hello[7]) == VersionCheck::OWN);
}

TEST("protocol: every strict prefix of a packet is rejected")
{
	for (const auto& sample : Samples()) {
		for (std::size_t length = 0; length < sample.packet.size(); ++length) {
			if (sample.decode(std::span(sample.packet.data(), length))) {
				Test::Fail(__FILE__, __LINE__, std::format("{}: prefix of {} of {} bytes decoded", sample.name, length, sample.packet.size()));
			}
		}
	}
}

TEST("protocol: a trailing extra byte is rejected")
{
	for (const auto& sample : Samples()) {
		if (sample.rejectsTrailing && sample.decode(WithTrailingByte(sample.packet))) {
			Test::Fail(__FILE__, __LINE__, sample.name + ": trailing byte accepted");
		}
	}
}

// Hello, Welcome and Reject don't check for the end, so a client and server of different versions
// can still read the version and the reason they were turned away.
TEST("protocol: handshake messages still decode with extra trailing bytes")
{
	auto hello = Encode(MakeHello());
	hello.insert(hello.end(), { 1, 2, 3, 4 });
	const auto h = DecodeHello(hello);
	REQUIRE(h);
	CHECK(h->name == "Alice");
	CHECK(h->identity == MakeHello().identity);

	auto welcome = Encode(Welcome{ 3, 4, false, true });
	welcome.push_back(9);
	CHECK(DecodeWelcome(welcome));

	auto reject = Encode(Reject{ "Version mismatch" });
	reject.push_back(9);
	const auto rj = DecodeReject(reject);
	REQUIRE(rj);
	CHECK(rj->reason == "Version mismatch");
}

// ---- round trips ---------------------------------------------------------------

TEST("protocol: Hello round trips, including identity")
{
	const auto in = MakeHello();
	const auto out = DecodeHello(Encode(in));
	REQUIRE(out);
	CHECK(out->magic == MAGIC);
	CHECK(out->number == HELLO_NUMBER);
	CHECK(out->modVersion == VersionCheck::OWN);
	CHECK(out->contentHash == in.contentHash);
	CHECK(out->name == in.name);
	CHECK(out->password == in.password);
	CHECK(out->appearance == in.appearance);
	CHECK(out->world.sessionId == in.world.sessionId);
	CHECK(out->world.containerFrom == in.world.containerFrom);
	CHECK(out->identity == in.identity);

	Hello other;
	other.magic = 0x12345678;
	other.number = 7;
	const auto old = DecodeHello(Encode(other));
	REQUIRE(old);
	CHECK(old->magic == 0x12345678);
	CHECK(old->number == 7);
	CHECK(old->modVersion.empty());
	CHECK(old->name.empty());
	CHECK(old->identity == 0);
}

TEST("protocol: a hello names its game version only when it isn't 1.11.240, and an older server refuses one that does")
{
	auto       hello = MakeHello();
	const auto plain = Encode(hello);
	CHECK(DecodeHello(plain)->gameVersion.empty());
	hello.gameVersion = "1.11.191";
	const auto named = Encode(hello);
	const auto back = DecodeHello(named);
	REQUIRE(back);
	CHECK(back->gameVersion == "1.11.191");
	CHECK(back->plugins == hello.plugins);
	CHECK(back->proof == hello.proof);
	// The same bytes but for the old list's place, where every server before this takes only 0, and the version at the end.
	REQUIRE(named.size() > plain.size());
	std::vector<std::size_t> differ;
	for (std::size_t i = 0; i < plain.size(); ++i) {
		if (plain[i] != named[i]) {
			differ.push_back(i);
		}
	}
	REQUIRE(differ.size() == 1);
	CHECK(plain[differ[0]] == 0);
	CHECK(named[differ[0]] == 1);
	auto cut = named;
	cut.pop_back();
	CHECK(!DecodeHello(cut));
	auto other = plain;
	other[differ[0]] = 2;
	CHECK(!DecodeHello(other));
}

TEST("protocol: a hello of another major.minor is read up to its mod version; one of ours whatever the patch")
{
	const auto own = *VersionCheck::Parse(VersionCheck::OWN);
	auto hello = MakeHello();
	hello.modVersion = std::format("{}.{}.{}", own.major, own.minor + 1, 0);
	const auto newer = DecodeHello(Encode(hello));
	REQUIRE(newer);
	CHECK(newer->number == HELLO_NUMBER);
	CHECK(newer->modVersion == hello.modVersion);
	CHECK(newer->name.empty());  // the rest may be laid out otherwise: not read

	hello.modVersion = std::format("{}.{}.{}", own.major, own.minor, own.patch + 5);
	const auto patch = DecodeHello(Encode(hello));
	REQUIRE(patch);
	CHECK(patch->modVersion == hello.modVersion);
	CHECK(patch->name == "Alice");
	CHECK(patch->identity == hello.identity);

	// One too long for the field is not a hello.
	Writer w{ MT::kHello };
	w.U32(MAGIC);
	w.U16(HELLO_NUMBER);
	w.U8(static_cast<std::uint8_t>(VersionCheck::MAX_LENGTH + 1));
	for (std::size_t i = 0; i <= VersionCheck::MAX_LENGTH; ++i) {
		w.U8('1');
	}
	CHECK(!DecodeHello(w.Data()));
}

TEST("protocol: WorldRequest round trips")
{
	const auto out = DecodeWorldRequest(Encode(WorldRequest{ 0xABCDEF0123456789ull, 4321, WorldRequest::kGap }));
	REQUIRE(out);
	CHECK(out->sessionId == 0xABCDEF0123456789ull);
	CHECK(out->containerFrom == 4321);
	CHECK(out->reason == WorldRequest::kGap);
	CHECK(DecodeWorldRequest(Encode(WorldRequest{ 1, 2 }))->reason == WorldRequest::kHello);
}

namespace
{
	bool SameState(const PlayerState& a, const PlayerState& b)
	{
		return a.sequence == b.sequence && a.cell == b.cell && a.worldspace == b.worldspace && a.x == b.x && a.y == b.y &&
		       a.z == b.z && a.heading == b.heading && a.speed == b.speed && a.moveMode == b.moveMode && a.flags == b.flags && a.sentMs == b.sentMs &&
		       a.direction == b.direction && a.pitch == b.pitch &&
		       a.platform == b.platform && a.platformNode == b.platformNode && a.px == b.px && a.py == b.py && a.pz == b.pz;
	}

	bool SameActorState(const ActorState& a, const ActorState& b)
	{
		return a.refId == b.refId && a.cell == b.cell && a.worldspace == b.worldspace && a.x == b.x && a.y == b.y &&
		       a.z == b.z && a.heading == b.heading && a.speed == b.speed && a.moveMode == b.moveMode && a.flags == b.flags && a.direction == b.direction &&
		       a.gait == b.gait && a.gaitRate == b.gaitRate && a.aimPitch == b.aimPitch && a.aimTurn == b.aimTurn && a.sentMs == b.sentMs;
	}
}

TEST("protocol: PlayerState round trips")
{
	const auto in = MakeState(12);
	const auto out = DecodePlayerState(Encode(in));
	REQUIRE(out);
	CHECK(SameState(*out, in));
}

TEST("protocol: Welcome round trips, including sharedStory")
{
	for (const bool ff : { false, true }) {
		for (const bool story : { false, true }) {
			const auto out = DecodeWelcome(Encode(Welcome{ 42, 0x1122334455667788ull, ff, story }));
			REQUIRE(out);
			CHECK(out->playerId == 42);
			CHECK(out->sessionId == 0x1122334455667788ull);
			CHECK(out->friendlyFire == ff);
			CHECK(out->sharedStory == story);
		}
	}
}

TEST("protocol: the welcome carries the session's rules, each field its own, and brings them within their limits")
{
	SessionRules rules;
	rules.revive = false;
	rules.bleedOutSeconds = 90;
	rules.helpTenths = 45;
	rules.reviveHealth = 75;
	rules.maxRevives = 3;
	rules.reviveWindowMinutes = 15;
	rules.downCooldownSeconds = 120;
	rules.reviveOutsideCombat = true;
	rules.downedCrawl = true;
	rules.realTimeVats = false;
	rules.shareGuestBuilds = true;
	rules.sharedStorage = true;
	rules.containerGifts = true;
	rules.saveOnDown = true;
	const auto out = DecodeWelcome(Encode(Welcome{ 7, 8, false, true, rules }));
	REQUIRE(out);
	CHECK(out->rules == rules);
	CHECK(out->sharedStory);

	// Each flag alone, so none is read from another's bit.
	for (int bit = 0; bit < 8; ++bit) {
		SessionRules one;
		one.revive = bit == 0;
		one.reviveOutsideCombat = bit == 1;
		one.realTimeVats = bit == 2;
		one.downedCrawl = bit == 3;
		one.shareGuestBuilds = bit == 4;
		one.sharedStorage = bit == 5;
		one.containerGifts = bit == 6;
		one.saveOnDown = bit == 7;
		const auto decoded = DecodeWelcome(Encode(Welcome{ 1, 2, false, false, one }));
		REQUIRE(decoded);
		CHECK(decoded->rules == one);
	}

	// Out of the limits (another build's server, or a hand-made packet): brought within them, never used as they came.
	SessionRules wild;
	wild.bleedOutSeconds = 0;
	wild.helpTenths = 60000;
	wild.reviveHealth = 0;
	wild.reviveWindowMinutes = 65535;
	wild.downCooldownSeconds = 65535;
	const auto clamped = DecodeWelcome(Encode(Welcome{ 1, 2, false, false, wild }));
	REQUIRE(clamped);
	CHECK(clamped->rules.bleedOutSeconds == SessionRules::MIN_BLEED_OUT);
	CHECK(clamped->rules.helpTenths == SessionRules::MAX_HELP_TENTHS);
	CHECK(clamped->rules.reviveHealth == SessionRules::MIN_REVIVE_HEALTH);
	CHECK(clamped->rules.reviveWindowMinutes == SessionRules::MAX_REVIVE_WINDOW);
	CHECK(clamped->rules.downCooldownSeconds == SessionRules::MAX_DOWN_COOLDOWN);
	wild.reviveHealth = 250;
	CHECK(DecodeWelcome(Encode(Welcome{ 1, 2, false, false, wild }))->rules.reviveHealth == 100);

	// A welcome cut off in its rules is no welcome.
	auto cut = Encode(Welcome{ 1, 2, false, false, rules });
	cut.pop_back();
	CHECK(!DecodeWelcome(cut));
}

TEST("protocol: Reject, PlayerJoined and PlayerLeft round trip")
{
	const auto reject = DecodeReject(Encode(Reject{ "Wrong password" }));
	REQUIRE(reject);
	CHECK(reject->reason == "Wrong password");

	const auto empty = DecodeReject(Encode(Reject{}));
	REQUIRE(empty);
	CHECK(empty->reason.empty());

	const auto joined = DecodePlayerJoined(Encode(PlayerJoined{ 7, "Nick Valentine", 0x00002F25 }));
	REQUIRE(joined);
	CHECK(joined->playerId == 7);
	CHECK(joined->name == "Nick Valentine");
	CHECK(joined->appearance == 0x00002F25);

	const auto left = DecodePlayerLeft(Encode(PlayerLeft{ 0xFFFFFFFF }));
	REQUIRE(left);
	CHECK(left->playerId == 0xFFFFFFFF);
}

TEST("protocol: PlayerStates round trips")
{
	PlayerStates in{ 123456, { { 1, MakeState(1) }, { 2, MakeState(2) }, { 9, MakeState(9) } } };
	const auto out = DecodePlayerStates(Encode(in));
	REQUIRE(out);
	CHECK(out->serverTick == 123456);
	REQUIRE(out->players.size() == 3);
	for (std::size_t i = 0; i < 3; ++i) {
		CHECK(out->players[i].playerId == in.players[i].playerId);
		CHECK(SameState(out->players[i].state, in.players[i].state));
	}

	const auto none = DecodePlayerStates(Encode(PlayerStates{ 5, {} }));
	REQUIRE(none);
	CHECK(none->players.empty());
}

TEST("protocol: ActorDeath, ActorHealth, RefPickedUp round trip with both message types")
{
	for (const auto type : { MT::kReportDeath, MT::kActorDied }) {
		for (const bool killed : { false, true }) {
			const auto packet = Encode(ActorDeath{ REF_B, 4, killed }, type);
			CHECK(PeekType(packet) == type);
			const auto out = DecodeActorDeath(packet);
			REQUIRE(out);
			CHECK(out->refId == REF_B);
			CHECK(out->playerId == 4);
			CHECK(out->killed == killed);
		}
	}
	// A damage report carries its number and whose it is; a health report, the most frequent NPC message, carries neither,
	// and the maximum its share is of instead (protocol 79), which a damage does not.
	for (const auto type : { MT::kReportHealth, MT::kActorHealth, MT::kReportDamage, MT::kActorDamaged }) {
		const bool numbered = DamageNumbered(type);
		const auto packet = Encode(ActorHealth{ REF_A, 0.625f, 41, 2, 185.5f }, type);
		CHECK(PeekType(packet) == type);
		CHECK(packet.size() == (numbered ? 22u : 13u));
		const auto out = DecodeActorHealth(packet);
		REQUIRE(out);
		CHECK(out->refId == REF_A);
		CHECK(out->health == 0.625f);
		CHECK(out->seq == (numbered ? 41u : 0u));
		CHECK(out->playerId == (numbered ? 2u : 0u));
		CHECK(out->maximum == (numbered ? 0.0f : 185.5f));
		CHECK(out->byKind == BlowBy::kPlayer);
		CHECK(out->by == 0u);
	}
	// A damage says whose blow it was (0.29.0): the sender's player's, their companion's or another NPC's of theirs, and
	// which NPC (a plugin's reference or a spawn id; none when it can't be named). A health report carries none of it.
	for (const auto type : { MT::kReportDamage, MT::kActorDamaged }) {
		for (const auto& [kind, by] : { std::pair{ BlowBy::kCompanion, REF_B }, std::pair{ BlowBy::kNpc, RUNTIME_REF }, std::pair{ BlowBy::kNpc, 0u } }) {
			const auto out = DecodeActorHealth(Encode(ActorHealth{ .refId = REF_A, .health = 0.25f, .seq = 7, .playerId = 3, .byKind = kind, .by = by }, type));
			REQUIRE(out);
			CHECK(out->byKind == kind);
			CHECK(out->by == by);
			CHECK(out->seq == 7u);
		}
		// The player's blow names no NPC; a striker no sender makes, or one that is no actor reference, is no damage.
		CHECK(!DecodeActorHealth(Encode(ActorHealth{ .refId = REF_A, .health = 0.25f, .seq = 7, .byKind = BlowBy::kPlayer, .by = REF_B }, type)));
		CHECK(!DecodeActorHealth(Encode(ActorHealth{ .refId = REF_A, .health = 0.25f, .seq = 7, .byKind = static_cast<BlowBy>(3), .by = 0 }, type)));
		CHECK(!DecodeActorHealth(Encode(ActorHealth{ .refId = REF_A, .health = 0.25f, .seq = 7, .byKind = BlowBy::kNpc, .by = 0xFF000000u }, type)));
		// A 0.28 damage (no striker: 17 bytes) is none.
		auto old = Encode(ActorHealth{ .refId = REF_A, .health = 0.25f, .seq = 7 }, type);
		old.resize(17);
		CHECK(!DecodeActorHealth(old));
	}
	for (const auto type : { MT::kReportHealth, MT::kActorHealth }) {
		const auto out = DecodeActorHealth(Encode(ActorHealth{ .refId = REF_A, .health = 0.5f, .byKind = BlowBy::kNpc, .by = REF_B }, type));
		REQUIRE(out);
		CHECK(out->byKind == BlowBy::kPlayer);
		CHECK(out->by == 0u);
	}
	// A health report that says no maximum (0) is one. So is one whose maximum is under nothing or no number: the
	// maximum is read as not said, and the health it carries is kept. A fraction that is no number is no report. One
	// cut short of its maximum (a protocol 78 report's 9 bytes) is none either.
	for (const auto type : { MT::kReportHealth, MT::kActorHealth }) {
		const auto none = DecodeActorHealth(Encode(ActorHealth{ REF_A, 0.5f }, type));
		REQUIRE(none);
		CHECK(none->maximum == 0.0f);
		for (const float bad : { -1.0f, Inf, -Inf, NaN }) {
			const auto kept = DecodeActorHealth(Encode(ActorHealth{ REF_A, 0.5f, 0, 0, bad }, type));
			REQUIRE(kept);
			CHECK(kept->refId == REF_A);
			CHECK(kept->health == 0.5f);
			CHECK(kept->maximum == 0.0f);
		}
		CHECK(!DecodeActorHealth(Encode(ActorHealth{ REF_A, NaN, 0, 0, 100.0f }, type)));
		auto old = Encode(ActorHealth{ REF_A, 0.5f, 0, 0, 100.0f }, type);
		old.resize(9);
		CHECK(!DecodeActorHealth(old));
	}
	// A damage answer: the hit's number and whose it was, applied or why not, and the damage as it was sent.
	for (const auto type : { MT::kReportDamageAnswer, MT::kDamageAnswer }) {
		for (const auto why : { DamageAnswer::Why::kApplied, DamageAnswer::Why::kNotTheRunner, DamageAnswer::LAST_WHY }) {
			const auto packet = Encode(DamageAnswer{ REF_A, 41, 2, why, 0.125f }, type);
			CHECK(PeekType(packet) == type);
			const auto out = DecodeDamageAnswer(packet);
			REQUIRE(out);
			CHECK(out->refId == REF_A);
			CHECK(out->seq == 41);
			CHECK(out->playerId == 2);
			CHECK(out->why == why);
			CHECK(out->health == 0.125f);
		}
	}
	// A workshop request: a build (the object, where, how big) or a wire (the host's pieces at each end), numbered by its sender.
	for (const auto type : { MT::kReportWorkshopRequest, MT::kWorkshopRequest }) {
		const WorkshopRequest build{ 3, 41, WorkshopRequestOp::kBuild, REF_A, 0x0001D971, { 10.0f, -20.0f, 30.0f }, { 0.1f, 0.2f, 0.3f }, 1.25f, 0, 0 };
		const auto            packet = Encode(build, type);
		CHECK(PeekType(packet) == type);
		const auto out = DecodeWorkshopRequest(packet);
		REQUIRE(out);
		CHECK(*out == build);
		const WorkshopRequest scrap{ 3, 43, WorkshopRequestOp::kScrap, REF_A, 0, {}, {}, 1.0f, 0, 0, RUNTIME_REF + 2 };
		const auto            scrapped = DecodeWorkshopRequest(Encode(scrap, type));
		REQUIRE(scrapped);
		CHECK(*scrapped == scrap);
		CHECK(scrapped->target == RUNTIME_REF + 2);
		const WorkshopRequest store{ 3, 44, WorkshopRequestOp::kStore, REF_A, 0, {}, {}, 1.0f, 0, 0, RUNTIME_REF + 3 };
		const auto            stored = DecodeWorkshopRequest(Encode(store, type));
		REQUIRE(stored);
		CHECK(*stored == store);
		CHECK(stored->op == WorkshopRequestOp::kStore);
		CHECK(stored->target == RUNTIME_REF + 3);
		const WorkshopRequest move{ 3, 45, WorkshopRequestOp::kMove, REF_A, 0, { 10.5f, -2000.0f, 300.25f }, { 0.0f, 0.0f, 1.5f }, 1.0f, 0, 0, RUNTIME_REF + 4 };
		const auto            moved = DecodeWorkshopRequest(Encode(move, type));
		REQUIRE(moved);
		CHECK(*moved == move);
		CHECK(moved->op == WorkshopRequestOp::kMove);
		CHECK(moved->target == RUNTIME_REF + 4);
		CHECK(moved->position[1] == -2000.0f);
		CHECK(moved->rotation[2] == 1.5f);
		const WorkshopRequest wire{ 3, 42, WorkshopRequestOp::kWire, REF_A, 0, {}, {}, 1.0f, RUNTIME_REF, RUNTIME_REF + 1 };
		const auto            wired = DecodeWorkshopRequest(Encode(wire, type));
		REQUIRE(wired);
		CHECK(*wired == wire);
	}
	{
		// Refused: no number, no workbench, an unknown op, a build of a runtime object or with wire ends, a wire with one end or
		// the same end twice, a spot or a size no workshop allows.
		const WorkshopRequest good{ 3, 41, WorkshopRequestOp::kBuild, REF_A, 0x0001D971, { 1.0f, 2.0f, 3.0f }, {}, 1.0f, 0, 0 };
		CHECK(DecodeWorkshopRequest(Encode(good, MT::kWorkshopRequest)));
		auto bad = good;
		bad.seq = 0;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.workshop = 0;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.op = WorkshopRequestOp::LAST + 1;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.base = RUNTIME_REF;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.base = 0;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.wireTo = RUNTIME_REF;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.position[1] = std::numeric_limits<float>::infinity();
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.scale = 50.0f;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.scale = 0.0f;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		WorkshopRequest wire{ 3, 42, WorkshopRequestOp::kWire, REF_A, 0, {}, {}, 1.0f, RUNTIME_REF, RUNTIME_REF };
		CHECK(!DecodeWorkshopRequest(Encode(wire, MT::kWorkshopRequest)));
		wire.wireTo = 0;
		CHECK(!DecodeWorkshopRequest(Encode(wire, MT::kWorkshopRequest)));
		wire.wireTo = RUNTIME_REF + 1;
		wire.base = REF_B;
		CHECK(!DecodeWorkshopRequest(Encode(wire, MT::kWorkshopRequest)));
		// A scrap names its target and nothing else; a build only the friend's own piece, made at run time; a wire no target.
		WorkshopRequest scrap{ 3, 43, WorkshopRequestOp::kScrap, REF_A, 0, {}, {}, 1.0f, 0, 0, RUNTIME_REF };
		CHECK(DecodeWorkshopRequest(Encode(scrap, MT::kWorkshopRequest)));
		scrap.target = 0;
		CHECK(!DecodeWorkshopRequest(Encode(scrap, MT::kWorkshopRequest)));
		scrap.target = RUNTIME_REF;
		scrap.base = REF_B;
		CHECK(!DecodeWorkshopRequest(Encode(scrap, MT::kWorkshopRequest)));
		scrap.base = 0;
		scrap.wireFrom = RUNTIME_REF + 1;
		CHECK(!DecodeWorkshopRequest(Encode(scrap, MT::kWorkshopRequest)));
		auto own = good;
		own.target = RUNTIME_REF;
		CHECK(DecodeWorkshopRequest(Encode(own, MT::kWorkshopRequest)) == own);
		bad = good;
		bad.target = REF_B;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		// Whose piece an end is goes with an edit's target or a wire's end, and only with a piece made at run time.
		bad = own;
		bad.builder = 3;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		WorkshopRequest theirs{ 3, 43, WorkshopRequestOp::kScrap, REF_A, 0, {}, {}, 1.0f, 0, 0, RUNTIME_REF, 0, 2 };
		CHECK(DecodeWorkshopRequest(Encode(theirs, MT::kWorkshopRequest)) == theirs);
		theirs.toBuilder = 2;
		CHECK(!DecodeWorkshopRequest(Encode(theirs, MT::kWorkshopRequest)));
		theirs.toBuilder = 0;
		theirs.target = REF_B;
		CHECK(!DecodeWorkshopRequest(Encode(theirs, MT::kWorkshopRequest)));
		// Two friends' pieces may have one reference; one friend's piece is no wire's both ends.
		WorkshopRequest between{ 3, 43, WorkshopRequestOp::kWire, REF_A, 0, {}, {}, 1.0f, RUNTIME_REF, RUNTIME_REF, 0, 0, 2, 3 };
		CHECK(DecodeWorkshopRequest(Encode(between, MT::kWorkshopRequest)) == between);
		between.toBuilder = 2;
		CHECK(!DecodeWorkshopRequest(Encode(between, MT::kWorkshopRequest)));
		bad = good;
		bad.askedAt[1] = std::numeric_limits<float>::infinity();
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		// A store is laid out and checked as a scrap is: its target and nothing else.
		WorkshopRequest store{ 3, 44, WorkshopRequestOp::kStore, REF_A, 0, {}, {}, 1.0f, 0, 0, RUNTIME_REF };
		CHECK(DecodeWorkshopRequest(Encode(store, MT::kWorkshopRequest)));
		CHECK(WorkshopRequestOp::IsEdit(WorkshopRequestOp::kStore) && WorkshopRequestOp::IsEdit(WorkshopRequestOp::kScrap));
		CHECK(!WorkshopRequestOp::IsEdit(WorkshopRequestOp::kBuild) && !WorkshopRequestOp::IsEdit(WorkshopRequestOp::kWire));
		store.target = 0;
		CHECK(!DecodeWorkshopRequest(Encode(store, MT::kWorkshopRequest)));
		store.target = RUNTIME_REF;
		store.base = REF_B;
		CHECK(!DecodeWorkshopRequest(Encode(store, MT::kWorkshopRequest)));
		store.base = 0;
		store.wireTo = RUNTIME_REF + 1;
		CHECK(!DecodeWorkshopRequest(Encode(store, MT::kWorkshopRequest)));
		store.wireTo = 0;
		store.op = WorkshopRequestOp::LAST + 1;  // an op this build doesn't know
		CHECK(!DecodeWorkshopRequest(Encode(store, MT::kWorkshopRequest)));
		CHECK(std::string{ OpName(WorkshopRequestOp::kStore) } == "store");
		// A move names its target as a scrap does, and a finite spot within the request's bounds to stand it at.
		WorkshopRequest move{ 3, 45, WorkshopRequestOp::kMove, REF_A, 0, { 10.0f, 20.0f, 30.0f }, { 0.0f, 0.0f, 1.0f }, 1.0f, 0, 0, RUNTIME_REF };
		CHECK(DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		CHECK(WorkshopRequestOp::IsEdit(WorkshopRequestOp::kMove));
		CHECK(WorkshopRequestOp::kMove == 4);
		CHECK(std::string{ OpName(WorkshopRequestOp::kMove) } == "move");
		move.target = 0;
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.target = RUNTIME_REF;
		move.base = REF_B;
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.base = 0;
		move.wireFrom = RUNTIME_REF + 1;
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.wireFrom = 0;
		move.position[0] = std::numeric_limits<float>::quiet_NaN();
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.position[0] = std::numeric_limits<float>::infinity();
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.position[0] = MAX_REQUEST_COORDINATE * 2.0f;
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.position[0] = -MAX_REQUEST_COORDINATE;
		CHECK(DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.rotation[2] = std::numeric_limits<float>::quiet_NaN();
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		// Angles are bounded, not only finite: two turns either way, on every axis.
		move.rotation[2] = std::numeric_limits<float>::infinity();
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.rotation[2] = 1.0e30f;
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.rotation[2] = MAX_REQUEST_ANGLE + 0.01f;
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.rotation[2] = -MAX_REQUEST_ANGLE - 0.01f;
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.rotation[2] = -MAX_REQUEST_ANGLE;
		CHECK(DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.rotation[2] = 6.2831853f;  // a full turn, as the engine may say it
		CHECK(DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.rotation[0] = 100.0f;
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.rotation[0] = 0.0f;
		move.rotation[1] = -100.0f;
		CHECK(!DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		move.rotation[1] = 0.0f;
		move.rotation[2] = 1.0f;
		CHECK(DecodeWorkshopRequest(Encode(move, MT::kWorkshopRequest)));
		// The reasons a move alone is refused for are named, and so are a repair's; an assignment's two come right after them,
		// then a supply line's or a settler's move's three, then what the host's game lacks, then that it waits, the last one the wire carries.
		CHECK(std::to_underlying(WorkshopAnswer::Why::kNoSuchSettler) == std::to_underlying(WorkshopAnswer::Why::kNotDamaged) + 1);
		CHECK(std::to_underlying(WorkshopAnswer::Why::kBadDestination) == std::to_underlying(WorkshopAnswer::Why::kNotAssignable) + 1);
		CHECK(std::to_underlying(WorkshopAnswer::Why::kNoSuchForm) == std::to_underlying(WorkshopAnswer::Why::kAlreadyLinked) + 1);
		CHECK(std::to_underlying(WorkshopAnswer::Why::kWaits) == std::to_underlying(WorkshopAnswer::Why::kNoSuchForm) + 1);
		CHECK(WorkshopAnswer::LAST_WHY == WorkshopAnswer::Why::kWaits);
		CHECK(std::string{ Name(WorkshopAnswer::Why::kPieceWired) } == "the piece is wired or powered");
		CHECK(std::string{ Name(WorkshopAnswer::Why::kPieceStacked) } == "something stands on the piece");
		// A repair is laid out and checked as a scrap is: its target and nothing else.
		WorkshopRequest repair{ 3, 45, WorkshopRequestOp::kRepair, REF_A, 0, {}, {}, 1.0f, 0, 0, RUNTIME_REF };
		const auto      repaired = DecodeWorkshopRequest(Encode(repair, MT::kWorkshopRequest));
		REQUIRE(repaired);
		CHECK(*repaired == repair);
		CHECK(WorkshopRequestOp::IsEdit(WorkshopRequestOp::kRepair));
		CHECK(std::string{ OpName(WorkshopRequestOp::kRepair) } == "repair");
		repair.target = 0;
		CHECK(!DecodeWorkshopRequest(Encode(repair, MT::kWorkshopRequest)));
		repair.target = RUNTIME_REF;
		repair.base = REF_B;
		CHECK(!DecodeWorkshopRequest(Encode(repair, MT::kWorkshopRequest)));
		repair.base = 0;
		// Every op up to the last is a request, the move's 4 between a store's and a repair's among them, and an assignment's 6,
		// a supply line's 7 and a settler's move's 8 after them; past it none is.
		CHECK(WorkshopRequestOp::kRepair == 5);
		CHECK(WorkshopRequestOp::kAssign == 6);
		CHECK(WorkshopRequestOp::kSupplyLine == 7);
		CHECK(WorkshopRequestOp::kTransfer == 8);
		CHECK(WorkshopRequestOp::LAST == WorkshopRequestOp::kTransfer);
		for (const std::uint8_t op : { WorkshopRequestOp::kBuild, WorkshopRequestOp::kWire, WorkshopRequestOp::kScrap, WorkshopRequestOp::kStore, WorkshopRequestOp::kMove, WorkshopRequestOp::kRepair,
				 WorkshopRequestOp::kAssign, WorkshopRequestOp::kSupplyLine, WorkshopRequestOp::kTransfer }) {
			CHECK(WorkshopRequestOp::IsKnown(op));
		}
		CHECK(!WorkshopRequestOp::IsKnown(WorkshopRequestOp::LAST + 1));
	}
	// A repair's answers: applied with the piece mended, or refused for what the workbench lacks or a piece that needs none.
	for (const auto why : { WorkshopAnswer::Why::kApplied, WorkshopAnswer::Why::kNoMaterials, WorkshopAnswer::Why::kNotDamaged }) {
		const bool           applied = why == WorkshopAnswer::Why::kApplied;
		const WorkshopAnswer answer{ 45, 2, WorkshopRequestOp::kRepair, why, REF_A, applied ? RUNTIME_REF : 0u };
		const auto           out = DecodeWorkshopAnswer(Encode(answer, MT::kWorkshopAnswer));
		REQUIRE(out);
		CHECK(*out == answer);
		CHECK(std::string{ Name(why) }.size() > 3);
	}
	// How damaged a player's workshop pieces are: each one's reference, its health if it has one and whether it is destroyed.
	for (const auto type : { MT::kReportWorkshopDamage, MT::kWorkshopDamage }) {
		const PieceDamages damage{ 4, { { RUNTIME_REF, 0.0f, true }, { RUNTIME_REF + 1, 37.5f, false }, { RUNTIME_REF + 2, NO_PIECE_HEALTH, false }, { RUNTIME_REF + 3, NO_PIECE_HEALTH, true } } };
		const auto         packet = Encode(damage, type);
		CHECK(PeekType(packet) == type);
		const auto out = DecodePieceDamages(packet);
		REQUIRE(out);
		CHECK(*out == damage);
	}
	{
		const PieceDamages good{ 4, { { RUNTIME_REF, 12.0f, false } } };
		CHECK(DecodePieceDamages(Encode(good, MT::kWorkshopDamage)));
		CHECK(!DecodePieceDamages(Encode(PieceDamages{ 4, {} }, MT::kWorkshopDamage)));                          // names nothing
		CHECK(!DecodePieceDamages(Encode(PieceDamages{ 4, { { REF_A, 12.0f, false } } }, MT::kWorkshopDamage)));  // a piece of the world
		CHECK(!DecodePieceDamages(Encode(PieceDamages{ 4, { { RUNTIME_REF, MAX_PIECE_HEALTH * 2.0f, false } } }, MT::kWorkshopDamage)));
		CHECK(!DecodePieceDamages(Encode(PieceDamages{ 4, { { RUNTIME_REF, std::numeric_limits<float>::infinity(), false } } }, MT::kWorkshopDamage)));
		CHECK(!DecodePieceDamages(Encode(PieceDamages{ 4, { { RUNTIME_REF, std::numeric_limits<float>::quiet_NaN(), false } } }, MT::kWorkshopDamage)));
		auto packet = Encode(good, MT::kWorkshopDamage);
		packet[1 + 4 + 1 + 4] |= 4;  // a flag no build sets
		CHECK(!DecodePieceDamages(packet));
		packet = Encode(good, MT::kWorkshopDamage);
		packet.push_back(0);  // a byte past the end
		CHECK(!DecodePieceDamages(packet));
		packet = Encode(good, MT::kWorkshopDamage);
		packet.pop_back();  // cut short
		CHECK(!DecodePieceDamages(packet));
		// More than a packet holds is left off by the sender, never sent as a count the reader refuses.
		std::vector<PieceDamage> many(MAX_DAMAGE_ENTRIES + 10, PieceDamage{ RUNTIME_REF, 1.0f, false });
		const auto               capped = DecodePieceDamages(Encode(PieceDamages{ 4, many }, MT::kWorkshopDamage));
		REQUIRE(capped);
		CHECK(capped->entries.size() == MAX_DAMAGE_ENTRIES);
	}
	// What a player's armor racks wear: each one's reference, its armor and that armor's mods; a bare one names none.
	for (const auto type : { MT::kReportRackGear, MT::kRackGear }) {
		const RackGears gears{ 4, { { RUNTIME_REF, { 0x000787D9, 0x000787DA }, { { 0x000787DA, 2, { { 0x0011E000, 1, 2 } } } } }, { RUNTIME_REF + 1, {}, {} } } };
		const auto      packet = Encode(gears, type);
		CHECK(PeekType(packet) == type);
		const auto out = DecodeRackGears(packet);
		REQUIRE(out);
		CHECK(*out == gears);
	}
	{
		const RackGears good{ 4, { { RUNTIME_REF, { 0x000787D9 }, {} } } };
		const auto      reads = [](const RackGears& a_gears) { return DecodeRackGears(Encode(a_gears, MT::kRackGear)).has_value(); };
		CHECK(reads(good));
		CHECK(!reads({ 4, {} }));                                                                               // names nothing
		CHECK(!reads({ 4, { { REF_A, { 0x000787D9 }, {} } } }));                                                // no rack a player built
		CHECK(!reads({ 4, { { RUNTIME_REF, { 0x000787D9 }, {} }, { RUNTIME_REF, {}, {} } } }));                 // one rack twice
		CHECK(!reads({ 4, { { RUNTIME_REF, { 0 }, {} } } }));                                                   // no item
		CHECK(!reads({ 4, { { RUNTIME_REF, { 0x000787D9, 0x000787D9 }, {} } } }));                              // one item twice
		auto packet = Encode(good, MT::kRackGear);
		packet.push_back(0);  // a byte past the end
		CHECK(!DecodeRackGears(packet));
		packet = Encode(good, MT::kRackGear);
		packet.pop_back();  // cut short
		CHECK(!DecodeRackGears(packet));
		packet = Encode(good, MT::kRackGear);
		packet[Writer{ MT::kRackGear }.Data().size() + 4] = static_cast<std::uint8_t>(MAX_RACK_GEAR + 1);
		CHECK(!DecodeRackGears(packet));
		// More than a packet holds is left off by the sender, never sent as a count the reader refuses.
		RackGears many{ 4, {} };
		for (std::uint32_t i = 0; i < MAX_RACK_GEAR + 3; ++i) {
			many.entries.push_back({ RUNTIME_REF + i, { 0x000787D9 }, {} });
		}
		const auto capped = DecodeRackGears(Encode(many, MT::kRackGear));
		REQUIRE(capped);
		CHECK(capped->entries.size() == MAX_RACK_GEAR);
	}
	// An assignment: a settler the session can name (a plugin's NPC, or a spawn) and the host's piece it is given.
	for (const auto type : { MT::kReportWorkshopRequest, MT::kWorkshopRequest }) {
		for (const auto settler : { REF_B, RUNTIME_REF + 7 }) {
			const WorkshopRequest assign{ 3, 45, WorkshopRequestOp::kAssign, REF_A, 0, {}, {}, 1.0f, 0, 0, RUNTIME_REF + 2, settler };
			const auto            packet = Encode(assign, type);
			CHECK(PeekType(packet) == type);
			const auto out = DecodeWorkshopRequest(packet);
			REQUIRE(out);
			CHECK(*out == assign);
			CHECK(out->settler == settler);
			CHECK(out->target == RUNTIME_REF + 2);
		}
	}
	{
		// A piece a plugin placed (a settlement's own bed) is a target too.
		const WorkshopRequest good{ 3, 45, WorkshopRequestOp::kAssign, REF_A, 0, {}, {}, 1.0f, 0, 0, 0x0001F0BA, REF_B };
		CHECK(DecodeWorkshopRequest(Encode(good, MT::kWorkshopRequest)));
		// Refused: no settler, one no session can name (a player, the first runtime id), no piece, the settler as its own
		// piece, an object or wire ends.
		auto bad = good;
		bad.settler = 0;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad.settler = PLAYER_REF_ID;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad.settler = 0xFF000000;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.target = 0;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad.target = bad.settler;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.base = 0x0001D971;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.wireFrom = RUNTIME_REF;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.wireTo = RUNTIME_REF;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.seq = 0;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		bad = good;
		bad.workshop = 0;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		// Only an assignment names a settler: a build, a wire, a scrap or a store with one is refused.
		WorkshopRequest build{ 3, 41, WorkshopRequestOp::kBuild, REF_A, 0x0001D971, { 1.0f, 2.0f, 3.0f }, {}, 1.0f, 0, 0 };
		CHECK(DecodeWorkshopRequest(Encode(build, MT::kWorkshopRequest)));
		build.settler = REF_B;
		CHECK(!DecodeWorkshopRequest(Encode(build, MT::kWorkshopRequest)));
		WorkshopRequest wire{ 3, 42, WorkshopRequestOp::kWire, REF_A, 0, {}, {}, 1.0f, RUNTIME_REF, RUNTIME_REF + 1 };
		CHECK(DecodeWorkshopRequest(Encode(wire, MT::kWorkshopRequest)));
		wire.settler = REF_B;
		CHECK(!DecodeWorkshopRequest(Encode(wire, MT::kWorkshopRequest)));
		for (const auto edit : { WorkshopRequestOp::kScrap, WorkshopRequestOp::kStore }) {
			WorkshopRequest piece{ 3, 43, edit, REF_A, 0, {}, {}, 1.0f, 0, 0, RUNTIME_REF };
			CHECK(DecodeWorkshopRequest(Encode(piece, MT::kWorkshopRequest)));
			piece.settler = REF_B;
			CHECK(!DecodeWorkshopRequest(Encode(piece, MT::kWorkshopRequest)));
		}
		// The request ends with the settler: one cut short of it (an older layout) is refused.
		auto packet = Encode(good, MT::kWorkshopRequest);
		packet.resize(packet.size() - 4);
		CHECK(!DecodeWorkshopRequest(packet));
		// An op past the last is not this build's: refused, in a request and in an answer.
		CHECK(WorkshopRequestOp::IsKnown(WorkshopRequestOp::kBuild) && WorkshopRequestOp::IsKnown(WorkshopRequestOp::kStore) && WorkshopRequestOp::IsKnown(WorkshopRequestOp::kAssign));
		CHECK(!WorkshopRequestOp::IsKnown(WorkshopRequestOp::LAST + 1));
		bad = good;
		bad.op = WorkshopRequestOp::LAST + 1;
		CHECK(!DecodeWorkshopRequest(Encode(bad, MT::kWorkshopRequest)));
		CHECK(!DecodeWorkshopAnswer(Encode(WorkshopAnswer{ 45, 2, WorkshopRequestOp::LAST + 1, WorkshopAnswer::Why::kApplied, REF_A, RUNTIME_REF }, MT::kWorkshopAnswer)));
		CHECK(WorkshopRequestOp::IsSettler(WorkshopRequestOp::kAssign));
		for (const auto other : { WorkshopRequestOp::kBuild, WorkshopRequestOp::kWire, WorkshopRequestOp::kScrap, WorkshopRequestOp::kStore, WorkshopRequestOp::kMove, WorkshopRequestOp::kRepair }) {
			CHECK(!WorkshopRequestOp::IsSettler(other));
		}
		CHECK(!WorkshopRequestOp::IsEdit(WorkshopRequestOp::kAssign));
		CHECK(std::string{ OpName(WorkshopRequestOp::kAssign) } == "assign");
	}
	// An assignment's answer: applied with the piece the settler was given, or refused with one of its own reasons.
	for (const auto type : { MT::kReportWorkshopAnswer, MT::kWorkshopAnswer }) {
		for (const auto why : { WorkshopAnswer::Why::kApplied, WorkshopAnswer::Why::kNoSuchSettler, WorkshopAnswer::Why::kNotAssignable }) {
			const bool           applied = why == WorkshopAnswer::Why::kApplied;
			const WorkshopAnswer answer{ 45, 2, WorkshopRequestOp::kAssign, why, REF_A, applied ? RUNTIME_REF + 2 : 0u };
			const auto           out = DecodeWorkshopAnswer(Encode(answer, type));
			REQUIRE(out);
			CHECK(*out == answer);
			CHECK(std::string{ Name(why) } != "unknown");
		}
	}
	// A workshop answer: the request's number and whose, applied with the piece made, or refused and why.
	for (const auto type : { MT::kReportWorkshopAnswer, MT::kWorkshopAnswer }) {
		for (const auto why : { WorkshopAnswer::Why::kApplied, WorkshopAnswer::Why::kNotHostOwned, WorkshopAnswer::LAST_WHY }) {
			const bool applied = why == WorkshopAnswer::Why::kApplied;
			const WorkshopAnswer answer{ 41, 2, WorkshopRequestOp::kBuild, why, REF_A, applied ? RUNTIME_REF : 0u };
			const auto           packet = Encode(answer, type);
			CHECK(PeekType(packet) == type);
			const auto out = DecodeWorkshopAnswer(packet);
			REQUIRE(out);
			CHECK(*out == answer);
		}
	}
	{
		// What the host's game lacks is named, or not known.
		for (const auto lacked : { REF_A, 0u }) {
			const WorkshopAnswer lacks{ 41, 0, WorkshopRequestOp::kBuild, WorkshopAnswer::Why::kNoSuchForm, REF_A, lacked };
			const auto           out = DecodeWorkshopAnswer(Encode(lacks, MT::kWorkshopAnswer));
			REQUIRE(out);
			CHECK(*out == lacks);
		}
		// An unknown reason, no number, an applied answer naming no piece, or any other refusal naming one, is refused.
		const WorkshopAnswer good{ 41, 2, WorkshopRequestOp::kBuild, WorkshopAnswer::Why::kApplied, REF_A, RUNTIME_REF };
		auto                 packet = Encode(good, MT::kWorkshopAnswer);
		CHECK(DecodeWorkshopAnswer(packet));
		packet[1 + 4 + 4 + 1] = std::to_underlying(WorkshopAnswer::LAST_WHY) + 1;
		CHECK(!DecodeWorkshopAnswer(packet));
		auto bad = good;
		bad.seq = 0;
		CHECK(!DecodeWorkshopAnswer(Encode(bad, MT::kWorkshopAnswer)));
		bad = good;
		bad.refId = 0;
		CHECK(!DecodeWorkshopAnswer(Encode(bad, MT::kWorkshopAnswer)));
		bad = good;
		bad.why = WorkshopAnswer::Why::kHostAway;
		CHECK(!DecodeWorkshopAnswer(Encode(bad, MT::kWorkshopAnswer)));
		bad.refId = 0;
		CHECK(DecodeWorkshopAnswer(Encode(bad, MT::kWorkshopAnswer)));
	}
	{
		// An unknown reason, or damage outside 0..1, is refused.
		auto packet = Encode(DamageAnswer{ REF_A, 1, 2, DamageAnswer::Why::kApplied, 0.5f }, MT::kDamageAnswer);
		packet[1 + 4 + 4 + 4] = std::to_underlying(DamageAnswer::LAST_WHY) + 1;
		CHECK(!DecodeDamageAnswer(packet));
		CHECK(!DecodeDamageAnswer(Encode(DamageAnswer{ REF_A, 1, 2, DamageAnswer::Why::kApplied, 1.5f }, MT::kDamageAnswer)));
		CHECK(!DecodeDamageAnswer(Encode(DamageAnswer{ REF_A, 1, 2, DamageAnswer::Why::kApplied, -0.5f }, MT::kDamageAnswer)));
	}
	for (const auto type : { MT::kReportPickup, MT::kRefPickedUp }) {
		const auto packet = Encode(RefPickedUp{ REF_B }, type);
		CHECK(PeekType(packet) == type);
		const auto out = DecodeRefPickedUp(packet);
		REQUIRE(out);
		CHECK(out->refId == REF_B);
		CHECK(out->playerId == 0);
		CHECK(!out->placed);
	}
}

TEST("protocol: RefPickedUp carries its picker and where the item lay")
{
	for (const auto type : { MT::kReportPickup, MT::kRefPickedUp }) {
		// No place: the ID, the picker and a byte saying so.
		const RefPickedUp bare{ REF_B, 7 };
		const auto        barePacket = Encode(bare, type);
		CHECK(barePacket.size() == 1u + 4 + 4 + 1);
		const auto bareOut = DecodeRefPickedUp(barePacket);
		REQUIRE(bareOut);
		CHECK(*bareOut == bare);

		// Outside (a worldspace) and inside (an interior cell), with the position.
		for (const RefPickedUp placed : { RefPickedUp{ REF_A, 2, true, 0, 0x0000003C, { 1024.5f, -2048.25f, 64.0f } },
				 RefPickedUp{ REF_B, 9, true, 0x0001A2B3, 0, { -12.0f, 3.5f, -900.0f } } }) {
			const auto packet = Encode(placed, type);
			CHECK(PeekType(packet) == type);
			CHECK(packet.size() == 1u + 4 + 4 + 1 + 4 + 4 + 12);
			const auto out = DecodeRefPickedUp(packet);
			REQUIRE(out);
			CHECK(*out == placed);
		}
	}

	const auto refused = [](const RefPickedUp& a_msg) { return !DecodeRefPickedUp(Encode(a_msg, MT::kReportPickup)); };
	// A place is an interior cell or a worldspace: never both, never neither.
	CHECK(refused(RefPickedUp{ REF_A, 0, true, 0x0001A2B3, 0x0000003C, { 1.0f, 2.0f, 3.0f } }));
	CHECK(refused(RefPickedUp{ REF_A, 0, true, 0, 0, { 1.0f, 2.0f, 3.0f } }));
	// At a position the world can hold.
	CHECK(refused(RefPickedUp{ REF_A, 0, true, 0, 0x0000003C, { std::numeric_limits<float>::quiet_NaN(), 2.0f, 3.0f } }));
	CHECK(refused(RefPickedUp{ REF_A, 0, true, 0, 0x0000003C, { 1.0f, std::numeric_limits<float>::infinity(), 3.0f } }));
	CHECK(refused(RefPickedUp{ REF_A, 0, true, 0, 0x0000003C, { 1.0f, 2.0f, 2.0e6f } }));

	auto packet = Encode(RefPickedUp{ REF_A, 4, true, 0, 0x0000003C, { 1.0f, 2.0f, 3.0f } }, MT::kRefPickedUp);
	// A place byte other than 0 or 1, a place cut short, or bytes after it.
	auto badFlag = packet;
	badFlag[1 + 4 + 4] = 2;
	CHECK(!DecodeRefPickedUp(badFlag));
	auto cut = packet;
	cut.pop_back();
	CHECK(!DecodeRefPickedUp(cut));
	auto longer = packet;
	longer.push_back(0);
	CHECK(!DecodeRefPickedUp(longer));
	// The old pickup, an ID alone, is no longer one.
	CHECK(!DecodeRefPickedUp(std::vector<std::uint8_t>(packet.begin(), packet.begin() + 5)));
}

TEST("protocol: ContainerChange and IndexedContainerChange round trip")
{
	const auto change = DecodeContainerChange(Encode(ContainerChange{ REF_A, 0x0000000F, -MAX_ITEM_COUNT }, MT::kReportContainer));
	REQUIRE(change);
	CHECK(change->container == REF_A);
	CHECK(change->item == 0x0000000F);
	CHECK(change->count == -MAX_ITEM_COUNT);

	const auto indexed = DecodeIndexedContainerChange(Encode(IndexedContainerChange{ 0xFFFFFFF0, 3, { REF_B, 0x00012345, 99 } }));
	REQUIRE(indexed);
	CHECK(indexed->index == 0xFFFFFFF0);
	CHECK(indexed->playerId == 3);
	CHECK(indexed->change.container == REF_B);
	CHECK(indexed->change.item == 0x00012345);
	CHECK(indexed->change.count == 99);
}

TEST("protocol: RefState round trips every value")
{
	for (const auto type : { MT::kReportRefState, MT::kRefStateChanged }) {
		for (std::uint8_t open = 0; open <= RefState::kUnknown; ++open) {
			for (std::uint8_t locked = 0; locked <= RefState::kUnknown; ++locked) {
				const RefState in{ REF_A, open, locked };
				const auto     out = DecodeRefState(Encode(in, type));
				REQUIRE(out);
				CHECK(*out == in);
			}
		}
	}
}

TEST("protocol: Equipment round trips")
{
	for (const auto type : { MT::kEquipment, MT::kPlayerEquipment }) {
		Equipment in{ 8, {} };
		for (std::uint32_t i = 0; i < MAX_EQUIPMENT; ++i) {
			in.items.push_back(0x00010000 + i);
		}
		const auto out = DecodeEquipment(Encode(in, type));
		REQUIRE(out);
		CHECK(out->playerId == 8);
		CHECK(out->items == in.items);

		const auto none = DecodeEquipment(Encode(Equipment{ 8, {} }, type));
		REQUIRE(none);
		CHECK(none->items.empty());
		CHECK(none->mods.empty());
	}
}

TEST("protocol: Equipment carries the mods on each item, and only for items it lists")
{
	for (const auto type : { MT::kEquipment, MT::kPlayerEquipment }) {
		Equipment in{ 8, { 0x0000DF42, 0x0001EED7, 0x0000E27B }, {} };
		in.mods.push_back({ 0x0000DF42, 3, { { 0x0004F21D, 0, 0 }, { 0x0004F21F, 1, 2 }, { 0x0004F221, 2, 255 } } });
		in.mods.push_back({ 0x0001EED7, 0xFFFF, {} });  // an instance extra with nothing on it
		ItemMods full{ 0x0000E27B, 7, {} };
		for (std::uint32_t i = 0; i < MAX_ITEM_MODS; ++i) {
			full.mods.push_back({ 0x00050000 + i, static_cast<std::uint8_t>(i), 0 });
		}
		in.mods.push_back(full);
		const auto out = DecodeEquipment(Encode(in, type));
		REQUIRE(out);
		CHECK(*out == in);
	}

	// Left off on encode: the mods of an item not in the list (or one cut off it), a second entry for an item, and mods
	// past the limit.
	Equipment extra{ 1, { 0x0000DF42 }, {} };
	extra.mods.push_back({ 0x0000DF42, 0, { { 0x0004F21D, 0, 0 } } });
	extra.mods.push_back({ 0x0000DF42, 0, { { 0x0004F21F, 0, 0 } } });
	extra.mods.push_back({ 0x0000E27B, 0, { { 0x0004F21F, 0, 0 } } });
	extra.mods[0].mods.resize(MAX_ITEM_MODS + 3, { 0x0004F21D, 0, 0 });
	const auto trimmed = DecodeEquipment(Encode(extra, MT::kEquipment));
	REQUIRE(trimmed);
	REQUIRE(trimmed->mods.size() == 1);
	CHECK(trimmed->mods[0].item == 0x0000DF42);
	CHECK(trimmed->mods[0].mods.size() == MAX_ITEM_MODS);
	Equipment cut{ 1, std::vector<std::uint32_t>(MAX_EQUIPMENT, 0x00011111), {} };
	cut.items.push_back(0x0000DF42);
	cut.mods.push_back({ 0x0000DF42, 0, { { 0x0004F21D, 0, 0 } } });
	const auto cutOut = DecodeEquipment(Encode(cut, MT::kEquipment));
	REQUIRE(cutOut);
	CHECK(cutOut->mods.empty());

	// Rejected on the wire: mods for an item the list doesn't name, a second entry for an item, too many mods, and an
	// entry cut short.
	const auto wire = [](std::uint32_t a_item, int a_entries, std::uint8_t a_modCount, int a_modsWritten) {
		Writer w{ MT::kPlayerEquipment };
		w.U32(1);
		w.U8(1);
		w.U32(0x0000DF42);
		w.U8(static_cast<std::uint8_t>(a_entries));
		for (int e = 0; e < a_entries; ++e) {
			w.U32(a_item);
			w.U16(0);
			w.U8(a_modCount);
			for (int m = 0; m < a_modsWritten; ++m) {
				w.U32(0x0004F21D);
				w.U8(0);
				w.U8(0);
			}
		}
		return w.Data();
	};
	CHECK(DecodeEquipment(wire(0x0000DF42, 1, 2, 2)));
	CHECK(!DecodeEquipment(wire(0x0000E27B, 1, 2, 2)));
	CHECK(!DecodeEquipment(wire(0x0000DF42, 2, 1, 1)));
	CHECK(!DecodeEquipment(wire(0x0000DF42, 1, static_cast<std::uint8_t>(MAX_ITEM_MODS + 1), MAX_ITEM_MODS + 1)));
	CHECK(!DecodeEquipment(wire(0x0000DF42, 1, 3, 2)));
	// The list as an older build sent it, without the mods count: refused rather than read short (a different protocol
	// version is turned away at hello anyway).
	Writer old{ MT::kPlayerEquipment };
	old.U32(1);
	old.U8(1);
	old.U32(0x0000DF42);
	CHECK(!DecodeEquipment(old.Data()));
}

TEST("protocol: actor claim, release and owner lists round trip")
{
	const std::vector<ActorClaim> claims{ { REF_A, ClaimReason::kUnowned }, { REF_B, ClaimReason::kInteract }, { 0x00033333, ClaimReason::kCompanion, true } };
	const auto                    c = DecodeClaims(Encode(claims));
	REQUIRE(c);
	REQUIRE(c->size() == 3);
	for (std::size_t i = 0; i < 3; ++i) {
		CHECK((*c)[i].refId == claims[i].refId);
		CHECK((*c)[i].reason == claims[i].reason);
		CHECK((*c)[i].essential == claims[i].essential);
	}

	const std::vector<std::uint32_t> released{ REF_A, REF_B, 7 };
	const auto                       r = DecodeRelease(EncodeRelease(released));
	REQUIRE(r);
	CHECK(*r == released);

	const std::vector<ActorOwner> owners{ { REF_A, 2 }, { REF_B, 0 } };
	const auto                    o = DecodeOwners(Encode(owners));
	REQUIRE(o);
	REQUIRE(o->size() == 2);
	CHECK((*o)[0].refId == REF_A);
	CHECK((*o)[0].playerId == 2);
	CHECK((*o)[1].refId == REF_B);
	CHECK((*o)[1].playerId == 0);

	const auto empty = DecodeRelease(EncodeRelease({}));
	REQUIRE(empty);
	CHECK(empty->empty());
}

TEST("protocol: an NPC state carries its owner's graph's gait and clip rate, a person's jog and a creature's range alike")
{
	// What NpcSync sends for a jogging person (no rate known for the jog), a running one, and a creature's range.
	for (const auto& [gait, rate] : { std::pair<std::uint8_t, std::uint8_t>{ 1, 0 }, { 2, 69 }, { 10, 0 }, { 255, 255 } }) {
		ActorState in = MakeActorState(3);
		in.flags = kOwnGait | kWeaponDrawn;
		in.speed = 0.0f;  // its graph stands while it is carried
		in.gait = gait;
		in.gaitRate = rate;
		const auto out = DecodeActorStates(Encode(std::vector<ActorState>{ in }, MT::kActorStatesRelay));
		REQUIRE(out);
		REQUIRE(out->size() == 1);
		CHECK(SameActorState(out->front(), in));
	}
	// The layout is unchanged by what the gait means: one state is 45 bytes after the type and count (39 before the
	// owner's clock, sentMs, came; 43 before its life, down or up, came in 0.29; 44 before its aim's turn).
	const auto one = Encode(std::vector<ActorState>{ MakeActorState(0) }, MT::kActorStates);
	const auto two = Encode(std::vector<ActorState>{ MakeActorState(0), MakeActorState(1) }, MT::kActorStates);
	CHECK(two.size() - one.size() == 45);
}

TEST("protocol: ActorStates round trip with both message types")
{
	for (const auto type : { MT::kActorStates, MT::kActorStatesRelay }) {
		std::vector<ActorState> in;
		for (std::uint32_t i = 0; i < MAX_ACTORS_PER_PACKET; ++i) {
			in.push_back(MakeActorState(i));
		}
		// One whose owner's copy aims at nothing, and ones aiming straight up and down; one from an older build that
		// does not say when it was sampled, and one sampled as the owner's clock wraps.
		in[1].aimPitch = NO_AIM;
		in[2].aimPitch = 90;
		in[3].aimPitch = -90;
		in[4].sentMs = 0;
		in[5].sentMs = 0xFFFFFFFFu;
		const auto packet = Encode(in, type);
		CHECK(PeekType(packet) == type);
		const auto out = DecodeActorStates(packet);
		REQUIRE(out);
		REQUIRE(out->size() == in.size());
		for (std::size_t i = 0; i < in.size(); ++i) {
			CHECK(SameActorState((*out)[i], in[i]));
		}
	}
}

TEST("protocol: PlayerHit round trips byPlayer and attacker")
{
	for (const auto type : { MT::kPlayerHit, MT::kPlayerDamaged }) {
		const auto npc = DecodePlayerHit(Encode(PlayerHit{ 2, 33.25f, false, REF_A }, type));
		REQUIRE(npc);
		CHECK(npc->playerId == 2);
		CHECK(npc->damage == 33.25f);
		CHECK(!npc->byPlayer);
		CHECK(npc->attacker == REF_A);

		const auto player = DecodePlayerHit(Encode(PlayerHit{ 3, 0.0f, true, 0 }, type));
		REQUIRE(player);
		CHECK(player->playerId == 3);
		CHECK(player->damage == 0.0f);
		CHECK(player->byPlayer);
		CHECK(player->attacker == 0);
	}
}

TEST("protocol: Shot round trips, for the player and for an NPC")
{
	for (const auto type : { MT::kReportShot, MT::kShotFired }) {
		const auto self = DecodeShot(Encode(Shot{ 4, 0 }, type));
		REQUIRE(self);
		CHECK(self->playerId == 4);
		CHECK(self->refId == 0);

		const auto npc = DecodeShot(Encode(Shot{ 4, REF_B }, type));
		REQUIRE(npc);
		CHECK(npc->refId == REF_B);
		CHECK(npc->action == ShotAction::kShot);
		CHECK(npc->sound == 0);  // none sent: the receiver uses its own copy's gun sound

		// The shooter's gun sound (a keyword sound mapping) arrives as sent, for the player and an NPC.
		const auto sounded = DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0x0012A3B4 }, type));
		REQUIRE(sounded);
		CHECK(sounded->sound == 0x0012A3B4);
		const auto npcSounded = DecodeShot(Encode(Shot{ 4, REF_B, ShotAction::kShot, 0x0100F00D }, type));
		REQUIRE(npcSounded);
		CHECK(npcSounded->refId == REF_B);
		CHECK(npcSounded->sound == 0x0100F00D);

		// A player's own shot says where they aimed as it left and what their gun fires.
		const auto aimed = DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0x0012A3B4, 1.5f, -12, 0x0001F00D }, type));
		REQUIRE(aimed);
		CHECK(ShotHasAim(*aimed));
		CHECK(aimed->sound == 0x0012A3B4);
		CHECK(aimed->heading == 1.5f);
		CHECK(aimed->pitch == -12);
		CHECK(aimed->projectile == 0x0001F00Du);
		for (const std::int8_t pitch : { std::int8_t{ 90 }, std::int8_t{ -90 }, std::int8_t{ 0 } }) {
			const auto steep = DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, 6.28f, pitch, 0 }, type));
			REQUIRE(steep);
			CHECK(steep->pitch == pitch);
			CHECK(steep->heading == 6.28f);
		}
		// None sent (an NPC's shot, a swing, a shot whose aim was not caught): no aim, heading 0, no projectile.
		CHECK(!ShotHasAim(*self));
		CHECK(self->pitch == NO_AIM);
		CHECK(self->heading == 0.0f);
		CHECK(self->projectile == 0u);
		CHECK(!ShotHasAim(*npcSounded));
		// The projectile alone is fine: the aim was not caught, the gun is still known.
		const auto unaimed = DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, 0.0f, NO_AIM, 0x0001F00D }, type));
		REQUIRE(unaimed);
		CHECK(!ShotHasAim(*unaimed));
		CHECK(unaimed->projectile == 0x0001F00Du);

		// A pitch no game packs, a heading no game sends, a heading with no aim: refused.
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, 1.0f, 100, 0 }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, 1.0f, -100, 0 }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, 0.0f, 127, 0 }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, std::numeric_limits<float>::quiet_NaN(), 0, 0 }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, std::numeric_limits<float>::infinity(), 0, 0 }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, 7.5f, 0, 0 }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, -7.5f, 0, 0 }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, 1.0f, NO_AIM, 0 }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, std::numeric_limits<float>::quiet_NaN(), NO_AIM, 0 }, type)));
		// Only a shot has an aim or a projectile: a reload, a throw or an emote with either is refused.
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kReload, 0, 0.0f, 0, 0 }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kThrow, 0, 1.0f, 10, 0 }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kReload, 0, 0.0f, NO_AIM, 0x0001F00D }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kCheer, 0, 0.0f, NO_AIM, 0x0001F00D }, type)));
		// Only a player's own shot: an NPC's with an aim or a projectile is refused, its plain shot with a sound is not.
		CHECK(!DecodeShot(Encode(Shot{ 4, REF_B, ShotAction::kShot, 0, 1.0f, 10, 0 }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, REF_B, ShotAction::kShot, 0, 0.0f, NO_AIM, 0x0001F00D }, type)));
		CHECK(DecodeShot(Encode(Shot{ 4, REF_B, ShotAction::kShot, 0x0100F00D }, type)));
		// A projectile our game made at runtime (0xFF......) names something else in every game: no game sends one.
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, 1.0f, 10, 0xFF000801 }, type)));
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, 0.0f, NO_AIM, 0xFF000000 }, type)));
		CHECK(DecodeShot(Encode(Shot{ 4, 0, ShotAction::kShot, 0, 1.0f, 10, 0xFE00A123 }, type)));  // a light plugin's is fine
		CHECK(IsDataFileForm(0x0001F00D));
		CHECK(!IsDataFileForm(0xFF000801));
		CHECK(!IsDataFileForm(0));

		for (const auto action : { ShotAction::kReload, ShotAction::kAimStart, ShotAction::kAimStop, ShotAction::kLightOn, ShotAction::kLightOff, ShotAction::kPoint, ShotAction::kCheer, ShotAction::kClap, ShotAction::kThrow, ShotAction::kDrinkStart,
			 ShotAction::kDrinkStop, ShotAction::kHugRight, ShotAction::kHugLeft, ShotAction::kHighFive, ShotAction::kHandLeft, ShotAction::kHandRight, ShotAction::kLetGo, ShotAction::kEmoteFirst, ShotAction::kEmoteLast, ShotAction::kEmoteUp, ShotAction::kEmoteOver }) {
			const auto other = DecodeShot(Encode(Shot{ 4, 0, action }, type));
			REQUIRE(other);
			CHECK(other->action == action);
		}
		CHECK(!DecodeShot(Encode(Shot{ 4, 0, ShotAction::kMax + 1 }, type)));  // an action we don't know
	}
}

TEST("protocol: PlayerStatus round trips the downed, opening, light and power armor flags")
{
	for (const auto type : { MT::kReportStatus, MT::kPlayerStatus }) {
		for (const bool downed : { false, true }) {
			for (const bool opening : { false, true }) {
				const bool         light = downed != opening;
				const bool         armor = downed && opening;
				const PlayerStatus in{ 5, 0x0001D5E0, 0x0001A2B3, 100, 65535, downed, opening, light, armor, armor ? 0x0017F6E4u : 0u, armor ? REF_B : 0u };
				const auto         packet = Encode(in, type);
				// downed is bit 0, opening bit 1, the Pip-Boy light bit 2 and power armor bit 3 of the flags byte, then the
				// frame base, the frame reference, the menu (protocol 48), and the difficulty and its multiplier (protocol 57).
				CHECK(packet[packet.size() - 17] == ((downed ? 1 : 0) | (opening ? 2 : 0) | (light ? 4 : 0) | (armor ? 8 : 0)));
				const auto out = DecodePlayerStatus(packet);
				REQUIRE(out);
				CHECK(*out == in);
			}
		}
	}
}

TEST("protocol: PlayerStatus reads only the flag bits it knows")
{
	Writer w{ MT::kPlayerStatus };
	w.U32(1);
	w.U32(2);
	w.U32(3);
	w.U8(50);
	w.U16(10);
	w.U8(0xCE);  // opening set, downed clear, unknown bits set (bit 4, a parked frame, and bit 5, a seat, would have their fields follow)
	w.U32(0);  // no frame
	w.U32(0);  // no frame reference
	w.U8(MenuKind::kNone);
	w.U8(NO_DIFFICULTY);  // protocol 57: the game's difficulty and its legendary chance multiplier
	w.U16(0);
	w.U32(0);  // protocol 86: no talk partner
	const auto out = DecodePlayerStatus(w.Data());
	REQUIRE(out);
	CHECK(!out->downed);
	CHECK(out->opening);
	CHECK(out->powerArmor);  // bit 3 is power armor now
}

TEST("protocol: PlayerStatus carries the kind of menu the player is in, and refuses a kind it doesn't know")
{
	for (const auto type : { MT::kReportStatus, MT::kPlayerStatus }) {
		for (std::uint8_t menu = MenuKind::kNone; menu <= MenuKind::kMax; ++menu) {
			PlayerStatus in{ 5, 0x0001D5E0, 0x0001A2B3, 60, 12 };
			in.light = true;
			in.menu = menu;
			const auto packet = Encode(in, type);
			CHECK(packet[packet.size() - 8] == menu);  // after the seat, before the difficulty, its multiplier (protocol 57) and the talk partner (86)
			const auto out = DecodePlayerStatus(packet);
			REQUIRE(out);
			CHECK(*out == in);
			// With a seat its fields come first, and the menu after them.
			in.seat = Seat{ .ref = 0, .base = 0x000DF45C, .x = 1.0f, .y = 2.0f, .z = 3.0f };
			const auto seated = DecodePlayerStatus(Encode(in, type));
			REQUIRE(seated);
			CHECK(*seated == in);
		}
		PlayerStatus bad{ 5 };
		bad.menu = MenuKind::kMax + 1;
		CHECK(!DecodePlayerStatus(Encode(bad, type)));
		bad.menu = 0xFF;
		CHECK(!DecodePlayerStatus(Encode(bad, type)));
		// A status from before protocol 48 (no menu byte) is cut short: refused, not read past its end.
		auto old = Encode(PlayerStatus{ 5 }, type);
		old.pop_back();
		CHECK(!DecodePlayerStatus(old));
	}
}

TEST("protocol: WorldTime, Ping, Heartbeat, XpGain round trip")
{
	for (const auto type : { MT::kReportTime, MT::kWorldTime }) {
		const auto t = DecodeWorldTime(Encode(WorldTime{ 3, 23.5f, 1234.5f, 0x3C, 0x0001F2A3, 0x001C3D5E, 0.375f, 0x0002A1B2, -81234.5f, 90876.25f }, type));
		REQUIRE(t);
		CHECK(t->playerId == 3);
		CHECK(t->gameHour == 23.5f);
		CHECK(t->daysPassed == 1234.5f);
		CHECK(t->worldspace == 0x3C);
		CHECK(t->weather == 0x0001F2A3);
		CHECK(t->outgoing == 0x001C3D5E);
		CHECK(t->transition == 0.375f);
		CHECK(t->region == 0x0002A1B2);
		CHECK(t->x == -81234.5f);
		CHECK(t->y == 90876.25f);
	}
	for (const auto type : { MT::kPing, MT::kPinged }) {
		const auto p = DecodePing(Encode(Ping{ 6, 0x0001A2B3, 0, -1.5f, 2.5f, -3.5f }, type));
		REQUIRE(p);
		CHECK(p->playerId == 6);
		CHECK(p->cell == 0x0001A2B3);
		CHECK(p->worldspace == 0);
		CHECK(p->x == -1.5f);
		CHECK(p->y == 2.5f);
		CHECK(p->z == -3.5f);
	}
	for (const auto type : { MT::kHeartbeat, MT::kHeartbeatAck }) {
		const auto h = DecodeHeartbeat(Encode(Heartbeat{ 0xCAFEBABE }, type));
		REQUIRE(h);
		CHECK(h->token == 0xCAFEBABE);
	}
	for (const auto type : { MT::kReportXp, MT::kPartyXp }) {
		const auto x = DecodeXpGain(Encode(XpGain{ 2, 12.75f }, type));
		REQUIRE(x);
		CHECK(x->playerId == 2);
		CHECK(x->xp == 12.75f);
	}
}

TEST("protocol: Line round trips for the player and for an NPC")
{
	for (const auto type : { MT::kReportLine, MT::kLineSpoken }) {
		const auto npc = DecodeLine(Encode(Line{ 2, REF_A, "Hey, you got a minute?" }, type));
		REQUIRE(npc);
		CHECK(npc->info == 0);
		CHECK(npc->response == 0);
		CHECK(npc->voiceType == 0);
		const auto voiced = DecodeLine(Encode(Line{ 2, REF_A, "Hey, you got a minute?", 0x0005E686, 2, 0x0002F7A1 }, type));
		REQUIRE(voiced);
		CHECK(voiced->info == 0x0005E686);
		CHECK(voiced->response == 2);
		CHECK(voiced->voiceType == 0x0002F7A1);
		CHECK(voiced->text == "Hey, you got a minute?");
		const auto own = DecodeLine(Encode(Line{ 2, 0, "Hi", 0x000A1B2C, 255 }, type));  // a player's own line, its voice type left to the hearer
		REQUIRE(own);
		CHECK(own->info == 0x000A1B2C);
		CHECK(own->response == 255);
		CHECK(own->voiceType == 0);
		CHECK(npc->playerId == 2);
		CHECK(npc->speaker == REF_A);
		CHECK(npc->text == "Hey, you got a minute?");

		const auto self = DecodeLine(Encode(Line{ 2, 0, "Hi" }, type));
		REQUIRE(self);
		CHECK(self->speaker == 0);
		CHECK(self->text == "Hi");
	}
}

TEST("protocol: Markers round trip")
{
	for (const auto type : { MT::kReportMarkers, MT::kMarkersFound }) {
		MarkersFound in{ 0, {} };
		for (std::uint32_t i = 0; i < MAX_MARKERS_PER_PACKET; ++i) {
			in.markers.push_back({ 0x00010000 + i, static_cast<std::uint8_t>(1 + i % 3) });
		}
		const auto out = DecodeMarkers(Encode(in, type));
		REQUIRE(out);
		CHECK(out->playerId == 0);
		REQUIRE(out->markers.size() == in.markers.size());
		for (std::size_t i = 0; i < in.markers.size(); ++i) {
			CHECK(out->markers[i].refId == in.markers[i].refId);
			CHECK(out->markers[i].flags == in.markers[i].flags);
		}
	}
}

TEST("protocol: Voice round trips")
{
	for (const auto type : { MT::kVoice, MT::kVoiceRelay }) {
		VoiceData in{ 9, {} };
		for (std::size_t i = 0; i < MAX_VOICE_BYTES; ++i) {
			in.data.push_back(static_cast<std::uint8_t>(i * 7));
		}
		const auto out = DecodeVoice(Encode(in, type));
		REQUIRE(out);
		CHECK(out->playerId == 9);
		CHECK(out->data == in.data);

		const auto one = DecodeVoice(Encode(VoiceData{ 1, { 0 } }, type));
		REQUIRE(one);
		CHECK(one->data == Bytes{ 0 });
	}
}

TEST("protocol: Revive, QuestDone, QuestStage round trip")
{
	for (const auto type : { MT::kRevive, MT::kRevived }) {
		const auto r = DecodeRevive(Encode(Revive{ 77 }, type));
		REQUIRE(r);
		CHECK(r->playerId == 77);
	}
	for (const auto type : { MT::kReportQuestDone, MT::kQuestDone }) {
		const auto q = DecodeQuestDone(Encode(QuestDone{ 3, 0x0001ED86 }, type));
		REQUIRE(q);
		CHECK(q->playerId == 3);
		CHECK(q->quest == 0x0001ED86);
	}
	for (const auto type : { MT::kReportQuestStage, MT::kQuestStage }) {
		const QuestStage in{ 0x0001ED86, 65535, 9 };
		const auto       q = DecodeQuestStage(Encode(in, type));
		REQUIRE(q);
		CHECK(*q == in);
		CHECK(q->playerId == 9);
		CHECK(q->globals.empty());
	}
}

TEST("protocol: a quest stage carries the globals its script reads (the chooser's values), at most MAX_STAGE_GLOBALS, none named 0 and none with a value no global holds")
{
	// Power Play's 8: the enemy gang and the parks' owners, as the chooser's game had them.
	QuestStage in{ 0x01000805, 8, 2 };
	in.globals = { { 0x0100D370, 2.0f }, { 0x0103E418, 1.0f }, { 0x0103E419, 3.0f }, { 0x0103E41A, 0.0f }, { 0x0103E41B, 2.5f }, { 0x0103E41C, -1.0f } };
	for (const auto type : { MT::kReportQuestStage, MT::kQuestStage }) {
		const auto out = DecodeQuestStage(Encode(in, type));
		REQUIRE(out);
		CHECK(*out == in);
		CHECK(out->globals.size() == 6);
		CHECK(out->globals[0].global == 0x0100D370u);
		CHECK(out->globals[0].value == 2.0f);
		CHECK(out->globals[5].value == -1.0f);
	}
	// A bare stage is the old shape with a count of none after it.
	CHECK(Encode(QuestStage{ 0x0001ED86, 10 }, MT::kQuestStage).size() == 1 + 4 + 2 + 4 + 1);
	// More than a stage may carry: the encoder keeps the first MAX_STAGE_GLOBALS; a packet claiming more is refused.
	QuestStage many{ 0x01000805, 8 };
	for (std::uint32_t i = 0; i < MAX_STAGE_GLOBALS + 3; ++i) {
		many.globals.push_back({ 0x01000100 + i, static_cast<float>(i) });
	}
	const auto capped = DecodeQuestStage(Encode(many, MT::kQuestStage));
	REQUIRE(capped);
	CHECK(capped->globals.size() == MAX_STAGE_GLOBALS);
	CHECK(capped->globals.back().global == 0x01000100u + MAX_STAGE_GLOBALS - 1);
	Writer claims{ MT::kQuestStage };
	claims.U32(0x01000805);
	claims.U16(8);
	claims.U32(0);
	claims.U8(static_cast<std::uint8_t>(MAX_STAGE_GLOBALS + 1));
	for (std::uint32_t i = 0; i < MAX_STAGE_GLOBALS + 1; ++i) {
		claims.U32(0x01000100 + i);
		claims.F32(1.0f);
	}
	CHECK(!DecodeQuestStage(claims.Data()));
	// A global named 0 is none; a value that isn't finite is no global's.
	CHECK(!DecodeQuestStage(Encode(QuestStage{ 0x01000805, 8, 0, { { 0, 1.0f } } }, MT::kQuestStage)));
	CHECK(!DecodeQuestStage(Encode(QuestStage{ 0x01000805, 8, 0, { { 0x0100D370, std::numeric_limits<float>::quiet_NaN() } } }, MT::kQuestStage)));
	CHECK(!DecodeQuestStage(Encode(QuestStage{ 0x01000805, 8, 0, { { 0x0100D370, std::numeric_limits<float>::infinity() } } }, MT::kQuestStage)));
	// A count larger than the data, and a global cut short.
	Writer cut{ MT::kQuestStage };
	cut.U32(0x01000805);
	cut.U16(8);
	cut.U32(0);
	cut.U8(2);
	cut.U32(0x0100D370);
	cut.F32(2.0f);
	CHECK(!DecodeQuestStage(cut.Data()));
	const auto whole = Encode(in, MT::kQuestStage);
	CHECK(!DecodeQuestStage(std::span<const std::uint8_t>{ whole.data(), whole.size() - 2 }));
}

TEST("protocol: a world state carries each stage's globals after its stages, once each in order, and refuses a tail that names a stage twice, out of order, past the end or with none")
{
	WorldState w;
	w.questStages = { { 0x0001ED86, 10 }, { 0x01000804, 500, 0, { { 0x0100880C, 1.0f }, { 0x0100880D, 3.0f }, { 0x0100880E, 2.0f } } }, { 0x0002A1B2, 30 },
		{ 0x01000805, 255, 0, { { 0x0100D370, 2.0f } } } };
	const auto out = DecodeWorldState(Encode(w));
	REQUIRE(out);
	CHECK(out->questStages == w.questStages);
	REQUIRE(out->questStages.size() == 4);
	CHECK(out->questStages[0].globals.empty());
	CHECK(out->questStages[1].globals.size() == 3);
	CHECK(out->questStages[2].globals.empty());
	CHECK(out->questStages[3].globals.size() == 1);

	// The tail by hand, after two stages: a count of stages that carry any, then each one's index and globals.
	const auto packet = [](auto a_tail) {
		Writer p{ MT::kWorldState };
		p.U32(0);  // dead actors
		p.U32(0);  // first container index
		p.U32(0);  // container changes
		p.U32(0);  // picked up
		p.U32(0);  // ref states
		p.U32(2);  // quest stages
		p.U32(0x0001ED86);
		p.U16(10);
		p.U32(0x01000805);
		p.U16(8);
		a_tail(p);
		p.U32(0);  // locks' marks
		p.U32(0);  // who died in raids
		return p.Data();
	};
	const auto one = [](Writer& a_p, std::uint32_t a_index) {
		a_p.U32(a_index);
		a_p.U8(1);
		a_p.U32(0x0100D370);
		a_p.F32(2.0f);
	};
	const auto good = DecodeWorldState(packet([&](Writer& a_p) { a_p.U32(1); one(a_p, 1); }));
	REQUIRE(good);
	REQUIRE(good->questStages.size() == 2);
	CHECK(good->questStages[0].globals.empty());
	CHECK((good->questStages[1].globals == std::vector<StageGlobal>{ { 0x0100D370, 2.0f } }));
	const auto both = DecodeWorldState(packet([&](Writer& a_p) { a_p.U32(2); one(a_p, 0); one(a_p, 1); }));
	REQUIRE(both);
	CHECK(both->questStages[0].globals.size() == 1);
	CHECK(both->questStages[1].globals.size() == 1);
	CHECK(!DecodeWorldState(packet([&](Writer&) {})));                                                   // no tail: an older wire's
	CHECK(!DecodeWorldState(packet([&](Writer& a_p) { a_p.U32(3); one(a_p, 0); one(a_p, 1); one(a_p, 1); })));  // more than the stages
	CHECK(!DecodeWorldState(packet([&](Writer& a_p) { a_p.U32(1); one(a_p, 2); })));                         // past the end
	CHECK(!DecodeWorldState(packet([&](Writer& a_p) { a_p.U32(2); one(a_p, 1); one(a_p, 0); })));            // out of order
	CHECK(!DecodeWorldState(packet([&](Writer& a_p) { a_p.U32(2); one(a_p, 1); one(a_p, 1); })));            // twice
	CHECK(!DecodeWorldState(packet([&](Writer& a_p) { a_p.U32(1); a_p.U32(1); a_p.U8(0); })));               // listed with none
	CHECK(!DecodeWorldState(packet([&](Writer& a_p) { a_p.U32(1); a_p.U32(1); a_p.U8(1); a_p.U32(0); a_p.F32(1.0f); })));  // a global named 0
	CHECK(!DecodeWorldState(packet([&](Writer& a_p) { a_p.U32(1); a_p.U32(1); })));                          // cut short
	// The encoder lists only the stages that carry any, so a state with none has an empty tail.
	WorldState bare;
	bare.questStages = { { 0x0001ED86, 10 } };
	const auto bareBytes = Encode(bare);
	CHECK(bareBytes.size() == 1 + 4 * 5 + 4 + 6 + 4 + 4 + 4);  // (the last two: no locks' marks, nobody dead in a raid)
	REQUIRE(DecodeWorldState(bareBytes));
	CHECK(DecodeWorldState(bareBytes)->questStages[0].globals.empty());
}

TEST("protocol: WorldState round trips, with container indices and player IDs")
{
	const auto in = MakeWorldState();
	const auto out = DecodeWorldState(Encode(in));
	REQUIRE(out);
	CHECK(out->deadActors == in.deadActors);
	CHECK(out->containerFirstIndex == in.containerFirstIndex);
	REQUIRE(out->containerChanges.size() == in.containerChanges.size());
	for (std::size_t i = 0; i < in.containerChanges.size(); ++i) {
		const auto& a = out->containerChanges[i];
		const auto& b = in.containerChanges[i];
		CHECK(a.index == in.containerFirstIndex + i);  // indices aren't sent: numbered from the first
		CHECK(a.playerId == b.playerId);
		CHECK(a.change.container == b.change.container);
		CHECK(a.change.item == b.change.item);
		CHECK(a.change.count == b.change.count);
	}
	CHECK(out->pickedUp == in.pickedUp);
	CHECK(out->refStates == in.refStates);
	CHECK(out->questStages == in.questStages);

	const auto empty = DecodeWorldState(Encode(WorldState{}));
	REQUIRE(empty);
	CHECK(empty->deadActors.empty());
	CHECK(empty->containerChanges.empty());
	CHECK(empty->pickedUp.empty());
	CHECK(empty->refStates.empty());
	CHECK(empty->questStages.empty());
}

TEST("protocol: WorldState container indices are numbered from containerFirstIndex, not from what the sender put in")
{
	WorldState in;
	in.containerFirstIndex = 50;
	in.containerChanges = { { 999, 1, { REF_A, 1, 1 } }, { 3, 2, { REF_A, 1, 1 } } };
	const auto out = DecodeWorldState(Encode(in));
	REQUIRE(out);
	REQUIRE(out->containerChanges.size() == 2);
	CHECK(out->containerChanges[0].index == 50);
	CHECK(out->containerChanges[1].index == 51);
}

// ---- validation ----------------------------------------------------------------

TEST("protocol: IsShareableRef excludes 0, the player and runtime references")
{
	CHECK(!IsShareableRef(0));
	CHECK(!IsShareableRef(PLAYER_REF_ID));
	CHECK(!IsShareableRef(RUNTIME_REF));
	CHECK(!IsShareableRef(0xFF000000));
	CHECK(!IsShareableRef(0xFFFFFFFF));
	CHECK(IsShareableRef(1));
	CHECK(IsShareableRef(0x15));
	CHECK(IsShareableRef(REF_A));
	CHECK(IsShareableRef(0xFE000800));  // light plugin space
}

TEST("protocol: strings are truncated to their maximum on encode")
{
	Hello hello = MakeHello();
	hello.name = Text(MAX_NAME_LENGTH + 10, 'n');
	hello.password = Text(MAX_PASSWORD_LENGTH + 10, 'p');
	const auto h = DecodeHello(Encode(hello));
	REQUIRE(h);
	CHECK(h->name == Text(MAX_NAME_LENGTH, 'n'));
	CHECK(h->password == Text(MAX_PASSWORD_LENGTH, 'p'));
	CHECK(h->identity == hello.identity);  // fields after the strings are still in place

	const auto r = DecodeReject(Encode(Reject{ Text(1000, 'r') }));
	REQUIRE(r);
	CHECK(r->reason == Text(MAX_REASON_LENGTH, 'r'));

	const auto j = DecodePlayerJoined(Encode(PlayerJoined{ 1, Text(300, 'j'), 5 }));
	REQUIRE(j);
	CHECK(j->name == Text(MAX_NAME_LENGTH, 'j'));
	CHECK(j->appearance == 5);

	const auto l = DecodeLine(Encode(Line{ 1, 0, Text(MAX_LINE_LENGTH + 50, 'l') }, MT::kReportLine));
	REQUIRE(l);
	CHECK(l->text == Text(MAX_LINE_LENGTH, 'l'));

	const auto exact = DecodeLine(Encode(Line{ 1, 0, Text(MAX_LINE_LENGTH, 'e') }, MT::kReportLine));
	REQUIRE(exact);
	CHECK(exact->text.size() == MAX_LINE_LENGTH);
}

TEST("protocol: strings longer than their maximum on the wire are rejected")
{
	Writer hello{ MT::kHello };
	hello.U32(MAGIC);
	hello.U16(HELLO_NUMBER);
	hello.Str(VersionCheck::OWN, VersionCheck::MAX_LENGTH);
	hello.U32(0);
	hello.U8(static_cast<std::uint8_t>(MAX_NAME_LENGTH + 1));
	for (std::size_t i = 0; i <= MAX_NAME_LENGTH; ++i) {
		hello.U8('a');
	}
	hello.U8(0);  // password
	hello.U32(0);
	hello.U64(0);
	hello.U32(0);
	hello.U64(0);
	CHECK(!DecodeHello(hello.Data()));

	Writer reject{ MT::kReject };
	reject.U8(static_cast<std::uint8_t>(MAX_REASON_LENGTH + 1));
	for (std::size_t i = 0; i <= MAX_REASON_LENGTH; ++i) {
		reject.U8('a');
	}
	CHECK(!DecodeReject(reject.Data()));

	Writer junk{ MT::kReject };  // control characters in a reason are dropped before anyone sees it
	junk.U8(4);
	junk.U8('o'), junk.U8('k'), junk.U8('\n'), junk.U8(0);
	REQUIRE(DecodeReject(junk.Data()));
	CHECK(DecodeReject(junk.Data())->reason == "ok");

	Writer line{ MT::kLineSpoken };
	line.U32(1);
	line.U32(0);
	line.U8(static_cast<std::uint8_t>(MAX_LINE_LENGTH + 1));
	for (std::size_t i = 0; i <= MAX_LINE_LENGTH; ++i) {
		line.U8('a');
	}
	CHECK(!DecodeLine(line.Data()));
}

TEST("protocol: Line rejects empty text and speakers that aren't shared")
{
	CHECK(!DecodeLine(Encode(Line{ 1, 0, "" }, MT::kReportLine)));
	CHECK(!DecodeLine(Encode(Line{ 1, REF_A, "" }, MT::kLineSpoken)));
	CHECK(!DecodeLine(Encode(Line{ 1, PLAYER_REF_ID, "hi" }, MT::kReportLine)));
	// A spawn id names an NPC the sender's game made and shares (protocol 63); the one runtime id no spawn has does not.
	CHECK(DecodeLine(Encode(Line{ 1, RUNTIME_REF, "hi" }, MT::kReportLine)));
	CHECK(!DecodeLine(Encode(Line{ 1, 0xFF000000, "hi" }, MT::kReportLine)));
}

TEST("protocol: Line names its recording whole or not at all")
{
	CHECK(!DecodeLine(Encode(Line{ 1, REF_A, "hi", 0x0002A2B3, 0 }, MT::kReportLine)));                 // an info with no response
	CHECK(!DecodeLine(Encode(Line{ 1, REF_A, "hi", 0, 1 }, MT::kReportLine)));                          // a response with no info
	CHECK(!DecodeLine(Encode(Line{ 1, REF_A, "hi", 0, 0, 0x0002F7A1 }, MT::kLineSpoken)));             // a voice with no line
	CHECK(!DecodeLine(Encode(Line{ 1, REF_A, "hi", RUNTIME_REF, 1 }, MT::kReportLine)));                // a line made at runtime
	CHECK(!DecodeLine(Encode(Line{ 1, REF_A, "hi", 0x0002A2B3, 1, RUNTIME_REF }, MT::kLineSpoken)));    // a voice made at runtime
	CHECK(!DecodeLine(Encode(Line{ 1, REF_A, "hi", PLAYER_REF_ID, 1 }, MT::kReportLine)));
	CHECK(DecodeLine(Encode(Line{ 1, REF_A, "hi", 0x0002A2B3, 1, 0x0002F7A1 }, MT::kLineSpoken)));

	Writer old{ MT::kLineSpoken };  // a line as protocol 30 sent it (the topic and nothing more) is refused
	old.U32(1);
	old.U32(REF_A);
	old.U8(2);
	old.U8('h'), old.U8('i');
	old.U32(0x0005E686);
	CHECK(!DecodeLine(old.Data()));
}

TEST("protocol: PlayerStatus health over 100 is rejected")
{
	CHECK(DecodePlayerStatus(Encode(PlayerStatus{ 1, 0, 0, 0, 1 }, MT::kReportStatus)));
	CHECK(DecodePlayerStatus(Encode(PlayerStatus{ 1, 0, 0, 100, 1 }, MT::kReportStatus)));
	CHECK(!DecodePlayerStatus(Encode(PlayerStatus{ 1, 0, 0, 101, 1 }, MT::kReportStatus)));
	CHECK(!DecodePlayerStatus(Encode(PlayerStatus{ 1, 0, 0, 255, 1 }, MT::kPlayerStatus)));
}

TEST("protocol: PlayerStatus frame reference is one every game shares, a spawn id, or none")
{
	PlayerStatus status{ 1, 0, 0, 100, 1, false, false, false, true, 0x0017F6E4, REF_A };
	CHECK(DecodePlayerStatus(Encode(status, MT::kReportStatus)));
	status.powerArmorFrameRef = 0;  // a frame made in their game
	CHECK(DecodePlayerStatus(Encode(status, MT::kReportStatus)));
	status.powerArmorFrameRef = RUNTIME_REF;  // a spawn id: a friend's frame lent to them (FrameLending)
	const auto lent = DecodePlayerStatus(Encode(status, MT::kReportStatus));
	REQUIRE(lent);
	CHECK(lent->powerArmorFrameRef == RUNTIME_REF);
	status.powerArmorFrameRef = 0xFF000000;  // the runtime range's first id: no spawn's
	CHECK(!DecodePlayerStatus(Encode(status, MT::kReportStatus)));
	status.powerArmorFrameRef = PLAYER_REF_ID;
	CHECK(!DecodePlayerStatus(Encode(status, MT::kPlayerStatus)));
}

TEST("protocol: PlayerStatus says whether they lend their power armor, beside its other flags")
{
	PlayerStatus status{ 1, 0x0001D5E0, 0x0001A2B3, 87, 42, true, false, true, false, 0 };
	status.seat = Seat{ .ref = REF_B, .base = 0x0004A0F5, .x = 1.0f, .y = 2.0f, .z = 3.0f };
	status.lends = true;
	const auto back = DecodePlayerStatus(Encode(status, MT::kReportStatus));
	REQUIRE(back);
	CHECK(*back == status);
	status.lends = false;
	CHECK(DecodePlayerStatus(Encode(status, MT::kReportStatus))->lends == false);
}

TEST("protocol: PlayerStatus says they are climbing out of their power armor, only while in it, in a flag older builds pass over")
{
	PlayerStatus status{ 1, 0, 0, 100, 1, false, false, false, true, 0x0017F6E4, REF_A };
	status.leavingArmor = true;
	const auto told = Encode(status, MT::kReportStatus);
	const auto back = DecodePlayerStatus(told);
	REQUIRE(back);
	CHECK(*back == status);
	// The same bytes but for that flag: an older build reads the rest as it always did.
	status.leavingArmor = false;
	const auto without = Encode(status, MT::kReportStatus);
	REQUIRE(told.size() == without.size());
	std::size_t differ = 0;
	for (std::size_t i = 0; i < told.size(); ++i) {
		differ += told[i] != without[i];
	}
	CHECK(differ == 1);
	CHECK(!DecodePlayerStatus(without)->leavingArmor);
	// Out of it, nobody climbs out of it.
	status.powerArmor = false;
	status.leavingArmor = true;
	CHECK(!DecodePlayerStatus(Encode(status, MT::kReportStatus))->leavingArmor);
}

TEST("protocol: the pieces on a frame a game made read back as they were sent, and a bad kit is refused")
{
	FrameKit kit{ 3, RUNTIME_REF, {} };
	kit.kit.push_back(LentItem{ .slot = 0, .base = 0x00154ABC, .templateIndex = 2, .mods = { { 0x0018ADA6, 0, 1 } }, .health = 0.5f, .name = "Named Helmet" });
	kit.kit.push_back(LentItem{ .slot = 1, .base = 0x00154ABD, .health = 1.0f });
	kit.kit.push_back(LentItem{ .slot = 2, .base = 0x00075FE4, .health = 0.8f, .core = true });
	for (const auto type : { MT::kReportFrameKit, MT::kFrameKit }) {
		const auto back = DecodeFrameKit(Encode(kit, type));
		REQUIRE(back);
		CHECK(*back == kit);
	}
	// Nothing on it is news too: every piece taken off.
	const FrameKit bare{ 3, RUNTIME_REF, {} };
	CHECK(DecodeFrameKit(Encode(bare, MT::kFrameKit)) == bare);
	// A frame a plugin placed goes by its own id. No frame at all, and the player, are refused.
	auto plugin = kit;
	plugin.spawnId = 0x0001A2B3;
	CHECK(DecodeFrameKit(Encode(plugin, MT::kFrameKit)) == plugin);
	for (const std::uint32_t none : { 0x00000000u, 0x00000014u }) {
		plugin.spawnId = none;
		CHECK(!DecodeFrameKit(Encode(plugin, MT::kFrameKit)));
	}
	// With its base, for a game that has not loaded it; and worn, with its pieces unsaid.
	plugin.spawnId = 0x0001A2B3;
	plugin.base = 0x0003F2B3;
	CHECK(DecodeFrameKit(Encode(plugin, MT::kFrameKit)) == plugin);
	const FrameKit suitWorn{ .playerId = 3, .spawnId = 0x0001A2B3, .base = 0x0003F2B3, .worn = true };
	CHECK(DecodeFrameKit(Encode(suitWorn, MT::kReportFrameKit)) == suitWorn);
	auto wornWithKit = plugin;
	wornWithKit.worn = true;
	CHECK(!DecodeFrameKit(Encode(wornWithKit, MT::kFrameKit)));
	auto spawnWithBase = kit;
	spawnWithBase.base = 0x0003F2B3;
	CHECK(!DecodeFrameKit(Encode(spawnWithBase, MT::kFrameKit)));
	// A slot named twice, or an item no game could make, is no kit.
	auto twice = kit;
	twice.kit[1].slot = 0;
	CHECK(!DecodeFrameKit(Encode(twice, MT::kFrameKit)));
	auto noBase = kit;
	noBase.kit[1].base = 0;
	CHECK(!DecodeFrameKit(Encode(noBase, MT::kFrameKit)));
	auto badHealth = kit;
	badHealth.kit[1].health = 2.0f;
	CHECK(!DecodeFrameKit(Encode(badHealth, MT::kFrameKit)));
	// More than a kit holds is written as the first MAX_LENT_ITEMS. A count past it read is refused.
	FrameKit big{ 3, RUNTIME_REF, {} };
	for (std::uint8_t i = 0; i < MAX_LENT_ITEMS; ++i) {
		big.kit.push_back(LentItem{ .slot = i, .base = 0x00154ABC });
	}
	auto bigger = big;
	bigger.kit.push_back(LentItem{ .slot = 0, .base = 0x00154ABC });
	CHECK(DecodeFrameKit(Encode(bigger, MT::kFrameKit)) == big);
	auto packet = Encode(big, MT::kFrameKit);
	packet[9] = static_cast<std::uint8_t>(MAX_LENT_ITEMS + 1);
	CHECK(!DecodeFrameKit(packet));
	// Cut short anywhere, it is refused.
	const auto whole = Encode(kit, MT::kFrameKit);
	for (std::size_t size = 0; size < whole.size(); ++size) {
		CHECK(!DecodeFrameKit(std::span(whole).first(size)));
	}
}

TEST("protocol: a lent frame's kit, ask and return read back as they were sent")
{
	FrameLending lent{ 3, 2, RUNTIME_REF, LoanRefusal::kNone, {} };
	lent.kit.push_back(LentItem{ .slot = 1, .base = 0x00154ABC, .templateIndex = 2, .mods = { { 0x0018ADA6, 0, 1 } }, .health = 0.5f, .name = "Sam's T-60 Left Arm" });
	lent.kit.push_back(LentItem{ .slot = 6, .base = 0x00075FE4, .health = 0.8f, .core = true });
	const auto lending = DecodeFrameLending(Encode(lent, MT::kFrameLent));
	REQUIRE(lending);
	CHECK(*lending == lent);

	const FrameLending refused{ 3, 2, RUNTIME_REF, LoanRefusal::kLent, {} };
	CHECK(DecodeFrameLending(Encode(refused, MT::kFrameLent)) == refused);
	// A refusal carries no kit: one written with a kit is sent without it.
	FrameLending refusedWithKit = refused;
	refusedWithKit.kit = lent.kit;
	CHECK(DecodeFrameLending(Encode(refusedWithKit, MT::kFrameLent)) == refused);

	const FrameBorrow ask{ 2, RUNTIME_REF };
	CHECK(DecodeFrameBorrow(Encode(ask, MT::kBorrowFrame)) == ask);

	const FrameReturn back{ 2, 3, RUNTIME_REF, false, 0x0001A2B3, 0, 120.0f, -40.5f, 6.0f, 3.0f, { { 1, true, 0.25f }, { 6, false, -1.0f } } };
	CHECK(DecodeFrameReturn(Encode(back, MT::kFrameReturned)) == back);
	const FrameReturn nowhere{ 2, 3, RUNTIME_REF, false, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, {} };
	CHECK(DecodeFrameReturn(Encode(nowhere, MT::kReturnFrame)) == nowhere);
	// Ended: nothing else goes, whatever the message held.
	FrameReturn ended = back;
	ended.ended = true;
	const auto endedBack = DecodeFrameReturn(Encode(ended, MT::kFrameReturned));
	REQUIRE(endedBack);
	CHECK(endedBack->ended);
	CHECK(endedBack->items.empty());
	CHECK(endedBack->cell == 0u);
}

TEST("protocol: a loan names a spawn, a borrower, a kit of plugin forms with each slot once, and a place the world holds")
{
	CHECK((DecodeFrameBorrow(Encode(FrameBorrow{ 2, REF_A }, MT::kBorrowFrame)) == FrameBorrow{ 2, REF_A }));  // a placed frame, by its own id
	CHECK(!DecodeFrameBorrow(Encode(FrameBorrow{ 2, 0 }, MT::kBorrowFrame)));
	CHECK(!DecodeFrameBorrow(Encode(FrameBorrow{ 2, 0xFF000000 }, MT::kBorrowFrame)));

	const auto lends = [](auto a_change) {
		FrameLending lent{ 3, 2, RUNTIME_REF, LoanRefusal::kNone, { LentItem{ .slot = 0, .base = 0x00154ABC, .health = 0.5f } } };
		a_change(lent);
		return DecodeFrameLending(Encode(lent, MT::kLendFrame)).has_value();
	};
	CHECK(lends([](FrameLending&) {}));
	CHECK(!lends([](FrameLending& a_l) { a_l.borrowerId = 0; }));
	CHECK(lends([](FrameLending& a_l) { a_l.spawnId = REF_A; }));
	CHECK(!lends([](FrameLending& a_l) { a_l.spawnId = 0; }));
	CHECK(!lends([](FrameLending& a_l) { a_l.kit[0].slot = static_cast<std::uint8_t>(MAX_LENT_ITEMS); }));
	CHECK(!lends([](FrameLending& a_l) { a_l.kit.push_back(a_l.kit[0]); }));  // a slot twice
	CHECK(!lends([](FrameLending& a_l) { a_l.kit[0].base = RUNTIME_REF; }));
	CHECK(!lends([](FrameLending& a_l) { a_l.kit[0].mods = { { RUNTIME_REF, 0, 0 } }; }));
	CHECK(!lends([](FrameLending& a_l) { a_l.kit[0].health = 1.5f; }));
	CHECK(!lends([](FrameLending& a_l) { a_l.kit[0].health = std::numeric_limits<float>::quiet_NaN(); }));
	CHECK(lends([](FrameLending& a_l) { a_l.kit[0].health = -1.0f; }));
	CHECK(lends([](FrameLending& a_l) {
		a_l.kit.clear();
		for (std::uint8_t i = 0; i < MAX_LENT_ITEMS; ++i) {
			a_l.kit.push_back(LentItem{ .slot = i, .base = 0x00154ABC });
		}
	}));
	// More than a kit holds is cut to MAX_LENT_ITEMS as it is written (the rest never goes).
	FrameLending big{ 3, 2, RUNTIME_REF, LoanRefusal::kNone, {} };
	for (std::uint8_t i = 0; i < MAX_LENT_ITEMS; ++i) {
		big.kit.push_back(LentItem{ .slot = i, .base = 0x00154ABC });
	}
	big.kit.push_back(LentItem{ .slot = 0, .base = 0x00154ABC });
	CHECK(DecodeFrameLending(Encode(big, MT::kLendFrame))->kit.size() == MAX_LENT_ITEMS);

	const auto returns = [](auto a_change) {
		FrameReturn back{ 2, 3, RUNTIME_REF, false, 0, 0x0000003C, 10.0f, 20.0f, 30.0f, 0.5f, { { 0, true, 0.5f } } };
		a_change(back);
		return DecodeFrameReturn(Encode(back, MT::kReturnFrame)).has_value();
	};
	CHECK(returns([](FrameReturn&) {}));
	CHECK(!returns([](FrameReturn& a_r) { a_r.cell = 0x0001A2B3; }));  // inside and outside at once
	CHECK(!returns([](FrameReturn& a_r) { a_r.x = std::numeric_limits<float>::infinity(); }));
	CHECK(!returns([](FrameReturn& a_r) { a_r.heading = std::numeric_limits<float>::quiet_NaN(); }));
	CHECK(!returns([](FrameReturn& a_r) { a_r.items.push_back(a_r.items[0]); }));
	CHECK(!returns([](FrameReturn& a_r) { a_r.items[0] = { 0, false, 0.5f }; }));  // not found, yet a condition
	CHECK(!returns([](FrameReturn& a_r) { a_r.items[0].slot = static_cast<std::uint8_t>(MAX_LENT_ITEMS); }));
	CHECK(returns([](FrameReturn& a_r) { a_r.spawnId = REF_A; }));  // a placed frame is lent under its own id
	CHECK(!returns([](FrameReturn& a_r) { a_r.spawnId = 0; }));
}

TEST("protocol: WorldTime rejects bad hours and day counts")
{
	const auto ok = [](float a_hour, float a_days) {
		return DecodeWorldTime(Encode(WorldTime{ 1, a_hour, a_days, 0, 0 }, MT::kReportTime)).has_value();
	};
	CHECK(ok(0.0f, 0.0f));
	CHECK(ok(23.999f, 1.0e6f));
	CHECK(!ok(24.0f, 1.0f));
	CHECK(!ok(25.0f, 1.0f));
	CHECK(!ok(-0.01f, 1.0f));
	CHECK(!ok(NaN, 1.0f));
	CHECK(!ok(Inf, 1.0f));
	CHECK(!ok(-Inf, 1.0f));
	CHECK(!ok(12.0f, NaN));
	CHECK(!ok(12.0f, Inf));
	CHECK(!ok(12.0f, -1.0f));
	CHECK(!ok(12.0f, 1.5e6f));
}

TEST("protocol: WorldTime carries the weather change under way, and rejects one past either end")
{
	const auto ok = [](float a_transition) {
		return DecodeWorldTime(Encode(WorldTime{ 1, 12.0f, 3.0f, 0x3C, 0x0001F2A3, 0x0002B52A, a_transition }, MT::kReportTime)).has_value();
	};
	CHECK(ok(0.0f));
	CHECK(ok(0.5f));
	CHECK(ok(1.0f));
	CHECK(!ok(-0.01f));
	CHECK(!ok(1.01f));
	CHECK(!ok(NaN));
	CHECK(!ok(Inf));
	// None under way unless said.
	const auto none = DecodeWorldTime(Encode(WorldTime{ 1, 12.0f, 3.0f, 0x3C, 0x0001F2A3 }, MT::kWorldTime));
	REQUIRE(none);
	CHECK(none->outgoing == 0);
	CHECK(none->transition == 1.0f);
	CHECK(none->region == 0);
	// The sender's place: a position that is no number is refused.
	for (const float bad : { NaN, Inf, -Inf }) {
		CHECK(!DecodeWorldTime(Encode(WorldTime{ 1, 12.0f, 3.0f, 0x3C, 0x0001F2A3, 0, 1.0f, 0x100, bad, 0.0f }, MT::kReportTime)));
		CHECK(!DecodeWorldTime(Encode(WorldTime{ 1, 12.0f, 3.0f, 0x3C, 0x0001F2A3, 0, 1.0f, 0x100, 0.0f, bad }, MT::kWorldTime)));
	}
}

TEST("protocol: the session file's WorldTime keeps its old layout, without the weather change")
{
	const WorldTime time{ 1, 12.0f, 3.0f, 0x3C, 0x0001F2A3, 0x0002B52A, 0.25f, 0x0002A1B2, 100.0f, -200.0f };
	const auto      kept = EncodeKeptWorldTime(time);
	CHECK(kept.size() == 1 + 4 * 5);  // the type, then the player, hour, days, worldspace and weather, as before
	CHECK(kept[0] == static_cast<std::uint8_t>(MT::kWorldTime));
	const auto read = DecodeKeptWorldTime(kept);
	REQUIRE(read);
	CHECK(read->gameHour == 12.0f);
	CHECK(read->daysPassed == 3.0f);
	CHECK(read->weather == 0x0001F2A3);
	CHECK(read->outgoing == 0);
	CHECK(read->transition == 1.0f);
	CHECK(read->region == 0);
	// Neither reads the other's.
	CHECK(!DecodeWorldTime(kept));
	CHECK(!DecodeKeptWorldTime(Encode(time, MT::kWorldTime)));
}

TEST("protocol: Ping rejects non-finite positions")
{
	CHECK(DecodePing(Encode(Ping{ 1, 0, 0x3C, 0, 0, 0 }, MT::kPing)));
	for (const float bad : { NaN, Inf, -Inf }) {
		CHECK(!DecodePing(Encode(Ping{ 1, 0, 0x3C, bad, 0, 0 }, MT::kPing)));
		CHECK(!DecodePing(Encode(Ping{ 1, 0, 0x3C, 0, bad, 0 }, MT::kPing)));
		CHECK(!DecodePing(Encode(Ping{ 1, 0, 0x3C, 0, 0, bad }, MT::kPinged)));
	}
}

TEST("protocol: XpGain must be positive, finite and at most MAX_XP_SHARE")
{
	const auto ok = [](float a_xp) { return DecodeXpGain(Encode(XpGain{ 1, a_xp }, MT::kReportXp)).has_value(); };
	CHECK(ok(0.001f));
	CHECK(ok(MAX_XP_SHARE));
	CHECK(!ok(0.0f));
	CHECK(!ok(-0.0f));
	CHECK(!ok(-5.0f));
	CHECK(!ok(MAX_XP_SHARE + 1.0f));
	CHECK(!ok(NaN));
	CHECK(!ok(Inf));
	CHECK(!ok(-Inf));
}

TEST("protocol: non-finite positions, health and damage are rejected")
{
	for (const float bad : { NaN, Inf, -Inf }) {
		auto state = MakeState(1);
		state.x = bad;
		CHECK(!DecodePlayerState(Encode(state)));
		state = MakeState(1);
		state.heading = bad;
		CHECK(!DecodePlayerState(Encode(state)));
		state = MakeState(1);
		state.speed = bad;
		CHECK(!DecodePlayerState(Encode(state)));

		auto broken = MakeState(2);
		broken.z = bad;
		CHECK(!DecodePlayerStates(Encode(PlayerStates{ 1, { { 1, MakeState(1) }, { 2, broken } } })));

		auto actor = MakeActorState(1);
		actor.y = bad;
		CHECK(!DecodeActorStates(Encode(std::vector<ActorState>{ MakeActorState(0), actor }, MT::kActorStates)));

		CHECK(!DecodeActorHealth(Encode(ActorHealth{ REF_A, bad }, MT::kReportHealth)));
		// Its maximum is only ever logged: one that is no number is read as not said, and the health is kept.
		const auto health = DecodeActorHealth(Encode(ActorHealth{ REF_A, 0.5f, 0, 0, bad }, MT::kReportHealth));
		REQUIRE(health);
		CHECK(health->health == 0.5f);
		CHECK(health->maximum == 0.0f);
		CHECK(!DecodePlayerHit(Encode(PlayerHit{ 1, bad, false, REF_A }, MT::kPlayerHit)));
	}
}

TEST("protocol: PlayerHit carries what an NPC's hit was, for the victim's game to make it real")
{
	// Up to 0.35 only the number the stand-in took went: the victim's perks, armor and limbs never ran on it.
	for (const auto type : { MT::kPlayerHit, MT::kPlayerDamaged }) {
		PlayerHit swing{ 2, 20.5f, false, REF_A };
		swing.kind = HitKind::kMelee;
		swing.weapon = 0x000C2C2A;  // a deathclaw's claws
		swing.attack = "attackPowerStart";
		swing.flags = 1u << 17;  // a power attack
		const auto melee = DecodePlayerHit(Encode(swing, type));
		REQUIRE(melee);
		CHECK(melee->kind == HitKind::kMelee);
		CHECK(melee->weapon == 0x000C2C2Au);
		CHECK(melee->attack == "attackPowerStart");
		CHECK(melee->flags == (1u << 17));
		CHECK(melee->explosion == 0u);
		CHECK(melee->damage == 20.5f);

		PlayerHit blast{ 2, 40.0f, false, REF_A };
		blast.kind = HitKind::kExplosion;
		blast.weapon = 0x0000FFFF;
		blast.explosion = 0x000E574F;
		blast.rawDamage = 110.0f;
		blast.blast = 0xFF001234;  // went off in the sender's game alone
		const auto boom = DecodePlayerHit(Encode(blast, type));
		REQUIRE(boom);
		CHECK(boom->kind == HitKind::kExplosion);
		CHECK(boom->explosion == 0x000E574Fu);
		CHECK(boom->rawDamage == 110.0f);
		CHECK(boom->blast == 0xFF001234u);
	}
}

TEST("protocol: PlayerHit refuses a hit description that makes no sense")
{
	const auto ok = [](PlayerHit a_hit) { return DecodePlayerHit(Encode(a_hit, MT::kPlayerHit)).has_value(); };
	PlayerHit plain{ 1, 10.0f, false, REF_A };
	CHECK(ok(plain));
	auto bad = plain;
	bad.kind = HitKind::kMax + 1;  // no such kind
	CHECK(!ok(bad));
	// Friendly fire is taken as the shooter's game made it: it says no kind.
	bad = PlayerHit{ 1, 10.0f, true, 0 };
	bad.kind = HitKind::kRanged;
	CHECK(!ok(bad));
	// Only an explosion has an explosion and raw damage.
	bad = plain;
	bad.kind = HitKind::kRanged;
	bad.explosion = 0x000E574F;
	CHECK(!ok(bad));
	bad = plain;
	bad.kind = HitKind::kMelee;
	bad.rawDamage = 5.0f;
	CHECK(!ok(bad));
	bad = plain;
	bad.kind = HitKind::kRanged;
	bad.blast = 0xFF001234;
	CHECK(!ok(bad));
	// A hit of no kind says nothing more.
	bad = plain;
	bad.weapon = 0x00004822;
	CHECK(!ok(bad));
	bad = plain;
	bad.attack = "attackStart";
	CHECK(!ok(bad));
	// Raw damage is a number, not below 0.
	for (const float raw : { -1.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() }) {
		bad = plain;
		bad.kind = HitKind::kExplosion;
		bad.explosion = 0x000E574F;
		bad.rawDamage = raw;
		CHECK(!ok(bad));
	}
	// An attack event longer than any is cut to the bound on the way out, and still read.
	auto longer = plain;
	longer.kind = HitKind::kMelee;
	longer.attack = std::string(MAX_ATTACK_EVENT_LENGTH + 20, 'a');
	const auto cut = DecodePlayerHit(Encode(longer, MT::kPlayerHit));
	REQUIRE(cut);
	CHECK(cut->attack.size() == MAX_ATTACK_EVENT_LENGTH);
}

TEST("protocol: PlayerHit checks the attacker against byPlayer")
{
	const auto ok = [](float a_damage, bool a_byPlayer, std::uint32_t a_attacker) {
		return DecodePlayerHit(Encode(PlayerHit{ 1, a_damage, a_byPlayer, a_attacker }, MT::kPlayerHit)).has_value();
	};
	CHECK(ok(10.0f, true, 0));
	CHECK(ok(10.0f, false, REF_A));
	// Hit by a player: there is no NPC attacker.
	CHECK(!ok(10.0f, true, REF_A));
	CHECK(!ok(10.0f, true, PLAYER_REF_ID));
	// Hit by an NPC: it must be one everyone has, or a spawn (one made at runtime, shared under a spawn id), or none at
	// all: one the sender's game can't name on the wire (of a plugin the other side lacks: FormTranslate).
	CHECK(ok(10.0f, false, 0));
	CHECK(!ok(10.0f, false, PLAYER_REF_ID));
	CHECK(ok(10.0f, false, RUNTIME_REF));
	CHECK(!ok(10.0f, false, 0xFF000000));
	CHECK(!ok(-1.0f, false, REF_A));
}

TEST("protocol: Shot and QuestDone reject references that aren't shared")
{
	CHECK(!DecodeShot(Encode(Shot{ 1, PLAYER_REF_ID }, MT::kReportShot)));
	CHECK(DecodeShot(Encode(Shot{ 1, RUNTIME_REF }, MT::kShotFired)));  // a spawn's, under its spawn id
	CHECK(!DecodeShot(Encode(Shot{ 1, 0xFF000000 }, MT::kShotFired)));
	CHECK(!DecodeQuestDone(Encode(QuestDone{ 1, 0 }, MT::kReportQuestDone)));
	CHECK(!DecodeQuestDone(Encode(QuestDone{ 1, PLAYER_REF_ID }, MT::kQuestDone)));
	CHECK(!DecodeQuestDone(Encode(QuestDone{ 1, RUNTIME_REF }, MT::kQuestDone)));
}

TEST("protocol: Voice rejects empty data and more than MAX_VOICE_BYTES")
{
	CHECK(!DecodeVoice(Encode(VoiceData{ 1, {} }, MT::kVoice)));
	CHECK(!DecodeVoice(Encode(VoiceData{ 1, Bytes(MAX_VOICE_BYTES + 1, 7) }, MT::kVoice)));
	CHECK(!DecodeVoice(Encode(VoiceData{ 1, Bytes(70000, 7) }, MT::kVoiceRelay)));  // over the 16-bit length too
	CHECK(DecodeVoice(Encode(VoiceData{ 1, Bytes(MAX_VOICE_BYTES, 7) }, MT::kVoice)));
}

TEST("protocol: Markers drop entries without flags or with unshared references")
{
	MarkersFound in{ 3, {
		                    { REF_A, 1 },
		                    { REF_B, 0 },           // no flags: dropped
		                    { 0, 1 },               // not a reference: dropped
		                    { PLAYER_REF_ID, 2 },   // the player: dropped
		                    { RUNTIME_REF, 3 },     // runtime-created: dropped
		                    { 0x00012345, 0xFC },   // only unknown bits: dropped
		                    { 0x00054321, 0xFE },   // unknown bits are cleared
		                } };
	const auto out = DecodeMarkers(Encode(in, MT::kReportMarkers));
	REQUIRE(out);
	CHECK(out->playerId == 3);
	REQUIRE(out->markers.size() == 2);
	CHECK(out->markers[0].refId == REF_A);
	CHECK(out->markers[0].flags == 1);
	CHECK(out->markers[1].refId == 0x00054321);
	CHECK(out->markers[1].flags == 2);
}

TEST("protocol: Markers over MAX_MARKERS_PER_PACKET are truncated on encode and rejected on the wire")
{
	MarkersFound in{ 1, {} };
	for (std::uint32_t i = 0; i < MAX_MARKERS_PER_PACKET + 50; ++i) {
		in.markers.push_back({ 0x00010000 + i, 1 });
	}
	const auto out = DecodeMarkers(Encode(in, MT::kMarkersFound));
	REQUIRE(out);
	CHECK(out->markers.size() == MAX_MARKERS_PER_PACKET);

	Writer w{ MT::kMarkersFound };
	w.U32(1);
	w.U16(static_cast<std::uint16_t>(MAX_MARKERS_PER_PACKET + 1));
	for (std::uint32_t i = 0; i <= MAX_MARKERS_PER_PACKET; ++i) {
		w.U32(0x00010000 + i);
		w.U8(1);
	}
	CHECK(!DecodeMarkers(w.Data()));
}

TEST("protocol: lists over their limit are truncated on encode and rejected on the wire")
{
	// Equipment
	Equipment equipment{ 1, std::vector<std::uint32_t>(MAX_EQUIPMENT + 5, 0x00011111) };
	const auto e = DecodeEquipment(Encode(equipment, MT::kEquipment));
	REQUIRE(e);
	CHECK(e->items.size() == MAX_EQUIPMENT);

	Writer ew{ MT::kPlayerEquipment };
	ew.U32(1);
	ew.U8(static_cast<std::uint8_t>(MAX_EQUIPMENT + 1));
	for (std::size_t i = 0; i <= MAX_EQUIPMENT; ++i) {
		ew.U32(0x00011111);
	}
	ew.U8(0);
	CHECK(!DecodeEquipment(ew.Data()));

	// Actor lists
	const auto r = DecodeRelease(EncodeRelease(std::vector<std::uint32_t>(MAX_ACTORS_PER_PACKET + 10, REF_A)));
	REQUIRE(r);
	CHECK(r->size() == MAX_ACTORS_PER_PACKET);

	const auto s = DecodeActorStates(Encode(std::vector<ActorState>(MAX_ACTORS_PER_PACKET + 1, MakeActorState(0)), MT::kActorStates));
	REQUIRE(s);
	CHECK(s->size() == MAX_ACTORS_PER_PACKET);

	Writer rw{ MT::kReleaseActors };
	rw.U8(static_cast<std::uint8_t>(MAX_ACTORS_PER_PACKET + 1));
	for (std::size_t i = 0; i <= MAX_ACTORS_PER_PACKET; ++i) {
		rw.U32(REF_A);
	}
	CHECK(!DecodeRelease(rw.Data()));

	// Player states: up to 255 per packet.
	PlayerStates many{ 1, {} };
	for (std::uint32_t i = 0; i < 300; ++i) {
		many.players.push_back({ i, MakeState(i) });
	}
	const auto p = DecodePlayerStates(Encode(many));
	REQUIRE(p);
	CHECK(p->players.size() == 255);
}

TEST("protocol: a companion report and an owner's word round trip, and bad ones are refused")
{
	for (const bool recruited : { true, false }) {
		const auto report = DecodeCompanionReport(Encode(CompanionReport{ REF_A, recruited }));
		REQUIRE(report);
		CHECK(report->refId == REF_A);
		CHECK(report->recruited == recruited);
	}
	// A spawn can be a companion on the wire (a friend's runtime NPC is named by its spawn id); the player and 0 can't.
	CHECK(DecodeCompanionReport(Encode(CompanionReport{ 0xFF000123, true })));
	CHECK(!DecodeCompanionReport(Encode(CompanionReport{ PLAYER_REF_ID, true })));
	CHECK(!DecodeCompanionReport(Encode(CompanionReport{ 0, true })));
	{
		Writer w{ MT::kReportCompanion };
		w.U32(REF_A);
		w.U8(2);  // recruited is 0 or 1
		CHECK(!DecodeCompanionReport(w.Data()));
		Writer shorter{ MT::kReportCompanion };
		shorter.U32(REF_A);
		CHECK(!DecodeCompanionReport(shorter.Data()));
	}

	for (const auto& owner : { CompanionOwner{ REF_A, 2, CompanionState::kOwner }, CompanionOwner{ REF_A, 7, CompanionState::kHeld }, CompanionOwner{ REF_B, 0, CompanionState::kFree },
			 CompanionOwner{ REF_B, 0, CompanionState::kFull } }) {
		const auto back = DecodeCompanionOwner(Encode(owner));
		REQUIRE(back);
		CHECK(back->refId == owner.refId);
		CHECK(back->playerId == owner.playerId);
		CHECK(back->state == owner.state);
	}
	// An owner's and a held one's name a player; nobody's and a full one's name none.
	CHECK(!DecodeCompanionOwner(Encode(CompanionOwner{ REF_A, 0, CompanionState::kOwner })));
	CHECK(!DecodeCompanionOwner(Encode(CompanionOwner{ REF_A, 0, CompanionState::kHeld })));
	CHECK(!DecodeCompanionOwner(Encode(CompanionOwner{ REF_A, 2, CompanionState::kFree })));
	CHECK(!DecodeCompanionOwner(Encode(CompanionOwner{ REF_A, 2, CompanionState::kFull })));
	CHECK(!DecodeCompanionOwner(Encode(CompanionOwner{ 0, 2, CompanionState::kOwner })));
	{
		Writer w{ MT::kCompanionOwner };
		w.U32(REF_A);
		w.U32(2);
		w.U8(std::to_underlying(CompanionState::kFull) + 1);
		CHECK(!DecodeCompanionOwner(w.Data()));
	}
}

TEST("protocol: a settlement attack and the host's word on a settlement round trip, and bad ones are refused")
{
	for (const auto& attack : { SettlementAttack{ REF_A, 0x001125E2, 0x0001F228, AttackPhase::kRolled, AttackOutcome::kNone },
			 SettlementAttack{ REF_A, 0x001125E2, 0, AttackPhase::kDefended, AttackOutcome::kNone },
			 SettlementAttack{ REF_B, 0x000C97A8, 0x0001F228, AttackPhase::kOver, AttackOutcome::kCalledOff } }) {
		for (const auto type : { MT::kReportSettlementAttack, MT::kSettlementAttack }) {
			const auto back = DecodeSettlementAttack(Encode(attack, type));
			REQUIRE(back);
			CHECK(back->workshop == attack.workshop);
			CHECK(back->quest == attack.quest);
			CHECK(back->location == attack.location);
			CHECK(back->phase == attack.phase);
			CHECK(back->outcome == attack.outcome);
		}
	}
	// Only an attack that is over has an outcome, and it has one.
	CHECK(!DecodeSettlementAttack(Encode(SettlementAttack{ REF_A, 0x001125E2, 0, AttackPhase::kUnderway, AttackOutcome::kDefended })));
	CHECK(!DecodeSettlementAttack(Encode(SettlementAttack{ REF_A, 0x001125E2, 0, AttackPhase::kOver, AttackOutcome::kNone })));
	// A runtime form, the player or nothing is no settlement, quest or location both games know.
	CHECK(!DecodeSettlementAttack(Encode(SettlementAttack{ 0, 0x001125E2, 0, AttackPhase::kRolled, AttackOutcome::kNone })));
	CHECK(!DecodeSettlementAttack(Encode(SettlementAttack{ 0xFF000123, 0x001125E2, 0, AttackPhase::kRolled, AttackOutcome::kNone })));
	CHECK(!DecodeSettlementAttack(Encode(SettlementAttack{ REF_A, 0, 0, AttackPhase::kUnderway, AttackOutcome::kNone })));
	CHECK(!DecodeSettlementAttack(Encode(SettlementAttack{ REF_A, 0, 0, AttackPhase::kOver, AttackOutcome::kDefended })));
	CHECK(!DecodeSettlementAttack(Encode(SettlementAttack{ REF_A, 0xFF000001, 0, AttackPhase::kRolled, AttackOutcome::kNone })));
	// ...but a roll may name no quest: a friend's question about an add-on's quest the reader's game lacks.
	{
		const auto question = DecodeSettlementAttack(Encode(SettlementAttack{ REF_A, 0, 0x0001F228, AttackPhase::kRolled, AttackOutcome::kNone }, MT::kSettlementAttack));
		REQUIRE(question);
		CHECK(question->workshop == REF_A);
		CHECK(question->quest == 0);
		CHECK(question->location == 0x0001F228);
	}
	CHECK(!DecodeSettlementAttack(Encode(SettlementAttack{ REF_A, 0x001125E2, 0xFF000001, AttackPhase::kRolled, AttackOutcome::kNone })));
	CHECK(!DecodeSettlementAttack(Encode(SettlementAttack{ PLAYER_REF_ID, 0x001125E2, 0, AttackPhase::kRolled, AttackOutcome::kNone })));
	{
		Writer w{ MT::kReportSettlementAttack };
		w.U32(REF_A);
		w.U32(0x001125E2);
		w.U32(0);
		w.U8(std::to_underlying(AttackPhase::kOver) + 1);
		w.U8(0);
		CHECK(!DecodeSettlementAttack(w.Data()));
		Writer outcome{ MT::kReportSettlementAttack };
		outcome.U32(REF_A);
		outcome.U32(0x001125E2);
		outcome.U32(0);
		outcome.U8(std::to_underlying(AttackPhase::kOver));
		outcome.U8(std::to_underlying(AttackOutcome::kCalledOff) + 1);
		CHECK(!DecodeSettlementAttack(outcome.Data()));
		Writer shorter{ MT::kReportSettlementAttack };
		shorter.U32(REF_A);
		shorter.U32(0x001125E2);
		shorter.U8(0);
		CHECK(!DecodeSettlementAttack(shorter.Data()));
	}

	for (const auto& owner : { SettlementOwner{ REF_A, true }, SettlementOwner{ REF_B, false }, SettlementOwner{ 0, false } }) {
		for (const auto type : { MT::kReportSettlementOwner, MT::kSettlementOwner }) {
			const auto back = DecodeSettlementOwner(Encode(owner, type));
			REQUIRE(back);
			CHECK(back->workshop == owner.workshop);
			CHECK(back->hostOwned == owner.hostOwned);
		}
	}
	// Settlement 0 is "forget them all", which names no owner; a runtime reference is no settlement.
	CHECK(!DecodeSettlementOwner(Encode(SettlementOwner{ 0, true })));
	CHECK(!DecodeSettlementOwner(Encode(SettlementOwner{ 0xFF000123, true })));
	{
		Writer w{ MT::kReportSettlementOwner };
		w.U32(REF_A);
		w.U8(2);
		CHECK(!DecodeSettlementOwner(w.Data()));
		Writer longer{ MT::kReportSettlementOwner };
		longer.U32(REF_A);
		longer.U8(1);
		longer.U8(0);
		CHECK(!DecodeSettlementOwner(longer.Data()));
	}
}

TEST("protocol: the host's settlement figures round-trip both ways, and a malformed list is rejected")
{
	const BenchFigures built{ REF_A, BenchFigures::kHosts | BenchFigures::kFoodShort | BenchFigures::kPowerShort, 5, 9, 2, 6, 8, 2, 3, 55, 50, 1, 0, 81 };
	const BenchFigures most{ REF_B, BenchFigures::kAllFlags, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 100, 100, BenchFigures::MAX_JOB, BenchFigures::MAX_JOB, BenchFigures::MAX_JOB };
	const BenchFigures notOurs{ .bench = 0x0006F5C5 };
	for (const auto& word : { BenchNumbers{ { built, most, notOurs } }, BenchNumbers{ { notOurs } }, BenchNumbers{} }) {
		for (const auto type : { MT::kReportBenchNumbers, MT::kBenchNumbers }) {
			const auto packet = Encode(word, type);
			CHECK(packet.size() == 2 + word.benches.size() * 24);  // the type, the count, 24 bytes a settlement
			const auto back = DecodeBenchNumbers(packet);
			REQUIRE(back);
			CHECK(*back == word);
		}
	}
	// At most MAX_BENCH_NUMBERS in one message: the encoder sends no more, the decoder takes no more.
	BenchNumbers many;
	for (std::uint32_t i = 0; i < MAX_BENCH_NUMBERS + 3; ++i) {
		many.benches.push_back(BenchFigures{ 0x00010000 + i, BenchFigures::kHosts, 1, 1, 1, 1, 1, 1, 1, 50, 50 });
	}
	const auto capped = DecodeBenchNumbers(Encode(many));
	REQUIRE(capped);
	CHECK(capped->benches.size() == MAX_BENCH_NUMBERS);
	{
		Writer over{ MT::kReportBenchNumbers };
		over.U8(static_cast<std::uint8_t>(MAX_BENCH_NUMBERS + 1));
		CHECK(!DecodeBenchNumbers(over.Data()));
	}
	// One entry by hand: the workbench, the flags, seven counts, happiness and where it is heading, and the three jobs.
	const auto entry = [](std::uint32_t a_bench, std::uint8_t a_flags, std::uint16_t a_food, std::uint8_t a_happiness, std::uint8_t a_target, std::uint8_t a_count = 1,
						   std::array<std::uint8_t, 3> a_jobs = {}) {
		Writer w{ MT::kReportBenchNumbers };
		w.U8(a_count);
		w.U32(a_bench);
		w.U8(a_flags);
		w.U16(0);
		w.U16(0);
		w.U16(a_food);
		w.U16(0);
		w.U16(0);
		w.U16(0);
		w.U16(0);
		w.U8(a_happiness);
		w.U8(a_target);
		for (const auto job : a_jobs) {
			w.U8(job);
		}
		return w;
	};
	for (std::size_t job = 0; job < 3; ++job) {
		std::array<std::uint8_t, 3> jobs{};
		jobs[job] = BenchFigures::MAX_JOB;
		CHECK(DecodeBenchNumbers(entry(REF_A, BenchFigures::kHosts, 4, 60, 70, 1, jobs).Data()));
		CHECK(!DecodeBenchNumbers(entry(REF_A, 0, 0, 0, 0, 1, jobs).Data()));  // not the host's: no job either
		jobs[job] = BenchFigures::MAX_JOB + 1;
		CHECK(!DecodeBenchNumbers(entry(REF_A, BenchFigures::kHosts, 4, 60, 70, 1, jobs).Data()));
	}
	CHECK(DecodeBenchNumbers(entry(REF_A, BenchFigures::kHosts, 4, 60, 70).Data()));
	CHECK(!DecodeBenchNumbers(entry(0, BenchFigures::kHosts, 4, 60, 70).Data()));           // no workbench
	CHECK(!DecodeBenchNumbers(entry(0xFF000123, BenchFigures::kHosts, 4, 60, 70).Data()));  // a runtime reference is no settlement
	CHECK(!DecodeBenchNumbers(entry(REF_A, 0x40 | BenchFigures::kHosts, 4, 60, 70).Data()));  // a flag nobody knows
	CHECK(!DecodeBenchNumbers(entry(REF_A, BenchFigures::kHosts, 4, 101, 70).Data()));      // happiness is a percentage
	CHECK(!DecodeBenchNumbers(entry(REF_A, BenchFigures::kHosts, 4, 60, 101).Data()));
	CHECK(DecodeBenchNumbers(entry(REF_A, 0, 0, 0, 0).Data()));                              // not the host's: nothing with it
	CHECK(!DecodeBenchNumbers(entry(REF_A, 0, 4, 0, 0).Data()));                             // ... never figures
	CHECK(!DecodeBenchNumbers(entry(REF_A, BenchFigures::kFoodShort, 0, 0, 0).Data()));
	CHECK(!DecodeBenchNumbers(entry(REF_A, BenchFigures::kHosts, 4, 60, 70, 2).Data()));    // a count past the entries
	{
		auto longer = entry(REF_A, BenchFigures::kHosts, 4, 60, 70);
		longer.U8(0);
		CHECK(!DecodeBenchNumbers(longer.Data()));
	}
	{
		// The same workbench twice in one message.
		auto twice = Encode(BenchNumbers{ { built, built } });
		CHECK(!DecodeBenchNumbers(twice));
	}
}

TEST("protocol: claims with an unknown reason are rejected")
{
	Writer w{ MT::kClaimActors };
	w.U8(2);
	w.U32(REF_A);
	w.U8(std::to_underlying(ClaimReason::kCompanion));
	w.U8(0);
	w.U32(REF_B);
	w.U8(std::to_underlying(ClaimReason::kCompanion) + 1);
	w.U8(0);
	CHECK(!DecodeClaims(w.Data()));
}

TEST("protocol: a claim's essential mark is 0 or 1, and one without it is refused")
{
	const auto claim = [](std::uint8_t a_essential) {
		Writer w{ MT::kClaimActors };
		w.U8(1);
		w.U32(REF_A);
		w.U8(std::to_underlying(ClaimReason::kCompanion));
		w.U8(a_essential);
		return w.Data();
	};
	REQUIRE(DecodeClaims(claim(0)));
	CHECK(!DecodeClaims(claim(0))->front().essential);
	REQUIRE(DecodeClaims(claim(1)));
	CHECK(DecodeClaims(claim(1))->front().essential);
	CHECK(!DecodeClaims(claim(2)));
	// What protocol 29 sent: no mark.
	Writer old{ MT::kClaimActors };
	old.U8(1);
	old.U32(REF_A);
	old.U8(std::to_underlying(ClaimReason::kCompanion));
	CHECK(!DecodeClaims(old.Data()));
}

TEST("protocol: RefState values above kUnknown are rejected")
{
	CHECK(!DecodeRefState(Encode(RefState{ REF_A, 3, RefState::kNo }, MT::kReportRefState)));
	CHECK(!DecodeRefState(Encode(RefState{ REF_A, RefState::kNo, 3 }, MT::kRefStateChanged)));

	WorldState w;
	w.refStates = { { REF_A, RefState::kYes, 200 } };
	CHECK(!DecodeWorldState(Encode(w)));
}

TEST("protocol: an indexed container change must be a valid change")
{
	const auto ok = [](ContainerChange a_change) {
		return DecodeIndexedContainerChange(Encode(IndexedContainerChange{ 1, 1, a_change })).has_value();
	};
	CHECK(ok({ REF_A, 0x0F, 1 }));
	CHECK(ok({ REF_A, 0x0F, MAX_ITEM_COUNT }));
	CHECK(ok({ REF_A, 0x0F, -MAX_ITEM_COUNT }));
	CHECK(!ok({ 0, 0x0F, 1 }));
	CHECK(!ok({ PLAYER_REF_ID, 0x0F, 1 }));
	CHECK(!ok({ RUNTIME_REF, 0x0F, 1 }));
	CHECK(!ok({ REF_A, 0, 1 }));
	CHECK(!ok({ REF_A, 0x0F, 0 }));
	CHECK(!ok({ REF_A, 0x0F, MAX_ITEM_COUNT + 1 }));
	CHECK(!ok({ REF_A, 0x0F, -MAX_ITEM_COUNT - 1 }));
	CHECK(!ok({ REF_A, 0x0F, std::numeric_limits<std::int32_t>::min() }));
	// Emptied by the form translation (a change of a plugin this game lacks): numbered, and applies nothing.
	CHECK(ok({ 0, 0, 0 }));
	CHECK(IsEmpty(ContainerChange{}));
	CHECK(!IsEmpty(ContainerChange{ REF_A, 0x0F, 1 }));

	CHECK(IsValid(ContainerChange{ REF_A, 0x0F, -1 }));
	CHECK(!IsValid(ContainerChange{ REF_A, 0x0F, 0 }));
}

TEST("protocol: WorldState lists over MAX_WORLD_STATE_ACTORS are truncated on encode and rejected on the wire")
{
	WorldState big;
	big.deadActors.assign(MAX_WORLD_STATE_ACTORS + 1, REF_A);
	const auto out = DecodeWorldState(Encode(big));
	REQUIRE(out);
	CHECK(out->deadActors.size() == MAX_WORLD_STATE_ACTORS);

	// Claims a huge list but carries nothing: rejected before reading (or allocating) it.
	for (int list = 0; list < 5; ++list) {
		Writer w{ MT::kWorldState };
		const auto count = [&](int a_index) { return static_cast<std::uint32_t>(a_index == list ? MAX_WORLD_STATE_ACTORS + 1 : 0); };
		w.U32(count(0));   // dead actors
		w.U32(0);          // first container index
		w.U32(count(1));   // container changes
		w.U32(count(2));   // picked up
		w.U32(count(3));   // ref states
		w.U32(count(4));   // quest stages
		CHECK(!DecodeWorldState(w.Data()));

		Writer huge{ MT::kWorldState };
		huge.U32(list == 0 ? 0xFFFFFFFF : 0);
		huge.U32(0);
		huge.U32(list == 1 ? 0xFFFFFFFF : 0);
		huge.U32(list == 2 ? 0xFFFFFFFF : 0);
		huge.U32(list == 3 ? 0xFFFFFFFF : 0);
		huge.U32(list == 4 ? 0xFFFFFFFF : 0);
		CHECK(!DecodeWorldState(huge.Data()));
	}
}

TEST("protocol: list counts larger than the data are rejected")
{
	Writer equipment{ MT::kEquipment };
	equipment.U32(1);
	equipment.U8(3);
	equipment.U32(0x00011111);
	equipment.U8(0);
	CHECK(!DecodeEquipment(equipment.Data()));

	Writer markers{ MT::kReportMarkers };
	markers.U32(1);
	markers.U16(2);
	markers.U32(REF_A);
	markers.U8(1);
	CHECK(!DecodeMarkers(markers.Data()));

	Writer voice{ MT::kVoice };
	voice.U32(1);
	voice.U16(10);
	voice.U8(1);
	CHECK(!DecodeVoice(voice.Data()));

	Writer states{ MT::kPlayerStates };
	states.U32(1);
	states.U8(2);
	states.U32(1);
	WriteState(states, MakeState(1));
	CHECK(!DecodePlayerStates(states.Data()));
}

// ---- robustness ----------------------------------------------------------------

TEST("protocol: decoders survive random bytes")
{
	std::mt19937 rng{ 0xF4F4F4F4 };
	std::size_t  decoded = 0;
	for (const auto& sample : Samples()) {
		for (int round = 0; round < 3000; ++round) {
			Bytes buffer(rng() % 301);
			for (auto& byte : buffer) {
				byte = static_cast<std::uint8_t>(rng());
			}
			const auto type = Writer{ static_cast<MT>(TypeNumber(sample.packet)) }.Data();
			if (buffer.size() >= type.size()) {
				std::ranges::copy(type, buffer.begin());
			}
			decoded += sample.decode(buffer) ? 1 : 0;
		}
	}
	// Nothing to check beyond not crashing: random data may or may not happen to be valid.
	CHECK(decoded < Samples().size() * 3000);
}

TEST("protocol: decoders survive corrupted valid packets")
{
	std::mt19937 rng{ 1234 };
	for (const auto& sample : Samples()) {
		for (int round = 0; round < 2000; ++round) {
			Bytes      buffer = sample.packet;
			const auto flips = 1 + rng() % 4;
			for (std::uint32_t i = 0; i < flips && buffer.size() > 1; ++i) {
				const auto at = 1 + rng() % (buffer.size() - 1);
				buffer[at] = static_cast<std::uint8_t>(rng());
			}
			if (rng() % 4 == 0) {
				buffer.resize(rng() % (buffer.size() + 8));
			}
			(void)sample.decode(buffer);
		}
	}
	CHECK(true);
}

TEST("protocol: WorkshopItem round trips, and refuses a placement without a base or a bad scale")
{
	WorkshopItem item;
	item.playerId = 2, item.refId = 0xFF000042, item.base = 0x0001F2A1, item.workshop = REF_A, item.scale = 0.5f;
	item.position[0] = 1.0f, item.position[1] = 2.0f, item.position[2] = 3.0f, item.rotation[2] = 1.5f;
	const auto back = DecodeWorkshopItem(Encode(item, MT::kWorkshopItem));
	REQUIRE(back);
	CHECK(*back == item);

	auto scrapped = item;
	scrapped.op = WorkshopOp::kScrapped, scrapped.base = 0;
	CHECK(DecodeWorkshopItem(Encode(scrapped, MT::kReportWorkshopItem)));  // scrapping needs no base

	auto baseless = item;
	baseless.base = 0;
	CHECK(!DecodeWorkshopItem(Encode(baseless, MT::kReportWorkshopItem)));
	auto flat = item;
	flat.scale = 0.0f;
	CHECK(!DecodeWorkshopItem(Encode(flat, MT::kReportWorkshopItem)));
	auto unknownOp = item;
	unknownOp.op = 7;
	CHECK(!DecodeWorkshopItem(Encode(unknownOp, MT::kReportWorkshopItem)));
}

TEST("protocol: Hello carries the load order, capped, and refuses too many plugins")
{
	auto hello = MakeHello();
	const auto back = DecodeHello(Encode(hello));
	REQUIRE(back);
	CHECK((back->plugins == std::vector<std::string>{ "Fallout4.esm", "DLCCoast.esm", "MyMod.esp" }));

	hello.plugins.assign(MAX_PLUGINS + 20, "x.esp");
	const auto capped = DecodeHello(Encode(hello));
	REQUIRE(capped);
	CHECK(capped->plugins.size() == MAX_PLUGINS);

	hello.plugins.clear();
	hello.proof.clear();
	auto packet = Encode(hello);
	// The count's two bytes are last but the proof's two (its length, 0) when the list is empty.
	packet[packet.size() - 4] = static_cast<std::uint8_t>((MAX_PLUGINS + 1) & 0xFF);
	packet[packet.size() - 3] = static_cast<std::uint8_t>((MAX_PLUGINS + 1) >> 8);
	CHECK(!DecodeHello(packet));
}

TEST("protocol: a load order's names may be as long as a Windows file name, and longer ones are cut")
{
	auto hello = MakeHello();
	const std::string longest(MAX_PLUGIN_NAME_LENGTH, 'n');
	hello.plugins = { "Fallout4.esm", longest + ".esp", longest };
	const auto back = DecodeHello(Encode(hello));
	REQUIRE(back);
	CHECK(back->plugins.size() == 3u);
	CHECK(back->plugins[1] == longest);  // cut to the most there is room for
	CHECK(back->plugins[2] == longest);

	const auto order = DecodeLoadOrder(Encode(LoadOrder{ hello.plugins }));
	REQUIRE(order);
	CHECK(order->plugins == back->plugins);

	// A name longer than that on the wire is refused, as are more names than MAX_PLUGINS.
	Writer w{ MT::kLoadOrder };
	w.U16(1);
	w.U16(static_cast<std::uint16_t>(MAX_PLUGIN_NAME_LENGTH + 1));
	for (std::size_t i = 0; i <= MAX_PLUGIN_NAME_LENGTH; ++i) {
		w.U8('a');
	}
	CHECK(!DecodeLoadOrder(w.Data()));
	Writer many{ MT::kLoadOrder };
	many.U16(static_cast<std::uint16_t>(MAX_PLUGINS + 1));
	for (std::size_t i = 0; i <= MAX_PLUGINS; ++i) {
		many.LongStr("x.esp", MAX_PLUGIN_NAME_LENGTH);
	}
	CHECK(!DecodeLoadOrder(many.Data()));

	// A whole load order of the longest names stays well within one Steam message (512 KB).
	CHECK(Encode(LoadOrder{ std::vector<std::string>(MAX_PLUGINS + 50, longest) }).size() < 200u * 1024u);

	// Control characters are dropped, as from every other string on the wire.
	const auto clean = DecodeLoadOrder(Encode(LoadOrder{ { "Evil.esp\r\nSession: connected" } }));
	REQUIRE(clean);
	CHECK(clean->plugins == std::vector<std::string>{ "Evil.espSession: connected" });
}

TEST("protocol: a hello of another version is read up to its version, so an older or newer game hears the versions differ")
{
	// Version 34's hello: the list as a byte's count of short names, where 35 has an empty one and then its own.
	Writer old{ MT::kHello };
	old.U32(MAGIC);
	old.U16(34);
	old.U32(0x1234);
	old.Str("Alice", MAX_NAME_LENGTH);
	old.Str("", MAX_PASSWORD_LENGTH);
	old.U32(0);
	old.U64(0);
	old.U32(0);
	old.U64(7);
	old.U8(2);
	old.Str("Fallout4.esm", 80);
	old.Str("Mod.esp", 80);
	const auto h = DecodeHello(old.Data());
	REQUIRE(h);
	CHECK(h->number == 34);
	CHECK(h->modVersion.empty());
	CHECK(h->magic == MAGIC);

	// This version's: the number every old decoder reads and stops at (not its own), then the mod version, then the
	// fields as from 35: every field up to the list, then a byte's count, which is 0.
	const auto packet = Encode(MakeHello());
	Reader r{ packet };
	r.U8();
	CHECK(r.U32() == MAGIC);
	CHECK(r.U16() == HELLO_NUMBER);
	CHECK(r.Str(VersionCheck::MAX_LENGTH) == VersionCheck::OWN);
	r.U32();
	CHECK(r.Str(MAX_NAME_LENGTH) == "Alice");
	r.Str(MAX_PASSWORD_LENGTH);
	r.U32();
	r.U64();
	r.U32();
	CHECK(r.U64() == MakeHello().identity);
	CHECK(r.U8() == 0);
	CHECK(r.Ok());

	// A hello of this version with something in the old list's place is not one this version wrote.
	auto none = MakeHello();
	none.plugins.clear();
	none.proof.clear();
	auto broken = Encode(none);
	broken[broken.size() - 5] = 1;  // the byte before the list's two-byte count, which the proof's two-byte length follows
	CHECK(DecodeHello(Encode(none)));
	CHECK(!DecodeHello(broken));
}

TEST("protocol: LoadOrder and its request round trip, the host's ignored plugins with the list")
{
	const LoadOrder order{ { "Fallout4.esm", "A.esp", std::string{ LIGHT_PLUGINS }, "B.esl" }, { "HDTextures.esm", "Light Textures.esl" } };
	const auto      back = DecodeLoadOrder(Encode(order));
	REQUIRE(back);
	CHECK(*back == order);
	CHECK(back->ignored == (std::vector<std::string>{ "HDTextures.esm", "Light Textures.esl" }));
	CHECK(DecodeLoadOrder(Encode(LoadOrder{})));
	CHECK(DecodeLoadOrder(Encode(LoadOrder{}))->plugins.empty());
	CHECK(DecodeLoadOrder(Encode(LoadOrder{}))->ignored.empty());
	CHECK(Encode(LoadOrderRequest{}) == (Bytes{ 33 }));
	CHECK(DecodeLoadOrderRequest(Encode(LoadOrderRequest{})));
	CHECK(PeekType(Encode(order)) == MT::kLoadOrder);

	// The list without the ignored plugins' count after it is refused, as is a name cut short or anything after them.
	auto noIgnored = Encode(LoadOrder{ order.plugins });
	REQUIRE(noIgnored.size() > 2u);
	CHECK(noIgnored[noIgnored.size() - 2] == 0 && noIgnored.back() == 0);  // the ignored plugins' count: none
	noIgnored.resize(noIgnored.size() - 2);
	CHECK(!DecodeLoadOrder(noIgnored));
	auto cut = Encode(order);
	cut.resize(cut.size() - 1);
	CHECK(!DecodeLoadOrder(cut));
	auto longer = Encode(order);
	longer.push_back(0);
	CHECK(!DecodeLoadOrder(longer));
}

TEST("protocol: a LoadOrder's ignored plugins are capped when sent and refused past the cap when read")
{
	const std::string longest(MAX_PLUGIN_NAME_LENGTH, 'n');
	const LoadOrder many{ { "Fallout4.esm" }, std::vector<std::string>(MAX_IGNORED_PLUGINS + 10, longest + ".esp") };
	const auto back = DecodeLoadOrder(Encode(many));
	REQUIRE(back);
	CHECK(back->ignored.size() == MAX_IGNORED_PLUGINS);  // the rest left off
	CHECK(back->ignored[0] == longest);                  // each name cut to the most there is room for

	// More names than the cap on the wire is refused, as is a name longer than a load order's names may be.
	Writer over{ MT::kLoadOrder };
	WritePlugins(over, { "Fallout4.esm" });
	over.U16(static_cast<std::uint16_t>(MAX_IGNORED_PLUGINS + 1));
	for (std::size_t i = 0; i <= MAX_IGNORED_PLUGINS; ++i) {
		over.LongStr("x.esp", MAX_PLUGIN_NAME_LENGTH);
	}
	CHECK(!DecodeLoadOrder(over.Data()));
	Writer tooLong{ MT::kLoadOrder };
	WritePlugins(tooLong, { "Fallout4.esm" });
	tooLong.U16(1);
	tooLong.U16(static_cast<std::uint16_t>(MAX_PLUGIN_NAME_LENGTH + 1));
	for (std::size_t i = 0; i <= MAX_PLUGIN_NAME_LENGTH; ++i) {
		tooLong.U8('a');
	}
	CHECK(!DecodeLoadOrder(tooLong.Data()));

	// A whole load order and the most ignored plugins, all of the longest names, stay well within one Steam message.
	CHECK(Encode(LoadOrder{ std::vector<std::string>(MAX_PLUGINS, longest), std::vector<std::string>(MAX_IGNORED_PLUGINS, longest) }).size() < 200u * 1024u);
}

TEST("protocol: LoadOrderDifference says the load order differs and names no plugin (the joiner's game names them)")
{
	const std::vector<std::string> session{ "Fallout4.esm", "DLCCoast.esm", "A.esp" };
	const std::vector<std::vector<std::string>> differing{
		{ "Fallout4.esm", "DLCCoast.esm", "A.esp", "B.esp" },  // one more
		{ "Fallout4.esm", "DLCCoast.esm" },                    // one less
		{ "Fallout4.esm", "a.esp", "DLCCoast.esm" },           // another order
	};
	for (const auto& theirs : differing) {
		const auto reason = LoadOrderDifference(theirs, session);
		CHECK(reason == REJECT_LOAD_ORDER);
		CHECK(reason.size() <= MAX_REASON_LENGTH);
	}
	CHECK(LoadOrderDifference({}, session) == std::string{ REJECT_LOAD_ORDER } + " Everyone needs the same mods in the same order.");
}

TEST("protocol: SameLoadOrderIgnoring leaves the host's ignored plugins out of both lists where they move no other plugin")
{
	const std::vector<std::string> session{ "Fallout4.esm", "A.esp", "HDTextures.esp" };
	const std::vector<std::string> ignore{ "hdtextures.esp" };
	CHECK(SameLoadOrderIgnoring({ "Fallout4.esm", "A.esp" }, session, ignore));
	CHECK(SameLoadOrderIgnoring({ "fallout4.esm", "a.esp", "HDTextures.esp" }, session, ignore));
	CHECK(!SameLoadOrderIgnoring({ "Fallout4.esm", "A.esp", "B.esp" }, session, ignore));
	CHECK(!SameLoadOrderIgnoring({ "A.esp", "Fallout4.esm" }, session, ignore));  // order still counts
	CHECK(!SameLoadOrderIgnoring({ "Fallout4.esm", "A.esp" }, session, {}));
	CHECK(!SameLoadOrderIgnoring({}, session, ignore));
}

TEST("protocol: SameLoadOrderIgnoring refuses an ignored plugin that moves a kept one's form IDs, counting full and light plugins apart")
{
	const std::vector<std::string> ignore{ "Textures.esp", "Textures.esl" };
	const std::vector<std::string> before{ "Fallout4.esm", "Textures.esp", "Story.esp" };
	CHECK(!SameLoadOrderIgnoring({ "Fallout4.esm", "Story.esp" }, before, ignore));  // Story.esp is 02 there, 01 here
	CHECK(!SameLoadOrderIgnoring({ "Fallout4.esm", "Story.esp", "Textures.esp" }, before, ignore));
	CHECK(SameLoadOrderIgnoring({ "Fallout4.esm", "Textures.esp", "Story.esp" }, before, ignore));

	const auto light = [](std::vector<std::string> a_full, std::initializer_list<std::string> a_light) {
		return ComparedLoadOrder(std::move(a_full), std::vector<std::string>(a_light));
	};
	// A full plugin last, then light ones: the light ones keep their places.
	CHECK(SameLoadOrderIgnoring(light({ "Fallout4.esm", "Story.esp", "Textures.esp" }, { "Weapons.esl" }), light({ "Fallout4.esm", "Story.esp" }, { "Weapons.esl" }), ignore));
	// A light one before another light one moves it.
	CHECK(!SameLoadOrderIgnoring(light({ "Fallout4.esm" }, { "Textures.esl", "Weapons.esl" }), light({ "Fallout4.esm" }, { "Weapons.esl" }), ignore));
	CHECK(SameLoadOrderIgnoring(light({ "Fallout4.esm" }, { "Weapons.esl", "Textures.esl" }), light({ "Fallout4.esm" }, { "Weapons.esl" }), ignore));
	// A light plugin is not the full plugin of the same place.
	CHECK(!SameLoadOrderIgnoring(light({ "Fallout4.esm", "Weapons.esl" }, {}), light({ "Fallout4.esm" }, { "Weapons.esl" }), ignore));
}

TEST("protocol: the HD texture pack is left out of the compared load order only when no full plugin loads after it")
{
	const std::vector<std::string> official{ "Fallout4.esm", "DLCNukaWorld.esm" };
	auto withPack = official;
	withPack.emplace_back("dlcultrahighresolution.esm");
	CHECK(ComparedFullPlugins(withPack) == official);
	CHECK(LoadOrderHash(ComparedLoadOrder(withPack, { "a.esl" })) == LoadOrderHash(ComparedLoadOrder(official, { "a.esl" })));

	auto modded = withPack;
	modded.emplace_back("Story.esp");
	CHECK(ComparedFullPlugins(modded) == modded);
	auto moddedWithout = official;
	moddedWithout.emplace_back("Story.esp");
	CHECK(LoadOrderHash(ComparedLoadOrder(modded, {})) != LoadOrderHash(ComparedLoadOrder(moddedWithout, {})));

	// The hello's list carries the mark between the kinds; the hash ignores case.
	const auto order = ComparedLoadOrder(official, { "A.esl" });
	CHECK(order.size() == 4);
	CHECK(order[2] == LIGHT_PLUGINS);
	CHECK(LoadOrderHash(order) == LoadOrderHash(ComparedLoadOrder({ "FALLOUT4.ESM", "dlcnukaworld.esm" }, { "a.esl" })));
}

TEST("protocol: LoadOrderDifference says texture plugins may differ only when last, when one is in only one game")
{
	const auto session = ComparedLoadOrder({ "Fallout4.esm", "Textures.esp", "Story.esp" }, { "A.esl" });
	const auto theirs = ComparedLoadOrder({ "Fallout4.esm", "Story.esp" }, { "A.esl" });
	const auto reason = LoadOrderDifference(theirs, session, { "textures.esp" });
	CHECK(reason == std::string{ REJECT_LOAD_ORDER } + " Texture plugins may differ only when they load last.");
	CHECK(reason.find("Textures.esp") == std::string::npos);
	CHECK(reason.find(LIGHT_PLUGINS) == std::string::npos);
	CHECK(LoadOrderDifference(theirs, ComparedLoadOrder({ "Fallout4.esm", "Story.esp", "B.esp" }, { "A.esl" })).find("Texture plugins") == std::string::npos);
	// The HD texture pack, before other mods, without being in the host's list.
	CHECK(LoadOrderDifference({ "Fallout4.esm", "Story.esp" }, { "Fallout4.esm", "DLCUltraHighResolution.esm", "Story.esp" }).find("Texture plugins") != std::string::npos);
}

TEST("protocol: Activation round trips and needs a shareable ref")
{
	for (const auto type : { MT::kReportActivation, MT::kActivation }) {
		const Activation in{ 2, 0x000A1B2C };
		const auto       out = DecodeActivation(Encode(in, type));
		REQUIRE(out);
		CHECK(*out == in);
		CHECK(!DecodeActivation(Encode(Activation{ 2, 0xFF000123 }, type)));
		CHECK(!DecodeActivation(Encode(Activation{ 2, 0 }, type)));
	}
}

TEST("protocol: an Activation of a built piece carries its builder and what the press asks, and an old peer's reading refuses it")
{
	for (const auto type : { MT::kReportActivation, MT::kActivation }) {
		for (const auto want : { BuiltWant::kPress, BuiltWant::kOpen, BuiltWant::kClosed }) {
			const Activation in{ 2, 0xFF000123, 0x80000003, want };
			const auto       out = DecodeActivation(Encode(in, type));
			REQUIRE(out);
			CHECK(*out == in);
		}
		auto packet = Encode(Activation{ 2, 0xFF000123, 3, BuiltWant::kOpen }, type);
		CHECK(packet.size() == 1 + 4 + 4 + 4 + 1);
		// What a game before it sent (no builder): refused, as it always was for a runtime reference.
		CHECK(!DecodeActivation(std::span{ packet }.first(9)));
		CHECK(!DecodeActivation(std::span{ packet }.first(13)));
		// No builder, a want past the last, or a byte too many.
		CHECK(!DecodeActivation(Encode(Activation{ 2, 0xFF000123, 0, BuiltWant::kPress }, type)));
		auto badWant = packet;
		badWant.back() = 4;
		CHECK(!DecodeActivation(badWant));
		auto longer = packet;
		longer.push_back(0);
		CHECK(!DecodeActivation(longer));
		// A plugin's reference is sent as before, with no builder: what an old peer reads.
		CHECK(Encode(Activation{ 2, 0x000A1B2C, 3, BuiltWant::kOpen }, type).size() == 1 + 4 + 4 + 1);
	}
}

TEST("protocol: a press says which floor of a lift it goes to, and a floor there is none of, or none said, is refused")
{
	for (const auto type : { MT::kReportActivation, MT::kActivation }) {
		for (const auto floor : { LiftFloor::kNone, LiftFloor::kBottom, LiftFloor::kTop }) {
			const Activation in{ .playerId = 2, .refId = 0x000A1B2C, .floor = floor };
			const auto       out = DecodeActivation(Encode(in, type));
			REQUIRE(out);
			CHECK(*out == in);
		}
		auto packet = Encode(Activation{ .playerId = 2, .refId = 0x000A1B2C }, type);
		packet.back() = 3;
		CHECK(!DecodeActivation(packet));
		packet.pop_back();
		CHECK(!DecodeActivation(packet));
	}
}

TEST("protocol: what a player stands on is a reference every game has, a printable node and a place near it, or nothing at all")
{
	const auto reads = [](const PlayerState& a_state) { return DecodePlayerState(Encode(a_state)).has_value(); };
	auto       none = MakeState(1);
	none.platform = 0;
	none.platformNode.clear();
	none.px = none.py = none.pz = 0.0f;
	const auto packet = Encode(none);
	const auto out = DecodePlayerState(packet);
	REQUIRE(out);
	CHECK(SameState(*out, none));
	CHECK(packet.size() < Encode(MakeState(1)).size());  // nothing of it on the wire but the 0
	CHECK(reads(MakeState(1)));

	const auto with = [](auto a_change) {
		auto state = MakeState(1);
		a_change(state);
		return state;
	};
	CHECK(reads(with([](auto& s) { s.platformNode.clear(); })));
	CHECK(!reads(with([](auto& s) { s.platform = 0xFF000123; })));
	CHECK(!reads(with([](auto& s) { s.platformNode = "Car\xC3\xA9"; })));
	// A control character is dropped as any string is read; one that got past it is refused here.
	CHECK(!with([](auto& s) { s.platformNode = "Car\n"; }).PlatformValid());
	CHECK(!reads(with([](auto& s) { s.px = std::numeric_limits<float>::quiet_NaN(); })));
	CHECK(!reads(with([](auto& s) { s.py = std::numeric_limits<float>::infinity(); })));
	CHECK(!reads(with([](auto& s) { s.pz = PlayerState::MAX_PLATFORM_OFFSET + 1.0f; })));
	CHECK(!with([](auto& s) { s.platformNode = std::string(PlayerState::MAX_PLATFORM_NODE + 1, 'n'); }).PlatformValid());
}

TEST("protocol: BuiltStates round trip, and refuse an empty list, a world reference, an open past 1 and a trailing byte")
{
	for (const auto type : { MT::kReportBuiltStates, MT::kBuiltStates }) {
		const BuiltStates in{ 4, { { 0xFF000042, true }, { 0xFF000043, false } } };
		const auto        out = DecodeBuiltStates(Encode(in, type));
		REQUIRE(out);
		CHECK(*out == in);
		CHECK(!DecodeBuiltStates(Encode(BuiltStates{ 4, {} }, type)));
		CHECK(!DecodeBuiltStates(Encode(BuiltStates{ 4, { { 0x0001F2A4, true } } }, type)));
		auto badOpen = Encode(BuiltStates{ 4, { { 0xFF000042, true } } }, type);
		badOpen.back() = 2;
		CHECK(!DecodeBuiltStates(badOpen));
		auto longer = Encode(in, type);
		longer.push_back(0);
		CHECK(!DecodeBuiltStates(longer));
		// More than a packet holds: the first MAX_BUILT_STATE_ENTRIES go.
		BuiltStates many{ 4, {} };
		for (std::uint32_t i = 0; i < 300; ++i) {
			many.entries.push_back({ 0xFF000100 + i, (i % 2) == 0 });
		}
		const auto cut = DecodeBuiltStates(Encode(many, type));
		REQUIRE(cut);
		CHECK(cut->entries.size() == MAX_BUILT_STATE_ENTRIES);
	}
}

TEST("protocol: a RefState carries its reporter and an ActorDeath where the corpse lies")
{
	const RefState state{ REF_A, RefState::kYes, RefState::kNo, 7 };
	const auto     out = DecodeRefState(Encode(state, MT::kRefStateChanged));
	REQUIRE(out);
	CHECK(*out == state);
	CHECK(out->SameState(RefState{ REF_A, RefState::kYes, RefState::kNo, 9 }));

	const ActorDeath death{ REF_B, 3, true, -59420.5f, 72560.25f, 6174.0f };
	const auto       back = DecodeActorDeath(Encode(death, MT::kActorDied));
	REQUIRE(back);
	CHECK(*back == death);
	CHECK(!DecodeActorDeath(Encode(ActorDeath{ REF_B, 3, true, std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f }, MT::kActorDied)));
}

TEST("protocol: an ActorDeath says whether it was found dead, and then that nobody saw it die")
{
	for (const auto type : { MT::kReportDeath, MT::kActorDied }) {
		const ActorDeath found{ .refId = REF_B, .playerId = 3, .foundDead = true };
		const auto       back = DecodeActorDeath(Encode(found, type));
		REQUIRE(back);
		CHECK(*back == found);
		CHECK(back->foundDead);

		// A death with no place (a corpse with no 3D) is still one seen happening.
		const auto seen = DecodeActorDeath(Encode(ActorDeath{ REF_B, 3, false }, type));
		REQUIRE(seen);
		CHECK(!seen->foundDead);

		// Found dead but killed by the reporter, or lying somewhere: not a found-dead report.
		CHECK(!DecodeActorDeath(Encode(ActorDeath{ .refId = REF_B, .playerId = 3, .killed = true, .foundDead = true }, type)));
		CHECK(!DecodeActorDeath(Encode(ActorDeath{ .refId = REF_B, .playerId = 3, .x = 100.0f, .foundDead = true }, type)));
		CHECK(!DecodeActorDeath(Encode(ActorDeath{ .refId = REF_B, .playerId = 3, .z = -1.0f, .foundDead = true }, type)));
	}
}

TEST("protocol: an ActorDeath can name the player whose blow it was when that is not its reporter, and never with the reporter's own kill")
{
	for (const auto type : { MT::kReportDeath, MT::kActorDied }) {
		const ActorDeath named{ .refId = REF_B, .playerId = 3, .x = 100.0f, .y = -50.0f, .z = 12.0f, .killerId = 4 };
		const auto       back = DecodeActorDeath(Encode(named, type));
		REQUIRE(back);
		CHECK(*back == named);
		CHECK(KillerOf(*back) == 4);

		// The reporter's own kill and another player's at once, or a kill of an NPC nobody saw die: no death at all.
		CHECK(!DecodeActorDeath(Encode(ActorDeath{ .refId = REF_B, .playerId = 3, .killed = true, .killerId = 4 }, type)));
		CHECK(!DecodeActorDeath(Encode(ActorDeath{ .refId = REF_B, .playerId = 3, .foundDead = true, .killerId = 4 }, type)));

		// The layout before the protocol version that added killerId, four bytes short, is refused (a game on it never
		// gets past the hello).
		auto old = Encode(named, type);
		old.resize(old.size() - 4);
		CHECK(!DecodeActorDeath(old));
	}
	// Whose kill the feed shows: the reporter's own, the player it names, or nobody's.
	CHECK(KillerOf(ActorDeath{ .refId = REF_B, .playerId = 3, .killed = true }) == 3);
	CHECK(KillerOf(ActorDeath{ .refId = REF_B, .playerId = 3 }) == 0);
	CHECK(KillerOf(ActorDeath{ .refId = REF_B, .playerId = 3, .foundDead = true }) == 0);
}

TEST("protocol: Explosion round trips and needs a base")
{
	for (const auto type : { MT::kReportExplosion, MT::kExplosion }) {
		const Explosion in{ 3, 0x0001D2EE, -59420.5f, 72560.25f, 6174.0f, 0, 0x0000003C };
		const auto      out = DecodeExplosion(Encode(in, type));
		REQUIRE(out);
		CHECK(*out == in);
		CHECK(!DecodeExplosion(Encode(Explosion{ 3, 0, 1.0f, 2.0f, 3.0f, 0, 0 }, type)));
	}
}

TEST("protocol: an Explosion carries the NPC that set it off, a plugin's or a spawn, and never the player")
{
	for (const auto source : { REF_A, RUNTIME_REF }) {
		const Explosion in{ 3, 0x0001D2EE, 1.0f, 2.0f, 3.0f, 0, 0x0000003C, source };
		const auto      out = DecodeExplosion(Encode(in, MT::kExplosion));
		REQUIRE(out);
		CHECK(out->source == source);
	}
	CHECK(!DecodeExplosion(Encode(Explosion{ 3, 0x0001D2EE, 1.0f, 2.0f, 3.0f, 0, 0x3C, PLAYER_REF_ID }, MT::kReportExplosion)));
	CHECK(!DecodeExplosion(Encode(Explosion{ 3, 0x0001D2EE, 1.0f, 2.0f, 3.0f, 0, 0x3C, 0xFF000000 }, MT::kReportExplosion)));
}

TEST("protocol: Explosion refuses a position that is not a number")
{
	for (const float bad : { NaN, Inf, -Inf }) {
		CHECK(!DecodeExplosion(Encode(Explosion{ 3, 0x0001D2EE, bad, 2.0f, 3.0f, 0, 0 }, MT::kReportExplosion)));
		CHECK(!DecodeExplosion(Encode(Explosion{ 3, 0x0001D2EE, 1.0f, bad, 3.0f, 0, 0 }, MT::kReportExplosion)));
		CHECK(!DecodeExplosion(Encode(Explosion{ 3, 0x0001D2EE, 1.0f, 2.0f, bad, 0, 0 }, MT::kExplosion)));
	}
}

TEST("protocol: a wire's shape round trips with its workshop item, and an item without one stays without")
{
	auto wire = MakeWorkshopItem();
	wire.base = 0x0001D971;  // the game's power wire
	wire.wire = WireShape{ { -62.7f, 24.0f, 37.8f }, 0.05f, 1.5f };
	const auto back = DecodeWorkshopItem(Encode(wire, MT::kWorkshopItem));
	REQUIRE(back);
	REQUIRE(back->wire);
	CHECK(*back == wire);
	const auto batch = DecodeWorkshopItems(Encode(std::vector<WorkshopItem>{ MakeWorkshopItem(), wire, MakeWorkshopItem() }));
	REQUIRE(batch);
	REQUIRE(batch->size() == 3);
	CHECK(!(*batch)[0].wire);
	CHECK((*batch)[1] == wire);
	CHECK(!(*batch)[2].wire);
	// One byte more than before protocol 38 for an item without a wire, 21 with one.
	CHECK(Encode(wire, MT::kWorkshopItem).size() == Encode(MakeWorkshopItem(), MT::kWorkshopItem).size() + 20);
}

TEST("protocol: a wire's shape that is no number, or past what the game strings, spoils its item")
{
	const auto with = [](WireShape a_shape) {
		auto item = MakeWorkshopItem();
		item.wire = a_shape;
		return Encode(item, MT::kReportWorkshopItem);
	};
	for (const float bad : { NaN, Inf, -Inf }) {
		for (int axis = 0; axis < 3; ++axis) {
			WireShape shape;
			shape.halfExtents[axis] = bad;
			CHECK(!DecodeWorkshopItem(with(shape)));
		}
		CHECK(!DecodeWorkshopItem(with(WireShape{ {}, bad, 1.5f })));
		CHECK(!DecodeWorkshopItem(with(WireShape{ {}, 0.05f, bad })));
	}
	CHECK(!DecodeWorkshopItem(with(WireShape{ { MAX_WIRE_HALF_LENGTH * 2.0f, 0.0f, 0.0f }, 0.05f, 1.5f })));
	CHECK(!DecodeWorkshopItem(with(WireShape{ {}, -0.1f, 1.5f })));
	CHECK(!DecodeWorkshopItem(with(WireShape{ {}, MAX_WIRE_SLACK + 1.0f, 1.5f })));
	CHECK(!DecodeWorkshopItem(with(WireShape{ {}, 0.05f, 0.0f })));
	CHECK(!DecodeWorkshopItem(with(WireShape{ {}, 0.05f, MAX_WIRE_THICKNESS * 2.0f })));
	CHECK(DecodeWorkshopItem(with(WireShape{ { MAX_WIRE_HALF_LENGTH, -MAX_WIRE_HALF_LENGTH, 0.0f }, MAX_WIRE_SLACK, MAX_WIRE_THICKNESS })));
	// The byte that says whether a shape follows is 0 or 1, nothing else.
	auto bytes = Encode(MakeWorkshopItem(), MT::kReportWorkshopItem);
	bytes.back() = 2;
	CHECK(!DecodeWorkshopItem(bytes));
	// An item as a build before protocol 38 wrote it (no such byte) is refused on the wire, and read only
	// where the session file says its layout has none.
	bytes.pop_back();
	CHECK(!DecodeWorkshopItem(bytes));
	auto batch = Encode(std::vector<WorkshopItem>{ MakeWorkshopItem() });
	batch.pop_back();
	CHECK(!DecodeWorkshopItems(batch));
	const auto old = DecodeWorkshopItemsBeforeWires(batch);
	REQUIRE(old);
	REQUIRE(old->size() == 1);
	CHECK((*old)[0] == MakeWorkshopItem());
}

TEST("protocol: WorkshopItem refuses a position, rotation or scale that is not a number")
{
	for (const float bad : { NaN, Inf, -Inf }) {
		for (int axis = 0; axis < 3; ++axis) {
			auto moved = MakeWorkshopItem();
			moved.position[axis] = bad;
			CHECK(!DecodeWorkshopItem(Encode(moved, MT::kReportWorkshopItem)));
			auto turned = MakeWorkshopItem();
			turned.rotation[axis] = bad;
			CHECK(!DecodeWorkshopItem(Encode(turned, MT::kReportWorkshopItem)));
		}
		auto scaled = MakeWorkshopItem();
		scaled.scale = bad;
		CHECK(!DecodeWorkshopItem(Encode(scaled, MT::kReportWorkshopItem)));
		// One bad item spoils a catch-up packet.
		CHECK(!DecodeWorkshopItems(Encode(std::vector<WorkshopItem>{ MakeWorkshopItem(), scaled })));
	}
}

TEST("protocol: Face refuses weights and bones that are not numbers")
{
	for (const float bad : { NaN, Inf }) {
		auto heavy = MakeFace();
		heavy.weight[2] = bad;
		CHECK(!DecodeFace(Encode(heavy, MT::kReportFace)));
		auto bent = MakeFace();
		bent.bones[0].rotation[1] = bad;
		CHECK(!DecodeFace(Encode(bent, MT::kReportFace)));
		auto stretched = MakeFace();
		stretched.bones[0].scale[0] = bad;
		CHECK(!DecodeFace(Encode(stretched, MT::kReportFace)));
	}
}

TEST("protocol: a player's own direction and aim pitch, as their graph has them, arrive as sent")
{
	// Live, the player's graph read Direction 0, 0.25, 0.5 and 0.75 going forward, right, back and left, and
	// Pitch +-25.5 looking up and down.
	CHECK(PackDirection(0.0f) == 0);
	CHECK(PackDirection(0.25f) == 64);
	CHECK(PackDirection(0.5f) == 128);
	CHECK(PackDirection(0.75f) == 192);
	CHECK(PackDirection(1.0f) == 0);
	CHECK(PackDirection(-0.25f) == 192);
	CHECK(PackDirection(std::numeric_limits<float>::quiet_NaN()) == 0);
	CHECK(PackPitch(25.515f) == 26);
	CHECK(PackPitch(-25.515f) == -26);
	CHECK(PackPitch(400.0f) == 90);
	CHECK(PackPitch(std::numeric_limits<float>::infinity()) == 0);
	for (const auto& [turns, degrees] : { std::pair{ 0.25f, 25.515f }, std::pair{ 0.75f, -25.515f }, std::pair{ 0.5f, 0.0f } }) {
		auto in = MakeState(3);
		in.direction = PackDirection(turns);
		in.pitch = PackPitch(degrees);
		const auto out = DecodePlayerState(Encode(in));
		REQUIRE(out);
		CHECK(UnpackDirection(out->direction) == turns);
		CHECK(std::abs(out->pitch - degrees) < 0.5f);
		// And in the server's batch to everyone else.
		const auto batch = DecodePlayerStates(Encode(PlayerStates{ 9, { { 7, in } } }));
		REQUIRE(batch);
		REQUIRE(batch->players.size() == 1);
		CHECK(batch->players[0].state.direction == in.direction);
		CHECK(batch->players[0].state.pitch == in.pitch);
	}
}

// A renamed gun's name past MAX_ITEM_NAME_LENGTH bytes is cut at a whole character: half of one would show as junk.
TEST("protocol: a string cut to its length on the wire never ends inside a UTF-8 character")
{
	Protocol::DroppedItem item;
	item.nonce = 1;
	item.base = 0x0004F46A;
	item.count = 1;
	item.worldspace = 0x3C;
	for (const std::string tail : { "\xC3\xA9", "\xE6\x97\xA5", "\xF0\x9F\x94\xAB" }) {  // é, 日, a pistol emoji
		item.name = std::string(Protocol::MAX_ITEM_NAME_LENGTH - 1, 'a') + tail;
		const auto read = Protocol::DecodeDroppedItem(Protocol::Encode(item, Protocol::MessageType::kReportDrop));
		REQUIRE(read);
		CHECK(read->name == std::string(Protocol::MAX_ITEM_NAME_LENGTH - 1, 'a'));
	}
	item.name = std::string(Protocol::MAX_ITEM_NAME_LENGTH - 2, 'a') + "\xC3\xA9";  // fits whole
	CHECK(Protocol::DecodeDroppedItem(Protocol::Encode(item, Protocol::MessageType::kReportDrop))->name == item.name);
	CHECK(Protocol::Utf8Prefix("abc", 2) == "ab");
	CHECK(Protocol::Utf8Prefix("\xC3\xA9", 1).empty());
	CHECK(Protocol::Utf8Prefix("", 0).empty());
}

// A gift (src/game/GiftBook.h) is a drop with the container it was put in: the holder travels with it, a plugin's
// reference every game has, and a gift is one item. A drop with no holder lies loose, as before.
TEST("protocol: a gift round trips with its holder; one whose holder isn't a plugin's reference, or of more than one item, is refused")
{
	Protocol::DroppedItem gift{ .nonce = 7, .base = 0x0004F46A, .count = 1, .templateIndex = 2, .mods = { { 0x0004F46B, 0, 0 } }, .worldspace = 0x3C, .holder = 0x0001D9F6 };
	for (const auto type : { Protocol::MessageType::kReportDrop, Protocol::MessageType::kDropPlaced }) {
		const auto read = Protocol::DecodeDroppedItem(Protocol::Encode(gift, type));
		REQUIRE(read);
		CHECK(*read == gift);
	}
	auto loose = gift;
	loose.holder = 0;
	loose.count = 30;
	CHECK(Protocol::DecodeDroppedItem(Protocol::Encode(loose, Protocol::MessageType::kReportDrop)) == loose);

	auto runtime = gift;
	runtime.holder = 0xFF001234;  // a container made at runtime with no builder: no other game can name it
	CHECK(!Protocol::DecodeDroppedItem(Protocol::Encode(runtime, Protocol::MessageType::kReportDrop)));
	auto player = gift;
	player.holder = Protocol::PLAYER_REF_ID;
	CHECK(!Protocol::DecodeDroppedItem(Protocol::Encode(player, Protocol::MessageType::kReportDrop)));
	auto stack = gift;
	stack.count = 2;  // each item put in is a gift of its own
	CHECK(!Protocol::DecodeDroppedItem(Protocol::Encode(stack, Protocol::MessageType::kReportDrop)));

	// In a list too, after the loose ones.
	const Protocol::DropList list{ true, { loose, gift } };
	const auto               listed = Protocol::DecodeDropList(Protocol::Encode(list));
	REQUIRE(listed);
	CHECK(*listed == list);
}

// A gift in a container a player built (0.30.0) names the piece by its key: its builder follows the holder, only for a
// holder in the runtime range, so a gift in a plugin's container is the bytes it always was.
TEST("protocol: a gift in a built container carries its builder after the holder, and only there")
{
	Protocol::DroppedItem gift{ .nonce = 7, .base = 0x0004F46A, .count = 1, .templateIndex = 2, .mods = { { 0x0004F46B, 0, 0 } }, .worldspace = 0x3C, .holder = 0x0001D9F6 };
	auto                  built = gift;
	built.holder = 0xFF000800;
	built.holderBuilder = 3;
	for (const auto type : { Protocol::MessageType::kReportDrop, Protocol::MessageType::kDropPlaced }) {
		const auto bytes = Protocol::Encode(built, type);
		CHECK(bytes.size() == Protocol::Encode(gift, type).size() + 4);  // the builder, and nothing else
		const auto read = Protocol::DecodeDroppedItem(bytes);
		REQUIRE(read);
		CHECK(*read == built);
	}
	// A builder id (a character's pieces kept apart) and BUILT_ELSEWHERE are builders like any.
	for (const auto builder : { 0x8001'0003u, Protocol::BUILT_ELSEWHERE }) {
		auto other = built;
		other.holderBuilder = builder;
		CHECK(Protocol::DecodeDroppedItem(Protocol::Encode(other, Protocol::MessageType::kDropPlaced)) == other);
	}
	// A plugin's container never carries one: its bytes are the same as before 0.30.0, and a builder given is not sent.
	auto plugin = gift;
	plugin.holderBuilder = 3;
	CHECK(Protocol::Encode(plugin, Protocol::MessageType::kDropPlaced) == Protocol::Encode(gift, Protocol::MessageType::kDropPlaced));
	// A built holder with no builder, or of more than one item, or 0xFF000000 (no reference), is refused.
	auto none = built;
	none.holderBuilder = 0;
	CHECK(!Protocol::DecodeDroppedItem(Protocol::Encode(none, Protocol::MessageType::kReportDrop)));
	auto stack = built;
	stack.count = 2;
	CHECK(!Protocol::DecodeDroppedItem(Protocol::Encode(stack, Protocol::MessageType::kReportDrop)));
	auto top = built;
	top.holder = 0xFF000000;
	CHECK(!Protocol::DecodeDroppedItem(Protocol::Encode(top, Protocol::MessageType::kReportDrop)));
	// Cut short after the holder: refused.
	auto cut = Protocol::Encode(built, Protocol::MessageType::kReportDrop);
	cut.resize(cut.size() - 2);
	CHECK(!Protocol::DecodeDroppedItem(cut));
	// In a list, and in the session file's list with the characters after it.
	auto kept = built;
	kept.dropId = 9;
	kept.ownerCharacter = 0x1111222233334444ull;
	const Protocol::DropList list{ true, { gift, built } };
	CHECK(Protocol::DecodeDropList(Protocol::Encode(list)) == list);
	const Protocol::DropList file{ true, { kept } };
	CHECK(Protocol::DecodeDropListWithCharacters(Protocol::EncodeWithCharacters(file)) == file);
}

// The session files from before gifts held their drops without a holder (SessionFile::GIFTS): their codec stays, and
// every drop it reads lies loose. The two never read as each other.
TEST("protocol: a drop list of the layout before holders reads as loose drops, and neither layout reads as the other")
{
	Protocol::DroppedItem drop{ .dropId = 3, .ownerId = 2, .nonce = 7, .base = 0x0001F276, .count = 120, .templateIndex = 0xFFFF, .cell = 0x0001A2B3, .takerId = 5 };
	const Protocol::DropList list{ true, { drop, drop } };
	const auto               old = Protocol::DecodeDropListBeforeHolders(Protocol::EncodeBeforeHolders(list));
	REQUIRE(old);
	CHECK(*old == list);
	CHECK(!Protocol::DecodeDropList(Protocol::EncodeBeforeHolders(list)));
	CHECK(!Protocol::DecodeDropListBeforeHolders(Protocol::Encode(list)));
	CHECK(Protocol::EncodeBeforeHolders(Protocol::DropList{}) == Protocol::Encode(Protocol::DropList{}));  // nothing to hold
}

// A drop's owner's and taker's characters are the server's own (its book and session file since SessionFile::CHARACTERS):
// never on the wire, and the file's list reads only as the file's.
TEST("protocol: a drop's characters go only into the session file's list, which no other layout reads")
{
	Protocol::DroppedItem drop{ .dropId = 3, .ownerId = 2, .nonce = 7, .base = 0x0001F276, .count = 1, .templateIndex = 0xFFFF, .cell = 0x0001A2B3, .takerId = 5,
		.holder = 0x0001D9F6, .ownerCharacter = 0x1111222233334444ull, .takerCharacter = 0x8000000000ABCDEFull };
	const Protocol::DropList list{ true, { drop } };
	const auto               file = Protocol::DecodeDropListWithCharacters(Protocol::EncodeWithCharacters(list));
	REQUIRE(file);
	CHECK(*file == list);
	const auto wire = Protocol::DecodeDropList(Protocol::Encode(list));
	REQUIRE(wire);
	CHECK(wire->drops[0].ownerCharacter == 0);
	CHECK(wire->drops[0].takerCharacter == 0);
	const auto placed = Protocol::DecodeDroppedItem(Protocol::Encode(drop, Protocol::MessageType::kDropPlaced));
	REQUIRE(placed);
	CHECK(placed->ownerCharacter == 0);
	CHECK(placed->takerCharacter == 0);
	CHECK(!Protocol::DecodeDropList(Protocol::EncodeWithCharacters(list)));
	CHECK(!Protocol::DecodeDropListWithCharacters(Protocol::Encode(list)));
}

// A drop record says whose world it is, last, and a record without it is refused like any other cut one.
TEST("protocol: a drop record carries its world's character")
{
	const Protocol::DropRecord record{ 0x1122334455667788ull, { 7, 8 }, { 3 }, 0x0123456789ABCDEFull };
	const auto                 bytes = Protocol::Encode(record);
	const auto                 read = Protocol::DecodeDropRecord(bytes);
	REQUIRE(read);
	CHECK(*read == record);
	for (std::size_t cut = 1; cut <= 8; ++cut) {
		CHECK(!Protocol::DecodeDropRecord(std::vector<std::uint8_t>(bytes.begin(), bytes.end() - static_cast<std::ptrdiff_t>(cut))));
	}
	auto longer = bytes;
	longer.push_back(0);
	CHECK(!Protocol::DecodeDropRecord(longer));
}

// The host's bContainerGifts is welcome flag bit 64, alone: no other rule moves with it, and a welcome without it is off.
// (The rule itself is on by default since 0.30.0.)
TEST("protocol: the container gifts rule is the welcome's flag bit 64")
{
	Protocol::Welcome welcome{ 9, 0x1122334455667788ull, false, true, {} };
	CHECK(welcome.rules.containerGifts);  // the default
	CHECK(Protocol::DecodeWelcome(Protocol::Encode(welcome))->rules.containerGifts);
	welcome.rules.containerGifts = false;
	CHECK(!Protocol::DecodeWelcome(Protocol::Encode(welcome))->rules.containerGifts);
	welcome.rules.containerGifts = true;
	const auto bytes = Protocol::Encode(welcome);
	const auto read = Protocol::DecodeWelcome(bytes);
	REQUIRE(read);
	CHECK(read->rules == welcome.rules);
	auto off = welcome;
	off.rules.containerGifts = false;
	const auto plain = Protocol::Encode(off);
	REQUIRE(plain.size() == bytes.size());
	std::size_t differ = 0;
	for (std::size_t i = 0; i < bytes.size(); ++i) {
		if (bytes[i] != plain[i]) {
			++differ;
			CHECK((bytes[i] ^ plain[i]) == 64);
		}
	}
	CHECK(differ == 1);
}

// The host's bSaveOnDown is welcome flag bit 128, alone: bit 64 is bContainerGifts, and the two never share a bit.
TEST("protocol: the save on down rule is the welcome's flag bit 128, apart from container gifts")
{
	Protocol::Welcome welcome{ 9, 0x1122334455667788ull, false, true, {} };
	welcome.rules.containerGifts = false;
	CHECK(!Protocol::DecodeWelcome(Protocol::Encode(welcome))->rules.saveOnDown);
	auto on = welcome;
	on.rules.saveOnDown = true;
	const auto bytes = Protocol::Encode(on);
	const auto plain = Protocol::Encode(welcome);
	REQUIRE(bytes.size() == plain.size());
	std::size_t differ = 0;
	for (std::size_t i = 0; i < bytes.size(); ++i) {
		if (bytes[i] != plain[i]) {
			++differ;
			CHECK((bytes[i] ^ plain[i]) == 128);
		}
	}
	CHECK(differ == 1);
	const auto read = Protocol::DecodeWelcome(bytes);
	REQUIRE(read);
	CHECK(read->rules.saveOnDown);
	CHECK(!read->rules.containerGifts);
	// Both on: each reads back as its own.
	on.rules.containerGifts = true;
	const auto both = Protocol::DecodeWelcome(Protocol::Encode(on));
	REQUIRE(both);
	CHECK(both->rules == on.rules);
}

TEST("protocol: the welcome carries the host's sQuests (protocol 58); a rule this build doesn't know shares the story's quests only")
{
	static_assert(LAST_NUMBER >= 58);  // sQuests came in 58
	for (const auto quests : { QuestRule::kStory, QuestRule::kSafe }) {
		const auto out = DecodeWelcome(Encode(Welcome{ 3, 4, false, true, SessionRules{ .quests = quests } }));
		REQUIRE(out);
		CHECK(out->rules.quests == quests);
		CHECK(out->rules.npcLevel == SessionRules{}.npcLevel);
		CHECK(out->rules.legendary == SessionRules{}.legendary);
	}
	// The byte after legendary's, before 64's two bytes, 67's and 68's (the shared workshop's two bytes), 0.25.0's per-player loot
	// byte and the host's id.
	auto bytes = Encode(Welcome{ 3, 4, false, true, SessionRules{ .legendary = LegendaryRule::kHost, .quests = QuestRule::kSafe } });
	auto& questsByte = bytes[bytes.size() - 22];
	CHECK(questsByte == static_cast<std::uint8_t>(QuestRule::kSafe));
	questsByte = QUEST_RULES;
	const auto odd = DecodeWelcome(bytes);
	REQUIRE(odd);
	CHECK(odd->rules.quests == QuestRule::kStory);
	CHECK(odd->rules.legendary == LegendaryRule::kHost);
	CHECK(odd->rules.sharedWorkshop);
	CHECK(SessionRules{ .quests = static_cast<QuestRule>(9) }.Clamped().quests == QuestRule::kStory);
	// A welcome of 57's, without it (nor 64's, 67's and 0.25.0's bytes), is short.
	bytes.resize(bytes.size() - 21);
	CHECK(!DecodeWelcome(bytes));
}

TEST("protocol: the welcome carries the host's iCatchUpXp and iGroupDifficulty (protocol 64), each within its limit; a welcome without them is short")
{
	static_assert(LAST_NUMBER >= 64);  // both came in 64
	CHECK(SessionRules{}.catchUpXp == 10);     // on, modestly, unless the host says otherwise
	CHECK(SessionRules{}.groupDifficulty == 0);  // off unless the host says
	for (const std::uint8_t percent : std::array<std::uint8_t, 3>{ 0, 10, 100 }) {
		const auto out = DecodeWelcome(Encode(Welcome{ 3, 4, false, true, SessionRules{ .quests = QuestRule::kSafe, .catchUpXp = percent, .groupDifficulty = static_cast<std::uint8_t>(percent * 2) } }));
		REQUIRE(out);
		CHECK(out->rules.catchUpXp == percent);
		CHECK(out->rules.groupDifficulty == percent * 2);
		CHECK(out->rules.quests == QuestRule::kSafe);
	}
	// The two bytes after quests', before 67's and 68's (the shared workshop's two bytes), 0.25.0's and the host's four; past their limits they
	// are their limits (a level behind doubles the XP already; two players thrice as tough is enough).
	auto bytes = Encode(Welcome{ 3, 4, false, true, SessionRules{ .catchUpXp = 10, .groupDifficulty = 50 } });
	auto& catchUpByte = bytes[bytes.size() - 21];
	auto& difficultyByte = bytes[bytes.size() - 20];
	CHECK(catchUpByte == 10);
	CHECK(difficultyByte == 50);
	catchUpByte = 250;
	difficultyByte = 255;
	const auto wild = DecodeWelcome(bytes);
	REQUIRE(wild);
	CHECK(wild->rules.catchUpXp == SessionRules::MAX_CATCH_UP_XP);
	CHECK(wild->rules.groupDifficulty == SessionRules::MAX_GROUP_DIFFICULTY);
	CHECK(SessionRules{ .catchUpXp = 101 }.Clamped().catchUpXp == 100);
	CHECK(SessionRules{ .groupDifficulty = 201 }.Clamped().groupDifficulty == 200);
	// A welcome of 63's, without them (nor 67's, 68's and 0.25.0's bytes), is short; so is one cut between them.
	bytes.resize(bytes.size() - 19);
	bytes.pop_back();
	CHECK(!DecodeWelcome(bytes));
	bytes.pop_back();
	CHECK(!DecodeWelcome(bytes));
}

TEST("protocol: the welcome carries the host's bSharedWorkshop and the host's own game's id (protocol 67), last; a welcome without them is short")
{
	static_assert(LAST_NUMBER >= 67);  // both came in 67
	CHECK(SessionRules{}.sharedWorkshop);  // on unless the host says otherwise
	// The host's own game's id: 0 on a dedicated server.
	for (const std::uint32_t hostId : { 0u, 1u, 7u, 0xA1B2C3D4u }) {
		const auto out = DecodeWelcome(Encode(Welcome{ 3, 4, false, true, SessionRules{ .catchUpXp = 20, .groupDifficulty = 30 }, hostId }));
		REQUIRE(out);
		CHECK(out->hostId == hostId);
		CHECK(out->playerId == 3);
		CHECK(out->sessionId == 4);
		CHECK(out->rules.catchUpXp == 20);  // 64's bytes still before 67's
		CHECK(out->rules.groupDifficulty == 30);
	}
	for (const bool on : { false, true }) {
		const auto out = DecodeWelcome(Encode(Welcome{ 3, 4, false, true, SessionRules{ .sharedWorkshop = on } }));
		REQUIRE(out);
		CHECK(out->rules.sharedWorkshop == on);
	}
	// The shared workshop's byte after 64's groupDifficulty, its edit byte (bSharedWorkshopEdit) after that, the per-player loot
	// byte (0.25.0), then the host's id, little-endian, the welcome's last four.
	auto bytes = Encode(Welcome{ 3, 4, false, true, SessionRules{ .groupDifficulty = 50, .sharedWorkshop = true, .sharedWorkshopEdit = false }, 0x01020304u });
	CHECK(bytes[bytes.size() - 20] == 50);
	CHECK(bytes[bytes.size() - 19] == 1);
	CHECK(bytes[bytes.size() - 18] == 0);
	CHECK(bytes[bytes.size() - 17] == 0);  // per-player loot: off
	CHECK(bytes[bytes.size() - 16] == 1);  // creatures' kill moves (0.37.0): on
	CHECK(bytes[bytes.size() - 15] == 0);  // who may build (0.37.0): everyone
	CHECK(bytes[bytes.size() - 14] == 1);  // everybody down, a new start together: on
	CHECK(bytes[bytes.size() - 13] == 0);  // storage kept with the switch off (0.44.0): not here
	CHECK(bytes[bytes.size() - 12] == 0x04);
	CHECK(bytes[bytes.size() - 9] == 0x01);  // the two counts of going back follow (after 0.42.1)
	// A welcome of 65's, without them, is short; so is one cut anywhere from the host's id on.
	for (int i = 0; i < 18; ++i) {
		bytes.pop_back();
		CHECK(!DecodeWelcome(bytes));
	}
}

TEST("protocol: the welcome carries the host's bPerPlayerLoot (0.25.0), off unless the host says, its own byte before the host's id")
{
	CHECK(!SessionRules{}.perPlayerLoot);  // the loot is the session's unless the host says otherwise
	for (const bool on : { false, true }) {
		const Welcome welcome{ 3, 4, false, true, SessionRules{ .sharedWorkshopEdit = false, .perPlayerLoot = on }, 0x01020304u };
		const auto    out = DecodeWelcome(Encode(welcome));
		REQUIRE(out);
		CHECK(out->rules.perPlayerLoot == on);
		CHECK(out->rules == welcome.rules);  // no other rule moves with it
		CHECK(out->hostId == 0x01020304u);
	}
	// The byte after bSharedWorkshopEdit's, and nothing else differs; any value but 0 is on.
	auto       bytes = Encode(Welcome{ 3, 4, false, true, SessionRules{ .perPlayerLoot = true }, 7 });
	const auto plain = Encode(Welcome{ 3, 4, false, true, SessionRules{}, 7 });
	REQUIRE(bytes.size() == plain.size());
	for (std::size_t i = 0; i < bytes.size(); ++i) {
		CHECK((bytes[i] != plain[i]) == (i == bytes.size() - 17));
	}
	bytes[bytes.size() - 17] = 9;
	const auto odd = DecodeWelcome(bytes);
	REQUIRE(odd);
	CHECK(odd->rules.perPlayerLoot);
	CHECK(odd->rules.sharedWorkshopEdit);
	CHECK(odd->hostId == 7);
}

TEST("protocol: the welcome carries the host's bCreatureKillMoves (0.37.0), on unless the host says, its own byte before the host's id")
{
	CHECK(SessionRules{}.creatureKillMoves);
	const Welcome off{ 3, 4, false, true, SessionRules{ .creatureKillMoves = false }, 7 };
	const auto    out = DecodeWelcome(Encode(off));
	REQUIRE(out);
	CHECK(out->rules == off.rules);  // no other rule moves with it
	CHECK(out->hostId == 7);
	const auto bytes = Encode(off), plain = Encode(Welcome{ 3, 4, false, true, SessionRules{}, 7 });
	REQUIRE(bytes.size() == plain.size());
	for (std::size_t i = 0; i < bytes.size(); ++i) {
		CHECK((bytes[i] != plain[i]) == (i == bytes.size() - 16));
	}
}

TEST("protocol: the welcome carries who may build at the host's settlements (0.37.0), everyone unless the host says, its own byte before the host's id")
{
	CHECK(SessionRules{}.whoBuilds == BuildRule::kEveryone);
	for (const auto rule : { BuildRule::kEveryone, BuildRule::kChosen, BuildRule::kHostOnly }) {
		const Welcome welcome{ 3, 4, false, true, SessionRules{ .whoBuilds = rule }, 7 };
		const auto    out = DecodeWelcome(Encode(welcome));
		REQUIRE(out);
		CHECK(out->rules == welcome.rules);  // no other rule moves with it
		CHECK(out->hostId == 7);
	}
	// A rule past the known ones is the default, as any other.
	auto bytes = Encode(Welcome{ 3, 4, false, true, SessionRules{ .whoBuilds = BuildRule::kHostOnly }, 7 });
	CHECK(bytes[bytes.size() - 15] == 2);
	bytes[bytes.size() - 15] = BUILD_RULES;
	const auto odd = DecodeWelcome(bytes);
	REQUIRE(odd);
	CHECK(odd->rules.whoBuilds == BuildRule::kEveryone);
}

TEST("protocol: the welcome carries the host's rule for a new start with everybody down, on unless the host says, its own byte before the host's id")
{
	CHECK(SessionRules{}.groupRestart);
	const Welcome off{ 3, 4, false, true, SessionRules{ .groupRestart = false }, 7 };
	const auto    out = DecodeWelcome(Encode(off));
	REQUIRE(out);
	CHECK(out->rules == off.rules);  // no other rule moves with it
	CHECK(out->hostId == 7);
	const auto bytes = Encode(off), plain = Encode(Welcome{ 3, 4, false, true, SessionRules{}, 7 });
	REQUIRE(bytes.size() == plain.size());
	for (std::size_t i = 0; i < bytes.size(); ++i) {
		CHECK((bytes[i] != plain[i]) == (i == bytes.size() - 14));
	}
}

TEST("protocol: a quest reward round trips, and a bad one is refused")
{
	const QuestReward line{ 0, 0, RewardKind::kLine, REF_A, REF_B, 0, { { 0x0000000F, 500 }, { 0x00033778, 2 } } };
	CHECK(DecodeQuestReward(Encode(line)) == line);
	const QuestReward stage{ 7, 2, RewardKind::kStage, REF_A, 30, 150, {}, 0x5EED0001 };
	CHECK(DecodeQuestReward(Encode(stage, MT::kQuestReward)) == stage);

	// Nothing in it; no quest; a line with no line, a stage past a stage's range; too much XP.
	CHECK(!DecodeQuestReward(Encode(QuestReward{ 0, 0, RewardKind::kLine, REF_A, REF_B, 0, {} })));
	CHECK(!DecodeQuestReward(Encode(QuestReward{ 0, 0, RewardKind::kLine, 0, REF_B, 10, {} })));
	CHECK(!DecodeQuestReward(Encode(QuestReward{ 0, 0, RewardKind::kLine, REF_A, 0, 10, {} })));
	CHECK(!DecodeQuestReward(Encode(QuestReward{ 0, 0, RewardKind::kStage, REF_A, 0x10000, 10, {} })));
	CHECK(!DecodeQuestReward(Encode(QuestReward{ 0, 0, RewardKind::kStage, REF_A, 30, MAX_REWARD_XP + 1, {} })));
	// An item that is the player, a runtime form or none, or a count of none or too many.
	for (const RewardItem bad : { RewardItem{ PLAYER_REF_ID, 1 }, RewardItem{ 0xFF000001, 1 }, RewardItem{ 0, 1 }, RewardItem{ 0x0000000F, 0 },
			 RewardItem{ 0x0000000F, -5 }, RewardItem{ 0x0000000F, MAX_ITEM_COUNT + 1 } }) {
		CHECK(!DecodeQuestReward(Encode(QuestReward{ 0, 0, RewardKind::kStage, REF_A, 30, 0, { bad } })));
	}
	// The server's names the reward, who turned it in and the server's run.
	CHECK(!DecodeQuestReward(Encode(QuestReward{ 0, 2, RewardKind::kStage, REF_A, 30, 150, {}, 9 }, MT::kQuestReward)));
	CHECK(!DecodeQuestReward(Encode(QuestReward{ 7, 0, RewardKind::kStage, REF_A, 30, 150, {}, 9 }, MT::kQuestReward)));
	CHECK(!DecodeQuestReward(Encode(QuestReward{ 7, 2, RewardKind::kStage, REF_A, 30, 150, {}, 0 }, MT::kQuestReward)));
	{
		Writer w{ MT::kReportQuestReward };
		w.U32(0);
		w.U32(0);
		w.U32(0);
		w.U8(2);  // no such kind
		w.U32(REF_A);
		w.U32(30);
		w.U32(10);
		w.U8(0);
		CHECK(!DecodeQuestReward(w.Data()));
	}
	{
		Writer w{ MT::kReportQuestReward };
		w.U32(0);
		w.U32(0);
		w.U32(0);
		w.U8(1);
		w.U32(REF_A);
		w.U32(30);
		w.U32(10);
		w.U8(static_cast<std::uint8_t>(MAX_REWARD_ITEMS + 1));  // more items than a reward holds
		for (std::size_t i = 0; i <= MAX_REWARD_ITEMS; ++i) {
			w.U32(0x0000000F);
			w.U32(1);
		}
		CHECK(!DecodeQuestReward(w.Data()));
	}
}

TEST("protocol: PlayerStatus carries the NPC the player talks to, and refuses one that is no actor reference")
{
	for (const auto type : { MT::kReportStatus, MT::kPlayerStatus }) {
		PlayerStatus in{ 5, 0x0001D5E0, 0x0001A2B3, 60, 12 };
		in.menu = MenuKind::kTalking;
		in.talkingTo = REF_A;
		const auto out = DecodePlayerStatus(Encode(in, type));
		REQUIRE(out);
		CHECK(out->talkingTo == REF_A);
		CHECK(*out == in);
		in.talkingTo = PLAYER_REF_ID;  // the player is no NPC to talk to
		CHECK(!DecodePlayerStatus(Encode(in, type)));
		// A status from before protocol 86 (no talk partner) is cut short: refused, not read past its end.
		auto old = Encode(PlayerStatus{ 5 }, type);
		old.resize(old.size() - 4);
		CHECK(!DecodePlayerStatus(old));
	}
}

TEST("protocol: each menu kind has a name the logs and the developer HUD share, none for no menu")
{
	namespace MK = Protocol::MenuKind;
	CHECK(MK::Name(MK::kNone).empty());
	CHECK(MK::Name(MK::kPipboy) == "pipboy");
	CHECK(MK::Name(MK::kTalking) == "talking");
	CHECK(MK::Name(MK::kOther) == "other");
	CHECK(MK::Name(MK::kMax + 1) == "unknown");
	// A name for every kind, none twice.
	for (std::uint8_t a = MK::kPipboy; a <= MK::kMax; ++a) {
		CHECK(!MK::Name(a).empty());
		for (std::uint8_t b = MK::kPipboy; b < a; ++b) {
			CHECK(MK::Name(a) != MK::Name(b));
		}
	}
}

TEST("protocol: KillMove round trips, and refuses what no game sends")
{
	for (const auto type : { MT::kReportKillMove, MT::kKillMove }) {
		const auto mine = DecodeKillMove(Encode(KillMove{ 4, 0, REF_A, 0x001EF20D }, type));
		REQUIRE(mine);
		CHECK(mine->playerId == 4);
		CHECK(mine->attacker == 0u);
		CHECK(mine->victim == REF_A);
		CHECK(mine->idle == 0x001EF20Du);
		const auto npc = DecodeKillMove(Encode(KillMove{ 4, REF_B, RUNTIME_REF, 0x00047FBE }, type));  // a spawn as the victim
		REQUIRE(npc);
		CHECK(npc->attacker == REF_B);
		CHECK(npc->victim == RUNTIME_REF);
	}
	CHECK(!DecodeKillMove(Encode(KillMove{ 4, 0, 0, 0x001EF20D }, MT::kReportKillMove)));              // no victim
	CHECK(!DecodeKillMove(Encode(KillMove{ 4, REF_A, REF_A, 0x001EF20D }, MT::kReportKillMove)));      // on itself
	CHECK(!DecodeKillMove(Encode(KillMove{ 4, 0, PLAYER_REF_ID, 0x001EF20D }, MT::kReportKillMove)));  // a player
	CHECK(!DecodeKillMove(Encode(KillMove{ 4, PLAYER_REF_ID, REF_A, 0x001EF20D }, MT::kReportKillMove)));
	CHECK(!DecodeKillMove(Encode(KillMove{ 4, 0, REF_A, 0 }, MT::kReportKillMove)));            // no idle
	CHECK(!DecodeKillMove(Encode(KillMove{ 4, 0, REF_A, 0xFF000123 }, MT::kReportKillMove)));   // a runtime idle
}

TEST("protocol: a press on a part of a built piece carries the part's base, for that want alone")
{
	for (const auto type : { MT::kReportActivation, MT::kActivation }) {
		const Activation in{ 2, 0xFF000123, 3, BuiltWant::kPart, 0x03000BE1 };
		auto             packet = Encode(in, type);
		CHECK(packet.size() == 1 + 4 + 4 + 4 + 1 + 4);
		const auto out = DecodeActivation(packet);
		REQUIRE(out);
		CHECK(*out == in);
		CHECK(!DecodeActivation(std::span{ packet }.first(14)));  // no part
		CHECK(!DecodeActivation(Encode(Activation{ 2, 0xFF000123, 3, BuiltWant::kPart, 0 }, type)));
		CHECK(!DecodeActivation(Encode(Activation{ 2, 0xFF000123, 3, BuiltWant::kPart, 0xFF000777 }, type)));  // a form one game made
		packet.push_back(0);
		CHECK(!DecodeActivation(packet));
		// The other wants are the bytes they were, whatever part says.
		CHECK(Encode(Activation{ 2, 0xFF000123, 3, BuiltWant::kPress, 0x03000BE1 }, type).size() == 1 + 4 + 4 + 4 + 1);
	}
}

TEST("protocol: BuiltAnims round trip, and refuse an empty list, a world reference and a name that may not go")
{
	for (const auto type : { MT::kReportBuiltAnims, MT::kBuiltAnims }) {
		const BuiltAnims in{ 4, { { 0xFF000042, true, "Manufacture" }, { 0xFF000043, false, "Level03" } } };
		const auto       packet = Encode(in, type);
		const auto       out = DecodeBuiltAnims(packet);
		REQUIRE(out);
		CHECK(*out == in);
		for (std::size_t n = 0; n < packet.size(); ++n) {
			CHECK(!DecodeBuiltAnims(std::span{ packet }.first(n)));
		}
		CHECK(!DecodeBuiltAnims(Encode(BuiltAnims{ 4, {} }, type)));
		CHECK(!DecodeBuiltAnims(Encode(BuiltAnims{ 4, { { 0x0001F2A4, true, "Halt" } } }, type)));
		// A name that may not go is left out by the sender, and refused if a modified one sends it.
		CHECK(!DecodeBuiltAnims(Encode(BuiltAnims{ 4, { { 0xFF000042, true, "" } } }, type)));
		CHECK(!DecodeBuiltAnims(Encode(BuiltAnims{ 4, { { 0xFF000042, true, std::string(MAX_BUILT_ANIM_NAME + 1, 'a') } } }, type)));
		auto bad = Encode(BuiltAnims{ 4, { { 0xFF000042, true, "Halt" } } }, type);
		bad.back() = '\n';
		CHECK(!DecodeBuiltAnims(bad));
		auto longer = packet;
		longer.push_back(0);
		CHECK(!DecodeBuiltAnims(longer));
		// More than a packet's worth: the rest is left off.
		BuiltAnims many{ 4, std::vector<BuiltAnim>(MAX_BUILT_ANIM_ENTRIES + 5, BuiltAnim{ 0xFF000042, false, "Halt" }) };
		const auto cut = DecodeBuiltAnims(Encode(many, type));
		REQUIRE(cut);
		CHECK(cut->entries.size() == MAX_BUILT_ANIM_ENTRIES);
	}
}

TEST("protocol: MachineMoves and BuiltContents round trip, and refuse what no built piece could have")
{
	const MachineMoves in{ { { 0xFF000123, 0x0001F276, 12 }, { 0xFF000124, 0x000731A4, -4 } } };
	const auto         moves = Encode(in);
	CHECK(DecodeMachineMoves(moves) == in);
	for (std::size_t n = 0; n < moves.size(); ++n) {
		CHECK(!DecodeMachineMoves(std::span{ moves }.first(n)));
	}
	CHECK(!DecodeMachineMoves(Encode(MachineMoves{})));
	for (const auto& bad : { MachineMove{ 0x000A1B2C, 0x0001F276, 1 }, MachineMove{ 0xFF000123, 0, 1 }, MachineMove{ 0xFF000123, 0x0001F276, 0 },
			 MachineMove{ 0xFF000123, 0x0001F276, MAX_ITEM_COUNT + 1 }, MachineMove{ 0xFF000123, CONTAINER_EMPTIED, -1 } }) {
		CHECK(!DecodeMachineMoves(Encode(MachineMoves{ { bad } })));
	}
	CHECK(DecodeMachineMoves(Encode(MachineMoves{ std::vector<MachineMove>(MAX_MACHINE_MOVES + 3, in.moves[0]) }))->moves.size() == MAX_MACHINE_MOVES);

	const BuiltContents held{ 3, 0xFF000123, 17, true, 6, { { 0x0001F276, 12 }, { 0x000731A4, 0 } } };
	const auto          packet = Encode(held);
	CHECK(DecodeBuiltContents(packet) == held);
	for (std::size_t n = 0; n < packet.size(); ++n) {
		CHECK(!DecodeBuiltContents(std::span{ packet }.first(n)));
	}
	CHECK(DecodeBuiltContents(Encode(BuiltContents{ 3, 0xFF000123, 0, true, 0, {} })));  // a piece with nothing in it
	CHECK(!DecodeBuiltContents(Encode(BuiltContents{ 0, 0xFF000123, 0, true, 0, {} })));
	CHECK(!DecodeBuiltContents(Encode(BuiltContents{ 3, 0x000A1B2C, 0, true, 0, {} })));
	CHECK(!DecodeBuiltContents(Encode(BuiltContents{ 3, 0xFF000123, 0, true, 0, { { 0x0001F276, -1 } } })));
	CHECK(!DecodeBuiltContents(Encode(BuiltContents{ 3, 0xFF000123, 0, true, 0, { { 0, 1 } } })));
}

// Read from the header itself: two branches that each took the next free number merge without a conflict, and only some of
// the switches over the type would then refuse to compile.
TEST("protocol: no two message types have the same number, and each names its own")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	std::ifstream     in{ *root / "common" / "Protocol.h", std::ios::binary };
	const std::string text{ std::istreambuf_iterator<char>{ in }, {} };
	const auto        start = text.find("enum class MessageType");
	REQUIRE(start != std::string::npos);
	const auto open = text.find('{', start), close = text.find("};", start);
	REQUIRE(open != std::string::npos && close != std::string::npos && open < close);

	std::istringstream         lines{ text.substr(open + 1, close - open - 1) };
	std::map<int, std::string> names;
	const std::regex           entry{ R"(^\s*(k\w+)\s*(?:=\s*(\d+)\s*)?,?\s*$)" };
	for (std::string line; std::getline(lines, line);) {
		line = line.substr(0, line.find("//"));
		if (line.find_first_not_of(" \t\r") == std::string::npos) {
			continue;
		}
		std::smatch match;
		if (!std::regex_match(line, match, entry) || !match[2].matched) {
			Test::Fail(__FILE__, __LINE__, "a message type without a plain number: " + line);
			continue;
		}
		const int number = std::stoi(match[2]);
		CHECK(number > 0 && number != LONG_TYPE && number <= 0xFFFF);
		if (const auto [it, fresh] = names.emplace(number, match[1]); !fresh) {
			Test::Fail(__FILE__, __LINE__, std::format("{} and {} are both {}", it->second, match[1].str(), number));
		}
	}
	CHECK(names.size() > 150);
	CHECK(names[static_cast<int>(Protocol::MessageType::kStoryPlan)] == "kStoryPlan");
}
