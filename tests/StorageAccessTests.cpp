// Who may use a container of the one pile (common/StorageAccess.h, common/server/ServerAccess.cpp): its rules alone, and against a real
// server with every item counted in every world. Each packet a player without access is sent is checked as their game hears it
// (GearTest::Game::Harmless): Play::Hear fails on one that names a thing in the container that isn't theirs.

#include "StorageAccess.h"
#include "StorageGiftGame.h"

#include <random>

using namespace GearTest;

namespace
{
	using Protocol::AccessRule;
	using Protocol::SetStorageAccess;
	using Protocol::StashReason;
	using Protocol::StorageAccessRight;
	using StorageAccess::AccessMode;
	using StorageAccess::Book;
	using StorageAccess::Set;

	using Changes = std::vector<std::pair<std::uint64_t, bool>>;

	constexpr std::uint32_t OTHERS = 0x0001'0003;  // a mod: Gun(OTHERS), the other friend's

	// The host's chest has a gun and a stack of ammo the friends had nothing to do with, and a gun no friend without access ever hears of.
	struct Shared : Play
	{
		explicit Shared(Server::Options a_options = Options()) :
			Play(std::move(a_options))
		{
			host.game.chest.Add(Gun(SECRET), 1);
			host.game.chest.Add(Ammo(), 100);
			Ready(Gun(STIMPAK), 1);
		}

		Shared(Server::Options a_options, const States& a_states) :
			Play(std::move(a_options), a_states)
		{}

		void Say(AccessRule a_rule, std::vector<SetStorageAccess::Change> a_changes = {}, std::uint32_t a_container = CHEST)
		{
			host.game.Send(Protocol::Encode(SetStorageAccess{ a_container, a_rule, std::move(a_changes) }));
		}

		// The other friend may still use the chest, this one not.
		void SayShut() { Say(AccessRule::kChosen, { { guest.game.id, false }, { other.game.id, true } }); }
		void Shut()
		{
			SayShut();
			Hear();
			CHECK(!May(guest));
			CHECK(May(other));
		}
		void Open()
		{
			Say(AccessRule::kEveryone);
			Hear();
			CHECK(May(guest));
		}

		static bool May(const Side& a_side)
		{
			const auto right = a_side.game.rights.find(CHEST);
			return right == a_side.game.rights.end() || right->second.mayUse;
		}

		template <class Done>
		bool Until(Done a_done)
		{
			const auto by = std::chrono::steady_clock::now() + seconds{ 2 };
			for (Hear(); !a_done() && std::chrono::steady_clock::now() < by; Hear()) {
				std::this_thread::sleep_for(std::chrono::milliseconds{ 2 });
			}
			return a_done();
		}

		// Long enough for a share that would go out to have gone.
		void Wait()
		{
			for (int i = 0; i < 3; ++i) {
				f.Advance(seconds{ 1 });
				std::this_thread::sleep_for(std::chrono::milliseconds{ 20 });
				Hear();
			}
		}

		// The friend's own copy of the chest had these, and they are in the pile now.
		void Stash(std::int32_t a_guns = 1, std::int32_t a_ammo = 30)
		{
			guest.game.Name({ Gun(SIGHT) });
			guest.game.stash.Add(Gun(SIGHT), a_guns);
			guest.game.stash.Add(Ammo(), a_ammo);
			guest.game.Share();
			Hear();
			CHECK(guest.game.onWay.empty());
			CHECK(host.game.chest.Of(Gun(SIGHT)) == a_guns);
			CHECK(host.game.chest.Of(Ammo()) == 100 + a_ammo);
		}

		// Their link is gone; a new one, by the same game or a restarted one.
		void Away()
		{
			f.fake->Drop(guest.game.peer);
			REQUIRE(f.fake->Settle());
			f.fake->Take(guest.game.peer);
		}
		void Back()
		{
			f.Advance(seconds{ 2 });
			guest.game.Rejoin(guest.game.next);
			guest.game.Name({ Gun(SIGHT) });
			Hear();
			guest.game.SettleUp();
			Hear();
		}

		[[nodiscard]] bool Theirs(std::int32_t a_guns = 1, std::int32_t a_ammo = 30) const
		{
			return guest.game.stash.Of(Gun(SIGHT)) == a_guns && guest.game.stash.Of(Ammo()) == a_ammo;
		}

		// What everybody has of each kind there is, and that the session's count of the chest is what the host's world has in it.
		void Counted(std::int32_t a_guns = 1, std::int32_t a_ammo = 130)
		{
			CHECK(Total(Gun(SIGHT)) == a_guns);
			CHECK(Total(Ammo()) == a_ammo);
			CHECK(Total(Gun(SECRET)) == 1);
			CHECK(Total(Gun(STIMPAK)) == 1);
			for (const auto& gun : { Gun(SIGHT), Ammo(), Gun(SECRET), Gun(STIMPAK) }) {
				CHECK(Booked(gun) == host.game.chest.Of(gun));
			}
		}

		// Nothing of a player's that a moment shut out: their share is in their own copy, and everything is there once.
		void Settled(std::int32_t a_guns = 1, std::int32_t a_ammo = 30)
		{
			CHECK(Until([&] { return Theirs(a_guns, a_ammo); }));
			CHECK(host.game.chest.Of(Gun(SIGHT)) == 0);
			CHECK(host.game.chest.Of(Ammo()) == 100);
			Counted(a_guns, 100 + a_ammo);
		}
	};

	std::vector<StorageAccessRight> Told(const Side& a_side)
	{
		std::vector<StorageAccessRight> out;
		for (const auto& packet : a_side.game.heard) {
			if (Protocol::PeekType(packet) == MT::kStorageAccess) {
				out.push_back(*Protocol::DecodeStorageAccessRight(packet));
			}
		}
		return out;
	}

	std::size_t Heard(const Side& a_side, MT a_type)
	{
		return static_cast<std::size_t>(std::ranges::count_if(a_side.game.heard, [&](const auto& a_packet) { return Protocol::PeekType(a_packet) == a_type; }));
	}

	// The session file with the chest owned by a friend, as step 5 of the plan would have it: nothing gives a friend one yet.
	void OwnedBy(const std::filesystem::path& a_file, std::uint64_t a_owner, std::vector<std::uint64_t> a_chosen)
	{
		auto saved = SessionFile::Load(a_file);
		REQUIRE(saved);
		std::ranges::sort(a_chosen);
		saved->access = { { CHEST, a_owner, a_chosen.empty() ? AccessMode::kOwner : AccessMode::kChosen, std::move(a_chosen) } };
		REQUIRE(SessionFile::Save(a_file, *saved));
	}
}

// ---- the rules alone -------------------------------------------------------------------------------------------------------

