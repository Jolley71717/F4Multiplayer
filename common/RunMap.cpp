#include "RunMap.h"

#ifdef F4MP_RUN_MAP

#	include <cstdint>
#	include <format>
#	include <fstream>
#	include <system_error>

#	ifdef _WIN32
extern "C" const char __ImageBase;

// The ends of the compiler's sections: the linker sorts the parts of a section by what follows the $, and the compiler's are
// $BM (the flags) and $M (the table). It skips the first eight bytes, the start's own.
#		pragma section(".SCOV$BA", read, write)
#		pragma section(".SCOV$BZ", read, write)
#		pragma section(".SCOVP$A", read)
#		pragma section(".SCOVP$Z", read)
extern "C"
{
	__declspec(allocate(".SCOV$BA")) std::uint64_t       __start___sancov_bools = 0;
	__declspec(allocate(".SCOV$BZ")) unsigned char       __stop___sancov_bools = 0;
	extern __declspec(allocate(".SCOVP$A")) const std::uint64_t __start___sancov_pcs = 0;
	extern __declspec(allocate(".SCOVP$Z")) const std::uint64_t __stop___sancov_pcs = 0;
}
#	else
#		include <dlfcn.h>
#	endif

namespace
{
	struct Block
	{
		std::uintptr_t at;
		std::uintptr_t flags;  // 1: a function's first
	};

	unsigned char* flagsBegin = nullptr;
	unsigned char* flagsEnd = nullptr;
	const Block*   blocksBegin = nullptr;
	const Block*   blocksEnd = nullptr;

	std::uintptr_t ModuleStart()
	{
#	ifdef _WIN32
		return reinterpret_cast<std::uintptr_t>(&__ImageBase);
#	else
		Dl_info info{};
		return dladdr(&flagsBegin, &info) != 0 ? reinterpret_cast<std::uintptr_t>(info.dli_fbase) : 0;
#	endif
	}
}

// Called by the compiler as the module loads, once for each source file with the same ends.
extern "C" void __sanitizer_cov_bool_flag_init(unsigned char* a_begin, unsigned char* a_end)
{
	flagsBegin = a_begin;
	flagsEnd = a_end;
}

extern "C" void __sanitizer_cov_pcs_init(const std::uintptr_t* a_begin, const std::uintptr_t* a_end)
{
	blocksBegin = reinterpret_cast<const Block*>(a_begin);
	blocksEnd = reinterpret_cast<const Block*>(a_end);
}

namespace RunMap
{
	std::optional<Counts> Count()
	{
		const auto blocks = flagsEnd - flagsBegin;
		if (blocks == 0 || blocks != blocksEnd - blocksBegin) {
			return std::nullopt;
		}
		Counts counts{ static_cast<std::size_t>(blocks), 0 };
		for (auto flag = flagsBegin; flag != flagsEnd; ++flag) {
			counts.ran += *flag != 0 ? 1 : 0;
		}
		return counts;
	}

	void Clear()
	{
		for (auto flag = flagsBegin; flag != flagsEnd; ++flag) {
			*flag = 0;
		}
	}

	std::string Write(const std::filesystem::path& a_file)
	{
		const auto counts = Count();
		if (!counts) {
			return std::format("the flags ({}) and the table ({}) don't belong together", flagsEnd - flagsBegin, blocksEnd - blocksBegin);
		}
		std::ofstream out(a_file, std::ios::binary | std::ios::trunc);
		out << std::format("runmap 1 blocks={}\n", counts->blocks);
		const auto start = ModuleStart();
		for (std::size_t i = 0; i < counts->blocks; ++i) {
			out << std::format("{:x} {}{}\n", blocksBegin[i].at - start, flagsBegin[i] != 0 ? 1 : 0, (blocksBegin[i].flags & 1) != 0 ? " f" : "");
		}
		out.close();
		return out ? std::string{} : std::string{ "the file could not be written" };
	}
}

#endif
