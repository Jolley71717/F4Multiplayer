// The allowed addresses for joins over UDP (common/AddressAllowList.h): reading the setting, matching an address, editing
// the list as the host controls and the dedicated server's console do, and how often a refusal is logged. Documentation
// ranges only (192.0.2.0/24, 198.51.100.0/24, 203.0.113.0/24).

#include "Test.h"

#include "AddressAllowList.h"
#include "Text.h"
#include "net/ClientConnection.h"
#include "net/Refusals.h"

#include <chrono>
#include <string>

using namespace std::chrono_literals;

namespace
{
	std::uint32_t Ip(std::string_view a_text)
	{
		const auto ip = AddressAllowList::ParseAddress(a_text);
		REQUIRE(ip.has_value());
		return *ip;
	}
}

TEST("allowed addresses: an empty list lets every address in")
{
	for (const auto text : { "", "   ", " , ,\t" }) {
		const auto list = AddressAllowList::Parse(text);
		CHECK(list.AllowsAll());
		CHECK(list.Usable());
		CHECK(list.Errors().empty());
		CHECK(list.Allows(Ip("203.0.113.7")));
		CHECK(list.Allows(Ip("8.8.8.8")));
		CHECK(list.ToText().empty());
	}
}

TEST("allowed addresses: addresses read in host byte order, strictly")
{
	CHECK(AddressAllowList::ParseAddress("198.51.100.7") == 0xC6336407u);
	CHECK(AddressAllowList::ParseAddress("0.0.0.0") == 0u);
	CHECK(AddressAllowList::ParseAddress("255.255.255.255") == 0xFFFFFFFFu);
	for (const auto bad : { "", "203.0.113", "203.0.113.7.1", "203.0.113.256", "203.0.113.", ".203.0.113.7", "203.0.113.07", "203.0.113.1000", "203.0.113.x",
			 "example.com", "203.0.113.7 ", "-1.0.0.0", "1..2.3" }) {
		CHECK(!AddressAllowList::ParseAddress(bad).has_value());
	}
}

TEST("allowed addresses: commas, spaces or both split the list")
{
	const auto list = AddressAllowList::Parse(" 203.0.113.7, 198.51.100.0/24 192.0.2.1,,\t192.0.2.2 ");
	CHECK(list.Entries() == 4u);
	CHECK(list.Ranges().size() == 4u);
	CHECK(list.Errors().empty());
	CHECK(list.Allows(Ip("203.0.113.7")));
	CHECK(!list.Allows(Ip("203.0.113.8")));
	CHECK(list.Allows(Ip("198.51.100.200")));
	CHECK(list.Allows(Ip("192.0.2.2")));
	CHECK(!list.Allows(Ip("192.0.2.3")));
	CHECK(list.ToText() == "203.0.113.7, 198.51.100.0/24, 192.0.2.1, 192.0.2.2");
}

TEST("allowed addresses: a /24 holds its 256 addresses and none either side")
{
	const auto list = AddressAllowList::Parse("198.51.100.0/24");
	CHECK(list.Allows(Ip("198.51.100.0")));
	CHECK(list.Allows(Ip("198.51.100.255")));
	CHECK(!list.Allows(Ip("198.51.99.255")));
	CHECK(!list.Allows(Ip("198.51.101.0")));
}

TEST("allowed addresses: /32 is one address, /0 every address, and host bits are dropped")
{
	const auto one = AddressAllowList::Parse("203.0.113.7/32");
	CHECK(one.Allows(Ip("203.0.113.7")));
	CHECK(!one.Allows(Ip("203.0.113.6")));
	CHECK(!one.Allows(Ip("203.0.113.8")));
	CHECK(one.ToText() == "203.0.113.7");

	const auto all = AddressAllowList::Parse("0.0.0.0/0");
	CHECK(!all.AllowsAll());  // a list, which happens to hold everything
	CHECK(all.Allows(Ip("0.0.0.0")));
	CHECK(all.Allows(Ip("255.255.255.255")));
	CHECK(all.Allows(Ip("203.0.113.7")));

	// 198.51.100.7/24 means the range it is in.
	const auto range = AddressAllowList::Parse("198.51.100.7/24");
	REQUIRE(range.Ranges().size() == 1u);
	CHECK(range.Ranges()[0].base == Ip("198.51.100.0"));
	CHECK(range.Ranges()[0].bits == 24);
	CHECK(range.Allows(Ip("198.51.100.1")));
	CHECK(range.ToText() == "198.51.100.0/24");

	const auto odd = AddressAllowList::Parse("203.0.113.130/25");
	CHECK(odd.Allows(Ip("203.0.113.128")));
	CHECK(odd.Allows(Ip("203.0.113.255")));
	CHECK(!odd.Allows(Ip("203.0.113.127")));

	CHECK(AddressAllowList::Mask(0) == 0u);
	CHECK(AddressAllowList::Mask(1) == 0x80000000u);
	CHECK(AddressAllowList::Mask(24) == 0xFFFFFF00u);
	CHECK(AddressAllowList::Mask(32) == 0xFFFFFFFFu);
}

