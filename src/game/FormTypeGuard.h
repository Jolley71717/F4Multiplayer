#pragma once

#include <string>
#include <string_view>

// The game's signature-to-form-type lookup stops trusting its last answer, which two loading threads can mix up
// (FormTypeLookup.h).
namespace FormTypeGuard
{
	// At plugin load. A function that doesn't start as 1.11.240's (another version, another plugin's patch) is left as it is,
	// with a warning.
	void Install();

	// The dev channel's `formtype` (docs/DEV-CHANNEL.md), on the main thread.
	[[nodiscard]] std::string Command(std::string_view a_args);
}
