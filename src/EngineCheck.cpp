#include "EngineCheck.h"

#include <REL/IDDB.h>
#include <Windows.h>

// wingdi.h defines ERROR, which collides with REX::ERROR.
#undef ERROR

namespace EngineCheck
{
	namespace
	{
		using Mapping = REL::IDDB::MAPPING;

		// CommonLib keeps its table to itself and looks numbers up without checking that it found that very one. Its inline
		// functions hold their numbers too, so a second lookup of ours beside it would not reach them: the table itself is
		// what must be right. An explicit instantiation may name a private member, which is how it is reached here.
		template <auto Member>
		struct Reach
		{
			friend auto TableMember() { return Member; }
		};
		auto TableMember();
		template struct Reach<&REL::IDDB::m_v0>;

		std::span<Mapping>& Table()
		{
			return const_cast<REL::IDDB*>(static_cast<const REL::IDDB*>(REL::IDDB::GetSingleton()))->*TableMember();
		}

		class Running final : public Game
		{
		public:
			Running() :
				base(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)))
			{
				const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
				const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + static_cast<std::uintptr_t>(dos->e_lfanew));
				auto       section = IMAGE_FIRST_SECTION(nt);
				for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
					MEMORY_BASIC_INFORMATION info{};
					const auto               at = base + section->VirtualAddress;
					constexpr DWORD READ = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
					if (section->Misc.VirtualSize != 0 && VirtualQuery(reinterpret_cast<const void*>(at), &info, sizeof(info)) == sizeof(info) && info.State == MEM_COMMIT &&
						(info.Protect & READ) != 0 && (info.Protect & PAGE_GUARD) == 0) {
						sections.emplace_back(section->VirtualAddress, section->VirtualAddress + section->Misc.VirtualSize);
					}
				}
				for (const auto& one : Table()) {
					addresses.push_back(static_cast<std::uint32_t>(one.offset));
				}
				std::ranges::sort(addresses);
				const auto twice = std::ranges::unique(addresses);
				addresses.erase(twice.begin(), twice.end());
			}

			std::optional<std::uint32_t> Find(std::uint32_t a_id) const override
			{
				const auto table = Table();
				const auto it = std::ranges::lower_bound(table, a_id, {}, &Mapping::id);
				return it != table.end() && it->id == a_id ? std::optional{ static_cast<std::uint32_t>(it->offset) } : std::nullopt;
			}

			std::uint32_t Length(std::uint32_t a_at) const override
			{
				const auto it = std::ranges::upper_bound(addresses, a_at);
				return it == addresses.end() ? 0 : *it - a_at;
			}

			std::uint32_t Unwind(std::uint32_t a_at) const override
			{
				DWORD64    image = 0;
				const auto first = RtlLookupFunctionEntry(base + a_at, &image, nullptr);
				if (!first || image != base || first->BeginAddress != a_at) {
					return 0;
				}
				// One laid out in several pieces that follow each other is taken whole.
				auto end = first->EndAddress;
				while (const auto next = RtlLookupFunctionEntry(base + end, &image, nullptr)) {
					const auto info = Bytes(next->UnwindData, 1);
					if (next->BeginAddress != end || info.empty() || (info[0] >> 3 & UNW_FLAG_CHAININFO) == 0) {
						break;
					}
					end = next->EndAddress;
				}
				return end - a_at;
			}

			std::span<const std::uint8_t> Bytes(std::uint32_t a_at, std::uint32_t a_size) const override
			{
				for (const auto& [begin, end] : sections) {
					if (a_at >= begin && a_at < end) {
						return end - a_at >= a_size ? std::span{ reinterpret_cast<const std::uint8_t*>(base + a_at), a_size } : std::span<const std::uint8_t>{};
					}
				}
				return {};
			}

			std::uint64_t Base() const override { return base; }

		private:
			std::uintptr_t                                       base;
			std::vector<std::pair<std::uint32_t, std::uint32_t>> sections;   // what can be read, begin and end
			std::vector<std::uint32_t>                           addresses;  // the library's, sorted
		};

		std::optional<Running> running;  // only on an experimental version
		Report                 report;

		// The lookup answers from a table of ours from here on, the file's with the numbers this family lacks put in.
		void Extend()
		{
			static std::vector<Mapping> table;
			const auto                  file = Table();
			table.assign(file.begin(), file.end());
			for (const auto& [id, at] : report.added) {
				const auto it = std::ranges::lower_bound(table, id, {}, &Mapping::id);
				if (it != table.end() && it->id == id) {
					it->offset = at;
				} else {
					table.insert(it, Mapping{ id, at });
				}
			}
			Table() = table;
		}
	}

	bool Allowed(const GameVersions::Version& a_game)
	{
		const auto support = GameVersions::SupportOf(a_game);
		if (support == GameVersions::Support::kTested) {
			return true;
		}
		if (Table().empty()) {
			REX::WARN("Engine check: the Address Library file is of a kind this check can't read");
			return false;
		}
		running.emplace();
		report = Run(*running, GameVersions::FamilyOf(a_game));
		for (const auto& line : Lines(report)) {
			if (line.warn) {
				REX::WARN("{}", line.text);
			} else {
				REX::INFO("{}", line.text);
			}
		}
		if (support != GameVersions::Support::kExperimental || !report.MayRun()) {
			return false;
		}
		if (!report.added.empty()) {
			Extend();
		}
		return true;
	}

	bool Experimental()
	{
		return running.has_value();
	}

	bool On(Feature a_feature)
	{
		return !running || report.On(a_feature);
	}

	std::span<const std::uint8_t> CodeAt(std::uintptr_t a_function)
	{
		if (!running) {
			return {};
		}
		return Body(*running, static_cast<std::uint32_t>(a_function - running->Base()));
	}

	bool Holds(std::uintptr_t a_function, std::size_t a_offset, std::size_t a_size)
	{
		return running && a_offset + a_size <= running->Length(static_cast<std::uint32_t>(a_function - running->Base()));
	}
}