TEST("allowed addresses: a bad entry is left out with its reason, never read as everyone")
{
	const auto list = AddressAllowList::Parse("203.0.113.7, 198.51.100.300, 192.0.2.0/33, ::1, 203.0.113.9:7779, 192.0.2.5/, example.com, 192.0.2.1/024");
	CHECK(list.Entries() == 8u);
	CHECK(list.Ranges().size() == 1u);
	REQUIRE(list.Errors().size() == 7u);
	CHECK(list.Errors()[0].index == 2u);
	CHECK(list.Errors()[0].reason.find("255") != std::string::npos);
	CHECK(list.Errors()[1].index == 3u);
	CHECK(list.Errors()[1].reason.find("0 to 32") != std::string::npos);
	CHECK(list.Errors()[2].reason.find("IPv6") != std::string::npos);
	CHECK(list.Errors()[3].reason.find("port") != std::string::npos);
	CHECK(list.Errors()[4].reason.find("0 to 32") != std::string::npos);
	CHECK(list.Errors()[5].reason.find("IPv4") != std::string::npos);
	CHECK(list.Errors()[6].reason.find("0 to 32") != std::string::npos);
	// No reason repeats the entry: it can be most of someone's address.
	for (const auto& error : list.Errors()) {
		CHECK(error.reason.find("198.51.100") == std::string::npos);
		CHECK(error.reason.find("192.0.2") == std::string::npos);
	}
	CHECK(list.Usable());
	CHECK(!list.AllowsAll());
	CHECK(list.Allows(Ip("203.0.113.7")));
	CHECK(!list.Allows(Ip("198.51.100.30")));
	CHECK(!list.Allows(Ip("8.8.8.8")));
}

TEST("allowed addresses: a list with no entry that can be read is unusable and lets in only this machine")
{
	const auto list = AddressAllowList::Parse("203.0.113.256 nonsense");
	CHECK(list.Entries() == 2u);
	CHECK(!list.Usable());
	CHECK(!list.AllowsAll());
	CHECK(!list.Allows(Ip("203.0.113.7")));
	CHECK(list.Allows(Ip("127.0.0.1")));
}

TEST("allowed addresses: this machine is always let in")
{
	const auto list = AddressAllowList::Parse("203.0.113.7");
	CHECK(list.Allows(Ip("127.0.0.1")));
	CHECK(list.Allows(Ip("127.255.255.254")));
	CHECK(!list.Allows(Ip("128.0.0.1")));
	CHECK(!list.Allows(Ip("126.255.255.255")));
	CHECK(AddressAllowList::IsLoopback(Ip("127.0.0.1")));
	CHECK(!AddressAllowList::IsLoopback(Ip("10.0.0.1")));
}

TEST("allowed addresses: one entry read alone, as the menu and the console take it")
{
	std::string reason;
	const auto  range = AddressAllowList::ParseOne(" 198.51.100.0/24 ", reason);
	REQUIRE(range.has_value());
	CHECK(range->base == Ip("198.51.100.0"));
	CHECK(range->bits == 24);
	CHECK(!AddressAllowList::ParseOne("", reason).has_value());
	CHECK(!reason.empty());
	CHECK(!AddressAllowList::ParseOne("198.51.100.0/24,203.0.113.7", reason).has_value());
}

