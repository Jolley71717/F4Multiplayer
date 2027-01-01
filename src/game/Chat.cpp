#include "game/Chat.h"

#include "ChatRules.h"
#include "Config.h"
#include "Text.h"
#include "game/Hud.h"
#include "game/RemotePlayers.h"
#include "game/UiChatEntry.h"
#include "game/UiPages.h"

#include <Windows.h>

#include <format>
#include <utility>

namespace Chat
{
	namespace
	{
		UiChatEntry::Lines          lines;
		std::vector<Protocol::Chat> outgoing;
		TokenBucket                 budget = ChatRules::Budget();  // the server's: what it would drop isn't sent
		std::uint32_t               sent = 0;
		std::uint32_t               heard = 0;

		bool Alone() { return RemotePlayers::List().empty(); }
	}

	std::string OpenRefusal()
	{
		return UiChatEntry::Opens(Alone(), lines) ? std::string{} : Text::Get("chat.alone");
	}

	bool Send(std::string_view a_text)
	{
		auto text = ChatRules::Cleaned(a_text);
		if (text.empty()) {
			return false;
		}
		if (Alone()) {
			Hud::Notify(Text::Get("chat.alone"));
			return false;
		}
		if (!budget.Take(TokenBucket::Clock::now())) {
			Hud::Notify(Text::Get("chat.too_fast"));
			return false;
		}
		lines.Add(Text::Format("chat.line", { { "player", Text::Get("chat.you") }, { "text", text } }));
		outgoing.push_back({ .text = std::move(text) });
		++sent;
		return true;
	}

	void Hear(const Protocol::Chat& a_message)
	{
		if (!Config::Get().textChat) {
			return;
		}
		// Cleaned by the server already; a host of another build may not have.
		const auto text = ChatRules::Cleaned(a_message.text);
		const auto name = RemotePlayers::NameOf(a_message.playerId);
		if (text.empty() || name.empty()) {
			return;
		}
		++heard;
		auto line = Text::Format("chat.line", { { "player", name }, { "text", text } });
		lines.Add(line);
		if (!UiPages::DrawChat()) {  // the box isn't open: top left
			Hud::Notify(line);
		}
	}

	void OnPlayerLeft(const std::string& a_name)
	{
		if (!Config::Get().textChat || a_name.empty()) {
			return;
		}
		SYSTEMTIME now{};
		GetLocalTime(&now);
		lines.Add(Text::Format("chat.left", { { "player", a_name }, { "time", UiChatEntry::ClockTime(now.wHour, now.wMinute) } }));
		static_cast<void>(UiPages::DrawChat());
	}

	std::vector<Protocol::Chat> TakeOutgoing() { return std::exchange(outgoing, {}); }

	std::string Page() { return lines.Page(); }

	void OnDisconnected()
	{
		outgoing.clear();
		budget = ChatRules::Budget();
	}

	void Reset()
	{
		OnDisconnected();
		lines.Clear();
		UiPages::ForgetChat();
	}

	std::string Describe() { return std::format("chat: sent={} heard={} kept={}", sent, heard, lines.Size()); }
}
