#include "game/Compass.h"

#include "game/RemotePlayers.h"
#include "Config.h"
#include "game/GameStop.h"
#include "game/HeightArrow.h"
#include "game/HookChain.h"
#include "game/Hud.h"
#include "game/UiPanel.h"
#include "game/MenuIcons.h"
#include "game/OpenMenus.h"
#include "game/Party.h"
#include "MainThread.h"
#include "Text.h"

namespace Compass
{
	void DrawPlayerMark(Scaleform::GFx::Value& a_graphics, std::uint32_t a_playerId, PingGestures::Level a_arrow);

	namespace
	{
		using GValue = Scaleform::GFx::Value;

		// The compass bar (the same HUDCompassWidget in both HUDs, see Surface) is 304 px across and shows about 100 degrees (N and E are 272 px apart).
		constexpr float PIXELS_PER_DEGREE = 3.02f;
		constexpr float HALF_WIDTH = 148.0f;  // past this they're pinned to the edge
		enum class Shape
		{
			kCircle,
			kSquare,
			kDiamond,
			kTriangle,
		};

		struct Marker
		{
			std::uint32_t    color;
			Shape            shape;
			std::string_view key;  // its name's text key, for the player list
		};

		constexpr std::array<Marker, 4> MARKERS{ {
			{ 0x4FC3F7, Shape::kCircle, "compass.blue_circle" },
			{ 0xFFB74D, Shape::kSquare, "compass.orange_square" },
			{ 0xF06292, Shape::kDiamond, "compass.pink_diamond" },
			{ 0xB39DDB, Shape::kTriangle, "compass.purple_triangle" },
		} };

		const Marker& MarkerOf(std::uint32_t a_playerId)
		{
			return MARKERS[a_playerId % MARKERS.size()];
		}

		// A marker on the compass: a friend (their shape) or a ping (a ring in the pinger's color), each player's own.
		struct Target
		{
			std::uint32_t id;       // the player: the friend, or who pinged
			bool          ping;
			float         x;        // on the compass
			bool          pinned;   // off to the side or behind: shown at the edge, dimmer
			PingGestures::Level arrow = PingGestures::Level::kSame;  // a friend's only
		};

		// What each marker was last given (UI thread only): a value that has not changed is not written
		// again, so a HUD with nobody near shows no writes at all.
		struct Placed
		{
			float x = 0.0f;
			bool  pinned = false;
			bool  visible = false;
			PingGestures::Level arrow = PingGestures::Level::kSame;
		};

		using AdvanceFn = void (*)(RE::IMenu*, float, std::uint64_t);

		// A compass the markers are drawn on, each in its own menu's movie, written from inside that menu's own update
		// (its AdvanceMovie, hooked). On foot it is the HUD's; in power armor the HUD's is hidden and PowerArmorHUDMenu
		// (PowerArmorHUDMenu.swf, a menu of its own) shows its compass, the same HUDCompassWidget with the same 304 px
		// bar, at its root: markers drawn only on the HUD's were missing in power armor. Both get them.
		struct Surface
		{
			const char* path;
			// Players we have made a marker for (UI thread only). The markers themselves are looked up by name every
			// time: loading a save rebuilds the HUD, maybe at the same address, and the power armor HUD is made anew
			// each time the player gets in; a kept reference would point at a destroyed object.
			std::set<std::uint64_t>         markerIds;
			std::map<std::uint64_t, Placed> placed;
			std::atomic<bool>               queued{ false };  // an update waits for its menu's next update
			std::atomic<std::uint32_t>      shown{ 0 };
			std::atomic<std::uint32_t>      advances{ 0 };
			AdvanceFn                       original = nullptr;
		};
		Surface hudCompass{ "root.BottomCenterGroup_mc.CompassWidget_mc" };
		Surface armorCompass{ "root.CompassWidget_mc" };

