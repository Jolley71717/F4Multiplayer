#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cstdint>
#include <span>

// The host controls' pages about who waits to be let in stay true while they show (GitHub #1512): somebody by address waits a
// minute at most, and the host who had the menu open for them never saw them there. Free of the game, so it is unit tested.
namespace UiHostPages
{
	enum class Page
	{
		kNone,      // another page, or one that stays as it is
		kControls,  // the host controls' first page
		kWaiting,   // the list of who waits
		kAsk,       // one of them: let in or turned away
	};

	// The page to show now in place of a_showing, or kNone to leave it. a_drawn, a_now: Session::HostControlsSerial as it was
	// drawn and now. a_asked: whom kAsk is about. Their page stays while they wait, whoever else comes, so the host's press
	// is about the one it names.
	inline Page Next(Page a_showing, std::uint32_t a_drawn, std::uint32_t a_now, std::span<const Protocol::HostInfo::Waiting> a_waiting, std::uint32_t a_asked)
	{
		if (a_showing == Page::kNone || a_drawn == a_now) {
			return Page::kNone;
		}
		if (a_showing == Page::kAsk) {
			return std::ranges::contains(a_waiting, a_asked, &Protocol::HostInfo::Waiting::id) ? Page::kNone : Page::kWaiting;
		}
		return a_showing;
	}
}
