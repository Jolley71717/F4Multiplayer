#pragma once

#include "Protocol.h"
#include "game/GearStacks.h"
#include "game/GearWire.h"
#include "game/LootSync.h"
#include "game/SavedIds.h"
#include "game/StashWorld.h"
#include "game/StorageRecord.h"
#include "game/StorageView.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

// What a save keeps of the weapons and armor in shared storage, in a co-save record of its own ('STGR'), written only when there is
// some. In the running game each kind has a number (GearWire.h) that means nothing in the next one, so the record has the kinds
// themselves and everything in it names them by their place there. The other records of shared storage ('CONT', 'SHAR', 'STOR', 'STSH')
// are written without any, byte for byte as with weapons and armor off: a build that doesn't know this one leaves it out and reads
// what they have of ammo and the rest.
//
// Kept free of the game so it can be tested (tests/GearRecordTests.cpp).
//
// Version 1, each list after its length (4 bytes): the kinds (base, template, mods, condition, name); the session of our unanswered
// moves (8 bytes), those (their place among all of them, container, kind, count), our stash on its way into the pile, and what the pile's
// changes did here (as in StorageRecord.h); the session of the container changes (8 bytes) and those that wait (index, container, kind,
// count, flags); what waits for its container, and what the session put into our copies, with their session (as in StashWorld.h); what
// refused moves still owe our player (kind, 8 bytes of count).
namespace GearRecord
{
	inline constexpr std::uint32_t VERSION = 1;

	using PileStash = StorageView::PileStash;
	using Entry = GearStacks::Entry;

	struct Unanswered
	{
		std::uint32_t             place = 0;  // among all our unanswered moves: they are settled in order
		Protocol::ContainerChange change;

		bool operator==(const Unanswered&) const = default;
	};

	// Items are our game's inner numbers here; Encode and Decode go between those and the kinds.
	struct Record
	{
		std::uint64_t                                      session = 0;
		std::vector<Unanswered>                            unanswered;
		std::vector<PileStash::Stack>                      onWay;
		std::map<PileStash::Key, PileStash::Balance>       balances;
		std::uint64_t                                      lootSession = 0;
		std::vector<LootSync::Pending>                     waiting;
		std::map<StashWorld::Key, std::int64_t>            later;
		std::map<StashWorld::Key, StashWorld::Mirrored::Count> mirrored;
		std::uint64_t                                      mirroredSession = 0;
		std::map<std::uint32_t, std::int64_t>              hands;

		[[nodiscard]] bool Empty() const
		{
			return unanswered.empty() && onWay.empty() && balances.empty() && waiting.empty() && later.empty() && mirrored.empty() && hands.empty();
		}
	};

	inline constexpr std::size_t MAX_ENTRY = 4 + 2 + 1 + 6 * Protocol::MAX_ITEM_MODS + 2 + 2 + Protocol::MAX_ITEM_NAME_LENGTH;
	inline constexpr std::size_t MAX_LENGTH = 9 * 4 + 3 * 8 + MAX_ENTRY * Protocol::MAX_GEAR_NUMBERS + 16 * StorageView::MAX_IN_FLIGHT + 12 * PileStash::MAX_ON_WAY + 20 * PileStash::MAX_BALANCES +
	                                          17 * LootSync::Loot::MAX_PENDING + 16 * StashWorld::MAX_WAITING + 32 * StashWorld::Mirrored::MAX + 12 * Protocol::MAX_GEAR_NUMBERS;

	namespace detail
	{
		// The weapons and armor of a map out of it, by a_item(key).
		template <class Map, class ItemOf>
		void Split(Map& a_from, Map& a_to, ItemOf a_item)
		{
			for (auto it = a_from.begin(); it != a_from.end();) {
				if (Protocol::IsGearNumber(a_item(it->first))) {
					a_to.insert(a_from.extract(it++));
				} else {
					++it;
				}
			}
		}
		inline constexpr auto ITEM = [](const auto& a_key) { return a_key.second; };
	}

