#include "game/StoryAliases.h"

#include "game/AliasFills.h"
#include "game/AliasValues.h"
#include "game/EncounterRunBook.h"
#include "game/Hud.h"
#include "game/Papyrus.h"
#include "game/QuestActors.h"
#include "game/QuestStageLayout.h"
#include "game/RadiantSync.h"
#include "game/SaveGuard.h"
#include "game/StoryNatives.h"
#include "game/StoryShare.h"
#include "game/WorkshopSync.h"
#include "game/WorldSync.h"

#include <chrono>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <utility>

namespace StoryAliases
{
	namespace
	{
		using namespace std::chrono_literals;
		using Clock = std::chrono::steady_clock;
		using AliasFills::Alias;
		using AliasFills::Holds;
		using AliasFills::Piece;

		constexpr auto LOOK_EVERY = 1s;
		constexpr auto SAVE_TAKES = 10s;  // filled again by then, should no word of the save's end come

		AliasFills::Keeper    keeper;    // a friend's game
		AliasValues::Book     values;    // ... what is set beside the aliases it filled
		AliasPieces::Reporter reporter;  // the host's
		bool                  told = false;       // the host's: the server was told to begin afresh
		std::uint32_t         toldRevision = 0;   // ... for the plan of this StoryShare::Revision
		std::vector<std::uint32_t> watched;       // the quests of the plan's plugins
		std::optional<std::uint32_t> watchedRevision;
		std::size_t           neverSaid = 0;
		std::uint32_t         toldCount = 0;
		Clock::time_point     nextLook{}, saveUntil{};
		std::vector<std::vector<std::uint8_t>> outgoing;

		std::mutex                     recordLock;
		std::vector<std::uint8_t>      record;  // of the save under way
		std::vector<AliasFills::Saved> read;    // the loaded save's, until the load's end takes it

		RE::TESQuest* QuestOf(std::uint32_t a_quest) { return RE::TESForm::GetFormByID<RE::TESQuest>(a_quest); }

		bool HoldsOne(const RE::BGSBaseAlias& a_alias)
		{
			const auto type = a_alias.QType().c_str();
			return type && QuestActors::REF_ALIAS == type;  // not a collection, which holds several
		}

		// Our game's half of AliasFills::Keeper.
		struct Engine
		{
			Holds Look(const Alias& a_alias) const
			{
				const auto quest = QuestOf(a_alias.first);
				if (!quest) {
					return {};
				}
				for (std::uint32_t i = 0; i < quest->aliases.size(); ++i) {
					const auto alias = quest->aliases[i];
					if (!alias || alias->aliasID != a_alias.second) {
						continue;
					}
					if (!HoldsOne(*alias)) {
						return {};
					}
					Holds holds{ .what = Holds::What::kNothing, .optional = alias->flags.all(RE::BGSBaseAlias::FLAGS::kOptional) };
					RE::ObjectRefHandle handle;
					{
						const RE::BSAutoReadLock l{ quest->aliasAccessLock };
						if (i < quest->aliasedHandles.size() && !quest->aliasedHandles[i].empty()) {
							handle = quest->aliasedHandles[i][0];
						}
					}
					if (handle) {
						const auto ref = handle.get();
						holds.what = ref && !ref->IsDeleted() ? Holds::What::kRef : Holds::What::kGone;
						holds.ref = ref ? ref->GetFormID() : 0;
					}
					return holds;
				}
				return {};
			}

			std::uint32_t CopyOf(const Piece& a_piece) const { return WorkshopSync::CopyOfPiece(a_piece.first, a_piece.second); }

			bool Stands(std::uint32_t a_copy) const
			{
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_copy);
				return ref && !ref->IsDeleted() && ref->GetParentCell();
			}

			// The stages of a quest not shared here (its files differ, or its plan isn't here yet) are our own game's.
			bool Fill(const Alias& a_alias, std::uint32_t a_ref) const
			{
				if (!StoryShare::SharesPluginOf(a_alias.first) || !RadiantSync::ForceAliasRefNow(QuestOf(a_alias.first), a_alias.second, a_ref)) {
					return false;
				}
				const auto holds = Look(a_alias);  // read back: the engine says nothing
				if (holds.what != Holds::What::kRef || holds.ref != a_ref) {
					return false;
				}
				REX::INFO("StoryAliases: {:08X}'s alias {} holds our copy {:08X}, as the host's holds their piece", a_alias.first, a_alias.second, a_ref);
				return true;
			}

			bool Empty(const Alias& a_alias) const
			{
				if (!RadiantSync::ClearAliasNow(QuestOf(a_alias.first), a_alias.second)) {
					return false;
				}
				REX::INFO("StoryAliases: {:08X}'s alias {} let go of our copy", a_alias.first, a_alias.second);
				return true;
			}
		};

		// Our game's half of AliasValues::Book.
		struct ValueEngine
		{
			struct Found
			{
				RE::BSTSmartPointer<RE::BSScript::Object> script;
				const AliasValues::Row*                   row = nullptr;
			};

