#include "game/CopyParts.h"

#include "game/BaseScripts.h"
#include "game/LinkedTargets.h"
#include "game/Papyrus.h"
#include "game/ScriptNames.h"

#include <algorithm>
#include <atomic>

namespace CopyParts
{
	namespace
	{
		// Told once that a call has run, or that the VM dropped it, on one of the VM's threads.
		class Ran final :
			public RE::BSScript::IStackCallbackFunctor
		{
		public:
			explicit Ran(std::function<void()> a_then) :
				then(std::move(a_then))
			{}

			void CallQueued() override {}
			void CallCanceled() override { Tell(); }
			void StartMultiDispatch() override {}
			void EndMultiDispatch() override {}
			void operator()(RE::BSScript::Variable) override { Tell(); }

		private:
			void Tell()
			{
				if (!told.exchange(true)) {
					then();
				}
			}

			std::function<void()> then;
			std::atomic<bool>     told{ false };
		};

		// The copy's bound script object that is SCRIPT or extends it.
		RE::BSTSmartPointer<RE::BSScript::Object> Bound(RE::TESObjectREFR& a_copy)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm) {
				return {};
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), &a_copy);
			if (handle == handles.EmptyHandle()) {
				return {};
			}
			RE::BSTSmartPointer<RE::BSScript::Object>                                                 found;
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				for (auto type = a_object ? a_object->type.get() : nullptr; type; type = type->GetParent()) {
					if (const char* name = type->GetName(); name && ScriptNames::Same(name, SCRIPT)) {
						found = RE::BSTSmartPointer<RE::BSScript::Object>{ a_object };
						return Papyrus::BOUND_DONE;
					}
				}
				return Papyrus::BOUND_NEXT;
			} };
			vm->ForEachBoundObject(handle, visit);
			return found;
		}

		bool Placed(RE::BSScript::Object& a_object)
		{
			const auto placed = Papyrus::Variable(a_object, PLACED);
			return placed && placed->is<bool>() && RE::BSScript::get<bool>(*placed);
		}
	}

	bool Carries(const RE::TESForm* a_base) { return a_base && BaseScripts::Has(a_base, SCRIPT); }

	Facts FactsOf(RE::TESObjectREFR* a_copy)
	{
		Facts facts;
		facts.here = a_copy && !a_copy->IsDeleted() && !a_copy->IsDisabled();
		if (!facts.here) {
			return facts;
		}
		facts.has3D = a_copy->Get3D() != nullptr;
		if (const auto object = Bound(*a_copy)) {
			facts.bound = true;
			facts.placed = Placed(*object);
		}
		return facts;
	}

	bool Give(RE::TESObjectREFR& a_copy, std::function<void()> a_done)
	{
		const auto object = Bound(a_copy);
		if (!object) {
			return false;
		}
		const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> ran{ new Ran(std::move(a_done)) };
		return Papyrus::CallOn(object, ATTACH, [](RE::BSScrapArray<RE::BSScript::Variable>&) {}, ran);
	}

	void Moved(RE::TESObjectREFR& a_copy)
	{
		if (!Carries(a_copy.GetObjectReference())) {
			return;
		}
		if (const auto object = Bound(a_copy); object && Placed(*object)) {
			Papyrus::CallOn(object, MOVED, [](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
				a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 1 };
				a_out[0] = false;
			});
		}
	}

	// From both lists, as a load may bring back one before the other: those linked to the piece (ExtraLinkedRefChildren) and
	// those it links (ExtraLinkedRef).
	std::vector<RE::NiPointer<RE::TESObjectREFR>> Of(RE::TESObjectREFR& a_piece, const std::function<bool(RE::TESObjectREFR&)>& a_isPart)
	{
		std::vector<RE::NiPointer<RE::TESObjectREFR>> parts;
		const auto                                    add = [&](RE::TESObjectREFR* a_ref) {
			if (a_ref && a_ref != &a_piece && a_isPart(*a_ref) && !std::ranges::contains(parts, a_ref, [](const auto& a_part) { return a_part.get(); })) {
				parts.emplace_back(a_ref);
			}
		};
		if (!a_piece.extraList) {
			return parts;
		}
		if (const auto children = a_piece.extraList->GetByType<RE::ExtraLinkedRefChildren>()) {
			for (const auto& child : children->linkedChildren) {
				add(child.REFR.get().get());
			}
		}
		if (const auto links = a_piece.extraList->GetByType<RE::ExtraLinkedRef>()) {
			for (const auto& link : links->linkedRefs) {
				add(LinkedTargets::Target(link));  // never the field itself: it may hold a form ID (LinkedRefs.h; #1276)
			}
		}
		return parts;
	}

	void Unlink(RE::TESObjectREFR& a_piece, RE::TESObjectREFR& a_part)
	{
		std::vector<RE::BGSKeyword*> keywords;  // taken out first: each unlink changes the list
		if (const auto links = a_piece.extraList ? a_piece.extraList->GetByType<RE::ExtraLinkedRef>() : nullptr) {
			for (const auto& link : links->linkedRefs) {
				if (LinkedTargets::TargetId(link) == a_part.GetFormID()) {
					keywords.push_back(link.keyword);
				}
			}
		}
		for (const auto keyword : keywords) {
			a_piece.SetLinkedRef(nullptr, keyword);
		}
		if (LinkedTargets::Linked(a_part, nullptr) == &a_piece) {
			a_part.SetLinkedRef(nullptr, nullptr);
		}
	}
}