TEST("storage access: without an entry it is everybody's; the owner always may, and nobody without an identity is let in by a rule")
{
	Book book;
	CHECK(book.May(CHEST, FRIEND_ID));
	CHECK(book.May(CHEST, 0));
	CHECK(book.OwnerOf(CHEST, HOST_ID) == HOST_ID);
	CHECK(book.Change(HOST_ID, HOST_ID, CHEST, AccessMode::kOwner) == Set::kSet);
	CHECK(book.May(CHEST, HOST_ID));
	CHECK(!book.May(CHEST, FRIEND_ID));
	CHECK(!book.May(CHEST, 0));
	CHECK(book.May(LOOSE, FRIEND_ID));
	// The owner named, as chosen or as not, stays its owner; nobody is no choice.
	CHECK(book.Change(HOST_ID, HOST_ID, CHEST, AccessMode::kChosen, Changes{ { HOST_ID, false }, { 0, true }, { FRIEND_ID, true } }) == Set::kSet);
	CHECK(book.Find(CHEST)->chosen == std::vector{ FRIEND_ID });
	CHECK(book.May(CHEST, HOST_ID));
	CHECK(book.May(CHEST, FRIEND_ID));
	CHECK(!book.May(CHEST, 0));
	// Those chosen stay so until they are named again, or another mode.
	CHECK(book.Change(HOST_ID, HOST_ID, CHEST, AccessMode::kChosen, Changes{ { OTHER_ID, true } }) == Set::kSet);
	CHECK(book.May(CHEST, FRIEND_ID));
	CHECK(book.Change(HOST_ID, HOST_ID, CHEST, AccessMode::kChosen, Changes{ { OTHER_ID, true } }) == Set::kSame);
	CHECK(book.Change(HOST_ID, HOST_ID, CHEST, AccessMode::kChosen, Changes{ { FRIEND_ID, false } }) == Set::kSet);
	CHECK(!book.May(CHEST, FRIEND_ID));
	CHECK(book.Change(HOST_ID, HOST_ID, CHEST, std::nullopt) == Set::kSet);
	CHECK(!book.Any());
	CHECK(book.Change(HOST_ID, HOST_ID, CHEST, std::nullopt) == Set::kSame);
}

TEST("storage access: only its owner changes it, and what doesn't fit is refused whole")
{
	Book book{ 2, 2 };
	CHECK(book.Change(FRIEND_ID, HOST_ID, CHEST, AccessMode::kOwner) == Set::kNotOwner);
	CHECK(book.Change(0, 0, CHEST, AccessMode::kOwner) == Set::kNotOwner);
	CHECK(!book.Any());
	book.Restore({ { CHEST, FRIEND_ID, AccessMode::kOwner, {} } });
	CHECK(book.Change(HOST_ID, HOST_ID, CHEST, std::nullopt) == Set::kNotOwner);  // a friend's: not even the host
	CHECK(book.Change(FRIEND_ID, HOST_ID, CHEST, AccessMode::kChosen, Changes{ { 1, true }, { 2, true } }) == Set::kSet);
	CHECK(book.Change(FRIEND_ID, HOST_ID, CHEST, AccessMode::kChosen, Changes{ { 1, false }, { 3, true }, { 4, true } }) == Set::kTooMany);
	CHECK((book.Find(CHEST)->chosen == std::vector<std::uint64_t>{ 1, 2 }));  // nothing of it was done
	CHECK(book.Change(FRIEND_ID, HOST_ID, CHEST, AccessMode::kChosen, Changes{ { 1, false }, { 3, true } }) == Set::kSet);
	CHECK(book.Change(HOST_ID, HOST_ID, LOOSE, AccessMode::kOwner) == Set::kSet);
	CHECK(book.Change(HOST_ID, HOST_ID, LOOSE + 1, AccessMode::kOwner) == Set::kFull);
	CHECK(book.Change(HOST_ID, HOST_ID, LOOSE, AccessMode::kChosen, Changes{ { 9, true } }) == Set::kSet);  // one that is there still changes
	CHECK(book.May(LOOSE + 1, 5));
}

TEST("storage access: another host's game keeps it now: the host's own go over to them, a friend's stay theirs")
{
	Book book;
	book.Restore({ { CHEST, HOST_ID, AccessMode::kChosen, { FRIEND_ID, OTHER_ID } }, { LOOSE, FRIEND_ID, AccessMode::kOwner, {} } });
	CHECK(book.HandOver(CHEST, HOST_ID, FRIEND_ID));
	CHECK(book.Find(CHEST)->owner == FRIEND_ID);
	CHECK(book.Find(CHEST)->chosen == std::vector{ OTHER_ID });
	CHECK(!book.May(CHEST, HOST_ID));
	CHECK(!book.HandOver(LOOSE, HOST_ID, OTHER_ID));
	CHECK(!book.HandOver(LOOSE + 1, HOST_ID, OTHER_ID));
	CHECK(book.Find(LOOSE)->owner == FRIEND_ID);
}

// ---- the messages ----------------------------------------------------------------------------------------------------------

TEST("storage access: each message reads as it was written, and one that says what can't be is refused")
{
	const SetStorageAccess set{ CHEST, AccessRule::kChosen, { { 2, true }, { 3, false } } };
	CHECK(Protocol::DecodeSetStorageAccess(Protocol::Encode(set)) == set);
	SetStorageAccess most{ CHEST, AccessRule::kChosen, {} };
	for (std::uint32_t i = 1; i <= SetStorageAccess::MAX_CHANGES; ++i) {
		most.changes.push_back({ i, true });
	}
	CHECK(SetStorageAccess::MAX_CHANGES == 64u);
	CHECK(Protocol::DecodeSetStorageAccess(Protocol::Encode(most)) == most);
	CHECK(!Protocol::DecodeSetStorageAccess(Protocol::Encode(SetStorageAccess{ CHEST, AccessRule::kChosen, { { 0, true } } })));
	CHECK(!Protocol::DecodeSetStorageAccess(Protocol::Encode(SetStorageAccess{ CRATE, AccessRule::kChosen, {} })));
	CHECK(!Protocol::DecodeSetStorageAccess(Protocol::Encode(SetStorageAccess{ CHEST, static_cast<AccessRule>(3), {} })));
	for (const auto& right : { StorageAccessRight{ CHEST, true, true, AccessRule::kChosen, { 2, 3 } }, StorageAccessRight{ CHEST, true, true, AccessRule::kOwnerOnly, {} },
							   StorageAccessRight{ CHEST, false, false, AccessRule::kEveryone, {} }, StorageAccessRight{ CHEST, true, false, AccessRule::kEveryone, {} } }) {
		CHECK(Protocol::DecodeStorageAccessRight(Protocol::Encode(right)) == right);
	}
	CHECK(!Protocol::DecodeStorageAccessRight(Protocol::Encode(StorageAccessRight{ CHEST, false, true, AccessRule::kOwnerOnly, {} })));
	CHECK(!Protocol::DecodeStorageAccessRight(Protocol::Encode(StorageAccessRight{ CHEST, true, true, AccessRule::kChosen, { 3, 2 } })));
	CHECK(!Protocol::DecodeStorageAccessRight(Protocol::Encode(StorageAccessRight{ CHEST, true, true, AccessRule::kEveryone, { 2 } })));
	// Who isn't the owner is told nothing of the rule, whatever the server put into it.
	CHECK(Protocol::Encode(StorageAccessRight{ CHEST, true, false, AccessRule::kChosen, { 2, 3 } }) == Protocol::Encode(StorageAccessRight{ CHEST, true, false, AccessRule::kEveryone, {} }));
}

