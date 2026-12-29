#include "game/BoneStrengths.h"

#include "game/HookChain.h"

namespace BoneStrengths
{
	namespace
	{
		constexpr REL::ID     INSERT{ 2207568 };  // +6637B0
		constexpr REL::ID     REMOVE{ 2207675 };  // +667430
		constexpr std::size_t CALL_STUB = 14;     // what a write_call<5> takes of the trampoline (calls of one hook share it)
		constexpr std::size_t HOOKS = 3;

		// As the game calls them: the table, the NPC's place in the caller's frame, and for the insert the strength and a place
		// for the entry it made. What they answer is passed on whole.
		using InsertFn = std::uint64_t (*)(void*, RE::TESNPC**, const float*, void*);
		using RemoveFn = std::uint64_t (*)(void*, RE::TESNPC**);
		using ReadFn = float (*)(RE::TESNPC*);
		InsertFn originalInsert = nullptr;
		RemoveFn originalRemove = nullptr;
		ReadFn   originalRead = nullptr;

		Lock lock;

		std::uint64_t InsertHook(void* a_table, RE::TESNPC** a_npc, const float* a_strength, void* a_made)
		{
			return lock.Change([&] { return originalInsert(a_table, a_npc, a_strength, a_made); });
		}

		std::uint64_t RemoveHook(void* a_table, RE::TESNPC** a_npc)
		{
			return lock.Change([&] { return originalRemove(a_table, a_npc); });
		}

		float ReadHook(RE::TESNPC* a_npc)
		{
			return lock.Read([&] { return originalRead(a_npc); });
		}

		std::uintptr_t Expected(Calls a_calls)
		{
			return a_calls == Calls::kInsert ? INSERT.address() : a_calls == Calls::kRemove ? REMOVE.address() : RE::ID::TESNPC::GetFacialBoneMorphIntensity.address();
		}
	}

	bool Install()
	{
		if (originalInsert) {
			return true;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < HOOKS * CALL_STUB) {
			REX::WARN("BoneStrengths: no room for the hooks ({} bytes free); two NPCs made at once can crash the game, as without the mod", trampoline.free_size());
			return false;
		}
		std::array<std::uintptr_t, SITES.size()>   at{};
		std::array<HookChain::Found, SITES.size()> found{};
		std::size_t                                whole = 0;
		for (std::size_t i = 0; i < SITES.size(); ++i) {
			at[i] = HookChain::Site(SITES[i].function, SITES[i].offset, Expected(SITES[i].calls));
			found[i] = HookChain::AtCall(at[i], Expected(SITES[i].calls));
			// The calls of one function share one original: each must reach the same one.
			const auto first = static_cast<std::size_t>(std::ranges::find(SITES, SITES[i].calls, &Site::calls) - SITES.begin());
			whole += found[i].Chains() && found[i].function == found[first].function ? 1 : 0;
		}
		if (whole != SITES.size()) {
			REX::WARN("BoneStrengths: {} of the {} calls to the game's face strength table are not where 1.11.240 has them (another plugin's patch?); none patched, so two NPCs made at once can crash the game, as without the mod",
				SITES.size() - whole, SITES.size());
			return false;
		}
		for (std::size_t i = 0; i < SITES.size(); ++i) {
			HookChain::Note(found[i], "BoneStrengths: a call of the face strength table");
			// The first patch's answer is the original; it is set before any other thread makes an NPC.
			switch (SITES[i].calls) {
			case Calls::kInsert:
				if (const auto was = trampoline.write_call<5>(at[i], &InsertHook); !originalInsert) {
					originalInsert = reinterpret_cast<InsertFn>(was);
				}
				break;
			case Calls::kRemove:
				if (const auto was = trampoline.write_call<5>(at[i], &RemoveHook); !originalRemove) {
					originalRemove = reinterpret_cast<RemoveFn>(was);
				}
				break;
			case Calls::kRead:
				if (const auto was = trampoline.write_call<5>(at[i], &ReadHook); !originalRead) {
					originalRead = reinterpret_cast<ReadFn>(was);
				}
				break;
			}
		}
		REX::INFO("BoneStrengths: the game's face strength table is changed by one thread at a time ({} calls)", SITES.size());
		return true;
	}

	float Of(RE::TESNPC& a_npc)
	{
		return lock.Read([&] { return a_npc.GetFacialBoneMorphIntensity(); });
	}
}
