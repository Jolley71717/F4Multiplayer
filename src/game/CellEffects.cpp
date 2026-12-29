#include "game/CellEffects.h"

#include "game/CellEffect.h"
#include "game/HookChain.h"

#include <array>
#include <atomic>
#include <cstring>
#include <format>
#include <mutex>

namespace CellEffects
{
	namespace
	{
		constexpr std::size_t CALL_STUB = 14;  // what a write_call<5> takes of the trampoline (sites sharing a hook share it)

		// BSTempEffectDebris's constructor: the effect, its cell, its lifetime, the model's path, whose it is, where and how
		// it stands, its two speeds, its scale and three switches. All but the cell are only handed on.
		using DebrisFn = void* (*)(void*, RE::TESObjectCELL*, float, const char*, RE::TESObjectREFR*, const RE::NiPoint3*, const void*, const RE::NiPoint3*, const RE::NiPoint3*, float, bool, bool, bool);
		// TaskQueueInterface::QueueNodeAttach: the queue, the model, the node and two switches.
		using AttachFn = void (*)(void*, RE::NiAVObject*, RE::NiNode*, bool, bool);

		DebrisFn originalDebris = nullptr;
		AttachFn originalAttach = nullptr;

		// An explosion's two passes over its cell's physics world. The second's answer isn't read by its one caller.
		using StrikeFn = void (*)(RE::TESObjectREFR*);
		using ReachFn = bool (*)(RE::TESObjectREFR*);
		StrikeFn originalStrike = nullptr;
		ReachFn  originalReach = nullptr;

		// The hooks run on whichever thread makes the effect (a script's, a job's, the main one).
		std::atomic<bool>          debrisInstalled{ false };
		std::atomic<bool>          particleInstalled{ false };
		std::atomic<std::uint32_t> debrisLeftOut{ 0 };
		std::atomic<std::uint32_t> particlesLeftOut{ 0 };
		std::atomic<bool>          strikeInstalled{ false };
		std::atomic<bool>          reachInstalled{ false };
		std::atomic<std::uint32_t> blastsLeftOut{ 0 };
		std::mutex                 blastLock;
		CellEffect::Blasts         blasts;  // under blastLock

		// The cell the way the effects read it.
		CellEffect::Cell FactsOf(const RE::TESObjectCELL* a_cell)
		{
			CellEffect::Cell cell{ .present = a_cell != nullptr };
			const auto       node = a_cell && a_cell->loadedData ? reinterpret_cast<const std::uint8_t*>(a_cell->loadedData->cell3D.get()) : nullptr;
			if (!node) {
				return cell;
			}
			cell.has3D = true;
			std::memcpy(&cell.children, node + CellEffect::CHILD_COUNT, sizeof(cell.children));
			if (cell.children > CellEffect::EFFECTS_CHILD) {
				const void* const* children = nullptr;
				std::memcpy(&children, node + CellEffect::CHILDREN, sizeof(children));
				cell.node = children && children[CellEffect::EFFECTS_CHILD];
			}
			return cell;
		}

		const char* LastLogged(std::uint32_t a_count)
		{
			return a_count == CellEffect::LOGGED ? " (the last one logged; net status counts them)" : "";
		}

		void* DebrisHook(void* a_effect, RE::TESObjectCELL* a_cell, float a_lifetime, const char* a_model, RE::TESObjectREFR* a_ref, const RE::NiPoint3* a_at, const void* a_rotation,
			const RE::NiPoint3* a_velocity, const RE::NiPoint3* a_spin, float a_scale, bool a_first, bool a_second, bool a_third)
		{
			if (CellEffect::LeavesOut(FactsOf(a_cell))) {
				const auto count = debrisLeftOut.fetch_add(1, std::memory_order_relaxed) + 1;
				if (count <= CellEffect::LOGGED) {
					REX::INFO("CellEffects: debris of {:08X} left out: its cell {:08X} isn't loaded here, which crashed the game{}", a_ref ? a_ref->GetFormID() : 0, a_cell->GetFormID(), LastLogged(count));
				}
				a_cell = nullptr;
			}
			return originalDebris(a_effect, a_cell, a_lifetime, a_model, a_ref, a_at, a_rotation, a_velocity, a_spin, a_scale, a_first, a_second, a_third);
		}

		void AttachHook(void* a_queue, RE::NiAVObject* a_model, RE::NiNode* a_node, bool a_first, bool a_second)
		{
			if (a_node) {
				originalAttach(a_queue, a_model, a_node, a_first, a_second);
				return;
			}
			const auto count = particlesLeftOut.fetch_add(1, std::memory_order_relaxed) + 1;
			if (count <= CellEffect::LOGGED) {
				REX::INFO("CellEffects: an effect is hung nowhere: its cell wasn't loaded here when it was made, which crashed the game{}", LastLogged(count));
			}
		}

		// Whether this explosion's pass is skipped, counted once for each explosion.
		bool SkipBlast(const RE::TESObjectREFR* a_explosion)
		{
			const auto cell = a_explosion->parentCell;
			if (!CellEffect::SkipsBlast(cell != nullptr, cell && cell->GetbhkWorld())) {
				return false;
			}
			const auto             id = a_explosion->GetFormID();
			const std::scoped_lock lock{ blastLock };
			if (blasts.New(id)) {
				const auto count = blastsLeftOut.fetch_add(1, std::memory_order_relaxed) + 1;
				if (count <= CellEffect::LOGGED) {
					REX::INFO("CellEffects: explosion {:08X} strikes nothing: its cell {:08X} isn't loaded here, which crashed the game{}", id, cell->GetFormID(), LastLogged(count));
				}
			}
			return true;
		}