TEST("storage access: everybody hears whether they may, the owner alone who else does, also as it is everybody's again")
{
	Shared p;
	CHECK(Told(p.host).empty());  // everybody's: nothing to say
	const auto guest = p.guest.game.id;
	const auto other = p.other.game.id;
	p.Say(AccessRule::kChosen, { { other, true } });
	p.Hear();
	CHECK((Told(p.host) == std::vector{ StorageAccessRight{ CHEST, true, true, AccessRule::kChosen, { other } } }));
	CHECK((Told(p.guest) == std::vector{ StorageAccessRight{ CHEST, false, false, AccessRule::kEveryone, {} } }));
	CHECK((Told(p.other) == std::vector{ StorageAccessRight{ CHEST, true, false, AccessRule::kEveryone, {} } }));
	// By the bytes: a friend's says container, one byte, and no more.
	for (const auto* side : { &p.guest, &p.other }) {
		for (const auto& packet : side->game.heard) {
			CHECK((Protocol::PeekType(packet) != MT::kStorageAccess || packet.size() == Protocol::Encode(StorageAccessRight{ CHEST, true, false, AccessRule::kEveryone, {} }).size()));
		}
	}
	// A change that isn't about the other friend is not told them.
	p.Say(AccessRule::kChosen, { { guest, true } });
	p.Hear();
	CHECK((Told(p.host).back() == StorageAccessRight{ CHEST, true, true, AccessRule::kChosen, { guest, other } }));
	CHECK(Told(p.guest).back().mayUse);
	CHECK(Told(p.other).size() == 1u);
	p.Say(AccessRule::kOwnerOnly);
	p.Hear();
	CHECK(!Told(p.guest).back().mayUse);
	CHECK(!Told(p.other).back().mayUse);
	p.Say(AccessRule::kEveryone);
	p.Hear();
	for (const auto* side : p.Sides()) {
		CHECK(Told(*side).back().mayUse);
	}
	CHECK(Told(p.guest).size() == 4u);
	// A joiner is told as they come, and one everybody may use is no news.
	p.SayShut();
	p.Hear();
	p.Away();
	p.guest.game.heard.clear();
	p.Back();
	CHECK((Told(p.guest) == std::vector{ StorageAccessRight{ CHEST, false, false, AccessRule::kEveryone, {} } }));
	p.Open();
	p.Away();
	p.guest.game.heard.clear();
	p.Back();
	CHECK(Told(p.guest).empty());
}

TEST("storage access: word from one who isn't its owner changes nothing and is logged once, and an unknown player is no choice")
{
	Shared p;
	for (int i = 0; i < 3; ++i) {
		p.guest.game.Send(Protocol::Encode(SetStorageAccess{ CHEST, AccessRule::kOwnerOnly, {} }));
	}
	p.Hear();
	CHECK(Told(p.guest).empty());
	CHECK(p.f.LoggedCount("who may use a container that isn't theirs") == 1u);
	p.Say(AccessRule::kChosen, { { 9999, true }, { p.host.game.id, false }, { p.other.game.id, true } });
	p.Hear();
	CHECK((Told(p.host).back() == StorageAccessRight{ CHEST, true, true, AccessRule::kChosen, { p.other.game.id } }));
	CHECK(p.f.Logged("player 9999 can't be chosen"));
}

// ---- shut and late ---------------------------------------------------------------------------------------------------------

TEST("storage access: lost in the middle of a view: it closes at once, none opens, and no move or stash goes through")
{
	Shared p;
	p.Stash();
	p.guest.game.carried.Add(Ammo(), 5);
	p.guest.game.heard.clear();
	p.Shut();
	std::size_t closed = 0;
	for (const auto& packet : p.guest.game.heard) {
		if (Protocol::PeekType(packet) == MT::kStorageRefused) {
			closed += Protocol::DecodeStorageRefusal(packet) == StorageRefusal{ CHEST, 0, 0, STORAGE_NOT_NUMBERED, StorageReason::kNoAccess } ? 1 : 0;
		}
	}
	CHECK(closed == 1u);
	CHECK(p.Until([&] { return p.Theirs(); }));
	const auto contents = Heard(p.guest, MT::kStorageContents);
	p.host.game.List();  // (whoever looks into it is shown it again)
	p.Hear();
	CHECK(Heard(p.guest, MT::kStorageContents) == contents);
	p.f.Advance(seconds{ 2 });
	p.guest.game.View();
	p.Hear();
	CHECK(Heard(p.guest, MT::kStorageContents) == contents);
	const auto changes = p.host.game.changes.size();
	p.Move(p.guest, Ammo(), 5);
	p.Move(p.guest, Ammo(), -7);
	p.Move(p.guest, Gun(STIMPAK), -1);
	REQUIRE(p.guest.game.refused.size() == 3u);
	for (const auto& refusal : p.guest.game.refused) {
		CHECK(refusal.reason == StorageReason::kNoAccess);
		CHECK(refusal.index == STORAGE_NOT_NUMBERED);
	}
	CHECK(p.guest.game.carried.Of(Ammo()) == 5);
	CHECK(p.guest.game.carried.Of(Gun(STIMPAK)) == 0);
	// Their stash, sent as if the container were theirs to use: refused whole, and theirs.
	p.guest.game.Share();
	p.Hear();
	REQUIRE(p.guest.game.stashRefused.size() == 1u);
	CHECK(p.guest.game.stashRefused[0].reason == StashReason::kNoAccess);
	CHECK(p.guest.game.stashRefused[0].stacks.size() == 2u);
	CHECK(p.host.game.changes.size() == changes);
	CHECK(p.Theirs());
	CHECK(p.guest.game.carried.Of(Ammo()) == 5);
	p.Counted(1, 135);
}

TEST("storage access: lost with a take or a put on its way: refused, and the thing is there once; numbered just before, it stands")
{
	for (const bool numbered : { false, true }) {
		for (const std::int32_t sign : { -1, 1 }) {
			Shared p;
			p.Stash();
			p.guest.game.carried.Add(Gun(SIGHT), 1);
			p.guest.game.carried.Add(Ammo(), 10);
			if (!numbered) {
				p.SayShut();  // (their game hasn't heard)
			}
			p.guest.game.Move(Gun(SIGHT), sign);
			p.guest.game.Move(Ammo(), 10 * sign);
			if (numbered) {
				p.SayShut();
			}
			p.Hear();
			CHECK(p.guest.game.refused.size() == (numbered ? 0u : 2u));
			const auto moved = numbered ? sign : 0;
			CHECK(p.guest.game.carried.Of(Gun(SIGHT)) == 1 - moved);
			CHECK(p.guest.game.carried.Of(Ammo()) == 10 - 10 * moved);
			// What they put in is part of their share then, and comes back to the stash with it.
			CHECK(p.Until([&] { return p.Theirs(1 + moved, moved > 0 ? 40 : moved < 0 ? 30 : 30) || moved < 0; }));
			p.Wait();
			CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 0);
			p.Counted(2, 140);
		}
	}
}

