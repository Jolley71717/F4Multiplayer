#pragma once

#include "game/SavedIds.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// What the mod keeps in a save's co-save: a record for each part that has something to keep. A part's record is one row
// here (src/SaveRecords.cpp has the rows), with all it takes to write it, read it and forget it, and the three walks below
// are the only code that does so. A record that is not read, or a part that throws, is said in the log and leaves the
// others as they are. Kept free of the game, so the tests can write a save and read it back.
namespace SaveTable
{
	using SavedIds::ToOurs;
	using Bytes = std::vector<std::uint8_t>;

	struct Saved
	{
		Bytes         bytes;        // none: nothing to keep, and no record is written
		std::uint32_t version = 0;  // 0: the row's newest
	};

	struct Row
	{
		std::uint32_t    tag = 0;  // four letters. A tag is never used again for anything else: old saves hold it
		std::string_view name;     // for the log
		std::uint32_t    oldest = 0;  // the versions read
		std::uint32_t    newest = 0;
		std::size_t      shortest = 0;  // the lengths read
		std::size_t      longest = 0;
		bool             kept = false;  // of the items shared between players: kept outside the saves too, for one made without the mod (SaveHistory)

		Saved (*save)() = nullptr;
		// a_toOurs makes a form id of the save's one of this load order's. A record that holds any must use it.
		void (*load)(std::uint32_t a_version, const Bytes& a_bytes, const ToOurs& a_toOurs) = nullptr;
		void (*revert)() = nullptr;  // before each load and new game: what the last one had is forgotten
		void (*unread)() = nullptr;  // the save has one and it can't be read, or its load threw. None: as if it had none
	};

	enum class Say
	{
		kWarn,
		kError,
	};

	inline std::string TagName(std::uint32_t a_tag)
	{
		std::string out;
		for (int shift = 24; shift >= 0; shift -= 8) {
			const auto letter = static_cast<char>((a_tag >> shift) & 0xFF);
			out += letter >= ' ' && letter <= '~' ? letter : '?';
		}
		return out;
	}

	// a_work, with what it throws said and kept from the other rows. False: it threw.
	template <class Work, class Log>
	bool Try(const Row& a_row, std::string_view a_doing, Log&& a_log, Work&& a_work)
	{
		try {
			a_work();
			return true;
		} catch (const std::exception& e) {
			a_log(Say::kError, std::format("{} {} ({}): {}", a_doing, a_row.name, TagName(a_row.tag), e.what()));
		} catch (...) {
			a_log(Say::kError, std::format("{} {} ({}): an unknown exception", a_doing, a_row.name, TagName(a_row.tag)));
		}
		return false;
	}

	inline const Row* Find(std::span<const Row> a_rows, std::uint32_t a_tag)
	{
		for (const auto& row : a_rows) {
			if (row.tag == a_tag) {
				return &row;
			}
		}
		return nullptr;
	}

	// a_bytes to the row's part. a_length: as the save says it, more than the bytes in one cut short. False: not read, which
	// the part is told if it asks to be.
	template <class Log>
	bool Give(const Row& a_row, std::uint32_t a_version, const Bytes& a_bytes, std::size_t a_length, const ToOurs& a_toOurs, Log&& a_log)
	{
		bool read = false;
		if (a_length == 0) {
			a_log(Say::kWarn, std::format("loading {} ({}): it could not be written when the game was saved, left out", a_row.name, TagName(a_row.tag)));
		} else if (a_version < a_row.oldest || a_version > a_row.newest || a_length < a_row.shortest || a_length > a_row.longest) {
			a_log(Say::kWarn, std::format("loading {} ({}): version {} with {} bytes can't be read, left out", a_row.name, TagName(a_row.tag), a_version, a_length));
		} else if (a_bytes.size() != a_length) {
			a_log(Say::kWarn, std::format("loading {} ({}): the save ends inside it, left out", a_row.name, TagName(a_row.tag)));
		} else {
			read = Try(a_row, "loading", a_log, [&] { a_row.load(a_version, a_bytes, a_toOurs); });
		}
		if (!read && a_row.unread) {
			Try(a_row, "loading", a_log, [&] { a_row.unread(); });
		}
		return read;
	}

