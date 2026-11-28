#include "Test.h"

#include "game/VatsTargetRules.h"

#include <algorithm>

// VATS never picks a friend's stand-in (game/VatsTargetRules.h): who is left out, and the four call sites checked
// before any is patched.
namespace
{
	// The five bytes of a near call at a_at to a_target.
	std::array<std::uint8_t, 5> CallTo(std::uintptr_t a_at, std::uintptr_t a_target)
	{
		const auto rel = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::intptr_t>(a_target) - static_cast<std::intptr_t>(a_at + 5)));
		return { 0xE8, static_cast<std::uint8_t>(rel), static_cast<std::uint8_t>(rel >> 8), static_cast<std::uint8_t>(rel >> 16), static_cast<std::uint8_t>(rel >> 24) };
	}

	constexpr std::uintptr_t BASE = 0x7FF700000000;
	constexpr std::uintptr_t TARGET = BASE + 0xB16220;
	// The four sites as 1.11.240 has them: each function's start plus VatsTargetRules::SITES's offset.
	constexpr std::array<std::uintptr_t, 4> FUNCTIONS{ BASE + 0xB164B0, BASE + 0xB16380, BASE + 0xB154F0, BASE + 0xB15DC0 };

	std::array<std::uintptr_t, 4> Sites()
	{
		std::array<std::uintptr_t, 4> at{};
		for (std::size_t i = 0; i < at.size(); ++i) {
			at[i] = FUNCTIONS[i] + VatsTargetRules::SITES[i].offset;
		}
		return at;
	}

	std::array<std::array<std::uint8_t, 5>, 4> GameBytes()
	{
		const auto                                  at = Sites();
		std::array<std::array<std::uint8_t, 5>, 4> bytes{};
		for (std::size_t i = 0; i < at.size(); ++i) {
			bytes[i] = CallTo(at[i], TARGET);
		}
		return bytes;
	}
}

TEST("vats targets: a friend's stand-in is left out only with bVatsSkipsFriends on")
{
	using VatsTargetRules::Judge;
	using VatsTargetRules::Skips;
	using VatsTargetRules::Target;
	using VatsTargetRules::Verdict;
	constexpr Target standIn{ .standIn = true };
	for (const bool companions : { true, false }) {
		CHECK(Judge(Skips{ .friends = true, .friendsCompanions = companions }, standIn) == Verdict::kSkip);
		// Off: VATS treats a stand-in as any NPC, as 0.13.0 and earlier did, whatever the companions' setting says.
		CHECK(Judge(Skips{ .friends = false, .friendsCompanions = companions }, standIn) == Verdict::kEngine);
		// A stand-in goes by its own setting, hostile or not (friendly fire is the host's, and it is a friend).
		CHECK(Judge(Skips{ .friends = true, .friendsCompanions = companions }, Target{ .standIn = true, .hostile = true }) == Verdict::kSkip);
	}
	// Anyone else (an NPC, a mirrored NPC) is the engine's call, as without the mod.
	for (const bool friends : { true, false }) {
		for (const bool companions : { true, false }) {
			CHECK(Judge(Skips{ friends, companions }, Target{}) == Verdict::kEngine);
			CHECK(Judge(Skips{ friends, companions }, Target{ .hostile = true }) == Verdict::kEngine);
		}
	}
}

TEST("vats targets: a friend's companion is left out with bVatsSkipsFriendsCompanions on, never when hostile")
{
	using VatsTargetRules::Judge;
	using VatsTargetRules::Skips;
	using VatsTargetRules::Target;
	using VatsTargetRules::Verdict;
	constexpr Target companion{ .friendsCompanion = true };
	// On (the default): Dogmeat at a friend's heel is no VATS target, whatever bVatsSkipsFriends says.
	CHECK(Judge(Skips{}, companion) == Verdict::kSkip);
	CHECK(Judge(Skips{ .friends = false, .friendsCompanions = true }, companion) == Verdict::kSkip);
	// Off: the friend's companion is any NPC to VATS, as before this setting.
	CHECK(Judge(Skips{ .friends = true, .friendsCompanions = false }, companion) == Verdict::kEngine);
	CHECK(Judge(Skips{ .friends = false, .friendsCompanions = false }, companion) == Verdict::kEngine);
	// Hostile to us (a quest turned it, or it turned on us): a target, setting or not.
	for (const bool friends : { true, false }) {
		for (const bool companions : { true, false }) {
			CHECK(Judge(Skips{ friends, companions }, Target{ .friendsCompanion = true, .hostile = true }) == Verdict::kEngine);
		}
	}
	// Our own companion is no friend's (Companions::FollowsFriend says no for ours): the engine's call, which leaves a
	// teammate out of VATS on its own.
	CHECK(Judge(Skips{}, Target{}) == Verdict::kEngine);
	// The defaults are both on.
	static_assert(Skips{}.friends && Skips{}.friendsCompanions);
}