TEST("storage access: a take numbered as access went, the answer lost, and a save from before it: their game is told of its own, and it goes back")
{
	Shared     p;
	p.guest.game.Name({ Gun(STIMPAK) });
	p.f.Advance(seconds{ 2 });
	p.guest.game.View();
	p.Hear();
	const auto before = p.guest.Saved();
	p.guest.game.Move(Gun(STIMPAK), -1);
	p.guest.game.Move(Ammo(), -20);
	p.SayShut();
	p.Away();  // (no answer was heard)
	p.guest.game.Restore(before.world);
	p.Back();
	CHECK(p.guest.game.lacks.size() == 2u);
	CHECK(p.guest.game.carried.Of(Gun(STIMPAK)) == 0);
	p.Wait();
	CHECK(p.host.game.chest.Of(Gun(STIMPAK)) == 1);
	p.Counted(0, 100);
}

TEST("storage access: a late move, that needs no view, is refused too")
{
	for (const std::int32_t sign : { -1, 1 }) {
		Shared p;
		p.guest.game.Name({ Gun(STIMPAK), Gun(SIGHT) });
		p.guest.game.carried.Add(Gun(SIGHT), 1);
		const auto gun = sign < 0 ? Gun(STIMPAK) : Gun(SIGHT);
		p.SayShut();
		p.Away();
		p.guest.game.carried.Add(gun, -sign);  // made after the link was gone, and told as they are back
		p.guest.game.carried.Add(Ammo(), -3 * sign);
		p.f.Advance(seconds{ 2 });
		p.guest.game.Rejoin(p.guest.game.next);
		p.guest.game.named.clear();
		p.guest.game.Name({ gun });
		p.Hear();
		auto settle = p.guest.game.Settling();
		settle.late = { { CHEST, p.guest.game.Own(gun), sign }, { CHEST, AMMO, 3 * sign } };
		p.guest.game.Send(Protocol::Encode(settle));
		p.Hear();
		REQUIRE(p.guest.game.refused.size() == 2u);
		CHECK((p.guest.game.refused[0] == StorageRefusal{ CHEST, p.guest.game.Own(gun), sign, STORAGE_NOT_NUMBERED, StorageReason::kNoAccess }));
		CHECK((p.guest.game.refused[1] == StorageRefusal{ CHEST, AMMO, 3 * sign, STORAGE_NOT_NUMBERED, StorageReason::kNoAccess }));
		CHECK(p.guest.game.carried.Of(Gun(SIGHT)) == 1);
		CHECK(p.guest.game.carried.Of(Gun(STIMPAK)) == 0);
		CHECK(p.guest.game.carried.Of(Ammo()) == 0);
		CHECK(p.host.game.chest.Of(Gun(STIMPAK)) == 1);
		p.Counted(1, 100);
	}
}

// ---- the share out ---------------------------------------------------------------------------------------------------------

TEST("storage access: their share goes out to them as access goes, what the other friend used of it doesn't")
{
	Shared p;
	p.Stash(2, 30);
	p.Move(p.other, Gun(SIGHT), -1);
	p.Shut();
	CHECK(p.Until([&] { return p.Theirs(1, 30); }));
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 0);
	CHECK(p.other.game.carried.Of(Gun(SIGHT)) == 1);
	p.Counted(2, 130);
	// Others go on there, and their game counts the numbers.
	p.host.game.Raw(CHEST, SECRET_ITEM, 4);
	p.Move(p.other, Gun(SIGHT), 1);
	p.Move(p.other, Ammo(), -10);
	CHECK(p.guest.game.next == p.other.game.next);
	std::size_t blanks = 0;
	for (const auto& change : p.guest.game.changes) {
		blanks += change == Protocol::Blank(change.index) ? 1 : 0;
	}
	CHECK(blanks == 3u);  // the host's put, and the other's two
	// The gun that was used is given back: the friend's again, so it doesn't stay there either.
	CHECK(p.Until([&] { return p.Theirs(2, 30); }));
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 0);
	p.Counted(2, 130);
}

TEST("storage access: long after the last look a share still goes out as access goes, as a share comes about, and as its owner is back")
{
	Shared p;
	p.Stash(2, 30);
	p.Move(p.other, Gun(SIGHT), -1);
	p.Say(AccessRule::kChosen, { { p.guest.game.id, true }, { p.other.game.id, true } });
	p.Hear();
	CHECK(Shared::May(p.guest));
	p.Wait();  // each time: nothing is left to look for
	p.Shut();
	CHECK(p.Until([&] { return p.Theirs(1, 30); }));
	p.Wait();
	p.Move(p.other, Gun(SIGHT), 1);  // the friend's again
	CHECK(p.Until([&] { return p.Theirs(2, 30); }));
	p.Open();
	p.guest.game.Share();
	p.Hear();
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 2);
	p.Away();
	p.SayShut();
	p.host.Hear();
	p.other.Hear();
	for (int i = 0; i < 3; ++i) {
		p.f.Advance(seconds{ 1 });
		std::this_thread::sleep_for(std::chrono::milliseconds{ 20 });
		p.host.Hear();
	}
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 2);
	p.Back();
	CHECK(p.Until([&] { return p.Theirs(2, 30); }));
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 0);
	p.Counted(2, 130);
}

TEST("storage access: lost while the world their game asked for again is still owed: their share goes out as it has come")
{
	auto options = Options();
	options.worldStateRefill = seconds{ 600 };  // owed until the test moves the clock past it
	Shared p{ options };
	p.Stash();
	for (int i = 0; i < 5 && !p.f.Logged("has asked for the world too often"); ++i) {
		// (A gap: nothing is settled or listed after it.)
		p.guest.game.Send(Protocol::Encode(Protocol::WorldRequest{ p.guest.game.session, p.guest.game.next, Protocol::WorldRequest::kGap }));
	}
	REQUIRE(p.f.Logged("has asked for the world too often"));
	p.SayShut();
	p.Wait();
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 1);
	p.f.Advance(seconds{ 601 });
	p.Settled();
}

