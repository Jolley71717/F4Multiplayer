#include "game/ExitTexture.h"

namespace ExitTexture
{
	namespace
	{
		// The game's static texture handle (+3300A70): the player's 3D load (+D5B770, ID 2232933, at +D5BDCF) demands the
		// Pip-Boy light's texture into it from BSTextureDB. The player's destructor body (+D53D80, ID 2232884) lets it go:
		// it reads the handle and the database, zeroes the handle, and when the entry's release says it was the last
		// reference (+16A7560, ID 2269463) queues it on the database's release list (+2CB690, ID 2191991, at the database
		// +100). The static's exit handler (+240A980, ID 1151058) does the same at the process's exit, after
		// Main::Shutdown (+C31700, ID 2228909) has shut the database down and set its pointer to null (+17A3610, ID
		// 2274873): +2CB690 then reads null+0x22D00. The shutdown stage event (ShutdownStage.h) comes before that, with the
		// database still up.
		constexpr REL::ID PLAYER_LIGHT_TEXTURE{ 2698636 };  // void*: a BSResource entry, or null
		constexpr REL::ID TEXTURE_DB{ 4796306 };            // BSResource::EntryDB<BSTextureDB::DBTraits>*, +30E88F8
		constexpr REL::ID RELEASE_ENTRY{ 2269463 };         // bool(entry): the last reference let go
		constexpr REL::ID QUEUE_RELEASE{ 2191991 };         // void(database + 0x100, entry)
		constexpr std::uintptr_t RELEASE_LIST = 0x100;  // F4MPTypes.h: TextureEntryDB_F4MP::releaseList

		void** handle = nullptr;
		std::uintptr_t* database = nullptr;
		bool (*releaseEntry)(void*) = nullptr;
		void (*queueRelease)(std::uintptr_t, void*) = nullptr;
	}

	void Install()
	{
		handle = REL::Relocation<void**>{ PLAYER_LIGHT_TEXTURE }.get();
		database = REL::Relocation<std::uintptr_t*>{ TEXTURE_DB }.get();
		releaseEntry = REL::Relocation<bool (*)(void*)>{ RELEASE_ENTRY }.get();
		queueRelease = REL::Relocation<void (*)(std::uintptr_t, void*)>{ QUEUE_RELEASE }.get();
	}

	void AtShutdown()
	{
		if (!handle) {
			return;
		}
		const auto entry = std::exchange(*handle, nullptr);
		if (!entry) {
			REX::INFO("ExitTexture: shutting down; no Pip-Boy light texture held");
			return;
		}
		const auto db = *database;
		if (!db) {
			// Not seen: the database is made at start-up and shut down after this stage. The handle is left unreleased
			// (the process is ending) rather than given to nothing.
			REX::WARN("ExitTexture: shutting down; the texture database is already gone: the Pip-Boy light texture's handle is dropped");
			return;
		}
		if (releaseEntry(entry)) {
			queueRelease(db + RELEASE_LIST, entry);
		}
		REX::INFO("ExitTexture: shutting down; let go of the Pip-Boy light texture's handle while the texture database is there");
	}
}