		// A marker's key in markerIds and placed: a friend's and a ping of theirs are two markers.
		std::uint64_t KeyOf(std::uint32_t a_playerId, bool a_ping)
		{
			return (static_cast<std::uint64_t>(a_ping) << 32) | a_playerId;
		}
		// While a loading screen is up (Hud::LoadingScreenUp) the HUD is being torn down or rebuilt; no
		// marker is touched until it has closed. Crashes in the HUD's render tree on loading screens
		// pointed here (TreeNode::SetVisible on the render thread, no plugin frame).
		std::atomic<std::uint32_t> skippedLoading{ 0 };
		// Nor while another menu is up (a conversation, the Pip-Boy, the workshop): the HUD hides and
		// rearranges itself then, and a host crashed in the HUD's render tree as a conversation opened,
		// with the markers being moved every frame by the dialogue camera turning the player.
		std::atomic<std::uint32_t> skippedMenus{ 0 };
		// Which threads the frame and the UI task ran on (distinct ids seen), for the crash reports.
		std::mutex                 threadsLock;
		std::set<std::thread::id>  frameThreads;
		std::set<std::thread::id>  uiThreads;

		void Seen(std::set<std::thread::id>& a_threads)
		{
			std::scoped_lock l{ threadsLock };
			a_threads.insert(std::this_thread::get_id());
		}

		// Menus during which the HUD is left alone. Asked of OpenMenus, never the UI: from the HUD's update,
		// which runs beside the main thread's drawing, a reference to a menu can decide which thread destroys
		// a closing one, and the workshop menu destroyed mid-draw deadlocks the game.
		bool OtherMenuOpen()
		{
			using enum OpenMenus::Menu;
			return GameStop::Now() || OpenMenus::AnyOpen({ kDialogue, kPipboy, kWorkshop, kLooks, kPowerArmorMod });
		}

		std::atomic<std::uint32_t> made{ 0 };

		float WrapDegrees(float a_degrees)
		{
			while (a_degrees > 180.0f) {
				a_degrees -= 360.0f;
			}
			while (a_degrees < -180.0f) {
				a_degrees += 360.0f;
			}
			return a_degrees;
		}

		bool Draw(GValue& a_graphics, const char* a_method, std::initializer_list<GValue> a_args)
		{
			return a_graphics.Invoke(a_method, nullptr, a_args.begin(), a_args.size());
		}

		// Each player slot gets its own shape as well as its own color.
		void DrawShape(GValue& a_graphics, Shape a_shape)
		{
			switch (a_shape) {
			case Shape::kCircle:
				Draw(a_graphics, "drawCircle", { GValue(0.0), GValue(0.0), GValue(6.0) });
				break;
			case Shape::kSquare:
				Draw(a_graphics, "drawRect", { GValue(-5.5), GValue(-5.5), GValue(11.0), GValue(11.0) });
				break;
			case Shape::kDiamond:
				Draw(a_graphics, "moveTo", { GValue(0.0), GValue(-7.5) });
				Draw(a_graphics, "lineTo", { GValue(6.5), GValue(0.0) });
				Draw(a_graphics, "lineTo", { GValue(0.0), GValue(7.5) });
				Draw(a_graphics, "lineTo", { GValue(-6.5), GValue(0.0) });
				Draw(a_graphics, "lineTo", { GValue(0.0), GValue(-7.5) });
				break;
			case Shape::kTriangle:
				Draw(a_graphics, "moveTo", { GValue(0.0), GValue(6.5) });
				Draw(a_graphics, "lineTo", { GValue(7.0), GValue(-6.0) });
				Draw(a_graphics, "lineTo", { GValue(-7.0), GValue(-6.0) });
				Draw(a_graphics, "lineTo", { GValue(0.0), GValue(6.5) });
				break;
			}
		}

		// The arrow over or under a friend's shape, clear of it and of a ping's ring round it (10 px), in the same line and
		// fill. The compass is 24 px above the bottom of the HUD's safe area, so the one below has room.
		void DrawArrow(GValue& a_graphics, PingGestures::Level a_arrow)
		{
			if (a_arrow == PingGestures::Level::kSame) {
				return;
			}
			const double side = a_arrow == PingGestures::Level::kAbove ? -1.0 : 1.0;  // y grows downwards
			Draw(a_graphics, "moveTo", { GValue(0.0), GValue(side * 18.0) });
			Draw(a_graphics, "lineTo", { GValue(5.0), GValue(side * 12.0) });
			Draw(a_graphics, "lineTo", { GValue(-5.0), GValue(side * 12.0) });
			Draw(a_graphics, "lineTo", { GValue(0.0), GValue(side * 18.0) });
		}