TEST("storage access: with no room in the session's log for it the host's own share waits, and goes as there is room again")
{
	TempSessionFile file;
	States          states;
	{
		Shared p{ Saved(file) };
		p.Stash();
		p.host.game.carried.Add(Gun(BARREL), 1);
		p.Move(p.host, Gun(BARREL), 1);
		p.other.game.Name({ Gun(OTHERS) });
		p.other.game.stash.Add(Gun(OTHERS), 1);
		p.other.game.Share();
		p.Hear();
		REQUIRE(p.host.game.chest.Of(Gun(OTHERS)) == 1);
		states = p.Now();
	}
	OwnedBy(file.path, FRIEND_ID, { HOST_ID, OTHER_ID });
	const auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	auto options = Saved(file);
	// Six places are kept for the friends' three shares. The other's leaves the log as it was handed out, with its way in.
	options.maxWorldEntries = saved->containerChanges.size() + 5;
	Shared p{ options, states };
	p.host.game.tellsDone = false;
	p.guest.game.Send(Protocol::Encode(SetStorageAccess{ CHEST, AccessRule::kChosen, { { p.host.game.id, false }, { p.other.game.id, false } } }));
	CHECK(p.Until([&] { return p.host.game.chest.Of(Gun(OTHERS)) == 0; }));
	p.Wait();
	CHECK(p.host.game.chest.Of(Gun(BARREL)) == 1);
	p.host.game.tellsDone = true;
	CHECK(p.Until([&] { return p.host.game.carried.Of(Gun(BARREL)) == 1; }));
	CHECK(p.host.game.chest.Of(Gun(BARREL)) == 0);
	CHECK(p.other.game.stash.Of(Gun(OTHERS)) == 1);
	CHECK(p.Total(Gun(BARREL)) == 1);
	CHECK(p.Total(Gun(OTHERS)) == 1);
}

TEST("storage access: a session whose log is past a smaller limit: a friend's share waits, and goes as another's left the log")
{
	TempSessionFile file;
	States          states;
	{
		Shared p{ Saved(file) };
		p.Stash();
		p.other.game.Name({ Gun(OTHERS) });
		p.other.game.stash.Add(Gun(OTHERS), 1);
		p.other.game.Share();
		p.Hear();
		p.host.game.tellsDone = false;
		p.Say(AccessRule::kChosen, { { p.guest.game.id, true }, { p.other.game.id, false } });
		CHECK(p.Until([&] { return p.host.game.chest.Of(Gun(OTHERS)) == 0; }));
		states = p.Now();
		states.hostTells = false;
	}
	const auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	auto options = Saved(file);
	options.maxWorldEntries = saved->containerChanges.size();
	Shared p{ options, states };
	p.Say(AccessRule::kChosen, { { p.guest.game.id, false }, { p.other.game.id, false } });
	p.Wait();
	CHECK(!Shared::May(p.guest));
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 1);
	p.host.game.tellsDone = true;
	CHECK(p.Until([&] { return p.Theirs(); }));
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 0);
	CHECK(p.other.game.stash.Of(Gun(OTHERS)) == 1);
	CHECK(p.Total(Gun(OTHERS)) == 1);
	CHECK(p.Total(Gun(SIGHT)) == 1);
	CHECK(p.Total(Ammo()) == 130);
}

TEST("storage access: while they are away their share waits, and is theirs as they are back; by a host who is away or not listed too")
{
	for (int state = 0; state < 3; ++state) {
		Shared p;
		p.Stash();
		if (state == 2) {
			// The host's world is asked for, and its chest not listed yet.
			++p.host.game.asked;
			p.f.Advance(seconds{ 2 });
			p.host.game.Send(Protocol::Encode(Protocol::WorldRequest{ p.host.game.session, p.host.game.next, Protocol::WorldRequest::kLoad }));
			p.Hear();
		} else {
			p.Away();
		}
		p.SayShut();
		p.host.Hear();
		p.other.Hear();
		if (state == 1) {
			// The host's game goes away too, and comes back after them.
			p.f.fake->Drop(HOST_PEER);
			REQUIRE(p.f.fake->Settle());
			p.f.fake->Take(HOST_PEER);
			p.f.Advance(seconds{ 2 });
			p.guest.game.Rejoin(p.guest.game.next);
			p.guest.Hear();
			p.guest.game.SettleUp();
			p.guest.Hear();
			CHECK(!p.Theirs());
			p.host.game.Rejoin(p.host.game.next);
			p.host.Hear();
			p.host.game.List();
		} else if (state == 0) {
			std::this_thread::sleep_for(std::chrono::milliseconds{ 20 });
			p.f.Advance(seconds{ 1 });
			p.host.Hear();
			CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 1);  // it waits for them
			p.Back();
		} else {
			p.host.game.List();
		}
		p.f.Advance(seconds{ 1 });
		p.Settled();
	}
}

TEST("storage access: given back while the share is on its way out: the hand-out ends once, and their next look puts it in again")
{
	Shared p;
	p.Stash();
	p.host.game.tellsDone = false;  // the host's game has taken nothing out yet
	p.Shut();
	CHECK(p.Until([&] { return p.host.game.chest.Of(Gun(SIGHT)) == 0; }));
	CHECK(!p.Theirs());
	p.Open();
	p.guest.game.Share();  // (nothing of it is theirs to put in yet)
	p.Wait();
	CHECK(!p.Theirs());
	p.host.game.tellsDone = true;
	CHECK(p.Until([&] { return p.Theirs(); }));
	p.Counted();
	p.Wait();
	CHECK(p.Theirs());  // once
	p.guest.game.Share();
	p.Hear();
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 1);
	CHECK(p.host.game.chest.Of(Ammo()) == 130);
	p.Counted();
}

TEST("storage access: given back after the hand-out, or while they are away: they see all of it, each gun told by number first, and use it")
{
	for (const bool away : { false, true }) {
		Shared p;
		p.Stash();
		p.Shut();
		p.Settled();
		// What they were sent blank: a gun of a kind they never heard of, put in and taken.
		p.other.game.carried.Add(Gun(BARREL), 2);
		p.Move(p.other, Gun(BARREL), 2);
		p.Move(p.other, Gun(BARREL), -1);
		CHECK(p.guest.game.changes.back().change == Protocol::Blank(0).change);
		if (away) {
			p.Away();
			p.Say(AccessRule::kEveryone);
			p.host.Hear();
			p.other.Hear();
			p.Back();
		} else {
			p.Open();
		}
		p.guest.game.heard.clear();
		p.f.Advance(seconds{ 2 });
		p.guest.game.View();
		p.Hear();  // (a number they weren't told of fails it)
		std::optional<Protocol::StorageListing> shown;
		for (const auto& packet : p.guest.game.heard) {
			if (Protocol::PeekType(packet) == MT::kStorageContents) {
				shown = Protocol::DecodeStorageListing(packet);
			}
		}
		REQUIRE(shown);
		std::int32_t barrels = 0;
		std::int32_t secrets = 0;
		for (const auto& stack : shown->stacks) {
			const auto gun = p.guest.game.Stands(stack.item);
			REQUIRE(gun);
			barrels += *gun == Gun(BARREL) ? stack.count : 0;
			secrets += *gun == Gun(SECRET) ? stack.count : 0;
		}
		CHECK(barrels == 1);
		CHECK(secrets == 1);
		p.Move(p.guest, Gun(BARREL), -1);
		CHECK(p.guest.game.carried.Of(Gun(BARREL)) == 1);
		p.guest.game.Share();
		p.Hear();
		CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 1);
		CHECK(p.Total(Gun(BARREL)) == 2);
		p.Counted();
	}
}

