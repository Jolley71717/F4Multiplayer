#pragma once

#include "GearTable.h"
#include "Protocol.h"
#include "game/GearStacks.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// Weapons and armor in shared storage: the one place where the numbers our game counts them by become those of a message, and back.
//
// Inside our game a class (common/GearTable.h) has one number for as long as the game runs, whatever connection, session or world it
// is in: an inner number. The loot, the views, the stash and everything that waits to be sent count by those, as they count ammo by
// its form ID. A message has others: ours name a gun by what we called it on this connection (Protocol::OwnGearItem), the server's by
// the session's number (kGearTable). Session's SendOut and Receive translate here, as they do form IDs (common/FormTranslate.h).
//
// - A gun is named (kNameGear) right before the first message on the connection that has it. So what waited while the link was down is
//   named again as it leaves, whatever its gun was called before, and no name ever waits.
// - Our names start afresh with each hello, and only then, as the server's do: a hello that passes here is that moment. A load
//   keeps them.
// - The inner numbers mean nothing outside the running game: a save keeps the classes (GearStacks::Entry), never a number.
//
// Kept free of the game so it can be tested (tests/GearAtTheWireTests.cpp). The main thread's.
namespace GearWire
{
	using Packet = std::vector<std::uint8_t>;

	struct Counts
	{
		std::uint32_t named = 0;     // guns named to the server, on every connection
		std::uint32_t told = 0;      // numbers of the session's we were told
		std::uint32_t unnamed = 0;   // of ours, in messages: no number of ours, or our names are all given
		std::uint32_t unknown = 0;   // of the session's, in messages: never told, or of a mod we don't have
		std::uint32_t dropped = 0;   // messages of ours that didn't go for want of a name
	};

	struct Out
	{
		std::vector<Packet>   names;            // go first, in this order
		std::optional<Packet> packet;           // to send instead of the one asked about; none: that one, as it is
		bool                  dropped = false;  // it can't be said: neither goes
	};

	struct In
	{
		std::optional<Packet> packet;           // to read instead; none: the one that came, as it is
		bool                  dropped = false;  // what it is about we don't know: neither
	};

	class Wire
	{
	public:
		// ---- our game's numbers --------------------------------------------------------------------------------

		// The inner number of a_entry's class. 0: it can't be shared, or as many classes as there are numbers came up in this run.
		[[nodiscard]] std::uint32_t Number(const GearStacks::Entry& a_entry) { return inner.Number(a_entry); }
		[[nodiscard]] std::uint32_t Number(const GearStacks::Stack& a_stack) { return GearStacks::Shareable(a_stack) ? inner.Number(GearStacks::EntryOf(a_stack)) : 0; }

		// How many a_stacks hold of each class the session may have, by inner number. None: there is no number for one of them.
		[[nodiscard]] std::optional<std::map<std::uint32_t, std::int64_t>> Count(const std::vector<GearStacks::Stack>& a_stacks)
		{
			std::map<std::uint32_t, std::int64_t> out;
			for (const auto& stack : a_stacks) {
				if (stack.count <= 0 || !GearStacks::Shareable(stack)) {
					continue;
				}
				const auto number = Number(stack);
				if (number == 0) {
					return std::nullopt;
				}
				out[number] += stack.count;
			}
			return out;
		}

		// Whether no new class can get a number any more in this run, and whether all that a_stacks hold of what the session may have
		// has one already (it gives none).
		[[nodiscard]] bool Full() const { return inner.Size() >= GearTable::MAX_ENTRIES; }
		[[nodiscard]] bool Numbered(const std::vector<GearStacks::Stack>& a_stacks)
		{
			return std::ranges::all_of(a_stacks, [&](const auto& a_stack) { return a_stack.count <= 0 || !GearStacks::Shareable(a_stack) || inner.Number(GearStacks::EntryOf(a_stack), false) != 0; });
		}

