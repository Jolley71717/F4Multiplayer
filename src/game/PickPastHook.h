#pragma once

#include <string>

// The engine's half of PickPast.h: the crosshair's picker run a second time when it ends on a friend's stand-in.
namespace PickPast
{
	// The picker's four calls, all or none. Without them E on a friend goes past them to a door alone (PressPast.h).
	bool Install();

	// The session ended: the next one logs its first look past a friend again.
	void Reset();

	// The dev channel's `presspast on|off`.
	void SetOn(bool a_on);

	[[nodiscard]] std::string Describe();
}
