#pragma once

#include "Protocol.h"

#include <string>
#include <string_view>
#include <vector>

// Text chat between everybody in the session (docs/DESIGN.md): iKeyChat opens a box to type in (UiPages::OpenChat), a friend's line
// shows top left and stays in the box's list until the session ends. No line is ever logged. Main thread only.
namespace Chat
{
	// A line of our player's. False: it isn't sent (the player is told why, unless there is nothing in it).
	bool Send(std::string_view a_text);
	// Why the box doesn't open now, for the player, or empty.
	[[nodiscard]] std::string OpenRefusal();

	void Hear(const Protocol::Chat& a_message);
	// A friend left: the list says so, with the time on this PC's clock. The notice is Session's.
	void OnPlayerLeft(const std::string& a_name);
	[[nodiscard]] std::vector<Protocol::Chat> TakeOutgoing();

	// The newest lines, for the page.
	[[nodiscard]] std::string Page();

	void                      OnDisconnected();  // the link went: the lines stay, to be read once the host has left
	void                      Reset();           // the session was left, or the next one is another
	[[nodiscard]] std::string Describe();
}
