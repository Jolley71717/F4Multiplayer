#pragma once

#include "Protocol.h"

// Shared conversations: lines spoken by NPCs we run, by the NPC we're talking to, and by the
// local player are reported, so friends nearby see them even though dialogue plays in only one game:
// in the game's subtitle area for as long as the line's recording lasts, or as a "Name: line" HUD
// notice when the game wouldn't show it there (General Subtitles off, in a conversation). Main thread only.
namespace Conversations
{
	// Watches who is talking and queues new lines (only while a_connected), and ends a conversation
	// left without its speaker (Dialogue::Frame). Call every frame.
	void Frame(bool a_connected);

	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// Someone said something in another player's game: shown if we're close to the speaker.
	void Apply(const Protocol::Line& a_line);

	void Reset();

	// The number the voice file of an info's response (from 0) is named with; 0: it has no such response.
	[[nodiscard]] std::uint8_t ResponseNumberOf(RE::TESTopicInfo* a_info, std::uint32_t a_index);

	// The voice file of a recorded line, by the rules a friend's line goes by; "" if the game has none. It is there as it is named.
	[[nodiscard]] std::string VoiceFile(std::uint32_t a_info, std::uint8_t a_response, std::uint32_t a_voiceType);

	// A sound at an actor the way a friend's line is one, made and not yet begun: a voice file (VoiceFile's), or a_sound without one.
	// Not valid where the game makes none. Whoever asks ends it.
	[[nodiscard]] RE::BSSoundHandle SoundAt(RE::Actor* a_actor, const std::string& a_path, const RE::BGSSoundDescriptorForm* a_sound);

	[[nodiscard]] std::string Describe();

	// For the dev channel: the recorded line an actor is saying as we would report it (info, response,
	// voice type, the engine's own voice file for it and the one we resolve), and a recording played
	// at an actor the way a friend's line is, with the audio manager's flags and priority to try.
	[[nodiscard]] std::string DescribeLine(RE::Actor* a_actor);
	[[nodiscard]] std::string PlayLine(RE::Actor* a_actor, std::uint32_t a_info, std::uint8_t a_response, std::uint32_t a_voiceType, std::uint32_t a_flags,
		std::uint8_t a_priority);
}