		void StrikeHook(RE::TESObjectREFR* a_explosion)
		{
			if (!SkipBlast(a_explosion)) {
				originalStrike(a_explosion);
			}
		}

		bool ReachHook(RE::TESObjectREFR* a_explosion)
		{
			return !SkipBlast(a_explosion) && originalReach(a_explosion);
		}

		// One of an explosion's passes: its one call goes through a_hook.
		template <class Fn>
		bool InstallBlast(const CellEffect::Site& a_site, std::uint64_t a_pass, const char* a_name, Fn a_hook, Fn& a_original)
		{
			const auto site = HookChain::Site(a_site.id, a_site.offset, REL::ID(a_pass).address());
			const auto found = HookChain::AtCall(site, REL::ID(a_pass).address());
			if (!HookChain::Note(found, a_name)) {
				REX::WARN("{} isn't called where 1.11.240 calls it (another plugin's patch?); left as it is, so an explosion in a cell that isn't loaded can still crash the game", a_name);
				return false;
			}
			a_original = reinterpret_cast<Fn>(found.target);
			REL::GetTrampoline().write_call<5>(site, a_hook);
			return true;
		}

		// Both calls of the debris's constructor, all or none: they share one original.
		bool InstallDebris()
		{
			const REL::ID                                                          target{ CellEffect::DEBRIS_CONSTRUCTOR };
			std::array<std::uintptr_t, CellEffect::DEBRIS_SITES.size()>    at{};
			std::array<HookChain::Found, CellEffect::DEBRIS_SITES.size()> found{};
			for (std::size_t i = 0; i < at.size(); ++i) {
				at[i] = HookChain::Site(CellEffect::DEBRIS_SITES[i].id, CellEffect::DEBRIS_SITES[i].offset, target.address());
				found[i] = HookChain::AtCall(at[i], target.address());
			}
			if (!HookChain::Common(found)) {
				REX::WARN("CellEffects: debris isn't made where 1.11.240 makes it (another plugin's patch?); left as it is, so a robot crippled in a cell that isn't loaded can still crash the game");
				return false;
			}
			for (const auto& one : found) {
				HookChain::Note(one, "CellEffects: a call of the debris's constructor");
			}
			// The original first: another thread can be in the hook as soon as the first call is written.
			originalDebris = reinterpret_cast<DebrisFn>(found[0].target);
			for (const auto site : at) {
				REL::GetTrampoline().write_call<5>(site, &DebrisHook);
			}
			return true;
		}

		bool InstallParticle()
		{
			const auto site = HookChain::Site(CellEffect::PARTICLE_SITE.id, CellEffect::PARTICLE_SITE.offset, REL::ID(CellEffect::NODE_ATTACH).address());
			const auto found = HookChain::AtCall(site, REL::ID(CellEffect::NODE_ATTACH).address());
			if (!HookChain::Note(found, "CellEffects: an effect's attach to its cell")) {
				REX::WARN("CellEffects: an effect isn't hung on its cell where 1.11.240 does it (another plugin's patch?); left as it is, so one in a cell that isn't loaded can still crash the game");
				return false;
			}
			originalAttach = reinterpret_cast<AttachFn>(found.target);
			REL::GetTrampoline().write_call<5>(site, &AttachHook);
			return true;
		}
	}

	bool Install()
	{
		const auto room = [](const char* a_what) {
			if (REL::GetTrampoline().free_size() >= CALL_STUB) {
				return true;
			}
			REX::WARN("CellEffects: no room for the {} hook ({} bytes free); one in a cell that isn't loaded can still crash the game", a_what, REL::GetTrampoline().free_size());
			return false;
		};
		if (!debrisInstalled && room("debris")) {
			debrisInstalled = InstallDebris();
		}
		if (!particleInstalled && room("effect")) {
			particleInstalled = InstallParticle();
		}
		if (!strikeInstalled && room("explosion's strike")) {
			strikeInstalled = InstallBlast<StrikeFn>(CellEffect::STRIKE_SITE, CellEffect::BLAST_STRIKE, "CellEffects: an explosion's strike", &StrikeHook, originalStrike);
		}
		if (!reachInstalled && room("explosion's reach")) {
			reachInstalled = InstallBlast<ReachFn>(CellEffect::REACH_SITE, CellEffect::BLAST_REACH, "CellEffects: an explosion's reach", &ReachHook, originalReach);
		}
		const bool all = debrisInstalled && particleInstalled && strikeInstalled && reachInstalled;
		if (all) {
			REX::INFO("CellEffects: debris, effects and explosions in a cell that isn't loaded are left out");
		}
		return all;
	}

	std::string Describe()
	{
		return std::format("cellEffectGuard={} blastGuard={} debrisLeftOut={} effectsLeftOut={} blastsLeftOut={}", debrisInstalled ? (particleInstalled ? "on" : "debris") : (particleInstalled ? "effects" : "off"),
			strikeInstalled ? (reachInstalled ? "on" : "strike") : (reachInstalled ? "reach" : "off"), debrisLeftOut.load(std::memory_order_relaxed), particlesLeftOut.load(std::memory_order_relaxed), blastsLeftOut.load(std::memory_order_relaxed));
	}
}
