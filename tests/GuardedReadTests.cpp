#include "Test.h"

#include <cstdint>

// The plugin reads some addresses that may be bad inside __try, and takes the __except's answer (RadiantSync's FormIdAt, and a
// dozen files more). Whether that works is up to the compiler and its options (xmake.lua, guarded_reads): clang leaves the
// guard out without a word when they are wrong, and the first bad address ends the game. Built as those files are.
#ifdef _WIN32

namespace
{
	std::uint32_t GuardedRead(std::uint64_t a_address)
	{
		__try {
			return *reinterpret_cast<const std::uint32_t*>(a_address + 0x14);
		} __except (1) {
			return 0;
		}
	}

	bool GuardedWrite(std::uint64_t a_address)
	{
		__try {
			*reinterpret_cast<volatile std::uint32_t*>(a_address) = 1;
			return true;
		} __except (1) {
			return false;
		}
	}
}

TEST("guarded reads: a read or write of a bad address inside __try costs its __except's answer, not the process")
{
	const std::uint32_t good[6]{ 0, 0, 0, 0, 0, 0x1234 };
	CHECK(GuardedRead(reinterpret_cast<std::uint64_t>(good)) == 0x1234u);
	CHECK(GuardedRead(0x202375) == 0u);  // a handle taken for an address
	CHECK(GuardedRead(0) == 0u);
	CHECK(!GuardedWrite(0x202375));
	std::uint32_t place = 0;
	CHECK((GuardedWrite(reinterpret_cast<std::uint64_t>(&place)) && place == 1u));
}

#endif