	// ---- out of what the other records are written from -------------------------------------------------------

	inline void Split(StorageRecord::Record& a_storage, Record& a_out)
	{
		a_out.session = a_storage.session;
		std::vector<Protocol::ContainerChange> rest;
		for (std::size_t i = 0; i < a_storage.unanswered.size(); ++i) {
			const auto& change = a_storage.unanswered[i];
			if (Protocol::IsGearNumber(change.item)) {
				a_out.unanswered.push_back({ static_cast<std::uint32_t>(i), change });
			} else {
				rest.push_back(change);
			}
		}
		a_storage.unanswered = std::move(rest);
		std::vector<PileStash::Stack> onWay;
		for (const auto& stack : a_storage.pile.onWay) {
			(Protocol::IsGearNumber(stack.item) ? a_out.onWay : onWay).push_back(stack);
		}
		a_storage.pile.onWay = std::move(onWay);
		detail::Split(a_storage.pile.balances, a_out.balances, detail::ITEM);
	}

	inline void Split(StashWorld::Record& a_world, Record& a_out)
	{
		detail::Split(a_world.waiting, a_out.later, detail::ITEM);
		detail::Split(a_world.mirrored, a_out.mirrored, detail::ITEM);
		a_out.mirroredSession = a_world.mirroredSession;
	}

	[[nodiscard]] inline std::vector<LootSync::Pending> Split(const std::vector<LootSync::Pending>& a_waiting, Record* a_out)
	{
		std::vector<LootSync::Pending> rest;
		for (const auto& entry : a_waiting) {
			if (!Protocol::IsGearNumber(entry.change.item)) {
				rest.push_back(entry);
			} else if (a_out) {
				a_out->waiting.push_back(entry);
			}
		}
		return rest;
	}

	// ---- and back, once all the records of a save are read -----------------------------------------------------

	inline void Join(const Record& a_record, StorageRecord::Record& a_storage)
	{
		if (a_record.unanswered.empty() && a_record.onWay.empty() && a_record.balances.empty()) {
			return;
		}
		if (a_storage.session == 0) {
			a_storage.session = a_record.session;  // there was nothing but this
		} else if (a_storage.session != a_record.session) {
			return;
		}
		for (const auto& move : a_record.unanswered) {
			const auto at = (std::min<std::size_t>)(move.place, a_storage.unanswered.size());
			a_storage.unanswered.insert(a_storage.unanswered.begin() + static_cast<std::ptrdiff_t>(at), move.change);
		}
		a_storage.pile.onWay.insert(a_storage.pile.onWay.end(), a_record.onWay.begin(), a_record.onWay.end());
		a_storage.pile.balances.insert(a_record.balances.begin(), a_record.balances.end());
		a_storage.pile.counted = a_storage.pile.counted || !a_record.onWay.empty() || !a_record.balances.empty();
	}

	inline void Join(const Record& a_record, StashWorld::Later& a_later, StashWorld::Mirrored& a_mirrored)
	{
		if (!a_record.later.empty()) {
			auto waiting = a_later.Waiting();
			waiting.insert(a_record.later.begin(), a_record.later.end());
			a_later.Set(std::move(waiting));
		}
		if (!a_record.mirrored.empty()) {
			auto       counts = a_mirrored.All();
			const auto session = counts.empty() ? a_record.mirroredSession : a_mirrored.Session();
			for (const auto& [key, count] : a_record.mirrored) {
				counts.emplace(key, session == a_record.mirroredSession ? count : StashWorld::Mirrored::Count{ .there = count.there });
			}
			a_mirrored.Set(std::move(counts), session);
		}
	}

	// ---- the bytes ------------------------------------------------------------------------------------------------

