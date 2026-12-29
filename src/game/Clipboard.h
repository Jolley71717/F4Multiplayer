#pragma once

#include <string>

// The clipboard's text, for a pasted address or password in a menu of ours.
namespace Clipboard
{
	// As UTF-8, its first 512 characters at most. "" with no text in it, or while another program holds it. Never logged.
	[[nodiscard]] std::string Read();
}