		std::string ChildName(std::uint64_t a_key)
		{
			return std::format("{}{}", (a_key >> 32) ? "f4mpPing" : "f4mpMarker", static_cast<std::uint32_t>(a_key));
		}

		// The marker on the compass, if it's there.
		std::optional<GValue> FindShape(GValue& a_compass, std::uint64_t a_key)
		{
			const auto name = ChildName(a_key);
			GValue arg{ name.c_str() };
			GValue shape;
			if (!a_compass.Invoke("getChildByName", &shape, &arg, 1) || !shape.IsDisplayObject()) {
				return std::nullopt;
			}
			return shape;
		}

		// The marker, outlined in black so it stands out from the HUD, centered on (0, 0): a friend's shape filled in
		// their color, or a ping, a ring in the pinger's color round a dot (it fits round the pinger's own shape).
		std::optional<GValue> MakeShape(Scaleform::GFx::Movie* a_movie, GValue& a_compass, std::uint64_t a_key, PingGestures::Level a_arrow)
		{
			const auto& marker = MarkerOf(static_cast<std::uint32_t>(a_key));
			GValue shape;
			a_movie->CreateObject(&shape, "flash.display.Shape");
			GValue graphics;
			if (!shape.IsDisplayObject() || !shape.GetMember("graphics", &graphics)) {
				return std::nullopt;
			}
			const auto name = ChildName(a_key);
			shape.SetMember("name", GValue(name.c_str()));
			if (a_key >> 32) {
				Draw(graphics, "lineStyle", { GValue(4.5), GValue(0x101010u), GValue(0.9) });
				Draw(graphics, "drawCircle", { GValue(0.0), GValue(0.0), GValue(10.0) });
				Draw(graphics, "lineStyle", { GValue(2.5), GValue(marker.color), GValue(1.0) });
				Draw(graphics, "drawCircle", { GValue(0.0), GValue(0.0), GValue(10.0) });
				Draw(graphics, "lineStyle", { GValue(1.0), GValue(0x101010u), GValue(0.9) });
				Draw(graphics, "beginFill", { GValue(marker.color), GValue(1.0) });
				Draw(graphics, "drawCircle", { GValue(0.0), GValue(0.0), GValue(3.0) });
				Draw(graphics, "endFill", {});
			} else {
				DrawPlayerMark(graphics, static_cast<std::uint32_t>(a_key), a_arrow);
			}
			if (!a_compass.Invoke("addChild", nullptr, &shape, 1)) {
				return std::nullopt;
			}
			++made;
			return shape;
		}

		// Inside the menu's own update (HudAdvance, ArmorHudAdvance).
		void Apply(Surface& a_surface, RE::IMenu* a_hud, const std::vector<Target>& a_targets)
		{
			Seen(uiThreads);
			if (Hud::LoadingScreenUp()) {
				++skippedLoading;
				return;
			}
			if (OtherMenuOpen()) {
				++skippedMenus;
				return;
			}
			const auto movie = a_hud->uiMovie.get();
			GValue     compass;
			if (!movie || !movie->GetVariable(&compass, a_surface.path) || !compass.IsDisplayObject()) {
				return;
			}
			std::uint32_t visible = 0;
			for (const auto& target : a_targets) {
				const auto key = KeyOf(target.id, target.ping);
				auto       shape = FindShape(compass, key);
				if (!shape) {
					shape = MakeShape(movie, compass, key, target.arrow);
					if (!shape) {
						continue;
					}
					a_surface.markerIds.insert(key);
					a_surface.placed.erase(key);  // a fresh shape: everything below is written once
					a_surface.placed[key].arrow = target.arrow;
					shape->SetMember("y", GValue(0.0));
				}
				auto& was = a_surface.placed[key];
				if (was.arrow != target.arrow) {
					if (GValue graphics; shape->GetMember("graphics", &graphics)) {
						DrawPlayerMark(graphics, target.id, target.arrow);
					}
					was.arrow = target.arrow;
				}
				if (was.x != target.x) {
					shape->SetMember("x", GValue(static_cast<double>(target.x)));
					was.x = target.x;
				}
				if (!was.visible || was.pinned != target.pinned) {
					shape->SetMember("alpha", GValue(target.pinned ? 0.5 : 1.0));
					was.pinned = target.pinned;
				}
				if (!was.visible) {
					shape->SetMember("visible", GValue(true));
					was.visible = true;
				}
				++visible;
			}
			for (const auto id : a_surface.markerIds) {
				if (std::ranges::none_of(a_targets, [&](const Target& a_target) { return KeyOf(a_target.id, a_target.ping) == id; })) {
					auto& was = a_surface.placed[id];
					if (!was.visible) {
						continue;
					}
					if (auto shape = FindShape(compass, id)) {
						shape->SetMember("visible", GValue(false));
					}
					was.visible = false;
				}
			}
			a_surface.shown = visible;
		}

