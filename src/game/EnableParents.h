#pragma once

#include "game/ConsoleQueue.h"
#include "game/DisabledParents.h"
#include "game/EnableChain.h"
#include "game/FoundDead.h"
#include "game/Official.h"
#include "game/StoryShare.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <vector>

// Switching on a reference a friend's game has on (EnableChain.h says why a parent, and which, and when none). Main thread
// only, but for OnDataReady.
namespace EnableParents
{
	// The reference's enable parent as the engine finds it (+565490: from ExtraEnableStateParent's handle, or, while that
	// is not set yet, from the parent's form id the reference keeps), into a_out; returns a_out.
	inline constexpr REL::ID GET_ENABLE_PARENT{ 2202691 };
	// ExtraEnableStateParent's flags byte (EnableChain::OPPOSITE), after BSExtraData's 0x18 bytes; its parent's handle
	// follows at +0x1C.
	inline constexpr std::size_t FLAGS_AT = 0x18;
	// ExtraEnableStateChildren (type 0x37): the references a parent switches, a BSSimpleList of handles after BSExtraData's
	// 0x18 bytes: the first handle at +0x18, then the next node at +0x20, each node a handle and the next node at +8 (as
	// its destructor, +2A52A0, lets them go).
	inline constexpr std::size_t CHILDREN_AT = 0x18;
	inline constexpr std::size_t CHILD_NODE_NEXT = 0x8;
	inline constexpr std::uint32_t MAX_CHILDREN_COUNTED = 4096;  // a count past the cap is enough; a broken list ends here
	// g_BGSSaveLoadGame (+32A85A8; see SaveGuard.cpp) and BGSSaveLoadGame::GetChangeFlags(std::uint32_t* out, TESForm*)
	// (+BECA80): the change flags our save keeps for the form (0 if it has no record), into out; returns out. TESForm's
	// AddChange (+311840) sets them through +BEC970; Enable and Disable set CHANGE_FORM_FLAGS (bit 0) on the reference, and
	// so does much else (EnableChain::CHANGE_FORM_FLAGS): only for the log, and for a parent whose plugin state isn't known.
	inline constexpr REL::ID SAVE_LOAD_GAME{ 2697789 };
	inline constexpr REL::ID GET_CHANGE_FLAGS{ 2227900 };

	// The references loaded with the game's data (kGameDataReady, before any save is loaded), and of them those that were
	// off then: off as their plugins have them (the record's Initially Disabled flag), the others on. Sorted. Only the
	// persistent references are loaded with the data: every enable parent in Fallout4.esm is (616 off, 394 on); a
	// temporary one is loaded with its cell, and its plugin's state isn't known (EnableChain::PluginState::kUnknown).
	struct LoadedWithData
	{
		std::vector<std::uint32_t> all;
		std::vector<std::uint32_t> off;
	};

	inline LoadedWithData& Loaded()
	{
		static LoadedWithData lists;
		return lists;
	}

	// The lists are whole: stored (release) by OnDataReady's thread after its last write to them, loaded (acquire) by
	// PluginStateOf before its first read, so the main thread never reads them half made. Set once, never cleared; never
	// set if the forms couldn't be read.
	inline std::atomic<bool>& Ready()
	{
		static std::atomic<bool> ready{ false };
		return ready;
	}

	// Takes the lists above, once: a later message would find the states a save gave them. At kGameDataReady, on the
	// game's loading thread (not the main one): written once, before any session, published by Ready(), and read only
	// after it, on the main thread. Another F4SE plugin's kGameDataReady handler that runs before ours and switches
	// references off would make them read as off in their plugins; only one of the game's own files' references
	// (Official::IsOfficialThroughout) is ever switched on through it.
	inline void OnDataReady()
	{
		static std::atomic<bool> taken{ false };
		if (taken.exchange(true)) {
			return;
		}
		const auto start = std::chrono::steady_clock::now();
		auto&      lists = Loaded();
		const auto& [map, lock] = RE::TESForm::GetAllForms();
		RE::BSAutoReadLock l{ lock };
		if (!map) {
			REX::WARN("EnableParents: no forms to read which references are off in their plugins");
			return;
		}
		for (const auto& [id, form] : *map) {
			const auto ref = form ? form->As<RE::TESObjectREFR>() : nullptr;
			if (!ref) {
				continue;
			}
			lists.all.push_back(id);
			if (ref->IsDisabled()) {
				lists.off.push_back(id);
			}
		}
		std::ranges::sort(lists.all);
		std::ranges::sort(lists.off);
		Ready().store(true, std::memory_order_release);
		const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
		REX::INFO("EnableParents: {} references loaded with the game's data, {} of them off in their plugins (read in {:.1f} ms)", lists.all.size(),
			lists.off.size(), ms);
	}

