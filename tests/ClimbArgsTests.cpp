#include "Test.h"

#include "../bot/ClimbArgs.h"

// F4MPBot's climb into power armor and out of it (bot/ClimbArgs.h), for the fast lane's climb scenario
// (tools/fastlane/climb.lane): the flags read, and what is told in a real game's order.

using namespace ClimbArgs;

namespace
{
	std::vector<Tell> Order(const std::vector<Step>& a_steps)
	{
		std::vector<Tell> out;
		for (const auto& step : a_steps) {
			out.push_back(step.tell);
		}
		return out;
	}

	const auto KIT = *FrameArgs::ParseKit("00154AC2,00154ABD,core:00075FE4");
}

TEST("climb args: seconds until it gets in, and seconds in the frame")
{
	CHECK((ParseClimb("20:8") == Plan{ 20, 8 }));
	CHECK((ParseClimb("5:1") == Plan{ 5, 1 }));
	CHECK(!ParseClimb(""));
	CHECK(!ParseClimb("20"));
	CHECK(!ParseClimb("20:"));
	CHECK(!ParseClimb(":8"));
	CHECK(!ParseClimb("4:8"));  // no time to stand there first
	CHECK(!ParseClimb("20:0"));
	CHECK(!ParseClimb("-20:8"));
	CHECK(!ParseClimb("20:8s"));
	CHECK(!ParseClimb("99999:8"));
	CHECK(ParseItem("4822") == 0x00004822u);
	CHECK(!ParseItem("pistol"));
	CHECK(!ParseItem("0"));
}

TEST("climb args: told in a real game's order")
{
	const auto steps = Script({ 20, 8 }, true);
	CHECK((Order(steps) == std::vector{ Tell::kGear, Tell::kGrenade, Tell::kGearEntering, Tell::kIn, Tell::kKitEmpty, Tell::kFrameGone, Tell::kGearIn, Tell::kLeaving,
							   Tell::kGearOut, Tell::kOut, Tell::kFrameAgain, Tell::kKitAgain }));
	CHECK(steps[1].at == Ms{ 19000 });
	CHECK(steps[2].at == Ms{ 20000 } && steps[3].at == Ms{ 20000 });
	CHECK(steps[7].at == OutAt({ 20, 8 }) && steps[7].at == Ms{ 36600 });
	CHECK(Order(Script({ 20, 8 }, false))[1] == Tell::kGearEntering);
	CHECK(std::ranges::is_sorted(Script({ 5, 1 }, true), {}, &Step::at));
}

TEST("climb args: the frame's pieces are on them from the climb in to the climb out")
{
	const Gear gear{ .gun = 0x00004822, .grenade = 0x000EEBED };
	CHECK((Items(gear, KIT, Tell::kGear) == std::vector<std::uint32_t>{ 0x00004822, VAULT_SUIT, PIP_BOY }));
	CHECK((Items(gear, KIT, Tell::kGrenade) == std::vector<std::uint32_t>{ 0x00004822, VAULT_SUIT, PIP_BOY, 0x000EEBED }));
	CHECK((Items(gear, KIT, Tell::kGearEntering) == std::vector<std::uint32_t>{ 0x00004822, VAULT_SUIT, PIP_BOY, 0x000EEBED, 0x00154ABD, 0x00154AC2 }));
	CHECK((Items(gear, KIT, Tell::kGearIn) == std::vector<std::uint32_t>{ 0x00004822, VAULT_SUIT, PIP_BOY, FRAME_ITEM, 0x000EEBED, 0x00154ABD, 0x00154AC2 }));
	CHECK(Items(gear, KIT, Tell::kGearOut) == Items(gear, KIT, Tell::kGrenade));
	CHECK((Items({}, KIT, Tell::kGearOut) == std::vector<std::uint32_t>{ VAULT_SUIT, PIP_BOY }));
	const auto core = CoreOnly(KIT);
	CHECK(core.size() == 1 && core[0].core && core[0].base == 0x00075FE4);
}

TEST("climb args: it walks up to the entry point, goes into the frame and comes back out to it")
{
	const Plan plan{ 20, 8 };
	const auto out = OutAt(plan);
	CHECK(Where(plan, Ms{ 0 }).behind == STAND_OFF && !Where(plan, Ms{ 0 }).walking);
	CHECK(Where(plan, Ms{ 19500 }).walking);
	CHECK(Where(plan, Ms{ 20000 }).behind == ENTRY && !Where(plan, Ms{ 20000 }).walking);
	CHECK(Where(plan, Ms{ 23000 }).behind == ENTRY);
	CHECK(Where(plan, Ms{ 26000 }).behind == 0.0f);
	CHECK(Where(plan, out).behind == 0.0f);
	CHECK(Where(plan, out + CLIMB_OUT).behind == ENTRY);
	// never further between two states than a walk goes
	for (auto at = Ms{ 0 }; at < Ms{ 45000 }; at += Ms{ 33 }) {
		CHECK(std::abs(Where(plan, at + Ms{ 33 }).behind - Where(plan, at).behind) <= WALK * 0.034f);
	}
}

TEST("climb args: the frame stands shared but for the wear")
{
	const Plan plan{ 20, 8 };
	CHECK(Shared(plan, Ms{ 0 }));
	CHECK(Shared(plan, Ms{ 28000 }));   // the climb in: until they are in
	CHECK(!Shared(plan, Ms{ 28600 }));
	CHECK(!Shared(plan, OutAt(plan) + CLIMB_OUT));
	CHECK(Shared(plan, OutAt(plan) + Ms{ 3650 }));
}
