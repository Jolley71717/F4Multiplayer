#pragma once

#include "AliasPieces.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

// A friend's game puts its copies of the host's built pieces into the aliases that hold those pieces in the host's game
// (common/AliasPieces.h), and takes each out again before it can stay behind.
//
// - Filled only once the copy stands, and only an alias that is empty or whose reference is gone: never one that holds
//   something of this player's own.
// - Cleared as the copy goes, as the host's alias lets go of the piece, as the session ends, and for each save. Only if it
//   still holds that very copy: what a script of this game put there meanwhile stays.
// - An alias the game can't leave empty is never filled: it could not be cleared.
// - The engine takes neither while the quest starts or stops. A fill waits; a clear is asked again at each look, out of the
//   session too. What a save holds all the same is in its record, and is cleared after a load of it.
//
// Kept free of the game so it can be tested: tests/AliasFillsTests.cpp.
namespace AliasFills
{
	using AliasPieces::Alias;
	using AliasPieces::Piece;

	// What an alias holds here.
	struct Holds
	{
		enum class What : std::uint8_t
		{
			kNoAlias,  // no such quest, or no such alias of one reference
			kNothing,
			kGone,  // a reference that is deleted, or none any more
			kRef,
		};

		What          what = What::kNoAlias;
		std::uint32_t ref = 0;           // kRef, and kGone while it can still be named
		bool          optional = false;  // the game can leave it empty
	};

	constexpr std::size_t   MAX_SAVED = 256;
	constexpr std::uint16_t RECORD_VERSION = 1;

	struct Saved
	{
		std::uint32_t quest = 0, alias = 0;
		std::uint32_t copy = 0;  // made at run time

		friend auto operator<=>(const Saved&, const Saved&) = default;
	};

	// An Engine is what the game answers and does:
	//   Holds         Look(const Alias&)
	//   std::uint32_t CopyOf(const Piece&)      our copy of the piece, 0 if none
	//   bool          Stands(std::uint32_t)     that copy is in the world now
	//   bool          Fill(const Alias&, std::uint32_t)   false: not taken now
	//   bool          Empty(const Alias&)       the same
	class Keeper
	{
	public:
		void Told(const Protocol::AliasPiece& a_msg) { _told.Take(a_msg); }

		// a_mayFill: a friend in a session whose hooks stand, no save under way.
		template <class Engine>
		void Look(Engine& a_engine, bool a_mayFill)
		{
			for (auto it = _ours.begin(); it != _ours.end();) {
				const auto told = _told.Held().find(it->first);
				const bool wanted = a_mayFill && told != _told.Held().end() && a_engine.CopyOf(told->second) == it->second;
				it = wanted || !LetGo(a_engine, it->first, it->second) ? std::next(it) : _ours.erase(it);
			}
			std::erase_if(_loaded, [&](const Saved& a_saved) { return LetGo(a_engine, { a_saved.quest, a_saved.alias }, a_saved.copy); });
			if (!a_mayFill) {
				return;
			}
			for (const auto& [alias, piece] : _told.Held()) {
				const auto copy = a_engine.CopyOf(piece);
				const auto holds = a_engine.Look(alias);
				if (copy == 0 || holds.what == Holds::What::kNoAlias) {
					continue;
				}
				if (holds.what == Holds::What::kRef) {
					// Our copy: put there by us, or by a script of this game when the piece was this player's. Either way it goes with
					// the copy. Anything else is this player's own, in our copy's place if ours was there.
					if (holds.ref == copy) {
						_ours[alias] = copy;
					} else {
						_ours.erase(alias);
					}
					continue;
				}
				if (!a_engine.Stands(copy)) {
					continue;
				}
				if (!holds.optional) {
					_never.insert(alias);
					continue;
				}
				if (a_engine.Fill(alias, copy)) {
					_ours[alias] = copy;
					++filled;
				}
			}
		}

		// The copy is about to be deleted.
		template <class Engine>
		void Goes(Engine& a_engine, std::uint32_t a_copy)
		{
			std::erase_if(_ours, [&](const auto& a_ours) { return a_ours.second == a_copy && LetGo(a_engine, a_ours.first, a_copy); });
			std::erase_if(_loaded, [&](const Saved& a_saved) { return a_saved.copy == a_copy && LetGo(a_engine, { a_saved.quest, a_saved.alias }, a_copy); });
		}