	// Nothing for none: no record is written.
	[[nodiscard]] inline std::vector<std::uint8_t> Encode(const Record& a_record, const GearWire::Wire& a_wire)
	{
		std::vector<std::uint8_t> out;
		if (a_record.Empty()) {
			return out;
		}
		std::map<std::uint32_t, std::uint32_t> places;  // inner number -> its kind's place, from 0
		std::vector<const Entry*>              kinds;
		const auto                             place = [&](std::uint32_t a_item) -> std::optional<std::uint32_t> {
			if (const auto it = places.find(a_item); it != places.end()) {
				return it->second;
			}
			const auto kind = a_wire.Find(a_item);
			if (!kind) {
				return std::nullopt;
			}
			kinds.push_back(kind);
			return places.emplace(a_item, static_cast<std::uint32_t>(kinds.size() - 1)).first->second;
		};
		const auto put = [](std::vector<std::uint8_t>& a_to, const auto& a_value) {
			const auto at = a_to.size();
			a_to.resize(at + sizeof(a_value));
			std::memcpy(a_to.data() + at, &a_value, sizeof(a_value));
		};

		std::vector<std::uint8_t> lists;
		// Each list's length first; an entry of a number that stands for nothing isn't one.
		const auto list = [&](const auto& a_entries, auto a_item, auto a_write) {
			std::uint32_t             count = 0;
			std::vector<std::uint8_t> bytes;
			for (const auto& entry : a_entries) {
				if (const auto kind = place(a_item(entry))) {
					a_write(bytes, entry, *kind);
					++count;
				}
			}
			put(lists, count);
			lists.insert(lists.end(), bytes.begin(), bytes.end());
		};
		const auto keyed = [](const auto& a_entry) { return a_entry.first.second; };

		put(lists, a_record.session);
		list(a_record.unanswered, [](const auto& a_move) { return a_move.change.item; }, [&](auto& a_to, const auto& a_move, std::uint32_t a_kind) {
			put(a_to, a_move.place);
			put(a_to, a_move.change.container);
			put(a_to, a_kind);
			put(a_to, a_move.change.count);
		});
		list(a_record.onWay, [](const auto& a_stack) { return a_stack.item; }, [&](auto& a_to, const auto& a_stack, std::uint32_t a_kind) {
			put(a_to, a_stack.container);
			put(a_to, a_kind);
			put(a_to, a_stack.count);
		});
		list(a_record.balances, keyed, [&](auto& a_to, const auto& a_entry, std::uint32_t a_kind) {
			put(a_to, a_entry.first.first);
			put(a_to, a_kind);
			put(a_to, a_entry.second.in);
			put(a_to, a_entry.second.owed);
		});
		put(lists, a_record.lootSession);
		list(a_record.waiting, [](const auto& a_entry) { return a_entry.change.item; }, [&](auto& a_to, const auto& a_entry, std::uint32_t a_kind) {
			put(a_to, a_entry.index);
			put(a_to, a_entry.change.container);
			put(a_to, a_kind);
			put(a_to, a_entry.change.count);
			put(a_to, static_cast<std::uint8_t>((a_entry.ownShare ? 1 : 0) | (a_entry.apart ? 2 : 0)));
		});
		list(a_record.later, keyed, [&](auto& a_to, const auto& a_entry, std::uint32_t a_kind) {
			put(a_to, a_entry.first.first);
			put(a_to, a_kind);
			put(a_to, a_entry.second);
		});
		list(a_record.mirrored, keyed, [&](auto& a_to, const auto& a_entry, std::uint32_t a_kind) {
			put(a_to, a_entry.first.first);
			put(a_to, a_kind);
			put(a_to, a_entry.second.there);
			put(a_to, a_entry.second.ours);
			put(a_to, a_entry.second.now);
		});
		put(lists, a_record.mirroredSession);
		list(a_record.hands, [](const auto& a_entry) { return a_entry.first; }, [&](auto& a_to, const auto& a_entry, std::uint32_t a_kind) {
			put(a_to, a_kind);
			put(a_to, a_entry.second);
		});

		put(out, static_cast<std::uint32_t>(kinds.size()));
		for (const auto kind : kinds) {
			put(out, kind->base);
			put(out, kind->templateIndex);
			put(out, static_cast<std::uint8_t>(kind->mods.size()));
			for (const auto& mod : kind->mods) {
				put(out, mod.mod);
				put(out, mod.index);
				put(out, mod.rank);
			}
			put(out, kind->percent);
			put(out, static_cast<std::uint16_t>(kind->name.size()));
			out.insert(out.end(), kind->name.begin(), kind->name.end());
		}
		out.insert(out.end(), lists.begin(), lists.end());
		return out;
	}