TEST("vats targets: the hook finds a friend's companion by its form ID in the main thread's list")
{
	using VatsTargetRules::Companion;
	using VatsTargetRules::Find;
	constexpr std::uint32_t DOGMEAT = 0x0001D162;
	constexpr std::uint32_t ADA = 0x01000FF8;  // an NPC of Automatron's own file, as its robot Ada is
	constexpr std::uint32_t DANSE = 0x0005DE4D;
	const std::array<Companion, 3> known{ { { DOGMEAT, false }, { ADA, false }, { DANSE, true } } };
	REQUIRE(Find(known, DOGMEAT) != nullptr);
	CHECK(!Find(known, DOGMEAT)->hostile);
	REQUIRE(Find(known, ADA) != nullptr);
	REQUIRE(Find(known, DANSE) != nullptr);
	CHECK(Find(known, DANSE)->hostile);
	// Not a friend's companion: another NPC, our own companion (never in the list), no actor at all.
	CHECK(Find(known, 0x00002F1E) == nullptr);
	CHECK(Find(known, 0) == nullptr);
	CHECK(Find(std::span<const Companion>{}, DOGMEAT) == nullptr);
}

TEST("vats targets: the four calls of the target check are where 1.11.240 has them")
{
	// The call sites read from the game: the gather +B1663F, the reference's check +B163E9, the menu button +B155BB and
	// the list's refill +B15E18.
	const auto at = Sites();
	CHECK(at[0] == BASE + 0xB1663F);
	CHECK(at[1] == BASE + 0xB163E9);
	CHECK(at[2] == BASE + 0xB155BB);
	CHECK(at[3] == BASE + 0xB15E18);
	static_assert(VatsTargetRules::IS_VALID_TARGET == 2224729);
	// One ID per site, none twice (each is its own function).
	std::array<std::uint64_t, 4> ids{};
	for (std::size_t i = 0; i < ids.size(); ++i) {
		ids[i] = VatsTargetRules::SITES[i].id;
	}
	std::ranges::sort(ids);
	CHECK(std::ranges::adjacent_find(ids) == ids.end());
	CHECK(ids == (std::array<std::uint64_t, 4>{ 2224716, 2224725, 2224730, 2224731 }));
}

TEST("vats targets: all four sites call the check, or none is patched")
{
	const auto at = Sites();
	auto       bytes = GameBytes();
	CHECK(VatsTargetRules::Check(bytes, at, TARGET).All());
	CHECK(VatsTargetRules::Check(bytes, at, TARGET).calling == 4);

	// Another plugin's patch at one site (a call elsewhere): not all.
	bytes[1] = CallTo(at[1], BASE + 0x1000);
	CHECK(!VatsTargetRules::Check(bytes, at, TARGET).All());
	CHECK(VatsTargetRules::Check(bytes, at, TARGET).calling == 3);

	// A jump written over a call (a detour's 14-byte branch begins FF 25): not a call.
	bytes = GameBytes();
	bytes[3] = { 0xFF, 0x25, 0x00, 0x00, 0x00 };
	CHECK(!VatsTargetRules::Check(bytes, at, TARGET).All());

	// Our own patch read back (each call now goes to the trampoline): not 1.11.240's, so a second install would not
	// patch again.
	bytes = GameBytes();
	for (std::size_t i = 0; i < at.size(); ++i) {
		bytes[i] = CallTo(at[i], BASE + 0x3000000);
	}
	CHECK(VatsTargetRules::Check(bytes, at, TARGET).calling == 0);

	// A caller's mistake (fewer byte reads than sites): nothing at all.
	const std::array<std::array<std::uint8_t, 5>, 3> three{ bytes[0], bytes[1], bytes[2] };
	CHECK(VatsTargetRules::Check(three, at, TARGET).total == 0);
	CHECK(!VatsTargetRules::Check(three, at, TARGET).All());
	// And no sites at all is never "all".
	CHECK(!VatsTargetRules::Check(std::span<const std::array<std::uint8_t, 5>>{}, std::span<const std::uintptr_t>{}, TARGET).All());
}