	// a_file: F4SE's SerializationInterface, or a test's. a_keep: told each record of a kept row the save holds (its tag,
	// version and bytes).
	// A kept row that throws leaves a record with no bytes. Without one the load would take the save, which the other kept rows
	// say was made with the mod, for one with nothing to say of it: a missing CONT reads as "no session", and its container
	// changes would be made twice. No row writes an empty record otherwise.
	template <class File, class Log, class Keep>
	void Save(std::span<const Row> a_rows, const File& a_file, Log&& a_log, Keep&& a_keep)
	{
		for (const auto& row : a_rows) {
			Saved      saved;
			const bool made = Try(row, "saving", a_log, [&] { saved = row.save(); });
			if (!made && row.kept) {
				Try(row, "saving", a_log, [&] {
					if (!a_file.OpenRecord(row.tag, row.newest)) {
						a_log(Say::kError, std::format("saving {} ({}): F4SE did not take it", row.name, TagName(row.tag)));
					}
				});
				if (row.unread) {
					Try(row, "keeping", a_log, [&] { a_keep(row.tag, row.newest, Bytes{}); });  // as a load of it would
				}
			}
			if (!made) {
				continue;
			}
			Try(row, "saving", a_log, [&] {
				if (saved.bytes.empty()) {
					return;
				}
				const auto version = saved.version != 0 ? saved.version : row.newest;
				if (saved.bytes.size() < row.shortest || saved.bytes.size() > row.longest || version < row.oldest || version > row.newest) {
					// Written all the same: it is what there is, and another version of the mod may read it.
					a_log(Say::kError, std::format("saving {} ({}): version {} with {} bytes is more than a load reads", row.name, TagName(row.tag), version, saved.bytes.size()));
				}
				if (!a_file.OpenRecord(row.tag, version) || !a_file.WriteRecordData(saved.bytes.data(), static_cast<std::uint32_t>(saved.bytes.size()))) {
					a_log(Say::kError, std::format("saving {} ({}): F4SE did not take it", row.name, TagName(row.tag)));
				}
			});
			if (row.kept && !saved.bytes.empty()) {  // after the save's own: a throw here costs it nothing
				Try(row, "keeping", a_log, [&] { a_keep(row.tag, saved.version != 0 ? saved.version : row.newest, saved.bytes); });
			}
		}
	}

	template <class File, class Log, class Keep>
	void Load(std::span<const Row> a_rows, const File& a_file, Log&& a_log, Keep&& a_keep)
	{
		const ToOurs  toOurs = [&](std::uint32_t a_id) { return a_file.ResolveFormID(a_id); };
		std::uint32_t tag = 0;
		std::uint32_t version = 0;
		std::uint32_t length = 0;
		while (a_file.GetNextRecordInfo(tag, version, length)) {
			const auto row = Find(a_rows, tag);
			if (!row) {
				a_log(Say::kWarn, std::format("loading: this version of the mod knows no record {} ({} bytes), left out", TagName(tag), length));
				continue;
			}
			Bytes bytes;
			Try(*row, "loading", a_log, [&] {
				if (length <= row->longest) {
					bytes.resize(length);
					bytes.resize(a_file.ReadRecordData(bytes.data(), length));
				}
			});
			const bool read = Give(*row, version, bytes, length, toOurs, a_log);
			// One that can't be read, of a part that minds, is something the save says too: it was made with the mod, and what an
			// earlier save said is not put back over it.
			if (row->kept && (read || row->unread)) {
				a_keep(tag, version, bytes.size() == length ? bytes : Bytes{});
			}
		}
	}

	// A record kept outside the saves, given to its part as if the loaded save held it.
	template <class Log>
	void PutBack(std::span<const Row> a_rows, std::uint32_t a_tag, std::uint32_t a_version, const Bytes& a_bytes, const ToOurs& a_toOurs, Log&& a_log)
	{
		if (const auto row = Find(a_rows, a_tag); row && row->kept) {
			Give(*row, a_version, a_bytes, a_bytes.size(), a_toOurs, a_log);
		}
	}

	template <class Log>
	void Revert(std::span<const Row> a_rows, Log&& a_log)
	{
		for (auto row = a_rows.begin(); row != a_rows.end(); ++row) {
			bool done = false;  // two records of one part share its revert
			for (auto before = a_rows.begin(); before != row; ++before) {
				done = done || before->revert == row->revert;
			}
			if (!done) {
				Try(*row, "forgetting", a_log, [&] { row->revert(); });
			}
		}
	}

	// Whether every row has all it takes, under a tag of its own. The build stops when one hasn't (SaveRecords.cpp).
	constexpr bool Whole(std::span<const Row> a_rows)
	{
		for (std::size_t i = 0; i < a_rows.size(); ++i) {
			const auto& row = a_rows[i];
			if (row.tag == 0 || row.name.empty() || !row.save || !row.load || !row.revert || row.oldest == 0 || row.oldest > row.newest || row.longest == 0 || row.shortest > row.longest) {
				return false;
			}
			for (std::size_t before = 0; before < i; ++before) {
				if (a_rows[before].tag == row.tag) {
					return false;
				}
			}
		}
		return true;
	}
}
