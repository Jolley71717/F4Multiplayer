#pragma once

#include "IdentityBinding.h"
#include "IniFile.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <ios>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

// The player id files (F4Multiplayer_player.id and its like, net/Identity.h) read, or made when there are none: the file
// work of Identity::Get, with no game in it, so the tests run it on real files.
//
// A file holds an identity on its first line, 16 hexadecimal digits: all there was up to 0.35, and all those versions
// read. The second line says whose it is: a salt of the file's own and the Steam account's hash under it
// (IdentityBinding::Hash), never the account itself. A file with no such line is nobody's yet.
namespace IdentityFile
{
	enum class Kept
	{
		Read,        // the file's identity
		Created,     // there was none (or it held no identity): a new one, written as the file
		NotCreated,  // a new one that could not be written: it holds for this run of the game
		Unreadable,  // the file is there and can't be read now: left as it is, and a new one holds for this run
		Claimed,     // the file's identity, which was nobody's: the file now says it is this account's
		NotClaimed,  // the same, but the file couldn't be written: the next account to come may take it too
	};

	struct Loaded
	{
		std::uint64_t id = 0;
		Kept          what = Kept::Read;
	};

	// The identity a file's text holds (hexadecimal), 0 for none.
	[[nodiscard]] inline std::uint64_t Parse(const std::string& a_text)
	{
		std::uint64_t      id = 0;
		std::istringstream in{ a_text };
		return (in >> std::hex >> id) ? id : 0;
	}

	// How long a file that can't be read is given before the second try: a sync tool or a virus scan holds a
	// file for a moment, and the identity is read once, as a session starts, not in a frame.
	inline void WaitAMoment()
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(250));
	}

	// The identity in the file at a_path; with no file, or one that holds none, a new one (a_random(): 64 random bits,
	// asked again while it gives 0) written as the file. A file that is there but can't be read (another program
	// holds it) is tried once more after a_wait(); if it still can't be read it still holds the player's identity: a
	// new one written over it would be theirs for good, and every host's session would take them for a stranger from
	// then on. That file is left as it is, this run goes by a new identity, and the next start reads the file again.
	template <class Random, class Wait = void (*)()>
	[[nodiscard]] Loaded LoadOrCreate(const std::filesystem::path& a_path, Random&& a_random, Wait&& a_wait = WaitAMoment)
	{
		auto file = IniFile::ReadText(a_path);
		if (file.what == IniFile::Found::Unreadable) {
			a_wait();
			file = IniFile::ReadText(a_path);
		}
		if (file.what == IniFile::Found::Read) {
			if (const auto id = Parse(file.text)) {
				return { id, Kept::Read };
			}
		}
		std::uint64_t id = 0;
		while (id == 0) {
			id = a_random();
		}
		if (file.what == IniFile::Found::Unreadable) {
			return { id, Kept::Unreadable };
		}
		return { id, IniFile::WriteWhole(a_path, std::format("{:016x}", id)) ? Kept::Created : Kept::NotCreated };
	}

	// Whose a file is: a salt and the account's hash under it, both 0 for nobody's.
	struct Owner
	{
		std::uint64_t salt = 0;
		std::uint64_t hash = 0;

		[[nodiscard]] bool Nobody() const { return salt == 0 || hash == 0; }
		[[nodiscard]] bool Is(std::uint64_t a_account) const { return !Nobody() && IdentityBinding::Hash(salt, a_account) == hash; }
	};

	// The owner a file's text names. Anything but two whole numbers (a line cut short, say) names nobody: half a hash
	// would be no account's, and the file lost to all of them.
	[[nodiscard]] inline Owner OwnerOf(const std::string& a_text)
	{
		std::istringstream in{ a_text };
		std::string        id, salt, hash;
		if (!(in >> id >> salt >> hash) || salt.size() != 16 || hash.size() != 16 ||
			(salt + hash).find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
			return {};
		}
		return { Parse(salt), Parse(hash) };
	}

	[[nodiscard]] inline std::string TextOf(std::uint64_t a_id, std::uint64_t a_salt, std::uint64_t a_account)
	{
		return std::format("{:016x}\n{:016x} {:016x}\n", a_id, a_salt, IdentityBinding::Hash(a_salt, a_account));
	}

	// How many accounts of one Windows user have a file each. One more than that has a new identity in every run.
	inline constexpr std::size_t MOST_ACCOUNTS = 32;

	// F4Multiplayer_player.id, then F4Multiplayer_player2.id and so on.
	[[nodiscard]] inline std::filesystem::path PathOf(const std::filesystem::path& a_folder, std::size_t a_index)
	{
		return a_folder / (a_index == 0 ? std::string{ "F4Multiplayer_player.id" } : std::format("F4Multiplayer_player{}.id", a_index + 1));
	}

	// The identity of a Steam account (0: played without Steam, which goes by the first file as it always did):
	// - the one in the file that names the account;
	// - else the one in the first file that names nobody, which names the account from then on. After the update that is
	//   the file there was, so the first account to play keeps its identity;
	// - else a new one, in a file of its own.
	// With no file that names the account and one that can't be read now, that one may be the account's: nothing is
	// written, and this run goes by a new identity, as LoadOrCreate does.
	template <class Random, class Wait = void (*)()>
	[[nodiscard]] Loaded LoadOrCreateFor(const std::filesystem::path& a_folder, std::uint64_t a_account, Random&& a_random, Wait&& a_wait = WaitAMoment)
	{
		if (a_account == 0) {
			return LoadOrCreate(PathOf(a_folder, 0), a_random, a_wait);
		}
		const auto fresh = [&] {
			std::uint64_t number = 0;
			while (number == 0) {
				number = a_random();
			}
			return number;
		};
		const auto write = [&](std::size_t a_index, std::uint64_t a_id) {
			return IniFile::WriteWhole(PathOf(a_folder, a_index), TextOf(a_id, fresh(), a_account));
		};
		struct Nobodys
		{
			std::size_t   index;
			std::uint64_t id;
		};
		std::optional<Nobodys>     nobodys;     // the first file with an identity that names nobody
		std::optional<std::size_t> room;        // the first name with no file, or with one that holds nothing of use
		bool                       waited = false;
		bool                       unreadable = false;
		for (std::size_t i = 0; i < MOST_ACCOUNTS; ++i) {
			auto file = IniFile::ReadText(PathOf(a_folder, i));
			if (file.what == IniFile::Found::Unreadable) {
				if (!std::exchange(waited, true)) {  // one moment for all of them
					a_wait();
				}
				file = IniFile::ReadText(PathOf(a_folder, i));
			}
			if (file.what == IniFile::Found::Unreadable) {
				unreadable = true;
				continue;
			}
			const auto id = file.what == IniFile::Found::Read ? Parse(file.text) : 0;
			const auto owner = file.what == IniFile::Found::Read ? OwnerOf(file.text) : Owner{};
			if (id != 0 && owner.Is(a_account)) {
				return { id, Kept::Read };
			}
			if (id != 0 && owner.Nobody() && !nobodys) {
				nobodys = Nobodys{ i, id };
			} else if (id == 0 && !room) {
				room = i;
			}
		}
		if (unreadable) {
			return { fresh(), Kept::Unreadable };
		}
		if (nobodys) {
			return { nobodys->id, write(nobodys->index, nobodys->id) ? Kept::Claimed : Kept::NotClaimed };
		}
		const auto id = fresh();
		return { id, room && write(*room, id) ? Kept::Created : Kept::NotCreated };
	}
}
