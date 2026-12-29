#include "oldgame/Activate.h"

#include <mutex>
#include <set>
#include <shared_mutex>
#include <string>

namespace OldGame::Activate
{
	namespace
	{
		// In TESNPC's table (ID 1261646, +2CB9DE8), read in both games' code: 40 Activate (+5B6050, ID 131472) and
		// 60 GetActivateText (+5B6FE0, ID 205117), which puts "name\nverb" in the string and says there is one.
		constexpr std::size_t ACTIVATE = 0x40;
		constexpr std::size_t ACTIVATE_TEXT = 0x60;

		using ActivateFn = bool (*)(RE::TESForm*, RE::TESObjectREFR*, RE::TESObjectREFR*, RE::TESBoundObject*, std::int32_t);
		using TextFn = bool (*)(RE::TESBoundObject*, RE::TESObjectREFR*, RE::BSString&);

		std::uintptr_t table = 0;  // the one written, main thread only
		ActivateFn     ownActivate = nullptr;
		TextFn         ownText = nullptr;

		// The game asks from inside its frame, where the core's lock may be held elsewhere, so this has a lock of its own.
		std::shared_mutex       lock;
		std::set<std::uint32_t> standIns;

		bool Ours(const RE::TESObjectREFR* a_ref)
		{
			if (!a_ref) {
				return false;
			}
			const std::shared_lock l{ lock };
			return standIns.contains(a_ref->GetFormID());
		}

		bool OnActivate(RE::TESForm* a_this, RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_by, RE::TESBoundObject* a_object, std::int32_t a_count)
		{
			return !Ours(a_ref) && ownActivate(a_this, a_ref, a_by, a_object, a_count);
		}

		bool OnText(RE::TESBoundObject* a_this, RE::TESObjectREFR* a_ref, RE::BSString& a_text)
		{
			if (!Ours(a_ref)) {
				return ownText(a_this, a_ref, a_text);
			}
			const char* name = a_ref->GetDisplayFullName();
			a_text.Set(name ? name : "", 0);  // 0: as long as it is
			return true;
		}
	}

	void Add(std::uint32_t a_id, RE::TESForm& a_base)
	{
		{
			const std::unique_lock l{ lock };
			standIns.insert(a_id);
		}
		const auto its = *reinterpret_cast<const std::uintptr_t*>(&a_base);
		if (table == its) {
			return;
		}
		if (table != 0) {
			REX::WARN("Old game: stand-in {:08X}'s base form has another virtual table, so the game still offers to talk to it", a_id);
			return;
		}
		const auto activate = its + sizeof(void*) * ACTIVATE;
		const auto text = its + sizeof(void*) * ACTIVATE_TEXT;
		ownActivate = *reinterpret_cast<const ActivateFn*>(activate);
		ownText = *reinterpret_cast<const TextFn*>(text);
		REL::WriteSafeData(activate, reinterpret_cast<std::uintptr_t>(&OnActivate));
		REL::WriteSafeData(text, reinterpret_cast<std::uintptr_t>(&OnText));
		table = its;
		REX::INFO("Old game: the use key leaves stand-ins alone from here on");
	}

	void Remove(std::uint32_t a_id)
	{
		const std::unique_lock l{ lock };
		standIns.erase(a_id);
	}

	void Clear()
	{
		const std::unique_lock l{ lock };
		standIns.clear();
	}
}
