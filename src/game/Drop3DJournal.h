#pragma once

#include "CrashReport.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string_view>

// The 3D the mod lately had the engine drop or rebuild (a stand-in disabled, a frame copy or light taken out, a rebuild
// asked for), each with the addresses of its nodes as they were just before, kept in a fixed ring so the crash report can
// say whether a register at the crash points at one of them. A job thread crashed walking a node of an actor's 3D whose
// vtable was gone (0.29.10, Fallout4.exe+0x4E5EBA, reading 0x20, 3 s after a stand-in was replaced): freed while still a
// child of a live node. Whose it was could not be told from the report; with this, the next one names it if it was ours,
// or says it was none of ours. Nothing allocates: the crash report reads it on the crashing thread (CrashReport.h). Kept
// free of the game so it can be tested; game/Drop3D.cpp fills it on the main thread.
namespace Drop3DJournal
{
	enum class What : std::uint8_t
	{
		kStandIn,   // a friend's stand-in, disabled
		kFrame,     // a frame copy or a light of a friend's, disabled
		kRebuild,   // a stand-in asked to build its 3D again: these were its nodes before
	};

	constexpr std::string_view Name(What a_what)
	{
		switch (a_what) {
		case What::kStandIn:
			return "stand-in";
		case What::kFrame:
			return "frame copy or light";
		case What::kRebuild:
			return "stand-in rebuilt";
		}
		return "?";
	}

	// The clock the entries are stamped with, and the crash report reads (steady_clock: QueryPerformanceCounter, no lock).
	inline std::uint64_t NowMs()
	{
		return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
	}

	constexpr std::size_t ENTRIES = 32;
	constexpr std::size_t NODES = 160;  // a stand-in's skeleton, body, clothes and head: 67 to 69 nodes in the logs
	// A register this far past a node's address is said to point inside it (a NiNode is 0x140 bytes, a BSFadeNode 0x1C0).
	constexpr std::uintptr_t INSIDE = 0x1C0;

	template <std::size_t N>
	struct Entry
	{
		std::uint64_t                atMs = 0;  // NowMs when it was noted
		std::uint32_t                formId = 0;
		std::uint32_t                player = 0;
		What                         what = What::kStandIn;
		bool                         mainThread = true;
		bool                         capped = false;  // it had more nodes than were kept
		std::uint16_t                count = 0;       // nodes kept; nodes[0] is the root
		std::uintptr_t               parent = 0;      // the root's parent as it was (the cell's node it hung on)
		std::array<std::uintptr_t, N> nodes{};
	};

	struct Match
	{
		std::size_t entry = 0;  // index into Journal::At
		std::size_t node = 0;   // 0: the root
		bool        exact = true;  // the address is the node's own; else inside it
	};

	template <std::size_t E = ENTRIES, std::size_t N = NODES>
	class Journal
	{
	public:
		// The slot to fill next (the oldest is written over); Commit after filling it.
		Entry<N>& Begin()
		{
			auto& slot = entries[next % E];
			slot = {};
			return slot;
		}

		void Commit()
		{
			++next;
		}

		[[nodiscard]] std::size_t Size() const { return next < E ? next : E; }
		[[nodiscard]] std::uint64_t Noted() const { return next; }

		// The i-th newest (0: the newest).
		[[nodiscard]] const Entry<N>& At(std::size_t a_newest) const { return entries[(next - 1 - a_newest) % E]; }

		// The newest entry with a node at a_address (exactly, or just past one: INSIDE), exact matches first.
		[[nodiscard]] std::optional<Match> Find(std::uintptr_t a_address) const
		{
			if (a_address < 0x10000) {
				return std::nullopt;
			}
			for (const bool exact : { true, false }) {
				for (std::size_t i = 0; i < Size(); ++i) {
					const auto& entry = At(i);
					for (std::size_t n = 0; n < entry.count && n < N; ++n) {
						const auto node = entry.nodes[n];
						if (node == 0) {
							continue;
						}
						if (exact ? a_address == node : a_address > node && a_address - node < INSIDE) {
							return Match{ i, n, exact };
						}
					}
				}
			}
			return std::nullopt;
		}

		// The newest entry from the a_from-th newest on for a_formId noted as a_what, as an index into At.
		[[nodiscard]] std::optional<std::size_t> FindRef(std::uint32_t a_formId, What a_what, std::size_t a_from = 0) const
		{
			for (std::size_t i = a_from; i < Size(); ++i) {
				if (At(i).formId == a_formId && At(i).what == a_what) {
					return i;
				}
			}
			return std::nullopt;
		}

	private:
		std::array<Entry<N>, E> entries{};
		std::uint64_t           next = 0;
	};

	// How many of a_now's kept nodes a_then also had: all of them, the tree the engine had then (no rebuild ran in between);
	// none, all of it built again (at the same root address, if a_now's root is a_then's).
	template <std::size_t N>
	constexpr std::size_t SharedNodes(const Entry<N>& a_then, const Entry<N>& a_now)
	{
		std::size_t shared = 0;
		for (std::size_t i = 0; i < a_now.count && i < N; ++i) {
			for (std::size_t j = 0; j < a_then.count && j < N; ++j) {
				if (a_now.nodes[i] != 0 && a_now.nodes[i] == a_then.nodes[j]) {
					++shared;
					break;
				}
			}
		}
		return shared;
	}

	struct Value
	{
		std::string_view name;
		std::uint64_t    value = 0;
	};

	// The report's lines: each value that is (or points just into) a node of 3D we dropped lately, or one line that none is.
	template <std::size_t T, std::size_t E, std::size_t N>
	void AppendMatches(CrashReport::Text<T>& a_text, const Journal<E, N>& a_journal, std::span<const Value> a_values, std::uint64_t a_nowMs)
	{
		if (a_journal.Size() == 0) {
			a_text.Append("No 3D was dropped or rebuilt by the mod this session.\n");
			return;
		}
		bool any = false;
		for (const auto& value : a_values) {
			const auto match = a_journal.Find(value.value);
			if (!match) {
				continue;
			}
			if (!any) {
				a_text.Append("3D the mod dropped or rebuilt lately, that a register points at:\n");
				any = true;
			}
			const auto& entry = a_journal.At(match->entry);
			a_text.Append("  ");
			a_text.Append(value.name);
			a_text.Append(match->exact ? " is node " : " points inside node ");
			a_text.AppendDec(match->node);
			a_text.Append(" of ");
			a_text.AppendDec(entry.count);
			a_text.Append(entry.capped ? "+" : "");
			a_text.Append(" of ");
			a_text.Append(Name(entry.what));
			a_text.Append(" ");
			a_text.AppendHex(entry.formId);
			a_text.Append(" (player ");
			a_text.AppendDec(entry.player);
			a_text.Append("), ");
			a_text.AppendDec(a_nowMs >= entry.atMs ? a_nowMs - entry.atMs : 0);
			a_text.Append(" ms before, on ");
			a_text.Append(entry.mainThread ? "the main thread" : "another thread");
			a_text.Append("\n");
		}
		if (!any) {
			a_text.Append("No register points at 3D the mod dropped or rebuilt lately (");
			a_text.AppendDec(a_journal.Size());
			a_text.Append(" kept, the newest ");
			a_text.AppendDec(a_nowMs >= a_journal.At(0).atMs ? a_nowMs - a_journal.At(0).atMs : 0);
			a_text.Append(" ms before).\n");
		}
	}
}
