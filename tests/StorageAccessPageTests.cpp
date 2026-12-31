// The menu's page of who may use a container (src/game/StorageAccessPage.h): for which container there is one, and what it shows after
// each choice, as a real server answers it.

#include "StorageGiftGame.h"
#include "game/StorageAccessPage.h"

using namespace GearTest;

namespace
{
	using Protocol::AccessRule;
	using Protocol::SetStorageAccess;
	using Protocol::StorageAccessRight;
	using StorageAccessPage::Facts;
	using StorageAccessPage::Of;
	using StorageView::Keeper;

	Facts HostsChest(const StorageAccessRight* a_right = nullptr)
	{
		return { .container = CHEST, .name = "Dresser", .shared = true, .hosting = true, .workbench = false, .keeper = Keeper::kUs, .right = a_right };
	}
}

TEST("storage access page: the host has one for the container of theirs they opened last, everyone's as long as nothing was said")
{
	const auto page = Of(HostsChest());
	REQUIRE(page);
	CHECK(page->container == CHEST);
	CHECK(page->name == "Dresser");
	CHECK(page->rule == AccessRule::kEveryone);
	CHECK(page->chosen.empty());
}

TEST("storage access page: none before a container was opened, with shared storage off, for a workbench, or for one nobody keeps")
{
	auto facts = HostsChest();
	facts.container = 0;
	CHECK(!Of(facts));
	facts = HostsChest();
	facts.shared = false;
	CHECK(!Of(facts));
	facts = HostsChest();
	facts.workbench = true;
	CHECK(!Of(facts));
	facts = HostsChest();
	facts.keeper = Keeper::kNone;
	CHECK(!Of(facts));
}

TEST("storage access page: a friend has none for the host's, and whose it is goes by the session's word")
{
	auto friends = HostsChest();
	friends.hosting = false;
	friends.keeper = Keeper::kFriend;
	CHECK(!Of(friends));
	const StorageAccessRight uses{ .container = CHEST, .mayUse = true, .owner = false };
	friends.right = &uses;
	CHECK(!Of(friends));
	const StorageAccessRight owns{ .container = CHEST, .mayUse = true, .owner = true, .rule = AccessRule::kOwnerOnly };
	friends.right = &owns;
	CHECK(Of(friends));
	CHECK(!Of(HostsChest(&uses)));  // another's, in the host's own game
}

TEST("storage access page: each choice made there shows as the server has it, and lets in whom it says")
{
	Play p;
	p.Ready();
	const auto right = [](const Side& a_side) {
		const auto it = a_side.game.rights.find(CHEST);
		return it != a_side.game.rights.end() ? &it->second : nullptr;
	};
	const auto may = [&](const Side& a_side) { return !right(a_side) || right(a_side)->mayUse; };
	const auto press = [&](AccessRule a_rule, std::vector<SetStorageAccess::Change> a_changes = {}) {
		const auto page = Of(HostsChest(right(p.host)));
		REQUIRE(page);
		p.host.game.Send(Protocol::Encode(SetStorageAccess{ page->container, a_rule, std::move(a_changes) }));
		p.Hear();
		const auto now = Of(HostsChest(right(p.host)));
		REQUIRE(now);
		return *now;
	};
	const auto guest = p.guest.game.id, other = p.other.game.id;

	auto page = press(AccessRule::kOwnerOnly);
	CHECK(page.rule == AccessRule::kOwnerOnly);
	CHECK(!may(p.guest));
	CHECK(!may(p.other));

	page = press(AccessRule::kChosen);  // nobody yet, until the host picks them
	CHECK(page.rule == AccessRule::kChosen);
	CHECK(!page.Chosen(guest));
	CHECK(!may(p.guest));

	page = press(AccessRule::kChosen, { { .playerId = guest, .chosen = true } });
	CHECK(page.Chosen(guest));
	CHECK(!page.Chosen(other));
	CHECK(may(p.guest));
	CHECK(!may(p.other));

	page = press(AccessRule::kChosen, { { .playerId = other, .chosen = true } });  // the first one stays
	CHECK(page.Chosen(guest));
	CHECK(page.Chosen(other));

	page = press(AccessRule::kChosen, { { .playerId = guest, .chosen = false } });
	CHECK(!page.Chosen(guest));
	CHECK(!may(p.guest));
	CHECK(may(p.other));

	page = press(AccessRule::kEveryone);
	CHECK(page.rule == AccessRule::kEveryone);
	CHECK(may(p.guest));
	CHECK(may(p.other));
}
