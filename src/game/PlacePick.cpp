#include "game/PlacePick.h"

#include "MainThread.h"
#include "game/HookChain.h"

#include <algorithm>

namespace PlacePick
{
	namespace
	{
		using PlacePickRules::NewPlaceRef;
		using PlacePickRules::PlaceRef;

		constexpr REL::ID     FILL_REF{ PlacePickRules::FILL_REF };  // one reference alias's fill (+675D60)
		constexpr REL::ID     FIND{ PlacePickRules::FIND };          // BGSLocation: its references of a kind (+67AD80)
		constexpr std::size_t CALL_STUB = 14;                        // what a write_call<5> takes of the trampoline

		// BSTArray as the engine has it.
		template <class T>
		struct RawArray
		{
			T*            data;      // 00
			std::uint32_t capacity;  // 08
			std::uint32_t pad0C;     // 0C
			std::uint32_t size;      // 10
			std::uint32_t pad14;     // 14
		};
		static_assert(sizeof(RawArray<PlaceRef>) == sizeof(RE::BSTArray<std::uint32_t>));

		// What the fill asks the place with (+675D60's own, on its stack).
		struct Finder
		{
			RawArray<PlaceRef>*    found;  // 00
			const void*            kind;   // 08
			const RE::BGSRefAlias* alias;  // 10
		};

		using FindFn = std::uint64_t (*)(RE::BGSLocation*, Finder*);
		FindFn            original = nullptr;
		bool              installed = false;
		std::vector<Want> wants;  // the main thread's alone, and so are
		Others            others;

		template <class T, class Array>
		std::span<const T> Read(const Array& a_array)
		{
			const auto& raw = reinterpret_cast<const RawArray<const T>&>(a_array);
			return raw.data ? std::span{ raw.data, raw.size } : std::span<const T>{};
		}

		std::uint64_t FindHook(RE::BGSLocation* a_place, Finder* a_finder)
		{
			const auto result = original(a_place, a_finder);
			// Other quests are filled on other threads too: only a start of ours looks at wants.
			if (MainThread::IsMain() && (!wants.empty() || !others.aliases.empty()) && a_finder && a_finder->found && a_finder->found->data) {
				auto& found = *a_finder->found;
				if (const auto want = std::ranges::find(wants, a_finder->alias, &Want::alias); want != wants.end()) {
					found.size = PlacePickRules::CutTo({ found.data, found.size }, want->ref, want->only);
				} else if (std::ranges::find(others.aliases, a_finder->alias) != others.aliases.end()) {
					found.size = PlacePickRules::LeaveOut({ found.data, found.size }, others.theirs);
				}
			}
			return result;
		}
	}

	bool Install()
	{
		if (installed) {
			return true;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("PlacePick: no room for the hook ({} bytes free); a friend's job or story quest whose marker isn't loaded here can't start until it is", trampoline.free_size());
			return false;
		}
		const auto site = HookChain::Site(FILL_REF.id(), PlacePickRules::FIND_CALL, FIND.address());
		if (!HookChain::Note(HookChain::AtCall(site, FIND.address()), "PlacePick: an alias's fill from its place")) {
			REX::WARN("PlacePick: an alias's fill doesn't ask its place where 1.11.240 does (another plugin's patch?); left as it is, and a friend's job or story quest whose marker isn't loaded here can't start until it is");
			return false;
		}
		original = reinterpret_cast<FindFn>(trampoline.write_call<5>(site, &FindHook));
		installed = true;
		return true;
	}

	bool Usable() { return installed; }

	bool Listed(const RE::BGSLocation* a_place, const RE::BGSRefAlias* a_alias, std::uint32_t a_ref)
	{
		if (!a_place || !a_alias || a_alias->fillType != static_cast<std::uint16_t>(RE::BGSRefAlias::FILL_TYPE::kFromAlias)) {
			return false;
		}
		const auto kind = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(a_alias->fillData.data[1]));
		return PlacePickRules::Listed(Read<PlaceRef>(a_place->specialRefs), Read<NewPlaceRef>(a_place->newSpecialRefs), kind, a_ref);
	}

	Scope::Scope(std::vector<Want> a_wants, Others a_others)
	{
		MainThread::Assert("PlacePick::Scope");
		wants = std::move(a_wants);
		others = std::move(a_others);
	}

	Scope::~Scope()
	{
		wants.clear();
		others = {};
	}
}
