#include "game/WorkshopShared.h"

#include "game/WorkshopSync.h"

// WorkshopSync's part for a friend's repair of one of our pieces: paid from the workbench, done here and answered.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// ---- A friend's repair of one of our pieces (WorkshopDamage.h) ------------------------------------

		// An applied answer names the piece repaired (no applied answer that names nothing decodes); a refusal names nothing.
		void AnswerRepair(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why)
		{
			const bool applied = a_why == Protocol::WorkshopAnswer::Why::kApplied;
			if (waitedRefusals.Said(a_request, a_why)) {
				SendAnswer(a_request, a_why, 0);
				return;
			}
			waitedRefusals.Note(a_request, a_why);
			++(applied ? requestsServed : requestsRefused);
			if (applied || a_why == Protocol::WorkshopAnswer::Why::kFailed) {
				served.Ran(a_request, a_why, applied ? a_request.target : 0);  // asked again, it is answered so: paid once
			}
			REX::INFO("WorkshopSync: player {}'s request {} (repair) at workbench {:08X}: {}{}", a_request.playerId, a_request.seq, a_request.workshop, Protocol::Name(a_why),
				applied ? std::format(", repaired {:08X}", a_request.target) : std::string{});
			if (answersLost) {
				REX::INFO("WorkshopSync: player {}'s request {} answered, the answer not sent (wsmode lose: a lost answer)", a_request.playerId, a_request.seq);
				return;
			}
			SendAnswer(a_request, a_why, applied ? a_request.target : 0);
		}

		// What builds a piece (the engine's own lookup: read-only, null if nothing does).
		RE::BGSConstructibleObject* RecipeOf(RE::TESObjectREFR& a_piece)
		{
			using func_t = RE::BGSConstructibleObject* (*)(RE::TESObjectREFR*);
			static REL::Relocation<func_t> getRecipe{ WORKSHOP_GET_RECIPE };
			return a_piece.GetObjectReference() ? getRecipe(&a_piece) : nullptr;
		}

		WorkshopDamage::Facts RepairFactsOf(const Protocol::WorkshopRequest& a_request)
		{
			WorkshopDamage::Facts facts;
			const auto            bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			const auto            target = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
			facts.benchKnown = IsWorkbenchAnchor(bench);
			facts.hostOwned = facts.benchKnown && HostsBench(bench);
			facts.benchOpened = facts.benchKnown && WorkshopDataOf(bench) != nullptr;
			facts.editAllowed = WaitingServed::MayEdit(a_request, EditAllowed()) && repairsOn;
			// As for a scrap, though the engine's repair reads the workbench off the piece: nothing of ours is tried on one
			// settlement while the host's workshop mode is busy at another.
			facts.otherBenchOpen = OpenMenus::Open(OpenMenus::Menu::kWorkshop) && OpenBench() != 0 && OpenBench() != a_request.workshop;
			facts.targetKnown = target && !target->IsDeleted() && !target->IsDisabled();
			// Only a piece built (made at runtime): one the settlement came with (a plugin's) is the destructibles sync's, whose
			// copies in other games never mend, so a repair of it here would leave the games apart.
			facts.targetAtBench = facts.targetKnown && bench && target != bench && Protocol::IsRuntimeRef(target->GetFormID()) && AtBench(*target, *bench) && !IsCopy(target) &&
			                      !IsWorkbenchAnchor(target) && !IsWire(target->GetObjectReference());
			// Of actors only a turret (Repairable), and only what a recipe builds: the cost is read from it. The engine fills the map GetRecipe reads once the game's data is loaded
			// (and again at each game reset), not when workshop mode first runs: a host who just launched can price a repair.
			facts.targetRepairable = facts.targetAtBench && WorkshopDamage::Repairable(true, RecipeOf(*target) != nullptr, target->As<RE::Actor>() != nullptr, TurretOf(*target) != nullptr);
			facts.targetLoaded = facts.targetKnown && target->Get3D() != nullptr;  // the repair loads the model again and resets its animation
			facts.targetHeld = facts.targetKnown && InHostsHands(*target);
			facts.damaged = facts.targetKnown && NeedsRepair(*target);
			// Where to ask whether the settlement is loaded: at the piece, or, with the piece gone, at the workbench (so a gone
			// piece is answered "no such piece", not "not loaded").
			const RE::TESObjectREFR* at = facts.targetKnown ? target : facts.benchKnown ? bench : nullptr;
			Protocol::WorkshopItem   spot;
			spot.workshop = a_request.workshop;
			if (at) {
				spot.position[0] = at->data.location.x;
				spot.position[1] = at->data.location.y;
				spot.position[2] = at->data.location.z;
			}
			facts.benchLoaded = facts.benchKnown && SpotLoaded(spot);
			return facts;
		}

		// A friend's repair request, as it comes (OnRequest): refused at once when it can't be, else done at the next frame.
		void TakeRepair(const Protocol::WorkshopRequest& a_request)
		{
			if (const auto why = WorkshopDamage::Refusal(RepairFactsOf(a_request))) {
				if (*why == Protocol::WorkshopAnswer::Why::kBenchUnopened && unopenedTold.insert(a_request.workshop).second) {
					Hud::Notify(Text::Get("workshop.shared.host_open_bench_repair"));  // as for a build: the host opens the workshop once
				}
				AnswerRepair(a_request, *why);
				return;
			}
			if (making.size() >= SharedWorkshop::MAX_PENDING) {
				AnswerRepair(a_request, Protocol::WorkshopAnswer::Why::kHostBusy);
				return;
			}
			making.push_back({ a_request, {}, Clock::now() });
		}

		float RepairMult()
		{
			const auto settings = RE::GameSettingCollection::GetSingleton();
			const auto setting = settings ? settings->GetSetting("fWorkshopRepairComponentMult") : nullptr;
			return setting && setting->GetType() == RE::Setting::SETTING_TYPE::kFloat ? setting->GetFloat() : 0.1f;
		}

		// What the workbench holds, as the cost rules read it: each item's count over its stacks, and for junk the components
		// one of it scraps into. a_looseOf: the loose item of every component seen, in the junk and in the cost.
		std::vector<WorkshopDamage::Held> BenchHolds(RE::TESObjectREFR& a_bench, const std::vector<WorkshopDamage::Cost>& a_cost, std::map<std::uint32_t, std::uint32_t>& a_looseOf)
		{
			const auto loose = [&](RE::TESForm* a_form) {
				if (const auto component = a_form ? a_form->As<RE::BGSComponent>() : nullptr) {
					a_looseOf[component->GetFormID()] = component->scrapItem ? component->scrapItem->GetFormID() : 0;
				}
			};
			for (const auto& line : a_cost) {
				loose(RE::TESForm::GetFormByID(line.form));
			}
			std::vector<WorkshopDamage::Held> out;
			const auto                        list = a_bench.inventoryList;
			if (!list) {
				return out;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& item : list->data) {
				if (!item.object) {
					continue;
				}
				WorkshopDamage::Held held;
				held.item = item.object->GetFormID();
				for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
					held.count += stack->count;
				}
				if (const auto misc = item.object->As<RE::TESObjectMISC>(); misc && misc->componentData) {
					for (auto& part : *misc->componentData) {
						if (part.first && part.second.i > 0) {
							held.parts.emplace_back(part.first->GetFormID(), part.second.i);
							loose(part.first);
						}
					}
				}
				if (held.count > 0) {
					out.push_back(std::move(held));
				}
			}
			return out;
		}

		// A payment's changes done to the workbench (takes first, then the spare parts put back loose). What was done.
		std::string PayFromBench(RE::TESObjectREFR& a_bench, const WorkshopDamage::Payment& a_payment)
		{
			std::string log;
			for (const auto& [item, count] : a_payment.changes) {
				const auto object = RE::TESForm::GetFormByID<RE::TESBoundObject>(item);
				if (!object || count == 0) {
					continue;
				}
				const auto n = static_cast<std::int32_t>((std::min<std::int64_t>)(count < 0 ? -count : count, 0x7FFFFFFF));
				if (count < 0) {
					RE::TESObjectREFR::RemoveItemData data{ object, n };
					a_bench.RemoveItem(data);
				} else {
					a_bench.AddObjectToContainer(object, {}, n, nullptr, RE::ITEM_REMOVE_REASON::kNone);
				}
				log += std::format("{}{}{} of {:08X}", log.empty() ? "" : ", ", count < 0 ? "-" : "+", n, item);
			}
			return log.empty() ? std::string{ "nothing" } : log;
		}

		RepairBill BillOf(const RE::BGSConstructibleObject& a_recipe, RE::TESObjectREFR& a_bench)
		{
			RepairBill                        bill;
			std::vector<WorkshopDamage::Cost> lines;
			if (a_recipe.requiredItems) {
				for (auto& line : *a_recipe.requiredItems) {
					if (line.first && line.second.i > 0) {
						lines.push_back({ line.first->GetFormID(), static_cast<std::uint32_t>(line.second.i) });
					}
				}
			}
			bill.cost = WorkshopDamage::RepairCost(lines, RepairMult());
			const auto holds = BenchHolds(a_bench, bill.cost, bill.looseOf);
			bill.payment = WorkshopDamage::Pay(holds, bill.cost, bill.looseOf);
			return bill;
		}

		// A friend's repair of one of our pieces: checked again now, the cost worked out as workshop mode's Repair does (each
		// line of the piece's recipe times fWorkshopRepairComponentMult, one at least) and taken from this workbench alone
		// (the shared pile: never the host's pockets, and never a friend's), then the engine's own repair of the piece.
		// Nothing is taken unless all of it can be, and nothing is kept for a piece the engine left wrecked. The mended piece
		// is told to the friends as any damage is (SendDamage).
		void ServeRepair(const Protocol::WorkshopRequest& a_request)
		{
			MainThread::Assert("WorkshopSync::ServeRepair");
			const ServingScope serving;
			if (const auto why = WorkshopDamage::Refusal(RepairFactsOf(a_request))) {
				AnswerRepair(a_request, *why);
				return;
			}
			const RE::NiPointer<RE::TESObjectREFR> target{ SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target) };
			const RE::NiPointer<RE::TESObjectREFR> bench{ SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop) };
			if (!target || !bench) {
				AnswerRepair(a_request, Protocol::WorkshopAnswer::Why::kNoSuchPiece);
				return;
			}
			const auto recipe = RecipeOf(*target);
			if (!recipe) {
				AnswerRepair(a_request, Protocol::WorkshopAnswer::Why::kNotWorkshopItem);
				return;
			}
			const auto  bill = BillOf(*recipe, *bench);
			const auto& cost = bill.cost;
			const auto& payment = bill.payment;
			const auto  base = target->GetObjectReference();
			if (!payment) {
				++repairsUnpaid;
				std::string wanted;
				for (const auto& line : cost) {
					wanted += std::format("{}{} of {:08X}", wanted.empty() ? "" : ", ", line.count, line.form);
				}
				REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X} not repaired for player {}'s request {}: the workbench lacks the cost ({})", a_request.target,
					base ? base->GetFormID() : 0, a_request.workshop, a_request.playerId, a_request.seq, wanted);
				AnswerRepair(a_request, Protocol::WorkshopAnswer::Why::kNoMaterials);
				return;
			}
			LinkLoose(*target, *bench);  // the engine's repair reads the workbench off the piece
			const auto paid = PayFromBench(*bench, *payment);
			Storage::BenchChanged(a_request.workshop);
			using repair_t = void (*)(RE::TESObjectREFR&);
			static REL::Relocation<repair_t> repair{ WORKSHOP_REPAIR };
			{
				const HighlightOff highlightOff{ *target };  // the repair may give the piece another 3D than the outline holds
				repair(*target);
			}
			if (const auto turret = TurretOf(*target); turret && TurretIsDown(*turret) && !TurretIsGone(*turret)) {
				// The engine's repair raises a turret it finds essential-down or unconscious; one at no health otherwise is healed here,
				// so a workbench that paid is never left with it down.
				REX::INFO("WorkshopSync: the engine's repair left our turret {:08X} down: healed", a_request.target);
				HealTurret(*turret);
			}
			const bool whole = !NeedsRepair(*target);
			// Workshop::Repair (+37DD40, ID 2194899) takes nothing itself and says nothing of how it went: a piece it left wrecked
			// is answered kFailed, and what was paid for it goes back to the workbench whole (WorkshopDamage::Refund).
			std::string refunded;
			if (!whole) {
				refunded = PayFromBench(*bench, WorkshopDamage::Refund(*payment));
				Storage::BenchChanged(a_request.workshop);
				++repairsRefunded;
			}
			++repairsServed;
			REX::INFO("WorkshopSync: our {:08X} (base {:08X}) at workbench {:08X} repaired for player {}'s request {}: paid {}{} | repaired{}", a_request.target,
				base ? base->GetFormID() : 0, a_request.workshop, a_request.playerId, a_request.seq, paid,
				payment->lost != 0 ? std::format(" ({} spare parts with no loose item lost)", payment->lost) : std::string{},
				whole ? std::string{} : std::format(" (the engine left it wrecked: refunded {})", refunded));
			AnswerRepair(a_request, whole ? Protocol::WorkshopAnswer::Why::kApplied : Protocol::WorkshopAnswer::Why::kFailed);
		}
	}
}
