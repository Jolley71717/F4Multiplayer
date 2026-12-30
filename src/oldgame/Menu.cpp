#include "oldgame/Menu.h"

#include "Config.h"
#include "Text.h"
#include "game/Clipboard.h"
#include "game/GameStop.h"
#include "game/Hotkeys.h"
#include "game/Hud.h"
#include "game/UiAddressEntry.h"
#include "game/UiKeyNames.h"
#include "game/UiPanel.h"
#include "oldgame/OldGameRules.h"

#include <algorithm>
#include <chrono>
#include <functional>
#include <mutex>
#include <optional>
#include <utility>

namespace OldGame::Menu
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using namespace std::chrono_literals;

		struct Row
		{
			std::string           text;
			std::function<void()> action;
		};

		Core core;
		bool installed = false;

		// The page showing. The way back is Esc or the panel's own back button, never a row.
		std::uint32_t         serial = 0;
		std::vector<Row>      rows;
		std::function<void()> back;  // none: the panel closes
		bool                  open = false;
		bool                  mainShowing = false;
		bool                  typing = false;
		std::string           typed;
		std::string           drawn;  // what the main page says, to see that it changed
		Clock::time_point     nextLook{};

		std::mutex                                             pressLock;
		std::optional<std::pair<std::uint32_t, std::uint32_t>> press;  // under pressLock: a page's number and a row

		OldGameRules::KeyPress menuKey;
		OldGameRules::EscWatch esc;

		void ShowMain(bool a_keepRow);
		void ShowAddress(const std::string& a_hint, bool a_keepRow);

		// The page's text as a dialog or a page of the panel. A press on another page before it counts no more.
		void Show(UiPanel::Page a_page, std::vector<Row> a_rows, std::function<void()> a_back)
		{
			// The same rows drawn again keep the number, so a press made meanwhile still counts.
			if (!a_page.keepRow || !std::ranges::equal(a_rows, rows, {}, &Row::text, &Row::text)) {
				++serial;
			}
			a_page.serial = serial;
			for (const auto& row : a_rows) {
				a_page.rows.push_back(row.text);
			}
			rows = std::move(a_rows);
			back = std::move(a_back);
			mainShowing = false;
			if (!a_page.input && std::exchange(typing, false)) {
				typed.clear();
				UiPanel::CaptureText(false);
			}
			UiPanel::SetPage(std::move(a_page));
		}

		std::string Address(const std::string& a_address)
		{
			return UiAddressEntry::Masked(a_address, Config::Get().port);
		}

		void Join(const std::string& a_address)
		{
			Hud::Notify(Text::Format("menu.connecting_hud", { { "address", Address(a_address) } }));
			core.join(a_address);
			ShowMain(false);
		}

		std::string Said(const Facts& a_facts)
		{
			auto text = a_facts.status;
			for (const auto& player : a_facts.players) {
				text += "\n" + player;
			}
			// The rows go by these too.
			return text + (a_facts.hosting ? "\nh" : "\n") + (a_facts.canHost ? "c" : "") + (a_facts.canInvite ? "i" : "");
		}

		void ShowMain(bool a_keepRow)
		{
			const auto facts = core.now();
			drawn = Said(facts);
			UiPanel::Page page;
			page.body = facts.status;
			page.players = facts.players;
			page.keepRow = a_keepRow;
			std::vector<Row> entries;
			if (facts.hosting) {
				if (facts.canInvite) {
					entries.push_back({ Text::Get("menu.invite"), [] { core.invite(); } });
				}
				entries.push_back({ Text::Get("menu.stop_hosting"), [] {
									   core.stopHosting();
									   ShowMain(false);
								   } });
			} else if (facts.active) {
				entries.push_back({ Text::Get("menu.leave"), [] {
									   core.leave();
									   ShowMain(false);
								   } });
			} else {
				if (facts.canHost) {
					entries.push_back({ Text::Get("menu.host"), [] {
										   core.host();
										   ShowMain(false);
									   } });
				}
				if (const auto& address = Config::Get().serverAddress; !address.empty()) {
					entries.push_back({ Text::Format("menu.join_address", { { "address", Address(address) } }), [address] { Join(address); } });
				}
				entries.push_back({ Text::Get("menu.addr_type"), [] {
									   typed.clear();
									   ShowAddress({}, false);
								   } });
				for (const auto& address : OldGameRules::OtherAddresses(Config::Get().serverAddress, Config::RecentAddresses(), Config::Get().port)) {
					entries.push_back({ Text::Format("menu.join_address", { { "address", Address(address) } }), [address] { Join(address); } });
				}
			}
			Show(std::move(page), std::move(entries), {});
			mainShowing = true;
		}

		// The box to type an address in. The whole of it shows here, and nowhere else.
		void ShowAddress(const std::string& a_hint, bool a_keepRow)
		{
			UiPanel::Page page;
			page.dialog = true;
			page.title = Text::Get("menu.join_by_address");
			page.body = a_hint.empty() ? Text::Get("menu.addr_hint") : a_hint;
			page.input = true;
			page.inputText = UiAddressEntry::ShownTail(typed);
			page.keepRow = a_keepRow;
			Show(std::move(page), { { Text::Get("menu.addr_join"), [] {
									  if (!UiAddressEntry::Valid(typed)) {
										  ShowAddress(Text::Get("menu.addr_bad"), true);
										  return;
									  }
									  Join(std::string{ typed });
								  } } },
				[] { ShowMain(false); });
			typing = true;
			UiPanel::CaptureText(true);
		}

		// ---- what the panel tells its pages (UiPanel::Host) ----

		void Pressed(std::uint32_t a_serial, std::uint32_t a_row)
		{
			std::scoped_lock l{ pressLock };
			press = { a_serial, a_row };
		}

		void Back()
		{
			if (!open) {
				return;
			}
			if (const auto way = back) {
				way();
			} else {
				UiPanel::Close();
			}
		}

		void Typed(std::uint32_t a_key, std::uint32_t a_character)
		{
			if (!open || !typing) {
				return;
			}
			if (a_key == UiKeyNames::BACKSPACE) {
				if (typed.empty()) {
					return;
				}
				typed.pop_back();
			} else if (!UiAddressEntry::Add(typed, a_character)) {
				return;
			}
			ShowAddress({}, true);
		}

		void Pasted()
		{
			if (!open || !typing) {
				return;
			}
			const auto address = UiAddressEntry::FromClipboard(Clipboard::Read());  // nothing of it is logged
			if (address.empty()) {
				ShowAddress(Text::Get("menu.addr_pasted_bad"), true);
				return;
			}
			typed = address;  // a paste replaces what was typed
			ShowAddress({}, true);
		}

		void Opened()
		{
			open = true;
			ShowMain(false);
		}

		// The panel has no movie to show, and there are no message boxes here.
		void NoMovie()
		{
			UiPanel::Close();
			REX::WARN("Old game: no menu: there are no message boxes here in the panel's place");
			Hud::Notify(Text::Get("menu.unavailable"));
		}
	}

	void Install(const Core& a_core)
	{
		core = a_core;
		installed = true;
		UiPanel::SetHost({ .press = Pressed, .back = Back, .key = [](bool, std::uint32_t) {}, .typed = Typed, .pasted = Pasted, .opened = Opened, .noMovie = NoMovie, .powerArmor = [] { return false; } });
		Hud::Install();  // the loading screens' events, which every write to the menu waits for
		UiPanel::Register();
	}

	void Frame(bool a_inWorld)
	{
		if (!installed) {
			return;
		}
		const auto now = Clock::now();
		const bool wasOpen = open;
		if (open && !UiPanel::Showing()) {
			REX::INFO("Old game: the menu has closed");
			open = false;
			mainShowing = false;
			typing = false;
			typed.clear();
			rows.clear();
			back = {};
			++serial;
		}
		const bool pressed = menuKey.Look(Hotkeys::Held(Config::Get().keyMenu));
		if (!Hud::IsSettled()) {
			return;
		}
		if (pressed && !wasOpen && a_inWorld) {  // the key that closes it opens nothing
			if (!GameStop::Now()) {
				REX::INFO("Old game: the menu key");
				UiPanel::OpenCentered();
				return;
			}
		}
		if (esc.Look(Hotkeys::Held(UiKeyNames::ESCAPE), open && UiPanel::Showing())) {
			UiPanel::EscPressed();
		}
		std::optional<std::pair<std::uint32_t, std::uint32_t>> taken;
		{
			std::scoped_lock l{ pressLock };
			taken = std::exchange(press, std::nullopt);
		}
		if (!open) {
			return;
		}
		if (taken && taken->first == serial && taken->second < rows.size()) {
			const auto action = rows[taken->second].action;  // a copy: the action shows another page
			action();
			return;
		}
		if (mainShowing && now >= nextLook) {
			nextLook = now + 1s;
			if (Said(core.now()) != drawn) {
				ShowMain(true);
			}
		}
	}
}