		// What an inner number stands for; null: nothing. Good until the next Number or FromServer.
		[[nodiscard]] const GearStacks::Entry* Find(std::uint32_t a_inner) const { return inner.Find(a_inner); }

		[[nodiscard]] std::size_t   Size() const { return inner.Size(); }
		[[nodiscard]] const Counts& Stats() const { return counts; }

		// ---- messages ------------------------------------------------------------------------------------------

		[[nodiscard]] Out ToServer(std::span<const std::uint8_t> a_packet)
		{
			using Protocol::MessageType;
			Out out;
			switch (Protocol::PeekType(a_packet).value_or(MessageType{})) {
			case MessageType::kHello:
				names.Hello();
				break;
			case MessageType::kReportContainer:
				if (auto msg = Protocol::DecodeContainerChange(a_packet); msg && Protocol::IsGearNumber(msg->item)) {
					Whole(out, Name(msg->item), [&] { return Protocol::Encode(*msg, MessageType::kReportContainer); });
				}
				break;
			case MessageType::kReportOthersTook:
				if (auto msg = Protocol::DecodeOthersTook(a_packet); msg && Protocol::IsGearNumber(msg->item)) {
					Whole(out, Name(msg->item), [&] { return Protocol::Encode(*msg); });
				}
				break;
			case MessageType::kReportStorage:
				// All of it or nothing: a kind left out of what the host's container holds reads as taken by the host, and what is
				// missing there can come off a friend's share.
				if (auto msg = Protocol::DecodeStorageListing(a_packet); msg && AnyGear(msg->stacks)) {
					bool all = true;
					for (auto& stack : msg->stacks) {
						all = NameIfGear(stack.item) && all;
					}
					Whole(out, all, [&] { return Protocol::Encode(*msg, MessageType::kReportStorage); });
				}
				break;
			case MessageType::kReportStash:
				// All or nothing too: what didn't go is its player's again (StorageView::Client).
				if (auto msg = Protocol::DecodeStashReport(a_packet); msg && AnyGear(msg->stacks)) {
					bool all = true;
					for (auto& stack : msg->stacks) {
						all = NameIfGear(stack.item) && all;
					}
					Whole(out, all, [&] { return Protocol::Encode(*msg); });
				}
				break;
			case MessageType::kStorageSettle:
				// One it can't say is left out, or the server would do none of it: at worst there are two of that gun.
				if (auto msg = Protocol::DecodeStorageSettle(a_packet); msg && (AnyGear(msg->late) || AnyGear(msg->debts))) {
					std::erase_if(msg->late, [&](auto& a_change) { return !NameIfGear(a_change.item); });
					std::erase_if(msg->debts, [&](auto& a_debt) { return !NameIfGear(a_debt.item); });
					Whole(out, true, [&] { return Protocol::Encode(*msg); });
				}
				break;
			default:
				break;
			}
			return out;
		}