	struct Read
	{
		Record      record;
		std::size_t gone = 0;  // entries of a mod that isn't here any more, or that there is no number for: left out
	};

	// None for one that doesn't read whole. Each kind gets its number of this game.
	[[nodiscard]] inline std::optional<Read> Decode(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes, const SavedIds::ToOurs& a_toOurs, GearWire::Wire& a_wire)
	{
		bool       ok = a_version == VERSION;
		const auto get = [&](auto& a_value) {
			if (!ok || a_bytes.size() < sizeof(a_value)) {
				ok = false;
				return;
			}
			std::memcpy(&a_value, a_bytes.data(), sizeof(a_value));
			a_bytes = a_bytes.subspan(sizeof(a_value));
		};
		const auto counted = [&](std::size_t a_most, std::size_t a_size) {
			std::uint32_t count = 0;
			get(count);
			ok = ok && count <= a_most && a_bytes.size() >= count * a_size;
			return ok ? count : 0;
		};

		std::vector<Entry> kinds;
		for (auto i = counted(Protocol::MAX_GEAR_NUMBERS, 11); ok && i > 0; --i) {
			Entry         kind;
			std::uint8_t  mods = 0;
			std::uint16_t length = 0;
			get(kind.base);
			get(kind.templateIndex);
			get(mods);
			ok = ok && mods <= Protocol::MAX_ITEM_MODS;
			for (std::uint8_t m = 0; ok && m < mods; ++m) {
				Protocol::ItemMod mod;
				get(mod.mod);
				get(mod.index);
				get(mod.rank);
				kind.mods.push_back(mod);
			}
			get(kind.percent);
			get(length);
			if (!ok || length > Protocol::MAX_ITEM_NAME_LENGTH || a_bytes.size() < length) {
				return std::nullopt;
			}
			kind.name.assign(a_bytes.begin(), a_bytes.begin() + length);
			a_bytes = a_bytes.subspan(length);
			kinds.push_back(std::move(kind));
		}
		if (!ok) {
			return std::nullopt;
		}

		Read                                      out;
		auto&                                     record = out.record;
		std::vector<std::optional<std::uint32_t>> numbers(kinds.size());  // given once the record has read whole
		// A kind's place stands in for its number until then.
		const auto kind = [&](std::uint32_t& a_place) {
			get(a_place);
			ok = ok && a_place < kinds.size();
		};
		const auto countOk = [&](std::int32_t a_count) { ok = ok && a_count != 0 && a_count >= -Protocol::MAX_ITEM_COUNT && a_count <= Protocol::MAX_ITEM_COUNT; };

		get(record.session);
		for (auto i = counted(StorageView::MAX_IN_FLIGHT, 16); ok && i > 0; --i) {
			Unanswered move;
			get(move.place);
			get(move.change.container);
			kind(move.change.item);
			get(move.change.count);
			countOk(move.change.count);
			record.unanswered.push_back(move);
		}
		for (auto i = counted(PileStash::MAX_ON_WAY, 12); ok && i > 0; --i) {
			PileStash::Stack stack;
			get(stack.container);
			kind(stack.item);
			get(stack.count);
			countOk(stack.count);
			ok = ok && stack.count > 0;
			record.onWay.push_back(stack);
		}
		for (auto i = counted(PileStash::MAX_BALANCES, 20); ok && i > 0; --i) {
			PileStash::Key     key;
			PileStash::Balance balance;
			get(key.first);
			kind(key.second);
			get(balance.in);
			get(balance.owed);
			ok = ok && Protocol::IsPileSum(balance.in) && balance.owed >= 0 && balance.owed <= Protocol::MAX_ITEM_COUNT && record.balances.emplace(key, balance).second;
		}
		get(record.lootSession);
		for (auto i = counted(LootSync::Loot::MAX_PENDING, 17); ok && i > 0; --i) {
			LootSync::Pending entry{};
			std::uint8_t      flags = 0;
			get(entry.index);
			get(entry.change.container);
			kind(entry.change.item);
			get(entry.change.count);
			get(flags);
			countOk(entry.change.count);
			entry.ownShare = (flags & 1) != 0;
			entry.apart = (flags & 2) != 0;
			record.waiting.push_back(entry);
		}
		for (auto i = counted(StashWorld::MAX_WAITING, 16); ok && i > 0; --i) {
			StashWorld::Key key;
			std::int64_t    count = 0;
			get(key.first);
			kind(key.second);
			get(count);
			ok = ok && count != 0 && Protocol::IsPileSum(count) && record.later.emplace(key, count).second;
		}
		for (auto i = counted(StashWorld::Mirrored::MAX, 32); ok && i > 0; --i) {
			StashWorld::Key             key;
			StashWorld::Mirrored::Count count;
			get(key.first);
			kind(key.second);
			get(count.there);
			get(count.ours);
			get(count.now);
			ok = ok && std::ranges::none_of(std::array{ count.there, count.ours, count.now }, [](std::int64_t a_n) { return a_n < 0 || a_n > Protocol::MAX_PILE_COUNT; }) &&
			     record.mirrored.emplace(key, count).second;
		}
		get(record.mirroredSession);
		for (auto i = counted(Protocol::MAX_GEAR_NUMBERS, 12); ok && i > 0; --i) {
			std::uint32_t item = 0;
			std::int64_t  count = 0;
			kind(item);
			get(count);
			ok = ok && count != 0 && Protocol::IsPileSum(count) && record.hands.emplace(item, count).second;
		}
		if (!ok || !a_bytes.empty()) {
			return std::nullopt;
		}

		for (std::size_t i = 0; i < kinds.size(); ++i) {
			auto& entry = kinds[i];
			bool  here = SavedIds::Take(entry.base, a_toOurs);
			for (auto& mod : entry.mods) {
				here = here && SavedIds::Take(mod.mod, a_toOurs);  // without one of its mods it would be another gun
			}
			if (const auto number = here ? a_wire.Number(entry) : 0; number != 0) {
				numbers[i] = number;
			}
		}
		const auto ours = [&](std::uint32_t& a_container, std::uint32_t& a_kind) {
			const auto number = numbers[a_kind];
			a_kind = number.value_or(0);
			return number && SavedIds::Take(a_container, a_toOurs);
		};
		out.gone += SavedIds::TakeEach(record.unanswered, [&](auto& a_move) { return ours(a_move.change.container, a_move.change.item); });
		out.gone += SavedIds::TakeEach(record.onWay, [&](auto& a_stack) { return ours(a_stack.container, a_stack.item); });
		out.gone += SavedIds::TakeEach(record.waiting, [&](auto& a_entry) { return ours(a_entry.change.container, a_entry.change.item); });
		const auto keys = [&](auto& a_map) {
			std::remove_reference_t<decltype(a_map)> taken;
			for (const auto& [saved, value] : a_map) {
				auto key = saved;
				if (!ours(key.first, key.second) || !taken.emplace(key, value).second) {
					++out.gone;
				}
			}
			a_map = std::move(taken);
		};
		keys(record.balances);
		keys(record.later);
		keys(record.mirrored);
		std::map<std::uint32_t, std::int64_t> hands;
		for (const auto& [item, count] : record.hands) {
			if (const auto number = numbers[item]) {
				hands[*number] += count;
			} else {
				++out.gone;
			}
		}
		record.hands = std::move(hands);
		return out;
	}
}