TEST("storage access: lost as they are leaving, their share on its way out already: it goes out once")
{
	Shared p;
	p.Stash();
	p.host.game.tellsDone = false;
	p.guest.game.Send(Protocol::EncodeLeaving());
	CHECK(p.Until([&] { return p.host.game.chest.Of(Gun(SIGHT)) == 0; }));
	p.Shut();
	p.Wait();
	p.host.game.tellsDone = true;
	CHECK(p.Until([&] { return p.guest.game.goodbye.has_value(); }));
	CHECK(p.guest.game.goodbye->all);
	p.Settled();
}

// ---- the host's player -----------------------------------------------------------------------------------------------------

TEST("storage access: a friend's container is shut to the host's player: their share is in their hands by one change, also for a listing from before it, a load and a restart")
{
	for (const bool oldListing : { false, true }) {
		TempSessionFile file;
		States          states;
		{
			Shared p{ Saved(file) };
			p.Stash();
			p.host.game.carried.Add(Gun(BARREL), 1);
			p.host.game.carried.Add(Ammo(), 50);
			p.Move(p.host, Gun(BARREL), 1);
			p.Move(p.host, Ammo(), 50);
			states = p.Now();
		}
		OwnedBy(file.path, FRIEND_ID, { HOST_ID, OTHER_ID });
		{
			Shared p{ Saved(file), states };
			CHECK((Told(p.guest).back() == StorageAccessRight{ CHEST, true, true, AccessRule::kChosen, { p.host.game.id, p.other.game.id } }));
			const auto before = p.host.Saved();
			const auto listing = [&] {
				std::vector<Protocol::StorageStack> stacks;
				for (const auto& [gun, count] : p.host.game.chest.held) {
					if (count > 0) {
						stacks.push_back({ p.host.game.Own(gun), count });
					}
				}
				return Protocol::StorageListing{ CHEST, p.host.game.next, std::move(stacks) };
			}();
			// The host can't open it to themselves.
			p.Say(AccessRule::kEveryone);
			p.Hear();
			CHECK(p.f.Logged("who may use a container that isn't theirs"));
			const auto had = p.host.game.chest.Of(Gun(BARREL));
			CHECK(had == 1);
			const auto changes = p.host.game.changes.size();
			p.guest.game.Send(Protocol::Encode(SetStorageAccess{ CHEST, AccessRule::kChosen, { { p.host.game.id, false } } }));
			if (oldListing) {
				p.f.Advance(seconds{ 1 });
				std::this_thread::sleep_for(std::chrono::milliseconds{ 50 });
				p.host.game.Send(Protocol::Encode(listing, MT::kReportStorage));  // made before it heard of the change
			}
			CHECK(p.Until([&] { return p.host.game.carried.Of(Gun(BARREL)) == 1; }));
			CHECK(!Shared::May(p.host));
			CHECK(p.host.game.chest.Of(Gun(BARREL)) == 0);
			CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 1);  // the friend's stays
			const auto kinds = std::ranges::count_if(p.host.game.changes.begin() + static_cast<std::ptrdiff_t>(changes), p.host.game.changes.end(),
				[&](const auto& a_change) { return a_change.playerId == p.host.game.id; });
			CHECK(kinds == 2);  // one for the gun, one for the ammo
			const auto counted = [&] {
				CHECK(p.Total(Gun(BARREL)) == 1);
				CHECK(p.Total(Gun(SIGHT)) == 1);
				CHECK(p.Total(Ammo()) == 180);
				CHECK(p.Total(Gun(SECRET)) == 1);
				for (const auto& gun : { Gun(BARREL), Gun(SIGHT), Gun(SECRET), Ammo() }) {
					CHECK(p.Booked(gun) == p.host.game.chest.Of(gun));
				}
			};
			counted();
			const auto after = p.host.Saved();
			for (const auto& save : { before, after, before }) {
				p.host.Load(save);
				p.Wait();
				CHECK(p.host.game.carried.Of(Gun(BARREL)) == 1);
				CHECK(p.host.game.chest.Of(Gun(BARREL)) == 0);
				counted();
			}
			states = p.Now();
		}
		{
			Shared p{ Saved(file), states };
			p.Wait();
			CHECK(!Shared::May(p.host));
			CHECK(p.host.game.carried.Of(Gun(BARREL)) == 1);
			CHECK(p.Total(Gun(BARREL)) == 1);
			CHECK(p.Total(Ammo()) == 180);
			CHECK(p.Booked(Gun(BARREL)) == 0);
			CHECK(p.Booked(Ammo()) == p.host.game.chest.Of(Ammo()));
		}
	}
}

// ---- gifts -----------------------------------------------------------------------------------------------------------------

TEST("storage access: a gift laid there by one who may not is refused, and stays in their world; one lying there already goes into the pile")
{
	Shared p;
	p.Shut();
	p.guest.game.carried.Add(Gun(SIGHT), 1);
	p.guest.Give(GiftOf(Gun(SIGHT), 21));
	p.Hear();
	CHECK(p.guest.puts.empty());
	CHECK(p.guest.lying.empty());
	CHECK(p.guest.game.carried.Of(Gun(SIGHT)) == 1);
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 0);
	p.Counted(1, 100);
}

