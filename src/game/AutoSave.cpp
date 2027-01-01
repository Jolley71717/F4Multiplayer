#include "game/AutoSave.h"

#include "game/AutoSaveRules.h"
#include "game/DownRules.h"
#include "game/Downed.h"
#include "game/Hud.h"
#include "game/HookChain.h"
#include "game/OpenMenus.h"
#include "game/PassengerSeat.h"
#include "Text.h"

#include <ShlObj.h>
#undef ERROR  // wingdi.h's, which REX::ERROR is

#include <array>
#include <atomic>
#include <cstring>

namespace AutoSave
{
	namespace
	{
		using Clock = AutoSaveRules::Clock;
		using Why = AutoSaveRules::Why;

		// The load's message comes on its own thread; the rest on the main thread.
		std::mutex                       lock;
		AutoSaveRules::Book              book;
		AutoSaveRules::SaveHold          hold;  // no save while down but the rule's autosave (AutoSaveRules::SaveGate)
		std::optional<Clock::time_point> saveBegan;  // OnPreSave, for how long the save took

		// The setting in a_collection (the Prefs ini's or the game's ini's), by its name in whatever section it is in.
		// a_seen, for the log when it is not there: how many settings the collection holds and which have "save" in their key.
		RE::Setting* FindIniSetting(RE::INISettingCollection* a_collection, std::string& a_seen)
		{
			if (!a_collection) {
				a_seen += " (no collection)";
				return nullptr;
			}
			std::vector<std::string_view> keys;
			std::vector<RE::Setting*>     settings;
			std::string                   saves;
			for (auto* setting : a_collection->settings) {
				if (setting) {
					keys.push_back(setting->GetKey());
					settings.push_back(setting);
					auto lower = std::string{ setting->GetKey() };
					std::ranges::transform(lower, lower.begin(), [](unsigned char a_c) { return static_cast<char>(std::tolower(a_c)); });
					if (lower.contains("save")) {
						saves += std::format(" {}", setting->GetKey());
					}
				}
			}
			a_seen += std::format(" {} settings, with save in the key:{}", keys.size(), saves.empty() ? " none" : saves);
			const auto at = AutoSaveRules::FindSetting(keys, AutoSaveRules::TRAVEL_SETTING, AutoSaveRules::TRAVEL_SECTION);
			return at ? settings[*at] : nullptr;
		}