			// The script of the quest that names the alias in a row's property. An alias's handle is its ID << 32 | its quest's form
			// ID (GameScript::HandlePolicy::GetHandleForObject, +109A4F0).
			std::optional<Found> Find(const Alias& a_alias) const
			{
				const auto quest = QuestOf(a_alias.first);
				const auto game = RE::GameVM::GetSingleton();
				const auto vm = game ? game->GetVM() : nullptr;
				if (!quest || !vm) {
					return std::nullopt;
				}
				const auto& handles = vm->GetObjectHandlePolicy();
				const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
				if (handle == handles.EmptyHandle()) {
					return std::nullopt;
				}
				// Read once the VM's lock of the bound ones is let go.
				std::vector<RE::BSTSmartPointer<RE::BSScript::Object>>                                  scripts;
				const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
					if (a_object) {
						scripts.emplace_back(a_object);
					}
					return Papyrus::BOUND_NEXT;
				} };
				vm->ForEachBoundObject(handle, visit);
				const auto wanted = (static_cast<std::uint64_t>(a_alias.second) << 32) | a_alias.first;
				for (const auto& script : scripts) {
					for (const auto& row : AliasValues::ROWS) {
						const auto held = Papyrus::Variable(*script, row.alias);
						const auto object = held && held->is<RE::BSScript::Object>() ? RE::BSScript::get<RE::BSScript::Object>(*held) : nullptr;
						if (object && static_cast<std::uint64_t>(object->GetHandle()) == wanted) {
							return Found{ script, &row };
						}
					}
				}
				return std::nullopt;
			}

			bool Ready(const Alias& a_alias) const
			{
				const auto found = Find(a_alias);
				if (!found || found->row->stage.empty()) {
					return found.has_value();
				}
				const auto stage = Papyrus::Variable(*found->script, found->row->stage);
				const auto number = stage && stage->is<std::int32_t>() ? RE::BSScript::get<std::int32_t>(*stage) : 0;
				return number > 0 && QuestStageLayout::IsStageDone(QuestOf(a_alias.first), static_cast<std::uint16_t>(number));
			}

			bool Set(const Alias& a_alias, bool a_on) const
			{
				const auto found = Find(a_alias);
				const auto value = found ? Papyrus::Variable(*found->script, found->row->value) : nullptr;
				if (!value) {
					return false;
				}
				if (value->is<bool>()) {
					*value = a_on;
				} else {
					const auto object = value->is<RE::BSScript::Object>() ? RE::BSScript::get<RE::BSScript::Object>(*value) : nullptr;
					const auto handle = object ? static_cast<std::uint64_t>(object->GetHandle()) : 0;  // a form's: 0xFFFF << 32 | its ID
					const auto global = (handle >> 32) == 0xFFFF ? RE::TESForm::GetFormByID<RE::TESGlobal>(static_cast<std::uint32_t>(handle)) : nullptr;
					if (!global) {
						return false;
					}
					global->value = a_on ? 1.0f : 0.0f;
				}
				REX::INFO("StoryAliases: {:08X}'s {} is {} here, beside its alias {}", a_alias.first, found->row->value, a_on ? "set" : "taken back", a_alias.second);
				return true;
			}

			bool Others(const Alias& a_alias, std::uint32_t a_copy) const
			{
				const auto holds = Engine{}.Look(a_alias);
				return holds.what == Holds::What::kRef && holds.ref != a_copy;
			}
		};

		void LookAtValues()
		{
			ValueEngine engine;
			values.Look(engine, keeper.Ours());
		}

		void SayNever()
		{
			if (keeper.Never().size() == neverSaid) {
				return;
			}
			neverSaid = keeper.Never().size();
			for (const auto& [quest, alias] : keeper.Never()) {
				REX::WARN("StoryAliases: {:08X}'s alias {} holds a built piece in the host's game, but can't be left empty: it is not filled here", quest, alias);
			}
		}

		// The host's game: what each alias of the plan's plugins' running quests holds that a player built.
		std::map<Alias, Piece> Held()
		{
			if (watchedRevision != StoryShare::Revision()) {
				watchedRevision = StoryShare::Revision();
				watched.clear();
				if (const auto data = RE::TESDataHandler::GetSingleton()) {
					for (const auto quest : data->GetFormArray<RE::TESQuest>()) {
						if (quest && StoryShare::SharesPluginOf(quest->GetFormID())) {
							watched.push_back(quest->GetFormID());
						}
					}
				}
			}
			std::map<Alias, Piece> held;
			for (const auto id : watched) {
				const auto quest = QuestOf(id);
				if (!quest || !Encounters::ForceOpen(quest->data.flags, false)) {  // it runs, and neither starts nor stops
					continue;
				}
				std::vector<std::pair<std::uint32_t, RE::ObjectRefHandle>> handles;
				{
					const RE::BSAutoReadLock l{ quest->aliasAccessLock };
					for (std::uint32_t i = 0; i < quest->aliases.size() && i < quest->aliasedHandles.size(); ++i) {
						const auto alias = quest->aliases[i];
						if (alias && !quest->aliasedHandles[i].empty() && HoldsOne(*alias)) {
							handles.emplace_back(alias->aliasID, quest->aliasedHandles[i][0]);
						}
					}
				}
				for (const auto& [alias, handle] : handles) {
					if (const auto ref = handle.get()) {
						if (const auto piece = WorkshopSync::BuiltPieceKey(*ref)) {
							held.emplace(Alias{ id, alias }, *piece);
						}
					}
				}
			}
			return held;
		}

		void Send(const Protocol::AliasPiece& a_msg)
		{
			outgoing.push_back(Protocol::Encode(a_msg));
			++toldCount;
		}

		void HostsLook()
		{
			// Afresh after a welcome, a load and a new plan: the server may have more than we told it, or refused some.
			if (!told || toldRevision != StoryShare::Revision()) {
				told = true;
				toldRevision = StoryShare::Revision();
				reporter.Forget();
				Send({});
			}
			for (const auto& msg : reporter.Round(Held())) {
				Send(msg);
			}
		}
	}

	void Frame(bool a_inSession, bool a_hosting)
	{
		const auto now = Clock::now();
		if (now < nextLook || now < saveUntil || !WorldSync::InWorld() || Hud::LoadingScreenUp()) {
			return;
		}
		nextLook = now + LOOK_EVERY;
		if (a_hosting) {
			if (a_inSession) {
				HostsLook();
			}
			return;
		}
		if (keeper.Idle() && values.Idle()) {
			return;
		}
		Engine engine;
		// The calls of the host's stages are left out here before any alias holds a piece they could act on.
		keeper.Look(engine, a_inSession && StoryShare::OtherHosts() && StoryNatives::Watching());
		LookAtValues();
		SayNever();
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void OnAliasPiece(const Protocol::AliasPiece& a_msg)
	{
		if (StoryShare::OtherHosts()) {
			keeper.Told(a_msg);
		}
	}

	void OnWelcome()
	{
		told = false;
		keeper.Told({});
	}

	void OnSessionEnded()
	{
		told = false;
		outgoing.clear();
		Engine engine;
		keeper.Left(engine);
		LookAtValues();
	}

	void OnGameLoaded()
	{
		told = false;
		std::vector<AliasFills::Saved> saved;
		{
			std::scoped_lock l{ recordLock };
			saved = std::exchange(read, {});
		}
		if (!saved.empty()) {
			REX::WARN("StoryAliases: the save holds {} of our copies in quests' aliases: they are taken out", saved.size());
		}
		keeper.Loaded(std::move(saved));
		values.Loaded();
		saveUntil = {};
	}

	void CopyGoes(std::uint32_t a_copy)
	{
		if (!keeper.Idle()) {
			Engine engine;
			keeper.Goes(engine, a_copy);
			LookAtValues();
		}
	}

	void BeforeSave()
	{
		Engine     engine;
		const auto saved = keeper.BeforeSave(engine);
		ValueEngine beside;
		values.BeforeSave(beside);
		if (!keeper.Ours().empty()) {
			REX::WARN("StoryAliases: {} of our copies stay in quests' aliases through this save, as their quests start or stop just now: its record names them", keeper.Ours().size());
		}
		saveUntil = Clock::now() + SAVE_TAKES;
		std::scoped_lock l{ recordLock };
		record = AliasFills::Encode(saved);
	}

	void AfterSave()
	{
		saveUntil = {};
		nextLook = {};
	}

	std::vector<std::uint8_t> SaveRecord()
	{
		std::scoped_lock l{ recordLock };
		return record;
	}

	void LoadRecord(const std::vector<std::uint8_t>& a_bytes, const SavedIds::ToOurs& a_toOurs)
	{
		auto saved = AliasFills::Decode(a_bytes);
		if (!saved) {
			REX::WARN("StoryAliases: the save's record of aliases ({} bytes) could not be read: they are left as they are", a_bytes.size());
			return;
		}
		// The quest is a plugin's; the copy's id was made at run time, the same after the load.
		std::erase_if(*saved, [&](AliasFills::Saved& a_saved) {
			a_saved.quest = a_toOurs(a_saved.quest).value_or(0);
			return a_saved.quest == 0;
		});
		std::scoped_lock l{ recordLock };
		read = std::move(*saved);
	}

	void RevertRecord()
	{
		std::scoped_lock l{ recordLock };
		read.clear();
	}

	std::string Describe()
	{
		return std::format("aliases: told={} ours={} filled={} emptied={} waiting={} never={} values={}", toldCount, keeper.Ours().size(), keeper.filled, keeper.emptied, keeper.Waiting().size(),
			keeper.Never().size(), values.Count());
	}
}