		// The markers are written from inside the HUD menu's own AdvanceMovie, after the engine's update of
		// it: F4SE's UI tasks (and our frame task, before the game work moved to the main thread) run on the
		// game's job threads while the engine advances menus in a job of its own and the main thread draws
		// them, and marker writes from there were behind the crashes in Scaleform's render tree (loads, a
		// conversation opening). In the HUD's own update nothing else touches the HUD movie. The plugin posts
		// no UI task at all any more (a test reads the source).
		constexpr std::size_t ADVANCE_MOVIE_INDEX = 0x04;  // IMenu::AdvanceMovie
		std::atomic<std::uintptr_t> hookedHudVtable{ 0 };
		std::atomic<bool>           hookedArmorHud{ false };
		std::mutex                  targetsLock;
		std::vector<Target>         latestTargets;  // from the frame task, for the next HUD update
		Stopped                     armorStopped;   // main thread

		// After the menu's own update: the update queued for this compass, if any. One queued before a load (or its
		// loading screen) names a HUD that is being torn down and rebuilt; it is dropped, and Frame queues a fresh one
		// once the HUD has settled.
		void Update(Surface& a_surface, RE::IMenu* a_menu)
		{
			if (Hud::LoadingScreenUp() || !Hud::IsSettled()) {
				a_surface.queued = false;
				return;
			}
			if (!a_surface.queued.exchange(false)) {
				return;
			}
			std::vector<Target> targets;
			{
				std::scoped_lock l{ targetsLock };
				targets = latestTargets;
			}
			Apply(a_surface, a_menu, targets);
		}

		void HudAdvance(RE::IMenu* a_this, float a_timeDelta, std::uint64_t a_time)
		{
			hudCompass.original(a_this, a_timeDelta, a_time);
			++hudCompass.advances;
			if (Hud::LoadingScreenUp() || !Hud::IsSettled()) {
				hudCompass.queued = false;
				return;
			}
			Hud::OnHudAdvance(a_this, !OtherMenuOpen());
			UiPanel::OnHudAdvance(a_this);
			// The icons over friends in a menu (MenuIcons), queued by their own frame.
			MenuIcons::OnHudAdvance(a_this);
			Update(hudCompass, a_this);
		}

		// The power armor HUD's update: only the markers on its compass.
		void ArmorHudAdvance(RE::IMenu* a_this, float a_timeDelta, std::uint64_t a_time)
		{
			armorCompass.original(a_this, a_timeDelta, a_time);
			++armorCompass.advances;
			Update(armorCompass, a_this);
		}