TEST("allowed addresses: entries added and taken off, and the last one off empties the list")
{
	auto list = AddressAllowList::Parse("203.0.113.7, bad");
	CHECK(list.Errors().size() == 1u);
	std::string reason;
	const auto  range = AddressAllowList::ParseOne("198.51.100.0/24", reason);
	REQUIRE(range.has_value());
	CHECK(list.Add(*range));
	CHECK(list.Errors().empty());  // the bad entry is dropped: the list is now what ToText says
	CHECK(list.Entries() == 2u);
	CHECK(!list.Add(*range));      // on it already
	CHECK(list.ToText() == "203.0.113.7, 198.51.100.0/24");
	CHECK(list.Allows(Ip("198.51.100.9")));

	CHECK(list.Remove(*range));
	CHECK(!list.Remove(*range));
	CHECK(!list.Allows(Ip("198.51.100.9")));
	CHECK(list.ToText() == "203.0.113.7");
	const auto one = AddressAllowList::ParseOne("203.0.113.7", reason);
	REQUIRE(one.has_value());
	CHECK(list.Remove(*one));
	CHECK(list.AllowsAll());
	CHECK(list.ToText().empty());

	// What ToText writes reads back the same.
	const auto again = AddressAllowList::Parse(AddressAllowList::Parse("192.0.2.9, 198.51.100.4/24").ToText());
	CHECK(again.ToText() == "192.0.2.9, 198.51.100.0/24");
}

TEST("allowed addresses: shown masked, as every address on screen and in the log is")
{
	std::string reason;
	const auto  one = AddressAllowList::ParseOne("203.0.113.7", reason);
	const auto  range = AddressAllowList::ParseOne("198.51.100.0/24", reason);
	REQUIRE(one.has_value());
	REQUIRE(range.has_value());
	CHECK(AddressAllowList::Masked(*one) == "203.0.113.x");
	CHECK(AddressAllowList::Masked(*range) == "198.51.100.x/24");
	CHECK(AddressAllowList::Text(*one) == "203.0.113.7");
	CHECK(AddressAllowList::Text(*range) == "198.51.100.0/24");
}

TEST("allowed addresses: a refused address is logged once a minute at most")
{
	RefusalLog log;
	const auto t0 = RefusalLog::Clock::now();
	const auto a = Ip("203.0.113.7");
	const auto b = Ip("198.51.100.7");
	CHECK(log.ShouldLog(a, t0));
	CHECK(!log.ShouldLog(a, t0 + 1s));
	CHECK(!log.ShouldLog(a, t0 + 59s));
	CHECK(log.ShouldLog(b, t0 + 1s));  // another address
	CHECK(log.ShouldLog(a, t0 + 60s));
	CHECK(!log.ShouldLog(a, t0 + 61s));
}

TEST("allowed addresses: the refusal log stays bounded however many addresses knock")
{
	RefusalLog log;
	const auto t0 = RefusalLog::Clock::now();
	for (std::uint32_t i = 0; i < RefusalLog::MAX_ADDRESSES + 500; ++i) {
		(void)log.ShouldLog(0xCB007100u + i, t0);
	}
	CHECK(log.Size() <= RefusalLog::MAX_ADDRESSES);
	// A minute on, the old ones are forgotten to make room.
	CHECK(log.ShouldLog(0x0A000001u, t0 + 61s));
	CHECK(log.Size() <= RefusalLog::MAX_ADDRESSES);
}

TEST("allow list: an address kept out is told why, and its game says so and tries again in a minute")
{
	// The disconnect's data names the refusal; a plain disconnect (0) is what it always was.
	CHECK(AddressAllowList::REFUSED != 0u);
	CHECK(ClientConnection::FailureOf(true, AddressAllowList::REFUSED) == ClientConnection::Failure::kNotAllowed);
	CHECK(ClientConnection::FailureOf(false, AddressAllowList::REFUSED) == ClientConnection::Failure::kNotAllowed);
	CHECK(ClientConnection::FailureOf(true, 0) == ClientConnection::Failure::kLost);
	CHECK(ClientConnection::FailureOf(false, 0) == ClientConnection::Failure::kNoAnswer);
	// Taken as a refusal: told each time, the next try a minute on (not every few seconds).
	Refusals refusals;
	const auto answer = refusals.OnReject(AddressAllowList::REFUSAL);
	CHECK(answer.notify);
	CHECK(answer.retryIn == std::chrono::seconds{ 60 });
	CHECK(refusals.Last() == AddressAllowList::REFUSAL);
	// Not one of the texts a game knows (Text::Reject): shown as it came, in full.
	CHECK(Text::Reject(AddressAllowList::REFUSAL, "") == AddressAllowList::REFUSAL);
	CHECK(Text::Reject(AddressAllowList::REFUSAL, "", true) == AddressAllowList::REFUSAL);
}
