#include "net/Identity.h"

#include "net/IdentityFile.h"

#include <ShlObj.h>

#include <random>
#include <unordered_map>

// wingdi.h defines ERROR, which collides with REX::ERROR.
#undef ERROR

namespace Identity
{
	std::optional<std::filesystem::path> DataFolder()
	{
		PWSTR docs = nullptr;
		if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs))) {
			return std::nullopt;
		}
		std::filesystem::path path{ docs };
		CoTaskMemFree(docs);
		return path / "My Games" / "Fallout4" / "F4SE";
	}

	namespace
	{
		std::uint64_t Load(std::uint64_t a_account)
		{
			const auto folder = DataFolder();
			if (!folder) {
				return 0;
			}
			// The file work is IdentityFile::LoadOrCreateFor (game-free, which the tests run): a file that can't be read now
			// is never written over. The log names neither the folder, which holds the Windows user name, nor the account.
			std::random_device rd;
			const auto         loaded = IdentityFile::LoadOrCreateFor(*folder, a_account, [&] { return (static_cast<std::uint64_t>(rd()) << 32) | rd(); });
			switch (loaded.what) {
			case IdentityFile::Kept::Unreadable:
				REX::WARN("Identity: a player id file (F4Multiplayer_player*.id) can't be read right now; it is left as it is, and this run of the game uses an identity of its own");
				break;
			case IdentityFile::Kept::NotCreated:
				REX::WARN("Identity: couldn't write a player id file; this run of the game uses an identity of its own");
				break;
			case IdentityFile::Kept::NotClaimed:
				REX::WARN("Identity: couldn't write in the player id file whose it is; another Steam account on this PC may take it for its own");
				break;
			case IdentityFile::Kept::Claimed:
				REX::INFO("Identity: the player id file here is this Steam account's from now on");
				break;
			case IdentityFile::Kept::Created:
				REX::INFO("Identity: a new player id file is made{}", a_account != 0 ? " for this Steam account" : "");
				break;
			case IdentityFile::Kept::Read:
				break;
			}
			return loaded.id;
		}
	}

	std::uint64_t Get(std::uint64_t a_account)
	{
		static std::unordered_map<std::uint64_t, std::uint64_t> known;
		const auto                                              it = known.find(a_account);
		return it != known.end() ? it->second : known.emplace(a_account, Load(a_account)).first->second;
	}
}