	// kUnknown too until the lists are whole (Ready).
	inline EnableChain::PluginState PluginStateOf(std::uint32_t a_id)
	{
		if (!Ready().load(std::memory_order_acquire)) {
			return EnableChain::PluginState::kUnknown;
		}
		const auto& lists = Loaded();
		if (!std::ranges::binary_search(lists.all, a_id)) {
			return EnableChain::PluginState::kUnknown;
		}
		return std::ranges::binary_search(lists.off, a_id) ? EnableChain::PluginState::kOff : EnableChain::PluginState::kOn;
	}

	// Whether a script of the game's own turns a_ref off somewhere (DisabledParents.h): by the plugin that made it and its
	// form id there, whatever the load order.
	inline bool StoryTurnsOff(const RE::TESObjectREFR* a_ref)
	{
		const auto file = a_ref ? a_ref->GetFile(0) : nullptr;
		return file && DisabledParents::Contains(file->GetFilename(), Official::LocalId(file, a_ref->GetFormID()));
	}

	// Whether the only scripts of the game's own that turn a_ref off are its own reset script (DisabledParents::RESETS).
	inline bool OnlyReset(const RE::TESObjectREFR* a_ref)
	{
		const auto file = a_ref ? a_ref->GetFile(0) : nullptr;
		return file && DisabledParents::OnlyReset(file->GetFilename(), Official::LocalId(file, a_ref->GetFormID()));
	}

	// Whether an official plugin that makes or changes a_ref (made by one, as Official::IsOfficialForm has checked) is one
	// DisabledParents.h wasn't made from (DisabledParents::COVERED: the workshop add-ons weren't installed where it was):
	// the table says nothing of what that file's scripts turn off. Another plugin changing it (the Unofficial Patch) is
	// not asked about: no table covers a mod's scripts, and up to 0.29.6 that refused every parent such a plugin touched.
	inline bool NotCovered(const RE::TESObjectREFR* a_ref)
	{
		const auto files = a_ref ? a_ref->sourceFiles.array : nullptr;
		if (!files) {
			return true;
		}
		for (std::uint32_t i = 0; i < files->size(); ++i) {
			const auto file = (*files)[i];
			if (!file) {
				return true;
			}
			if (Official::IsOfficialFile(file) && !DisabledParents::Covers(file->GetFilename())) {
				return true;
			}
		}
		return false;
	}

	// a_ref's enable parent (null if none, none found, or deleted) and whether the link is the opposite way.
	inline RE::NiPointer<RE::TESObjectREFR> ParentOf(RE::TESObjectREFR* a_ref, bool& a_opposite)
	{
		a_opposite = false;
		const auto extra = a_ref && a_ref->extraList ? a_ref->extraList->GetByType(RE::EXTRA_DATA_TYPE::kEnableStateParent) : nullptr;
		if (!extra) {
			return nullptr;
		}
		a_opposite = (*(reinterpret_cast<const std::uint8_t*>(extra) + FLAGS_AT) & EnableChain::OPPOSITE) != 0;
		static REL::Relocation<RE::ObjectRefHandle* (*)(RE::TESObjectREFR*, RE::ObjectRefHandle*)> getParent{ GET_ENABLE_PARENT };
		RE::ObjectRefHandle handle;
		getParent(a_ref, &handle);
		auto parent = handle.get();
		if (parent && parent->IsDeleted()) {
			return nullptr;
		}
		return parent;
	}

	// Calls a_each with the handle of each reference a_parent switches here (its ExtraEnableStateChildren), up to
	// MAX_CHILDREN_COUNTED of them; returns how many.
	template <class F>
	std::uint32_t ForEachChild(RE::TESObjectREFR* a_parent, F&& a_each)
	{
		const auto extra = a_parent && a_parent->extraList ? a_parent->extraList->GetByType(RE::EXTRA_DATA_TYPE::kEnableStateChildren) : nullptr;
		if (!extra) {
			return 0;
		}
		const auto    at = reinterpret_cast<const std::uint8_t*>(extra) + CHILDREN_AT;
		std::uint32_t count = 0;
		const auto    one = [&](const std::uint8_t* a_handle) {
			if (*reinterpret_cast<const std::uint32_t*>(a_handle) != 0) {
				++count;
				a_each(*reinterpret_cast<const RE::ObjectRefHandle*>(a_handle));
			}
		};
		one(at);
		for (auto node = *reinterpret_cast<const std::uint8_t* const*>(at + 0x8); node && count < MAX_CHILDREN_COUNTED;
			node = *reinterpret_cast<const std::uint8_t* const*>(node + CHILD_NODE_NEXT)) {
			one(node);
		}
		return count;
	}