TEST("storage access: a gift that lies there as access goes is hidden from them but for their own, goes into the pile, and theirs is theirs as any other's")
{
	Play p;  // the chest isn't listed yet, so gifts lie in it
	p.Gives(Gun(SIGHT), 21);
	p.other.game.carried.Add(Gun(SECRET), 1);
	p.other.Give(GiftOf(Gun(SECRET), 22));
	p.Hear();
	CHECK(p.guest.lying.size() == 2u);
	const auto lying = p.other.lying;
	const auto theirs = std::ranges::find_if(lying, [&](const auto& a_drop) { return a_drop.second.ownerId == p.other.game.id; })->first;
	p.host.game.List();  // kept by the host's game now, and shut in one go below: the pile takes both in
	p.Hear();
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 1);
	CHECK(p.host.game.chest.Of(Gun(SECRET)) == 1);
	CHECK(p.guest.lying.empty());
	// One that can't go in (the host's world is loading) lies there while access goes and comes.
	++p.host.game.asked;
	p.f.Advance(seconds{ 2 });
	p.host.game.Send(Protocol::Encode(Protocol::WorldRequest{ p.host.game.session, p.host.game.next, Protocol::WorldRequest::kLoad }));
	p.Hear();
	p.other.game.carried.Add(Gun(SECRET), 1);
	p.other.Give(GiftOf(Gun(SECRET), 23));
	p.guest.game.carried.Add(Gun(BARREL), 1);
	p.guest.Give(GiftOf(Gun(BARREL), 24));
	p.Hear();
	CHECK(p.guest.lying.size() == 2u);
	p.host.game.Send(Protocol::Encode(SetStorageAccess{ CHEST, AccessRule::kChosen, { { p.other.game.id, true } } }));
	p.Hear();
	CHECK(p.guest.lying.size() == 1u);
	CHECK(p.other.lying.size() == 2u);
	const auto hidden = std::ranges::find_if(p.other.lying, [&](const auto& a_drop) { return a_drop.second.ownerId == p.other.game.id; })->first;
	CHECK(hidden != theirs);
	// One laid there now is no news for them.
	p.other.game.carried.Add(Gun(SECRET), 1);
	p.other.Give(GiftOf(Gun(SECRET), 25));
	p.Hear();
	CHECK(p.guest.lying.size() == 1u);
	CHECK(p.other.lying.size() == 3u);
	p.guest.Take(hidden);  // by an ID it knew
	p.guest.Record();      // the list of what lies there
	CHECK(p.guest.game.carried.Of(Gun(SECRET)) == 0);
	CHECK(p.other.lying.size() == 3u);
	p.host.game.Send(Protocol::Encode(SetStorageAccess{ CHEST, AccessRule::kEveryone, {} }));
	p.Hear();
	CHECK(p.guest.lying == p.other.lying);
	p.host.game.Send(Protocol::Encode(SetStorageAccess{ CHEST, AccessRule::kChosen, { { p.other.game.id, true } } }));
	p.Hear();
	p.host.game.List();
	p.Hear();
	CHECK(p.host.game.chest.Of(Gun(SECRET)) == 3);
	CHECK(p.host.game.chest.Of(Gun(BARREL)) == 1);
	CHECK(p.Lying(Gun(BARREL)) == 0);
	CHECK(p.Total(Gun(BARREL)) == 1);
	CHECK(p.Total(Gun(SIGHT)) == 1);
}

// ---- identities, the switch, loads and restarts ----------------------------------------------------------------------------

TEST("storage access: another character, or the same person under a new player ID, has the access of their identity; one without any has none")
{
	TempSessionFile file;
	Shared          p{ Saved(file) };
	p.Shut();
	p.Away();
	// (a second game of theirs from another session: nothing of this one in it)
	Side again{ p.f, 7, FRIEND_ID };
	again.game.Join();
	again.game.Settle();
	again.Hear();
	CHECK(!Shared::May(again));
	Side nobody{ p.f, 8, 0 };
	nobody.game.Join();
	nobody.game.Settle();
	nobody.Hear();
	CHECK(!Shared::May(nobody));
	for (auto* side : { &again, &nobody }) {
		p.f.Advance(seconds{ 2 });
		side->game.View();
		side->game.Move(Ammo(), -5);
		side->Hear();
		CHECK(Heard(*side, MT::kStorageContents) == 0u);
		CHECK(side->game.carried.Of(Ammo()) == 0);
		CHECK(side->game.leaks == 0u);
	}
}

TEST("storage access: two identities with one player ID, as a hello under another on the same link gives: the old host's rule goes over, whichever made it")
{
	constexpr std::uint64_t FIRST = 0x0000'D0D0'0000'0004;
	constexpr std::uint64_t SECOND = 0x0000'E0E0'0000'0005;
	TempSessionFile         file;
	{
		Shared p{ Saved(file) };
		p.Shut();
		const auto one = p.f.Join(9, Fixture::MakeHello("Player", FIRST));
		p.f.fake->Take(9);
		p.f.fake->Deliver(9, Protocol::Encode(Fixture::MakeHello("Player", SECOND)));
		const auto packet = p.f.fake->WaitFor(9, Type(MT::kWelcome));
		const auto two = packet ? Protocol::DecodeWelcome(*packet) : std::nullopt;
		REQUIRE((one && two));
		CHECK(one->playerId == two->playerId);
	}
	const auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	std::uint32_t old = 0;
	for (const auto& [identity, id] : saved->identities) {
		old = identity == FIRST ? id : old;
	}
	REQUIRE(old != 0);
	CHECK(std::ranges::contains(saved->identities, std::pair{ SECOND, old }));
	for (const auto maker : { FIRST, SECOND }) {
		// They hosted this session before, and the chest is theirs still.
		auto before = *saved;
		for (auto& owner : before.storageOwners) {
			owner.ownerId = owner.ownerId != 0 ? old : 0;
		}
		REQUIRE(SessionFile::Save(file.path, before));
		OwnedBy(file.path, maker, { OTHER_ID });
		Fixture f{ Saved(file) };
		f.fake->SetLocal(HOST_PEER);
		Side host{ f, HOST_PEER, HOST_ID };
		host.game.Join();
		host.game.chest.Add(Ammo(), 100);
		host.game.List();
		host.Hear();
		REQUIRE(host.game.rights.contains(CHEST));
		CHECK(host.game.rights.at(CHEST).owner);
		CHECK(host.game.rights.at(CHEST).mayUse);
	}
}

TEST("storage access: chosen while away they keep their place, and one who was here once can be chosen")
{
	Shared p;
	p.Shut();
	p.Away();
	p.Say(AccessRule::kChosen, { { p.guest.game.id, true } });
	p.host.Hear();
	p.other.Hear();
	CHECK((Told(p.host).back() == StorageAccessRight{ CHEST, true, true, AccessRule::kChosen, { p.guest.game.id, p.other.game.id } }));
	p.Back();
	CHECK(Told(p.guest).back().mayUse);
	p.Stash();
	p.Away();
	p.Say(AccessRule::kChosen, { { p.other.game.id, false } });
	p.host.Hear();
	p.other.Hear();
	p.Back();
	CHECK(Told(p.guest).back().mayUse);
	CHECK(!Told(p.other).back().mayUse);
}

TEST("storage access: with shared storage off the rules do nothing and are kept, one set meanwhile too, and on again they hold")
{
	for (const bool setWhileOff : { false, true }) {
		Shared p;
		p.Stash();
		if (!setWhileOff) {
			p.Shut();
			p.Settled();
		}
		for (auto* side : p.Sides()) {
			side->game.accessCounts = false;
		}
		p.Turn(false);
		CHECK(p.Until([&] { return p.Theirs(); }));
		if (setWhileOff) {
			p.SayShut();
			p.Hear();
			CHECK(!Shared::May(p.guest));
		}
		// Each has their own copy now: a gift laid there lies in everybody's.
		p.Gives(Gun(BARREL), 31);
		CHECK(p.Lying(Gun(BARREL)) == 1);
		p.Turn(true);
		for (auto* side : { &p.guest, &p.other }) {
			side->game.accessCounts = true;
			side->game.asked = side->game.caughtUp;
			side->game.SettleUp();
		}
		p.host.game.List();
		p.Hear();
		const auto contents = Heard(p.guest, MT::kStorageContents);
		p.guest.game.Share();
		p.Hear();
		CHECK(Heard(p.guest, MT::kStorageContents) == contents);
		p.Settled();
		CHECK(p.host.game.chest.Of(Gun(BARREL)) == 1);
		CHECK(p.Total(Gun(BARREL)) == 1);
	}
}

