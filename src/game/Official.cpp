#include "game/Official.h"

#include <array>
#include <atomic>
#include <mutex>
#include <shared_mutex>

namespace Official
{
	namespace
	{
		// The game's "is this plugin a Creation" (+22B44F0, ID 4506384): its name among those the game read from
		// Fallout4.ccc (+22B52A0, ID 4506405) or its Creations menu added (+22B4410, ID 4506382), any case. Takes the
		// file name as a C string (TESFile's at +70, as the game's own "is this game modded" test passes it: +2EF920, ID
		// 2192358); reads the two lists and makes a BSFixedString (the string pool locks itself).
		constexpr REL::ID IS_CREATION{ 4506384 };

		// What the game said of each loaded plugin, by its load index (light plugins apart): 0 not asked yet, 1 not a
		// Creation, 2 a Creation. The load order is fixed once the data is loaded; a plugin not loaded (index FF) is
		// asked every time.
		enum : std::uint8_t
		{
			kUnasked,
			kNotCreation,
			kCreation
		};
		std::array<std::atomic<std::uint8_t>, 0xFF>   fullAnswers{};
		std::array<std::atomic<std::uint8_t>, 0x1000> lightAnswers{};

		std::shared_mutex        letDifferLock;
		std::vector<std::string> letDiffer;

		bool AskGame(const RE::TESFile* a_file)
		{
			static REL::Relocation<bool (*)(const char*)> isCreation{ IS_CREATION };
			return a_file->filename[0] != '\0' && isCreation(a_file->filename);
		}

		bool IsCreation(const RE::TESFile* a_file)
		{
			std::atomic<std::uint8_t>* slot = nullptr;
			if (!a_file->IsActive()) {
				// not loaded: no index of its own to remember the answer by
			} else if (a_file->IsLight()) {
				if (const auto index = a_file->GetSmallFileCompileIndex(); index < lightAnswers.size()) {
					slot = &lightAnswers[index];
				}
			} else {
				slot = &fullAnswers[a_file->GetCompileIndex()];
			}
			if (slot) {
				if (const auto known = slot->load(std::memory_order_relaxed); known != kUnasked) {
					return known == kCreation;
				}
			}
			const bool creation = AskGame(a_file);
			if (slot) {
				slot->store(creation ? kCreation : kNotCreation, std::memory_order_relaxed);
			}
			return creation;
		}
	}

	bool IsOfficialFile(const RE::TESFile* a_file)
	{
		if (!a_file) {
			return false;
		}
		const auto name = a_file->GetFilename();
		if (OfficialFiles::IsGameMaster(name)) {
			return true;
		}
		if (!IsCreation(a_file)) {
			return false;
		}
		std::shared_lock lock(letDifferLock);
		return OfficialFiles::IsOfficial(name, true, letDiffer);
	}

	bool IsOfficialForm(const RE::TESForm* a_form)
	{
		if (!a_form || (a_form->GetFormID() >> 24) == 0xFF) {
			return false;
		}
		return IsOfficialFile(a_form->GetFile(0));
	}

	bool IsOfficialThroughout(const RE::TESForm* a_form)
	{
		if (!IsOfficialForm(a_form)) {
			return false;
		}
		const auto files = a_form->sourceFiles.array;
		if (!files) {
			return false;
		}
		for (std::uint32_t i = 0; i < files->size(); ++i) {
			if (!IsOfficialFile((*files)[i])) {
				return false;
			}
		}
		return true;
	}

	std::uint32_t LocalId(const RE::TESFile* a_file, std::uint32_t a_formId)
	{
		return OfficialFiles::LocalId(a_formId, a_file && a_file->IsLight());
	}

	void SetLetDiffer(std::vector<std::string> a_names)
	{
		std::unique_lock lock(letDifferLock);
		letDiffer = std::move(a_names);
	}
}
