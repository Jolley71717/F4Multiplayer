// Which game the plugin is in and what its F4SE offers (src/RuntimeSupport.h): one DLL for old-gen 1.10.163 and the
// Anniversary update 1.11.240, chosen at load.

#include "Test.h"

#include "RuntimeSupport.h"

#include <array>

using namespace RuntimeSupport;

TEST("RuntimeSupport: F4SE's packed versions unpack")
{
	// F4SE 0.6.23 and 0.7.9, and the games 1.10.163 and 1.11.240, as F4SE packs them.
	CHECK((Unpack(0x00060170) == Version{ 0, 6, 23, 0 }));
	CHECK((Unpack(0x00070090) == Version{ 0, 7, 9, 0 }));
	CHECK((Unpack(0x010A0A30) == Version{ 1, 10, 163, 0 }));
	CHECK((Unpack(0x010B0F00) == Version{ 1, 11, 240, 0 }));
}

TEST("RuntimeSupport: a version's family is the slot its Address Library numbers are in")
{
	using GameVersions::FamilyOf;
	CHECK(FamilyOf(GameVersions::OLD_GAME) == Kind::kOldGen);
	CHECK(FamilyOf(GameVersions::TESTED) == Kind::kAnniversary);
	CHECK(static_cast<int>(Kind::kOldGen) == 0);
	CHECK(static_cast<int>(Kind::kNextGen) == 1);
	CHECK(static_cast<int>(Kind::kAnniversary) == 2);
	CHECK(Name(Kind::kOldGen) == "old-gen");
	CHECK(Name(Kind::kAnniversary) == "Anniversary");
	// The mod itself never runs on the old game, whatever its core does there.
	CHECK(GameVersions::SupportOf(GameVersions::OLD_GAME) == GameVersions::Support::kRefused);
}

TEST("RuntimeSupport: permanent tasks come with F4SE 0.7, whatever the task interface's version says")
{
	// 0.6.23's task interface says version 2 too, without AddTaskPermanent: only F4SE's own version tells them apart.
	CHECK(!HasPermanentTasks({ 0, 6, 23, 0 }));  // old-gen
	CHECK(!HasPermanentTasks(Unpack(0x00060170)));
	CHECK(HasPermanentTasks({ 0, 7, 0, 0 }));
	CHECK(HasPermanentTasks({ 0, 7, 2, 0 }));     // next-gen
	CHECK(HasPermanentTasks(Unpack(0x00070090)));  // the Anniversary update's 0.7.9: the permanent task, never our thread
	CHECK(HasPermanentTasks({ 1, 0, 0, 0 }));
}

TEST("RuntimeSupport: an Address Library ID is found only when it is there")
{
	constexpr std::array<Mapping, 4> table{ { { 10, 0x1000 }, { 11, 0x1010 }, { 20, 0x2000 }, { 4796064, 0x30E6E50 } } };
	CHECK(Find(table, 10) == 0x1000u);
	CHECK(Find(table, 20) == 0x2000u);
	CHECK(Find(table, 4796064) == 0x30E6E50u);
	CHECK(!Find(table, 15));        // inside the table's range, yet not in it: not the next ID's offset
	CHECK(!Find(table, 5));         // before the first
	CHECK(!Find(table, 5000000));   // past the last
	CHECK(!Find(table, 0));         // a runtime with no value
	CHECK(!Find({}, 10));
}
