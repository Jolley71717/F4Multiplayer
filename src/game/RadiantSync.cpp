#include "game/RadiantSync.h"
#include "game/ConsoleQueue.h"
#include "game/OurActs.h"

#include "Config.h"
#include "Text.h"
#include "game/EncounterRunBook.h"
#include "game/GameStop.h"
#include "game/Hud.h"
#include "game/Official.h"
#include "game/Papyrus.h"
#include "game/PlacePick.h"
#include "game/Puppets.h"
#include "game/QuestActors.h"
#include "game/QuestStageLayout.h"
#include "game/QuestStart.h"
#include "game/QuestSync.h"
#include "game/RadiantRules.h"
#include "game/RadiantWaits.h"
#include "game/SaveGuard.h"
#include "game/Spawns.h"
#include "game/StageLog.h"
#include "game/StageRules.h"
#include "game/Story.h"
#include "game/WorldSync.h"

#include <array>
#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>

namespace RadiantSync
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using RadiantRules::Alias;
		using RadiantRules::Answer;
		using RadiantRules::Fill;
		using RadiantRules::Kind;
		using RadiantRules::Run;
		using StageLog::QUEST_RUNNING;

		std::optional<std::pair<std::uint8_t, std::uint32_t>> LocalOf(const RE::TESForm* a_quest);  // below

		// The host's plan's jobs (SetPlanned), by the quest.
		struct PlannedJob
		{
			RadiantRules::Entry              entry;
			std::vector<Protocol::StoryPick> picks;
		};
		std::map<std::uint32_t, PlannedJob> plannedJobs;

		const PlannedJob* PlannedOf(const RE::TESQuest* a_quest)
		{
			const auto it = a_quest && !plannedJobs.empty() ? plannedJobs.find(a_quest->GetFormID()) : plannedJobs.end();
			return it != plannedJobs.end() ? &it->second : nullptr;
		}

		// The game's own quest, or one the host's plan shares.
		bool MayShare(const RE::TESQuest* a_quest) { return Official::IsOfficialForm(a_quest) || PlannedOf(a_quest); }

		// A quest running here that is neither: a mod's job of a run a save or the last session kept, while no plan is here.
		bool AwaitsPlan(std::uint32_t a_quest)
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
			return quest && (quest->data.flags & 1) != 0 && !MayShare(quest);
		}

		// A friend's job that runs here with other targets, once for the run (it is declined: RadiantRules::Book::OnStart).
		void TellDiffers(const RE::TESQuest* a_quest, bool a_attack)
		{
			const char* name = a_quest ? a_quest->GetFullName() : nullptr;
			const auto  plain = RadiantWaits::PlainName(name ? name : "");
			if (RadiantWaits::TellsDiffers(plain, a_attack)) {
				Hud::Notify(Text::Format("story.picks_differ", { { "quest", plain } }));
			}
		}

		// A friend's job this game couldn't start, the game's own or a mod's: that it waits, or that it never will (RadiantWaits::Tell).
		void TellFailed(const RE::TESQuest* a_quest, RadiantWaits::Tell a_tell, bool a_ownRuns)
		{
			const char* name = a_quest ? a_quest->GetFullName() : nullptr;
			const auto  plain = RadiantWaits::PlainName(name ? name : "");
			Hud::Notify(Text::Format(RadiantWaits::TextOf(a_tell, a_ownRuns), { { "quest", plain.empty() ? Text::Get("quest.a_quest") : plain } }));
		}

		// RadiantRules::Takes and Reports for a quest by its runtime form ID: their rows name a quest by its file and its form
		// ID there (Far Harbor's too). A quest the rules can't name (a mod's) has no rows.
		bool TakesOf(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			const auto local = LocalOf(RE::TESForm::GetFormByID<RE::TESQuest>(a_quest));
			return !local || RadiantRules::Takes(local->first, local->second, a_stage);
		}

		bool ReportsOf(std::uint32_t a_quest, std::uint16_t a_stage, bool a_ours)
		{
			const auto local = LocalOf(RE::TESForm::GetFormByID<RE::TESQuest>(a_quest));
			return !local || RadiantRules::Reports(local->first, local->second, a_stage, a_ours);
		}

		// A friend's run started here is running by then, or it isn't shared here (and this game's own run, stopped for
		// theirs, has stopped by then).
		constexpr auto START_TIMEOUT = 10s;
		// TESQuest::data.flags: a quest that can't be started again once it stops.
		constexpr std::uint16_t QUEST_RUN_ONCE = 0x0100;
		constexpr std::size_t MAX_PENDING = 16;
		// A run's stage that is none: its owner's run ended, as an encounter's owner says it (the server relays it as a stage).
		constexpr std::uint16_t RUN_OVER = Encounters::RUN_OVER;
		constexpr std::uint16_t REF_FORCED = static_cast<std::uint16_t>(RE::BGSRefAlias::FILL_TYPE::kForced);
		// BGSBaseAlias::aliasID of an alias that has none.
		constexpr std::uint32_t NO_ALIAS = 0xFFFFFFFF;

		// Run numbers start at this game's start (SerialSeed): a game that restarts never numbers a run as one of its last.
		RadiantRules::Book                     book{ RadiantRules::SerialSeed(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count())) };
		std::uint32_t                          self = 0;
		bool                                   inSession = false;
		std::vector<std::vector<std::uint8_t>> outgoing;
		std::deque<Protocol::RadiantStart>     pending;  // friends' runs to start or compare here, in the order they came
		RadiantWaits::List                     waits;    // friends' runs the game refused to start, asked again later
		RadiantWaits::LivingVictims            victims;  // ... of a death whose victim lived here when they came
		std::set<std::uint32_t>                stopped;  // shared runs' quests seen stopped at the last poll: ended at this one
		std::uint64_t                          session = 0;  // the session welcomed into last (0: none since another server)
		// The runs shared in the world a save loaded (its record), or when the session ended: shared again as they were on the
		// welcome of their session (Adopt), forgotten in another.
		std::optional<RadiantRules::Saved> held;
		std::mutex                         loadLock;  // a load's record comes on its thread
		std::optional<RadiantRules::Saved> loaded;

		std::uint32_t begun = 0;     // runs of ours shared
		std::uint32_t joined = 0;    // friends' runs shared here
		std::uint32_t declined = 0;  // friends' runs left each player's own here
		std::uint32_t sent = 0;      // stages reported under runs
		std::uint32_t taken = 0;     // friends' stages queued here
		std::uint32_t restored = 0;  // runs shared again as they were (a save's record, or after a reconnect)

		// Radiants whose actors are made at runtime (RadiantRules::Entry::spawned). The friends' runs of them shared here
		// (followed: their fills as their game last sent them, the actors by their spawn ids once their game shares them),
		// and the aliases of each forced onto our copies of those (Encounters::RefillsOf, Refill; forgotten with the run).
		// Our runs of such quests: their fills as last sent, sent again when they change (ResendChangedFills). Our run of
		// one left hollow (RadiantRules::HollowJob: a followed run's once the owner's copies are gone, with the session, the
		// owner or a save) and since when nothing stands in for it (SweepHollow).
		RadiantRules::Followed                                             followed;
		std::map<std::uint32_t, std::vector<Encounters::AliasForce>>       forced;
		std::map<std::uint32_t, std::vector<Protocol::RadiantFill>>        sentFills;
		std::map<std::uint32_t, std::uint32_t>                             sentFactions;  // our runs' enemy faction as last sent (ResendChangedFills)
		RadiantRules::HollowClock                                          hollow;
		constexpr std::uint32_t                                            LOGGED = 20;
		std::uint32_t                                                      refilled = 0, refillsFailed = 0, resentFills = 0, unfollowed = 0, hollowRestarted = 0;
		// RefillAliases, for this game's followed radiants and encounters alike: first asks, asks made again (not held when
		// read back, or lost since), aliases read back holding their copies after more than one ask, aliases given up on;
		// and the ForceRefTo calls the script VM ran or cancelled (ForceDone, told on one of its threads).
		std::uint32_t              refillsNew = 0, refillsRetried = 0, refillsHeld = 0, refillsGivenUp = 0, refillsNotTaken = 0;
		std::atomic<std::uint32_t> forceCallsRan{ 0 }, forceCallsCancelled{ 0 };

		// Told once a ForceRefTo call has run (or that the VM cancelled it): counted, for the log of a force that didn't hold.
		class ForceDone final :
			public RE::BSScript::IStackCallbackFunctor
		{
		public:
			void CallQueued() override {}
			void CallCanceled() override
			{
				if (!told.exchange(true)) {
					++forceCallsCancelled;
				}
			}
			void StartMultiDispatch() override {}
			void EndMultiDispatch() override {}
			void operator()(RE::BSScript::Variable) override
			{
				if (!told.exchange(true)) {
					++forceCallsRan;
				}
			}

		private:
			std::atomic<bool> told{ false };
		};

		// Asks made again through the engine's own force (Encounters::ForceWay::kEngine), and polls an ask waited through as
		// the engine would not take a force then (Encounters::ForceOpen).
		std::uint32_t forceDirect = 0, forceWaits = 0, forceWaitsLogged = 0;

		// The followed runs' places (RadiantRules::PlacesOf: the aliases their actors are made at, AlignPlaces): what was
		// asked and moved, and the aliases asked onto the owner's reference, read back holding it after an ask, found with
		// the owner's reference not in memory here, given up on, and this game's own actors moved to the owner's.
		RadiantRules::PlaceBook placeBook;
		std::uint32_t           placesAsked = 0, placesAligned = 0, placesWaiting = 0, placesGivenUp = 0, placeActorsMoved = 0;

		// TESQuest::ForceRefIntoAlias(aliasID, ref) (1.11.240: +66FEB0, ID 2207791): what ReferenceAlias.ForceRefTo's native
		// (+1116D50) jumps to once the quest is enabled and the reference not None, and what the console's
		// ForceRefIntoAlias calls (+5D9B5D) on the game's thread. It finds the alias, leaves it alone if it holds the
		// reference already, otherwise takes the old reference's alias data off it, puts the new one's handle in and gives
		// it the alias's data, under the quest's alias lock. Called only if it begins as read.
		constexpr REL::ID FORCE_INTO_ALIAS{ 2207791 };
		constexpr std::array<std::uint8_t, 16> FORCE_INTO_ALIAS_BEGINS{ 0x40, 0x55, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x4D, 0x8B, 0xF8, 0x48, 0x8B, 0xF1, 0xE8 };

		bool ForceIntoAliasAsRead()
		{
			static const bool asRead = [] {
				const auto at = FORCE_INTO_ALIAS.address();
				const bool same = at != 0 && std::memcmp(reinterpret_cast<const void*>(at), FORCE_INTO_ALIAS_BEGINS.data(), FORCE_INTO_ALIAS_BEGINS.size()) == 0;
				if (!same) {
					REX::WARN("RadiantSync: TESQuest::ForceRefIntoAlias (ID 2207791) does not begin as read; an alias not holding our copy is asked again through the script VM only");
				}
				return same;
			}();
			return asRead;
		}

		// What a quest's alias holds and how the quest stands, for the log of a force that didn't hold: every handle the
		// alias holds (a reference alias holds one; ForceRefIntoAlias swaps the first), the quest's flags and whether its
		// references' promotion is pending, and our copy's own state.
		std::string AliasState(RE::TESQuest* a_quest, std::uint32_t a_alias, std::uint32_t a_copy)
		{
			std::optional<std::size_t> index;
			for (std::size_t i = 0; i < a_quest->aliases.size(); ++i) {
				if (const auto alias = a_quest->aliases[static_cast<std::uint32_t>(i)]; alias && alias->aliasID == a_alias) {
					index = i;
					break;
				}
			}
			std::vector<RE::ObjectRefHandle> handles;
			if (index) {
				const RE::BSAutoReadLock l{ a_quest->aliasAccessLock };
				if (*index < a_quest->aliasedHandles.size()) {
					for (const auto& handle : a_quest->aliasedHandles[static_cast<std::uint32_t>(*index)]) {
						handles.push_back(handle);
					}
				}
			}
			std::string listed;
			for (const auto& handle : handles) {
				const auto ref = handle.get();
				listed += std::format("{}{:08X}{}", listed.empty() ? "" : " ", ref ? ref->GetFormID() : 0u, ref && ref->IsDeleted() ? " deleted" : "");
			}
			const auto copy = SaveGuard::LookUp<RE::TESObjectREFR>(a_copy);
			const auto cell = copy ? copy->GetParentCell() : nullptr;
			return std::format("alias at {} holds {} handle(s) [{}]; quest flags {:04X}, promotion {}; copy {}", index ? std::to_string(*index) : std::string{ "none" }, handles.size(),
				listed, a_quest->data.flags, a_quest->promoteTask.get() ? "pending" : "none",
				copy ? std::format("{}{}{} in {:08X}", copy->IsDeleted() ? "deleted " : "", copy->IsDisabled() ? "disabled " : "", copy->Get3D() ? "3D" : "no 3D", cell ? cell->GetFormID() : 0u) :
					   std::string{ "gone" });
		}

		// Forces our reference into the quest's reference alias through the engine's own function, on the game's thread, as
		// the console's ForceRefIntoAlias does (its test first: Encounters::ForceOpen). False when it could not be made.
		bool ForceAliasRefEngine(RE::TESQuest* a_quest, std::uint32_t a_alias, std::uint32_t a_local)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_local);
			if (!a_quest || !ref || ref->IsDeleted() || !ForceIntoAliasAsRead() || !Encounters::ForceOpen(a_quest->data.flags, a_quest->promoteTask.get() != nullptr)) {
				return false;
			}
			using force_t = void(RE::TESQuest*, std::uint32_t, RE::TESObjectREFR*);
			static REL::Relocation<force_t> force{ FORCE_INTO_ALIAS };
			force(a_quest, a_alias, ref);
			++forceDirect;
			return true;
		}

		// Preston's attacks (RadiantRules::Entry::attack). Whether this game hosts the session (only the host's attack is
		// shared), the attacks of the host's runs held back here (RadiantRules::HoldsAttack), when their timers were last
		// pushed out, and whether a loaded world's are still to be let go (a save made while one was held keeps its
		// PlayerIsWaiting set, and the hold's timer: no save is made while the player waits, so set then, it is ours).
		bool                    hosting = false;
		std::set<std::uint32_t> attacksHeld;
		Clock::time_point       attackPushed{};
		bool                    attacksLoaded = false;
		std::uint32_t           attackHolds = 0, attacksLet = 0, attacksResumed = 0, attackTimersCancelled = 0;
		// The held attacks whose settlers are held too (RadiantRules::ATTACK_SETTLERS_HELD), and the raises and give-backs made.
		std::set<std::uint32_t> settlersHeld;
		std::uint32_t           settlersRaised = 0, settlersLet = 0;
		// The friends' runs started here whose startsOwned was set from this game's workbench (SetStartsOwned), and the quests
		// warned of once where it couldn't be.
		std::uint32_t           ownedSet = 0;
		std::set<std::uint32_t> ownedUnread;
		// How our Minutemen settlement jobs were given, as sent with each run (RadiantRules::IntroSent: the script read again
		// until its handler has set one, the run sent again then: ResendChangedIntro), the friends' runs whose script was
		// set to theirs here (SetIntro), and the quests warned of once where it couldn't be.
		RadiantRules::IntroSent introSent;
		std::uint32_t           introsResent = 0, introsSet = 0;
		std::set<std::uint32_t> introUnread;
		// What this game set itself of how friends' jobs were given (SetIntro), which it clears again: Preston's as the job
		// is taken or ends here (Take, SweepIntros), all of it once the run is shared here no more with the job untaken
		// (SweepIntros). Kept in the save's record (SaveRecord, Rebaseline).
		RadiantRules::IntroSet intros;
		std::uint32_t          introsCleared = 0, introsReleased = 0;
		// What the friends' runs just started here still have to have written into their scripts (ScriptFrame), and those
		// written though the script never read ready.
		RadiantRules::ScriptsOwed scriptsOwed;
		std::uint32_t             scriptsLate = 0;

		// The run's owner's stages of a run this game follows, held here at once (RadiantRules::Holds): defined below.
		void HoldOwnersStages(std::uint32_t a_quest);

		// A friend's run of such a quest shared here: followed with its fills from now on (a newer send of it keeps the newest),
		// its owner's stages held here before any stage of it is taken.
		void Follow(std::uint32_t a_quest, const Run& a_run, std::span<const Protocol::RadiantFill> a_fills)
		{
			if (followed.Follow(a_quest, a_run, a_fills, Clock::now())) {
				forced.erase(a_quest);
				placeBook.Forget(a_quest);
			}
			HoldOwnersStages(a_quest);
		}

		void Unfollow(std::uint32_t a_quest)
		{
			followed.Ended(a_quest);
			forced.erase(a_quest);
			placeBook.Forget(a_quest);
		}

		// ---- How the game fills an alias ----------------------------------------------------------------

		// How a forced reference alias holds its reference (BGSRefAlias::fillData's first word), read off the game's
		// own forced aliases once: the layout isn't known from the headers, and a wrong write would start a quest on
		// a reference that isn't one.
		enum class RefRep : std::uint8_t
		{
			kUnknown,
			kPointer,
			kFormId,
			kHandle,
		};

		struct Calibration
		{
			bool                         done = false;
			RefRep                       ref = RefRep::kUnknown;
			std::optional<std::uint16_t> locForced;  // a location alias's fill type for a forced location
			std::string                  summary;
		};
		Calibration calibration;

		// The form ID at a_address + 0x14 (TESForm::formID), the read guarded: a value that isn't a form's address
		// costs a 0, not the game.
		std::uint32_t FormIdAt(std::uint64_t a_address)
		{
			__try {
				return *reinterpret_cast<const std::uint32_t*>(a_address + 0x14);
			} __except (1) {
				return 0;
			}
		}

		std::string_view TypeOf(const RE::BGSBaseAlias* a_alias)
		{
			const char* type = a_alias->QType().c_str();
			return type ? std::string_view{ type } : std::string_view{};
		}

		RE::BGSRefAlias* AsRef(RE::BGSBaseAlias* a_alias)
		{
			return a_alias && TypeOf(a_alias) == RE::BGSRefAlias::TYPE ? static_cast<RE::BGSRefAlias*>(a_alias) : nullptr;
		}

		RE::BGSLocAlias* AsLoc(RE::BGSBaseAlias* a_alias)
		{
			return a_alias && TypeOf(a_alias) == RE::BGSLocAlias::TYPE ? static_cast<RE::BGSLocAlias*>(a_alias) : nullptr;
		}

		std::span<RE::TESQuest*> AllQuests()
		{
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!handler) {
				return {};
			}
			auto& quests = handler->GetFormArray<RE::TESQuest>();
			return { quests.data(), quests.size() };
		}

		RefRep Classify(std::uint64_t a_word)
		{
			if (a_word >= 0x10000 && (a_word >> 48) == 0) {
				if (const auto id = FormIdAt(a_word); id != 0 && reinterpret_cast<std::uint64_t>(RE::TESForm::GetFormByID(id)) == a_word) {
					return RefRep::kPointer;
				}
			}
			if ((a_word >> 32) == 0) {
				const auto form = RE::TESForm::GetFormByID(static_cast<std::uint32_t>(a_word));
				if (form && form->As<RE::TESObjectREFR>()) {
					return RefRep::kFormId;
				}
				RE::ObjectRefHandle handle;
				const auto          native = static_cast<std::uint32_t>(a_word);
				std::memcpy(&handle, &native, sizeof(native));
				if (handle.get()) {
					return RefRep::kHandle;
				}
			}
			return RefRep::kUnknown;
		}

		const char* Name(RefRep a_rep)
		{
			switch (a_rep) {
			case RefRep::kPointer:
				return "pointer";
			case RefRep::kFormId:
				return "form id";
			case RefRep::kHandle:
				return "handle";
			default:
				return "unknown";
			}
		}

		// Reads the game's forced aliases: a representation shared by nine in ten of them (and at least a few) is the one.
		void Calibrate()
		{
			if (calibration.done) {
				return;
			}
			calibration.done = true;
			std::map<RefRep, std::size_t>        refs;
			std::map<std::uint16_t, std::size_t> locs;
			std::size_t                          refTotal = 0;
			std::size_t                          locTotal = 0;
			std::size_t                          tails = 0;  // forced fills with more than one word set
			for (const auto quest : AllQuests()) {
				if (!quest || !Official::IsOfficialForm(quest)) {
					continue;
				}
				for (const auto alias : quest->aliases) {
					if (const auto ref = AsRef(alias); ref && ref->fillType == REF_FORCED && ref->fillData.data[0] != 0) {
						++refTotal;
						++refs[Classify(ref->fillData.data[0])];
						tails += ref->fillData.data[1] != 0 || ref->fillData.data[2] != 0;
					} else if (const auto loc = AsLoc(alias); loc && loc->forcedLoc) {
						++locTotal;
						++locs[loc->fillType];
					}
				}
			}
			const auto best = [](const auto& a_counts, std::size_t a_total) {
				using Key = typename std::remove_cvref_t<decltype(a_counts)>::key_type;
				std::optional<Key> out;
				for (const auto& [key, count] : a_counts) {
					if (a_total >= 5 && count * 10 >= a_total * 9) {
						out = key;
					}
				}
				return out;
			};
			const auto ref = best(refs, refTotal);
			calibration.ref = ref && tails * 10 < refTotal ? *ref : RefRep::kUnknown;
			calibration.locForced = best(locs, locTotal);
			calibration.summary = std::format("forced references: {} of {} read as {} ({} with more set); forced locations: {} with fill type {}", ref ? refs[*ref] : 0,
				refTotal, Name(calibration.ref), tails, locTotal, calibration.locForced ? std::to_string(*calibration.locForced) : "unknown");
			if (calibration.ref == RefRep::kUnknown || !calibration.locForced) {
				REX::WARN("RadiantSync: can't tell how this game holds a forced alias ({}); radiant quests stay each player's own", calibration.summary);
			} else {
				REX::INFO("RadiantSync: {}", calibration.summary);
			}
		}

		bool Calibrated()
		{
			Calibrate();
			return calibration.ref != RefRep::kUnknown && calibration.locForced.has_value();
		}

		// ---- Aliases and fills ---------------------------------------------------------------------------

		std::uint32_t Flags(const RE::BGSBaseAlias* a_alias)
		{
			return a_alias->flags.underlying();
		}

		// A location alias, by what is set on it: a forced location or another quest's is the same everywhere; the rest
		// by its fill type (RadiantRules::LocFill).
		Fill LocFillOf(const RE::BGSLocAlias* a_alias)
		{
			if (!(Flags(a_alias) & RadiantRules::ALIAS_BY_OTHERS) && (a_alias->forcedLoc || a_alias->externalQuest)) {
				return Fill::kFixed;
			}
			return RadiantRules::LocFill(a_alias->fillType, Flags(a_alias));
		}

		struct GameAlias
		{
			Alias                rules;
			RE::BGSBaseAlias*    alias = nullptr;
			std::string          name;  // rules.name points into it (kept in a list that doesn't move)
		};

		std::vector<GameAlias> AliasesOf(RE::TESQuest* a_quest)
		{
			std::vector<GameAlias> out;
			const auto             planned = PlannedOf(a_quest);
			for (const auto alias : a_quest->aliases) {
				if (!alias || alias->aliasID == NO_ALIAS) {
					continue;
				}
				GameAlias entry;
				entry.alias = alias;
				const char* name = alias->aliasName.c_str();
				entry.name = name ? name : "";
				entry.rules.id = alias->aliasID;
				entry.rules.optional = (Flags(alias) & RadiantRules::ALIAS_OPTIONAL) != 0;
				if (const auto ref = AsRef(alias)) {
					entry.rules.kind = Kind::kRef;
					entry.rules.fill = RadiantRules::RefFill(ref->fillType, Flags(ref));
				} else if (const auto loc = AsLoc(alias)) {
					entry.rules.kind = Kind::kLoc;
					entry.rules.fill = LocFillOf(loc);
				} else {
					continue;  // a collection: its members come from the others
				}
				if (planned) {
					entry.rules.fill = RadiantRules::PlannedFill(entry.rules.fill, std::ranges::contains(planned->picks, entry.rules.id, [](const auto& p) { return std::uint32_t{ p.alias }; }));
				}
				out.push_back(std::move(entry));
			}
			for (auto& entry : out) {
				entry.rules.name = entry.name;
			}
			return out;
		}

		std::vector<Alias> Rules(const std::vector<GameAlias>& a_aliases)
		{
			std::vector<Alias> out;
			out.reserve(a_aliases.size());
			for (const auto& entry : a_aliases) {
				out.push_back(entry.rules);
			}
			return out;
		}

		// What fills an alias here (this game's form, 0: empty).
		std::uint32_t Here(RE::TESQuest* a_quest, Kind a_kind, std::uint32_t a_alias)
		{
			if (a_kind == Kind::kRef) {
				const auto ref = a_quest->GetAliasedRef(a_alias).get();
				return ref ? ref->GetFormID() : 0;
			}
			RE::BSAutoReadLock lock{ a_quest->aliasAccessLock };
			const auto         it = a_quest->aliasedLocMap.find(a_alias);
			return it != a_quest->aliasedLocMap.end() && it->second ? it->second->GetFormID() : 0;
		}

		// Our form as the friends' games name it: a plugin's as it is, our runtime NPC by the spawn id the session
		// knows it by (or as one it doesn't share). A player, ours or a friend's stand-in here, is in no friend's game as
		// such: left out (nullopt), except in a death's run (a_players: RadiantRules::SendsPlayers), where it is sent as
		// the player (Protocol::PLAYER_REF_ID), which each game reads as its own (the killer).
		std::optional<std::uint32_t> Wire(Kind a_kind, std::uint32_t a_local, bool a_players)
		{
			if (a_local == 0) {
				return 0u;
			}
			if (a_local == Protocol::PLAYER_REF_ID) {
				return a_players && a_kind == Kind::kRef ? std::optional{ Protocol::PLAYER_REF_ID } : std::nullopt;
			}
			if ((a_local >> 24) != 0xFF) {
				return a_local;
			}
			if (a_kind == Kind::kLoc) {
				return std::nullopt;
			}
			if (const auto actor = SaveGuard::LookUp<RE::Actor>(a_local); a_players && actor && Puppets::IsPuppet(actor)) {
				return Protocol::PLAYER_REF_ID;
			}
			const auto spawn = Spawns::IdOf(a_local);
			return spawn ? spawn : Protocol::RADIANT_UNSHARED_REF;
		}

		// A friend's form as ours (RadiantRules::MakePlan's a_resolve).
		std::optional<std::uint32_t> Resolve(Kind a_kind, std::uint32_t a_form)
		{
			if (a_kind == Kind::kLoc) {
				return RE::TESForm::GetFormByID<RE::BGSLocation>(a_form) ? std::optional{ a_form } : std::nullopt;
			}
			if (a_form == Protocol::RADIANT_UNSHARED_REF) {
				return std::nullopt;
			}
			if (Protocol::IsSpawnRef(a_form)) {
				const auto local = Spawns::LocalOf(a_form);
				return local ? std::optional{ local } : std::nullopt;
			}
			return SaveGuard::LookUp<RE::TESObjectREFR>(a_form) ? std::optional{ a_form } : std::nullopt;
		}

		std::vector<Protocol::RadiantFill> FillsOf(RE::TESQuest* a_quest)
		{
			std::vector<Protocol::RadiantFill> out;
			const auto rules = RadiantSync::EntryOf(a_quest);
			const bool players = rules && RadiantRules::SendsPlayers(*rules);
			if (const auto planned = PlannedOf(a_quest)) {
				return RadiantSync::PicksHere(a_quest, planned->picks);
			}
			for (const auto& entry : AliasesOf(a_quest)) {
				const auto wire = Wire(entry.rules.kind, Here(a_quest, entry.rules.kind, entry.rules.id), players);
				if (wire && out.size() < Protocol::MAX_RADIANT_FILLS) {
					out.push_back({ entry.rules.id, static_cast<std::uint8_t>(entry.rules.kind), *wire });
				}
			}
			return out;
		}

		// Whether the friend's place, by a_fills or by the quest's own files, has a reference in its own list for this alias.
		RadiantRules::InPlace InPlaceHere(const std::vector<GameAlias>& a_aliases, std::span<const Protocol::RadiantFill> a_fills, std::uint32_t a_alias, std::uint32_t a_form)
		{
			using RadiantRules::InPlace;
			const auto it = std::ranges::find_if(a_aliases, [&](const GameAlias& a_entry) { return a_entry.rules.id == a_alias; });
			const auto ref = it != a_aliases.end() ? AsRef(it->alias) : nullptr;
			if (!ref || !PlacePick::Usable() || ref->fillType != static_cast<std::uint16_t>(RE::BGSRefAlias::FILL_TYPE::kFromAlias)) {
				return InPlace::kNoPlace;
			}
			const auto place = std::ranges::find_if(a_aliases, [&](const GameAlias& a_entry) {
				return a_entry.rules.kind == Kind::kLoc && a_entry.rules.id == static_cast<std::uint32_t>(ref->fillData.data[0]);
			});
			if (place == a_aliases.end()) {
				return InPlace::kNoPlace;
			}
			const auto theirs = RadiantRules::FillFor(a_fills, place->rules);
			const auto own = AsLoc(place->alias);
			const auto location = theirs && theirs->form ? RE::TESForm::GetFormByID<RE::BGSLocation>(theirs->form) : own ? own->forcedLoc : nullptr;
			if (!location) {
				return InPlace::kNoPlace;
			}
			return PlacePick::Listed(location, ref, a_form) ? InPlace::kListed : InPlace::kNotListed;
		}

		// RadiantRules::MakePlan in this game: a marker that isn't loaded here is taken from the friend's place's own list, where
		// the alias is filled from that place.
		RadiantRules::Plan PlanHere(RE::TESQuest* a_quest, const std::vector<GameAlias>& a_aliases, const std::vector<Alias>& a_rules, const std::vector<Protocol::RadiantFill>& a_fills)
		{
			return RadiantRules::MakePlan(a_rules, a_fills, Resolve, [&](std::uint32_t a_alias, std::uint32_t a_form) {
				const auto in = InPlaceHere(a_aliases, a_fills, a_alias, a_form);
				if (in == RadiantRules::InPlace::kNoPlace) {
					return false;
				}
				const auto             it = std::ranges::find_if(a_aliases, [&](const GameAlias& a_entry) { return a_entry.rules.id == a_alias; });
				const bool             listed = in == RadiantRules::InPlace::kListed;
				const std::string_view aliasInFiles = it != a_aliases.end() ? std::string_view{ it->name } : std::string_view{};  // the quest's own, as the game's files have it ("Dungeon")
				REX::INFO("RadiantSync: {:08X} '{}': {:08X} isn't loaded here, and {}", a_quest->GetFormID(), aliasInFiles, a_form,
					listed ? "the friend's place has it, so the game takes it from there" : "the friend's place doesn't have it");
				return listed;
			});
		}

		// What the game is told for the start of a_plan alone, once its definitions are forced: the friend's references it takes
		// from their place, and that no other alias of the quest takes one of theirs.
		PlacePick::Scope FromPlace(const std::vector<GameAlias>& a_aliases, const RadiantRules::Plan& a_plan)
		{
			std::vector<PlacePick::Want> wants;
			PlacePick::Others            others;
			for (const auto& force : a_plan.forces) {
				if (force.kind == Kind::kRef && force.form != 0) {
					others.theirs.push_back(force.form);
				}
			}
			for (const auto& take : a_plan.fromPlace) {
				others.theirs.push_back(take.form);
			}
			for (const auto& alias : a_aliases) {
				const auto ref = AsRef(alias.alias);
				if (!ref || ref->fillType != static_cast<std::uint16_t>(RE::BGSRefAlias::FILL_TYPE::kFromAlias)) {
					continue;  // a forced one too, by now
				}
				if (const auto take = std::ranges::find(a_plan.fromPlace, alias.rules.id, &RadiantRules::Take::alias); take != a_plan.fromPlace.end()) {
					wants.push_back({ ref, take->form, take->only });
				} else {
					others.aliases.push_back(ref);
				}
			}
			return PlacePick::Scope{ std::move(wants), std::move(others) };
		}

		std::vector<RadiantRules::Mismatch> CompareHere(RE::TESQuest* a_quest, const std::vector<GameAlias>& a_aliases, const std::vector<Protocol::RadiantFill>& a_fills,
			std::span<const std::uint32_t> a_unforced = {})
		{
			const auto rules = Rules(a_aliases);
			return RadiantRules::Compare(rules, a_fills, Resolve, [&](Kind a_kind, std::uint32_t a_alias) { return Here(a_quest, a_kind, a_alias); }, a_unforced);
		}

		std::string Describe(const RadiantRules::Mismatch& a_mismatch)
		{
			return std::format("'{}' is {:08X} in their game and {:08X} here", a_mismatch.name, a_mismatch.theirs, a_mismatch.ours);
		}

		std::string FirstDecisive(const std::vector<RadiantRules::Mismatch>& a_mismatches)
		{
			const auto it = std::ranges::find_if(a_mismatches, &RadiantRules::Mismatch::decisive);
			return it != a_mismatches.end() ? Describe(*it) : std::string{};
		}

		// ---- Starting a friend's run here ----------------------------------------------------------------

		// An alias's definition as the game files it, while it is forced for a start.
		struct Saved
		{
			RE::BGSBaseAlias*            alias = nullptr;
			std::uint32_t                flags = 0;
			std::uint16_t                fillType = 0;
			std::array<std::uint64_t, 3> data{};
			RE::BGSLocation*             forcedLoc = nullptr;
			RE::TESCondition*            conditions = nullptr;  // an optional alias's, lifted while it is forced
		};

		struct Starting
		{
			std::uint32_t              quest = 0;
			Run                        run;
			Protocol::RadiantStart     start;
			std::vector<Saved>         saved;  // the definitions forced for it, put back once it runs
			std::vector<std::uint32_t> unforced;  // the plan's (RadiantRules::Plan::unforced)
			std::vector<std::uint16_t> stages;  // the friend's stages that came meanwhile
			// The run's fills as sent again meanwhile (an actor of theirs shared since: RadiantRules::Supersedes), kept for
			// the run followed once it runs; the start itself goes by the fills it was planned from.
			std::optional<std::vector<Protocol::RadiantFill>> newerFills;
			Clock::time_point          since{};
			bool                       stopping = false;  // a run of it here is stopping first (ours, stopped for it, or one that just ended): started once that is over
			bool                       uncount = false;   // ... ours, whose offer stays counted at the Railroad's HQ: counted off once stopped
			bool                       replaced = false;  // this game's own run of it was stopped for it: started again if theirs isn't (RestartOwn)
			// Other radiants of ours, never given to the player, stopped because they held a target of it (RadiantRules::HolderYields):
			// it waits for them to be over, and they aren't started again (the game rolls its own jobs anew).
			std::vector<std::uint32_t> holders;
			bool                       over = false;  // the run ended in its owner's game meanwhile: it isn't started
		};
		std::optional<Starting> starting;

		// A stop of the quest is still under way: it runs, or the game hasn't shut its last run down yet (QuestStartRules:
		// a start now would run with that run's fills).
		bool StopUnderWay(const RE::TESQuest* a_quest)
		{
			return (a_quest->data.flags & QUEST_RUNNING) || QuestStartRules::Waits(QuestStart::Judge(a_quest));
		}

		const char* QuestName(const RE::TESQuest* a_quest)
		{
			const char* name = a_quest ? a_quest->GetFullName() : nullptr;
			return name ? name : "";
		}

		// Whether the quest's actors are made at runtime and the run's owner's (RadiantRules::Entry::spawned).
		bool Spawned(std::uint32_t a_quest)
		{
			const auto entry = RadiantSync::EntryOf(a_quest);
			return entry && entry->spawned;
		}

		// Whether the run of the quest shared here is this game's own.
		bool OursRun(std::uint32_t a_quest)
		{
			return std::ranges::any_of(book.Ours(self), [&](const auto& a_run) { return a_run.first == a_quest; });
		}

		// The quest's script object of type a_script or one extending it (WorkshopAttackScript: MinRadiantOwned11's
		// WorkshopSynthAttackScript; REScript: MinRadiantOwned01Script and 04Script, through MinRecruitQuestScript), as the
		// VM's ForEachBoundObject visits the quest's scripts: FindBoundObject by name misses one whose type extends the name.
		RE::BSTSmartPointer<RE::BSScript::Object> ScriptOf(RE::TESQuest* a_quest, std::string_view a_script)
		{
			const std::string wanted{ a_script };
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm || !a_quest) {
				return {};
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), a_quest);
			if (handle == handles.EmptyHandle()) {
				return {};
			}
			RE::BSTSmartPointer<RE::BSScript::Object>                                                 found;
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				for (auto type = a_object ? a_object->type.get() : nullptr; type; type = type->GetParent()) {
					const char* name = type->GetName();
					if (name && _stricmp(name, wanted.c_str()) == 0) {
						found = RE::BSTSmartPointer<RE::BSScript::Object>{ a_object };
						return Papyrus::BOUND_DONE;
					}
				}
				return Papyrus::BOUND_NEXT;
			} };
			vm->ForEachBoundObject(handle, visit);
			return found;
		}

		// The reference in the alias of the quest that a script's ReferenceAlias property names (a_property), or null: the
		// property's script object is matched to the quest's own aliases by its VM handle. Nothing is made in the VM.
		RE::NiPointer<RE::TESObjectREFR> AliasRefOf(RE::TESQuest* a_quest, RE::BSScript::Object& a_script, std::string_view a_property)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			const auto property = Papyrus::Variable(a_script, a_property);
			if (!vm || !a_quest || !property || !property->is<RE::BSScript::Object>()) {
				return {};
			}
			const auto object = RE::BSScript::get<RE::BSScript::Object>(*property);
			if (!object) {
				return {};
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			for (const auto entry : a_quest->aliases) {
				const auto alias = entry && entry->aliasID != NO_ALIAS ? AsRef(entry) : nullptr;
				if (alias && handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::BGSRefAlias>(), alias) == object->handle) {
					return a_quest->GetAliasedRef(alias->aliasID).get();
				}
			}
			return {};
		}

		// A friend's run just started here had no story event, so its script's OnStoryScript never ran
		// (RadiantRules::OWNED_*): startsOwned is set as the handler would have set it, from this game's own workbench.
		// Its readers are the fragments of later stages (the timeout's 20, 80 and 100, the refusal's 90, the success's
		// 400), which run here as the owner's stages are set, after this; the start-up stage, run by now, reads nothing
		// of it. Only once the script is ready (WriteScript): the start resets it a moment after it returns.
		void SetStartsOwned(RE::TESQuest* a_quest)
		{
			for (const auto name : RadiantRules::OWNED_SCRIPTS) {
				const auto script = ScriptOf(a_quest, name);
				if (!script) {
					continue;
				}
				const auto owned = Papyrus::Variable(*script, RadiantRules::OWNED_VARIABLE);
				const auto workshop = AliasRefOf(a_quest, *script, RadiantRules::OWNED_WORKSHOP);
				if (!owned || !owned->is<bool>() || !workshop) {
					if (ownedUnread.insert(a_quest->GetFormID()).second) {
						REX::WARN("RadiantSync: {:08X} '{}': {}.{} can't be set here ({}): it stays as the game left it", a_quest->GetFormID(), QuestName(a_quest), name,
							RadiantRules::OWNED_VARIABLE, !owned || !owned->is<bool>() ? "no such variable" : "no workbench in its Workshop alias");
					}
					return;
				}
				const auto owner = workshop->GetOwner();
				const bool ours = RadiantRules::StartsOwned(owner ? owner->GetFormID() : 0);
				*owned = ours;
				++ownedSet;
				REX::INFO("RadiantSync: {:08X} '{}': started here with no story event, so {}.{} is set from this game's workbench {:08X}: {}", a_quest->GetFormID(),
					QuestName(a_quest), name, RadiantRules::OWNED_VARIABLE, workshop->GetFormID(), ours ? "this player's settlement" : "not this player's settlement");
				return;
			}
		}

		// The two variables a settlement job's script keeps of how the job was given (RadiantRules::INTRO_*), or none: no
		// such script on the quest (every radiant but those jobs), or one without both as booleans. The script is held
		// while they are read or set. And the stages its job is taken or over at (RadiantRules::INTRO_STAGES), where all
		// three are whole numbers above 0 (RadiantRules::IntroMarksUsable).
		struct IntroVars
		{
			RE::BSTSmartPointer<RE::BSScript::Object> script;
			RE::BSScript::Variable*                   preston = nullptr;
			RE::BSScript::Variable*                   radio = nullptr;
			std::optional<RadiantRules::IntroStages>  marks;
		};

		std::optional<IntroVars> IntroVarsOf(RE::TESQuest* a_quest)
		{
			auto script = ScriptOf(a_quest, RadiantRules::INTRO_SCRIPT);
			if (!script) {
				return std::nullopt;
			}
			const auto preston = Papyrus::Variable(*script, RadiantRules::INTRO_PRESTON);
			const auto radio = Papyrus::Variable(*script, RadiantRules::INTRO_RADIO);
			if (!preston || !preston->is<bool>() || !radio || !radio->is<bool>()) {
				return std::nullopt;
			}
			IntroVars                 out{ std::move(script), preston, radio, std::nullopt };
			RadiantRules::IntroStages marks{};
			for (std::size_t i = 0; i < RadiantRules::INTRO_STAGES.size(); ++i) {
				const auto mark = Papyrus::Variable(*out.script, RadiantRules::INTRO_STAGES[i]);
				if (!mark || !mark->is<std::int32_t>()) {
					return out;
				}
				marks[i] = RE::BSScript::get<std::int32_t>(*mark);
			}
			if (RadiantRules::IntroMarksUsable(marks)) {
				out.marks = marks;  // else none: one left at 0 or below would never clear Preston's
			}
			return out;
		}

		// How the quest's job was given, as its script holds it in this game.
		std::optional<std::uint8_t> IntroHere(RE::TESQuest* a_quest)
		{
			const auto vars = IntroVarsOf(a_quest);
			if (!vars) {
				return std::nullopt;
			}
			return RadiantRules::Intro(RE::BSScript::get<bool>(*vars->preston), RE::BSScript::get<bool>(*vars->radio));
		}

		// How our run of the quest was given, to send with it: kept for a quest that has the script, whose handler may
		// not have run yet (ResendChangedIntro).
		std::uint8_t IntroToSend(RE::TESQuest* a_quest)
		{
			const auto intro = IntroHere(a_quest);
			if (!intro) {
				return 0;
			}
			introSent.Sent(a_quest->GetFormID(), *intro);
			return *intro;
		}

		// Those of a_stages a friend's run sets here (Take).
		std::vector<std::uint16_t> TakenHere(std::uint32_t a_quest, std::span<const std::uint16_t> a_stages)
		{
			std::vector<std::uint16_t> out;
			for (const auto stage : a_stages) {
				if (TakesOf(a_quest, stage)) {
					out.push_back(stage);
				}
			}
			return out;
		}

		// A friend's run shared here was given in their game by Preston or by Radio Freedom (Protocol::RadiantStart::intro:
		// what their script's OnStoryScript kept from the story event, which this game never saw): the same is set in this
		// game's script of the quest. Preston's only while the job is neither taken nor over here (a_stages: those about to
		// be set here with the run), so the daily update leaves a job Preston has still to offer alone, as theirs does.
		// What is set here is remembered (intros) and cleared again: Preston's as the job is taken or ends here (Take,
		// SweepIntros: only the owner's game asks for Preston's next job as it ends), all of it once the run is shared here
		// no more with the job untaken (SweepIntros). What this game's own handler set, where its own run was joined, is
		// not this game's to clear; a run joined before that handler ran counts as set here.
		void SetIntro(RE::TESQuest* a_quest, const Run& a_run, std::uint8_t a_intro, std::span<const std::uint16_t> a_stages)
		{
			if (!a_quest || (a_intro & Protocol::RADIANT_INTRO_MASK) == 0) {
				return;
			}
			const auto id = a_quest->GetFormID();
			const auto vars = IntroVarsOf(a_quest);
			if (!vars) {
				if (introUnread.insert(id).second) {
					REX::WARN("RadiantSync: player {}'s run {} of {:08X} '{}' was given by {} in their game, which can't be set here (no {} on the quest, or none with {} and {}): "
							  "it stays as the game left it",
						a_run.origin, a_run.serial, id, QuestName(a_quest), RadiantRules::IntroText(a_intro), RadiantRules::INTRO_SCRIPT, RadiantRules::INTRO_PRESTON,
						RadiantRules::INTRO_RADIO);
				}
				return;
			}
			if (!vars->marks && (a_intro & Protocol::RADIANT_INTRO_PRESTON) && introUnread.insert(id).second) {
				REX::WARN("RadiantSync: player {}'s run {} of {:08X} '{}' was given by Preston in their game, which is not set here: its {} has no {}, {} and {} to read as whole "
						  "numbers above 0, so this game can't tell when the job is taken or over",
					a_run.origin, a_run.serial, id, QuestName(a_quest), RadiantRules::INTRO_SCRIPT, RadiantRules::INTRO_STAGES[0], RadiantRules::INTRO_STAGES[1],
					RadiantRules::INTRO_STAGES[2]);
			}
			const bool introTaken = !vars->marks || RadiantRules::IntroTaken(*vars->marks, QuestStageLayout::Done(a_quest)) ||
			                   RadiantRules::IntroTaken(*vars->marks, TakenHere(id, a_stages));
			const auto ours = RadiantRules::Intro(RE::BSScript::get<bool>(*vars->preston), RE::BSScript::get<bool>(*vars->radio));
			const auto set = RadiantRules::IntroToSet(a_intro, ours, introTaken);
			if (set == 0) {
				return;
			}
			if (set & Protocol::RADIANT_INTRO_PRESTON) {
				*vars->preston = true;
			}
			if (set & Protocol::RADIANT_INTRO_RADIO) {
				*vars->radio = true;
			}
			intros.Set(id, set, vars->marks.value_or(RadiantRules::IntroStages{}));
			if (introsSet++ < LOGGED) {
				REX::INFO("RadiantSync: player {}'s run {} of {:08X} '{}' was given by {} in their game: {} set in this game's {} too (it held {} here{})", a_run.origin,
					a_run.serial, id, QuestName(a_quest), RadiantRules::IntroText(a_intro), RadiantRules::IntroText(set), RadiantRules::INTRO_SCRIPT, RadiantRules::IntroText(ours),
					introTaken ? "; the job is taken or over, so Preston's offer is not set" : "; Preston's is cleared again as the job is taken or ends");
			}
		}

		// What this game set of how a friend's job was given (a_bits of intros), cleared again in its script.
		void ClearIntro(RE::TESQuest* a_quest, std::uint8_t a_bits, std::string_view a_why)
		{
			if (!a_quest || (a_bits & Protocol::RADIANT_INTRO_MASK) == 0) {
				return;
			}
			const auto vars = IntroVarsOf(a_quest);
			if (!vars) {
				return;
			}
			if (a_bits & Protocol::RADIANT_INTRO_PRESTON) {
				*vars->preston = false;
			}
			if (a_bits & Protocol::RADIANT_INTRO_RADIO) {
				*vars->radio = false;
			}
			if (introsCleared++ < LOGGED) {
				REX::INFO("RadiantSync: {:08X} '{}': that {} gave the job, set in this game's {} for a friend's run, is cleared again ({})", a_quest->GetFormID(),
					QuestName(a_quest), RadiantRules::IntroText(a_bits), RadiantRules::INTRO_SCRIPT, a_why);
			}
		}

		// What this game set of how friends' jobs were given, looked at with every poll. Preston's is cleared once the job is
		// taken or over here by this game's own player (a friend's stage clears it in Take, before it is set). All of it is
		// cleared once the run is shared here no more with the job untaken (a_sharing false: out of a session, or with quest
		// sync off; or the book knows no run of it: another server, a save loaded out of its session): the copy is then this
		// player's own, a job Preston never offered, and shuts down after its days. Back in the session, the owner's start
		// sent again sets it again (Process, kTake). The owner only leaving is no end of the run: it stays shared here.
		void SweepIntros(bool a_sharing)
		{
			if (intros.Empty() || (a_sharing && self == 0)) {
				return;  // not welcomed yet: the book says nothing of this session's runs
			}
			for (const auto id : intros.Quests()) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				if (!quest || !(quest->data.flags & QUEST_RUNNING)) {
					intros.Forget(id);  // stopped: its script starts anew with its next run
					continue;
				}
				if (const auto clear = intros.Taken(id, QuestStageLayout::Done(quest))) {
					ClearIntro(quest, clear, "the job is taken or over here: only its owner's game asks for Preston's next");
				}
				if (intros.Of(id) == 0 || (a_sharing && (book.Knows(id) || (starting && starting->quest == id)))) {
					continue;
				}
				ClearIntro(quest, intros.Release(id), "its run is shared here no more and the job was not taken");
				++introsReleased;
			}
		}

		// Whether the quest's script is this run's own by now, so what is written into it stays: QuestStartRules::ScriptsReady.
		QuestStartRules::ScriptFacts FactsOf(RE::TESQuest* a_quest, const RE::BSScript::Object& a_script)
		{
			QuestStartRules::ScriptFacts facts;
			facts.running = (a_quest->data.flags & QUEST_RUNNING) != 0;
			facts.startPending = QuestStart::InitPending(a_quest);  // before the mark: the event sets it
			static_assert(offsetof(RE::BSScript::Object, lockStructure) == QuestStartRules::SCRIPT_LOCK_WORD);
			facts.resetPending = QuestStartRules::ResetPending(&a_script);
			return facts;
		}

		// What a friend's run has written into this game's script of its quest: how the job was given (SetIntro) and, for a
		// run started here (a_owned), whose settlement it is (SetStartsOwned). At once where the script is ready, else as soon
		// as it is (ScriptFrame), the run's stages waiting with it. a_stages: those about to be set here with the run.
		void WriteScript(RE::TESQuest* a_quest, const Run& a_run, bool a_owned, std::uint8_t a_intro, std::span<const std::uint16_t> a_stages)
		{
			if (!a_quest || (!a_owned && (a_intro & Protocol::RADIANT_INTRO_MASK) == 0)) {
				return;
			}
			if (const auto script = ScriptOf(a_quest, RadiantRules::INTRO_SCRIPT); script && !QuestStartRules::ScriptsReady(FactsOf(a_quest, *script))) {
				scriptsOwed.Owe(a_quest->GetFormID(), a_run, a_owned, a_intro, a_stages);
				return;
			}
			if (a_owned) {
				SetStartsOwned(a_quest);
			}
			SetIntro(a_quest, a_run, a_intro, a_stages);
		}

		void HoldSettlers(RE::TESQuest* a_quest, bool a_first);  // defined below

		// The scripts still owed something, looked at with every poll. A run no longer shared here (a_sharing false, or the
		// book knows it no more) or a quest that stopped is owed nothing.
		void ScriptFrame(bool a_sharing)
		{
			for (const auto id : scriptsOwed.Quests()) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				if (!a_sharing || !quest || !(quest->data.flags & QUEST_RUNNING) || !book.Shares(id)) {
					scriptsOwed.Forget(id);
					continue;
				}
				const auto script = ScriptOf(quest, RadiantRules::INTRO_SCRIPT);
				const auto facts = script ? FactsOf(quest, *script) : QuestStartRules::ScriptFacts{};
				const bool ready = script && QuestStartRules::ScriptsReady(facts);
				const auto due = scriptsOwed.Due(id, ready, GameStop::Now());
				if (!due) {
					continue;
				}
				if (!ready) {
					++scriptsLate;
					REX::WARN("RadiantSync: {:08X} '{}': its script never read ready after the start (script {}, flags {:04X}, promotion {}, init event {}, reset {}); what player {}'s run {} sets in it is written now all the same", id,
						QuestName(quest), script ? "bound" : "missing", quest->data.flags, quest->promoteTask.get() ? "pending" : "done", facts.startPending ? "not sent" : "sent",
						facts.resetPending ? "pending" : "done", due->run.origin, due->run.serial);
				}
				if (due->owned) {
					SetStartsOwned(quest);
				}
				SetIntro(quest, due->run, due->intro, due->stages);
				// The reset took the held settlers' size too (HoldAttack raised it as the start returned): raised again now, not at
				// the next push up to ATTACK_TIMER_EVERY later.
				if (attacksHeld.contains(id)) {
					HoldSettlers(quest, false);
				}
			}
		}

		// The attack's timer (ID 0) started again a_hours of game time from now.
		void StartAttackTimer(const RE::BSTSmartPointer<RE::BSScript::Object>& a_script, float a_hours)
		{
			Papyrus::CallOn(a_script, "StartTimerGameTime", [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
				a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 2 };
				a_out[0] = a_hours;
				a_out[1] = RadiantRules::ATTACK_TIMER;
			});
		}

		// The job's settlers group (RadiantRules::ATTACK_SETTLERS_HELD): its index in the script's DeadCountGroups (the
		// element whose StageToSet is ATTACK_SETTLERS_DEAD) and its size now.
		struct SettlersGroup
		{
			std::int32_t index = 0;
			std::int32_t size = 0;
		};

		std::optional<SettlersGroup> SettlersGroupOf(RE::BSScript::Object& a_script)
		{
			const auto groups = Papyrus::Variable(a_script, RadiantRules::RE_DEAD_GROUPS);
			if (!groups || !groups->is<RE::BSScript::Array>()) {
				return std::nullopt;
			}
			const auto array = RE::BSScript::get<RE::BSScript::Array>(*groups);
			if (!array) {
				return std::nullopt;
			}
			for (std::uint32_t i = 0; i < array->size(); ++i) {
				auto& element = (*array)[i];
				if (!element.is<RE::BSScript::Struct>()) {
					continue;
				}
				const auto entry = RE::BSScript::get<RE::BSScript::Struct>(element);
				if (!entry) {
					continue;
				}
				const auto stage = Papyrus::Field(*entry, "StageToSet");
				const auto size = Papyrus::Field(*entry, "groupSize");
				if (stage && stage->is<std::int32_t>() && size && size->is<std::int32_t>() &&
					RE::BSScript::get<std::int32_t>(*stage) == RadiantRules::ATTACK_SETTLERS_DEAD) {
					return SettlersGroup{ static_cast<std::int32_t>(i), RE::BSScript::get<std::int32_t>(*size) };
				}
			}
			return std::nullopt;
		}

		// The group's size changed by a_delta through the script's own AdjustDeadCounts (which sets the group's stage if its
		// count reaches the new size), or set to a_size by its UpdateDeadCountGroupSize (the size alone).
		bool AdjustDeadCounts(const RE::BSTSmartPointer<RE::BSScript::Object>& a_script, std::int32_t a_index, std::int32_t a_delta,
			const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>& a_done = {})
		{
			return Papyrus::CallOn(
				a_script, "AdjustDeadCounts",
				[&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
					a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 2 };
					a_out[0] = a_index;
					a_out[1] = a_delta;
				},
				a_done);
		}

		// Told once a settlers' raise has run, or that the VM cancelled it (on one of its threads): until then the raise is
		// queued, and a hold let go meanwhile gives the settlers back only after it (RadiantRules::GiveBackSettlers).
		class RaiseDone final :
			public RE::BSScript::IStackCallbackFunctor
		{
		public:
			explicit RaiseDone(std::shared_ptr<std::atomic<bool>> a_landed) :
				landed(std::move(a_landed))
			{}
			void CallQueued() override {}
			void CallCanceled() override { landed->store(true); }
			void StartMultiDispatch() override {}
			void EndMultiDispatch() override {}
			void operator()(RE::BSScript::Variable) override { landed->store(true); }

		private:
			std::shared_ptr<std::atomic<bool>> landed;
		};

		// This game's settlers' raises not yet run, by quest (each one's flag set as it has run), and the held jobs let go
		// whose settlers are given back once their raise has run (main thread).
		std::unordered_map<std::uint32_t, std::shared_ptr<std::atomic<bool>>> settlersRaising;
		std::set<std::uint32_t>                                                settlersOwed;

		bool RaiseQueued(std::uint32_t a_quest)
		{
			const auto it = settlersRaising.find(a_quest);
			if (it == settlersRaising.end()) {
				return false;
			}
			if (it->second->load()) {
				settlersRaising.erase(it);
				return false;
			}
			return true;
		}

		bool UpdateDeadCountGroupSize(const RE::BSTSmartPointer<RE::BSScript::Object>& a_script, std::int32_t a_index, std::int32_t a_size)
		{
			return Papyrus::CallOn(a_script, "UpdateDeadCountGroupSize", [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
				a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 2 };
				a_out[0] = a_index;
				a_out[1] = a_size;
			});
		}

		// The job's settlers held as its attack is (RadiantRules::ATTACK_SETTLERS_HELD): their deaths here no longer reach
		// the group's size, so only the host's 290 fails the job. Raised once (looked at again with every push, should the
		// script have set the size since); a size already held (a save made while held, its run shared again) is left.
		void HoldSettlers(RE::TESQuest* a_quest, bool a_first)
		{
			const auto id = a_quest->GetFormID();
			const auto script = ScriptOf(a_quest, RadiantRules::RE_SCRIPT);
			const auto group = script ? SettlersGroupOf(*script) : std::nullopt;
			if (!group) {
				if (a_first) {
					REX::WARN("RadiantSync: {:08X} '{}': no {}.{} group for stage {}: its settlers' deaths here still count", id, QuestName(a_quest), RadiantRules::RE_SCRIPT,
						RadiantRules::RE_DEAD_GROUPS, RadiantRules::ATTACK_SETTLERS_DEAD);
				}
				return;
			}
			settlersOwed.erase(id);  // held again: a give-back still waiting on the last raise is dropped (that raise holds them)
			if (RadiantRules::IsSettlersHeld(group->size) || RaiseQueued(id)) {
				settlersHeld.insert(id);  // held, or about to be: a second raise would raise them twice
				return;
			}
			const auto raised = RadiantRules::SettlersHeldSize(group->size, true);
			auto       landed = std::make_shared<std::atomic<bool>>(false);
			if (!AdjustDeadCounts(script, group->index, raised - group->size, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{ new RaiseDone(landed) })) {
				REX::WARN("RadiantSync: {:08X} '{}': its settlers couldn't be held (the call wasn't queued)", id, QuestName(a_quest));
				return;
			}
			settlersRaising[id] = std::move(landed);
			settlersHeld.insert(id);
			++settlersRaised;
			REX::INFO("RadiantSync: {:08X} '{}': its settlers' deaths are the host's to count (group {} size {} -> {})", id, QuestName(a_quest), group->index, group->size, raised);
		}

		// The job's settlers given back as its attack is let go: the group's size as it was (RadiantRules::SettlersRecheck
		// says how). A size that isn't held is left as it is; one whose raise is still queued is given back once it has run
		// (RadiantRules::GiveBackSettlers; GiveOwedSettlers, every poll).
		void LetSettlersGo(RE::TESQuest* a_quest)
		{
			const auto id = a_quest->GetFormID();
			settlersHeld.erase(id);
			const auto script = ScriptOf(a_quest, RadiantRules::RE_SCRIPT);
			const auto group = script ? SettlersGroupOf(*script) : std::nullopt;
			const auto step = RadiantRules::GiveBackSettlers(RaiseQueued(id), group && RadiantRules::IsSettlersHeld(group->size));
			if (step == RadiantRules::SettlersGiveBack::kAfterRaise) {
				if (settlersOwed.insert(id).second) {
					REX::INFO("RadiantSync: {:08X} '{}': its settlers' raise hasn't run yet: they are given back once it has", id, QuestName(a_quest));
				}
				return;
			}
			settlersOwed.erase(id);
			if (step == RadiantRules::SettlersGiveBack::kNothing) {
				return;
			}
			const auto size = RadiantRules::SettlersHeldSize(group->size, false);
			const bool running = (a_quest->data.flags & QUEST_RUNNING) != 0;
			const bool recheck = RadiantRules::SettlersRecheck(running, QuestStageLayout::Done(a_quest));
			const bool queued = recheck ? AdjustDeadCounts(script, group->index, size - group->size) : UpdateDeadCountGroupSize(script, group->index, size);
			if (!queued) {
				REX::WARN("RadiantSync: {:08X} '{}': its settlers couldn't be given back (the call wasn't queued); group {} size stays {}", id, QuestName(a_quest), group->index,
					group->size);
				return;
			}
			++settlersLet;
			REX::INFO("RadiantSync: {:08X} '{}': its settlers are its own to count again (group {} size {} -> {}{})", id, QuestName(a_quest), group->index, group->size, size,
				recheck ? "" : running ? "; its attack begun or over here: no stage set" : "; it isn't running: no stage set");
		}

		// This game's own attack of the host's run held back (RadiantRules::ATTACK_*): the script told the player waits, and
		// (a_push) its timer pushed out of reach. Set at once as the host's run is shared here, before the stages that came
		// with it (its 120 among them) are set, and again every poll. Its settlers are held with it (HoldSettlers).
		void HoldAttack(RE::TESQuest* a_quest, bool a_push)
		{
			const bool first = !attacksHeld.contains(a_quest->GetFormID());
			const auto script = ScriptOf(a_quest, RadiantRules::ATTACK_SCRIPT);
			const auto waiting = script ? Papyrus::Variable(*script, RadiantRules::ATTACK_WAITING) : nullptr;
			if (!waiting || !waiting->is<bool>()) {
				if (attacksHeld.insert(a_quest->GetFormID()).second) {
					REX::WARN("RadiantSync: {:08X} '{}': no {}.{} to hold its own attack back with", a_quest->GetFormID(), QuestName(a_quest), RadiantRules::ATTACK_SCRIPT,
						RadiantRules::ATTACK_WAITING);
				}
				return;
			}
			if (!RE::BSScript::get<bool>(*waiting)) {
				*waiting = true;
			}
			if (a_push) {
				StartAttackTimer(script, RadiantRules::ATTACK_TIMER_HELD);
			}
			if (attacksHeld.insert(a_quest->GetFormID()).second) {
				++attackHolds;
				REX::INFO("RadiantSync: {:08X} '{}' is the host's attack: this game's own is held back (its attackers stay disabled)", a_quest->GetFormID(),
					QuestName(a_quest));
			}
			if (first || a_push) {
				HoldSettlers(a_quest, first);
			}
		}

		// The attack's timer (ID 0) cancelled (the script's CancelTimerGameTime; one that isn't running is left as it is).
		void CancelAttackTimer(const RE::BSTSmartPointer<RE::BSScript::Object>& a_script)
		{
			Papyrus::CallOn(a_script, "CancelTimerGameTime", [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
				a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 1 };
				a_out[0] = RadiantRules::ATTACK_TIMER;
			});
		}

		// A held attack let go (the host's run no longer shared here, the quest stopped, or a loaded world's): its settlers
		// given back first (LetSettlersGo: by the group's size alone, so a loaded world's whatever PlayerIsWaiting says), the
		// script told the player isn't waiting, and the hold's timer never left running (RadiantRules::LetGo): started again
		// for an hour where the attack's clock would be running in a game of one, cancelled everywhere else (a quest that
		// stopped among them: its script stays bound, and its timer would start it again). a_held: this game held it until
		// now, so it is let go whatever PlayerIsWaiting says; a loaded world's only where that is set. The quest is then the
		// player's own, as any after its session.
		void LetAttackGo(RE::TESQuest* a_quest, bool a_held)
		{
			LetSettlersGo(a_quest);
			const auto script = ScriptOf(a_quest, RadiantRules::ATTACK_SCRIPT);
			const auto waiting = script ? Papyrus::Variable(*script, RadiantRules::ATTACK_WAITING) : nullptr;
			if (!waiting || !waiting->is<bool>()) {
				return;
			}
			const bool set = RE::BSScript::get<bool>(*waiting);
			const bool running = (a_quest->data.flags & QUEST_RUNNING) != 0;
			const auto clock = RadiantRules::LetGo(a_held, set, running, QuestStageLayout::Done(a_quest));
			if (clock == RadiantRules::AttackClock::kLeft) {
				return;
			}
			if (set) {
				*waiting = false;
			}
			++attacksLet;
			if (clock == RadiantRules::AttackClock::kResumed) {
				StartAttackTimer(script, RadiantRules::ATTACK_TIMER_RESUMED);
				++attacksResumed;
			} else {
				CancelAttackTimer(script);
				++attackTimersCancelled;
			}
			REX::INFO("RadiantSync: {:08X} '{}': its own attack is let go, its clock {}{}", a_quest->GetFormID(), QuestName(a_quest),
				clock == RadiantRules::AttackClock::kResumed ? "started again (an hour)" : "cancelled", running ? "" : " (it isn't running)");
		}

		void Restore(std::vector<Saved>& a_saved)
		{
			for (auto& saved : a_saved) {
				saved.alias->flags = static_cast<RE::BGSBaseAlias::FLAGS>(saved.flags);
				saved.alias->fillType = saved.fillType;
				if (const auto ref = AsRef(saved.alias)) {
					std::ranges::copy(saved.data, ref->fillData.data);
					ref->conditions = saved.conditions;
				} else if (const auto loc = AsLoc(saved.alias)) {
					loc->forcedLoc = saved.forcedLoc;
					loc->conditions = saved.conditions;
				}
			}
			a_saved.clear();
		}

		std::uint64_t RefWord(std::uint32_t a_form)
		{
			if (a_form == 0) {
				return 0;
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_form);
			if (!ref) {
				return 0;
			}
			switch (calibration.ref) {
			case RefRep::kPointer:
				return reinterpret_cast<std::uint64_t>(ref);
			case RefRep::kFormId:
				return a_form;
			case RefRep::kHandle:
				{
					auto handle = ref->GetHandle();
					return handle.get_handle();
				}
			default:
				return 0;
			}
		}

		// Forces the plan's aliases on the quest's definitions (put back by Restore). False: one couldn't be.
		bool Force(RE::TESQuest* a_quest, const RadiantRules::Plan& a_plan, std::vector<Saved>& a_saved)
		{
			const auto entry = RadiantSync::EntryOf(a_quest->GetFormID());
			const bool triggered = entry && (RadiantRules::IsTriggered(entry->file, entry->quest) || entry->planned);  // the owner's game has judged a planned job's picks too
			for (const auto& force : a_plan.forces) {
				const auto it = std::ranges::find_if(a_quest->aliases, [&](const RE::BGSBaseAlias* a_alias) { return a_alias && a_alias->aliasID == force.alias; });
				if (it == a_quest->aliases.end()) {
					Restore(a_saved);
					return false;
				}
				const auto alias = *it;
				Saved      saved{ alias, Flags(alias), alias->fillType };
				// An optional alias picks between the quest's ways by this game's state (a settlement the friend's game has unowned
				// and this one owned): the friend's way is taken, its conditions lifted for the start, and a reference another quest
				// of this game reserves allowed. A needed alias keeps its own (a target that fails them here fails the start: the run
				// stays each player's own), but a Rogue Robot run's, picked by where the owner's player stood, has its conditions
				// lifted too (RadiantRules::LiftsConditions).
				const bool lift = force.form != 0 && (Flags(alias) & RadiantRules::ALIAS_OPTIONAL);
				const bool liftConditions = force.form != 0 && RadiantRules::LiftsConditions(lift, triggered);
				if (const auto ref = AsRef(alias); ref && force.kind == Kind::kRef) {
					std::ranges::copy(ref->fillData.data, saved.data.begin());
					saved.conditions = ref->conditions;
					const auto word = RefWord(force.form);
					if (force.form != 0 && word == 0) {
						Restore(a_saved);
						return false;
					}
					a_saved.push_back(saved);
					ref->fillData.data[0] = word;
					ref->fillData.data[1] = 0;
					ref->fillData.data[2] = 0;
					ref->fillType = REF_FORCED;
					if (liftConditions) {
						ref->conditions = nullptr;
					}
				} else if (const auto loc = AsLoc(alias); loc && force.kind == Kind::kLoc) {
					saved.forcedLoc = loc->forcedLoc;
					saved.conditions = loc->conditions;
					const auto location = force.form ? RE::TESForm::GetFormByID<RE::BGSLocation>(force.form) : nullptr;
					if (force.form != 0 && !location) {
						Restore(a_saved);
						return false;
					}
					a_saved.push_back(saved);
					loc->forcedLoc = location;
					loc->fillType = *calibration.locForced;
					if (liftConditions) {
						loc->conditions = nullptr;
					}
				} else {
					Restore(a_saved);
					return false;
				}
				// A lifted pick is taken even when another quest of this game reserves it (the settlement this game owns): see
				// RadiantRules::ForcedFlags.
				alias->flags = static_cast<RE::BGSBaseAlias::FLAGS>(RadiantRules::ForcedFlags(Flags(alias), lift));
			}
			// Taken from its place by the game (PlacePick): its conditions, which the owner's game has judged, as above, and what the
			// place's list would leave out here (RadiantRules::TakenFlags).
			for (const auto& take : a_plan.fromPlace) {
				const auto it = std::ranges::find_if(a_quest->aliases, [&](const RE::BGSBaseAlias* a_alias) { return a_alias && a_alias->aliasID == take.alias; });
				const auto ref = it != a_quest->aliases.end() ? AsRef(*it) : nullptr;
				if (ref && take.only) {
					const bool lift = (Flags(ref) & RadiantRules::ALIAS_OPTIONAL) != 0;
					Saved      saved{ ref, Flags(ref), ref->fillType };
					std::ranges::copy(ref->fillData.data, saved.data.begin());
					saved.conditions = ref->conditions;
					a_saved.push_back(saved);
					ref->flags = static_cast<RE::BGSBaseAlias::FLAGS>(RadiantRules::TakenFlags(Flags(ref), lift));
					if (RadiantRules::LiftsConditions(lift, triggered)) {
						ref->conditions = nullptr;
					}
				}
			}
			return true;
		}

		// Whether Force could force every alias of the plan, without forcing any: asked before this game's own run is stopped
		// for a friend's, so a start that can't be made leaves ours running.
		bool CanForce(RE::TESQuest* a_quest, const RadiantRules::Plan& a_plan)
		{
			for (const auto& force : a_plan.forces) {
				const auto it = std::ranges::find_if(a_quest->aliases, [&](const RE::BGSBaseAlias* a_alias) { return a_alias && a_alias->aliasID == force.alias; });
				if (it == a_quest->aliases.end()) {
					return false;
				}
				if (AsRef(*it) && force.kind == Kind::kRef) {
					if (force.form != 0 && RefWord(force.form) == 0) {
						return false;
					}
				} else if (AsLoc(*it) && force.kind == Kind::kLoc) {
					if (force.form != 0 && !RE::TESForm::GetFormByID<RE::BGSLocation>(force.form)) {
						return false;
					}
				} else {
					return false;
				}
			}
			return true;
		}

		// Makes a_ids optional on the quest's definitions for one start (RadiantRules::LoosenedFlags), each saved in a_saved
		// as Force's are and put back by Restore; one Force saved already is left as it is. The aliases loosened, named for
		// the log (empty: none).
		std::string Loosen(RE::TESQuest* a_quest, std::span<const std::uint32_t> a_ids, std::vector<Saved>& a_saved)
		{
			std::string names;
			for (const auto id : a_ids) {
				const auto it = std::ranges::find_if(a_quest->aliases, [&](const RE::BGSBaseAlias* a_alias) { return a_alias && a_alias->aliasID == id; });
				if (it == a_quest->aliases.end() || std::ranges::contains(a_saved, *it, &Saved::alias)) {
					continue;
				}
				const auto alias = *it;
				Saved      saved{ alias, Flags(alias), alias->fillType };
				if (const auto ref = AsRef(alias)) {
					std::ranges::copy(ref->fillData.data, saved.data.begin());
					saved.conditions = ref->conditions;
				} else if (const auto loc = AsLoc(alias)) {
					saved.forcedLoc = loc->forcedLoc;
					saved.conditions = loc->conditions;
				} else {
					continue;
				}
				a_saved.push_back(saved);
				alias->flags = static_cast<RE::BGSBaseAlias::FLAGS>(RadiantRules::LoosenedFlags(Flags(alias)));
				const char* name = alias->aliasName.c_str();
				names += std::format("{}'{}' ({})", names.empty() ? "" : ", ", name ? name : "", id);
			}
			return names;
		}

		// A start that failed (a_failed) because the game couldn't fill an alias it needs, asked once more with those of
		// a_candidates that must fill loosened (RadiantRules::LoosenOnRetry, RetriesLoosened), its definitions as they are
		// (forced still; the loosened ones join a_saved, put back with them). What the start came to: a_failed when it isn't
		// asked again.
		QuestStart::Result StartLoosened(RE::TESQuest* a_quest, std::span<const std::uint32_t> a_candidates, std::vector<Saved>& a_saved, QuestStart::Result a_failed,
			std::string_view a_who)
		{
			if (a_failed.started || a_candidates.empty()) {
				return a_failed;
			}
			const auto aliases = AliasesOf(a_quest);
			const auto loosen = RadiantRules::LoosenOnRetry(a_candidates, Rules(aliases));
			if (!RadiantRules::RetriesLoosened(a_failed.noFill, loosen.size(), QuestStart::Judge(a_quest) == QuestStartRules::Verdict::kStart)) {
				return a_failed;
			}
			const auto names = Loosen(a_quest, loosen, a_saved);
			if (names.empty()) {
				return a_failed;
			}
			auto result = QuestStart::Start(a_quest);
			if (result.started) {
				REX::INFO("RadiantSync: {} of {:08X} '{}': the game couldn't fill an alias it needs, so it was started again with {} loosened (free to stay empty here): it runs",
					a_who, a_quest->GetFormID(), QuestName(a_quest), names);
				return result;
			}
			REX::INFO("RadiantSync: {} of {:08X} '{}': the game couldn't fill an alias it needs, and started again with {} loosened it didn't start either: {}", a_who,
				a_quest->GetFormID(), QuestName(a_quest), names, result.why);
			result.why = std::format("{} (asked again with {} loosened: {})", a_failed.why, names, result.why);
			return result;
		}

		// This game's own runs, each stopped for a friend's that then didn't start here, or stopped as hollow (SweepHollow):
		// started again, once each has stopped, with its own fills (the giver hands it out as before). Several at once
		// (two hollow jobs whose waits end together), one quest once; one started a frame (a start runs scripts).
		struct Restart
		{
			std::uint32_t     quest = 0;
			Clock::time_point since{};
			std::string       why;
		};
		std::vector<Restart> restarts;
		std::uint32_t        restarted = 0;

		bool Restarting(std::uint32_t a_quest)
		{
			return std::ranges::contains(restarts, a_quest, &Restart::quest);
		}

		// ---- Radiants a trigger rolls (RadiantRules::TRIGGERED: Automatron's Rogue Robot jobs) ------------

		bool Triggered(std::uint32_t a_quest)
		{
			const auto entry = RadiantSync::EntryOf(a_quest);
			return entry && RadiantRules::IsTriggered(entry->file, entry->quest);
		}

		// The family of a quest a trigger rolls (RadiantRules::TRIGGER_FAMILIES: Automatron's Rogue Robot jobs, Nuka-World's
		// cache jobs), by its runtime form ID; null for any other.
		const RadiantRules::TriggerFamily* FamilyOf(std::uint32_t a_quest)
		{
			const auto entry = RadiantSync::EntryOf(a_quest);
			return entry ? RadiantRules::FamilyOf(entry->file, entry->quest) : nullptr;
		}

		// Whether this mod stops a run of the quest through TriggerStop (RadiantRules::StopsByTrigger), not stopquest alone.
		bool StopsByTrigger(std::uint32_t a_quest)
		{
			const auto entry = RadiantSync::EntryOf(a_quest);
			return entry && RadiantRules::StopsByTrigger(entry->file, entry->quest);
		}

		// The runs of the family this mod stops (ours given way to a friend's at their trigger, a friend's started here with
		// other markers, a friend's older run at the trigger of their new one, or one left hollow), step by step
		// (RadiantRules::NextStopStep): STOP_SETTLE_WAIT, then their 1000 where it isn't done (RadiantRules::STOP_REARM: the
		// trigger armed again), STOP_REARM_WAIT for its fragment to read the TRIGGER alias, then the stop: booked with Spawns
		// in a session (every actor their aliases made removed first), again while it still runs, by the console out of one
		// or when the booked stop never comes. Kept until the quest has actually stopped (or the stop is given up): never
		// handed out (Begin), never judged at its trigger, and a friend's run at the same trigger or of the same quest waits
		// (StartWaitsHere). Only then is DLC01PlayerOnRadiant set back to 0, unless another run of the family holds it.
		struct TriggerStop
		{
			std::uint32_t                    quest = 0;
			std::uint32_t                    trigger = 0;  // what its TRIGGER held as the stop began (the stop clears the alias)
			Clock::time_point                rearmAt{};    // STOP_SETTLE_WAIT after the stop began
			Clock::time_point                stopAt{};     // STOP_REARM_WAIT after its 1000 (or rearmAt, with none to set)
			std::optional<Clock::time_point> bookedAt;     // the first booking with Spawns
			Clock::time_point                lastBookAt{};
			std::optional<Clock::time_point> directAt;  // the console's stopquest
			bool                             needsRearm = false;
			bool                             rearmed = false;
			bool                             clearOnRadiant = false;
			bool                             ours = false;  // the player's own run (shared or not yet), not a friend's: RadiantRules::ClearsOnRadiant
			std::uint16_t                    rearmStage = RadiantRules::STOP_REARM;  // its family's (TriggerFamily::rearm): 1000, a cache job's 255
			std::uint16_t                    offStage = RadiantRules::NO_STAGE;      // its family's (TriggerFamily::off): a cache job's 10
			std::vector<RE::ObjectRefHandle> actors;  // its made actors, read while it ran (Spawns::RunActors)
			std::string                      why;
		};
		std::vector<TriggerStop> triggerStops;
		std::uint32_t            triggerYields = 0, triggerKept = 0, triggerStopped = 0, triggerRearms = 0, triggerSwept = 0, onRadiantCleared = 0;
		std::uint32_t            holdersStopped = 0;  // friends' runs for which jobs of ours holding their targets were stopped (HoldersOf)
		std::uint32_t            triggerRebooked = 0, triggerStoppedDirect = 0, triggerGivenUp = 0, triggerRearmedDirect = 0;

		bool StoppingTriggered(std::uint32_t a_quest)
		{
			return std::ranges::contains(triggerStops, a_quest, &TriggerStop::quest);
		}

		// Followed runs of a family whose rearm stage is its shutdown stage, stopped here as the owner's stopped
		// (RadiantRules::StopsAtShutdown), by quest and run (RadiantRules::ShutStops). Booked with Spawns in a session (its
		// 255 already removed the copies), stopped by the console out of one or once STOP_DIRECT_WAIT has passed.
		bool               FollowsRun(std::uint32_t a_quest);              // below
		std::optional<Run> FollowedRunOf(std::uint32_t a_quest);           // below

		RadiantRules::ShutStops shutStops;
		RadiantRules::ReloadMarks reloadMarks;  // whether each copy's owner loaded a save that lost its run (RadiantRules::PaidAlready)
		std::uint32_t           shutStopped = 0, shutStoppedDirect = 0, supersededStopped = 0, orphansStopped = 0, orphanRerollsDeclined = 0;

		// The runs our copy of the quest stands for (RadiantRules::SupersedesOld): the book's, and the one followed here
		// (kept by the follower when the book no longer shares it).
		std::vector<Run> RunsHere(std::uint32_t a_quest)
		{
			const auto       runs = book.RunsOf(a_quest);
			std::vector<Run> out(runs.begin(), runs.end());
			const auto&      entries = followed.Entries();
			if (const auto it = entries.find(a_quest); it != entries.end() && !std::ranges::contains(out, it->second.run)) {
				out.push_back(it->second.run);
			}
			return out;
		}

		void ShutdownFrame(Clock::time_point a_now, bool a_booksHere)
		{
			reloadMarks.Prune([&](std::uint32_t a_quest) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
				return quest && (quest->data.flags & QUEST_RUNNING);
			});
			shutStops.Prune([&](const RadiantRules::ShutStops::Stop& a_stop) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_stop.quest);
				return quest && (quest->data.flags & QUEST_RUNNING) && FollowedRunOf(a_stop.quest) == a_stop.run;
			});
			std::vector<std::uint32_t> ids;
			for (const auto& [id, entry] : followed.Entries()) {
				ids.push_back(id);
			}
			for (const auto id : ids) {
				const auto family = FamilyOf(id);
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				const auto run = FollowedRunOf(id);
				if (!family || !quest || !run) {
					continue;
				}
				const bool running = quest->data.flags & QUEST_RUNNING;
				if (running && family->paid != RadiantRules::NO_STAGE) {
					reloadMarks.Followed(id, *run);  // the copy's mark, begun as it is first followed
				}
				if (!RadiantRules::StopsAtShutdown(*family, FollowsRun(id), QuestStageLayout::Done(quest), running)) {
					continue;
				}
				const auto [stop, first] = shutStops.Mark(id, *run, a_now);
				if (first) {
					++shutStopped;
					REX::INFO("RadiantSync: {:08X} '{}': player {}'s {} of run {} (its shutdown stage: their quest stopped) is done here: stopped here too", id, QuestName(quest),
						run->origin, family->rearm, run->serial);
				}
				if (a_booksHere && a_now - stop->since < RadiantRules::STOP_DIRECT_WAIT) {
					Spawns::StopQuestRun(id);  // one booking a quest (Spawns keeps it), booked again after a load or a session's end
				} else if (!std::exchange(stop->direct, true)) {
					ConsoleQueue::Run(std::format("stopquest {:08X}", id));
					++shutStoppedDirect;
					REX::INFO("RadiantSync: {:08X} stopped by the console ({})", id, a_booksHere ? "its booked stop never came" : "out of a session");
				}
			}
		}

		void StopTriggered(RE::TESQuest* a_quest, std::string a_why, bool a_ours = false)
		{
			if (!a_quest) {
				return;
			}
			const auto id = a_quest->GetFormID();
			if (StoppingTriggered(id)) {
				return;
			}
			const auto family = FamilyOf(id);
			const auto done = QuestStageLayout::Done(a_quest);
			const auto steps = family ? RadiantRules::StopStepsOf(*family, done) : RadiantRules::StopStepsOf(done);
			const auto trigger = a_quest->GetAliasedRef(RadiantRules::TRIGGER_ALIAS).get();
			const auto now = Clock::now();
			TriggerStop stop;
			stop.quest = id;
			stop.trigger = trigger ? trigger->GetFormID() : 0u;
			stop.rearmAt = now + RadiantRules::STOP_SETTLE_WAIT;
			stop.stopAt = stop.rearmAt;
			stop.needsRearm = steps.rearm;
			stop.clearOnRadiant = steps.clearOnRadiant;
			stop.ours = a_ours;
			if (family) {
				stop.rearmStage = family->rearm;
				stop.offStage = family->off;
			}
			stop.actors = Spawns::RunActors(id);
			stop.why = std::move(a_why);
			REX::INFO("RadiantSync: {:08X} '{}' at the trigger {:08X} is stopped: {} ({})", id, QuestName(a_quest), stop.trigger, stop.why,
				steps.rearm                                                                 ? std::format("its {} first, which arms the trigger again", stop.rearmStage) :
				stop.offStage != RadiantRules::NO_STAGE && !std::ranges::contains(done, stop.offStage) ? std::format("its trigger was never turned off (no {}): no {}", stop.offStage, stop.rearmStage) :
				                                                                              std::format("its {} done already", stop.rearmStage));
			triggerStops.push_back(std::move(stop));
		}

		// A paid copy that its owner's load let go, never sent again (RadiantRules::ReloadMarks, Orphaned): stopped, so it
		// doesn't hold its giver busy, and its owner's re-roll of it turned down when it comes (TurnsDown).
		void OrphanFrame(Clock::time_point a_now)
		{
			std::vector<std::uint32_t> due;
			for (const auto& mark : reloadMarks.Marks()) {
				const auto family = FamilyOf(mark.quest);
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(mark.quest);
				if (!family || !quest || OursRun(mark.quest)) {
					continue;
				}
				const bool paid = std::ranges::contains(QuestStageLayout::Done(quest), family->paid);
				if (reloadMarks.OrphanDue(mark.quest, followed.Follows(mark.quest), paid, a_now, RadiantRules::RELOAD_GRACE)) {
					due.push_back(mark.quest);
				}
			}
			for (const auto id : due) {
				const auto run = std::ranges::find(reloadMarks.Marks(), id, &RadiantRules::ReloadMarks::Mark::quest)->run;
				reloadMarks.Orphaned(id);
				++orphansStopped;
				StopTriggered(RE::TESForm::GetFormByID<RE::TESQuest>(id),
					std::format("player {}'s run {} of it, paid here, is gone from their game (they loaded a save without it and never sent it again); their next new run of it is turned down", run.origin, run.serial));
			}
		}

		// Whether a run of the family other than a_except holds DLC01PlayerOnRadiant here
		// (RadiantRules::HoldsOnRadiant, SetsOnRadiant).
		bool OtherHoldsOnRadiant(std::uint32_t a_except);

		// A run of the family that stopped before its 1000 (in the settle: the player's resetquest, the game's own stop): its
		// trigger armed again as the 1000 would (RETriggerScript.ReArmTrigger), or the trigger waits for its own timer.
		void RearmTrigger(const TriggerStop& a_stop)
		{
			const auto ref = a_stop.trigger ? SaveGuard::LookUp<RE::TESObjectREFR>(a_stop.trigger) : nullptr;
			const bool called = ref && Papyrus::CallMethod(ref, "RETriggerScript", "ReArmTrigger", false);
			if (called) {
				++triggerRearmedDirect;
			}
			REX::INFO("RadiantSync: {:08X} stopped before its {}: its trigger {:08X} {}", a_stop.quest, a_stop.rearmStage, a_stop.trigger,
				called ? "armed again directly (RETriggerScript.ReArmTrigger)" : "couldn't be armed again (no RETriggerScript on it here): it waits for its own timer");
		}

		// a_booksHere: Spawns stops what is booked now (its Frame runs: welcomed, in the world).
		void TriggerStopFrame(Clock::time_point a_now, bool a_booksHere)
		{
			for (auto it = triggerStops.begin(); it != triggerStops.end();) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(it->quest);
				const bool running = quest && (quest->data.flags & QUEST_RUNNING);
				if (running && !it->bookedAt && !it->directAt) {
					// Read again while it runs: an actor its aliases made since goes too, should it stop by itself.
					if (auto actors = Spawns::RunActors(it->quest); !actors.empty()) {
						it->actors = std::move(actors);
					}
				}
				RadiantRules::StopFacts facts;
				facts.running = running;
				// A trigger turned off since the stop began (a cache job's 10, queued then: its player took it in the settle) is
				// armed again too.
				const bool turnedOff = it->offStage != RadiantRules::NO_STAGE && quest && QuestStageLayout::IsStageDone(quest, it->offStage);
				facts.needsRearm = (it->needsRearm || turnedOff) && quest && !QuestStageLayout::IsStageDone(quest, it->rearmStage);
				facts.rearmed = it->rearmed;
				facts.rearmDue = a_now >= it->rearmAt;
				facts.stopDue = a_now >= it->stopAt;
				facts.stopBooked = it->bookedAt.has_value();
				facts.booksHere = a_booksHere;
				facts.rebookDue = it->bookedAt && a_now - it->lastBookAt >= RadiantRules::STOP_BOOK_WAIT;
				facts.directDue = it->bookedAt && a_now - *it->bookedAt >= RadiantRules::STOP_DIRECT_WAIT;
				facts.stoppedDirect = it->directAt.has_value();
				facts.giveUpDue = it->directAt && a_now - *it->directAt >= RadiantRules::STOP_GIVE_UP_WAIT;
				const auto step = RadiantRules::NextStopStep(facts);
				// Read as the stop is given up, not as it began: our run not handed out yet as it gave way may be by now (its 20).
				const auto family = FamilyOf(it->quest);
				const bool playersOwn = step == RadiantRules::StopStep::kGiveUp && it->ours && running && family &&
				                        RadiantRules::HoldsOnRadiant(*family, QuestStageLayout::Done(quest));
				switch (step) {
				case RadiantRules::StopStep::kWait:
					++it;
					continue;
				case RadiantRules::StopStep::kRearm:
					ConsoleQueue::Run(std::format("setstage {:08X} {}", it->quest, it->rearmStage));
					it->rearmed = true;
					it->stopAt = a_now + RadiantRules::STOP_REARM_WAIT;
					++triggerRearms;
					++it;
					continue;
				case RadiantRules::StopStep::kRearmTrigger:
					RearmTrigger(*it);
					it->rearmed = true;
					++it;
					continue;
				case RadiantRules::StopStep::kStop:
					// Its actors removed first, loaded or not; the quest stops in Spawns' Frame. Booked again while it still runs:
					// a session's end or a load drops Spawns' booked stops.
					if (it->bookedAt) {
						++triggerRebooked;
						REX::INFO("RadiantSync: {:08X} still runs {} ms after its stop was booked: booked again", it->quest,
							std::chrono::duration_cast<std::chrono::milliseconds>(a_now - *it->bookedAt).count());
					} else {
						it->bookedAt = a_now;
					}
					it->lastBookAt = a_now;
					Spawns::StopQuestRun(it->quest);
					++it;
					continue;
				case RadiantRules::StopStep::kStopNow:
					// Out of a session (Spawns' Frame doesn't run), or the booked stop never came: the console's stop, whose own
					// clean-up deletes what the quest's aliases made; in a session the actors read go through Spawns too.
					if (a_booksHere && !it->actors.empty()) {
						Spawns::RemoveRunActors(it->quest, it->actors);
					}
					ConsoleQueue::Run(std::format("stopquest {:08X}", it->quest));
					it->directAt = a_now;
					++triggerStoppedDirect;
					REX::INFO("RadiantSync: {:08X} stopped by the console ({})", it->quest,
						it->bookedAt ? "its booked stop never came" : "out of a session, where Spawns stops nothing booked");
					++it;
					continue;
				case RadiantRules::StopStep::kSweep:
					// It stopped by itself (an assault's own 1000 completes it), its aliases cleared: the actors read while it ran.
					if (!it->actors.empty()) {
						Spawns::RemoveRunActors(it->quest, it->actors);
						++triggerSwept;
					}
					REX::INFO("RadiantSync: {:08X} stopped by itself before our stop; {} actor(s) its aliases held go", it->quest, it->actors.size());
					break;
				case RadiantRules::StopStep::kOver:
					REX::INFO("RadiantSync: {:08X} has stopped ({}): the stop is over{}", it->quest, it->why, it->rearmed ? std::format(", its {} set first", it->rearmStage) : std::string{});
					break;
				case RadiantRules::StopStep::kGiveUp:
					// The job runs on. The player's own handed out here keeps the global (its own 500 clears it); anything else, a
					// friend's left running, has it set back all the same (RadiantRules::ClearsOnRadiant).
					++triggerGivenUp;
					REX::WARN("RadiantSync: {:08X} still runs {} s after the console's stop: the stop is given up, the job runs on here ({}){}", it->quest,
						std::chrono::duration_cast<std::chrono::seconds>(a_now - *it->directAt).count(), it->why,
						playersOwn ? "; the player's own job, handed out here: DLC01PlayerOnRadiant left to it" : "; not the player's own job: DLC01PlayerOnRadiant set back all the same");
					break;
				}
				if (RadiantRules::ClearsOnRadiant(step, it->clearOnRadiant, playersOwn) && !OtherHoldsOnRadiant(it->quest)) {
					if (const auto global = RE::TESForm::GetFormByID<RE::TESGlobal>((it->quest & 0xFF000000u) | RadiantRules::ON_RADIANT_GLOBAL)) {
						if (global->value != 0.0f) {
							global->value = 0.0f;
							++onRadiantCleared;
							REX::INFO("RadiantSync: {:08X}: DLC01PlayerOnRadiant set back to 0 as it stopped before its 500 (or no Rogue Robot job would roll here again)", it->quest);
						}
					}
				}
				++triggerStopped;
				it = triggerStops.erase(it);
			}
		}

		// Whether a friend's run waits before it starts here (RadiantRules::StartWaits): the game's own stop of the quest's
		// last run, or a stop of ours of a run of the family at their trigger or of the same quest, not over yet.
		bool StartWaitsHere(RE::TESQuest* a_quest, const Protocol::RadiantStart& a_start)
		{
			std::uint32_t trigger = 0;
			if (Triggered(a_quest->GetFormID())) {
				if (const auto theirs = RadiantRules::TriggerOf(a_start.fills)) {
					trigger = Resolve(Kind::kRef, theirs).value_or(0u);
				}
			}
			std::vector<RadiantRules::TriggerStopAt> stops;
			for (const auto& stop : triggerStops) {
				stops.push_back({ stop.quest, stop.trigger });
			}
			return RadiantRules::StartWaits(StopUnderWay(a_quest), a_quest->GetFormID(), trigger, stops);
		}

		// ---- The run's owner's stages in a game that follows it (RadiantRules::Holds) ---------------------------

		// The owner's stages held here (marked done ahead, its own script never to set them), each until the owner's comes;
		// and the owner's that came, to set once no earlier stage of the run waits in the queue, or HELD_DUE_LIMIT after
		// (RadiantRules::HeldDue).
		struct Owed
		{
			std::uint32_t     quest = 0;
			std::uint16_t     stage = 0;
			std::uint32_t     from = 0;
			Clock::time_point since{};
		};
		std::set<std::pair<std::uint32_t, std::uint16_t>> holds;
		std::set<std::pair<std::uint32_t, std::uint16_t>> fromOwner;  // the owner's set here (SetHeldStage): real, never a leftover mark
		std::set<std::uint32_t>                            gaveWay;    // our run gave way to a friend's of it with the same targets, and follows theirs
		std::vector<Owed>                                  owed;
		std::map<std::uint32_t, std::vector<std::uint16_t>> ownersStages;  // by quest: its StageRules kEach stages, looked up once
		bool                                               repairDue = false;  // a load: leftover held marks to let go (RepairHeld)
		std::optional<Clock::time_point>                   repairAt;
		std::uint32_t stagesHeld = 0, heldSet = 0, heldReleased = 0, heldLate = 0, heldAdopted = 0, heldRepaired = 0;

		std::vector<std::uint32_t> TriggeredHere();

		// The quest's owner's stages (its StageRules kEach rows), ascending.
		const std::vector<std::uint16_t>& OwnersStagesOf(std::uint32_t a_quest)
		{
			auto [it, fresh] = ownersStages.try_emplace(a_quest);
			if (fresh) {
				if (const auto entry = RadiantSync::EntryOf(a_quest)) {
					it->second = StageRules::EachStages(static_cast<StageRules::File>(entry->file), entry->quest);
				}
			}
			return it->second;
		}

		// Whether the quest's stage is its run's owner's (a StageRules kEach row of a shared radiant).
		bool OwnersStage(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			return std::ranges::contains(OwnersStagesOf(a_quest), a_stage);
		}

		// Whether this game follows a friend's run of the quest (shared here, their actors standing for its own): a friend's
		// run, or ours that gave way to theirs of the same quest with the same targets (gaveWay: both runs in the book).
		bool FollowsRun(std::uint32_t a_quest)
		{
			return RadiantRules::FollowsTheirs(followed.Follows(a_quest), book.Shares(a_quest), OursRun(a_quest), gaveWay.contains(a_quest));
		}

		// Whether an owner's stage done here is a held mark left over: none of what the stage leaves once really set is here
		// (RadiantRules::TraceOf, HeldLeftover).
		bool HeldLeftoverHere(RE::TESQuest* a_quest, std::uint16_t a_stage)
		{
			const auto entry = RadiantSync::EntryOf(a_quest);
			if (!entry || fromOwner.contains({ a_quest->GetFormID(), a_stage })) {
				return false;
			}
			const auto trace = RadiantRules::TraceOf(a_stage, StageRules::ShownBy(static_cast<StageRules::File>(entry->file), entry->quest, a_stage));
			std::vector<std::uint16_t> shown;
			for (const auto objective : a_quest->objectives) {
				if (objective && (static_cast<std::int32_t>(objective->state) & 7) != 0) {
					shown.push_back(objective->index);
				}
			}
			return RadiantRules::HeldLeftover(trace, QuestStageLayout::Done(a_quest), shown);
		}

		void HoldOwnersStages(std::uint32_t a_quest)
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
			if (!quest || !(quest->data.flags & QUEST_RUNNING) || !FollowsRun(a_quest)) {
				return;
			}
			for (const auto stage : OwnersStagesOf(a_quest)) {
				if (holds.contains({ a_quest, stage }) || fromOwner.contains({ a_quest, stage })) {
					continue;
				}
				if (!QuestStageLayout::IsStageDone(quest, stage)) {
					if (QuestStageLayout::MarkDone(quest, stage)) {
						OurActs::Note(quest->GetFormID(), OurActs::By::kRadiantSync, OurActs::Act::kStageMarked, stage);
						holds.insert({ a_quest, stage });
						++stagesHeld;
						REX::INFO("RadiantSync: {:08X} '{}' stage {} is held here, the run's owner's (its script never runs here: marked done until the owner's comes, never reported)",
							a_quest, QuestName(quest), stage);
					}
				} else if (HeldLeftoverHere(quest, stage)) {
					// A held mark from before (a save made while following, loaded now): held as if marked now, so it is let go
					// once the run isn't followed.
					holds.insert({ a_quest, stage });
					++heldAdopted;
					REX::INFO("RadiantSync: {:08X} '{}' stage {} reads done with nothing of it here (a held mark from a save): held again as the run is followed",
						a_quest, QuestName(quest), stage);
				}
			}
		}

		// After a load: the owner's stages of the family's runs not followed here that read done with nothing of them (a
		// held mark the save kept: RadiantRules::HeldLeftover) are let go, so the player's own play sets them with their
		// script (their own robots killed: the 40 and its 200). A run followed again is HoldOwnersStages's.
		void RepairHeld()
		{
			for (const auto id : TriggeredHere()) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				if (!quest || !(quest->data.flags & QUEST_RUNNING) || FollowsRun(id)) {
					continue;
				}
				for (const auto stage : OwnersStagesOf(id)) {
					if (QuestStageLayout::IsStageDone(quest, stage) && HeldLeftoverHere(quest, stage) && QuestStageLayout::ClearDone(quest, stage)) {
						++heldRepaired;
						REX::INFO("RadiantSync: {:08X} '{}' stage {} let go after the load: a held mark the save kept, with nothing of the stage here, and the run isn't followed",
							id, QuestName(quest), stage);
					}
				}
			}
		}

		// Every frame: the runs followed hold their owner's stages (a run followed again after a load, or a stage cleared
		// since); the owner's that came are set once due; holds of runs no longer followed while the quest runs on (the owner
		// left, the session ended, the job the player's own now) are let go, so its own script can set them; and after a
		// load, the held marks a save kept (RepairHeld).
		void HeldFrame(Clock::time_point a_now)
		{
			for (const auto& [id, entry] : followed.Entries()) {
				HoldOwnersStages(id);
			}
			std::erase_if(owed, [&](const Owed& a_owed) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_owed.quest);
				if (!quest || !(quest->data.flags & QUEST_RUNNING)) {
					holds.erase({ a_owed.quest, a_owed.stage });
					return true;
				}
				const auto waiting = QuestSync::Waiting(a_owed.quest);
				if (!RadiantRules::HeldDue(a_owed.stage, waiting, a_now - a_owed.since)) {
					return false;
				}
				if (!RadiantRules::HeldDue(a_owed.stage, waiting)) {
					++heldLate;
					std::string list;
					for (const auto stage : waiting) {
						list += std::format("{}{}", list.empty() ? "" : ",", stage);
					}
					REX::WARN("RadiantSync: {:08X} '{}': the owner's stage {} is set after {} s though earlier stage(s) {} of the run still wait in the queue",
						a_owed.quest, QuestName(quest), a_owed.stage, std::chrono::duration_cast<std::chrono::seconds>(a_now - a_owed.since).count(), list);
				}
				if (QuestSync::SetHeldStage(quest, a_owed.stage, a_owed.from)) {
					++heldSet;
					fromOwner.insert({ a_owed.quest, a_owed.stage });
				}
				holds.erase({ a_owed.quest, a_owed.stage });
				return true;
			});
			std::erase_if(holds, [&](const std::pair<std::uint32_t, std::uint16_t>& a_hold) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_hold.first);
				if (!quest || !(quest->data.flags & QUEST_RUNNING)) {
					return true;
				}
				if (FollowsRun(a_hold.first) || std::ranges::contains(owed, a_hold, [](const Owed& a_owed) { return std::pair{ a_owed.quest, a_owed.stage }; })) {
					return false;
				}
				if (QuestStageLayout::ClearDone(quest, a_hold.second)) {
					++heldReleased;
					REX::INFO("RadiantSync: {:08X} '{}' stage {} let go: the run isn't followed here any more and the quest runs on, its own now", a_hold.first, QuestName(quest),
						a_hold.second);
				}
				return true;
			});
			const auto runsNoMore = [](std::uint32_t a_quest) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
				return !quest || !(quest->data.flags & QUEST_RUNNING);
			};
			std::erase_if(fromOwner, [&](const std::pair<std::uint32_t, std::uint16_t>& a_set) { return runsNoMore(a_set.first); });
			std::erase_if(gaveWay, runsNoMore);
			if (repairDue && !repairAt) {
				repairAt = a_now + RadiantRules::HELD_REPAIR_WAIT;
			}
			if (repairAt && a_now >= *repairAt) {
				repairDue = false;
				repairAt.reset();
				RepairHeld();
			}
		}

		// The quest's aliases that must fill from the story manager's event (a reference's fill type 3; a location given by
		// the event, not through another alias, as StartWithEvent tells them), named for the log: a start with no event
		// (RestartFrame) can't fill them, and the game refuses it.
		std::string FromEventNeeded(RE::TESQuest* a_quest)
		{
			std::string names;
			for (const auto alias : a_quest->aliases) {
				if (!alias || alias->aliasID == NO_ALIAS || (Flags(alias) & RadiantRules::ALIAS_OPTIONAL)) {
					continue;
				}
				const auto ref = AsRef(alias);
				const auto loc = ref ? nullptr : AsLoc(alias);
				const bool fromEvent = (ref && ref->fillType == static_cast<std::uint16_t>(RE::BGSRefAlias::FILL_TYPE::kFromEvent)) ||
				                       (loc && loc->forcedFromEvent != 0xFFFFFFFF && loc->forcedFromAlias == 0xFFFFFFFF);
				if (fromEvent) {
					const char* name = alias->aliasName.c_str();
					names += std::format("{}'{}' ({})", names.empty() ? "" : ", ", name ? name : "", alias->aliasID);
				}
			}
			return names;
		}

		void RestartOwn(std::uint32_t a_quest, std::string a_why = "the friend's run didn't start here")
		{
			const auto entry = RadiantSync::EntryOf(a_quest);
			if (entry && !RadiantRules::Restarts(entry->file, entry->quest)) {
				// Its giver offers it only while it isn't running, or its trigger rolls it (RadiantRules::NOT_RESTARTED):
				// stopped is all it needs.
				REX::INFO("RadiantSync: {:08X} '{}': {}; this game's own run stays stopped, its giver offers it afresh", a_quest, QuestName(RE::TESForm::GetFormByID<RE::TESQuest>(a_quest)), a_why);
				return;
			}
			// None of the radiants started again has an alias filled from the event (RadiantRules::RESTARTED_WITHOUT_EVENT,
			// read 1.11.240); one that has (another plugin's edit) is told, as its start will be refused.
			if (const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest)) {
				if (const auto needed = FromEventNeeded(quest); !needed.empty()) {
					REX::WARN("RadiantSync: {:08X} '{}': {}; this game's own run is started again with no story event, which can't fill {} (read with none: another plugin's edit?), so the game will refuse it",
						a_quest, QuestName(quest), a_why, needed);
				}
			}
			if (!Restarting(a_quest)) {
				restarts.push_back(Restart{ a_quest, Clock::now(), std::move(a_why) });
			}
		}

		void RestartFrame()
		{
			const auto now = Clock::now();
			for (auto it = restarts.begin(); it != restarts.end(); ++it) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(it->quest);
				if (!quest) {
					restarts.erase(it);
					return;
				}
				if (quest->data.flags & QUEST_RUNNING) {
					// Still stopping (a stopquest of theirs a moment ago), or already started again by its own scripts.
					if (now - it->since >= START_TIMEOUT) {
						restarts.erase(it);
						return;
					}
					continue;
				}
				if (QuestStartRules::Waits(QuestStart::Judge(quest)) && now - it->since < START_TIMEOUT) {
					continue;  // its stop isn't over yet
				}
				// Started by the game's own start, with its own fills. One whose aliases only the story manager's event
				// fills can't be: the game then leaves it stopped, and its giver offers the next as ever.
				const auto id = it->quest;
				const auto why = std::move(it->why);
				restarts.erase(it);
				const auto result = QuestStart::Start(quest);
				if (result.started) {
					++restarted;
					REX::INFO("RadiantSync: {:08X} '{}': {}, so this game's own run was started again", id, QuestName(quest), why);
				} else {
					REX::INFO("RadiantSync: {:08X} '{}': {}, and this game's own run couldn't be started again: {}", id, QuestName(quest), why, result.why);
				}
				return;
			}
		}

		// ---- A cache job's enemy faction (RadiantRules::FACTION_*) ----

		// A cache job's script's EnemyCrimeFaction here (a_script holds the script while it is used), or null: no such script.
		RE::BSScript::Variable* EnemyFactionVariable(RE::TESQuest* a_quest, RE::BSTSmartPointer<RE::BSScript::Object>& a_script)
		{
			a_script = ScriptOf(a_quest, RadiantRules::FACTION_SCRIPT);
			return a_script ? Papyrus::Variable(*a_script, RadiantRules::FACTION_VARIABLE) : nullptr;
		}

		// The faction a script object stands for (a Faction's), or 0.
		std::uint32_t FactionIdOf(const RE::BSScript::Object* a_object)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm || !a_object) {
				return 0;
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  type = RE::BSScript::GetVMTypeID<RE::TESFaction>();
			if (!handles.HandleIsType(type, a_object->handle)) {
				return 0;
			}
			const auto faction = static_cast<RE::TESFaction*>(handles.GetObjectForHandle(type, a_object->handle));
			return faction ? faction->GetFormID() : 0u;
		}

		// The faction it holds, or 0 (none yet, or no such script).
		std::uint32_t EnemyFactionHere(RE::TESQuest* a_quest)
		{
			RE::BSTSmartPointer<RE::BSScript::Object> script;
			const auto                                variable = EnemyFactionVariable(a_quest, script);
			if (!variable || !variable->is<RE::BSScript::Object>()) {
				return 0;
			}
			return FactionIdOf(RE::BSScript::get<RE::BSScript::Object>(*variable).get());
		}

		// What our run of a cache job sends of its enemy faction (Protocol::RadiantStart::enemyFaction): 0 for any other quest.
		std::uint32_t EnemyFactionToSend(RE::TESQuest* a_quest)
		{
			const auto entry = a_quest ? RadiantSync::EntryOf(a_quest->GetFormID()) : nullptr;
			return entry && RadiantRules::SendsFaction(entry->file, entry->quest) ? EnemyFactionHere(a_quest) : 0u;
		}

		// The RQ manager's enemy associations in this game (RadiantRules::TakesFaction's a_associations): the AssociatedFaction
		// of each of DLC04_RQ_ManagerScript's FactionAssociations that is no Nuka-World gang, by file and form ID, reached
		// through the cache job's own script (its DLC04_RQ_Manager property). Empty when any of it can't be read.
		std::vector<RadiantRules::Filed> AssociationsHere(RE::TESQuest* a_quest)
		{
			std::vector<RadiantRules::Filed> out;
			const auto                 script = ScriptOf(a_quest, RadiantRules::FACTION_SCRIPT);
			const auto                 managerVar = script ? Papyrus::Variable(*script, "DLC04_RQ_Manager") : nullptr;
			if (!managerVar || !managerVar->is<RE::BSScript::Object>()) {
				return out;
			}
			const auto manager = RE::BSScript::get<RE::BSScript::Object>(*managerVar);
			const auto listVar = manager ? Papyrus::Variable(*manager, "FactionAssociations") : nullptr;
			if (!listVar || !listVar->is<RE::BSScript::Array>()) {
				return out;
			}
			const auto list = RE::BSScript::get<RE::BSScript::Array>(*listVar);
			for (std::uint32_t i = 0; list && i < list->size(); ++i) {
				const auto& element = (*list)[i];
				const auto  entry = element.is<RE::BSScript::Struct>() ? RE::BSScript::get<RE::BSScript::Struct>(element) : nullptr;
				const auto  faction = entry ? Papyrus::Field(*entry, "AssociatedFaction") : nullptr;
				const auto  gang = entry ? Papyrus::Field(*entry, "isNukaWorldGang") : nullptr;
				if (!faction || !faction->is<RE::BSScript::Object>() || (gang && gang->is<bool>() && RE::BSScript::get<bool>(*gang))) {
					continue;
				}
				const auto id = FactionIdOf(RE::BSScript::get<RE::BSScript::Object>(*faction).get());
				const auto form = id != 0 ? RE::TESForm::GetFormByID<RE::TESFaction>(id) : nullptr;
				if (const auto local = form ? LocalOf(form) : std::nullopt) {
					out.push_back(RadiantRules::Filed{ local->first, local->second });
				}
			}
			return out;
		}

		// A cache job's enemy faction by quest and run (RadiantRules::FactionBook): only the run this game follows is written.
		RadiantRules::FactionBook factions;
		std::uint32_t             factionsWritten = 0, factionStagesHeld = 0, factionStagesLate = 0, factionsRefused = 0, factionsMisread = 0;

		// The friend's run of the quest this game follows (its actors standing for the quest's own here), if any.
		std::optional<Run> FollowedRunOf(std::uint32_t a_quest)
		{
			if (!FollowsRun(a_quest)) {
				return std::nullopt;
			}
			const auto& entries = followed.Entries();
			const auto  it = entries.find(a_quest);
			return it != entries.end() ? std::optional<Run>{ it->second.run } : std::nullopt;
		}

		// A friend's run of a cache job heard (OnStart: before it is started, joined or turned down here), with the faction it
		// names, none too (written as None): kept for that run alone, written only once this game follows it (FactionFrame).
		void NoteFaction(const Protocol::RadiantStart& a_start)
		{
			const auto entry = RadiantSync::EntryOf(a_start.quest);
			if (entry && RadiantRules::SendsFaction(entry->file, entry->quest)) {
				factions.Heard(a_start.quest, Run{ a_start.playerId, a_start.serial }, a_start.enemyFaction, Clock::now());
			}
		}

		// Whether a friend's stage of the run is held here for its faction (and held: Take), or set as any.
		bool HoldForFaction(std::uint32_t a_quest, const Run& a_run, std::uint16_t a_stage, std::uint32_t a_from, bool a_live)
		{
			if (a_run.origin == self) {
				return false;
			}
			const auto entry = RadiantSync::EntryOf(a_quest);
			const bool reads = entry && RadiantRules::ReadsFaction(entry->file, entry->quest, a_stage);
			const auto follows = FollowedRunOf(a_quest);
			const auto before = factions.HoldCount();
			const bool holding = factions.HoldStage(a_quest, a_run, a_stage, a_live, a_from, reads, follows && *follows == a_run, book.RunsOf(a_quest), Clock::now());
			if (factions.HoldCount() > before) {
				++factionStagesHeld;
			}
			return holding;
		}

		// The want's target (RadiantRules::FactionTarget), decided once: the owner's faction where this game takes it
		// (RadiantRules::TakesFaction), else None. Never this game's own roll.
		void CheckFaction(RE::TESQuest* a_quest, RadiantRules::FactionBook::Want& a_want)
		{
			if (std::exchange(a_want.checked, true)) {
				return;
			}
			if (a_want.faction == 0) {
				a_want.target = 0;
				REX::INFO("RadiantSync: {:08X} '{}': player {}'s run {} has no enemy faction (their job's variable is empty): None is written here, not this game's own roll",
					a_want.quest, QuestName(a_quest), a_want.run.origin, a_want.run.serial);
				return;
			}
			const auto faction = RE::TESForm::GetFormByID<RE::TESFaction>(a_want.faction);
			const auto local = faction ? LocalOf(faction) : std::nullopt;
			const auto associations = AssociationsHere(a_quest);
			const auto filed = local ? std::optional<RadiantRules::Filed>{ RadiantRules::Filed{ local->first, local->second } } : std::nullopt;
			const bool takes = RadiantRules::TakesFaction(filed, associations);
			a_want.target = RadiantRules::FactionTarget(a_want.faction, takes);
			if (!takes) {
				++factionsRefused;
				REX::WARN("RadiantSync: {:08X} '{}': player {}'s enemy faction {:08X} isn't taken here ({}): None is written, not this game's own roll", a_want.quest,
					QuestName(a_quest), a_want.run.origin, a_want.faction,
					!filed                                                       ? "no faction of an official file by that id" :
					std::ranges::contains(RadiantRules::FACTION_REFUSED, *filed) ? "a faction never written by a friend's run" :
					associations.empty()                                         ? "the RQ manager's faction associations can't be read here" :
					                                                               std::format("not the crime faction of any of the RQ manager's {} enemy association(s) here", associations.size()));
			}
		}

		// Writes the want's target into our script of the quest where it holds anything else (RadiantRules::FactionWriteOf):
		// every frame, so a roll of this game's own (its 0 run again) is written over at once. A faction with no script
		// object here is written as None from then on. False: the variable isn't there, so the want is marked unwritable.
		bool WriteFaction(RE::TESQuest* a_quest, RadiantRules::FactionBook::Want& a_want, Clock::time_point a_now)
		{
			const auto                                here = EnemyFactionHere(a_quest);
			RE::BSTSmartPointer<RE::BSScript::Object> script;
			const auto                                variable = EnemyFactionVariable(a_quest, script);
			// Its script object is looked up only to be written: not at every look while it stands there.
			const bool                                stands = variable && here == a_want.target;
			const auto                                faction = !stands && a_want.target != 0 ? RE::TESForm::GetFormByID<RE::TESFaction>(a_want.target) : nullptr;
			const auto                                object = faction ? Papyrus::BoundObject(faction, "Faction", true, false) : nullptr;
			const auto                                write = RadiantRules::FactionWriteOf(here, a_want.target, variable != nullptr, stands || object != nullptr);
			if (write.unwritable) {
				a_want.unwritable = true;
				REX::WARN("RadiantSync: {:08X} '{}': player {}'s enemy faction {:08X} can't be written here (no {}.{}): its stages read none", a_want.quest, QuestName(a_quest),
					a_want.run.origin, a_want.target, RadiantRules::FACTION_SCRIPT, RadiantRules::FACTION_VARIABLE);
				return false;
			}
			if (write.fellBack) {
				REX::WARN("RadiantSync: {:08X} '{}': player {}'s enemy faction {:08X} has no script object here: None is written instead, not this game's own roll", a_want.quest,
					QuestName(a_quest), a_want.run.origin, a_want.target);
				a_want.target = write.value;
			}
			if (!write.write) {
				return true;
			}
			if (write.value != 0) {
				*variable = object;
			} else {
				*variable = nullptr;  // None
			}
			a_want.since = a_now;
			++factionsWritten;
			if (!std::exchange(a_want.logged, true)) {
				REX::INFO("RadiantSync: {:08X} '{}': {}.{} set to {:08X} for player {}'s run {} (theirs {:08X}; this game's roll was {:08X})", a_want.quest, QuestName(a_quest),
					RadiantRules::FACTION_SCRIPT, RadiantRules::FACTION_VARIABLE, write.value, a_want.run.origin, a_want.run.serial, a_want.faction, here);
			}
			return true;
		}

		// Warns once if this game's own stage reading the faction (its 11, set by its own script as its player comes to the
		// cache, not by the hold) ran with something other than what this game follows (RadiantRules::FactionMisread).
		void WarnMisread(RE::TESQuest* a_quest, RadiantRules::FactionBook::Want& a_want)
		{
			const auto entry = RadiantSync::EntryOf(a_want.quest);
			const auto stage = entry ? RadiantRules::FactionStageOf(entry->file, entry->quest) : std::nullopt;
			if (!stage) {
				return;
			}
			const bool done = QuestStageLayout::IsStageDone(a_quest, *stage);
			const auto here = EnemyFactionHere(a_quest);
			if (RadiantRules::FactionMisread(done, a_want.readDone, a_want.seen, here, a_want.target)) {
				++factionsMisread;
				REX::WARN("RadiantSync: {:08X} '{}': this game's stage {} ran with enemy faction {:08X} (before it {:08X}), not {:08X} for player {}'s run {}: SetPlayerEnemy may have "
						  "taken this game's own roll",
					a_want.quest, QuestName(a_quest), *stage, here, a_want.seen.value_or(here), a_want.target, a_want.run.origin, a_want.run.serial);
			}
			a_want.readDone = done;
			a_want.seen = here;
		}

		// Every frame: our script of each cache job this game follows from a friend's run holds what that run's owner's does:
		// their enemy faction where this game takes it, else None (never this game's own roll); and the stages held for it
		// are set once it has held that steadily (or at the limit, written once more first).
		void FactionFrame(Clock::time_point a_now)
		{
			const auto heard = [&](std::uint32_t a_quest, const Run& a_run) {
				return std::ranges::contains(book.RunsOf(a_quest), a_run) || (starting && starting->quest == a_quest && starting->run == a_run) ||
				       std::ranges::any_of(pending, [&](const Protocol::RadiantStart& a_start) {
						   return a_start.quest == a_quest && a_start.playerId == a_run.origin && a_start.serial == a_run.serial;
					   });
			};
			for (const auto& hold : factions.Forget(heard)) {
				REX::INFO("RadiantSync: {:08X} '{}': {} stage(s) of player {}'s run {} held for its enemy faction are dropped: the run isn't shared here any more", hold.quest,
					QuestName(RE::TESForm::GetFormByID<RE::TESQuest>(hold.quest)), hold.stages.size(), hold.run.origin, hold.run.serial);
			}
			// The runs this game follows of the quests that carry a faction: each made a want (none if its start named none) and
			// written. A pointer each into the book, which nothing adds to below.
			std::vector<std::uint32_t> quests;
			for (const auto& [id, entry] : followed.Entries()) {
				const auto radiant = RadiantSync::EntryOf(id);
				if (radiant && RadiantRules::SendsFaction(radiant->file, radiant->quest)) {
					quests.push_back(id);
				}
			}
			for (const auto id : quests) {
				const auto run = FollowedRunOf(id);
				if (run && std::ranges::contains(book.RunsOf(id), *run)) {
					factions.Ensure(id, *run, a_now);
				}
			}
			std::map<std::uint32_t, RadiantRules::FactionBook::Want*> writing;
			for (const auto id : quests) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				const auto want = quest && (quest->data.flags & QUEST_RUNNING) ? factions.Writes(id, FollowedRunOf(id), book.RunsOf(id)) : nullptr;
				if (!want || want->unwritable) {
					continue;
				}
				CheckFaction(quest, *want);
				WarnMisread(quest, *want);
				if (WriteFaction(quest, *want, a_now)) {
					writing[id] = want;
				}
			}
			// The holds: set once what is written holds steadily, or nothing can be written, or at the limit.
			const auto released = factions.Release([&](const RadiantRules::FactionBook::Hold& a_hold) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_hold.quest);
				if (!quest || !(quest->data.flags & QUEST_RUNNING)) {
					return true;  // set as they came: the queue drops a stopped quest's
				}
				const auto it = writing.find(a_hold.quest);
				const auto want = it != writing.end() ? it->second : nullptr;
				const bool ready = !want || RadiantRules::FactionReady(QuestStageLayout::IsStageDone(quest, RadiantRules::FACTION_ROLLED),
												EnemyFactionHere(quest) == want->target, a_now - want->since);
				const auto release = RadiantRules::FactionReleaseOf(ready, a_now - a_hold.since);
				if (!release.due) {
					return false;
				}
				if (release.rewrite) {
					++factionStagesLate;
					const auto had = EnemyFactionHere(quest);
					WriteFaction(quest, *want, a_now);  // once more, so the stage reads the owner's (or None), not a roll of this game's own
					REX::WARN("RadiantSync: {:08X} '{}': player {}'s stage {} is set after {} s without {:08X} holding here steadily (this game's {:08X}, written again)", a_hold.quest,
						QuestName(quest), a_hold.run.origin, a_hold.stages.front().first, std::chrono::duration_cast<std::chrono::seconds>(a_now - a_hold.since).count(),
						want->target, had);
				}
				return true;
			});
			for (const auto& hold : released) {
				for (const auto& [stage, live] : hold.stages) {
					QuestSync::ApplyRadiant(hold.quest, stage, hold.from, live);
				}
			}
		}

		// A friend's stages of a run shared here: each set once (Book::Accept), in order, by QuestSync's queue.
		void Take(std::uint32_t a_quest, const Run& a_run, std::vector<std::uint16_t> a_stages, std::uint32_t a_from, bool a_live)
		{
			std::ranges::sort(a_stages);
			for (const auto stage : a_stages) {
				if (!TakesOf(a_quest, stage)) {
					continue;
				}
				if (book.Accept(a_quest, a_run, stage)) {
					scriptsOwed.Taken(a_quest, stage);
					// The job is taken or over with this stage: Preston's offer, where this game set it, is cleared before
					// the stage's fragment runs here (the end's asks for his next job only in the owner's game).
					const std::uint16_t one[]{ stage };
					if (const auto clear = intros.Taken(a_quest, one)) {
						ClearIntro(RE::TESForm::GetFormByID<RE::TESQuest>(a_quest), clear, "the job is taken or over in the run: only its owner's game asks for Preston's next");
					}
					// The run's owner's stage, held here (RadiantRules::SetsHeld): set without its script once due (HeldFrame),
					// as the queue would drop it as done.
					const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
					if (quest && RadiantRules::SetsHeld(FollowsRun(a_quest), OwnersStage(a_quest, stage), QuestStageLayout::IsStageDone(quest, stage))) {
						if (!std::ranges::any_of(owed, [&](const Owed& a_owed) { return a_owed.quest == a_quest && a_owed.stage == stage; })) {
							owed.push_back(Owed{ a_quest, stage, a_from, Clock::now() });
						}
						++taken;
						continue;
					}
					// A cache job's stage that reads the enemy faction: held until the owner's holds here (FactionFrame).
					if (HoldForFaction(a_quest, a_run, stage, a_from, a_live)) {
						++taken;
						continue;
					}
					QuestSync::ApplyRadiant(a_quest, stage, a_from, a_live);
					++taken;
				}
			}
		}

		void Decline(std::uint32_t a_quest, const Run& a_run, std::string_view a_why)
		{
			book.Refuse(a_quest, a_run);
			waits.Drop(a_quest, a_run);
			victims.Forget(a_quest, a_run);
			++declined;
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
			REX::INFO("RadiantSync: player {}'s run {} of {:08X} '{}' isn't shared here, each player's own: {}", a_run.origin, a_run.serial, a_quest, QuestName(quest), a_why);
		}

		// A friend's run this game couldn't start: asked again later (RadiantWaits), from the stages the session has by then, or
		// declined when it can never be started here. a_start: the run with every stage that came. A settlement attack is
		// never asked again: one started minutes after the host's would come when theirs is fought. Nor is a run ours was stopped for
		// (a_final): ours runs again, and would be stopped at each try.
		void Failed(const Protocol::RadiantStart& a_start, RadiantWaits::Cause a_cause, std::string_view a_why, bool a_final = false)
		{
			const Run  run{ a_start.playerId, a_start.serial };
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_start.quest);
			const auto entry = RadiantSync::EntryOf(quest);
			if (entry && entry->attack) {
				Decline(a_start.quest, run, a_why);
				return;
			}
			const auto cause = a_final ? RadiantWaits::Cause::kNever : a_cause;
			const auto answer = waits.Failed(a_start, cause, Clock::now());
			if (cause == RadiantWaits::Cause::kNever) {
				Decline(a_start.quest, run, a_why);
			} else {
				book.Postpone(a_start.quest, run);
				REX::INFO("RadiantSync: player {}'s run {} of {:08X} '{}' isn't started here now: {}. It is asked again {}", run.origin, run.serial, a_start.quest, QuestName(quest), a_why,
					answer.next ? std::format("in {} s, and when somebody joins", answer.next->count()) : std::string{ "when somebody joins" });
			}
			if (answer.tell != RadiantWaits::Tell::kNothing) {
				// What RestartOwn does next.
				const bool ownRuns = a_final && a_cause == RadiantWaits::Cause::kLater && (!entry || RadiantRules::Restarts(entry->file, entry->quest));
				TellFailed(quest, answer.tell, ownRuns);
			}
		}

		// The run with the stages that came while it was being started, and its newest fills.
		Protocol::RadiantStart WholeStart(const Starting& a_starting)
		{
			auto out = a_starting.start;
			if (a_starting.newerFills) {
				out.fills = *a_starting.newerFills;
			}
			for (const auto stage : a_starting.stages) {
				if (std::ranges::find(out.stages, stage) == out.stages.end()) {
					out.stages.push_back(stage);
				}
			}
			return out;
		}

		// Whether a quest of this game reserves the form (an alias that reserves what it holds): the engine's own question before it
		// fills an alias (+6709F0, ID 2207803, one form ID, called by +675D60 and +670E90). Main thread, as the fills.
		bool ReservedHere(std::uint32_t a_form)
		{
			static REL::Relocation<bool (*)(std::uint32_t)> reserved{ REL::ID(2207803) };
			return reserved(a_form);
		}

		// Which of the aliases that must fill couldn't, for the log (RadiantWaits::Blame), after a start of a_plan was refused and
		// the definitions put back. The engine clears its fills and doesn't say which it was.
		std::string BlameHere(RE::TESQuest* a_quest, std::span<const RadiantRules::Force> a_forces, std::span<const RadiantRules::Take> a_fromPlace)
		{
			const auto                        entry = RadiantSync::EntryOf(a_quest);
			const bool                        triggered = entry && (RadiantRules::IsTriggered(entry->file, entry->quest) || entry->planned);
			const auto                        aliases = AliasesOf(a_quest);
			std::vector<RadiantWaits::Needed> needed;
			for (const auto& alias : aliases) {
				if (alias.rules.optional) {
					continue;
				}
				RadiantWaits::Needed need{ .name = alias.name };
				const auto           force = std::ranges::find_if(a_forces, [&](const RadiantRules::Force& a_force) { return a_force.alias == alias.rules.id && a_force.kind == alias.rules.kind; });
				const auto           loc = AsLoc(alias.alias);
				const auto           ref = AsRef(alias.alias);
				if (force != a_forces.end()) {
					need.form = force->form;
				} else if (loc && loc->forcedLoc) {
					need.form = loc->forcedLoc->GetFormID();
				}
				if (need.form != 0) {
					const auto form = ref ? static_cast<RE::TESForm*>(SaveGuard::LookUp<RE::TESObjectREFR>(need.form)) : RE::TESForm::GetFormByID(need.form);
					need.fault = !form ? RadiantWaits::Fault::kMissing :
					             form->IsDeleted() ? RadiantWaits::Fault::kDeleted :
					             !(Flags(alias.alias) & RadiantRules::ALIAS_ALLOW_RESERVED) && ReservedHere(need.form) ? RadiantWaits::Fault::kReserved :
					                                                                                                    RadiantWaits::Fault::kNone;
					need.conditions = !RadiantRules::LiftsConditions(false, triggered) && ((ref && ref->conditions) || (loc && loc->conditions));
				}
				if (const auto take = std::ranges::find(a_fromPlace, alias.rules.id, &RadiantRules::Take::alias); take != a_fromPlace.end() && take->only) {
					// Not loaded here, and the place has it: the game's own checks left it out.
					need.form = take->form;
					need.fault = ReservedHere(take->form) ? RadiantWaits::Fault::kReserved : RadiantWaits::Fault::kLeftOut;
				}
				needed.push_back(need);
			}
			return RadiantWaits::Blame(needed);
		}

		void Share(std::uint32_t a_quest, const Run& a_run, std::vector<std::uint16_t> a_stages, std::string_view a_how, std::span<const Protocol::RadiantFill> a_fills)
		{
			waits.Drop(a_quest, a_run);
			victims.Forget(a_quest, a_run);
			const bool again = book.Join(a_quest, a_run, a_fills);
			++joined;
			if (a_run.origin != self && Spawned(a_quest)) {
				// Theirs, with actors made at runtime: their fills kept, their actors' copies forced into our aliases as they are
				// placed (Refill), and our own actors of the quest removed as they come (Spawns, FollowsActors).
				Follow(a_quest, a_run, a_fills);
			}
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
			if (const auto entry = RadiantSync::EntryOf(quest); quest && a_run.origin != self && entry && entry->attack) {
				HoldAttack(quest, true);  // the host's attack: ours held back before its stages (its 120 among them) are set here
			}
			if (again && quest) {
				// Shared here already under another run: the same one shared again under a new number (its game loaded a save
				// from inside it). The stages done here that its start lacks go to it under the new number, or its game falls
				// behind (they were reported here under the old one, and are never reported again).
				for (const auto stage : QuestStageLayout::Done(quest)) {
					if (std::ranges::find(a_stages, stage) == a_stages.end()) {
						outgoing.push_back(Protocol::Encode(Protocol::RadiantStage{ 0, a_quest, a_run.origin, a_run.serial, stage }, Protocol::MessageType::kReportRadiantStage));
						++sent;
					}
				}
			}
			REX::INFO("RadiantSync: sharing player {}'s run {} of {:08X} '{}' ({}), {} stage(s) of theirs to set", a_run.origin, a_run.serial, a_quest, QuestName(quest), a_how,
				a_stages.size());
			Take(a_quest, a_run, std::move(a_stages), a_run.origin, false);
		}

		// The start ran (or failed, a_why: how): definitions back, and the run shared if the quest runs with its fills.
		// a_later: the start may end differently another time (RadiantWaits). a_plan: what was asked of the game, for the log.
		void FinishStart(bool a_failed, std::string_view a_why = {}, bool a_later = false, const RadiantRules::Plan& a_plan = {})
		{
			auto       start = std::move(*starting);
			starting.reset();
			Restore(start.saved);
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(start.quest);
			if (!quest) {
				waits.Drop(start.quest, start.run);
				return;
			}
			if (a_failed) {
				Failed(WholeStart(start), a_later ? RadiantWaits::Cause::kLater : RadiantWaits::Cause::kNever,
					std::format("the game didn't start it with their fills: {}{}", a_why,
						a_later ? "; it couldn't fill " + BlameHere(quest, a_plan.forces, a_plan.fromPlace) : std::string{}),
					start.replaced);
				if (start.replaced) {
					RestartOwn(start.quest);
				}
				return;
			}
			const auto aliases = AliasesOf(quest);
			const auto mismatches = CompareHere(quest, aliases, start.start.fills, start.unforced);
			for (const auto& mismatch : mismatches) {
				if (!mismatch.decisive) {
					REX::INFO("RadiantSync: {:08X}: {} (follows from the rest; not a different target)", start.quest, Describe(mismatch));
				}
			}
			if (!RadiantRules::SameTargets(mismatches)) {
				if (StopsByTrigger(start.quest)) {
					// A Rogue Robot job: its stage 10, queued by the start, switches the trigger off, and no 1000 would ever arm it
					// again after a plain stop. Stopped as the family's are (settled, its 1000, its made actors removed).
					StopTriggered(quest, std::format("player {}'s run {} of it started here with other markers ({})", start.run.origin, start.run.serial, FirstDecisive(mismatches)));
				} else {
					ConsoleQueue::Run(std::format("stopquest {:08X}", start.quest));
				}
				Decline(start.quest, start.run, std::format("started here, it picked other targets ({}), so it was stopped again", FirstDecisive(mismatches)));
				if (start.replaced) {
					RestartOwn(start.quest);
				}
				return;
			}
			auto stages = start.start.stages;
			stages.insert(stages.end(), start.stages.begin(), start.stages.end());
			intros.Forget(start.quest);  // a run started now: what was set for the last one went with its script's state
			// Before their stages are set here: the fragments of those stages read it, each as it is set (the start-up
			// stage's, queued by the start, does not). The game resets the script first, so both wait for that.
			WriteScript(quest, start.run, true, start.start.intro, stages);
			Share(start.quest, start.run, std::move(stages), "started here with their fills", start.newerFills ? *start.newerFills : start.start.fills);
			if (followed.Follows(start.quest)) {
				placeBook.Started(start.quest);  // made by this game's start, now: our player has met none of its actors (AlignPlaces)
			}
		}

		bool Paused()
		{
			return GameStop::Now();
		}

		// Why no friend's run is started here when QuestStart::Usable fails (QuestStart warns once with what it read).
		constexpr std::string_view NOT_USABLE = "this game's quest start isn't the one this mod knows (another game version, or another plugin's patch)";

		// A friend's run of a death (RadiantRules::Entry::kill) with a victim alive in this game, no death of it known here
		// (RadiantRules::KillJoins): why it isn't started; empty for any other run, or one whose victims are all dead here.
		std::string VictimLives(const RE::TESQuest* a_quest, std::span<const Alias> a_rules, const RadiantRules::Plan& a_plan)
		{
			const auto entry = RadiantSync::EntryOf(a_quest);
			if (!entry || !entry->kill) {
				return {};
			}
			for (const auto victim : RadiantRules::Victims(a_rules, a_plan)) {
				const auto actor = SaveGuard::LookUp<RE::Actor>(victim);
				if (!RadiantRules::KillJoins(actor && actor->IsDead(false), WorldSync::ToldDead(victim))) {
					return std::format("its victim {:08X} lives in this game (no death of it is known here)", victim);
				}
			}
			return {};
		}

		// A friend's run of a raider's gang job (RadiantRules::RAIDER_JOBS) where this game's player isn't on the raiders'
		// path (RadiantRules::OnRaiderPath): why it isn't started; empty for any other run, or for a raider here.
		std::string OffRaiderPath(const RE::TESQuest* a_quest)
		{
			const auto entry = RadiantSync::EntryOf(a_quest);
			if (!entry || !RadiantRules::IsRaiderJob(entry->file, entry->quest)) {
				return {};
			}
			const auto handler = RE::TESDataHandler::GetSingleton();
			const auto file = StageRules::FileName(static_cast<StageRules::File>(RadiantRules::RAIDER_FILE));
			const auto mq04 = handler ? handler->LookupForm<RE::TESQuest>(RadiantRules::RAIDER_QUEST, file) : nullptr;
			const auto kickedOut = handler ? handler->LookupForm<RE::TESGlobal>(RadiantRules::KICKED_OUT, file) : nullptr;
			const bool overboss = mq04 && QuestStageLayout::IsStageDone(mq04, RadiantRules::RAIDER_STAGE);
			if (RadiantRules::OnRaiderPath(overboss, kickedOut ? kickedOut->value : 0.0f)) {
				return {};
			}
			return overboss ? "this game's player was thrown out of Nuka-World's gangs (a raider's gang job)"
			                : "this game's player isn't the Overboss of Nuka-World's gangs (a raider's gang job)";
		}

		// Why a friend's run of a death, whose victim lived here when it came and is dead now, isn't started here: our own player
		// killed them, and theirs names another killer (RadiantRules::KillerFits). Empty: it may be.
		std::string OtherKiller(const RE::TESQuest* a_quest, const Run& a_run, std::span<const Alias> a_rules, const RadiantRules::Plan& a_plan)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || !victims.Lived(a_quest->GetFormID(), a_run)) {
				return {};
			}
			for (const auto victim : RadiantRules::Victims(a_rules, a_plan)) {
				const auto actor = SaveGuard::LookUp<RE::Actor>(victim);
				const bool ours = actor && actor->IsDead(false) && actor->myKiller.get().get() == player;
				if (!RadiantRules::KillerFits(RadiantRules::PlayerKilled(a_rules, a_plan), ours)) {
					return std::format("its victim {:08X} was killed by this game's player, and theirs names another killer", victim);
				}
			}
			return {};
		}

		// Whether a friend's run of a death waits for its turn again (RadiantWaits::LivingVictims): its victim lives here, and the
		// session's word of the death has had less than RadiantRules::VICTIM_WAIT to come, or they died here only now. After that
		// it is processed: with the victim alive still, asked again later (VictimLives).
		bool VictimWaitsHere(const Protocol::RadiantStart& a_start, Clock::time_point a_now)
		{
			const Run  run{ a_start.playerId, a_start.serial };
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_start.quest);
			const auto entry = RadiantSync::EntryOf(quest);
			if (!quest || !entry || !entry->kill || !Calibrated()) {
				return false;
			}
			const auto aliases = AliasesOf(quest);
			const auto rules = Rules(aliases);
			const auto plan = PlanHere(quest, aliases, rules, a_start.fills);
			if (!plan.Ok()) {
				return false;
			}
			const bool known = victims.Lived(a_start.quest, run);
			const bool wait = victims.Waits(a_start.quest, run, !VictimLives(quest, rules, plan).empty(), a_now);
			if (wait && !known) {
				REX::INFO("RadiantSync: player {}'s run {} of {:08X} '{}' waits up to {} s for its victim's death here", a_start.playerId, a_start.serial, a_start.quest,
					QuestName(quest), RadiantRules::VICTIM_WAIT.count());
			}
			return wait;
		}

		// Why a friend's run can't be started here with its fills (no value: it can be tried), asked before StartHere stops
		// anything.
		struct Cannot
		{
			std::string                        why;
			std::optional<RadiantWaits::Cause> cause;  // whether it may another time; nothing: not a matter of the fills, each player's own
		};
		std::optional<Cannot> CannotStart(RE::TESQuest* a_quest, const Protocol::RadiantStart& a_start)
		{
			// Every start would be refused (QuestStart::Usable): ours stopped for theirs could never be started again either.
			if (!QuestStart::Usable()) {
				return Cannot{ std::string{ NOT_USABLE }, std::nullopt };
			}
			if (!Calibrated()) {
				return Cannot{ "this game's aliases can't be read", std::nullopt };
			}
			const auto aliases = AliasesOf(a_quest);
			const auto rules = Rules(aliases);
			const auto plan = PlanHere(a_quest, aliases, rules, a_start.fills);
			if (!plan.Ok()) {
				return Cannot{ plan.fallback, plan.never ? RadiantWaits::Cause::kNever : RadiantWaits::Cause::kLater };
			}
			if (auto lives = VictimLives(a_quest, rules, plan); !lives.empty()) {
				return Cannot{ std::move(lives), RadiantWaits::Cause::kLater };
			}
			if (auto off = OffRaiderPath(a_quest); !off.empty()) {
				return Cannot{ std::move(off), std::nullopt };
			}
			if (!CanForce(a_quest, plan)) {
				return Cannot{ "an alias of theirs couldn't be forced here", RadiantWaits::Cause::kLater };
			}
			return std::nullopt;
		}

		// What a running quest here holds in its aliases that reserve what they hold (RadiantRules::ALIAS_RESERVES).
		std::vector<RadiantRules::Force> ReservedBy(RE::TESQuest* a_quest)
		{
			std::vector<RadiantRules::Force> out;
			for (const auto alias : a_quest->aliases) {
				if (!alias || alias->aliasID == NO_ALIAS || !(Flags(alias) & RadiantRules::ALIAS_RESERVES)) {
					continue;
				}
				const auto kind = AsRef(alias) ? Kind::kRef : AsLoc(alias) ? Kind::kLoc : std::optional<Kind>{};
				if (kind) {
					if (const auto form = Here(a_quest, *kind, alias->aliasID)) {
						out.push_back({ alias->aliasID, *kind, form });
					}
				}
			}
			return out;
		}

		struct Holder
		{
			std::uint32_t quest = 0;
			bool          yields = false;  // RadiantRules::HolderYields
		};

		// The shared radiants running here, other than a_quest, that hold a target a friend's run of it forces (a_plan): its
		// settlement's workshop or location, most often (RadiantRules::HolderYields).
		std::vector<Holder> HoldersOf(const RE::TESQuest* a_quest, const RadiantRules::Plan& a_plan);

		// Whether a run of ours stopped for a friend's (Starting::holders) still runs, or the game hasn't shut it down yet.
		bool HoldersStopping(const std::vector<std::uint32_t>& a_holders)
		{
			return std::ranges::any_of(a_holders, [&](std::uint32_t a_id) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_id);
				return quest && StopUnderWay(quest);
			});
		}

		// Starts a friend's run here with its fills (the quest not running here), a_stages: theirs that came while this
		// game's own run of it stopped (a_replaced: that run is started again if theirs isn't), a_newerFills: the run's
		// fills as sent again meanwhile (Starting::newerFills). Through the game's own start (QuestStart), at once: the
		// run is shared, or declined with the reason, before this returns. One whose last run here the game is still
		// shutting down waits for that first (Frame).
		void StartHere(RE::TESQuest* a_quest, const Protocol::RadiantStart& a_start, const Run& a_run, std::vector<std::uint16_t> a_stages, bool a_replaced = false,
			std::optional<std::vector<Protocol::RadiantFill>> a_newerFills = std::nullopt, bool a_holdersGone = false)
		{
			const auto decline = [&](std::string_view a_why) {
				Decline(a_start.quest, a_run, a_why);
				if (a_replaced) {
					RestartOwn(a_start.quest);
				}
			};
			const auto failed = [&](RadiantWaits::Cause a_cause, std::string_view a_why) {
				Failed(WholeStart(Starting{ .quest = a_start.quest, .run = a_run, .start = a_start, .stages = a_stages, .newerFills = a_newerFills }), a_cause, a_why, a_replaced);
				if (a_replaced) {
					RestartOwn(a_start.quest);
				}
			};
			if (!QuestStart::Usable()) {
				decline(NOT_USABLE);  // before anything is forced
				return;
			}
			if (!Calibrated()) {
				decline("this game's aliases can't be read");
				return;
			}
			const auto aliases = AliasesOf(a_quest);
			const auto rules = Rules(aliases);
			const auto plan = PlanHere(a_quest, aliases, rules, a_start.fills);
			if (!plan.Ok()) {
				failed(plan.never ? RadiantWaits::Cause::kNever : RadiantWaits::Cause::kLater, plan.fallback);
				return;
			}
			if (const auto lives = VictimLives(a_quest, rules, plan); !lives.empty()) {
				failed(RadiantWaits::Cause::kLater, lives);
				return;
			}
			if (const auto other = OtherKiller(a_quest, a_run, rules, plan); !other.empty()) {
				decline(other);
				return;
			}
			if (const auto off = OffRaiderPath(a_quest); !off.empty()) {
				decline(off);
				return;
			}
			Starting next{ a_start.quest, a_run, a_start };
			next.stages = std::move(a_stages);
			next.newerFills = std::move(a_newerFills);
			next.unforced = plan.unforced;
			next.replaced = a_replaced;
			next.since = Clock::now();
			if (StartWaitsHere(a_quest, a_start)) {
				// Nothing is forced while it waits: the definitions are the game's own until the start itself.
				next.stopping = true;
				book.Starting(a_start.quest, a_run, a_start.fills);
				REX::INFO("RadiantSync: player {}'s run {} of {:08X} '{}' waits for {} to be over ({})", a_run.origin, a_run.serial, a_start.quest, QuestName(a_quest),
					StopUnderWay(a_quest) ? "the last run of it here" : "our stop of a Rogue Robot job at its trigger",
					StopUnderWay(a_quest) ? QuestStartRules::Why(QuestStart::Judge(a_quest)) : std::string_view{ "its trigger armed again and DLC01PlayerOnRadiant set back first" });
				starting = std::move(next);
				return;
			}
			// A target of theirs (its settlement's workshop or location) held here by another radiant (RadiantRules::HolderYields):
			// a job of ours the player was never given is stopped, and theirs started once it has; anything else keeps it.
			if (const auto holders = HoldersOf(a_quest, plan); !holders.empty()) {
				const auto kept = std::ranges::find_if(holders, [](const Holder& a_holder) { return !a_holder.yields; });
				const auto first = RE::TESForm::GetFormByID<RE::TESQuest>(kept != holders.end() ? kept->quest : holders.front().quest);
				if (kept != holders.end() || a_holdersGone) {
					failed(RadiantWaits::Cause::kLater, std::format("{:08X} '{}' holds its target here ({})", first ? first->GetFormID() : 0u, QuestName(first),
						kept != holders.end() ? "a job this player was given, or a friend's run" : "again, after ours gave way"));
					return;
				}
				for (const auto& holder : holders) {
					next.holders.push_back(holder.quest);
					REX::INFO("RadiantSync: {:08X} '{}', a job of ours never given to this player, holds a target of player {}'s run {} of {:08X} '{}': stopped for theirs",
						holder.quest, QuestName(RE::TESForm::GetFormByID<RE::TESQuest>(holder.quest)), a_run.origin, a_run.serial, a_start.quest, QuestName(a_quest));
					ConsoleQueue::Run(std::format("stopquest {:08X}", holder.quest));
				}
				++holdersStopped;
				next.stopping = true;
				book.Starting(a_start.quest, a_run, a_start.fills);
				starting = std::move(next);
				return;
			}
			if (!Force(a_quest, plan, next.saved)) {
				failed(RadiantWaits::Cause::kLater, "an alias of theirs couldn't be forced here");
				return;
			}
			book.Starting(a_start.quest, a_run, a_start.fills);
			REX::INFO("RadiantSync: starting player {}'s run {} of {:08X} '{}' here with their fills ({} forced)", a_run.origin, a_run.serial, a_start.quest, QuestName(a_quest),
				plan.forces.size());
			starting = std::move(next);
			const auto result = [&] {
				const auto scope = FromPlace(aliases, plan);  // for the game's start alone, however it ends
				auto       first = QuestStart::Start(a_quest);
				// A settler of theirs this game has no copy of here (the host's spokesman at a settlement where this game has
				// no settler): the alias that follows it is loosened, and the run runs here without it.
				return first.started ? first : StartLoosened(a_quest, plan.unforced, starting->saved, std::move(first), std::format("player {}'s run {}", a_run.origin, a_run.serial));
			}();
			FinishStart(!result.started, result.why, result.noFill || result.wait, plan);
		}

		float GlobalValue(std::uint32_t a_global)
		{
			const auto global = a_global ? RE::TESForm::GetFormByID<RE::TESGlobal>(a_global) : nullptr;
			return global ? global->GetValue() : 0.0f;
		}

		// A Railroad job of ours stopped before it was taken: counted off the jobs on offer, as its take would have.
		void CountOff(std::uint32_t a_quest)
		{
			const auto global = RE::TESForm::GetFormByID<RE::TESGlobal>(RadiantRules::RR_QUESTS_AVAILABLE);
			if (!global) {
				return;
			}
			const float before = global->value;
			global->value = std::max(0.0f, before - 1.0f);
			REX::INFO("RadiantSync: {:08X}: this game's run stopped while on offer, so the Railroad's jobs on offer go from {} to {}", a_quest, before, global->value);
		}

		// The run of it here that theirs waited for is over (this game's own, not given to the player and stopped for
		// theirs, or one that had just ended): theirs is started.
		void StoppedForThem()
		{
			auto       start = std::move(*starting);
			starting.reset();
			if (start.uncount) {
				CountOff(start.quest);
			}
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(start.quest);
			if (!quest || start.over) {
				book.Refuse(start.quest, start.run);
				waits.Drop(start.quest, start.run);
				if (quest && start.replaced) {
					RestartOwn(start.quest);
				}
				return;
			}
			StartHere(quest, start.start, start.run, std::move(start.stages), start.replaced, std::move(start.newerFills), !start.holders.empty());
		}

		// The runs of the family running here (RadiantRules::TRIGGERED), by their runtime form IDs.
		std::vector<std::uint32_t> TriggeredHere();

		struct TriggerClashOf
		{
			RadiantRules::Clash verdict = RadiantRules::Clash::kNone;
			std::uint32_t       quest = 0;  // ours (or the one we follow) at their trigger
			bool                ours = false;  // that run is the player's own (ClashFacts::ours), not a friend's
			std::string         why;
		};

		// A friend's new run of the family (a_start), against the runs of it here: the one at its trigger, if any, judged
		// (RadiantRules::JudgeClash). Their trigger is a placed reference, the same in every game (Resolve).
		TriggerClashOf TriggerClash(const Protocol::RadiantStart& a_start, const Run& a_run)
		{
			TriggerClashOf out;
			const auto     theirs = RadiantRules::TriggerOf(a_start.fills);
			const auto     local = theirs ? Resolve(Kind::kRef, theirs) : std::nullopt;
			if (!local || *local == 0) {
				return out;
			}
			for (const auto id : TriggeredHere()) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				if (!quest || StoppingTriggered(id)) {
					continue;
				}
				const auto trigger = quest->GetAliasedRef(RadiantRules::TRIGGER_ALIAS).get();
				if (!trigger || trigger->GetFormID() != *local) {
					continue;
				}
				const auto done = QuestStageLayout::Done(quest);
				const auto family = FamilyOf(id);
				const auto facts = RadiantRules::ClashFactsOf({ .starting = book.IsStarting(id),
																  .followed = followed.Follows(id),
																  .shared = book.Shares(id),
																  .runs = book.RunsOf(id),
																  .done = done,
																  .sameQuest = id == a_start.quest,
																  .engaged = family ? family->engaged : std::span<const std::uint16_t>{ RadiantRules::ENGAGED } },
					self, a_run);
				out.verdict = RadiantRules::JudgeClash(facts);
				out.quest = id;
				out.ours = facts.ours;
				out.why = facts.sameOwner ? std::string{ facts.sameQuest ? "their older run of it: shared again with the same targets, else stopped for the new one" : "their older run at the trigger, which their game no longer has" } :
				          !facts.ours     ? std::string{ "a friend's run of it, followed or starting here" } :
				          facts.engaged   ? std::string{ "our player is in it" } :
				          !facts.given    ? std::string{ "ours not handed out yet" } :
				                            std::format("both handed out: player {}'s stands, the lower id", (std::min)(self, a_run.origin));
				return out;
			}
			return out;
		}

		// A friend's run of a quest that runs here with other targets, its run here not given to this player: that run is
		// stopped (nothing of it was the player's yet) and theirs started once it has.
		// a_triggered: a Rogue Robot job of ours giving way at its trigger (RadiantRules::JudgeClash), stopped as the family's
		// are (StopTriggered: its trigger armed again, its actors removed), not by the console's stop alone.
		// a_ours: that run of ours is the player's own (ClashFacts::ours), not a friend's older one followed here.
		void Replace(RE::TESQuest* a_quest, const Protocol::RadiantStart& a_start, const Run& a_run, std::string_view a_why, bool a_triggered = false, bool a_ours = false)
		{
			// Theirs must be one this game can start with their fills before ours is stopped; one that still fails once ours
			// has stopped (the game's start picks others, or none in time) starts ours again (RestartOwn).
			if (const auto cannot = CannotStart(a_quest, a_start)) {
				const auto why = std::format("it runs here already with other targets ({}), and theirs can't start here: {}", a_why, cannot->why);
				if (!cannot->cause) {
					Decline(a_start.quest, a_run, why);
					return;
				}
				// Asked again later, ours running on. Each try comes through Process, which looks at ours anew.
				Failed(a_start, *cannot->cause, why);
				waits.BesideOurs(a_start.quest, a_run);
				return;
			}
			Starting next{ a_start.quest, a_run, a_start };
			next.since = Clock::now();
			next.stopping = true;
			next.replaced = true;
			if (const auto offer = RadiantRules::OfferOf(a_start.quest)) {
				next.uncount = RadiantRules::LeavesCounted(a_start.quest, QuestStageLayout::Done(a_quest), GlobalValue(offer->global));
			}
			book.Starting(a_start.quest, a_run, a_start.fills);
			REX::INFO("RadiantSync: {:08X} '{}' runs here with other targets ({}) and {}: stopping it for player {}'s run {}", a_start.quest, QuestName(a_quest), a_why,
				!QuestSync::PlayerStarted(a_quest) ? "this player hasn't been given it" : "it gives way at its trigger", a_run.origin, a_run.serial);
			starting = std::move(next);
			// The stop is over once the game has shut the run down and cleared its fills, a moment later (Frame).
			if (a_triggered) {
				StopTriggered(a_quest, std::format("player {}'s run {} of it has other targets ({}), and ours gives way", a_run.origin, a_run.serial, a_why), a_ours);
				return;
			}
			ConsoleQueue::Run(std::format("stopquest {:08X}", a_start.quest));
		}

		// A friend's run, its turn come: started here with its fills, compared with this game's run of it (that run
		// replaced by theirs where it may be), or declined.
		void Process(const Protocol::RadiantStart& a_start)
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_start.quest);
			const Run  run{ a_start.playerId, a_start.serial };
			if (!quest || !MayShare(quest)) {
				waits.Drop(a_start.quest, run);
				return;
			}
			const auto entry = RadiantSync::EntryOf(quest);
			if (entry && !RadiantRules::Joins(*entry, hosting)) {
				Decline(a_start.quest, run, "a settlement attack is the host's to share, and this game hosts");
				return;
			}
			const bool running = (quest->data.flags & QUEST_RUNNING) != 0;
			if (waits.OursEnded(a_start.quest, run, running)) {
				Decline(a_start.quest, run, "this game's own run of it, which stood in its place, has ended meanwhile");
				return;
			}
			const auto answer = book.OnStart(a_start.quest, run, running, a_start.fills, Clock::now(), a_start.fresh);
			if (answer == Answer::kStart && reloadMarks.TurnsDown(a_start.quest, run)) {
				++orphanRerollsDeclined;
				Decline(a_start.quest, run, "its reward was paid here for their run of it that their load lost (this is its re-roll)");
				return;
			}
			// A raider's gang job where this game's player isn't one: declined before anything here is joined or stopped (a
			// job of ours with the same targets isn't shared, one with others isn't replaced by a run that can't start).
			if (answer == Answer::kStart || answer == Answer::kCompare) {
				if (const auto off = OffRaiderPath(quest); !off.empty()) {
					Decline(a_start.quest, run, off);
					return;
				}
			}
			// One run per trigger (RadiantRules::JudgeClash): a new run of a Rogue Robot job of theirs where one of ours, or
			// one we follow, runs at its trigger.
			bool yielded = false;      // ours of the same quest gives way to theirs (kCompare, below)
			bool yieldedOurs = false;  // and that run is the player's own, not a friend's older one (ClashFacts::ours)
			if ((answer == Answer::kStart || answer == Answer::kCompare) && entry && RadiantRules::IsTriggered(entry->file, entry->quest)) {
				const auto clash = TriggerClash(a_start, run);
				if (clash.verdict == RadiantRules::Clash::kKept) {
					++triggerKept;
					Decline(a_start.quest, run,
						std::format("{:08X} '{}' runs here at the same trigger ({}): one run per trigger", clash.quest, QuestName(RE::TESForm::GetFormByID<RE::TESQuest>(clash.quest)), clash.why));
					return;
				}
				if (clash.verdict == RadiantRules::Clash::kYields) {
					if (clash.quest == a_start.quest) {
						yielded = true;
						yieldedOurs = clash.ours;
						++triggerYields;
					} else if (const auto why = CannotStart(quest, a_start)) {
						// Ours is stopped only for a run that can start here: else both stay, each player's own (StartHere declines it).
						REX::INFO("RadiantSync: player {}'s run {} of {:08X} runs at the trigger of our {:08X}, which would give way, but theirs can't start here ({}): ours stays",
							run.origin, run.serial, a_start.quest, clash.quest, why->why);
					} else {
						// Stopped first, theirs started once that stop is over (StartHere waits for it: StartWaitsHere), so their
						// stage 10 switches the trigger off after our 1000 has switched it on, not racing it.
						++triggerYields;
						StopTriggered(RE::TESForm::GetFormByID<RE::TESQuest>(clash.quest),
							std::format("player {}'s run {} of {:08X} '{}' runs at its trigger, and the run here gives way ({})", run.origin, run.serial, a_start.quest, QuestName(quest), clash.why),
							clash.ours);
					}
				}
			}
			switch (answer) {
			case Answer::kIgnore:
				waits.Drop(a_start.quest, run);
				return;
			case Answer::kTake:
				// Shared here already (taken back from our save, or kept through a reconnect) and sent again by its game: its stages,
				// and those that came with it, are what that game did since. Each is set once (Book::Accept). Its fills are what
				// their game has now: an actor made at runtime shared since (its spawn id in place of none), to force our copy in.
				// And how the job was given, which their script's handler may have set since the first send.
				// Followed first: its owner's stages are held here before any of its stages is taken (Follow).
				waits.Drop(a_start.quest, run);
				WriteScript(quest, run, false, a_start.intro, a_start.stages);
				if (Spawned(a_start.quest)) {
					Follow(a_start.quest, run, a_start.fills);
				}
				Take(a_start.quest, run, a_start.stages, run.origin, false);
				return;
			case Answer::kDone:
				// Their game shares again a run finished here (it loaded a save from inside it, or came back): started here
				// again, its reward would be paid twice.
				Decline(a_start.quest, run, "a run with its targets is finished here already");
				return;
			case Answer::kCompare:
				{
					// Our copy of their older run, which their game stopped before its 255 was applied here (their next run came
					// first, at the same trigger with the same fills too, or the run sent again under a new number after their
					// load): never joined (the new run's stages shared with the old would count as done, its 150 never set here,
					// and the old run's 255 would stop the copy standing for the new one). Stopped (its 255 first, where due)
					// and theirs started after; or, where the copy here was paid already and the new start was paid too (the same
					// run under a new number, finished), stopped and theirs turned down, never paid twice.
					const auto runsHere = RunsHere(a_start.quest);
					const bool ownerReloaded = reloadMarks.ReloadedSince(a_start.quest, run.origin, runsHere);
					if (const auto superseded = RadiantRules::SupersededBy(FamilyOf(a_start.quest), runsHere, OursRun(a_start.quest), run,
							QuestStageLayout::Done(quest), a_start.stages, ownerReloaded);
						superseded != RadiantRules::Superseded::kNo) {
						++supersededStopped;
						const auto why = std::format("our copy of player {}'s older run of it, over in their game", run.origin);
						if (superseded == RadiantRules::Superseded::kPaid) {
							StopTriggered(quest, why);
							Decline(a_start.quest, run, ownerReloaded ? "its reward is paid here already, and their game loaded a save without our copy's run (this is its re-roll)" : "a run with its targets is finished here already (its reward paid)");
						} else {
							Replace(quest, a_start, run, why, StopsByTrigger(a_start.quest), false);
						}
						return;
					}
					const auto aliases = AliasesOf(quest);  // the mismatches name its aliases: kept while they are
					const auto mismatches = CompareHere(quest, aliases, a_start.fills);
					if (RadiantRules::SameTargets(mismatches) && entry && !RadiantRules::JoinsRunning(*entry, QuestStageLayout::Done(quest))) {
						// Our own attack of it has started (its attackers stand here): joined, the host's would be a second wave.
						Decline(a_start.quest, run, "this game's own attack of it has started already");
					} else if (RadiantRules::SameTargets(mismatches)) {
						if (yielded && OursRun(a_start.quest)) {
							gaveWay.insert(a_start.quest);  // ours gave way and follows theirs: the owner's stages are held here too (FollowsRun)
						}
						WriteScript(quest, run, false, a_start.intro, a_start.stages);
						Share(a_start.quest, run, a_start.stages, "it runs here with the same targets", a_start.fills);
					} else if (yielded) {
						// The same job at the same trigger with other markers: ours gives way, and theirs starts once it has stopped.
						Replace(quest, a_start, run, FirstDecisive(mismatches), true, yieldedOurs);
					} else if (entry && RadiantRules::Replaces(*entry, book.Knows(a_start.quest), QuestSync::PlayerStarted(quest), (quest->data.flags & QUEST_RUN_ONCE) != 0)) {
						// A cache job of ours never taken: stopped as its family's are (what its 0 placed removed with it; its
						// trigger, never turned off, left as it is), not by the console's stop alone, which would leave its actors.
						Replace(quest, a_start, run, FirstDecisive(mismatches), StopsByTrigger(a_start.quest), true);
					} else {
						Decline(a_start.quest, run, std::format("it runs here already with other targets ({})", FirstDecisive(mismatches)));
						TellDiffers(quest, entry && entry->attack);
					}
					return;
				}
			case Answer::kStart:
				break;
			}
			StartHere(quest, a_start, run, {});
		}

		// The radiants and jobs seen not to run since this world was loaded: one that runs after is a new run (RadiantStart::fresh).
		std::set<std::uint32_t> seenStopped;

		// A run of ours: the quest handed out here, in a session, the player told of it.
		void Begin(RE::TESQuest* a_quest)
		{
			const auto id = a_quest->GetFormID();
			auto       done = QuestStageLayout::Done(a_quest);
			if (done.size() > Protocol::MAX_RADIANT_STAGES) {
				done.erase(done.begin(), done.end() - Protocol::MAX_RADIANT_STAGES);
			}
			auto       fills = FillsOf(a_quest);
			const bool fresh = seenStopped.erase(id) != 0;
			const auto run = book.Begin(id, self, done, fills, fresh);
			if (Spawned(id)) {
				sentFills[id] = fills;  // sent again as they change (ResendChangedFills)
			}
			Protocol::RadiantStart start{ 0, id, run.serial, std::move(fills), done, IntroToSend(a_quest), fresh, EnemyFactionToSend(a_quest) };
			sentFactions[id] = start.enemyFaction;
			outgoing.push_back(Protocol::Encode(start, Protocol::MessageType::kReportRadiantStart));
			++begun;
			REX::INFO("RadiantSync: sharing our run {} of {:08X} '{}' ({} fills, {} stage(s) done)", run.serial, id, QuestName(a_quest), start.fills.size(), done.size());
		}

		void SendAgain(std::uint32_t a_quest, const Run& a_run)
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
			if (!quest || !(quest->data.flags & QUEST_RUNNING)) {
				return;
			}
			auto done = QuestStageLayout::Done(quest);
			if (done.size() > Protocol::MAX_RADIANT_STAGES) {
				done.erase(done.begin(), done.end() - Protocol::MAX_RADIANT_STAGES);
			}
			auto fills = FillsOf(quest);
			if (Spawned(a_quest)) {
				sentFills[a_quest] = fills;
			}
			const auto faction = EnemyFactionToSend(quest);
			sentFactions[a_quest] = faction;
			outgoing.push_back(Protocol::Encode(Protocol::RadiantStart{ 0, a_quest, a_run.serial, std::move(fills), done, IntroToSend(quest), book.Fresh(a_quest), faction },
				Protocol::MessageType::kReportRadiantStart));
		}

		// Our Minutemen settlement jobs: how each was given is kept by its script's story event handler, which runs after
		// the quest is seen started here and its run sent. The script is read again (every RadiantRules::INTRO_READ_EVERY,
		// while nothing is set) and the run sent again once it says how: the friends' games set the same in theirs.
		void ResendChangedIntro(Clock::time_point a_now)
		{
			const auto due = introSent.Due(a_now);
			if (due.empty()) {
				return;
			}
			const auto ours = book.Ours(self);
			for (const auto id : due) {
				const auto run = std::ranges::find(ours, id, &std::pair<std::uint32_t, Run>::first);
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				if (run == ours.end() || !quest || !(quest->data.flags & QUEST_RUNNING)) {
					continue;
				}
				const auto intro = IntroHere(quest);
				if (!intro || !introSent.Changed(id, *intro)) {
					continue;
				}
				SendAgain(id, run->second);
				if (introsResent++ < LOGGED) {
					REX::INFO("RadiantSync: our run {} of {:08X} '{}' was given by {} (its script says so now), so it is sent again", run->second.serial, id, QuestName(quest),
						RadiantRules::IntroText(*intro));
				}
			}
		}

		// Our runs of quests whose actors are made at runtime: sent again when their fills change (an actor of ours shared
		// since the start, as our player came to it, names itself to the friends by its spawn id, and their games force
		// their copies in; after our load it is seen again under a new id), as a run is sent again to a game that joins.
		void ResendChangedFills()
		{
			for (const auto& [id, run] : book.Ours(self)) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				if (!quest || !(quest->data.flags & QUEST_RUNNING)) {
					continue;
				}
				// Our enemy faction changed since it was sent (sent before the job's 0 rolled it, or rolled again): sent again,
				// so a friend writes ours, not the none sent before (RadiantRules::FactionTarget).
				const auto faction = sentFactions.find(id);
				const auto before = faction != sentFactions.end() ? std::optional<std::uint32_t>{ faction->second } : std::nullopt;
				if (RadiantRules::ResendsFaction(before, EnemyFactionToSend(quest))) {
					SendAgain(id, run);
					REX::INFO("RadiantSync: our run {} of {:08X} '{}': its enemy faction changed to {:08X} (sent {:08X}), so it is sent again", run.serial, id, QuestName(quest),
						EnemyFactionToSend(quest), *before);
					continue;
				}
				const auto fills = sentFills.find(id);
				if (fills == sentFills.end() || FillsOf(quest) == fills->second) {
					continue;
				}
				SendAgain(id, run);
				if (++resentFills <= LOGGED) {
					REX::INFO("RadiantSync: our run {} of {:08X} '{}': its fills changed (an actor of it shared since), so it is sent again", run.serial, id, QuestName(quest));
				}
			}
		}

		// This game's own actors of a followed run made at another reference than the owner's (a_place.theirs, in memory
		// here), moved to the owner's: each once for the job, only one the quest's own start made (never our copy of the
		// owner's, which stands where their game has it), alive, and only one our player can't have met or be about to:
		// of a run this game's start made in this session, never loaded here since (RadiantRules::PlaceBook::Moves), its
		// cell not attached now, and our player not near the owner's reference (RadiantRules::PlaceIsNear: our copy of the
		// owner's actor is placed there then, and takes the alias). Our player between cells is as good as near.
		void MoveMadeActors(RE::TESQuest* a_quest, const RadiantRules::Place& a_place, std::string_view a_who)
		{
			const auto target = SaveGuard::LookUp<RE::TESObjectREFR>(a_place.theirs);
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!target || target->IsDeleted() || !player) {
				return;
			}
			const auto targetCell = target->GetParentCell();
			const auto ourCell = player->GetParentCell();
			if (!ourCell) {
				return;  // where our player is can't be said
			}
			const bool sameCell = targetCell && targetCell == ourCell;
			const bool outdoors = (!targetCell || !targetCell->IsInterior()) && !ourCell->IsInterior();
			const auto dx = target->data.location.x - player->data.location.x, dy = target->data.location.y - player->data.location.y;
			if (RadiantRules::PlaceIsNear(sameCell, outdoors, std::sqrt(dx * dx + dy * dy))) {
				return;
			}
			const auto id = a_quest->GetFormID();
			for (const auto alias : a_place.actors) {
				const auto ref = a_quest->GetAliasedRef(alias).get();
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				const auto local = actor ? actor->GetFormID() : 0u;
				if (!actor || actor->IsDeleted() || actor->IsDead(false) || !Protocol::IsSpawnRef(local) || Spawns::CopyIdOf(local) != 0) {
					continue;
				}
				const auto cell = actor->GetParentCell();
				if (actor->Get3D() || (cell && cell->IsAttached())) {
					placeBook.Loaded(id, local);  // AlignPlaces marks it too; never moved from now on
					continue;
				}
				if (!placeBook.Moves(id, alias, local)) {
					continue;
				}
				ConsoleQueue::Run(std::format("{:08X}.moveto {:08X}", local, a_place.theirs));
				if (placeActorsMoved++ < LOGGED) {
					REX::INFO("{}: this game's own {:08X} (alias {}) moved to their reference {:08X} (alias {}): this game's marker leads to where their actor stands", a_who, local,
						alias, a_place.theirs, a_place.at);
				}
			}
		}

		// A followed run's places (RadiantRules::PlacesOf: the aliases its actors are made at, where the game picks the
		// reference per run): an alias that holds another reference here than in the owner's game is forced onto the
		// owner's once that is in memory here, and this game's own actors made at the other one are moved to it, each
		// once, if our player can't have met them (MoveMadeActors) and is not near where they go. This game's marker for
		// the job then leads to where the owner's actor stands; our copy of that takes the alias as our player comes near
		// (RefillAliases), and ours goes then. Nothing is done while the quest starts or stops (Encounters::ForceOpen), or
		// with an alias that holds our copy of the owner's actor already.
		void AlignPlaces(RE::TESQuest* a_quest, std::span<const Protocol::RadiantFill> a_fills, std::string_view a_who, Clock::time_point a_now)
		{
			const auto rules = EntryOf(a_quest);
			if (!rules || !rules->spawned) {
				return;
			}
			const auto id = a_quest->GetFormID();
			const auto here = [&](std::uint32_t a_alias) {
				const auto ref = a_quest->GetAliasedRef(a_alias).get();
				return ref && !ref->IsDeleted() ? ref->GetFormID() : 0u;
			};
			// The game has the reference's form (a persistent reference's, or one whose cell is loaded): enough to force an
			// alias onto it and to move to it. Its cell need not be loaded.
			const auto inMemory = [](std::uint32_t a_form) {
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_form);
				return ref && !ref->IsDeleted();
			};
			// This game's own actors of the run that are loaded now (3D, or their cell attached): our player may have met
			// them, so none is moved from now on (PlaceBook::Loaded), whatever the places say.
			for (const auto& row : RadiantRules::MADE_AT) {
				if (rules->file != 0 || row.quest != rules->quest) {
					continue;
				}
				const auto ref = a_quest->GetAliasedRef(row.actor).get();
				const auto cell = ref ? ref->GetParentCell() : nullptr;
				if (ref && (ref->Get3D() || (cell && cell->IsAttached()))) {
					placeBook.Loaded(id, ref->GetFormID());
				}
			}
			const auto places = RadiantRules::PlacesOf(rules->file, rules->quest, a_fills, here, inMemory);
			if (places.empty()) {
				return;
			}
			const bool open = Encounters::ForceOpen(a_quest->data.flags, a_quest->promoteTask.get() != nullptr);
			for (const auto& place : places) {
				switch (place.state) {
				case RadiantRules::PlaceState::kNotLoaded:
					if (placeBook.NotLoaded(id, place.at, place.theirs)) {
						++placesWaiting;
						REX::INFO("{}: alias {} (where the run's actors are made) holds {:08X} here and {:08X} in their game, and their reference is not in memory here: this game's "
								  "actors of the run stay where it made them until it is",
							a_who, place.at, place.ours, place.theirs);
					}
					continue;
				case RadiantRules::PlaceState::kSame:
					if (const auto asks = placeBook.Same(id, place.at, place.theirs)) {
						++placesAligned;
						REX::INFO("{}: alias {} (where the run's actors are made) holds their reference {:08X} after {} ask(s)", a_who, place.at, place.theirs, asks);
					}
					if (!placeBook.Asked(id, place.at, place.theirs)) {
						continue;  // this game's own pick was theirs: its actors were made there
					}
					break;
				case RadiantRules::PlaceState::kDiffers:
					if (!open) {
						continue;
					}
					switch (placeBook.Differs(id, place.at, place.theirs, a_now)) {
					case RadiantRules::PlaceBook::Step::kAsk:
						{
							const bool ok = ForceAliasRef(a_quest, place.at, place.theirs);
							if (placesAsked++ < LOGGED) {
								REX::INFO("{}: alias {} (where the run's actors are made) holds {:08X} here and {:08X} in their game: {}", a_who, place.at, place.ours, place.theirs,
									ok ? "forced onto theirs" : "it could not be forced onto theirs, asked again");
							}
						}
						break;
					case RadiantRules::PlaceBook::Step::kGiveUp:
						if (placesGivenUp++ < LOGGED) {
							REX::WARN("{}: alias {} (where the run's actors are made) still holds {:08X}, not their {:08X}, after {} asks (quest flags {:04X}): left as it is",
								a_who, place.at, place.ours, place.theirs, RadiantRules::PLACE_ASKS, a_quest->data.flags);
						}
						break;
					default:
						break;
					}
					break;
				}
				if (open) {
					MoveMadeActors(a_quest, place, a_who);
				}
			}
		}

		// The friends' runs shared here whose actors are theirs (followed): each alias that names one of their actors holds
		// our copy of it once that is placed (Encounters::RefillsOf: a copy placed later than the start, as our player came
		// near, or anew after a save). Our own actor of the quest the alias still holds (our start made one for it, not seen
		// loaded yet) goes first, as a follower's are removed (Spawns::RemoveFollowedActor).
		void Refill(Clock::time_point a_now)
		{
			for (const auto& [id, entry] : followed.Entries()) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				if (!quest || !(quest->data.flags & QUEST_RUNNING) || !book.Shares(id)) {
					continue;
				}
				const auto who = std::format("RadiantSync: player {}'s run {} of {:08X} '{}'", entry.run.origin, entry.run.serial, id, QuestName(quest));
				const auto count = RefillAliases(quest, entry.fills, forced[id], who, a_now);
				refilled += count.asked;
				refillsFailed += count.failed;
				AlignPlaces(quest, entry.fills, who, a_now);
			}
		}

		// The quest's reference alias with this id (none: a keyword target, or one with no alias, NO_ALIAS).
		RE::BGSRefAlias* RefAliasOf(RE::TESQuest* a_quest, std::uint32_t a_alias)
		{
			for (const auto entry : a_quest->aliases) {
				if (entry && entry->aliasID == a_alias) {
					return AsRef(entry);
				}
			}
			return nullptr;
		}

		// The quest's objectives as they are here, for RadiantRules::HollowJob: each open or not, and of the aliases it
		// points at (BGSQuestObjective's targets, each by its alias), how many are targets and how many of those stand
		// (RadiantRules::TargetOf: an alias that isn't a reference alias of the quest, or holds a marker of the place
		// rather than an actor, says nothing).
		std::vector<RadiantRules::ObjectiveHere> ObjectivesOf(RE::TESQuest* a_quest)
		{
			std::vector<RadiantRules::ObjectiveHere> out;
			for (const auto objective : a_quest->objectives) {
				if (!objective) {
					continue;
				}
				RadiantRules::ObjectiveHere here{ RadiantRules::ObjectiveOpen(objective->state), 0, 0 };
				for (std::uint32_t i = 0; objective->targets && i < objective->numTargets; ++i) {
					const auto target = objective->targets[i];
					if (!target) {
						continue;
					}
					const auto alias = RefAliasOf(a_quest, target->targetAlias);
					const auto ref = alias ? a_quest->GetAliasedRef(alias->aliasID).get() : nullptr;
					here.Add(RadiantRules::TargetOf(alias != nullptr, ref != nullptr, ref && ref->As<RE::Actor>(), ref && !ref->IsDeleted() && !ref->IsDisabled()));
				}
				out.push_back(here);
			}
			return out;
		}

		// Whether a friend's run of the quest is known here: followed once and not over since (the owner gone, or the
		// session), shared in the book, or held for its session (a save from inside it loaded). Only such a run is ever
		// run again as this game's own when it is left hollow; a player's own run never is. Out of a session after the
		// game restarted, the record alone can't say whose a run was (self is unknown until a welcome): known again once
		// the player is in a session.
		bool FriendsRun(std::uint32_t a_quest)
		{
			if (followed.Once(a_quest)) {
				return true;
			}
			if (self == 0) {
				return false;
			}
			for (const auto& [id, run] : book.Shared()) {
				if (id == a_quest && run.origin != self) {
					return true;
				}
			}
			// A held run of another session says nothing: the player had another id there (RadiantRules::HeldFriendsRun).
			return held && RadiantRules::HeldFriendsRun(*held, a_quest, self, session);
		}

		// Whether an alias the quest's own start creates holds an enabled reference (RadiantRules::HollowJob's a_createdStanding),
		// or, for a quest whose script places its actors (Entry::placed), any alias of it holds an enabled one made at runtime
		// (RadiantRules::MadeByQuest, as Spawns counts them).
		bool CreatedStanding(RE::TESQuest* a_quest)
		{
			const bool placed = PlacesByScript(a_quest->GetFormID());
			for (const auto alias : a_quest->aliases) {
				if (!alias || !AsRef(alias) || (alias->fillType != QuestActors::FILL_CREATED && !placed)) {
					continue;
				}
				const auto ref = a_quest->GetAliasedRef(alias->aliasID).get();
				if (ref && RadiantRules::MadeByQuest(alias->fillType == QuestActors::FILL_CREATED, placed, Protocol::IsSpawnRef(ref->GetFormID())) && !ref->IsDeleted() &&
					!ref->IsDisabled()) {
					return true;
				}
			}
			return false;
		}

		// For friends whose games don't know our runs going (they joined, or loaded a save), or know a run shared here only
		// as it was (this game loaded a save inside it, or came back): our runs' starts again, and the stages done here
		// under each run shared here. A start of a run a game shares already sets only what is new there (its stages, each
		// once: Book::Accept; how the job was given: SetIntro; its fills), so this pays nothing twice.
		void Resend()
		{
			for (const auto& [quest, run] : book.Ours(self)) {
				SendAgain(quest, run);
			}
			for (const auto& [id, run] : book.Shared()) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				if (!quest || !(quest->data.flags & QUEST_RUNNING)) {
					continue;
				}
				for (const auto stage : QuestStageLayout::Done(quest)) {
					outgoing.push_back(Protocol::Encode(Protocol::RadiantStage{ 0, id, run.origin, run.serial, stage }, Protocol::MessageType::kReportRadiantStage));
					++sent;
				}
			}
		}

		// A radiant running here, for Book::Restore (nothing if it doesn't run, or isn't one shared by its run).
		std::optional<RadiantRules::QuestHere> QuestHereOf(std::uint32_t a_id)
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_id);
			if (!quest || !MayShare(quest) || !(quest->data.flags & QUEST_RUNNING) || RadiantSync::ShareOf(quest) != RadiantRules::Share::kShared) {
				return std::nullopt;
			}
			return RadiantRules::QuestHere{ QuestStageLayout::Done(quest), FillsOf(quest) };
		}

		// The held record taken in, in a session and with the world loaded: its runs shared again as they were if it is this
		// session's (and the session shares radiants), where their quests still run here with their targets, under their
		// own runs, which a friend who finished one knows (a new number would be a new run there, its reward paid again).
		// Its runs whose quests stopped here since, or run for another run now, are finished in their session (the player
		// finished one alone after leaving it, and a friend still on it shares it again when they come back).
		void Adopt()
		{
			if (!held) {
				return;
			}
			auto record = std::move(*held);
			held.reset();
			std::vector<RadiantRules::Saved::Quest> planless;  // a mod's job running here: its run is taken in once the host's plan is here
			std::erase_if(record.shared, [&](const RadiantRules::Saved::Quest& a_quest) {
				if (AwaitsPlan(a_quest.quest)) {
					planless.push_back(a_quest);
					return true;
				}
				return false;
			});
			std::vector<RadiantRules::Saved::Quest> kept;  // running still, of another session (or radiants not shared here)
			const auto shared = book.Restore(record, QuestHereOf, Enabled(), Clock::now(), &kept);
			kept.insert(kept.end(), planless.begin(), planless.end());
			if (!kept.empty()) {
				held = RadiantRules::Saved{ record.session, std::move(kept), {} };  // finished in their session once over (Frame)
			}
			restored += static_cast<std::uint32_t>(shared);
			if (!record.shared.empty()) {
				REX::INFO("RadiantSync: {} of {} run(s) this world shared shared again as they were; {} of other sessions kept until over", shared, record.shared.size(),
					held ? held->shared.size() : 0);
			}
			if (shared != 0) {
				Resend();
			}
		}

		void AbortStart()
		{
			if (starting) {
				Restore(starting->saved);
				if (starting->replaced) {
					const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(starting->quest);
					if (quest && !(quest->data.flags & QUEST_RUNNING)) {
						if (starting->stopping && starting->uncount) {
							CountOff(starting->quest);  // ours stopped; theirs won't start now
						}
						RestartOwn(starting->quest);  // so ours starts again
					}
				}
				starting.reset();
			}
		}
	}

	bool Enabled()
	{
		const auto& config = Config::Get();
		return config.sharedRadiants && config.syncQuests && Story::Shared();
	}

	namespace
	{
		// A quest by its file and its form ID there (no load index), as RadiantRules::RADIANTS names it: nothing for a form
		// from a mod, a runtime-made one or a file the rules do not know. The load order of this game does not matter.
		std::optional<std::pair<std::uint8_t, std::uint32_t>> LocalOf(const RE::TESForm* a_quest)
		{
			if (!a_quest || !Official::IsOfficialForm(a_quest)) {
				return std::nullopt;
			}
			const auto file = a_quest->GetFile(0);
			const auto index = file ? StageRules::FileOf(file->GetFilename()) : std::nullopt;
			if (!index) {
				return std::nullopt;
			}
			return std::pair{ static_cast<std::uint8_t>(*index), a_quest->GetFormID() & 0x00FFFFFFu };
		}

		// RADIANTS' quests in this game: the runtime form ID of each (0: its file is not in this load order, so the quest is
		// skipped, quietly). Resolved once the game's data is loaded (the first poll in a session): a load order is
		// fixed for the life of the process.
		std::array<std::uint32_t, RadiantRules::RADIANTS.size()> radiantQuests{};

		void SeeStopped()
		{
			const auto see = [](std::uint32_t a_id) {
				const auto quest = a_id ? RE::TESForm::GetFormByID<RE::TESQuest>(a_id) : nullptr;
				if (quest && !(quest->data.flags & QUEST_RUNNING)) {
					seenStopped.insert(a_id);
				} else if (quest && book.Knows(a_id)) {
					seenStopped.erase(a_id);  // a friend's run of it: ours to begin only after the next stop
				}
			};
			for (std::size_t i = 0; i < RadiantRules::RADIANTS.size(); ++i) {
				see(radiantQuests[i]);
			}
			for (const auto& [id, job] : plannedJobs) {
				see(id);
			}
		}
		bool                                                      radiantsResolved = false;

		void ResolveRadiants()
		{
			if (radiantsResolved) {
				return;
			}
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!handler) {
				return;
			}
			for (std::size_t i = 0; i < RadiantRules::RADIANTS.size(); ++i) {
				const auto& entry = RadiantRules::RADIANTS[i];
				const auto  quest = handler->LookupForm<RE::TESQuest>(entry.quest, StageRules::FileName(static_cast<StageRules::File>(entry.file)));
				radiantQuests[i] = quest ? quest->GetFormID() : 0;
			}
			radiantsResolved = true;
		}

		std::vector<std::uint32_t> TriggeredHere()
		{
			ResolveRadiants();
			std::vector<std::uint32_t> out;
			for (std::size_t i = 0; i < RadiantRules::RADIANTS.size(); ++i) {
				const auto& entry = RadiantRules::RADIANTS[i];
				const auto  id = radiantQuests[i];
				if (id == 0 || !RadiantRules::IsTriggered(entry.file, entry.quest)) {
					continue;
				}
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				if (quest && (quest->data.flags & QUEST_RUNNING)) {
					out.push_back(id);
				}
			}
			return out;
		}

		std::vector<Holder> HoldersOf(const RE::TESQuest* a_quest, const RadiantRules::Plan& a_plan)
		{
			ResolveRadiants();
			std::vector<Holder> out;
			// Only their picks a reservation here would keep out (RadiantRules::ReservationBlocks).
			std::vector<RadiantRules::Force> blocked;
			for (const auto& force : a_plan.forces) {
				const auto it = std::ranges::find_if(a_quest->aliases, [&](const RE::BGSBaseAlias* a_alias) { return a_alias && a_alias->aliasID == force.alias; });
				if (it != a_quest->aliases.end() && RadiantRules::ReservationBlocks(Flags(*it))) {
					blocked.push_back(force);
				}
			}
			if (blocked.empty()) {
				return out;
			}
			for (const auto id : radiantQuests) {
				if (id == 0 || id == a_quest->GetFormID()) {
					continue;
				}
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				if (!quest || !(quest->data.flags & QUEST_RUNNING) || !RadiantRules::HoldsTargetOf(blocked, ReservedBy(quest))) {
					continue;
				}
				out.push_back({ id, RadiantRules::HolderYields({ .shared = book.Shares(id) || followed.Follows(id), .starting = book.IsStarting(id), .told = QuestSync::PlayerStarted(quest) }) });
			}
			return out;
		}

		bool OtherHoldsOnRadiant(std::uint32_t a_except)
		{
			const auto holding = [&](std::uint32_t a_id) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_id);
				return a_id != a_except && quest && (quest->data.flags & QUEST_RUNNING) && !StoppingTriggered(a_id) && RadiantRules::HoldsOnRadiant(QuestStageLayout::Done(quest));
			};
			// The Rogue Robot jobs alone hold it, the Brotherhood's assault among them (a cache job's stages say nothing of it:
			// RadiantRules::HoldsOnRadiant by family).
			return std::ranges::any_of(TriggeredHere(), [&](std::uint32_t a_id) {
				const auto family = FamilyOf(a_id);
				return family && family->onRadiant && holding(a_id);
			});
		}

		// Preston's attacks of the host's runs shared here, held back every poll (RadiantRules::HoldsAttack: the script may
		// have set PlayerIsWaiting false as a wait ended), their timers pushed out every ATTACK_TIMER_EVERY; and those no
		// longer held (the run over or no longer shared here, the session over) or a loaded world's let go. In a session or
		// out of one.
		void HoldAttacks(Clock::time_point a_now)
		{
			ResolveRadiants();
			const bool              push = a_now - attackPushed >= RadiantRules::ATTACK_TIMER_EVERY;
			std::set<std::uint32_t> holding;
			for (std::size_t i = 0; i < RadiantRules::RADIANTS.size(); ++i) {
				const auto  id = radiantQuests[i];
				const auto& entry = RadiantRules::RADIANTS[i];
				if (id == 0 || !entry.attack) {
					continue;
				}
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				if (!quest) {
					continue;
				}
				const bool running = (quest->data.flags & QUEST_RUNNING) != 0;
				if (RadiantRules::HoldsAttack(&entry, Enabled() && book.Shares(id), OursRun(id), running)) {
					HoldAttack(quest, push);
					holding.insert(id);
				} else if (attacksHeld.contains(id) || attacksLoaded) {
					LetAttackGo(quest, attacksHeld.contains(id));
				}
			}
			if (push) {
				attackPushed = a_now;
			}
			// Settlers a hold let go before its raise ran: given back once it has (held again meanwhile: left held).
			for (auto it = settlersOwed.begin(); it != settlersOwed.end();) {
				const auto id = *it;
				if (holding.contains(id)) {
					it = settlersOwed.erase(it);
					continue;
				}
				if (RaiseQueued(id)) {
					++it;
					continue;
				}
				it = settlersOwed.erase(it);
				if (const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id)) {
					LetSettlersGo(quest);
				}
			}
			attacksHeld = std::move(holding);
			attacksLoaded = false;
		}

		// Our runs of quests whose actors are made at runtime that are hollow (RadiantRules::HollowJob: the player has an
		// objective and nothing stands to do it to): a followed run's once the owner's copies are gone, with the session,
		// the owner (left, or loaded a save from before the run) or our own save loaded alone (no copy is saved). One that
		// was a friend's (FriendsRun: never a player's own) and hollow for HOLLOW_JOB_WAIT with no friend's run of it
		// followed, waiting its turn or starting all the while (RadiantRules::HollowClock: the owner back, or their save
		// loaded from inside the run, sends it again, it is followed again and the clock starts over) is run again as this
		// game's own: the quest stopped (its run over here: the owner's later send of it is ignored, as a finished run's)
		// and started again (RestartOwn), so its start picks a place and makes its actors afresh, and the giver offers the
		// job as a fresh one; the player is told. In a session or out of one.
		void SweepHollow(Clock::time_point a_now)
		{
			ResolveRadiants();
			for (std::size_t i = 0; i < RadiantRules::RADIANTS.size(); ++i) {
				const auto id = radiantQuests[i];
				if (id == 0 || !RadiantRules::RADIANTS[i].spawned) {
					continue;
				}
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
				const bool running = quest && (quest->data.flags & QUEST_RUNNING);
				const bool standsIn = followed.Follows(id) || (starting && starting->quest == id) || book.IsStarting(id) || Restarting(id) ||
				                      std::ranges::any_of(pending, [&](const Protocol::RadiantStart& a_start) { return a_start.quest == id; });
				if (!running && !standsIn) {
					followed.Ended(id);  // stopped out of a session (the book saw nothing): a later run of it is this game's own
				}
				const bool isHollow = running && RadiantRules::HollowJob(ObjectivesOf(quest), CreatedStanding(quest));
				if (!hollow.Poll(id, isHollow, standsIn, isHollow && !standsIn && FriendsRun(id), a_now) || Paused()) {
					continue;
				}
				const auto hollowFor = hollow.HollowFor(id, a_now).value_or(Clock::duration{});
				hollow.Forget(id);
				const auto runs = book.Shared();
				const auto run = std::ranges::find(runs, id, &std::pair<std::uint32_t, Run>::first);
				REX::INFO("RadiantSync: our {:08X} '{}' has been hollow {} s with nothing standing in (an objective shown, nothing standing to do it to, none of the actors its start made){}: stopped, to be run again as this game's own",
					id, QuestName(quest), std::chrono::duration_cast<std::chrono::seconds>(hollowFor).count(),
					run != runs.end() ? std::format("; player {}'s run {} of it is over here", run->second.origin, run->second.serial) : std::string{});
				book.Ended(id, a_now);  // over here: never started here again (the owner's send of it is ignored from now on)
				Unfollow(id);
				reloadMarks.Ended(id);
				sentFills.erase(id);
				sentFactions.erase(id);
				introSent.Forget(id);
				intros.Forget(id);
				stopped.erase(id);
				++hollowRestarted;
				// A Railroad job stopped between its offer and its take would leave the jobs on offer one too high (as one
				// stopped for a friend's run would: StoppedForThem); a hollow job has been taken, so this is a guard.
				if (const auto offer = RadiantRules::OfferOf(id); offer && RadiantRules::LeavesCounted(id, QuestStageLayout::Done(quest), GlobalValue(offer->global))) {
					CountOff(id);
				}
				if (StopsByTrigger(id)) {
					// A Rogue Robot job (a friend's whose owner left, most often): its trigger armed again and DLC01PlayerOnRadiant
					// set back as it stops, or no job would roll at that trigger, or at all, here again.
					StopTriggered(quest, "it was left hollow");
				} else {
					ConsoleQueue::Run(std::format("stopquest {:08X}", id));
				}
				RestartOwn(id, "it was left hollow (nothing stands for its objective)");
				const char* name = QuestName(quest);
				Hud::Notify(Text::Format("radiant.job_back", { { "quest", name && *name ? std::string{ name } : Text::Get("quest.a_quest") } }));
			}
		}
	}

	void SetPlanned(const std::vector<Protocol::StoryQuest>& a_jobs)
	{
		std::map<std::uint32_t, PlannedJob> now;
		for (const auto& job : a_jobs) {
			RadiantRules::Entry entry{ RadiantRules::NO_FILE, job.quest & 0x00FFFFFFu, {}, RadiantRules::Share::kShared };
			entry.planned = true;
			now.emplace(job.quest, PlannedJob{ entry, job.picks });
		}
		plannedJobs = std::move(now);
	}

	const RadiantRules::Entry* EntryOf(const RE::TESQuest* a_quest)
	{
		if (const auto planned = PlannedOf(a_quest)) {
			return &planned->entry;
		}
		// Polled for every quest: the form ID alone (cheap) rules out nearly all of them before the file name is compared.
		if (!a_quest || !RadiantRules::MayBeRadiant(a_quest->GetFormID() & 0x00FFFFFFu)) {
			return nullptr;
		}
		const auto local = LocalOf(a_quest);
		return local ? RadiantRules::Find(local->first, local->second) : nullptr;
	}

	const RadiantRules::Entry* EntryOf(std::uint32_t a_questId)
	{
		return EntryOf(RE::TESForm::GetFormByID<RE::TESQuest>(a_questId));
	}

	RadiantRules::Share ShareOf(const RE::TESQuest* a_quest)
	{
		const auto entry = EntryOf(a_quest);
		return entry ? entry->share : RadiantRules::Share::kNotRadiant;
	}

	RadiantRules::Share ShareOf(std::uint32_t a_questId)
	{
		return ShareOf(RE::TESForm::GetFormByID<RE::TESQuest>(a_questId));
	}

	bool IsRadiant(const RE::TESQuest* a_quest)
	{
		return ShareOf(a_quest) != RadiantRules::Share::kNotRadiant;
	}

	bool IsRadiant(std::uint32_t a_questId)
	{
		return IsRadiant(RE::TESForm::GetFormByID<RE::TESQuest>(a_questId));
	}

	std::string StartWithEvent(RE::TESQuest* a_quest, std::uint32_t a_ref, std::uint32_t a_location, std::span<const std::pair<std::uint32_t, std::uint32_t>> a_aliases,
		std::string_view a_who, std::span<const std::uint32_t> a_loosen)
	{
		if (!a_quest || !Calibrated()) {
			return "error: no such quest, or this game's aliases can't be read";
		}
		if (a_quest->data.flags & QUEST_RUNNING) {
			return "error: it is running already";
		}
		if (const auto verdict = QuestStart::Judge(a_quest); QuestStartRules::Waits(verdict)) {
			return std::format("wait: {:08X} '{}' can't be started yet: {}", a_quest->GetFormID(), QuestName(a_quest), QuestStartRules::Why(verdict));
		}
		RadiantRules::Plan plan;
		for (const auto alias : a_quest->aliases) {
			if (!alias || alias->aliasID == NO_ALIAS) {
				continue;
			}
			// Named by the caller (alias ID, form), or what the story manager's event fills: its reference (the settlement's
			// workshop, the quest giver) and, where the quest reads one, its location.
			const auto named = std::ranges::find(a_aliases, alias->aliasID, &std::pair<std::uint32_t, std::uint32_t>::first);
			if (const auto ref = AsRef(alias)) {
				if (named != a_aliases.end()) {
					plan.forces.push_back({ alias->aliasID, Kind::kRef, named->second });
				} else if (a_ref != 0 && ref->fillType == static_cast<std::uint16_t>(RE::BGSRefAlias::FILL_TYPE::kFromEvent)) {
					plan.forces.push_back({ alias->aliasID, Kind::kRef, a_ref });
				}
			} else if (const auto loc = AsLoc(alias)) {
				if (named != a_aliases.end()) {
					plan.forces.push_back({ alias->aliasID, Kind::kLoc, named->second });
				} else if (a_location != 0 && loc->forcedFromEvent != 0xFFFFFFFF && loc->forcedFromAlias == 0xFFFFFFFF) {
					plan.forces.push_back({ alias->aliasID, Kind::kLoc, a_location });
				}
			}
		}
		if (plan.forces.empty()) {
			return "error: nothing to force: none of its aliases is filled from the story manager's event, and none was named";
		}
		std::vector<Saved> saved;
		if (!Force(a_quest, plan, saved)) {
			return "error: an alias couldn't be forced";
		}
		// The caller named these, so the game's own pick between them is theirs: their conditions are lifted for the start
		// (Restore puts them back), as a friend's pick is for an optional alias.
		for (const auto& entry : saved) {
			if (const auto ref = AsRef(entry.alias)) {
				ref->conditions = nullptr;
			} else if (const auto loc = AsLoc(entry.alias)) {
				loc->conditions = nullptr;
			}
		}
		// The game's own start (QuestStart) fills the aliases before it returns, so the definitions are put back at once,
		// started or not. One that failed on a fill is asked once more with the caller's a_loosen loosened (StartLoosened).
		auto result = QuestStart::Start(a_quest);
		if (!result.started) {
			result = StartLoosened(a_quest, a_loosen, saved, std::move(result), a_who);
		}
		Restore(saved);
		if (result.started) {
			REX::INFO("RadiantSync: {} of {:08X} '{}': it runs, {} alias(es) forced for the start", a_who, a_quest->GetFormID(), QuestName(a_quest), plan.forces.size());
			return std::format("ok: {:08X} '{}' is running, started with {} alias(es) forced (put back)", a_quest->GetFormID(), QuestName(a_quest), plan.forces.size());
		}
		REX::INFO("RadiantSync: {} of {:08X} '{}': it didn't start: {}", a_who, a_quest->GetFormID(), QuestName(a_quest), result.why);
		return std::format("{}: {:08X} '{}' didn't start with {} alias(es) forced (put back): {}", result.wait ? "wait" : "error", a_quest->GetFormID(), QuestName(a_quest),
			plan.forces.size(), result.why);
	}

	std::vector<Protocol::RadiantFill> PicksHere(RE::TESQuest* a_quest, std::span<const Protocol::StoryPick> a_picks)
	{
		std::vector<Protocol::RadiantFill> out;
		if (!a_quest || !Calibrated()) {
			return out;
		}
		for (const auto& pick : a_picks) {
			const auto kind = pick.place ? Kind::kLoc : Kind::kRef;
			const auto wire = Wire(kind, Here(a_quest, kind, pick.alias), true);
			out.push_back({ pick.alias, static_cast<std::uint8_t>(kind), wire.value_or(Protocol::RADIANT_UNSHARED_REF) });
		}
		return out;
	}

	std::optional<std::uint32_t> PickHere(const Protocol::RadiantFill& a_fill)
	{
		return Resolve(static_cast<Kind>(a_fill.kind), a_fill.form);
	}

	bool MustFill(RE::TESQuest* a_quest, std::uint32_t a_alias)
	{
		if (a_quest) {
			for (const auto alias : a_quest->aliases) {
				if (alias && alias->aliasID == a_alias) {
					return (Flags(alias) & RadiantRules::ALIAS_OPTIONAL) == 0;
				}
			}
		}
		return false;
	}

	RadiantRules::InPlace PickInPlace(RE::TESQuest* a_quest, std::span<const Protocol::RadiantFill> a_fills, const Protocol::RadiantFill& a_fill)
	{
		if (!a_quest || a_fill.kind != static_cast<std::uint8_t>(Kind::kRef)) {
			return RadiantRules::InPlace::kNoPlace;
		}
		return InPlaceHere(AliasesOf(a_quest), a_fills, a_fill.alias, a_fill.form);
	}

	std::string StartWithPicks(RE::TESQuest* a_quest, std::span<const Protocol::RadiantFill> a_fills, std::span<const Protocol::RadiantFill> a_fromPlace)
	{
		if (!a_quest || !Calibrated()) {
			return "this game's aliases can't be read";
		}
		if (!QuestStart::Usable()) {
			return std::string{ NOT_USABLE };
		}
		RadiantRules::Plan plan;
		for (const auto& fill : a_fills) {
			plan.forces.push_back({ fill.alias, static_cast<Kind>(fill.kind), fill.form });
		}
		const auto aliases = AliasesOf(a_quest);
		for (const auto& fill : a_fromPlace) {
			plan.fromPlace.push_back({ fill.alias, fill.form, true });
			const auto             it = std::ranges::find_if(aliases, [&](const GameAlias& a_entry) { return a_entry.rules.id == fill.alias; });
			const std::string_view aliasInFiles = it != aliases.end() ? std::string_view{ it->name } : std::string_view{};  // the quest's own, as the game's files have it
			REX::INFO("RadiantSync: {:08X} '{}': {:08X} isn't loaded here, and the friend's place has it, so the game takes it from there", a_quest->GetFormID(), aliasInFiles, fill.form);
		}
		std::vector<Saved> saved;
		if (!Force(a_quest, plan, saved)) {
			return "one of them couldn't be forced";
		}
		for (const auto& entry : saved) {
			if (const auto ref = AsRef(entry.alias)) {
				ref->conditions = nullptr;
			} else if (const auto loc = AsLoc(entry.alias)) {
				loc->conditions = nullptr;
			}
		}
		const auto result = [&] {
			const auto scope = FromPlace(aliases, plan);  // for the game's start alone
			return QuestStart::Start(a_quest);
		}();
		Restore(saved);
		if (result.started) {
			return {};
		}
		return (result.why.empty() ? std::string{ "the game refused" } : result.why) + (result.noFill ? "; it couldn't fill " + BlameHere(a_quest, plan.forces, plan.fromPlace) : std::string{});
	}

	void SetLocalPlayer(std::uint32_t a_id)
	{
		self = a_id;
	}

	void OnWelcome(std::uint64_t a_session)
	{
		session = a_session;
		book.Bind(a_session);
		if (WorldSync::InWorld()) {
			Adopt();  // otherwise once it is (Frame), or the load to come brings its own
		}
	}

	void OnStart(const Protocol::RadiantStart& a_start)
	{
		if (!Enabled() || a_start.playerId == 0 || a_start.playerId == self || RadiantSync::ShareOf(a_start.quest) != RadiantRules::Share::kShared) {
			return;
		}
		const Run run{ a_start.playerId, a_start.serial };
		// The same run sent again: their save kept it (RadiantRules::ReloadMarks). Taken as it arrives, not as its turn comes
		// (Process waits while another start runs, or the player is paused or in a menu), so the re-send window (OrphanDue)
		// never runs out on a send that came in time.
		reloadMarks.Sent(a_start.quest, run, Clock::now());
		NoteFaction(a_start);  // a cache job's enemy faction, written here while the run is shared (FactionFrame)
		if (waits.Heard(a_start, Clock::now())) {
			return;  // refused here before, and asked again in its time with what this send brings
		}
		// Another run of the quest from the same friend: their older one is over, though its end wasn't heard. In line, it is
		// started no more; one whose start waits for a stop here isn't either (StoppedForThem).
		std::erase_if(pending, [&](const Protocol::RadiantStart& a_older) { return RadiantRules::Replaced(a_older, a_start); });
		if (starting && RadiantRules::Replaced(starting->start, a_start)) {
			starting->over = true;
		}
		// The run sent again while its first send is being started here, or waits its turn: the newer fills are kept (an
		// actor of theirs shared since, to force our copy in once it runs) and its stages join those that came meanwhile.
		if (starting && starting->run == run && starting->quest == a_start.quest) {
			Protocol::RadiantStart kept{ a_start.playerId, a_start.quest, a_start.serial, {}, std::move(starting->stages) };
			RadiantRules::Supersedes(kept, a_start);
			starting->stages = std::move(kept.stages);
			starting->newerFills = std::move(kept.fills);
			starting->start.intro |= kept.intro;  // how the job was given, set there since the first send (FinishStart sets it here)
			if (a_start.enemyFaction != 0) {
				starting->start.enemyFaction = a_start.enemyFaction;
			}
			return;
		}
		for (auto& waiting : pending) {
			if (RadiantRules::Supersedes(waiting, a_start)) {
				return;
			}
		}
		if (pending.size() >= MAX_PENDING) {
			const auto first = std::move(pending.front());
			pending.pop_front();
			Failed(first, RadiantWaits::Cause::kLater, "too many friends' jobs wait their turn");
		}
		pending.push_back(a_start);
	}

	void OnStage(const Protocol::RadiantStage& a_stage)
	{
		if (!Enabled() || RadiantSync::ShareOf(a_stage.quest) != RadiantRules::Share::kShared) {
			return;
		}
		const Run run{ a_stage.origin, a_stage.serial };
		if (a_stage.stage == RUN_OVER) {
			// Its owner's run ended: not started here any more. A run shared here ends by its own stages, as before.
			if (a_stage.playerId != run.origin) {
				return;
			}
			const bool waited = waits.Drop(a_stage.quest, run);
			victims.Forget(a_stage.quest, run);
			const bool queued = std::erase_if(pending, [&](const Protocol::RadiantStart& a_start) { return a_start.quest == a_stage.quest && Run{ a_start.playerId, a_start.serial } == run; }) != 0;
			if (starting && starting->run == run && starting->quest == a_stage.quest) {
				starting->over = true;
			}
			if (waited || queued) {
				REX::INFO("RadiantSync: player {}'s run {} of {:08X} is over before it could be started here", run.origin, run.serial, a_stage.quest);
			}
			return;
		}
		if (waits.Stage(a_stage.quest, run, a_stage.stage)) {
			return;
		}
		if (starting && starting->run == run && starting->quest == a_stage.quest) {
			starting->stages.push_back(a_stage.stage);
			return;
		}
		for (auto& start : pending) {
			if (start.quest == a_stage.quest && start.playerId == run.origin && start.serial == run.serial) {
				start.stages.push_back(a_stage.stage);
				return;
			}
		}
		Take(a_stage.quest, run, { a_stage.stage }, a_stage.playerId, true);
	}

	void OnPlayerJoined()
	{
		waits.Joined(Clock::now());
		if (!Enabled() || self == 0) {
			return;
		}
		Resend();
	}

	namespace
	{
		// A friend left, or loaded a save: their copies here go with them, so their runs with actors made at runtime are
		// followed no more (the runs stay shared: their send of the same run when they are back, or from a save inside it,
		// is followed again, Answer::kTake). A quest of theirs left hollow here is run again as our own after a while
		// (SweepHollow). The word of a load can come after their send of a run from that load (RadiantRules::RELOAD_GRACE:
		// the server holds the word of a second load within two seconds of the first): such a run is one they still have.
		void OwnerGone(std::uint32_t a_playerId, std::string_view a_what, std::chrono::steady_clock::duration a_grace = {})
		{
			waits.OwnerAway(a_playerId, Clock::now(), a_grace);
			for (const auto id : followed.OwnerGone(a_playerId, Clock::now(), a_grace)) {
				forced.erase(id);
				placeBook.Forget(id);
				++unfollowed;
				REX::INFO("RadiantSync: player {} {}; their run of {:08X} '{}' is followed no more (their actors' copies go with them): run again as this game's own if it is left hollow",
					a_playerId, a_what, id, QuestName(RE::TESForm::GetFormByID<RE::TESQuest>(id)));
			}
		}
	}

	void OnPlayerLeft(std::uint32_t a_playerId)
	{
		OwnerGone(a_playerId, "left");
	}

	void OnPlayerReloaded(std::uint32_t a_playerId)
	{
		if (!Enabled() || self == 0 || a_playerId == self) {
			return;
		}
		OwnerGone(a_playerId, "loaded a save", RadiantRules::RELOAD_GRACE);
		reloadMarks.Reloaded(a_playerId, Clock::now(), RadiantRules::RELOAD_GRACE);  // cleared as they send the run again (RadiantRules::ReloadMarks)
		if (const auto shared = book.Shared(); !shared.empty()) {
			REX::INFO("RadiantSync: player {} loaded a save; our runs going and the stages done here of the {} run(s) shared are sent again", a_playerId, shared.size());
		}
		Resend();
	}

	bool Shares(std::uint32_t a_quest)
	{
		return Enabled() && book.Shares(a_quest);
	}

	bool HeldAttackAt(std::uint32_t a_workshop)
	{
		if (a_workshop == 0) {
			return false;
		}
		return std::ranges::any_of(attacksHeld, [&](std::uint32_t a_quest) {
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_quest);
			if (!quest || (quest->data.flags & QUEST_RUNNING) == 0) {
				return false;
			}
			const auto workshop = quest->GetAliasedRef(RadiantRules::ATTACK_WORKSHOP_ALIAS).get();
			return workshop && workshop->GetFormID() == a_workshop;
		});
	}

	bool FollowsActors(std::uint32_t a_quest)
	{
		return Enabled() && followed.Follows(a_quest) && book.Shares(a_quest);
	}

	bool SharesActors(std::uint32_t a_quest)
	{
		// Only once the job is given (an objective shown: QuestSync::PlayerStarted). Appropriation's defenders stand at
		// the site from the moment the player joins the Institute, long before the giver hands the job out; the squire,
		// the scribe and the synth are disabled until their take anyway.
		return Enabled() && Spawned(a_quest) && !followed.Follows(a_quest) && book.Shares(a_quest) && OursRun(a_quest) &&
		       QuestSync::PlayerStarted(RE::TESForm::GetFormByID<RE::TESQuest>(a_quest));
	}

	bool FollowsSpawn(std::uint32_t a_spawn)
	{
		if (!Enabled() || a_spawn == 0 || a_spawn == Protocol::RADIANT_UNSHARED_REF) {
			return false;
		}
		for (const auto& [id, entry] : followed.Entries()) {
			if (book.Shares(id) && std::ranges::any_of(entry.fills, [&](const Protocol::RadiantFill& a_fill) { return a_fill.kind == 0 && a_fill.form == a_spawn; })) {
				return true;
			}
		}
		return false;
	}

	bool PlacesByScript(std::uint32_t a_quest)
	{
		const auto entry = EntryOf(a_quest);
		return entry && entry->spawned && entry->placed;
	}

	bool ForceAliasRefNow(RE::TESQuest* a_quest, std::uint32_t a_alias, std::uint32_t a_local)
	{
		return ForceAliasRefEngine(a_quest, a_alias, a_local);
	}

	bool ForceAliasRef(RE::TESQuest* a_quest, std::uint32_t a_alias, std::uint32_t a_local)
	{
		if (!a_quest) {
			return false;
		}
		RE::BGSRefAlias* alias = nullptr;
		for (const auto entry : a_quest->aliases) {
			if (const auto ref = entry && entry->aliasID == a_alias ? AsRef(entry) : nullptr) {
				alias = ref;
				break;
			}
		}
		const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_local);
		if (!alias || !ref || ref->IsDeleted()) {
			return false;
		}
		// A copy, made at runtime, may have no script object yet (as a stand-in: Puppets); an alias no script is attached to
		// has one made as Quest.GetAlias would.
		const auto aliasObject = Papyrus::BoundObject(alias, "ReferenceAlias", true);
		const auto target = Papyrus::BoundObject(ref, "ObjectReference", true);
		const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> done{ new ForceDone() };
		return aliasObject && target && Papyrus::CallOn(aliasObject, "ForceRefTo", [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
			a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 1 };
			a_out[0] = target;
		}, done);
	}

	RefillCount RefillAliases(RE::TESQuest* a_quest, std::span<const Protocol::RadiantFill> a_fills, std::vector<Encounters::AliasForce>& a_forced, std::string_view a_who,
		Clock::time_point a_now)
	{
		RefillCount count;
		if (!a_quest) {
			return count;
		}
		const auto here = [&](std::uint32_t a_alias) {
			const auto ref = a_quest->GetAliasedRef(a_alias).get();
			return ref && !ref->IsDeleted() ? ref->GetFormID() : 0u;
		};
		for (const auto& [alias, tries] : Encounters::ReadBack(a_forced, here)) {
			if (tries > 1 && refillsHeld++ < LOGGED) {
				REX::INFO("{}: alias {} holds our copy {:08X} after {} asks", a_who, alias, here(alias), tries);
			}
		}
		// The engine takes no force while the quest stops or starts, or while its start's promotion of its references is
		// pending (Encounters::ForceOpen, the console's own test): every ask waits for a later poll then, uncounted.
		const bool open = Encounters::ForceOpen(a_quest->data.flags, a_quest->promoteTask.get() != nullptr);
		for (const auto& refill : Encounters::RefillsOf(a_fills, a_forced, [](std::uint32_t a_spawn) { return Spawns::CopyFor(a_spawn).local; }, here, a_now)) {
			// Raw: a deleted reference the alias still holds (here() reads 0 for it), named in the log.
			const auto raw = a_quest->GetAliasedRef(refill.alias).get();
			const auto rawId = raw ? raw->GetFormID() : 0u;
			if (refill.why == Encounters::RefillWhy::kGiveUp) {
				Encounters::GiveUp(a_forced, refill.alias);
				if (refillsGivenUp++ < LOGGED) {
					REX::WARN("{}: alias {} still holds {:08X}{}, not our copy {:08X}, after {} asks ({}; the script VM ran {} force call(s) and cancelled {} so far, the engine's force "
							  "made {}): given up on until another copy is placed; {}",
						a_who, refill.alias, rawId, raw && raw->IsDeleted() ? " (deleted)" : "", refill.copy, Encounters::MAX_FORCE_TRIES, Encounters::WhyText(refill.why),
						forceCallsRan.load(), forceCallsCancelled.load(), forceDirect, AliasState(a_quest, refill.alias, refill.copy));
				}
				continue;
			}
			if (!open) {
				++forceWaits;
				if (forceWaitsLogged++ < LOGGED) {
					REX::INFO("{}: alias {} waits to be forced onto our copy {:08X} ({}): the engine takes no force now (quest flags {:04X}, its references' promotion {})", a_who,
						refill.alias, refill.copy, Encounters::WhyText(refill.why), a_quest->data.flags, a_quest->promoteTask.get() ? "pending" : "done");
				}
				continue;
			}
			if (raw && !raw->IsDeleted() && Protocol::IsSpawnRef(rawId) && Spawns::CopyIdOf(rawId) == 0) {
				Spawns::RemoveFollowedActor(rawId, a_quest->GetFormID());  // only one the quest's own start made
			}
			// A first ask goes to the script VM; one made again because the alias didn't hold the copy, to the engine's own
			// force (Encounters::ForceWayOf), which is done when it returns.
			const bool engine = Encounters::ForceWayOf(refill.why) == Encounters::ForceWay::kEngine && ForceIntoAliasAsRead();
			const bool ok = engine ? ForceAliasRefEngine(a_quest, refill.alias, refill.copy) : ForceAliasRef(a_quest, refill.alias, refill.copy);
			Encounters::NoteForced(a_forced, refill.alias, refill.copy, ok, a_now);
			if (!ok) {
				++count.failed;
				// The last of the asks not taken gives the copy up (NoteForced): counted with the rest given up on.
				const auto force = std::ranges::find(a_forced, refill.alias, &Encounters::AliasForce::alias);
				const bool gaveUp = force != a_forced.end() && force->state == Encounters::ForceState::kGivenUp;
				refillsGivenUp += gaveUp ? 1 : 0;
				if (refillsNotTaken++ < LOGGED) {
					REX::WARN("{}: alias {} could not be forced onto our copy {:08X} ({})", a_who, refill.alias, refill.copy,
						gaveUp ? std::format("{} asks not taken: given up on until another copy is placed", Encounters::MAX_FORCE_TRIES) :
								 std::format("asked again next poll, {} asks in all", Encounters::MAX_FORCE_TRIES));
				}
				continue;
			}
			++count.asked;
			if (refill.why == Encounters::RefillWhy::kNew) {
				if (refillsNew++ < LOGGED) {
					REX::INFO("{}: alias {} forced onto our copy {:08X} of their actor", a_who, refill.alias, refill.copy);
				}
			} else if (refillsRetried++ < LOGGED) {
				// The engine's force is done as it returns: what the alias holds right after it says whether it took.
				const auto after = engine ? a_quest->GetAliasedRef(refill.alias).get() : nullptr;
				REX::WARN("{}: alias {} forced again onto our copy {:08X}{}: it held {:08X}{} ({}; the script VM ran {} force call(s) and cancelled {} so far){}; {}", a_who, refill.alias,
					refill.copy, engine ? " by the engine's ForceRefIntoAlias" : " through the script VM", rawId, raw && raw->IsDeleted() ? " (deleted)" : "",
					Encounters::WhyText(refill.why), forceCallsRan.load(), forceCallsCancelled.load(),
					engine ? std::format(", and holds {:08X} right after", after ? after->GetFormID() : 0u) : std::string{}, AliasState(a_quest, refill.alias, refill.copy));
			}
		}
		return count;
	}

	void OnDone(const RE::TESQuest* a_quest, std::span<const std::uint16_t> a_stages)
	{
		const auto id = a_quest->GetFormID();
		if (!Shares(id)) {
			return;
		}
		// Ours that gave way to a friend's run and follows it reports as a friend's game: none of the owner's stages (a cache
		// job's clean-up 255 among them, which would end the owner's job).
		const bool owner = RadiantRules::ReportsAsOwner(OursRun(id), FollowsRun(id));
		for (const auto stage : a_stages) {
			if (!ReportsOf(id, stage, owner)) {
				continue;  // the owner's to report (an escort sent home as its owner gets back: RadiantRules::OWNER_STAGES)
			}
			if (!RadiantRules::ReportsStage(owner, OwnersStage(id, stage))) {
				// The run's owner's (StageRules kEach): held here, or done by this game's play before it was followed (ours too,
				// where our run gave way to theirs and follows it).
				continue;
			}
			for (const auto& run : book.Report(id, stage)) {
				outgoing.push_back(Protocol::Encode(Protocol::RadiantStage{ 0, id, run.origin, run.serial, stage }, Protocol::MessageType::kReportRadiantStage));
				++sent;
			}
		}
	}

	void Frame(bool a_inSession, bool a_hosting)
	{
		inSession = a_inSession;
		hosting = a_hosting;
		const auto now = Clock::now();  // QuestSync polls twice a second
		if (!WorldSync::InWorld()) {
			return;
		}
		RestartFrame();
		TriggerStopFrame(now, a_inSession && Spawns::StopsBooked());
		ShutdownFrame(now, a_inSession && Spawns::StopsBooked());
		OrphanFrame(now);
		HeldFrame(now);
		FactionFrame(now);
		if (held && a_inSession && self != 0 && Enabled() &&
			std::ranges::any_of(held->shared, [](const RadiantRules::Saved::Quest& q) { return q.session == session && !AwaitsPlan(q.quest); })) {
			Adopt();  // welcomed before the world was loaded
		}
		// A run held for its session (out of it, or in another) whose quest stops here (or runs for another run) is over
		// here, as in one (Book::Ended): finished in its session, so a friend still on it never starts it here again when the
		// player is back.
		if (held) {
			RadiantRules::Saved over{ held->session, {}, {} };
			std::erase_if(held->shared, [&](const RadiantRules::Saved::Quest& a_quest) {
				const auto here = QuestHereOf(a_quest.quest);
				if ((here && RadiantRules::TargetsOf(here->fills) == a_quest.targets) || AwaitsPlan(a_quest.quest)) {
					return false;
				}
				over.shared.push_back(a_quest);
				return true;
			});
			if (!over.shared.empty()) {
				book.Restore(over, QuestHereOf, false, now);
				REX::INFO("RadiantSync: {} run(s) kept for the session are over here; finished", over.shared.size());
			}
			if (held->shared.empty()) {
				held.reset();
			}
		}

		// A friend's run waiting for a run of its quest here to be over (this game's own, stopped for it, or one that had
		// just ended): started once the game has shut that run down, its fills cleared. (A start itself is over within
		// StartHere; the other two cases are for a start left open by anything unforeseen.)
		if (starting) {
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(starting->quest);
			const bool running = quest && (quest->data.flags & QUEST_RUNNING);
			if (starting->stopping) {
				// A stop of ours of a Rogue Robot job at their trigger (or of this quest) is over only once that run has stopped and
				// DLC01PlayerOnRadiant is set back (TriggerStopFrame, above): theirs starts after, its stage 10 after our 1000.
				const auto limit = START_TIMEOUT + (quest && Triggered(starting->quest) ? Clock::duration{ RadiantRules::STOP_LONGEST } : Clock::duration{});
				if (!quest || (!StartWaitsHere(quest, starting->start) && !HoldersStopping(starting->holders))) {
					StoppedForThem();
				} else if (now - starting->since >= limit) {
					const auto stuck = std::move(*starting);
					starting.reset();
					if (stuck.over) {
						Decline(stuck.quest, stuck.run, "it is over, or replaced by a newer one of theirs");
					} else {
						Failed(WholeStart(stuck), RadiantWaits::Cause::kLater,
							StopUnderWay(quest)            ? std::format("the last run of it here didn't come to an end ({})", QuestStartRules::Why(QuestStart::Judge(quest))) :
							HoldersStopping(stuck.holders) ? std::string{ "a job of ours holding its target here didn't come to an end" } :
							                                 std::string{ "a Rogue Robot job of ours at its trigger didn't come to an end" },
							stuck.replaced);
					}
					if (stuck.replaced && !running) {
						if (stuck.uncount) {
							CountOff(stuck.quest);
						}
						RestartOwn(stuck.quest);  // ours was stopped for theirs
					}
				}
			} else if (running) {
				FinishStart(false);
			} else if (now - starting->since >= START_TIMEOUT) {
				FinishStart(true, "it didn't start in time");
			}
		}

		// Runs that ended here: their quest stopped (completed, failed, or handed in). Never started here again. Ended a
		// poll after it is first seen stopped: the stages that stopped it (a reward stage that stops the quest at once) are
		// seen done by QuestSync's poll after this, and still go under the run.
		for (const auto id : book.Quests()) {
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
			if (book.IsStarting(id) || (quest && (quest->data.flags & QUEST_RUNNING))) {
				stopped.erase(id);
				continue;
			}
			if (stopped.insert(id).second) {
				continue;
			}
			stopped.erase(id);
			if (a_inSession) {
				// A friend's game that couldn't start our run yet starts it no more. After the stages that ended it, which are sent by now.
				for (const auto& run : book.RunsOf(id)) {
					if (run.origin == self) {
						outgoing.push_back(Protocol::Encode(Protocol::RadiantStage{ 0, id, run.origin, run.serial, RUN_OVER }, Protocol::MessageType::kReportRadiantStage));
					}
				}
			}
			book.Ended(id, now);
			Unfollow(id);
			reloadMarks.Ended(id);  // the copy's mark goes with it (RadiantRules::ReloadMarks)
			sentFills.erase(id);
			sentFactions.erase(id);
			introSent.Forget(id);
			intros.Forget(id);
			REX::INFO("RadiantSync: {:08X} '{}' stopped here; its shared run is over", id, QuestName(quest));
		}

		if (!Story::InOpening()) {
			SweepHollow(now);  // a hollow job of ours is nobody's, in or out of a session
		}
		HoldAttacks(now);  // the host's attack the only one: ours held back while theirs is shared here, let go after
		ScriptFrame(a_inSession && Enabled());  // what a run started here still has to have in its script, before its stages
		SweepIntros(a_inSession && Enabled());  // Preston's offer set here for a friend's job: cleared as it is taken, or shared no more

		if (!a_inSession || !Enabled() || self == 0 || Story::InOpening()) {
			if (!Enabled()) {
				pending.clear();
				waits.EndSession();
				victims.Clear();
			}
			return;
		}

		// Runs with actors made at runtime: ours sent again as their fills change, and the friends' aliases forced onto our
		// copies of their actors as those are placed.
		ResendChangedFills();
		ResendChangedIntro(now);
		Refill(now);

		// Friends' runs, one at a time, with the game running (a start runs scripts). One refused before, its time come, after the
		// new ones.
		if (!starting && pending.empty() && !Paused()) {
			if (auto again = waits.Due(now)) {
				pending.push_back(std::move(*again));
			}
		}
		if (!starting && !pending.empty() && !Paused()) {
			auto next = std::move(pending.front());
			pending.pop_front();
			if (VictimWaitsHere(next, now)) {
				pending.push_back(std::move(next));  // a death's whose victim lives here yet: the others go first
			} else {
				Process(next);
			}
		}

		// Runs of ours: a shared radiant handed out here (an objective shown, or a death's as soon as it runs:
		// RadiantRules::Handed), not one of a friend's. An attack only if this game hosts (RadiantRules::Begins).
		ResolveRadiants();
		SeeStopped();
		for (std::size_t i = 0; i < RadiantRules::RADIANTS.size(); ++i) {
			const auto  id = radiantQuests[i];  // 0: the add-on is not in this load order
			const auto& entry = RadiantRules::RADIANTS[i];
			if (id == 0 || !RadiantRules::Begins(entry, a_hosting) || book.Shares(id) || book.IsStarting(id)) {
				continue;
			}
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
			if (!quest || !Official::IsOfficialForm(quest) || !(quest->data.flags & QUEST_RUNNING) || !RadiantRules::Handed(entry, QuestSync::PlayerStarted(quest))) {
				continue;
			}
			if (std::ranges::any_of(pending, [&](const Protocol::RadiantStart& a_start) { return a_start.quest == id; })) {
				continue;  // a friend's run of it comes first: it may be this one
			}
			if (RadiantRules::IsTriggered(entry.file, entry.quest)) {
				if (StoppingTriggered(id)) {
					continue;  // given way to a friend's (or hollow): stopped in a moment, never handed out
				}
				// A friend's run of the family at its trigger comes first: ours, not sent, gives way to it (one run per trigger).
				const auto trigger = quest->GetAliasedRef(RadiantRules::TRIGGER_ALIAS).get();
				const auto theirsHere = [&](const Protocol::RadiantStart& a_start) {
					const auto other = RadiantSync::EntryOf(a_start.quest);
					const auto theirs = other && RadiantRules::IsTriggered(other->file, other->quest) ? RadiantRules::TriggerOf(a_start.fills) : 0u;
					const auto local = theirs ? Resolve(Kind::kRef, theirs) : std::nullopt;
					return trigger && local && *local == trigger->GetFormID();
				};
				if (std::ranges::any_of(pending, theirsHere)) {
					continue;
				}
			}
			Begin(quest);
		}
		for (const auto& [id, job] : plannedJobs) {
			if (book.Shares(id) || book.IsStarting(id) || std::ranges::any_of(pending, [&](const Protocol::RadiantStart& a_start) { return a_start.quest == id; })) {
				continue;
			}
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(id);
			if (quest && (quest->data.flags & QUEST_RUNNING) && !quest->promoteTask) {
				Begin(quest);
			}
		}
	}

	void FrameUnsynced()
	{
		scriptsOwed.Clear();  // no run is shared with quest sync off
		if (!WorldSync::InWorld() || (attacksHeld.empty() && !attacksLoaded && settlersOwed.empty() && intros.Empty())) {
			return;
		}
		HoldAttacks(Clock::now());  // nothing is shared with quest sync off (Enabled), so every one held is let go
		SweepIntros(false);         // and what was set here of how a friend's job was given is cleared
	}

	bool ScriptOwed(std::uint32_t a_quest)
	{
		return scriptsOwed.Waits(a_quest);
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void OnSessionEnded()
	{
		AbortStart();
		pending.clear();
		waits.EndSession();
		victims.Clear();
		if (session != 0) {
			// Shared again as they were if the player comes back to this session (Adopt), with any kept from another.
			auto ending = book.Save(session);
			if (held) {
				ending.shared.insert(ending.shared.end(), held->shared.begin(), held->shared.end());
			}
			held = std::move(ending);
		}
		book.EndSession();
		// The quests go on, each player's own: nothing is forced into their aliases any more. A followed one is left hollow
		// (our copies of the owner's actors go with the session) and run again as our own after a while, unless the
		// session comes back first (SweepHollow).
		followed.Clear();
		forced.clear();
		placeBook.Clear();
		sentFills.clear();
		sentFactions.clear();
		stopped.clear();
		introSent.Clear();
		gaveWay.clear();  // followed no more: the holds are let go (HeldFrame)
		scriptsOwed.Clear();
		// What this game set of how friends' jobs were given (intros) is cleared in their scripts by the next poll
		// (SweepIntros: no run is shared any more), for the jobs not taken; back in the session it is set again.
		inSession = false;
	}

	void OnServerChanged()
	{
		AbortStart();
		pending.clear();
		waits.Clear();
		victims.Clear();
		book.Clear();
		followed.Clear();
		forced.clear();
		placeBook.Clear();
		sentFills.clear();
		sentFactions.clear();
		stopped.clear();
		introSent.Clear();  // intros: cleared in the scripts by the next poll, the book knowing no run now (SweepIntros)
		scriptsOwed.Clear();
		gaveWay.clear();
		factions.Clear();
		shutStops.Clear();
		reloadMarks.Clear();
		outgoing.clear();
		session = 0;
	}

	void Rebaseline()
	{
		AbortStart();
		restarts.clear();  // the loaded world has its own runs
		triggerStops.clear();  // ... and its own Rogue Robot jobs: none of the last world's stops is for them
		holds.clear();         // ... and its own stages done: a run followed again holds what isn't done yet (HeldFrame)
		owed.clear();
		fromOwner.clear();
		factions.Clear();
		shutStops.Clear();
		reloadMarks.Clear();  // a friend's run the save shares again is sent again with its faction
		gaveWay.clear();
		repairDue = true;  // the save's held marks of runs no longer followed are let go a moment after the load (RepairHeld)
		repairAt.reset();
		pending.clear();
		waits.EndSession();
		victims.Clear();
		book.Reloaded();
		seenStopped.clear();
		followed.Reset();  // a friend's run the save shares again is followed again when their game sends it (kTake)
		forced.clear();
		placeBook.Clear();
		sentFills.clear();
		sentFactions.clear();
		hollow.Clear();  // counted from the load
		introSent.Clear();
		scriptsOwed.Clear();  // the loaded world's scripts are past their starts, and theirs send their runs again
		attacksHeld.clear();
		settlersHeld.clear();
		settlersOwed.clear();  // the loaded world's held sizes are given back by its let-go (attacksLoaded)
		settlersRaising.clear();
		attacksLoaded = true;  // a held attack the save kept is let go, unless its run is shared here again (HoldAttacks)
		stopped.clear();
		outgoing.clear();
		{
			std::scoped_lock l{ loadLock };
			held = std::exchange(loaded, std::nullopt);  // the loaded world's record (none: it shared no run)
		}
		if (held) {
			book.Remember(*held);  // its runs finished, in whichever session
		}
		intros.Clear();  // the loaded world's scripts hold what its record says this game set, and nothing since
		if (held) {
			intros.Load(held->intros);
		}
		if (self != 0) {
			Adopt();
		}
	}

		// A condition list as `fn(p1,p2)` items (the function's number as SCRIPT_OUTPUT has it, its two parameters as the game holds
		// them, hex), `|` between ones joined by or, `&` by and: for reading why an alias can't be filled.
		static std::string CondText(const RE::TESCondition* a_condition)
		{
			std::string out;
			if (!a_condition) {
				return "none";
			}
			int count = 0;
			for (auto item = a_condition->head; item && count < 12; item = item->next, ++count) {
				out += std::format("{}{}({:X},{:X})", count ? (item->data.compareOr ? "|" : "&") : "", static_cast<int>(item->data.functionData.function.underlying()),
					reinterpret_cast<std::uintptr_t>(item->data.functionData.param[0]), reinterpret_cast<std::uintptr_t>(item->data.functionData.param[1]));
			}
			return out.empty() ? "none" : out;
		}

	std::string DumpAliases(const RE::TESQuest* a_constQuest)
	{
		if (!a_constQuest) {
			return "no such quest";
		}
		const auto  quest = const_cast<RE::TESQuest*>(a_constQuest);
		std::string out = std::format("{:08X} '{}' flags={:04X} stage={} aliases={} share={}", quest->GetFormID(), QuestName(quest), quest->data.flags, quest->currentStage,
			quest->aliases.size(), static_cast<int>(RadiantSync::ShareOf(quest)));
		Calibrate();
		out += " | calibration: " + calibration.summary;
		for (const auto alias : quest->aliases) {
			if (!alias) {
				continue;
			}
			const char* name = alias->aliasName.c_str();
			out += std::format(" | {} {} {} flags={:06X} fillType={}", TypeOf(alias), alias->aliasID, name ? name : "", Flags(alias), alias->fillType);
			if (const auto ref = AsRef(alias)) {
				out += std::format(" data={:X},{:X},{:X} cond={} fill={} here={:08X}", ref->fillData.data[0], ref->fillData.data[1], ref->fillData.data[2],
					CondText(ref->conditions), static_cast<int>(RadiantRules::RefFill(ref->fillType, Flags(ref))), Here(quest, Kind::kRef, alias->aliasID));
			} else if (const auto loc = AsLoc(alias)) {
				out += std::format(" forced={:08X} fromAlias={:X} fromEvent={:X} eventData={:X} external={:08X}/{:X} closestTo={:X} cond={} fill={} here={:08X}",
					loc->forcedLoc ? loc->forcedLoc->GetFormID() : 0, loc->forcedFromAlias, loc->forcedFromEvent, loc->forcedEventData,
					loc->externalQuest ? loc->externalQuest->GetFormID() : 0, loc->externalAlias, loc->closestToAlias, CondText(loc->conditions),
					static_cast<int>(LocFillOf(loc)), Here(quest, Kind::kLoc, alias->aliasID));
			}
		}
		return out;
	}

	std::string Describe()
	{
		return std::format("radiants: runs={} begun={} joined={} declined={} sent={} taken={} pending={} waiting={} restarted={} restored={} finished={} followedActors={} unfollowed={} refilled={} refillsFailed={} refillsRetried={} refillsHeld={} refillsGivenUp={} forceCalls={}/{} forceDirect={} forceWaits={} resentFills={} hollowRestarted={} attacksHeld={} attackHolds={} attacksLet={} attacksResumed={} attackTimersCancelled={} settlersHeld={} settlersRaised={} settlersLet={} settlersOwed={} startsOwnedSet={} placesAsked={} placesAligned={} placesWaiting={} placesGivenUp={} placeActorsMoved={}{}",
			book.Size(), begun, joined, declined, sent, taken, pending.size(), waits.Size(), restarted, restored, book.Finished(), followed.Size(), unfollowed, refilled, refillsFailed, refillsRetried,
			refillsHeld, refillsGivenUp, forceCallsRan.load(), forceCallsCancelled.load(), forceDirect, forceWaits, resentFills,
			hollowRestarted, attacksHeld.size(), attackHolds, attacksLet, attacksResumed, attackTimersCancelled, settlersHeld.size(), settlersRaised, settlersLet, settlersOwed.size(), ownedSet, placesAsked, placesAligned, placesWaiting, placesGivenUp, placeActorsMoved, starting ? " starting" : "") +
		       std::format(" introsWatched={} introsResent={} introsSet={} introsKept={} introsCleared={} introsReleased={} scriptsOwed={} scriptsLate={}; ", introSent.Size(), introsResent, introsSet,
				   intros.Size(), introsCleared, introsReleased, scriptsOwed.Quests().size(), scriptsLate) +
		       std::format("triggerYields={} triggerKept={} triggerStops={} triggerStopped={} triggerRearms={} triggerSwept={} onRadiantCleared={} ownersHeld={} ownersHeldNow={} "
						   "ownersSet={} ownersOwed={} ownersReleased={} ownersLate={} ownersAdopted={} ownersRepaired={} triggerRebooked={} triggerStoppedDirect={} triggerGivenUp={} triggerRearmedDirect={} holdersStopped={}; ",
				   triggerYields, triggerKept, triggerStops.size(), triggerStopped, triggerRearms, triggerSwept, onRadiantCleared, stagesHeld, holds.size(), heldSet, owed.size(),
				   heldReleased, heldLate, heldAdopted, heldRepaired, triggerRebooked, triggerStoppedDirect, triggerGivenUp, triggerRearmedDirect, holdersStopped) +
		       std::format("factionsWritten={} factionStagesHeld={} factionStagesLate={} factionsRefused={} factionsMisread={} factionHolds={}; ", factionsWritten, factionStagesHeld,
				   factionStagesLate, factionsRefused, factionsMisread, factions.HoldCount()) + std::format("shutStopped={} shutStoppedDirect={} supersededStopped={} orphansStopped={} orphanRerollsDeclined={}; ", shutStopped, shutStoppedDirect, supersededStopped, orphansStopped, orphanRerollsDeclined) +
		       QuestStart::Describe();
	}

	std::vector<std::uint8_t> SaveRecord()
	{
		// The runs finished here, by session; the runs shared, each with its session: the book's, and those held (a load's
		// record not taken in yet, the ones kept at the session's end, or another session's still running here).
		auto out = book.Save(session);
		if (held) {
			for (const auto& quest : held->shared) {
				if (out.shared.size() < RadiantRules::MAX_SAVED_QUESTS) {
					out.shared.push_back(quest);
				}
			}
		}
		out.intros = intros.Save();  // what this game set of how friends' jobs were given: cleared by the world this save is loaded in
		return out.shared.empty() && out.finished.empty() && out.intros.empty() ? std::vector<std::uint8_t>{} : RadiantRules::Encode(out);
	}

	void LoadRecord(std::span<const std::uint8_t> a_bytes, const SavedIds::ToOurs& a_toOurs)
	{
		auto saved = RadiantRules::Decode(a_bytes);
		if (!saved) {
			REX::WARN("RadiantSync: ignoring an unreadable record of radiant runs");
		} else if (const auto gone = RadiantRules::ToOurs(*saved, a_toOurs); gone != 0) {
			REX::INFO("RadiantSync: {} quests of the save's record are of a mod that is gone; left out", gone);
		}
		std::scoped_lock l{ loadLock };
		loaded = std::move(saved);
	}

	void RevertRecord()
	{
		std::scoped_lock l{ loadLock };
		loaded.reset();
	}

	std::vector<Protocol::RadiantFill> FillsHere(RE::TESQuest* a_quest)
	{
		return a_quest ? FillsOf(a_quest) : std::vector<Protocol::RadiantFill>{};
	}
}