TEST("storage access: they load a save from before and after losing it, and the host too: every item is there once")
{
	Shared     p;
	const auto early = p.guest.Saved();  // (their stash is empty: found later)
	p.Stash();
	const auto hostBefore = p.host.Saved();
	const auto guestBefore = p.guest.Saved();
	p.Shut();
	p.Settled();
	const auto hostAfter = p.host.Saved();
	const auto guestAfter = p.guest.Saved();
	for (const auto& save : { guestBefore, guestAfter, guestBefore }) {
		p.guest.Load(save);
		p.Wait();
		p.Settled();
	}
	for (const auto& save : { hostBefore, hostAfter, hostBefore }) {
		p.host.Load(save);
		p.Wait();
		p.Settled();
	}
	// From before the stash was found: they never had it there.
	p.guest.Load(early);
	p.Wait();
	CHECK(p.guest.game.stash.Of(Gun(SIGHT)) + p.guest.game.owed.Of(Gun(SIGHT)) <= 1);
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 0);
	CHECK(p.host.game.chest.Of(Ammo()) == 100);
	p.guest.Load(guestAfter);
	p.Wait();
	p.Settled();
	p.Open();
	p.guest.Load(guestBefore);
	p.Wait();
	p.Settled();
}

TEST("storage access: back with a save from before the stash was found: it waits for what their world owes, which their share pays")
{
	Shared     p;
	const auto early = p.guest.Saved();
	p.Stash();
	p.Away();
	p.SayShut();
	p.host.Hear();
	p.other.Hear();
	p.guest.game.Restore(early.world);
	p.f.Advance(seconds{ 2 });
	p.guest.game.Rejoin(p.guest.game.next);
	p.Wait();  // (their game hasn't said yet what it lacks)
	CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 1);
	p.guest.game.Name({ Gun(SIGHT) });
	p.guest.game.SettleUp();
	p.Wait();
	p.Settled(0, 0);
}

TEST("storage access: a put before access went, undone and done again by loads after it: in the container never, and there once")
{
	Shared p;
	p.guest.game.carried.Add(Ammo(), 10);
	const auto before = p.guest.Saved();
	p.Move(p.guest, Ammo(), 10);
	const auto after = p.guest.Saved();
	p.Shut();
	CHECK(p.Until([&] { return p.guest.game.stash.Of(Ammo()) == 10; }));
	for (const auto& save : { before, after, before }) {
		p.guest.Load(save);
		p.Wait();
		CHECK(p.host.game.chest.Of(Ammo()) == 100);
		p.Counted(0, 110);
	}
}

TEST("storage access: a server started again in each state goes on with it: shut, the share on its way out, and waiting for one who is away")
{
	for (int state = 0; state < 3; ++state) {
		for (const bool guestIn : { true, false }) {
			TempSessionFile file;
			States          states;
			{
				Shared p{ Saved(file) };
				p.Stash();
				if (state == 1) {
					p.host.game.tellsDone = false;
				} else if (state == 2) {
					p.Away();
				}
				p.SayShut();
				if (state == 2) {
					p.host.Hear();
					p.other.Hear();
				} else {
					CHECK(p.Until([&] { return p.host.game.chest.Of(Gun(SIGHT)) == 0; }));
					if (state == 0) {
						CHECK(p.Until([&] { return p.Theirs(); }));
					}
				}
				states = p.Now();
				states.guestIn = guestIn;
			}
			Shared p{ Saved(file), states };
			if (!guestIn) {
				p.Wait();
				CHECK(!Told(p.host).empty());
				p.Back();
			}
			CHECK(!Shared::May(p.guest));
			CHECK(Shared::May(p.other));
			p.Settled();
			p.Open();
			p.guest.game.Share();
			p.Hear();
			CHECK(p.host.game.chest.Of(Gun(SIGHT)) == 1);
			p.Counted();
		}
	}
}

TEST("storage access: at any moment, with stashes, moves, links that fail and access that comes and goes: every item is somebody's, once")
{
	for (std::uint32_t seed = 1; seed <= 25; ++seed) {
		std::mt19937 random{ seed };
		const auto   roll = [&](std::uint32_t a_sides) { return random() % a_sides; };
		Shared       p;
		const std::array kinds{ Gun(SIGHT), Gun(BARREL), Ammo() };
		for (auto* side : { &p.guest, &p.other }) {
			side->game.Name({ Gun(SIGHT), Gun(BARREL) });
			for (const auto& kind : kinds) {
				side->game.stash.Add(kind, 4);
				side->game.carried.Add(kind, 4);
			}
		}
		bool in = true;
		const auto hear = [&](Side& a_side) {
			if (&a_side != &p.guest || in) {
				a_side.Hear();
			}
		};
		for (int step = 0; step < 60; ++step) {
			auto&      side = roll(3) == 0 ? p.other : p.guest;
			const bool here = &side != &p.guest || in;
			const auto kind = kinds[roll(3)];
			p.f.Advance(std::chrono::milliseconds{ 400 });
			switch (roll(9)) {
			case 0:
				p.SayShut();
				break;
			case 1:
				p.Say(AccessRule::kEveryone);
				break;
			case 2:
				if (here) {
					side.game.Share();
				}
				break;
			case 3:
			case 4:
				if (here) {
					side.game.View();
					side.game.Move(kind, -1);  // (short, or shut: refused)
				}
				break;
			case 5:
				if (here && side.game.carried.Of(kind) > 0) {
					side.game.View();
					side.game.Move(kind, 1);
				}
				break;
			case 6:
				p.host.game.tellsDone = !p.host.game.tellsDone;
				break;
			case 7:
				if (in) {
					hear(p.guest);  // (a move whose number never came would be told late: a test of its own)
					p.Away();
				} else {
					p.guest.game.Rejoin(p.guest.game.next);
					p.guest.game.Name({ Gun(SIGHT), Gun(BARREL) });
					p.guest.Hear();
					p.guest.game.SettleUp();
				}
				in = !in;
				break;
			default:
				hear(p.host);
				hear(p.other);
				hear(p.guest);
				break;
			}
			if (roll(2) == 0) {
				hear(p.host);
			}
		}
		if (!in) {
			p.guest.game.Rejoin(p.guest.game.next);
			p.guest.game.Name({ Gun(SIGHT), Gun(BARREL) });
			p.guest.Hear();
			p.guest.game.SettleUp();
		}
		p.host.game.tellsDone = true;
		p.Shut();
		p.Wait();
		CHECK(p.guest.game.onWay.empty());
		CHECK(p.Total(Gun(SIGHT)) == 16);
		CHECK(p.Total(Gun(BARREL)) == 16);
		CHECK(p.Total(Ammo()) == 116);
		for (const auto& kind : kinds) {
			CHECK(p.Booked(kind) == p.host.game.chest.Of(kind));
		}
	}
}
