#pragma once

#include "game/RemoteEdits.h"

#include <cstdint>
#include <unordered_set>
#include <vector>

// A piece a settlement came with that no plugin links to its workbench (Sanctuary's patio chairs, its dog house): the
// same reference in every game. The engine's drop links one the first time a player moves it (Workshop::UpdateActiveEdit
// 2195152 calls SetIsWorkshopItem 2194972), in that player's game alone. So it can be linked in one game and loose in the
// next, and a test for the link alone refuses the move there, and later the scrap (GitHub issue 1155). A loose one is
// taken in as that drop does, if it passes what a scrap of junk passes (WorkshopSync's TryScrapWorldRef).
namespace UnlinkedPiece
{
	// How our reference stands to the workbench the other game names.
	enum class Link : std::uint8_t
	{
		kNone,
		kThisBench,
		kOtherBench,
	};

	struct Facts
	{
		Link                 link = Link::kNone;
		bool                 sameBase = false;   // the same object as in the other game (a request names none: true)
		bool                 piece = false;      // something workshop mode builds or scraps, and no actor
		bool                 quest = false;      // a quest's alias holds it
		bool                 switched = false;   // an enable parent switches it
		bool                 sameSpace = false;  // in its workbench's interior or worldspace
		bool                 canScrap = false;   // the engine's own scrap test
		RemoteEdits::Verdict area = RemoteEdits::Verdict::kRefuse;  // in the build area, as it stands here (RemoteEdits::ScrapReach)
	};

	enum class Take : std::uint8_t
	{
		kLinked,  // that workbench's own already
		kTakeIn,  // loose, and may be linked to it
		kWait,    // the build area isn't loaded far enough to tell
		kRefuse,
	};

	struct Judgement
	{
		Take        take = Take::kRefuse;
		const char* why = nullptr;  // for the log; a refusal's alone
	};

	[[nodiscard]] constexpr Judgement Judge(const Facts& a_facts)
	{
		if (!a_facts.sameBase) {
			return { Take::kRefuse, "not the same object here" };
		}
		if (!a_facts.piece) {
			return { Take::kRefuse, "not a piece workshop mode builds or scraps" };
		}
		if (a_facts.link == Link::kOtherBench) {
			return { Take::kRefuse, "it is another workbench's here" };
		}
		if (a_facts.link == Link::kThisBench) {
			return { Take::kLinked };
		}
		if (a_facts.quest) {
			return { Take::kRefuse, "a quest holds it" };
		}
		if (a_facts.switched) {
			return { Take::kRefuse, "an enable parent switches it" };
		}
		if (!a_facts.sameSpace) {
			return { Take::kRefuse, "not in its workbench's cell or worldspace" };
		}
		if (!a_facts.canScrap) {
			return { Take::kRefuse, "not linked to the workbench, and the game doesn't let a player scrap it" };
		}
		switch (a_facts.area) {
		case RemoteEdits::Verdict::kApply:
			return { Take::kTakeIn };
		case RemoteEdits::Verdict::kWait:
			return { Take::kWait };
		default:
			return { Take::kRefuse, "outside the workbench's build area" };
		}
	}

	// The host's scraps that wait because our player holds the piece in workshop mode. They are filed with what waits for a
	// cell, and no cell attaches when a piece is put down: so they are looked at every frame, and tried again then.
	class HeldScraps
	{
	public:
		void Note(std::uint32_t a_ref) { refs.insert(a_ref); }
		void Clear() { refs.clear(); }

		// Those no longer held (a_held(ref)), forgotten here.
		template <class HeldNow>
		std::vector<std::uint32_t> PutDown(HeldNow&& a_held)
		{
			std::vector<std::uint32_t> down;
			std::erase_if(refs, [&](std::uint32_t a_ref) {
				if (a_held(a_ref)) {
					return false;
				}
				down.push_back(a_ref);
				return true;
			});
			return down;
		}

	private:
		std::unordered_set<std::uint32_t> refs;
	};
}