	// How many references a_parent switches here (its ExtraEnableStateChildren), up to MAX_CHILDREN_COUNTED.
	inline std::uint32_t ChildrenOf(RE::TESObjectREFR* a_parent)
	{
		return ForEachChild(a_parent, [](const RE::ObjectRefHandle&) {});
	}

	// How many characters of a story (FoundDead::IsStoryCharacter: unique, essential or in a quest's alias) a_parent switches
	// here, directly or through the markers under it (a child that is itself a parent switches its own as it goes on), down
	// MAX_DEPTH levels. A child the engine can't find here (its handle no longer names a reference), a level past MAX_DEPTH
	// or more than MAX_CHILDREN_COUNTED references in all count as one each: nothing says they aren't. Story characters are
	// persistent references, loaded with the game's data, so they are in their parent's list whether their cell is loaded or
	// not. Read only with everyone on their own story (EnableChain::Link::storyCharacters).
	inline std::uint32_t StoryCharactersUnder(RE::TESObjectREFR* a_parent)
	{
		std::uint32_t                                 story = 0;
		std::uint32_t                                 seen = 0;
		std::vector<RE::NiPointer<RE::TESObjectREFR>> level{ RE::NiPointer<RE::TESObjectREFR>{ a_parent } };
		for (std::size_t depth = 0; !level.empty(); ++depth) {
			if (depth >= EnableChain::MAX_DEPTH) {
				return story + 1;
			}
			std::vector<RE::NiPointer<RE::TESObjectREFR>> next;
			for (const auto& parent : level) {
				seen += ForEachChild(parent.get(), [&](const RE::ObjectRefHandle& a_handle) {
					auto child = a_handle.get();
					if (!child) {
						++story;
						return;
					}
					if (const auto actor = child->As<RE::Actor>(); actor && FoundDead::IsStoryCharacter(WorldSync::DescribeStory(actor))) {
						++story;
					}
					if (child.get() != a_parent && child->extraList && child->extraList->HasType(RE::EXTRA_DATA_TYPE::kEnableStateChildren)) {
						next.push_back(std::move(child));
					}
				});
				if (seen >= MAX_CHILDREN_COUNTED) {
					return story + 1;
				}
			}
			level = std::move(next);
		}
		return story;
	}

	// How many characters a_parent switches here, directly or through the markers under it (down MAX_DEPTH levels, at most
	// MAX_CHILDREN_COUNTED references), that a quest of the game's own that never ran here needs alive to start
	// (WorldSync::QuestWaitingToStart: Automatron's caravan's Porter and Hurtz). A reference not found here counts as none.
	inline std::uint32_t WaitingForStartUnder(RE::TESObjectREFR* a_parent)
	{
		std::uint32_t                                 waiting = 0;
		std::uint32_t                                 seen = 0;
		std::vector<RE::NiPointer<RE::TESObjectREFR>> level{ RE::NiPointer<RE::TESObjectREFR>{ a_parent } };
		for (std::size_t depth = 0; !level.empty() && depth < EnableChain::MAX_DEPTH && seen < MAX_CHILDREN_COUNTED; ++depth) {
			std::vector<RE::NiPointer<RE::TESObjectREFR>> next;
			for (const auto& parent : level) {
				seen += ForEachChild(parent.get(), [&](const RE::ObjectRefHandle& a_handle) {
					auto child = a_handle.get();
					if (!child) {
						return;
					}
					if (const auto actor = child->As<RE::Actor>(); actor && WorldSync::QuestWaitingToStart(actor)) {
						++waiting;
					}
					if (child.get() != a_parent && child->extraList && child->extraList->HasType(RE::EXTRA_DATA_TYPE::kEnableStateChildren)) {
						next.push_back(std::move(child));
					}
				});
			}
			level = std::move(next);
		}
		return waiting;
	}

	// What our save records as changed on a_ref (all of them, CHANGE_FORM_FLAGS among them); EnableChain::CHANGES_UNKNOWN
	// when the game's save bookkeeping isn't there.
	inline std::uint32_t ChangeFlags(RE::TESObjectREFR* a_ref)
	{
		static REL::Relocation<void**>                                                 game{ SAVE_LOAD_GAME };
		static REL::Relocation<std::uint32_t* (*)(void*, std::uint32_t*, RE::TESForm*)> getChangeFlags{ GET_CHANGE_FLAGS };
		if (!*game) {
			return EnableChain::CHANGES_UNKNOWN;
		}
		std::uint32_t flags = 0;
		getChangeFlags(*game, &flags, a_ref);
		return flags;
	}

