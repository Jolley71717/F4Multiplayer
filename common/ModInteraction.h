#pragma once

#include "Name.h"
#include "Protocol.h"

#include <algorithm>
#include <string_view>

// What another mod may ask of us for its interaction of two players (Protocol::ModTerms). The server holds every ask to it,
// and a game can ask the same before it sends one. The rules of the interaction itself are TogetherBook.h's.
namespace ModInteraction
{
	// Whether a name can be shown and compared: valid UTF-8, no control character, markup or mark that hides or reorders text
	// (Name::Allowed), and no space at either end.
	[[nodiscard]] inline bool Printable(std::string_view a_text)
	{
		if (a_text.empty() || a_text.front() == ' ' || a_text.back() == ' ') {
			return false;
		}
		for (std::size_t at = 0; at < a_text.size();) {
			const auto character = Name::Decode(a_text, at);
			if (!character || !Name::Allowed(character->point)) {
				return false;
			}
			at += character->length;
		}
		return true;
	}

	// A plugin's file name alone, never a path, and a name for the interaction.
	[[nodiscard]] inline bool Named(const Protocol::ModTerms& a_terms)
	{
		return Printable(a_terms.plugin) && a_terms.plugin.size() <= Protocol::MAX_PLUGIN_NAME_LENGTH && a_terms.plugin.find_first_of("/\\:") == std::string::npos &&
		       Printable(a_terms.name) && a_terms.name.size() <= Protocol::MAX_INTERACTION_NAME;
	}

	// Whether two asks are for the same interaction. Its terms may differ, from another version of the mod.
	[[nodiscard]] inline bool Same(const Protocol::ModTerms& a_one, const Protocol::ModTerms& a_other)
	{
		return a_one.name == a_other.name && Protocol::SamePluginName(a_one.plugin, a_other.plugin);
	}

	// The terms as they count: what the mod left open filled in, and the rest within our limits.
	[[nodiscard]] inline Protocol::ModTerms Within(Protocol::ModTerms a_terms)
	{
		// (Also for what is no number, which compares false.)
		a_terms.apart = a_terms.apart > 0.0f ? (std::clamp)(a_terms.apart, Protocol::MOD_LEAST_APART, Protocol::MOD_MOST_APART) : Protocol::TOGETHER_APART;
		a_terms.seconds = a_terms.seconds > 0 ? (std::min)(a_terms.seconds, Protocol::MOD_LONGEST_SECONDS) : Protocol::MOD_LONGEST_SECONDS;
		return a_terms;
	}
}
