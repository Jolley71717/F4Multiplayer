// Hooks that keep other plugins' hooks working (HookChain.h). A call or slot another plugin hooked first is hooked too and
// called on, never clobbered. Each test names what a player would see go wrong if it failed.

#include "Test.h"
#include "game/HookChain.h"

#include <array>
#include <vector>

namespace
{
	using namespace HookChain;

	constexpr std::uintptr_t GAME_FN = 0x140CD6F70;
	constexpr std::uintptr_t OTHER_GAME_FN = 0x140CD7000;
	constexpr std::uintptr_t PLUGIN_FN = 0x7FFA12340000;
	constexpr std::uintptr_t OTHER_PLUGIN_FN = 0x7FFA56780000;

	std::array<std::uint8_t, 5> CallTo(std::uintptr_t a_at, std::uintptr_t a_target)
	{
		const auto rel = static_cast<std::uint32_t>(a_target - (a_at + 5));
		return { 0xE8, static_cast<std::uint8_t>(rel), static_cast<std::uint8_t>(rel >> 8), static_cast<std::uint8_t>(rel >> 16), static_cast<std::uint8_t>(rel >> 24) };
	}

	std::array<std::uint8_t, STUB_SIZE> StubTo(std::uint64_t a_to)
	{
		std::array<std::uint8_t, STUB_SIZE> bytes{ 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
		for (std::size_t i = 0; i < 8; ++i) {
			bytes[6 + i] = static_cast<std::uint8_t>(a_to >> (8 * i));
		}
		return bytes;
	}

	Found At(Holder a_holder, std::uintptr_t a_function)
	{
		return { a_holder, a_function, a_function };
	}
}

TEST("hook chain: a call is read forwards and backwards")
{
	// A wrong target would hook the wrong call, or chain into the middle of nowhere, and the game would crash at the first call.
	constexpr std::uintptr_t at = 0x140C4D3A0;
	CHECK((CallTarget(CallTo(at, GAME_FN), at)) == (std::optional<std::uintptr_t>{ GAME_FN }));
	CHECK((CallTarget(CallTo(at, 0x140001000), at)) == (std::optional<std::uintptr_t>{ 0x140001000 }));  // backwards
	auto jump = CallTo(at, GAME_FN);
	jump[0] = 0xE9;
	CHECK(!CallTarget(jump, at));  // a jmp, not a call, so someone else's patch
}

TEST("hook chain: a tail jump is read at a jump's site and a call at a call's, never one for the other")
{
	// Written as the other kind, a hook would come back into bytes the game's jump skips, or never come back to a caller that
	// waits for it. The places are the two that start workshop mode.
	constexpr std::uintptr_t at = 0x14037E39C;
	constexpr std::uintptr_t start = 0x1403960A0;
	const auto               call = CallTo(at, start);
	auto                     jump = call;
	jump[0] = 0xE9;
	CHECK((JumpTarget(jump, at)) == (std::optional<std::uintptr_t>{ start }));
	CHECK(!JumpTarget(call, at));
	CHECK((CallTarget(call, at)) == (std::optional<std::uintptr_t>{ start }));
	CHECK(!CallTarget(jump, at));
	auto back = CallTo(at, 0x140001000);
	back[0] = 0xE9;
	CHECK((JumpTarget(back, at)) == (std::optional<std::uintptr_t>{ 0x140001000 }));  // backwards
	auto shortJump = jump;
	shortJump[0] = 0xEB;  // jmp rel8, and what follows it
	CHECK(!JumpTarget(shortJump, at));
}

TEST("hook chain: a call and a jump to one function share a hook, and another plugin's own jump there is chained to")
{
	// Both start sites reach the game's function: both go in. With the jump another plugin's, the game's is kept where it is
	// and that way is left to the plugin; with both its, ours goes in front of it at both.
	const std::vector<Found> game{ { Judge(GAME_FN, GAME_FN, Module::kGame, false), GAME_FN, GAME_FN }, { Judge(GAME_FN, GAME_FN, Module::kGame, false), GAME_FN, GAME_FN } };
	const auto               both = Pick(game, GAME_FN);
	CHECK(Joins(game[0], both) && Joins(game[1], both));
	const Found plugins{ Judge(PLUGIN_FN, GAME_FN, Module::kOther, false), PLUGIN_FN, PLUGIN_FN };
	CHECK(plugins.Chains());
	const std::vector<Found> one{ game[0], plugins };
	const auto               kept = Pick(one, GAME_FN);
	CHECK(Joins(one[0], kept) && !Joins(one[1], kept));
	const std::vector<Found> all{ plugins, plugins };
	const auto               chained = Pick(all, GAME_FN);
	CHECK((chained) == (std::optional<std::uintptr_t>{ PLUGIN_FN }));
	CHECK(Joins(all[1], chained));
}

TEST("hook chain: another plugin's branch stub is followed to its function")
{
	// CommonLibF4's and F4SE's write_call put a 14-byte jmp [rip] stub between the call and the hook. Sites are compared by
	// the function behind it, or two sites hooked by one plugin would look different and our hook would stay out.
	CHECK((StubTarget(StubTo(PLUGIN_FN))) == (std::optional<std::uintptr_t>{ PLUGIN_FN }));
	auto other = StubTo(PLUGIN_FN);
	other[1] = 0x15;  // call qword [rip], not a jump
	CHECK(!StubTarget(other));
	auto offset = StubTo(PLUGIN_FN);
	offset[2] = 0x08;  // jmp [rip+8], some other code
	CHECK(!StubTarget(offset));
	CHECK(!StubTarget(StubTo(0)));
}

TEST("hook chain: the game's own function and another plugin's hook are hooked and called on")
{
	// The game's own is hooked as before. Another plugin's, in its DLL, is hooked too and both run (before this, ours stepped
	// aside and its feature was off whenever another mod had the same spot).
	CHECK((Judge(GAME_FN, GAME_FN, Module::kGame, false)) == (Holder::kGame));
	CHECK((Judge(PLUGIN_FN, GAME_FN, Module::kOther, false)) == (Holder::kPlugin));
	CHECK((Judge(PLUGIN_FN, GAME_FN, Module::kOther, true)) == (Holder::kPlugin));
	CHECK(Found{ Holder::kGame }.Chains());
	CHECK(Found{ Holder::kPlugin }.Chains());
}

TEST("hook chain: places that are not safe to chain are left alone")
{
	// Another game function is not 1.11.240's code there. Chaining to our own hook would call itself until the stack runs
	// out. A call into code in no module may be a patch's generated code that reads the caller's registers, which our frame
	// would have changed. Memory that isn't executable, or no call, leaves nothing to call.
	CHECK((Judge(OTHER_GAME_FN, GAME_FN, Module::kGame, false)) == (Holder::kOtherGame));
	CHECK((Judge(OTHER_GAME_FN, GAME_FN, Module::kGame, true)) == (Holder::kOtherGame));
	CHECK((Judge(PLUGIN_FN, GAME_FN, Module::kSelf, false)) == (Holder::kOurs));
	CHECK((Judge(PLUGIN_FN, GAME_FN, Module::kSelf, true)) == (Holder::kOurs));
	CHECK((Judge(PLUGIN_FN, GAME_FN, Module::kNone, false)) == (Holder::kGenerated));
	CHECK((Judge(PLUGIN_FN, GAME_FN, Module::kBad, false)) == (Holder::kNoCall));
	CHECK((Judge(0, GAME_FN, Module::kGame, false)) == (Holder::kNoCall));
	for (const auto holder : { Holder::kOtherGame, Holder::kGenerated, Holder::kOurs, Holder::kNoCall }) {
		CHECK(!Found{ holder }.Chains());
	}
}

TEST("hook chain: a vtable slot in no module is a whole function and is chained")
{
	// Every caller of a slot calls it as a function, so another plugin's stub there (an engine-trace probe's) is safe to
	// call on, and the probe and our hook both run.
	CHECK((Judge(PLUGIN_FN, GAME_FN, Module::kNone, true)) == (Holder::kPlugin));
	// For a slot read from a live object's class (no one function known) any of the game's is the game's.
	CHECK((Judge(OTHER_GAME_FN, 0, Module::kGame, true)) == (Holder::kGame));
	CHECK((Judge(PLUGIN_FN, 0, Module::kOther, true)) == (Holder::kPlugin));
}

TEST("hook chain: sites patched all or none share one function or none is patched")
{
	// One hook has one original for every site. A plugin's hook at only some would be skipped at those, or run at the others.
	const std::vector<Found> game{ At(Holder::kGame, GAME_FN), At(Holder::kGame, GAME_FN) };
	CHECK((Common(game)) == (std::optional<std::uintptr_t>{ GAME_FN }));
	const std::vector<Found> plugin{ At(Holder::kPlugin, PLUGIN_FN), At(Holder::kPlugin, PLUGIN_FN) };
	CHECK((Common(plugin)) == (std::optional<std::uintptr_t>{ PLUGIN_FN }));
	const std::vector<Found> mixed{ At(Holder::kGame, GAME_FN), At(Holder::kPlugin, PLUGIN_FN) };
	CHECK(!Common(mixed));
	const std::vector<Found> refused{ At(Holder::kGame, GAME_FN), At(Holder::kOtherGame, OTHER_GAME_FN) };
	CHECK(!Common(refused));
	CHECK(!Common(std::vector<Found>{}));
}

TEST("hook chain: sites hooked one by one keep the game's where any has it")
{
	// Sites each whole on their own but sharing a hook. Where the game's function is still at one, the sites that have it are
	// hooked and the others keep the other plugin's (as before). Only where another plugin has every one do we follow it.
	const std::vector<Found> mixed{ At(Holder::kPlugin, PLUGIN_FN), At(Holder::kGame, GAME_FN), At(Holder::kNoCall, 0) };
	const auto pick = Pick(mixed, GAME_FN);
	CHECK((pick) == (std::optional<std::uintptr_t>{ GAME_FN }));
	CHECK(!Joins(mixed[0], pick));
	CHECK(Joins(mixed[1], pick));
	CHECK(!Joins(mixed[2], pick));

	const std::vector<Found> plugin{ At(Holder::kPlugin, PLUGIN_FN), At(Holder::kOtherGame, OTHER_GAME_FN), At(Holder::kPlugin, PLUGIN_FN) };
	const auto followed = Pick(plugin, GAME_FN);
	CHECK((followed) == (std::optional<std::uintptr_t>{ PLUGIN_FN }));
	CHECK(Joins(plugin[0], followed));
	CHECK(!Joins(plugin[1], followed));

	const std::vector<Found> two{ At(Holder::kPlugin, PLUGIN_FN), At(Holder::kPlugin, OTHER_PLUGIN_FN) };
	CHECK(!Pick(two, GAME_FN));  // two plugins' hooks, and one original can't be both
	const std::vector<Found> none{ At(Holder::kOurs, PLUGIN_FN), At(Holder::kGenerated, PLUGIN_FN) };
	CHECK(!Pick(none, GAME_FN));
}