		[[nodiscard]] In FromServer(std::span<const std::uint8_t> a_packet)
		{
			using Protocol::MessageType;
			In in;
			switch (Protocol::PeekType(a_packet).value_or(MessageType{})) {
			case MessageType::kGearTable:
				if (const auto msg = Protocol::DecodeGearNumbers(a_packet)) {
					names.Learn(*msg);
					counts.told += static_cast<std::uint32_t>(msg->entries.size());
				}
				break;
			case MessageType::kContainerChanged:
				if (auto msg = Protocol::DecodeIndexedContainerChange(a_packet); msg && Protocol::IsGearNumber(msg->change.item)) {
					Read(msg->change);
					in.packet = Protocol::Encode(*msg);
				}
				break;
			case MessageType::kWorldState:
				if (auto msg = Protocol::DecodeWorldState(a_packet); msg && std::ranges::any_of(msg->containerChanges, [](const auto& a_change) { return Protocol::IsGearNumber(a_change.change.item); })) {
					for (auto& change : msg->containerChanges) {
						Read(change.change);
					}
					in.packet = Protocol::Encode(*msg);
				}
				break;
			case MessageType::kStorageContents:
			case MessageType::kStorageEarlier:
				if (auto msg = Protocol::DecodeStorageListing(a_packet); msg && AnyGear(msg->stacks)) {
					std::erase_if(msg->stacks, [&](auto& a_stack) { return !KnowIfGear(a_stack.item); });
					in.packet = Protocol::Encode(*msg, *Protocol::PeekType(a_packet));
				}
				break;
			case MessageType::kPileTotals:
				if (auto msg = Protocol::DecodePileTotals(a_packet); msg && AnyGear(msg->entries)) {
					std::erase_if(msg->entries, [&](auto& a_entry) { return !KnowIfGear(a_entry.item); });
					in.packet = Protocol::Encode(*msg);
				}
				break;
			case MessageType::kStorageRefused:
				// A move that never got a number of the session's is named as we did; a numbered one as the session does.
				if (auto msg = Protocol::DecodeStorageRefusal(a_packet); msg && Protocol::IsGearNumber(msg->item)) {
					in.dropped = !(msg->index == Protocol::STORAGE_NOT_NUMBERED ? KnowOwn(msg->item) : KnowIfGear(msg->item));
					if (!in.dropped) {
						in.packet = Protocol::Encode(*msg);
					}
				}
				break;
			case MessageType::kStashRefused:
				if (auto msg = Protocol::DecodeStashRefusal(a_packet); msg && AnyGear(msg->stacks)) {
					std::erase_if(msg->stacks, [&](auto& a_stack) { return Protocol::IsGearNumber(a_stack.item) && !KnowOwn(a_stack.item); });
					in.dropped = msg->stacks.empty();
					in.packet = Protocol::Encode(*msg);
				}
				break;
			default:
				break;
			}
			return in;
		}

	private:
		template <class List>
		[[nodiscard]] static bool AnyGear(const List& a_list)
		{
			return std::ranges::any_of(a_list, [](const auto& a_entry) { return Protocol::IsGearNumber(a_entry.item); });
		}

		// Our name for it on this connection in place of the inner number. False: there is none to give.
		bool Name(std::uint32_t& a_item)
		{
			const auto entry = inner.Find(a_item);
			const auto own = entry ? names.Own(*entry) : 0;
			if (own == 0) {
				++counts.unnamed;
				return false;
			}
			a_item = own;
			return true;
		}
		bool NameIfGear(std::uint32_t& a_item) { return !Protocol::IsGearNumber(a_item) || Name(a_item); }

		template <class Encode>
		void Whole(Out& a_out, bool a_all, Encode a_encode)
		{
			for (const auto& some : names.TakeUnsent()) {  // (also those a message that doesn't go gave: the next may have them)
				counts.named += static_cast<std::uint32_t>(some.entries.size());
				a_out.names.push_back(Protocol::Encode(some));
			}
			if (!a_all) {
				++counts.dropped;
				a_out.dropped = true;
				return;
			}
			a_out.packet = a_encode();
		}

		bool Know(std::uint32_t& a_item, const GearStacks::Entry* a_entry)
		{
			const auto number = a_entry ? inner.Number(*a_entry) : 0;
			if (number == 0) {
				++counts.unknown;
				return false;
			}
			a_item = number;
			return true;
		}
		bool KnowIfGear(std::uint32_t& a_item) { return !Protocol::IsGearNumber(a_item) || Know(a_item, names.Find(a_item)); }
		bool KnowOwn(std::uint32_t& a_item) { return Know(a_item, names.FindOwn(a_item)); }

		// A numbered change keeps its place in the session's order, emptied, when we don't know its gun (as FormTranslate has it).
		void Read(Protocol::ContainerChange& a_change)
		{
			if (!KnowIfGear(a_change.item)) {
				a_change = {};
			}
		}

		GearTable::Table  inner;
		GearStacks::Names names;
		Counts            counts;
	};
}