		// The power armor HUD is made each time the player gets in and let go when they get out, so it is not looked
		// up (OpenMenus): its class's update is hooked in its vtable, found by the address library, once.
		void HookArmorHud()
		{
			if (hookedArmorHud.exchange(true)) {
				return;
			}
			MainThread::Assert("Compass::HookArmorHud");
			const auto vtable = RE::VTABLE::PowerArmorHUDMenu[0].address();
			const auto slot = vtable + sizeof(void*) * ADVANCE_MOVIE_INDEX;
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), 0), "Compass: the power armor HUD's update");
			armorCompass.original = *reinterpret_cast<AdvanceFn*>(slot);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&ArmorHudAdvance));
			REX::INFO("Compass: hooked the power armor HUD's update (vtable {:X})", vtable);
		}

		void HookHud()
		{
			if (hookedHudVtable != 0) {
				return;  // one HUD class; never patched twice, and the HUD isn't looked up again
			}
			// The plugin's one menu lookup (see OpenMenus): on the main thread, between frames, and for the HUD, which
			// the UI keeps for the whole game; the reference is let go before anything is drawn.
			MainThread::Assert("Compass::HookHud");
			const auto ui = RE::UI::GetSingleton();
			const auto menu = ui ? ui->GetMenu("HUDMenu") : nullptr;
			if (!menu) {
				return;
			}
			const auto vtable = *reinterpret_cast<std::uintptr_t*>(menu.get());
			const auto slot = vtable + sizeof(void*) * ADVANCE_MOVIE_INDEX;
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), 0), "Compass: the HUD's update");
			hudCompass.original = *reinterpret_cast<AdvanceFn*>(slot);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&HudAdvance));
			hookedHudVtable = vtable;
			REX::INFO("Compass: hooked the HUD's update (vtable {:X})", vtable);
		}

		std::map<std::uint32_t, PingGestures::Level> arrows;  // what each friend's arrow last said (main thread)

		// A place as a player's state names it: the interior, or the worldspace outside.
		std::pair<std::uint32_t, std::uint32_t> PlaceOf(const RE::TESObjectCELL& a_cell)
		{
			return a_cell.IsInterior() ? std::pair{ a_cell.GetFormID(), 0u } :
			                             std::pair{ 0u, a_cell.worldSpace ? a_cell.worldSpace->GetFormID() : 0u };
		}

		// Which way the compass is turned, in degrees: the camera's way, not the body's. In third person the player looks round while the
		// body stands still, and the game's own compass turns by PlayerCamera::heading (+9B9650, ID 2220158; the power armor dial too:
		// +10515A0, ID 2248874), which the camera sets each frame from the player's angle and how far it is turned from it (+1026940, ID
		// 2248338). (There it adds the cell's north, as it does to each place's bearing: between the two it makes no difference.)
		float CompassHeading(const RE::PlayerCharacter& a_player)
		{
			const auto camera = RE::PlayerCamera::GetSingleton();
			return (camera && std::isfinite(camera->heading) ? camera->heading : a_player.data.angle.z) * 180.0f / std::numbers::pi_v<float>;
		}

		std::atomic<float> lastHeading{ 0.0f };  // Describe

		std::vector<Target> FindTargets()
		{
			std::vector<Target> targets;
			const auto friends = RemotePlayers::List();
			std::erase_if(arrows, [&](const auto& a_entry) {
				return std::ranges::none_of(friends, [&](const auto& a_info) { return a_info.id == a_entry.first; });
			});
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell) {
				return targets;
			}
			const auto here = PlaceOf(*cell);
			const auto& position = player->data.location;
			const float heading = CompassHeading(*player);
			lastHeading = heading;
			const auto  add = [&](std::uint32_t a_id, bool a_ping, float a_x, float a_y, PingGestures::Level a_arrow = PingGestures::Level::kSame) {
				const float dx = a_x - position.x;
				const float dy = a_y - position.y;
				if (dx * dx + dy * dy < 1.0f) {
					if (a_arrow != PingGestures::Level::kSame) {
						targets.push_back({ a_id, a_ping, 0.0f, false, a_arrow });  // straight above or below: no way to turn to
					}
					return;
				}
				const float bearing = std::atan2(dx, dy) * 180.0f / std::numbers::pi_v<float>;
				const float x = WrapDegrees(bearing - heading) * PIXELS_PER_DEGREE;
				targets.push_back({ a_id, a_ping, std::clamp(x, -HALF_WIDTH, HALF_WIDTH), std::abs(x) > HALF_WIDTH, a_arrow });
			};
			for (const auto& info : friends) {
				if (info.state && std::pair{ info.state->cell, info.state->worldspace } == here) {
					add(info.id, false, info.state->x, info.state->y, FriendArrow(info.id, info.state->cell, info.state->worldspace, info.state->z));
				}
			}
			// Pings (our own too) in our cell or worldspace, in the pinger's color (Party, PingRules::LIFETIME).
			for (const auto& ping : Party::PingMarkers()) {
				if (std::pair{ ping.cell, ping.worldspace } == here) {
					add(ping.pinger, true, ping.x, ping.y);
				}
			}
			return targets;
		}
	}

	void Frame()
	{
		if (!Hud::LoadingScreenUp()) {
			HookHud();  // the HUD messages go out through it too, markers or not
			HookArmorHud();
		}
		if (!Config::Get().compassMarkers || Hud::LoadingScreenUp() || !Hud::IsSettled()) {
			return;  // the HUD is being torn down or rebuilt (loading screen, or a game load just finished)
		}
		Seen(frameThreads);
		// Out of power armor its HUD is gone and shows nothing: its count of markers is set so (Stopped).
		if (armorStopped.Frame(hudCompass.advances.load(), armorCompass.advances.load())) {
			armorCompass.shown = 0;
		}
		if (OtherMenuOpen()) {
			++skippedMenus;
			return;  // the markers stay where they were until the menu has closed
		}
		auto targets = FindTargets();
		if (targets.empty() && hudCompass.shown.load() == 0 && armorCompass.shown.load() == 0) {
			return;  // nobody to show and nothing showing: the HUD is not touched at all (main menu, loads, playing alone)
		}
		{
			std::scoped_lock l{ targetsLock };
			latestTargets = std::move(targets);
		}
		hudCompass.queued = true;
		armorCompass.queued = true;
	}

	std::string MarkerName(std::uint32_t a_playerId)
	{
		return Text::Get(MarkerOf(a_playerId).key);
	}

	std::uint32_t MarkerColor(std::uint32_t a_playerId)
	{
		return MarkerOf(a_playerId).color;
	}

	int MarkerShape(std::uint32_t a_playerId)
	{
		return static_cast<int>(MarkerOf(a_playerId).shape);
	}

	PingGestures::Level FriendArrow(std::uint32_t a_playerId, std::uint32_t a_cell, std::uint32_t a_worldspace, float a_z)
	{
		MainThread::Assert("Compass::FriendArrow");
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto cell = player ? player->GetParentCell() : nullptr;
		const bool together = cell && PlaceOf(*cell) == std::pair{ a_cell, a_worldspace };
		auto&      arrow = arrows[a_playerId];
		arrow = PingGestures::LevelOf(arrow, HeightArrow::Above(together, together ? player->data.location.z : 0.0f, a_z));
		return arrow;
	}

	// A friend's mark afresh: their shape filled in their color, outlined in black, with its arrow. FriendMap draws the
	// ones on the Pip-Boy's maps with it (declared there, not in Compass.h: see FriendMap.cpp).
	void DrawPlayerMark(Scaleform::GFx::Value& a_graphics, std::uint32_t a_playerId, PingGestures::Level a_arrow)
	{
		const auto& marker = MarkerOf(a_playerId);
		Draw(a_graphics, "clear", {});
		Draw(a_graphics, "lineStyle", { GValue(1.5), GValue(0x101010u), GValue(0.9) });
		Draw(a_graphics, "beginFill", { GValue(marker.color), GValue(1.0) });
		DrawShape(a_graphics, marker.shape);
		DrawArrow(a_graphics, a_arrow);
		Draw(a_graphics, "endFill", {});
	}

	std::string Describe()
	{
		std::string marks;
		{
			std::scoped_lock l{ targetsLock };
			for (const auto& target : latestTargets) {
				marks += std::format("{}{}{}:{:.1f}", marks.empty() ? "" : ",", target.ping ? "ping" : "", target.id, target.x);
			}
		}
		std::scoped_lock l{ threadsLock };
		return std::format("compass: heading={:.1f} marks={} shown={} made={} skippedLoading={} skippedMenus={} frameThreads={} hudThreads={} hudAdvances={} armorShown={} armorAdvances={}",
			WrapDegrees(lastHeading.load()), marks.empty() ? "none" : marks, hudCompass.shown.load(), made.load(), skippedLoading.load(), skippedMenus.load(), frameThreads.size(), uiThreads.size(), hudCompass.advances.load(),
			armorCompass.shown.load(), armorCompass.advances.load());
	}
}