		// The save's record, and every alias of ours emptied for it: filled again by the next look. What couldn't be emptied is
		// the record's to clear after a load.
		template <class Engine>
		std::vector<Saved> BeforeSave(Engine& a_engine)
		{
			std::vector<Saved> saved{ _loaded };
			for (const auto& [alias, copy] : _ours) {
				saved.push_back({ alias.first, alias.second, copy });
			}
			std::erase_if(_ours, [&](const auto& a_ours) { return LetGo(a_engine, a_ours.first, a_ours.second); });
			std::ranges::sort(saved);
			const auto twice = std::ranges::unique(saved);
			saved.erase(twice.begin(), twice.end());
			if (saved.size() > MAX_SAVED) {
				saved.resize(MAX_SAVED);
			}
			return saved;
		}

		// Out of the session: nothing is told any more. What is ours goes at once, or at the next look that can.
		template <class Engine>
		void Left(Engine& a_engine)
		{
			_told.Clear();
			Look(a_engine, false);
		}

		// Another world: nothing of the one before is there. a_saved: what the loaded save's record names.
		void Loaded(std::vector<Saved> a_saved)
		{
			_ours.clear();
			_loaded = std::move(a_saved);
		}

		[[nodiscard]] const std::map<Alias, std::uint32_t>& Ours() const { return _ours; }
		[[nodiscard]] const std::vector<Saved>&             Waiting() const { return _loaded; }
		[[nodiscard]] const std::set<Alias>&                Never() const { return _never; }  // told, but can't be left empty: not filled
		[[nodiscard]] bool                                  Idle() const { return _told.Held().empty() && _ours.empty() && _loaded.empty(); }

		std::uint32_t filled = 0, emptied = 0;

	private:
		// Whether nothing of ours is left there: emptied now, or something else holds it.
		template <class Engine>
		bool LetGo(Engine& a_engine, const Alias& a_alias, std::uint32_t a_copy)
		{
			const auto holds = a_engine.Look(a_alias);
			if (holds.ref != a_copy || holds.what == Holds::What::kNoAlias || holds.what == Holds::What::kNothing) {
				return true;
			}
			if (!holds.optional) {
				return true;  // never by us
			}
			if (!a_engine.Empty(a_alias)) {
				return false;
			}
			++emptied;
			return true;
		}

		AliasPieces::Book              _told;
		std::map<Alias, std::uint32_t> _ours;    // our copy in each
		std::vector<Saved>             _loaded;  // the loaded save's, not seen to yet
		std::set<Alias>                _never;
	};

	// The bytes of a save's record: the version, the count, then each entry; nothing when there is none.
	inline std::vector<std::uint8_t> Encode(std::span<const Saved> a_saved)
	{
		std::vector<std::uint8_t> out;
		if (a_saved.empty()) {
			return out;
		}
		const auto put = [&](const auto& a_value) {
			const auto* bytes = reinterpret_cast<const std::uint8_t*>(&a_value);
			out.insert(out.end(), bytes, bytes + sizeof(a_value));
		};
		const auto count = (std::min)(a_saved.size(), MAX_SAVED);
		put(RECORD_VERSION);
		put(static_cast<std::uint32_t>(count));
		for (const auto& saved : a_saved.first(count)) {
			put(saved.quest);
			put(saved.alias);
			put(saved.copy);
		}
		return out;
	}

	inline std::optional<std::vector<Saved>> Decode(std::span<const std::uint8_t> a_bytes)
	{
		std::uint16_t  version = 0;
		std::uint32_t  count = 0;
		constexpr auto HEAD = sizeof(version) + sizeof(count);
		constexpr auto EACH = 3 * sizeof(std::uint32_t);
		if (a_bytes.size() < HEAD) {
			return std::nullopt;
		}
		std::memcpy(&version, a_bytes.data(), sizeof(version));
		std::memcpy(&count, a_bytes.data() + sizeof(version), sizeof(count));
		if (version != RECORD_VERSION || count == 0 || count > MAX_SAVED || a_bytes.size() != HEAD + std::size_t{ count } * EACH) {
			return std::nullopt;
		}
		std::vector<Saved> out(count);
		for (std::size_t i = 0; i < count; ++i) {
			const auto at = a_bytes.data() + HEAD + i * EACH;
			std::memcpy(&out[i].quest, at, sizeof(std::uint32_t));
			std::memcpy(&out[i].alias, at + 4, sizeof(std::uint32_t));
			std::memcpy(&out[i].copy, at + 8, sizeof(std::uint32_t));
			if (out[i].quest == 0 || (out[i].copy >> 24) != 0xFF) {
				return std::nullopt;
			}
		}
		return out;
	}
}