		// The player's Prefs ini: the path the game's collection says it reads (when that file is there), else
		// Documents/My Games/<the game's save folder>/<its file name>.
		std::filesystem::path PrefsIni()
		{
			std::string name = "Fallout4Prefs.ini";
			if (const auto prefs = RE::INIPrefSettingCollection::GetSingleton()) {
				const std::string_view given{ prefs->settingFile, strnlen(prefs->settingFile, sizeof(prefs->settingFile)) };
				const std::filesystem::path path{ given };
				std::error_code             ec;
				if (!given.empty() && path.has_filename() && path.extension() == ".ini") {
					if (std::filesystem::is_regular_file(path, ec)) {
						return path;
					}
					name = path.filename().string();
				}
			}
			PWSTR docs = nullptr;
			if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs))) {
				return {};
			}
			std::filesystem::path folder{ docs };
			CoTaskMemFree(docs);
			const auto save = F4SE::GetSaveFolderName();
			return folder / "My Games" / (save.empty() ? "Fallout4"sv : save) / name;
		}

		// "[MAIN] bSaveOnTravel" in the player's Prefs ini file; nullopt when the file or the key cannot be read.
		std::optional<bool> TravelFromPrefsFile(std::string& a_why)
		{
			// On the game thread at a teleport: a read that fails or throws is "not read", never an exception into the frame.
			try {
				const auto    path = PrefsIni();
				std::ifstream file{ path, std::ios::binary };
				if (path.empty() || !file) {
					a_why = path.empty() ? "no Documents folder" : std::format("{} could not be opened", path.filename().string());
					return std::nullopt;
				}
				// A Prefs ini is a few kilobytes; the cap keeps a wrong file (a setting file named as something large) from
				// stalling the frame.
				constexpr std::size_t MAX_BYTES = 1 << 20;
				std::string           text(MAX_BYTES, '\0');
				file.read(text.data(), static_cast<std::streamsize>(text.size()));
				text.resize(static_cast<std::size_t>((std::max)(file.gcount(), std::streamsize{ 0 })));
				const auto value = AutoSaveRules::IniBool(text, AutoSaveRules::TRAVEL_SECTION, AutoSaveRules::TRAVEL_SETTING);
				if (!value) {
					a_why = std::format("{} has no [{}] {} as a yes or no", path.filename().string(), AutoSaveRules::TRAVEL_SECTION, AutoSaveRules::TRAVEL_SETTING);
				}
				return value;
			} catch (...) {
				a_why = "reading Fallout4Prefs.ini threw";
				return std::nullopt;
			}
		}

		// The game's own setting for it, if its collections hold it: the Prefs collection does, under the bare name
		// "bSaveOnTravel" with no section. When they do not, the log says what they did hold (once).
		std::optional<bool> TravelFromGame()
		{
			static const auto found = [] {
				std::string seen = "Save: looking for the game's bSaveOnTravel; Prefs collection:";
				const auto  inPrefs = FindIniSetting(RE::INIPrefSettingCollection::GetSingleton(), seen);
				RE::Setting* setting = inPrefs;
				if (!setting) {
					seen += "; ini collection:";
					setting = FindIniSetting(RE::INISettingCollection::GetSingleton(), seen);
				}
				if (!setting || setting->GetType() != RE::Setting::SETTING_TYPE::kBinary) {
					REX::INFO("{}; {}", seen, setting ? "it is not a yes or no" : "not in either");
					return static_cast<RE::Setting*>(nullptr);
				}
				REX::INFO("Save: the game's travel autosave setting is {} ({}, in {})", setting->GetBinary() ? "on" : "off", setting->GetKey(),
					inPrefs ? "its Prefs ini" : "its ini");
				return setting;
			}();
			return found ? std::optional<bool>{ found->GetBinary() } : std::nullopt;
		}

		// The player's own setting for travel autosaves (Settings > Gameplay), read at each teleport (cheap, and a change in
		// the Settings screen is followed): from the game's collections when they hold it, else from the Prefs ini file,
		// where Fallout 4 keeps it as "[MAIN] bSaveOnTravel"; in neither, the game's default (on). The log says which.
		bool SaveOnTravel()
		{
			const auto game = TravelFromGame();
			std::string why;
			const auto file = game ? std::nullopt : TravelFromPrefsFile(why);
			const auto travel = AutoSaveRules::ResolveTravel(game, file);
			if (travel.source == AutoSaveRules::Source::kDefault) {
				REX::WARN("Save: the travel autosave setting could not be read ({}); taking the game's default (on)", why);
			} else {
				REX::INFO("Save: the game's travel autosave setting is {}, from {}", travel.on ? "on" : "off", AutoSaveRules::SourceName(travel.source));
			}
			return travel.on;
		}

		// Dead or dying. Not down: the game's IsDead answers true for a player down too (DownRules::Dead).
		bool Dead()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && DownRules::Dead(static_cast<std::int32_t>(static_cast<RE::ActorState&>(*player).lifeState), player->IsDead(false));
		}

		// What Dead reads of the player, for the log: the engine can count a player dead still after a console resurrect
		// (the rig's far F7 checks: no landing autosave twice in four), and these lines tell that from the engine's own refusal.
		std::string LifeFacts()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return "no player";
			}
			return std::format("lifeState {}, IsDead {}", static_cast<std::int32_t>(static_cast<RE::ActorState&>(*player).lifeState), player->IsDead(false));
		}

		bool Survival()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && player->GetDifficultyLevel() >= RE::DifficultyLevel::kSurvival;
		}

		std::string_view Reason(Why a_why)
		{
			return a_why == Why::kDown ? "on going down" : "after the teleport";
		}

		// Asks the game for an autosave, as a load door or a bed would: the engine names it (its Autosave rotation) and
		// makes it at its next chance, through the same kPreSaveGame work as any save.
		void Ask(Why a_why, const AutoSaveRules::Facts& a_facts)
		{
			const auto manager = RE::BGSSaveLoadManager::GetSingleton();
			if (!manager) {
				return;
			}
			const auto now = Clock::now();
			std::unique_lock l{ lock };
			const auto asked = book.Ask(a_why, a_facts, now);
			const auto since = book.SinceSave(now);
			if (asked == AutoSaveRules::Asked::kYes && a_why == Why::kDown) {
				hold.Grant();  // the one save the gate lets through while down
			}
			l.unlock();
			switch (asked) {
			case AutoSaveRules::Asked::kYes:
				REX::INFO("Save: asking the game for an autosave {}", Reason(a_why));
				manager->QueueSaveLoadTask(RE::BGSSaveLoadManager::QUEUED_TASK::kAutoSave);
				break;
			case AutoSaveRules::Asked::kTooSoon:
				REX::INFO("Save: no autosave {}: the last save began {} s ago", Reason(a_why),
					since ? std::chrono::duration_cast<std::chrono::seconds>(*since).count() : 0);
				break;
			case AutoSaveRules::Asked::kNotWanted:
				if (a_why == Why::kTeleport) {
					REX::INFO("Save: no autosave after the teleport ({})", a_facts.survival ? "Survival" :
						a_facts.dead                                                            ? "the player is dead" :
						a_facts.down                                                            ? "the player is down" :
						                                                                          "the game's travel autosave setting is off");
				}
				break;
			case AutoSaveRules::Asked::kWaiting:
				break;
			}
		}

		// Takes an autosave the engine still holds off its queue before it begins; a_because, for the log. The engine makes
		// one at its next chance, which may come late (in a fight, say): one asked for after a teleport could then come with
		// the player down, and any could come after they died, and the death's load would take that save for the newest.
		// Whoever asked for it (the engine's own too): no autosave is wanted of a player going down, dying or dead.
		bool TakeBack(std::string_view a_because, bool a_log = true)
		{
			std::unique_lock l{ lock };
			const auto       ours = book.Withdraw();
			hold.Revoke();  // the rule's autosave, taken back, may not come through the gate later either
			l.unlock();
			const auto manager = RE::BGSSaveLoadManager::GetSingleton();
			if (!manager) {
				return false;
			}
			constexpr auto AUTOSAVE = static_cast<std::uint32_t>(std::to_underlying(RE::BGSSaveLoadManager::QUEUED_TASK::kAutoSave));
			const auto     held = std::atomic_ref<std::uint32_t>{ manager->queuedTasks }.fetch_and(~AUTOSAVE) & AUTOSAVE;
			if (held != 0 && a_log) {
				REX::INFO("Save: the autosave the game held{} is taken back: {}", ours != Why::kNone ? std::format(" (asked for {})", Reason(ours)) : std::string{},
					a_because);
			}
			return held != 0;
		}

		bool tookBackDead = false;  // Frame told of an autosave taken back in this death already
		// Every take-back of a death is told, at most one line a DEAD_TELL_EVERY: those between are counted in the next line.
		constexpr auto    DEAD_TELL_EVERY = std::chrono::seconds(5);
		Clock::time_point deadToldAt{};
		std::uint32_t     deadUntold = 0;

		// The engine's queued save and load tasks (BGSSaveLoadManager::queuedTasks, the autosave's bit among them), for the log.
		std::uint32_t QueuedTasks()
		{
			const auto manager = RE::BGSSaveLoadManager::GetSingleton();
			return manager ? std::atomic_ref<std::uint32_t>{ manager->queuedTasks }.load() : 0;
		}

		// ---- the save gate: no save while down (AutoSaveRules::SaveGate says where and why) ----

		using SaveKind = AutoSaveRules::SaveKind;

		// 1.11.240, by Address Library ID.
		constexpr REL::ID     SAVE_GAME{ 2228036 };          // BGSSaveLoadManager::SaveGame (+BF9330): writes every save
		constexpr REL::ID     SAVING_ALLOWED{ 2228045 };     // BGSSaveLoadManager::IsSavingAllowed (+BFB3A0)
		constexpr REL::ID     SAVE_TASKS{ 2228083 };         // the save manager's update of its queued tasks (+BFED40)
		constexpr REL::ID     QUICKSAVE_NOW{ 2228041 };      // the manager's quicksave made at once, not queued (+BFAFD0)
		constexpr REL::ID     AUTOSAVE_NOW{ 2228043 };       // the manager's autosave made at once, not queued (+BFB1F0)
		constexpr REL::ID     FIXED_ASSIGN{ 2268674 };       // BSFixedString's assignment (+167C470)
		constexpr std::size_t SAVE_GAME_ASKS = 0x25;         // SaveGame's call of IsSavingAllowed, its first act (+BF9355)
		constexpr std::size_t AUTOSAVE_COMMIT = 0x154;       // the update's SaveGame call for task 0x200, the autosave (+BFEE94)
		constexpr std::size_t QUICKSAVE_COMMIT = 0x219;      // for task 0x400, the quicksave (+BFEF59)
		constexpr std::size_t SAVE_AND_QUIT = 0x2B3;         // for task 0x4000, save and quit (+BFEFF3)
		constexpr std::size_t SAVE_AND_QUIT_DESKTOP = 0x335; // for task 0x10000, save and quit to the desktop (+BFF075)
		constexpr std::size_t EXIT_NAME = 0x2D3;             // save and quit's record of its name as the last exit save (+BFF013)
		constexpr std::size_t EXIT_NAME_DESKTOP = 0x355;     // and save and quit to the desktop's (+BFF095)
		constexpr std::size_t QUICKSAVE_NOW_SAVES = 0x5E;    // QUICKSAVE_NOW's SaveGame call (+BFB02E)
		constexpr std::size_t AUTOSAVE_NOW_SAVES = 0xE4;     // AUTOSAVE_NOW's SaveGame call (+BFB2D4)
		constexpr std::size_t CALL_STUB = 14;                // what a write_call<5> takes of the trampoline
		// The gate, one a kind of save (both quicksaves share one, both autosaves one, both exit saves one), and the exit name.
		constexpr std::size_t STUBS = 5;

		// SaveGame(manager, name or null, device -1, 0, forced): the five arguments as its callers pass them, kept as they come.
		using SaveGameFn = bool (*)(RE::BGSSaveLoadManager*, const char*, std::int32_t, std::uint32_t, bool);
		using AllowedFn = bool (*)(RE::BGSSaveLoadManager*);
		using AssignFn = RE::BSFixedString* (*)(RE::BSFixedString*, const RE::BSFixedString*);
		SaveGameFn        originalSaveGame = nullptr;
		AllowedFn         originalAllowed = nullptr;
		AssignFn          originalAssign = nullptr;
		std::atomic<bool> gateOn{ false };
		// The save SaveGame is making on this thread, by its caller (SaveAs); kOther from anywhere else.
		thread_local SaveKind saving = SaveKind::kOther;
		// The exit save SaveGame just made nothing of, for the update's record of its name next (KeepExitName).
		thread_local bool exitUnwritten = false;

		// In place of SaveGame where a save of kind K is made: SaveGame itself, told which save it is.
		template <SaveKind K>
		bool SaveAs(RE::BGSSaveLoadManager* a_manager, const char* a_name, std::int32_t a_device, std::uint32_t a_flags, bool a_forced)
		{
			const auto was = std::exchange(saving, K);
			const bool made = originalSaveGame(a_manager, a_name, a_device, a_flags, a_forced);
			saving = was;
			if constexpr (K == SaveKind::kExitSave) {
				exitUnwritten = AutoSaveRules::KeepsLastExitName(K, made);
			}
			return made;
		}

		// In place of the update's record of the exit save's name (exitsaveFileName = the name it just saved under): an exit
		// save SaveGame made nothing of leaves the last one's name, whose file is still there. Recorded, its file would be
		// left behind for good: the next exit save would replace the unwritten one's name, not that file.
		RE::BSFixedString* KeepExitName(RE::BSFixedString* a_last, const RE::BSFixedString* a_saved)
		{
			if (std::exchange(exitUnwritten, false)) {
				REX::INFO("Save: the exit save was not made; the last exit save stays the one on record");
				return a_last;
			}
			return originalAssign(a_last, a_saved);
		}

		// SaveGame is refusing its save (the engine, or the gate): the file it was to replace (savefileNameToDelete, set by its
		// caller: the quicksave, the oldest autosave, the last exit save) is forgotten. Left set, SaveGame's next save, of
		// any kind, would delete that file once written: F5 refused while down, helped up, a pause-menu save, and the
		// quicksave was gone.
		void ForgetReplaced(RE::BGSSaveLoadManager* a_manager)
		{
			if (!a_manager->savefileNameToDelete.empty()) {
				REX::INFO("Save: the save that was to replace another was not made; that one is kept");
				a_manager->savefileNameToDelete = RE::BSFixedString{};
			}
		}

		// What IsSavingAllowed (+BFB3A0) says no for right now, read as it reads it (AutoSaveRules::NoSave). It isn't asked
		// itself: the friend bot lets go of the player when it is (FriendBotPlan.h).
		constexpr REL::ID INSIDE_BORDER{ 2233055 };          // (PlayerCharacter*, bool*) (+D6D3B0): true with border regions off
		constexpr REL::ID USING_LOAD_DOOR{ 2233085 };        // (PlayerCharacter*) (+D6F140): usingTeleportDoorTimeStamp is still ahead
		constexpr REL::ID UNDER_AI_CONTROL{ 2233042 };       // (PlayerCharacter*) (+D6A3D0)
		constexpr REL::ID GET_POWER_ARMOR_STATE{ 2190605 };  // (ExtraDataList*) (+2909C0): 7 with no ExtraPowerArmor
		constexpr REL::ID IN_PAIRED_ANIMATION{ 2214437 };    // (BGSSynchronizedAnimationManager*, const ObjectRefHandle*) (+8124C0)
		constexpr REL::ID HAS_MESSAGE{ 2284930 };            // (UIMessageQueue*, const BSFixedString& menu, type) (+1A897D0)

		std::uint32_t NoSaveReasons(const RE::BGSSaveLoadManager* a_manager)
		{
			using AutoSaveRules::NoSave;
			std::uint32_t reasons = 0;
			const auto    add = [&](bool a_holds, NoSave a_why) { reasons |= a_holds ? std::to_underlying(a_why) : 0u; };
			add(!a_manager->savingAllowed, NoSave::kSwitchedOff);
			add(a_manager->saveLoadTasksThread.busy, NoSave::kSaving);
			if (const auto vats = RE::VATS::GetSingleton()) {
				add(vats->mode.underlying() != 0, NoSave::kVats);
			}
			if (const auto pipboy = RE::PipboyManager::GetSingleton()) {
				add(pipboy->pipboyOpening, NoSave::kPipboyOpening);
				add(pipboy->pipboyClosing, NoSave::kPipboyClosing);
				add(pipboy->loweringReason.underlying() != 0, NoSave::kPipboyLowering);
			}
			if (const auto ui = RE::UI::GetSingleton()) {
				add(ui->savingDisabled != 0, NoSave::kMenu);
			}
			if (const auto queue = RE::UIMessageQueue::GetSingleton(); queue && Hud::IsSettled()) {
				static const RE::BSFixedString                                                                         box{ "MessageBoxMenu" };
				static REL::Relocation<bool (*)(RE::UIMessageQueue*, const RE::BSFixedString&, RE::UI_MESSAGE_TYPE)> has{ HAS_MESSAGE };
				add(has(queue, box, RE::UI_MESSAGE_TYPE::kShow), NoSave::kMessageBox);
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return reasons | std::to_underlying(NoSave::kNoPlayer);
			}
			static REL::Relocation<bool (*)(RE::PlayerCharacter*, bool*)> inside{ INSIDE_BORDER };
			static REL::Relocation<bool (*)(RE::PlayerCharacter*)>        door{ USING_LOAD_DOOR };
			static REL::Relocation<bool (*)(RE::PlayerCharacter*)>        driven{ UNDER_AI_CONTROL };
			static REL::Relocation<std::uint8_t (*)(RE::ExtraDataList*)>  armor{ GET_POWER_ARMOR_STATE };
			const auto&                                                   state = static_cast<RE::ActorState&>(*player);
			add(state.lifeState == 1 || state.lifeState == 2, NoSave::kDying);
			const auto interacting = std::to_underlying(state.interactingState);
			add(interacting == 1 || interacting == 2, NoSave::kFurniture);
			add((player->byCharGenFlag & 1) != 0, NoSave::kCharGen);
			add(player->boolFlags.any(RE::Actor::BOOL_FLAGS::kIsGettingOnOffMount), NoSave::kMounting);
			if (const auto paired = RE::BGSSynchronizedAnimationManager::GetSingleton()) {
				// Not the library's IsReferenceInSynchronizedScene: it hands over the handle itself where the game takes a pointer
				// to one, which is read only while a paired animation runs. A kill move anywhere near then crashed the game (#1430).
				static REL::Relocation<bool (*)(RE::BGSSynchronizedAnimationManager*, const RE::ObjectRefHandle*)> isIn{ IN_PAIRED_ANIMATION };
				const RE::ObjectRefHandle                                                                          handle = RE::PlayerCharacter::GetPlayerHandle();
				add(isIn(paired, &handle), NoSave::kPairedAnimation);
			}
			add(door(player), NoSave::kLoadDoor);
			add(driven(player), NoSave::kAIDriven);
			if (player->extraList) {
				const auto worn = armor(player->extraList.get());
				add(worn != 7 && worn != 2, NoSave::kPowerArmor);
			}
			if (const auto cell = player->parentCell) {
				add((cell->formFlags & 0x10) != 0, NoSave::kCellFlag);
				add(!inside(player, nullptr), NoSave::kBorder);
			} else {
				add(true, NoSave::kNoCell);
			}
			return reasons;
		}

		// The reasons by name, and with a menu among them the menus that are open.
		std::string NoSaveText(std::uint32_t a_reasons)
		{
			auto       text = AutoSaveRules::NoSaveNames(a_reasons);
			const auto ui = RE::UI::GetSingleton();
			if (ui && (a_reasons & std::to_underlying(AutoSaveRules::NoSave::kMenu)) != 0) {
				text += std::format(" ({} of them; open:", ui->savingDisabled);
				for (const auto& name : OpenMenus::OpenNames()) {
					text += std::format(" {}", name);
				}
				text += ")";
			}
			return text;
		}

		AutoSaveRules::NoSaveTeller teller;  // main thread
		Clock::time_point           lookedAt{};
		constexpr auto              LOOK_EVERY = std::chrono::seconds(1);

		// Most ways to save ask the game first and never get to SaveGame, so a refusal that lasts is told here.
		void LookAtSaving(Clock::time_point a_now)
		{
			const auto manager = RE::BGSSaveLoadManager::GetSingleton();
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (a_now - lookedAt < LOOK_EVERY || !manager || !player || !player->parentCell) {
				return;  // no world yet: the main menu, a loading screen
			}
			lookedAt = a_now;
			const auto reasons = NoSaveReasons(manager);
			switch (teller.Look(reasons, a_now)) {
			case AutoSaveRules::NoSaveTeller::Tell::kLasts:
			case AutoSaveRules::NoSaveTeller::Tell::kChanged:
				REX::INFO("Save: the game allows no save for {} s now: {}", teller.Lasted().count(), NoSaveText(reasons));
				break;
			case AutoSaveRules::NoSaveTeller::Tell::kOver:
				REX::INFO("Save: the game allows saves again, after {} s", teller.Lasted().count());
				break;
			case AutoSaveRules::NoSaveTeller::Tell::kNothing:
				break;
			}
		}

		// In place of SaveGame's ask of IsSavingAllowed: the engine's answer first (a save it refuses is not ours to count or
		// tell), then the gate's. A no, and SaveGame makes nothing.
		bool GateAsk(RE::BGSSaveLoadManager* a_manager)
		{
			if (!originalAllowed(a_manager)) {
				if (const auto reasons = NoSaveReasons(a_manager); teller.Refused(reasons, Clock::now())) {
					const auto untold = teller.TakeUntold();
					REX::INFO("Save: the game refused {}: {}{}", AutoSaveRules::KindName(saving), NoSaveText(reasons),
						untold != 0 ? std::format("; {} more refused since the last line", untold) : std::string{});
				}
				ForgetReplaced(a_manager);
				return false;
			}
			const auto kind = saving;
			// Killed outright: no save of any kind is made of the dead player. The engine's own answer above already refuses
			// one of a player dying or dead (IsSavingAllowed, +BFB3A0, ID 2228045, reads lifeState 1 and 2 off the player's
			// ActorState at +0x130), and every save goes through it (SaveGame, +BF9330, ID 2228036, asks it first: quicksaves,
			// the pause menu's, autosaves, the exit save). What this adds is the rest of Dead(): lifeState 5, which the
			// game's IsDead counts too (+C73DF0, ID 2229903). Kept here, where every save asks, rather than relied on in
			// Frame's take-back of a held autosave.
			if (Dead()) {
				REX::INFO("Save: {} refused: the player is dead ({})", AutoSaveRules::KindName(kind), LifeFacts());
				ForgetReplaced(a_manager);
				return false;
			}
			const bool seated = PassengerSeat::HoldsSaves();
			const bool down = Downed::HoldsSaves() || seated;
			std::unique_lock l{ lock };
			const auto answer = hold.Check(kind, down, Clock::now());
			const auto refused = hold.refused;
			l.unlock();
			switch (answer.gate) {
			case AutoSaveRules::Gate::kAllow:
				return true;
			case AutoSaveRules::Gate::kDownSave:
				REX::INFO("Save: {} while down goes ahead: the one the host's bSaveOnDown asked for as the player went down", AutoSaveRules::KindName(kind));
				return true;
			case AutoSaveRules::Gate::kRefuse:
				REX::INFO("Save: {} refused: the player is {} ({} refused in all){}", AutoSaveRules::KindName(kind), seated ? "in a friend's vehicle" : "down", refused,
					answer.tell ? "; told on the HUD" : "");
				if (answer.forgetReplaced) {
					ForgetReplaced(a_manager);
				}
				if (answer.tell) {
					Hud::Notify(Text::Get(seated ? "vehicle.no_save" : "down.no_save"));
				}
				return false;
			}
			return true;
		}
	}

	bool Gated()
	{
		return gateOn;
	}

	bool Install()
	{
		if (gateOn) {
			return true;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB * STUBS) {
			REX::WARN("Save: no room for the save gate ({} bytes free); a save made while down is not refused", trampoline.free_size());
			return false;
		}
		// Every call where 1.11.240 has it, or none goes in: a save of the wrong kind let through, or one refused that should
		// not be, is worse than no gate.
		struct Site
		{
			const REL::ID&   function;
			std::size_t      call;
			std::uintptr_t   target;
			std::string_view what;
		};
		const auto                saveGame = SAVE_GAME.address();
		const std::array<Site, 9> sites{ { { SAVE_GAME, SAVE_GAME_ASKS, SAVING_ALLOWED.address(), "SaveGame's ask of IsSavingAllowed" },
			{ SAVE_TASKS, AUTOSAVE_COMMIT, saveGame, "the update's autosave" }, { SAVE_TASKS, QUICKSAVE_COMMIT, saveGame, "the update's quicksave" },
			{ SAVE_TASKS, SAVE_AND_QUIT, saveGame, "the update's save and quit" }, { SAVE_TASKS, SAVE_AND_QUIT_DESKTOP, saveGame, "the update's save and quit to the desktop" },
			{ SAVE_TASKS, EXIT_NAME, FIXED_ASSIGN.address(), "save and quit's record of its name" },
			{ SAVE_TASKS, EXIT_NAME_DESKTOP, FIXED_ASSIGN.address(), "save and quit to the desktop's record of its name" },
			{ QUICKSAVE_NOW, QUICKSAVE_NOW_SAVES, saveGame, "the quicksave made at once" }, { AUTOSAVE_NOW, AUTOSAVE_NOW_SAVES, saveGame, "the autosave made at once" } } };
		// Each call may hold another plugin's hook instead of the game's function (docs/HOOKS.md). Ours goes in front of it and
		// calls it. The calls that share one of ours share one original (the six saves' SaveGame, the two exit names' assign),
		// so they go in only when each group's calls all reach one function, as HookChain::Common asks.
		std::array<HookChain::Found, std::tuple_size_v<decltype(sites)>> found{};
		std::array<std::uintptr_t, std::tuple_size_v<decltype(sites)>>   at{};
		for (std::size_t i = 0; i < sites.size(); ++i) {
			at[i] = HookChain::Site(sites[i].function.id(), sites[i].call, sites[i].target);
			found[i] = HookChain::AtCall(at[i], sites[i].target);
			if (!found[i].Chains()) {
				REX::WARN("Save: {} is not where 1.11.240 has it (+{:X}+{:X}, another plugin's patch?); no save gate: a save made while down is not refused", sites[i].what,
					sites[i].function.offset(), sites[i].call);
				return false;
			}
		}
		for (std::size_t i = 0; i < sites.size(); ++i) {
			for (std::size_t j = i + 1; j < sites.size(); ++j) {
				if (sites[i].target == sites[j].target && found[i].function != found[j].function) {
					REX::WARN("Save: {} and {} reach different functions (another plugin hooked one and not the other?); no save gate: a save made while down is not refused",
						sites[i].what, sites[j].what);
					return false;
				}
			}
		}
		for (std::size_t i = 0; i < sites.size(); ++i) {
			HookChain::Note(found[i], std::format("Save: {}", sites[i].what));
		}
		// In the order of sites above.
		originalAllowed = reinterpret_cast<AllowedFn>(trampoline.write_call<5>(at[0], &GateAsk));
		originalSaveGame = reinterpret_cast<SaveGameFn>(trampoline.write_call<5>(at[1], &SaveAs<SaveKind::kAutosave>));
		trampoline.write_call<5>(at[8], &SaveAs<SaveKind::kAutosave>);
		trampoline.write_call<5>(at[2], &SaveAs<SaveKind::kQuicksave>);
		trampoline.write_call<5>(at[7], &SaveAs<SaveKind::kQuicksave>);
		trampoline.write_call<5>(at[3], &SaveAs<SaveKind::kExitSave>);
		trampoline.write_call<5>(at[4], &SaveAs<SaveKind::kExitSave>);
		originalAssign = reinterpret_cast<AssignFn>(trampoline.write_call<5>(at[5], &KeepExitName));
		trampoline.write_call<5>(at[6], &KeepExitName);
		gateOn = true;
		REX::INFO("Save: the save gate is in (SaveGame +{:X}+{:X}; the saves' callers at +{:X}, +{:X} and +{:X}): while the player is down, no save but the host's bSaveOnDown's",
			SAVE_GAME.offset(), SAVE_GAME_ASKS, SAVE_TASKS.offset(), QUICKSAVE_NOW.offset(), AUTOSAVE_NOW.offset());
		return true;
	}

	void AfterTeleport()
	{
		Ask(Why::kTeleport, { .survival = Survival(), .saveOnTravel = SaveOnTravel(), .down = Downed::IsDown(), .dead = Dead() });
	}

	void OnWentDown(bool a_rule)
	{
		// No travel autosave of a downed player: one held and not begun is taken back. With the host's rule, the autosave
		// on going down is asked for just after (a save made while down loads fine: Downed stands the player up), and it is
		// the one save the gate lets through while they are down (GateAsk).
		TakeBack("the player went down");
		if (a_rule) {
			Ask(Why::kDown, { .survival = Survival(), .saveOnDown = true, .down = true, .dead = Dead() });
		}
	}

	void OnDying()
	{
		TakeBack("the player bleeds out");
	}

	void Frame()
	{
		LookAtSaving(Clock::now());
		// Killed outright as well (revives off, or a lethal hit in the cooldown): no autosave the game holds is made of the
		// dead player: every frame while they are dead, each told (at most one line a DEAD_TELL_EVERY), with what Dead read.
		if (Dead()) {
			const auto now = Clock::now();
			const bool tell = !tookBackDead || now - deadToldAt >= DEAD_TELL_EVERY;
			const auto because = tell ? std::format("the player is dead ({}){}", LifeFacts(), deadUntold != 0 ? std::format("; {} more taken back since the last line", deadUntold) : std::string{}) :
			                            std::string{};
			if (TakeBack(because, tell)) {
				if (tell) {
					tookBackDead = true;
					deadToldAt = now;
					deadUntold = 0;
				} else {
					++deadUntold;
				}
			}
		} else {
			tookBackDead = false;
			deadUntold = 0;
		}
		const bool       holds = Downed::HoldsSaves();
		std::unique_lock l{ lock };
		const auto       missed = book.Unanswered(Clock::now());
		if (!holds) {
			hold.Revoke();  // up again: the rule's autosave of that down, never made, is not one of the next down's
		}
		l.unlock();
		if (missed != Why::kNone) {
			REX::WARN("Save: the game made no autosave in {} s for the one asked for {} ({}; the game's queued save tasks {:08X})",
				std::chrono::duration_cast<std::chrono::seconds>(AutoSaveRules::ANSWER_TIME).count(), Reason(missed), LifeFacts(), QueuedTasks());
		}
	}

	void OnPreSave(std::string_view a_name)
	{
		const auto now = Clock::now();
		std::unique_lock l{ lock };
		const auto       whose = book.Began(now);
		saveBegan = now;
		l.unlock();
		REX::INFO("Save: {} begins ({})", AutoSaveRules::Label(a_name), AutoSaveRules::WhyName(whose));
		// Nothing stops a save once it begins: told, should the game make one of ours that should have been taken back.
		if (whose != Why::kNone && (Dead() || (whose == Why::kTeleport && Downed::IsDown()))) {
			REX::ERROR("Save: the autosave asked for {} begins with the player {}", Reason(whose), Dead() ? "dead" : "down");
		}
	}

	void OnPostSave(std::string_view a_name)
	{
		std::unique_lock l{ lock };
		const auto       began = std::exchange(saveBegan, std::nullopt);
		l.unlock();
		const auto ms = began ? std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - *began).count() : -1;
		REX::INFO("Save: {} written ({} ms)", AutoSaveRules::Label(a_name), ms);
	}

	void OnPreLoad(std::string_view a_name)
	{
		// A death loads the newest save: this line says which one it was.
		REX::INFO("Save: loading {}", AutoSaveRules::Label(a_name));
	}

	std::string Describe()
	{
		std::scoped_lock l{ lock };
		return std::format("autosaves: asked={} made={} unanswered={} tooSoon={} | saveGate={} refusedWhileDown={} downSavesLetThrough={} downSaveGranted={}", book.asks, book.made,
			book.unanswered, book.tooSoon, gateOn ? "on" : "off", hold.refused, hold.letThrough, hold.Granted());
	}
}