	// What switching a_ref on takes here (EnableChain::Decide over its chain of enable parents).
	inline EnableChain::Plan Plan(RE::TESObjectREFR* a_ref, bool a_sharedStory)
	{
		std::array<EnableChain::Link, EnableChain::MAX_DEPTH + 1> links{};
		std::size_t                                              count = 0;
		RE::TESObjectREFR*                                       at = a_ref;
		RE::NiPointer<RE::TESObjectREFR>                         held;  // keeps the parent being looked at alive
		while (at && count < links.size() && at->extraList && at->extraList->HasType(RE::EXTRA_DATA_TYPE::kEnableStateParent)) {
			bool       opposite = false;
			const auto parent = ParentOf(at, opposite);
			auto&      link = links[count++];
			link.opposite = opposite;
			if (parent) {
				const auto actor = parent->As<RE::Actor>();
				link.parent = parent->GetFormID();
				link.parentOff = parent->IsDisabled();
				// The parent is the game's own if one of its files made it. The child's record names the parent (XESP): a
				// plugin changing it or the parent (the Unofficial Patch) is told in the log, not refused (EnableChain.h).
				link.official = Official::IsOfficialForm(parent.get());
				link.overridden = link.official && !(Official::IsOfficialThroughout(at) && Official::IsOfficialThroughout(parent.get()));
				link.notCovered = link.official && NotCovered(parent.get());
				link.storyTurnsOff = link.official && StoryTurnsOff(parent.get());
				link.resetOnly = link.storyTurnsOff && OnlyReset(parent.get());
				link.plugin = PluginStateOf(link.parent);
				link.changeFlags = ChangeFlags(parent.get());
				link.parentDead = actor && actor->IsDead(false);
				link.children = ChildrenOf(parent.get());
			}
			if (!parent || opposite) {
				break;
			}
			held = parent;
			at = held.get();
		}
		// With everyone on their own story, what the top switches is looked through for characters of a story: it switches
		// every link's below it, with what they switch. Only the top's count is needed (EnableChain::Decide).
		if (!a_sharedStory && count > 0 && count <= EnableChain::MAX_DEPTH && held && links[count - 1].parent == held->GetFormID()) {
			links[count - 1].storyCharacters = StoryCharactersUnder(held.get());
		}
		// ... and, shared story or not, for characters a quest of ours that never ran here still has to start with (the
		// top switches them all). Read only for a top that is off: one that is on switches nothing more.
		if (count > 0 && count <= EnableChain::MAX_DEPTH && held && links[count - 1].parent == held->GetFormID() && links[count - 1].parentOff) {
			links[count - 1].waitingForStart = WaitingForStartUnder(held.get());
		}
		return EnableChain::Decide(a_ref->GetFormID(), std::span{ links.data(), count }, a_sharedStory);
	}

	// The plan for the log: what was switched on, or why nothing, how many references the chain's parents switch here, and
	// the top's change flags in our save and its state in its plugin (what AsItsPluginLeftIt went by).
	inline std::string Describe(const EnableChain::Plan& a_plan)
	{
		auto text = std::format("{} {:08X}", EnableChain::VerdictName(a_plan.verdict), a_plan.target);
		if (a_plan.verdict == EnableChain::Verdict::kUnofficial && StoryShare::SharesPluginOf(a_plan.target)) {
			text += " (that plugin's stories are shared: it stays off here while it is on for the friend)";
		}
		if (a_plan.overridden) {
			text += " (a plugin outside the game's own files changes a link of its chain)";
		}
		if (a_plan.atTop) {
			const auto flags = a_plan.changeFlags == EnableChain::CHANGES_UNKNOWN ? std::string{ "not known" } : std::format("{:08X}", a_plan.changeFlags);
			const auto plugin = a_plan.plugin == EnableChain::PluginState::kOff ? "yes" : a_plan.plugin == EnableChain::PluginState::kOn ? "no" : "not known";
			text += std::format(" ({} references under its enable parents here, at most {}; its change flags in our save {}, off in its plugin: {})",
				a_plan.children, EnableChain::MAX_CHILDREN, flags, plugin);
		}
		return text;
	}

	// Switches a_ref on as the plan for it says (through the console, as a command typed there: kept in saves like the
	// friend's enable was in theirs); returns the plan, which says what was switched on, or why nothing.
	inline EnableChain::Plan SwitchOn(RE::TESObjectREFR* a_ref, bool a_sharedStory)
	{
		const auto plan = Plan(a_ref, a_sharedStory);
		if (EnableChain::SwitchesOn(plan)) {
			ConsoleQueue::Run(std::format("{:08X}.enable", plan.target));
		}
		return plan;
	}
}
