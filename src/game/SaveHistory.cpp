#include "game/SaveHistory.h"

#include "Config.h"
#include "FormIds.h"
#include "IniFile.h"
#include "Protocol.h"
#include "game/CharacterBinding.h"
#include "game/WorldClock.h"
#include "net/Identity.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace SaveHistory
{
	namespace
	{
		std::mutex                         lock;
		std::vector<RecordHistory::Record> held;             // by the co-save being written or read
		bool                               sameOrder = false;  // the co-save read has the form IDs our game has now
		std::optional<std::int64_t>        written;          // when the save being loaded was
		std::optional<std::uint64_t>       character;        // whose history is
		RecordHistory                      history;

		std::int64_t UnixNow() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

		std::vector<std::string> Plugins()
		{
			std::vector<std::string> full;
			std::vector<std::string> light;
			if (const auto data = RE::TESDataHandler::GetSingleton()) {
				for (const auto file : data->compiledFileCollection.files) {
					full.emplace_back(file->GetFilename());
				}
				for (const auto file : data->compiledFileCollection.smallFiles) {
					light.emplace_back(file->GetFilename());
				}
			}
			return Protocol::ComparedLoadOrder(std::move(full), light);
		}

		std::filesystem::path FileOf(std::uint64_t a_character)
		{
			const auto folder = Identity::DataFolder();
			return folder ? *folder / CharacterBinding::HistoryName(a_character, Config::Get().devChannel) : std::filesystem::path{};
		}

		std::string_view PlayerName()
		{
			const auto  player = RE::PlayerCharacter::GetSingleton();
			const char* name = player ? player->GetDisplayFullName() : nullptr;
			return name ? name : "";
		}

		// The game's own counts of what the player did (the Pip-Boy's statistics, which the save holds): each goes up alone. Left out:
		// category 7 (scores of holotape games and the like, set to any number) and the two "Survived" ones. The engine's walk over
		// them calls the visitor's one virtual function for each and goes on for as long as it answers 1 (+373DD0, ID 2194726).
		std::vector<RecordHistory::Count> Counts()
		{
			struct Visitor
			{
				virtual std::int32_t Visit(const RE::BSFixedString* a_name, const RE::BSFixedString*, std::uint32_t a_category, std::int32_t a_value, bool)
				{
					const std::string_view name{ a_name && a_name->c_str() ? a_name->c_str() : "" };
					if (a_category != 7 && !name.empty() && !name.ends_with("Survived")) {
						found.push_back({ RecordHistory::Who(name), a_value });
					}
					return 1;
				}

				std::vector<RecordHistory::Count> found;
			} visitor;
			static REL::Relocation<void (*)(Visitor*)> forEach{ REL::ID{ 2194726 } };
			forEach(&visitor);
			std::ranges::sort(visitor.found, {}, &RecordHistory::Count::stat);
			return std::move(visitor.found);
		}

		// Under lock: our character's history is the one at hand. False: it has none. ID 0 is that of a character whose save was
		// given a name by hand (the game reads the ID from the file's name), told apart by the player's name; and of every one
		// from the main menu's console, who has no name.
		bool Ours()
		{
			const auto saves = RE::BGSSaveLoadManager::GetSingleton();
			const auto now = saves ? CharacterBinding::Character(saves->currentPlayerID) : 0;
			if (!saves || (now == 0 && PlayerName().empty())) {
				return false;
			}
			if (now != character) {
				const auto path = FileOf(now);
				if (path.empty()) {
					return false;
				}
				character = now;
				history = {};
				if (std::ifstream in{ path, std::ios::binary }) {
					if (auto kept = RecordHistory::Load(std::string{ std::istreambuf_iterator<char>{ in }, {} })) {
						history = std::move(*kept);
					} else {
						REX::WARN("SaveHistory: {} can't be read: begun afresh", path.filename().string());
					}
				}
			}
			return true;
		}

		// Our world as it is now, holding a_records, saved at a_time. nullopt: its days can't be told.
		std::optional<RecordHistory::State> Now(std::int64_t a_time, std::vector<RecordHistory::Record> a_records)
		{
			const auto days = WorldClock::OwnDays();
			if (!days) {
				return std::nullopt;
			}
			return RecordHistory::State{ a_time, RecordHistory::Who(PlayerName()), *days, Counts(), Plugins(), std::move(a_records) };
		}

		// Under lock, with our character's history at hand.
		void Note(RecordHistory::State a_state)
		{
			if (!history.Note(std::move(a_state))) {
				return;
			}
			if (const auto path = FileOf(character.value_or(0)); path.empty() || !IniFile::WriteWhole(path, history.Save())) {
				REX::WARN("SaveHistory: can't write the character's file: a save made without the mod won't know what it holds of the session's items");
			}
		}

		// Where the game keeps its saves: "sLocalSavePath:General" under its folder in Documents (a mod manager can give each
		// profile its own).
		std::optional<std::filesystem::path> SavesFolder()
		{
			const auto folder = Identity::DataFolder();
			if (!folder) {
				return std::nullopt;
			}
			const auto       setting = RE::GetINISetting("sLocalSavePath:General");
			const auto       given = setting && setting->GetType() == RE::Setting::SETTING_TYPE::kString ? setting->GetString() : std::string_view{};
			std::string      name{ given.empty() ? std::string_view{ "Saves" } : given };
			std::erase(name, '\0');
			return folder->parent_path() / name;
		}
	}

	void Holds(std::uint32_t a_type, std::uint32_t a_version, std::span<const std::uint8_t> a_bytes)
	{
		std::scoped_lock l{ lock };
		held.push_back({ a_type, a_version, { a_bytes.begin(), a_bytes.end() } });
	}

	void Begin()
	{
		std::scoped_lock l{ lock };
		held.clear();
		sameOrder = false;
	}

	void Saved()
	{
		std::scoped_lock l{ lock };
		auto             records = std::exchange(held, {});
		if (Ours()) {
			if (auto state = Now(UnixNow(), std::move(records))) {
				Note(std::move(*state));
			}
		}
	}

	void Read(const ToOurs& a_toOurs)
	{
		bool same = true;
		if (const auto data = RE::TESDataHandler::GetSingleton()) {
			const auto keeps = [&](std::uint32_t a_id) { return a_toOurs(a_id) == a_id; };
			// The form IDs' first in each plugin: past the engine's own (below 800).
			for (std::uint32_t i = 0; same && i < data->compiledFileCollection.files.size(); ++i) {
				same = keeps((i << 24) | 0x800);
			}
			for (std::uint32_t i = 0; same && i < data->compiledFileCollection.smallFiles.size(); ++i) {
				same = keeps(0xFE000000 | (i << 12) | 0x800);
			}
		}
		std::scoped_lock l{ lock };
		sameOrder = same;
	}

	void OnBeforeLoad(std::string_view a_name)
	{
		auto name = a_name.substr(0, a_name.find('\0'));
		if (const auto slash = name.find_last_of("/\\"); slash != std::string_view::npos) {
			name.remove_prefix(slash + 1);
		}
		std::optional<std::int64_t> time;
		if (const auto folder = SavesFolder(); folder && !name.empty()) {
			auto file = *folder / name;
			if (!name.ends_with(".fos")) {
				file += ".fos";
			}
			std::error_code error;
			if (const auto at = std::filesystem::last_write_time(file, error); !error) {
				time = UnixNow() - std::chrono::duration_cast<std::chrono::seconds>(std::filesystem::file_time_type::clock::now() - at).count();
			}
		}
		if (!time) {
			REX::WARN("SaveHistory: the file of the save being loaded wasn't found");
		}
		std::scoped_lock l{ lock };
		written = time;
	}

	std::vector<WentBack::Save> Files()
	{
		std::vector<WentBack::Save> saves;
		const auto                  folder = SavesFolder();
		std::error_code             error;
		for (auto at = folder ? std::filesystem::directory_iterator{ *folder, error } : std::filesystem::directory_iterator{}; !error && at != std::filesystem::directory_iterator{}; at.increment(error)) {
			if (_wcsicmp(at->path().extension().c_str(), L".fos") != 0) {
				continue;
			}
			std::error_code none;
			if (const auto time = at->last_write_time(none); !none) {
				const auto name = at->path().stem().u8string();
				saves.push_back({ { name.begin(), name.end() }, time });
			}
		}
		return saves;
	}

	std::optional<WentBack::Save> File(std::string_view a_name)
	{
		a_name = a_name.substr(0, a_name.find('\0'));
		if (const auto slash = a_name.find_last_of("/\\"); slash != std::string_view::npos) {
			a_name.remove_prefix(slash + 1);
		}
		if (a_name.size() > 4 && _strnicmp(a_name.data() + a_name.size() - 4, ".fos", 4) == 0) {
			a_name.remove_suffix(4);
		}
		for (auto& save : Files()) {
			if (save.name.size() == a_name.size() && _strnicmp(save.name.data(), a_name.data(), a_name.size()) == 0) {
				return std::move(save);
			}
		}
		return std::nullopt;
	}

	void AfterLoad(const std::function<void(const RecordHistory::Record&, const ToOurs&)>& a_restore)
	{
		std::optional<RecordHistory::State> was;
		{
			std::scoped_lock l{ lock };
			auto             records = std::exchange(held, {});
			const auto       time = std::exchange(written, std::nullopt);
			if (!time || !Ours()) {
				return;
			}
			const bool ours = !records.empty();
			auto       state = Now(*time, std::move(records));
			if (!state) {
				return;
			}
			if (ours) {
				if (sameOrder) {
					Note(std::move(*state));  // a save from before the mod kept these
				}
				return;
			}
			if (const auto found = history.For(*time, state->who, state->days, state->counts); found.state) {
				was = *found.state;
				REX::INFO("SaveHistory: the loaded save has none of the mod's records (it was made without the mod, or its .f4se file is gone): it has those of the save before it, {} s older and {:.2f} days behind",
					*time - was->time, state->days - was->days);
				if (!found.sure) {
					REX::WARN("SaveHistory: another known save could be its past as well and says something else: the one furthest on is taken");
				}
			} else {
				REX::INFO("SaveHistory: the loaded save has none of the mod's records, and none of the {} known states is of its past: a world that shared nothing yet", history.Size());
				return;
			}
		}
		const FormIds::Mapper forms{ Plugins(), was->plugins };
		for (const auto& record : was->records) {
			a_restore(record, [&](std::uint32_t a_id) { return forms.ToLocal(a_id); });
		}
	}
}
