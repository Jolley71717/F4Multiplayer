#pragma once

#include "Protocol.h"

#include <string>
#include <string_view>
#include <vector>

// Text chat between everybody in the session (docs/DESIGN.md): iKeyChat opens a box to type in (UiPages::OpenChat), a friend's line
// shows top left and stays in the box's list until the session ends. No line is ever logged. Main thread only.
namespace Chat
{
	// A line of our player's. False: nothing of it can be sent.
	bool Send(std::string_view a_text);
	// Why none can be sent now, for the player, or empty.
	[[nodiscard]] std::string Refusal();

	void Hear(const Protocol::Chat& a_message);
	[[nodiscard]] std::vector<Protocol::Chat> TakeOutgoing();

	// The newest lines, for the page.
	[[nodiscard]] std::string Page();

	void                      Reset();  // the session ended
	[[nodiscard]] std::string Describe();
}
