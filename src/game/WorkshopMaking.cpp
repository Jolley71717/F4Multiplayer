#include "game/WorkshopShared.h"

// WorkshopSync's part for making a friend's piece here: whether it may be made, the copy made, and the world WorkshopApply works on.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// What workshop mode can build: furniture, walls, lights, containers, crops, turrets... A
		// message from another player is untrusted, so bases the workshop never places (explosions,
		// hazards, projectiles, unique NPCs) are refused: they would go off, or persist, in our save. Nor a power
		// armor frame (WorkshopApply::Shared): no copy of one, and ours stays where it is when a friend moves theirs.
		static_assert(ActorTemplates::SLOTS == Protocol::IDENTITY_TEMPLATES, "TESActorBaseData::templateForms, one per template use flag");

		// An actor form as ActorTemplates reads it: an NPC (its turret or robot keywords, its own or its race's, and its
		// templates), a leveled actor list (its entries), or anything else. None when no form is under the id.
		// The keyword the engine's own workshop code knows an armor rack by (+37DCD0, ID 2194898, reads it off this default
		// object): found by the object's name, which the engine files it under as it starts, so no address of ours. Null
		// without the add-on's data: nothing is a rack then, and the log says so once. Any thread, once the game's data is loaded.
		RE::BGSKeyword* RackKeyword()
		{
			static std::atomic<RE::BGSKeyword*> known{ nullptr };
			static std::atomic<bool>            said{ false };
			if (const auto keyword = known.load()) {
				return keyword;
			}
			const auto object = RE::TESForm::GetFormByEditorID<RE::BGSDefaultObject>(ArmorRacks::KEYWORD_OBJECT);
			const auto keyword = object ? object->GetForm<RE::BGSKeyword>() : nullptr;
			if (keyword) {
				known.store(keyword);
			}
			if (!said.exchange(true)) {
				REX::INFO("WorkshopSync: armor racks: {}", keyword ? std::format("known by the keyword {:08X}", keyword->GetFormID()) :
				                                            object  ? std::string{ "the game's data names no keyword for them: not shared" } :
				                                                      std::string{ "the game has no default object for them: not shared" });
			}
			return keyword;
		}

		ArmorRacks::Marks MarksOf(const RE::TESNPC& a_npc)
		{
			ArmorRacks::Marks marks{ .turret = a_npc.HasApplicableKeywordString("ActorTypeTurret"), .robot = a_npc.HasApplicableKeywordString("ActorTypeRobot") };
			if (const auto keyword = RackKeyword()) {
				const auto race = a_npc.GetFormRace();
				marks.rack = static_cast<const RE::BGSKeywordForm&>(a_npc).HasKeyword(keyword) || (race && static_cast<const RE::BGSKeywordForm*>(race)->HasKeyword(keyword));
			}
			return marks;
		}

		std::optional<ActorTemplates::Form> TemplateFormOf(std::uint32_t a_id, ArmorRacks::Asked a_asked)
		{
			const auto form = RE::TESForm::GetFormByID(a_id);
			if (!form) {
				return std::nullopt;
			}
			ActorTemplates::Form out;
			if (const auto npc = form->As<RE::TESNPC>()) {
				out.kind = ActorTemplates::Form::Kind::kNpc;
				out.builds = ArmorRacks::Says(MarksOf(*npc), a_asked);
				out.useFlags = npc->actorData.templateUseFlags.underlying();
				out.baseTemplate = npc->baseTemplateForm ? npc->baseTemplateForm->GetFormID() : 0;
				if (npc->templateForms) {
					for (std::size_t i = 0; i < ActorTemplates::SLOTS; ++i) {
						out.slots[i] = npc->templateForms[i] ? npc->templateForms[i]->GetFormID() : 0;
					}
				}
			} else if (const auto list = form->As<RE::TESLevCharacter>()) {
				out.kind = ActorTemplates::Form::Kind::kList;
				LeveledEntries::Each(list->leveledLists, list->baseListCount, [&](const auto& entry) {
					out.entries.push_back(entry.form ? entry.form->GetFormID() : 0);  // 0: judged unknown, so the list is no
				});
			}
			return out;
		}

		// Whether an actor base is a turret or a robot, its template chain followed (ActorTemplates::Builds).
		ActorTemplates::Verdict TurretChain(std::uint32_t a_base)
		{
			return ActorTemplates::Builds(a_base, [](std::uint32_t a_id) { return TemplateFormOf(a_id, ArmorRacks::Asked::kPieces); });
		}

		// Whether an actor base is a turret, robots left out: a turret is a piece of the settlement like any other, handed over,
		// moved, stored and scrapped as one. A robot can be a settler with a job or a companion, so it stays its builder's own.
		bool IsTurretBase(std::uint32_t a_base)
		{
			return ActorTemplates::Builds(a_base, [](std::uint32_t a_id) { return TemplateFormOf(a_id, ArmorRacks::Asked::kTurrets); }).builds;
		}

		// Whether a base is an armor rack's (ArmorRacks.h).
		bool IsRackBase(const RE::TESForm* a_base)
		{
			return a_base && a_base->Is(RE::ENUM_FORM_ID::kNPC_) && RackKeyword() &&
			       ActorTemplates::Builds(a_base->GetFormID(), [](std::uint32_t a_id) { return TemplateFormOf(a_id, ArmorRacks::Asked::kRacks); }).builds;
		}

		// ...and a reference our copy of a friend's one. Any thread (IsCopy).
		bool IsRackCopy(const RE::TESObjectREFR& a_ref) { return a_ref.As<RE::Actor>() && ArmorRacks::Shut(IsCopy(&a_ref), IsRackBase(a_ref.GetObjectReference())); }

		// An actor that is no turret: a settler, a companion, a robot, an armor rack. The base asked is the one it is reported under (a
		// templated turret's own base is made at runtime).
		bool NoTurretActor(const RE::TESObjectREFR& a_ref) { return a_ref.As<RE::Actor>() && !IsTurretBase(BaseIdOf(a_ref)); }

		// Why an NPC base is no piece workshop mode builds, for the "not placing" line: its race, its default template and the
		// traits template, and where the chain's verdict came from.
		std::string WhyNoTurret(const RE::TESBoundObject& a_base)
		{
			const auto npc = a_base.As<RE::TESNPC>();
			if (!npc) {
				return {};
			}
			const auto race = npc->GetFormRace();
			const auto traits = npc->templateForms ? npc->templateForms[ActorTemplates::TRAITS_SLOT] : nullptr;
			const auto chain = TurretChain(a_base.GetFormID());
			return std::format(" (race {:08X}, template {:08X}, traits template {:08X}, template flags {:04X}, unique={}: {} at {:08X})", race ? race->GetFormID() : 0,
				npc->baseTemplateForm ? npc->baseTemplateForm->GetFormID() : 0, traits ? traits->GetFormID() : 0, npc->actorData.templateUseFlags.underlying(), npc->IsUnique(),
				ActorTemplates::WhyName(chain.why), chain.decidedAt);
		}

		bool Buildable(const RE::TESBoundObject* a_base)
		{
			using T = RE::ENUM_FORM_ID;
			switch (a_base->GetFormType()) {
			case T::kSTAT:
			case T::kSCOL:
			case T::kMSTT:
			case T::kACTI:
			case T::kCONT:
			case T::kDOOR:
			case T::kLIGH:
			case T::kTERM:
			case T::kMISC:
			case T::kFLOR:
			case T::kTREE:
				return true;
			case T::kFURN:
				return WorkshopApply::Shared(true, Equipment::IsPowerArmorFrame(a_base));
			case T::kNPC_: {
				// Workshop mode builds turrets (and, with Automatron, robots); any other actor from a workshop
				// message is someone placing creatures or people on us. Those keywords are the race's (a
				// turret's own record has none), so the race's count too; a templated turret takes its race and keywords from
				// its template, followed by ActorTemplates (TurretChain).
				const auto npc = static_cast<const RE::TESNPC*>(a_base);
				return !npc->IsUnique() && a_base->GetFormID() != 0x00000007 && TurretChain(a_base->GetFormID()).builds;
			}
			default:
				return false;
			}
		}

		// A friend named something that is no workbench here as the workbench of their build or scrap: a
		// door, a vendor's chest, a building. Dropped, and the first of each said in the log.
		void RefuseAnchor(const Protocol::WorkshopItem& a_item, const RE::TESObjectREFR* a_anchor)
		{
			++anchorRefused;
			if (badAnchorsWarned.size() >= MAX_BAD_ANCHORS_WARNED) {
				badAnchorsWarned.clear();
			}
			if (badAnchorsWarned.insert(a_item.workshop).second) {
				const auto base = a_anchor ? a_anchor->GetObjectReference() : nullptr;
				REX::WARN("WorkshopSync: player {} named {:08X} (base {:08X}) as a workbench; it is none here, so their {} of {:08X} is dropped", a_item.playerId, a_item.workshop,
					base ? base->GetFormID() : 0, a_item.op == Protocol::WorkshopOp::kScrapped ? "scrap" : "build", a_item.refId);
			}
		}

		// Whether the piece stands within its workbench's reach (the bench is known to be loaded here).
		bool InReach(const Protocol::WorkshopItem& a_item)
		{
			const auto workshop = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.workshop);
			if (!workshop) {
				return false;
			}
			const RE::NiPoint3 at{ a_item.position[0], a_item.position[1], a_item.position[2] };
			return workshop->data.location.GetDistance(at) <= BUILD_REACH;
		}

		// Whether a container base holds things of its own (a bureau, a locker with loot): a new reference of it is made full.
		bool ComesStocked(const RE::TESBoundObject* a_base)
		{
			const auto container = a_base ? a_base->As<RE::TESObjectCONT>() : nullptr;
			return container && container->numContainerObjects != 0;
		}

		// A container just made of a base that comes stocked (ComesStocked) emptied here and now, as the workshop builds one:
		// its list made first (a reference never read has none, and the engine fills it from its base's container the first
		// time it is read, as an open does: the rig's container-contents check reads it so), then every stack taken out with
		// the engine's own RemoveItem (InventoryStacks), a quest's item left. Not the console's removeallitems: by all the rig
		// shows it empties the reference a moment after it is called (InventoryStacks.h), so what goes in right after it went
		// with it: the session's loot shown in a friend's copy as it is made (the book, BuiltHolders), or a friend's first put
		// at the host's piece of their build. A friend's toolbox copy held the host's 9 rounds and showed none as its menu
		// opened (the rig, 2026-11-28). How many stacks went. Main thread.
		std::uint32_t EmptyNow(RE::TESObjectREFR& a_ref)
		{
			MainThread::Assert("WorkshopSync::EmptyNow");
			const WorldSync::OwnContainerWork ourWork;  // what the base came with was never the machine's or the session's
			if (!a_ref.inventoryList) {
				std::uint32_t count = 0;
				a_ref.GetItemCount(count, RE::TESForm::GetFormByID(0x0000000F), false);  // any read makes the list
			}
			const auto emptied = InventoryStacks::RemoveAllBut(&a_ref, [](RE::TESBoundObject*, RE::ExtraDataList* a_extra) { return InventoryStacks::QuestItem(a_extra); });
			if (!a_ref.inventoryList) {
				REX::WARN("WorkshopSync: {:08X} still has no inventory list after a read: emptied with the engine's RemoveAllItems instead (its base's list made, then cleared)", a_ref.GetFormID());
				InventoryStacks::MoveAll(&a_ref);
			}
			return emptied;
		}

		// Whether a copy of the piece may stand here (see WorkshopApply::Placeable).
		WorkshopApply::Placeable CanPlace(const Protocol::WorkshopItem& a_item)
		{
			const auto base = RE::TESForm::GetFormByID<RE::TESBoundObject>(a_item.base);
			const bool wire = IsWire(base) && a_item.wire;  // a wire is drawn from its shape: one without is nothing to draw
			if (base && Equipment::IsPowerArmorFrame(base)) {
				++unplaceable;
				return WorkshopApply::Placeable::kFrame;
			}
			if (!base || (!wire && !Buildable(base))) {
				++unplaceable;
				if (unplaceableBases.size() < 64 && unplaceableBases.insert(a_item.base).second) {
					REX::INFO("WorkshopSync: not placing player {}'s {:08X}: its base {:08X} is {}{}", a_item.playerId, a_item.refId, a_item.base,
						base ? base->GetFormTypeString() : "not in this game", base ? WhyNoTurret(*base) : std::string{});
				}
				return WorkshopApply::Placeable::kNo;
			}
			// A container the workshop builds starts empty; one whose base holds things of its own (a bureau) would
			// be loot, ours on opening the copy (and again on every rescue from it): its copy is emptied (Empty).
			if (ComesStocked(base)) {
				if (stockedBases.insert(base->GetFormID()).second) {
					REX::INFO("WorkshopSync: container {:08X} comes with things in it: its copies are emptied", base->GetFormID());
				}
				return WorkshopApply::Placeable::kStocked;
			}
			return WorkshopApply::Placeable::kYes;
		}

		// Whether a copy of a_base starts its scripts (BaseScriptRules::OnlyBookkeeping, read from the base's data). A copy is
		// another game's piece: the bookkeeping script on it would count it in our game's settlement too (its resources, a
		// settler's bed or job, its damage), where the game that built it already counts it. Any other script is the piece's
		// own working, and starts as before: a trap fires, a weapon rack takes a weapon (RackDisplays finds the rack), a door
		// or a gate opens, a mod's object works.
		bool CopyStartsScripts(const RE::TESBoundObject& a_base)
		{
			if (IsRackBase(&a_base)) {
				return false;  // its script opens the inventory at a press, blocked or not (ArmorRacks.h)
			}
			const auto names = BaseScripts::Of(&a_base);
			if (!names || !BaseScriptRules::OnlyBookkeeping(*names)) {
				return true;
			}
			if (inertBases.insert(a_base.GetFormID()).second) {
				REX::INFO("WorkshopSync: {:08X} carries only the settlement's bookkeeping script ({}): its copies start no scripts", a_base.GetFormID(),
					BaseScriptRules::BOOKKEEPING);
			}
			return false;
		}

		// An actor in the player's faction (rank 0), so it doesn't fire on us; nothing for any other piece.
		void ToPlayersSide(const RE::TESObjectREFR& a_ref)
		{
			if (a_ref.As<RE::Actor>()) {
				ConsoleQueue::Run(std::format("{:08X}.addtofaction {:08X} 0", a_ref.GetFormID(), SaveStrays::STAND_IN_FACTION));
			}
		}

		std::optional<Copy> Create(const Protocol::WorkshopItem& a_item, Scripts a_scripts)
		{
			const auto cell = CellFor(a_item);
			const auto base = RE::TESForm::GetFormByID<RE::TESBoundObject>(a_item.base);
			if (!cell || !base) {
				return std::nullopt;
			}
			RE::NEW_REFR_DATA data;
			data.location = { a_item.position[0], a_item.position[1], a_item.position[2] };
			data.direction = { a_item.rotation[0], a_item.rotation[1], a_item.rotation[2] };
			data.object = base;
			data.interior = cell->IsInterior() ? cell : nullptr;
			data.world = cell->IsInterior() ? nullptr : cell->worldSpace;
			data.clearStillLoadingFlag = true;
			// CreateReferenceAtLocation (+2E5110) sends the script init (+5050C0, TESInitScriptEvent, which binds the scripts:
			// +10EB930) only when initializeScripts (+0x6C) is set (+2E59B9). The workshop's own build makes its piece with it
			// at 0 (+392540, ID 2195118) and starts the scripts once, at placement: MakeReferenceStatic (+38C3B0) calls +5050C0
			// for a new piece (+38C51B). The host's piece for a friend does the same (its finish's static step, under
			// NewItemScope), so it gets one start, not two. A copy starts them here, unless its base carries only the
			// bookkeeping script (CopyStartsScripts). What the engine starts on its own whatever this says: a leveled actor's
			// (+309B10, at +30A1D1).
			data.initializeScripts = a_scripts == Scripts::kByData && CopyStartsScripts(*base);
			const auto handle = EngineRefs::CreateReferenceAtLocation(data);
			const auto ref = handle.get();
			if (!ref) {
				return std::nullopt;
			}
			++(data.initializeScripts ? scriptsAtCreate : (a_scripts == Scripts::kAtFinish ? scriptsAtFinish : copiesWithoutScripts));
			if (const auto scale = RemoteEdits::ScaleToApply(a_item, 1.0f)) {
				ref->SetScale(*scale);
			}
			if (a_item.wire && IsWire(base)) {
				ShapeWire(*ref, *a_item.wire);
			}
			// A turret or robot the game builds is the settlement's, on the players' side, through its
			// workbench's scripts; a copy has none of that and would fire on us. It goes in the player's
			// faction (rank 0: rank 1 marks a stand-in, SaveStrays::StandInFaction). Not the host's own piece made for a friend:
			// its finish gives it to the workbench's scripts, as workshop mode does.
			if (a_scripts != Scripts::kAtFinish) {
				ToPlayersSide(*ref);
			}
			return MakeCopy(handle, Clock::now());
		}

		// Defined with the shared workshop below.
		void WireKeyAsk(RE::TESObjectREFR& a_copy, bool a_store);

		UnlinkedPiece::Link LinkOf(const RE::TESObjectREFR& a_ref, const RE::TESObjectREFR& a_bench)
		{
			const auto bench = BenchOf(a_ref);
			return !bench ? UnlinkedPiece::Link::kNone : bench == &a_bench ? UnlinkedPiece::Link::kThisBench : UnlinkedPiece::Link::kOtherBench;
		}

		// Whether the reference, as it stands here, is in the workbench's build area.
		RemoteEdits::Verdict AreaOf(const RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench)
		{
			const auto area = BuildAreaState(a_bench);
			const bool inArea = (area == RemoteEdits::BuildArea::kLoaded || area == RemoteEdits::BuildArea::kPartlyLoaded) &&
			                    RE::Workshop::IsLocationWithinBuildableArea(a_bench, a_ref.data.location);
			return RemoteEdits::ScrapReach(area, inArea, a_bench.data.location.GetDistance(a_ref.data.location));
		}

		// Whether a piece of the world is that workbench's here, or loose and may be taken in (UnlinkedPiece.h). a_base: what
		// the other game says it is (0: it names none).
		UnlinkedPiece::Judgement JudgePiece(RE::TESObjectREFR& a_ref, RE::TESObjectREFR& a_bench, std::uint32_t a_base)
		{
			const auto           base = a_ref.GetObjectReference();
			const auto           extra = a_ref.extraList.get();
			UnlinkedPiece::Facts facts;
			facts.link = LinkOf(a_ref, a_bench);
			facts.sameBase = base && (a_base == 0 || BaseIdOf(a_ref) == a_base);
			facts.piece = base && !a_ref.As<RE::Actor>() && Buildable(base);
			if (facts.link == UnlinkedPiece::Link::kNone && facts.sameBase && facts.piece) {
				facts.quest = extra && extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
				facts.switched = extra && extra->HasType(RE::EXTRA_DATA_TYPE::kEnableStateParent);
				facts.sameSpace = SpaceOf(a_bench.GetParentCell()) != 0 && SpaceOf(a_bench.GetParentCell()) == SpaceOf(a_ref.GetParentCell());
				facts.canScrap = CanScrap(a_ref);
				facts.area = AreaOf(a_ref, a_bench);
			}
			return UnlinkedPiece::Judge(facts);
		}

		// A piece of the world itself (the junk a settlement starts with) that its player scrapped: it goes
		// from our world too. False until it's loaded here (or, while its workbench's build-area volumes
		// aren't, until they are). Only what workshop mode could have scrapped: named with a real workbench,
		// in that workbench's cell or worldspace and inside its build area, the same object (base) as theirs,
		// something the game lets a player scrap, and nothing alive, a quest's, switched by an enable parent
		// or with a script on it (the same pieces the host's own walk leaves alone, WhyNotScrapped). What our
		// copy holds goes to our copy of the workbench first, as the game's own scrap does: their scrap gave
		// them its contents, ours would have vanished with it (a dresser we keep our stash in).
		//
		// Under the shared-workshop rule the host's world decides for its settlements' own pieces (a pre-placed crop, bed or
		// pump, linked to the workbench): what the host's game scrapped or stored of them is taken out here in full, script
		// or no script (SharedWorkshop::OnWorldScrapped, TakeOutHostsPiece), never while our player holds it in workshop mode.
		bool TryScrapWorldRef(const Protocol::WorkshopItem& a_item)
		{
			if (!CellFor(a_item)) {
				return false;
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.refId);
			if (!ref) {
				return false;  // its cell isn't loaded yet
			}
			if (ref->IsDisabled() || ref->IsDeleted()) {
				return true;
			}
			const auto workshop = SaveGuard::LookUp<RE::TESObjectREFR>(a_item.workshop);
			if (!IsWorkbenchAnchor(workshop)) {
				RefuseAnchor(a_item, workshop);
				return true;
			}
			const auto base = ref->GetObjectReference();
			const auto extra = ref->extraList.get();
			const bool quest = extra && extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
			const bool switched = extra && extra->HasType(RE::EXTRA_DATA_TYPE::kEnableStateParent);
			// Why it is left standing here, said for the first few (a pre-placed crop the host stored stayed in the friend's
			// game for a week before anyone knew which test refused it).
			const char* why = nullptr;
			bool        takeOut = false;
			if (!base || base->GetFormID() != a_item.base) {
				why = "not the same object here";
			} else if (ref->As<RE::Actor>() || !Buildable(base)) {
				why = "not a piece workshop mode builds or scraps";
			} else if (quest) {
				why = "a quest holds it";
			} else if (switched) {
				why = "an enable parent switches it";
			} else if (SpaceOf(workshop->GetParentCell()) != SpaceOf(ref->GetParentCell())) {
				why = "not in its workbench's cell or worldspace";
			} else if (!WorldPieceEditApplies(a_item, *workshop, false)) {
				why = "our player owns this settlement, and the one who scrapped it was not at it";
			} else {
				// The host's game's report of a piece linked here to the very workbench it names: its settlement's own piece.
				const auto link = LinkOf(*ref, *workshop);
				const bool hostsReport = HostsReport(a_item.playerId);
				const bool hostsPiece = hostsReport && link == UnlinkedPiece::Link::kThisBench;
				switch (SharedWorkshop::OnWorldScrapped(hostsReport, link, CanScrap(*ref), hostsPiece && EngineCanStore(*ref), HasScripts(ref))) {
				case SharedWorkshop::WorldScrapped::kNotScrappable:
					why = "the game doesn't let a player scrap it";
					break;
				case SharedWorkshop::WorldScrapped::kScripted:
					why = "a script is on it (a crop, a bed: this game's workshop scripts count it, and would not be told), and it is not the host's settlement's own piece";
					break;
				case SharedWorkshop::WorldScrapped::kTakeOut:
					takeOut = true;
					break;
				case SharedWorkshop::WorldScrapped::kSwitchOff:
					break;
				}
			}
			if (why) {
				++scrapRefused;
				static std::uint32_t logged = 0;
				if (logged++ < 16) {
					REX::INFO("WorkshopSync: a friend's scrap (or store) of {:08X} (base {:08X}) is not applied here: {}", a_item.refId, a_item.base, why);
				}
				return true;
			}
			switch (AreaOf(*ref, *workshop)) {
			case RemoteEdits::Verdict::kWait:
				scrapsDeferred.insert(a_item.refId);
				return false;
			case RemoteEdits::Verdict::kRefuse:
				++scrapRefused;
				return true;
			default:
				break;
			}
			if (Held(*ref)) {
				// In our player's hands in workshop mode: the engine's drop would link it to the workbench and count it again, a
				// loose piece too. Once it is put down (RetryPutDown).
				scrapsDeferred.insert(a_item.refId);
				scrapsHeld.Note(a_item.refId);
				return false;
			}
			Gifts::ContainerGoing(ref->GetFormID());  // our copies of the gifts in it leave it first: none goes to the workbench
			if (HoldsItems(ref)) {
				InventoryStacks::MoveAll(ref, workshop);  // as ScrapReference gives the workbench a piece's contents, now
				REX::INFO("WorkshopSync: a friend scrapped {:08X}; what it held here went to workbench {:08X}", ref->GetFormID(), workshop->GetFormID());
			}
			if (takeOut) {
				TakeOutHostsPiece(*ref, *workshop);
			} else {
				ref->Disable();
			}
			++worldScrapped;
			return true;
		}

		bool ScrapWorldRef(const Protocol::WorkshopItem& a_item)
		{
			if (!TryScrapWorldRef(a_item)) {
				return false;
			}
			scrapsDeferred.erase(a_item.refId);
			return true;
		}

		void DiscardCopy(const Copy& a_copy)
		{
			EngineWorld world;
			world.Discard(a_copy);
		}

		bool SpotLoaded(const Protocol::WorkshopItem& a_item)
		{
			EngineWorld world;
			return world.Loaded(a_item);
		}

		// Tries again what waits in, or next to, a cell that just attached (in line with the rest: a cell
		// can bring up hundreds).
		void TryPendingNear(const WorkshopCells::Where& a_cell)
		{
			inbox.Retry(inbox.Pending().Near(a_cell));
		}

		// Tries again the scraps that wait for one of the references of a cell that just attached,
		// whatever cell they were filed under. A scrap tells where its player's piece stood when they
		// scrapped it: if they had moved it first, maybe cells from where ours stands, and a reference
		// that isn't persistent can't be looked up, to find where ours stands, until its cell loads.
		void TryPendingScrapsIn(std::uint32_t a_cell)
		{
			if (!inbox.Pending().WaitsForRefs()) {
				return;
			}
			const auto cell = RE::TESForm::GetFormByID<RE::TESObjectCELL>(a_cell);
			if (!cell || !cell->IsAttached()) {
				return;
			}
			std::vector<Key> keys;
			{
				const RE::BSAutoLock l{ cell->spinLock };
				for (const auto& ref : cell->references) {
					if (ref && Protocol::IsShareableRef(ref->GetFormID())) {
						const auto waiting = inbox.Pending().For(ref->GetFormID());
						keys.insert(keys.end(), waiting.begin(), waiting.end());
					}
				}
			}
			inbox.Retry(keys);
		}
	}
}
