#include "game/UiPingHud.h"

#include "Text.h"
#include "game/Compass.h"
#include "game/GameStop.h"
#include "game/Hud.h"
#include "game/OpenMenus.h"
#include "game/Party.h"
#include "game/PingRules.h"
#include "net/Session.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace UiPingHud
{
	namespace
	{
		using GValue = Scaleform::GFx::Value;
		using Clock = std::chrono::steady_clock;

		constexpr const char* NAME = "F4MPPingHud";
		constexpr const char* MOVIE = "Interface/F4Multiplayer/PingHud.swf";
		constexpr auto        SHOW_EVERY = std::chrono::seconds(2);  // the engine rebuilds menus after a load: asked again, not at once

		// One mark this frame; where it goes on the stage is worked out in the menu's update, which knows the stage.
		struct Mark
		{
			PingGestures::Reading reading = PingGestures::Reading::kLook;
			std::uint32_t         color = 0;
			PingRules::Vec        at;
			PingRules::Screen     screen;
			std::string           text;
		};
		struct State
		{
			PingRules::Ray    look;
			std::vector<Mark> marks;
		};

		std::mutex                 stateLock;
		std::optional<State>       nextState;  // under stateLock
		std::atomic<std::uint32_t> applied{ 0 };
		std::atomic<std::uint32_t> shown{ 0 };
		std::atomic<std::uint32_t> atEdge{ 0 };
		std::atomic<int>           alive{ 0 };
		std::atomic<bool>          noMovie{ false };  // it could not be loaded: not asked for again this run

		// Main thread.
		bool              asked = false;
		bool              empty = true;  // the last state had no marks: nothing more to say until there are some
		Clock::time_point nextShow{};

		class Panel final : public RE::GameMenuBase
		{
		public:
			Panel()
			{
				++alive;
				// Beside the game's HUD: no pause, cursor, input or menu context.
				menuFlags.set(RE::UI_MENU_FLAGS::kAllowSaving, RE::UI_MENU_FLAGS::kRequiresUpdate);
				depthPriority = RE::UI_DEPTH_PRIORITY::kHUD;
				const auto scaleform = RE::BSScaleformManager::GetSingleton();
				if (!scaleform || !scaleform->LoadMovieEx(*this, MOVIE, "root")) {
					REX::ERROR("UiPingHud: {} could not be loaded; is it in Data/Interface? Pings show on the compass only", MOVIE);
					noMovie = true;
				}
			}

			~Panel() override
			{
				--alive;
				shown = 0;
				atEdge = 0;
			}

			// Flash objects are written only here. Nothing is written while the UI is held (UiHold.h).
			void AdvanceMovie(float a_timeDelta, std::uint64_t a_time) override
			{
				if (uiMovie && Hud::IsSettled()) {
					std::optional<State> state;
					{
						std::scoped_lock l{ stateLock };
						state.swap(nextState);
					}
					if (state) {
						Draw(*state);
					}
				}
				GameMenuBase::AdvanceMovie(a_timeDelta, a_time);
			}

		private:
			void Draw(const State& a_state)
			{
				const auto             frame = uiMovie->GetVisibleFrameRect();
				const PingRules::Stage stage{ frame.x1, frame.y1, frame.x2, frame.y2 };
				GValue                 values;
				uiMovie->CreateArray(&values);
				std::uint32_t count = 0;
				std::uint32_t edges = 0;
				for (const auto& mark : a_state.marks) {
					const auto place = PingRules::Place(a_state.look, mark.at, mark.screen, stage);
					if (!place) {
						continue;
					}
					// PingHud.as's FIELDS, in its order.
					values.PushBack(GValue(static_cast<double>(std::to_underlying(mark.reading))));
					values.PushBack(GValue(static_cast<double>(mark.color)));
					values.PushBack(GValue(static_cast<double>(place->x)));
					values.PushBack(GValue(static_cast<double>(place->y)));
					values.PushBack(GValue(place->edge));
					values.PushBack(GValue(static_cast<double>(place->angle)));
					values.PushBack(GValue(mark.text.c_str()));
					++count;
					edges += place->edge;
				}
				if (!menuObj.Invoke("SetMarks", nullptr, &values, 1)) {
					REX::WARN("UiPingHud: the movie has no SetMarks");
					return;
				}
				++applied;
				shown = count;
				atEdge = edges;
			}
		};

		RE::IMenu* Create(const RE::UIMessage&)
		{
			return new Panel();
		}

		void Message(RE::UI_MESSAGE_TYPE a_type)
		{
			if (const auto queue = RE::UIMessageQueue::GetSingleton()) {
				queue->AddMessage(NAME, a_type);
			}
		}

		// The menus the compass leaves its markers alone in, too.
		bool MenuUp()
		{
			using enum OpenMenus::Menu;
			return GameStop::Now() || OpenMenus::AnyOpen({ kDialogue, kPipboy, kWorkshop, kLooks, kPowerArmorMod });
		}

		// The pings in our player's cell or worldspace.
		State Now(RE::PlayerCharacter* a_player, RE::TESObjectCELL* a_cell)
		{
			const auto  here = a_cell->IsInterior() ? std::pair{ a_cell->GetFormID(), 0u } : std::pair{ 0u, a_cell->worldSpace ? a_cell->worldSpace->GetFormID() : 0u };
			const auto& feet = a_player->data.location;
			State       state{ Party::LookNow(a_player), {} };
			for (const auto& ping : Party::PingMarkers()) {
				if (std::pair{ ping.cell, ping.worldspace } != here) {
					continue;
				}
				const auto  screen = RE::HUDMenuUtils::WorldPtToScreenPt3({ ping.mark.x, ping.mark.y, ping.mark.z });
				const float dx = ping.x - feet.x;
				const float dy = ping.y - feet.y;
				auto        text = Text::Format("party.ping_meters", { { "m", PingRules::Meters(std::sqrt(dx * dx + dy * dy)) } });
				if (ping.coming > 0) {
					text = Text::Format("party.ping_coming", { { "where", text }, { "n", ping.coming } });
				}
				state.marks.push_back({ ping.reading, Compass::MarkerColor(ping.pinger), ping.mark, { screen.x, screen.y, screen.z }, std::move(text) });
			}
			return state;
		}
	}

	void Register()
	{
		if (const auto ui = RE::UI::GetSingleton()) {
			ui->RegisterMenu(NAME, &Create);
		}
	}

	void Frame()
	{
		if (noMovie || !Hud::IsSettled()) {
			return;
		}
		if (!Session::GetStatus().inWorld) {
			if (std::exchange(asked, false)) {
				Message(RE::UI_MESSAGE_TYPE::kHide);
			}
			return;
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto cell = player ? player->GetParentCell() : nullptr;
		auto       state = cell && !MenuUp() ? Now(player, cell) : State{};
		if (alive.load() == 0) {
			empty = true;
			// The menu is made for the first ping and stays for the session, so the next ones don't wait for the movie.
			if (const auto now = Clock::now(); !state.marks.empty() && now >= nextShow) {
				nextShow = now + SHOW_EVERY;
				asked = true;
				Message(RE::UI_MESSAGE_TYPE::kShow);
			}
			return;
		}
		if (std::exchange(empty, state.marks.empty()) && empty) {
			return;
		}
		std::scoped_lock l{ stateLock };
		nextState = std::move(state);
	}

	std::string Describe()
	{
		return std::format("pinghud: open={} applied={} shown={} atEdge={} noMovie={}", alive.load() > 0, applied.load(), shown.load(), atEdge.load(), noMovie.load());
	}
}
