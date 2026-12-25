#include "game/FriendMap.h"

#include "game/FriendMapPlace.h"

#include "Config.h"
#include "game/Compass.h"
#include "game/Hud.h"
#include "game/HookChain.h"
#include "game/OpenMenus.h"
#include "game/RemotePlayers.h"
#include "MainThread.h"
#include "Protocol.h"

// Compass.cpp's: a player's mark on the compass, about 13 px across and centered on (0, 0), with its height arrow over or
// under it, into a Flash Graphics it clears first. Declared here, not in Compass.h, which would then write to the UI by the UI-hold
// test's count (a header names the Scaleform value; the guard looks for the files that use it).
namespace Compass
{
	void DrawPlayerMark(Scaleform::GFx::Value& a_graphics, std::uint32_t a_playerId, PingGestures::Level a_arrow);
}

namespace FriendMap
{
	namespace
	{
		using GValue = Scaleform::GFx::Value;
		using FriendMapPlace::Map;
		using FriendMapPlace::Point;

		// Pipboy_MapPage.swf, under PipboyMenu.swf's root.Menu_mc (the PipboyMenu class): its CurrentPage is the map
		// page while the map is up, with a holder per map; each holder's MarkerHolder_mc holds the page's markers,
		// its markerArray their data (world x and y, the clip the page placed, whether it is clamped to the edge).
		constexpr const char* MENU_PATH = "root.Menu_mc";
		constexpr std::uint32_t MAX_SAMPLES = 24;
		// Our marks are the page's own markers' size times fFriendsOnMapScale (FriendMapPlace::MarkScale), their names in
		// NAME_SIZE beside them, clear of the mark.
		constexpr std::size_t NAME_LENGTH = 24;
		constexpr double      NAME_SIZE = 13.0;  // 15 up to 0.24.0
		constexpr const char* OUR_PREFIX = "f4mpFriend";

		struct MapSpot
		{
			bool  shown = false;
			Point at;
		};

		struct Target
		{
			std::uint32_t id = 0;
			std::string   name;
			MapSpot       world;   // on the world map
			MapSpot       local;   // on the local map
			bool          inside = false;  // in an interior: the world map shows its way out
			PingGestures::Level arrow = PingGestures::Level::kSame;  // above or below us, in our interior or land
		};

		std::mutex          targetsLock;
		std::vector<Target> latestTargets;  // from the main thread's frame, for the menu's next update
		Target              latestSelf;     // our own player's spots, where the page draws our arrow (id 0)
		double              latestScale = 1.0;  // fFriendsOnMapScale, as the frame read it
		std::atomic<bool>   updateQueued{ false };

		// Bookkeeping of the menu's own update (that thread only).
		struct Placed
		{
			double x = 0.0;
			double y = 0.0;
			double scale = 0.0;
			double alpha = 0.0;
			bool   visible = false;
			PingGestures::Level arrow = PingGestures::Level::kSame;
		};
		struct MapBook
		{
			std::set<std::uint32_t>            made;    // friends we have made a mark for on this map
			std::map<std::uint32_t, Placed>    placed;  // what each mark was last given: unchanged values aren't written again
			std::uint32_t                      children = 0;  // the layer's children at our last write
			std::optional<std::uint32_t>       arrow;   // the layer's index of the page's arrow for us, as last found
			std::uint32_t                      missChildren = 0;  // the layer's children and our spot when a whole read found no arrow
			Point                              missAt;
			std::chrono::steady_clock::time_point missWhen;  // and when: a miss is trusted for MISS_HOLD only
		};
		std::array<MapBook, 2> books;
		// A whole read that found no arrow is not made again for the same children and spot for this long. Not for good: the
		// books outlive the Pip-Boy (its pages are made again each time it opens), and the game is paused under it, so the
		// same count and spot come back, and a miss while the page had not yet placed its arrow would leave it under our
		// marks for the rest of the game where we stand.
		constexpr auto MISS_HOLD = std::chrono::seconds(1);

		// What the last update of each map found, for Probe and Describe.
		struct Seen
		{
			std::uint32_t markers = 0;
			std::uint32_t samples = 0;
			std::uint32_t used = 0;
			double        worst = 0.0;
			bool          fallback = false;
			bool          fitted = false;
			double        markerScale = 0.0;
			double        markScale = 0.0;  // what our marks were given
			Point         scale;
			Point         offset;
			std::uint32_t shown = 0;
			// Our own arrow: whether the page's was found near our spot, where, and whether it is on top after the update.
			bool          ownFound = false;
			bool          ownTop = false;
			bool          ownLooked = false;  // a friend was drawn and our spot is on this map: looked for
			std::uint32_t ownIndex = 0;
			std::uint32_t children = 0;
			Point         ownAt;
			double        ownNearest = -1.0;  // the nearest friend's mark from our spot, in the layer's pixels (-1: none)
			std::map<std::uint32_t, Point> at;  // where each friend drawn was put, in the layer's pixels
		};
		std::mutex             seenLock;
		std::array<Seen, 2>    seen;

		std::atomic<std::uint32_t> advances{ 0 };
		std::atomic<std::uint32_t> updates{ 0 };
		std::atomic<std::uint32_t> made{ 0 };
		std::atomic<std::uint32_t> fitFailures{ 0 };
		std::atomic<std::uint32_t> noPage{ 0 };
		std::atomic<std::uint32_t> shownNow{ 0 };
		std::atomic<std::uint32_t> arrowRaises{ 0 };  // our own arrow put back over our friends' marks
		std::atomic<int>           mapUp{ -1 };  // the map the last update found up (Map), -1 none: another page
		std::atomic<std::uintptr_t> hookedVtable{ 0 };

		// Interiors' ways out (main thread), from the interiors' doors the game holds: read when first wanted, and again
		// (not more often than READ_AGAIN) when an interior is asked for whose doors are not among them.
		FriendMapPlace::Doors doors;
		bool                  doorsRead = false;
		constexpr auto        READ_AGAIN = std::chrono::seconds(30);
		std::chrono::steady_clock::time_point lastRead;
		std::uint32_t                         reads = 0;
		// What the last read went through (dev: friendmap doors).
		struct DoorScan
		{
			std::uint32_t refs = 0;        // references the game holds
			std::uint32_t interior = 0;    // ...in an interior
			std::uint32_t teleports = 0;   // ...that are doors with a way through
			std::uint32_t unresolved = 0;  // ...whose far door the game does not hold
			std::uint32_t toInterior = 0;
			std::uint32_t toExterior = 0;
			std::uint32_t noWorld = 0;     // ...to an exterior cell with no worldspace
		};
		DoorScan lastScan;
		std::uint32_t         lastOutside = 0;  // the worldspace we were last outside in (an interior with no way out)

		double NumberOf(const GValue& a_value, double a_default = 0.0)
		{
			switch (a_value.GetType()) {
			case Scaleform::GFx::Value::ValueType::kNumber:
				return a_value.GetNumber();
			case Scaleform::GFx::Value::ValueType::kInt:
				return a_value.GetInt();
			case Scaleform::GFx::Value::ValueType::kUInt:
				return a_value.GetUInt();
			default:
				return a_default;
			}
		}

		std::optional<double> Member(const GValue& a_object, const char* a_name)
		{
			GValue value;
			if (!a_object.GetMember(a_name, &value)) {
				return std::nullopt;
			}
			const double number = NumberOf(value, std::numeric_limits<double>::quiet_NaN());
			return std::isfinite(number) ? std::optional{ number } : std::nullopt;
		}

		std::optional<Point> PointOf(const GValue& a_object, const char* a_name)
		{
			GValue point;
			if (!a_object.GetMember(a_name, &point) || !point.IsObject()) {
				return std::nullopt;
			}
			const auto x = Member(point, "x");
			const auto y = Member(point, "y");
			return x && y ? std::optional{ Point{ *x, *y } } : std::nullopt;
		}

		// ---- the main thread's side ----

		// A worldspace's map: its parent's, for a worldspace inside another (they share its coordinates).
		std::uint32_t MapWorld(const RE::TESWorldSpace* a_world)
		{
			for (int i = 0; a_world && a_world->parentWorld && i < 8; ++i) {
				a_world = a_world->parentWorld;
			}
			return a_world ? a_world->GetFormID() : 0;
		}

		std::uint32_t MapWorld(std::uint32_t a_worldId)
		{
			return a_worldId ? MapWorld(RE::TESForm::GetFormByID<RE::TESWorldSpace>(a_worldId)) : 0;
		}

		// The cell a reference is in, loaded or not: one in a cell the game has not loaded (a far door, a location's marker)
		// holds no parent cell, but the cell it is saved with says where it is (a worldspace's persistent cell for one
		// outside, which names the worldspace).
		RE::TESObjectCELL* CellOf(const RE::TESObjectREFR& a_ref)
		{
			const auto cell = a_ref.GetParentCell();
			return cell ? cell : a_ref.GetSaveParentCell();
		}

		// Every interior door with a way through it whose far door the game holds (read again when an interior is wanted
		// that is not among them: a mod's door placed at run time).
		void ReadDoors()
		{
			doorsRead = true;
			lastRead = std::chrono::steady_clock::now();
			++reads;
			doors = {};
			DoorScan scan;
			// Each door with the door it leads to, whose own cell says where that is (looked up after the forms' lock).
			std::vector<std::pair<FriendMapPlace::Door, RE::ObjectRefHandle>> found;
			{
				const auto& [map, lock] = RE::TESForm::GetAllForms();
				RE::BSAutoReadLock l{ lock };
				if (!map) {
					return;
				}
				for (const auto& [id, form] : *map) {
					const auto ref = form ? form->As<RE::TESObjectREFR>() : nullptr;
					if (!ref) {
						continue;
					}
					++scan.refs;
					const auto cell = CellOf(*ref);
					if (!cell || !cell->IsInterior() || !ref->extraList || !Protocol::IsShareableRef(id)) {
						continue;
					}
					++scan.interior;
					const auto teleport = ref->extraList->GetByType<RE::ExtraTeleport>();
					const auto data = teleport ? teleport->teleportData : nullptr;
					if (!data) {
						continue;
					}
					++scan.teleports;
					if (!data->linkedDoor) {
						++scan.unresolved;
						continue;
					}
					found.emplace_back(FriendMapPlace::Door{ cell->GetFormID(), 0, 0, { data->position.x, data->position.y } }, data->linkedDoor);
				}
			}
			for (auto& [door, handle] : found) {
				const auto linked = handle.get();
				const auto there = linked ? CellOf(*linked) : nullptr;
				if (!there) {
					++scan.unresolved;
					continue;
				}
				if (there->IsInterior()) {
					door.toCell = there->GetFormID();
					++scan.toInterior;
				} else if ((door.toWorld = MapWorld(there->worldSpace)) != 0) {
					++scan.toExterior;
				} else {
					++scan.noWorld;
				}
				doors.Add(door);
			}
			lastScan = scan;
			const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - lastRead);
			REX::INFO("FriendMap: {} interior doors in {} interiors, read in {} ms (read {}: {} references, {} in interiors, {} doors, {} unresolved, {} to an interior, {} out, {} out with no worldspace)",
				doors.Count(), doors.Interiors(), took.count(), reads, scan.refs, scan.interior, scan.teleports, scan.unresolved, scan.toInterior, scan.toExterior, scan.noWorld);
		}

		// The way out by the interior's location: the world location marker of its location, or of the nearest location
		// above it that has one (the spot the game itself names for a place out in the world, near its way in).
		std::optional<FriendMapPlace::Spot> LocationWayOut(std::uint32_t a_cell)
		{
			const auto cell = RE::TESForm::GetFormByID<RE::TESObjectCELL>(a_cell);
			auto       location = cell && cell->IsInterior() ? cell->GetLocation() : nullptr;
			for (int i = 0; location && i < 8; ++i, location = location->parentLoc) {
				const auto marker = location->worldLocMarker.get();
				const auto there = marker ? CellOf(*marker) : nullptr;
				if (!there || there->IsInterior()) {
					continue;
				}
				if (const auto world = MapWorld(there->worldSpace); world != 0) {
					return FriendMapPlace::Spot{ world, { marker->data.location.x, marker->data.location.y } };
				}
			}
			return std::nullopt;
		}

		std::optional<FriendMapPlace::Spot> DoorWayOut(std::uint32_t a_cell)
		{
			if (!doorsRead || (!doors.Knows(a_cell) && std::chrono::steady_clock::now() - lastRead >= READ_AGAIN)) {
				ReadDoors();
			}
			return doors.ExteriorOf(a_cell);
		}

		// The way out of an interior: through its doors (the door outside, as the game shows the player), else by its
		// location's marker.
		std::optional<FriendMapPlace::Spot> WayOut(std::uint32_t a_cell)
		{
			if (auto out = DoorWayOut(a_cell)) {
				return out;
			}
			return LocationWayOut(a_cell);
		}

		// The friends to draw, and in a_self where the page draws our own arrow: on the local map where we stand, on the world
		// map where we stand outside or at our interior's way out (as the game shows the player).
		std::vector<Target> FindTargets(Target& a_self)
		{
			std::vector<Target> targets;
			a_self = {};
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell) {
				return targets;
			}
			// The world map shows the worldspace we are in, or for an interior the one its way out leads to.
			const bool          inside = cell->IsInterior();
			const std::uint32_t ourCell = inside ? cell->GetFormID() : 0;
			if (!inside) {
				lastOutside = MapWorld(cell->worldSpace);
			}
			// Inside with no way out known (a sealed vault), the world we were last outside in.
			std::optional<std::uint32_t> ourWorld;
			const auto                   world = [&]() {
                if (!ourWorld) {
                    const auto out = inside ? WayOut(ourCell) : std::nullopt;
                    ourWorld = out ? out->worldspace : lastOutside;
                }
                return *ourWorld;
			};
			for (const auto& info : RemotePlayers::List()) {
				if (!info.state) {
					continue;
				}
				const auto& state = *info.state;
				Target      target{ info.id, info.name.substr(0, NAME_LENGTH) };
				if (state.cell != 0) {
					target.inside = true;
					target.local = { inside && state.cell == ourCell, { state.x, state.y } };
					if (const auto out = WayOut(state.cell); out && out->worldspace != 0 && out->worldspace == world()) {
						target.world = { true, out->at };
					}
				} else if (state.worldspace != 0) {
					const auto theirs = MapWorld(state.worldspace);
					target.world = { theirs != 0 && theirs == world(), { state.x, state.y } };
					target.local = { !inside && theirs == world(), { state.x, state.y } };
				}
				if (target.world.shown || target.local.shown) {
					target.arrow = Compass::FriendArrow(info.id, state.cell, state.worldspace, state.z);
					targets.push_back(std::move(target));
				}
			}
			if (!targets.empty()) {
				const Point here{ player->data.location.x, player->data.location.y };
				a_self.local = { true, here };
				if (!inside) {
					a_self.world = { true, here };
				} else if (const auto out = WayOut(ourCell); out && out->worldspace != 0 && out->worldspace == world()) {
					a_self.world = { true, out->at };
					a_self.inside = true;
				}
			}
			return targets;
		}

		// ---- the menu's own update ----

		std::string ChildName(std::uint32_t a_id)
		{
			return std::format("{}{}", OUR_PREFIX, a_id);
		}

		std::optional<GValue> FindMark(GValue& a_layer, std::uint32_t a_id)
		{
			const auto name = ChildName(a_id);
			GValue     arg{ name.c_str() };
			GValue     mark;
			if (!a_layer.Invoke("getChildByName", &mark, &arg, 1) || !mark.IsDisplayObject()) {
				return std::nullopt;
			}
			return mark;
		}

		// The friend's name beside their mark, in the Pip-Boy's own font, in their color with a dark edge.
		void AddName(Scaleform::GFx::Movie* a_movie, GValue& a_mark, const std::string& a_name, std::uint32_t a_color)
		{
			if (a_name.empty()) {
				return;
			}
			GValue field;
			a_movie->CreateObject(&field, "flash.text.TextField");
			GValue format;
			a_movie->CreateObject(&format, "flash.text.TextFormat");
			if (!field.IsDisplayObject() || !format.IsObject()) {
				return;
			}
			format.SetMember("font", GValue("$MAIN_Font_Bold"));
			format.SetMember("size", GValue(NAME_SIZE));
			format.SetMember("color", GValue(a_color));
			field.SetMember("defaultTextFormat", format);
			field.SetMember("embedFonts", GValue(true));
			field.SetMember("autoSize", GValue("left"));
			field.SetMember("selectable", GValue(false));
			field.SetMember("mouseEnabled", GValue(false));
			field.SetMember("text", GValue(a_name.c_str()));
			field.SetMember("x", GValue(9.0));
			field.SetMember("y", GValue(-10.0));
			const GValue glowArgs[]{ GValue(0x000000u), GValue(1.0), GValue(3.0), GValue(3.0), GValue(4.0) };
			GValue       glow;
			a_movie->CreateObject(&glow, "flash.filters.GlowFilter", glowArgs, static_cast<std::uint32_t>(std::size(glowArgs)));
			if (glow.IsObject()) {
				GValue filters;
				a_movie->CreateArray(&filters);
				filters.PushBack(glow);
				field.SetMember("filters", filters);
			}
			a_mark.Invoke("addChild", nullptr, &field, 1);
		}

		// A friend's mark: their shape filled in their color, outlined in black, centered on their spot, and their name.
		// A MovieClip, as the page's own markers are: the page walks the layer's children as MovieClips (ClearMarkers
		// reads each one's markerId), and anything else there would stop it with an error.
		std::optional<GValue> MakeMark(Scaleform::GFx::Movie* a_movie, GValue& a_layer, const Target& a_target)
		{
			const auto color = Compass::MarkerColor(a_target.id);
			GValue     clip;
			a_movie->CreateObject(&clip, "flash.display.MovieClip");
			GValue graphics;
			if (!clip.IsDisplayObject() || !clip.GetMember("graphics", &graphics)) {
				return std::nullopt;
			}
			clip.SetMember("name", GValue(ChildName(a_target.id).c_str()));
			clip.SetMember("mouseEnabled", GValue(false));
			clip.SetMember("mouseChildren", GValue(false));
			Compass::DrawPlayerMark(graphics, a_target.id, a_target.arrow);
			if (Config::Get().friendsOnMapNames) {
				AddName(a_movie, clip, a_target.name, color);
			}
			if (!a_layer.Invoke("addChild", nullptr, &clip, 1)) {
				return std::nullopt;
			}
			++made;
			return clip;
		}

		// The page's markers, sampled: their world spot on the map's axes and where the page put them.
		std::vector<FriendMapPlace::Sample> ReadSamples(const GValue& a_holder, Map a_map, const FriendMapPlace::Corners& a_corners, Seen& a_seen, double& a_markerScale)
		{
			std::vector<FriendMapPlace::Sample> samples;
			GValue                              markers;
			if (!a_holder.GetMember("markerArray", &markers) || !markers.IsArray()) {
				return samples;
			}
			const auto count = markers.GetArraySize();
			a_seen.markers = count;
			a_markerScale = 0.0;
			for (const auto index : FriendMapPlace::SampleIndices(count, MAX_SAMPLES)) {
				GValue info;
				if (!markers.GetElement(index, &info) || !info.IsObject()) {
					continue;
				}
				GValue clamp;
				if (info.GetMember("shouldClamp", &clamp) && clamp.IsBoolean() && clamp.GetBoolean()) {
					continue;  // pinned to the map's edge while off it
				}
				GValue clip;
				if (!info.GetMember("clip", &clip) || !clip.IsDisplayObject()) {
					continue;
				}
				const auto wx = Member(info, "x");
				const auto wy = Member(info, "y");
				const auto px = Member(clip, "x");
				const auto py = Member(clip, "y");
				if (!wx || !wy || !px || !py) {
					continue;
				}
				const auto normalized = FriendMapPlace::Normalized(a_map, a_corners, { *wx, *wy });
				if (!normalized) {
					continue;
				}
				samples.push_back({ *normalized, { *px, *py } });
				// The smallest marker's scale: the page's own for the zoom (the selected one is scaled up).
				if (const auto scale = Member(clip, "scaleX"); scale && *scale > 0.0 && (a_markerScale == 0.0 || *scale < a_markerScale)) {
					a_markerScale = *scale;
				}
			}
			a_seen.samples = static_cast<std::uint32_t>(samples.size());
			return samples;
		}

		// The layer's child a_index, as OwnArrow reads it (nothing: no such child).
		std::optional<FriendMapPlace::LayerChild> ChildAt(GValue& a_layer, std::uint32_t a_index, GValue* a_child = nullptr)
		{
			GValue       child;
			const GValue arg{ static_cast<double>(a_index) };
			if (!a_layer.Invoke("getChildAt", &child, &arg, 1) || !child.IsDisplayObject()) {
				return std::nullopt;
			}
			FriendMapPlace::LayerChild out;
			GValue                     name;
			out.ours = child.GetMember("name", &name) && name.IsString() && std::string_view{ name.GetString() }.starts_with(OUR_PREFIX);
			out.at = { Member(child, "x").value_or(std::nan("")), Member(child, "y").value_or(std::nan("")) };
			out.rotation = Member(child, "rotation").value_or(0.0);
			if (a_child) {
				*a_child = child;
			}
			return out;
		}

		// Our own arrow (the page's marker at our spot) put back on top of the layer, over our friends' marks and names. The
		// index found last is tried first (a few reads); the whole layer is read only when it no longer holds the arrow.
		void RaiseOwnArrow(GValue& a_layer, MapBook& a_book, Point a_ownAt, Seen& a_now)
		{
			a_now.ownLooked = true;
			a_now.ownAt = a_ownAt;
			const auto count = static_cast<std::uint32_t>(Member(a_layer, "numChildren").value_or(0.0));
			a_now.children = count;
			std::optional<std::uint32_t> found;
			if (a_book.arrow && *a_book.arrow < count) {
				if (const auto child = ChildAt(a_layer, *a_book.arrow)) {
					const FriendMapPlace::LayerChild one[]{ *child };
					if (FriendMapPlace::OwnArrow(one, a_ownAt)) {
						found = a_book.arrow;
					}
				}
			}
			if (!found) {
				std::vector<FriendMapPlace::LayerChild> children;
				children.reserve(count);
				for (std::uint32_t i = 0; i < count; ++i) {
					children.push_back(ChildAt(a_layer, i).value_or(FriendMapPlace::LayerChild{ .ours = true }));  // unread: never the arrow
				}
				if (const auto at = FriendMapPlace::OwnArrow(children, a_ownAt)) {
					found = static_cast<std::uint32_t>(*at);
				}
			}
			a_book.arrow = found;
			if (!found) {
				return;
			}
			a_now.ownFound = true;
			a_now.ownIndex = *found;
			a_now.ownTop = !FriendMapPlace::NeedsRaise(*found, count);
			if (a_now.ownTop) {
				return;
			}
			GValue arrow;
			if (!ChildAt(a_layer, *found, &arrow)) {
				return;
			}
			const GValue args[]{ arrow, GValue(static_cast<double>(count - 1)) };
			if (a_layer.Invoke("setChildIndex", nullptr, args, 2)) {
				a_book.arrow = count - 1;
				a_now.ownIndex = count - 1;
				a_now.ownTop = true;
				++arrowRaises;
			}
		}

		void UpdateMap(Scaleform::GFx::Movie* a_movie, const GValue& a_data, GValue& a_holder, Map a_map, const std::vector<Target>& a_targets, const Target& a_self, double a_setting)
		{
			const auto index = static_cast<std::size_t>(a_map);
			auto&      book = books[index];
			Seen       now;
			GValue     layer;
			GValue     texture;
			if (!a_holder.GetMember("MarkerHolder_mc", &layer) || !layer.IsDisplayObject() || !a_holder.GetMember("TextureHolder_mc", &texture) || !texture.IsDisplayObject()) {
				return;
			}
			const char* prefix = a_map == Map::kWorld ? "WorldMap" : "LocalMap";
			const auto  nw = PointOf(a_data, std::format("{}NWCorner", prefix).c_str());
			const auto  ne = PointOf(a_data, std::format("{}NECorner", prefix).c_str());
			const auto  sw = PointOf(a_data, std::format("{}SWCorner", prefix).c_str());
			if (!nw || !ne || !sw) {
				return;
			}
			const FriendMapPlace::Corners corners{ *nw, *ne, *sw };
			double                        markerScale = 0.0;
			const auto                    samples = ReadSamples(a_holder, a_map, corners, now, markerScale);
			const Point                   size{ Member(texture, "width").value_or(0.0), Member(texture, "height").value_or(0.0) };
			const auto                    fit = FriendMapPlace::FitSamples(samples, size);
			if (fit) {
				now.fitted = true;
				now.used = static_cast<std::uint32_t>(fit->used);
				now.worst = fit->worst;
				now.fallback = fit->fallback;
				now.scale = { fit->x.scale, fit->y.scale };
				now.offset = { fit->x.offset, fit->y.offset };
			} else {
				++fitFailures;
			}
			now.markerScale = markerScale;
			const double scale = FriendMapPlace::MarkScale(markerScale, a_setting);
			now.markScale = scale;

			const auto children = static_cast<std::uint32_t>(Member(layer, "numChildren").value_or(0.0));
			const bool raise = children != book.children;  // the page added markers of its own: ours go back on top
			std::set<std::uint32_t> drawn;
			for (const auto& target : a_targets) {
				const auto& spot = a_map == Map::kWorld ? target.world : target.local;
				if (!spot.shown || !fit) {
					continue;
				}
				const auto normalized = FriendMapPlace::Normalized(a_map, corners, spot.at);
				if (!normalized || (a_map == Map::kLocal && !FriendMapPlace::OnMap(*normalized))) {
					continue;  // off the local map's piece of the world
				}
				const auto at = fit->Place(*normalized);
				auto       mark = FindMark(layer, target.id);
				bool       fresh = false;
				if (!mark) {
					mark = MakeMark(a_movie, layer, target);
					if (!mark) {
						continue;
					}
					book.made.insert(target.id);
					book.placed.erase(target.id);
					book.placed[target.id].arrow = target.arrow;
					fresh = true;
				}
				auto& was = book.placed[target.id];
				if (was.arrow != target.arrow) {
					if (GValue graphics; mark->GetMember("graphics", &graphics)) {
						Compass::DrawPlayerMark(graphics, target.id, target.arrow);
					}
					was.arrow = target.arrow;
				}
				if (was.x != at.x) {
					mark->SetMember("x", GValue(at.x));
					was.x = at.x;
				}
				if (was.y != at.y) {
					mark->SetMember("y", GValue(at.y));
					was.y = at.y;
				}
				if (was.scale != scale) {
					mark->SetMember("scaleX", GValue(scale));
					mark->SetMember("scaleY", GValue(scale));
					was.scale = scale;
				}
				// At an interior's door out on the world map: a little faded, as they're not out there themselves.
				const double alpha = a_map == Map::kWorld && target.inside ? 0.7 : 1.0;
				if (was.alpha != alpha) {
					mark->SetMember("alpha", GValue(alpha));
					was.alpha = alpha;
				}
				if (!was.visible) {
					mark->SetMember("visible", GValue(true));
					was.visible = true;
				}
				if (raise && !fresh && children > 0) {
					const GValue args[]{ *mark, GValue(static_cast<double>(children - 1)) };
					layer.Invoke("setChildIndex", nullptr, args, 2);
				}
				drawn.insert(target.id);
				now.at[target.id] = at;
			}
			for (const auto id : book.made) {
				if (drawn.contains(id)) {
					continue;
				}
				auto& was = book.placed[id];
				if (!was.visible) {
					continue;
				}
				if (auto mark = FindMark(layer, id)) {
					mark->SetMember("visible", GValue(false));
				}
				was.visible = false;
			}
			// Our own arrow over our friends' marks (when any is drawn and our spot is on this map).
			const auto& own = a_map == Map::kWorld ? a_self.world : a_self.local;
			const auto  ownNormalized = own.shown && fit ? FriendMapPlace::Normalized(a_map, corners, own.at) : std::nullopt;
			if (!drawn.empty() && ownNormalized && (a_map == Map::kWorld || FriendMapPlace::OnMap(*ownNormalized))) {
				const auto ownAt = fit->Place(*ownNormalized);
				for (const auto& [id, at] : now.at) {
					const double d = std::hypot(at.x - ownAt.x, at.y - ownAt.y);
					now.ownNearest = now.ownNearest < 0.0 ? d : std::min(now.ownNearest, d);
				}
				const auto count = static_cast<std::uint32_t>(Member(layer, "numChildren").value_or(0.0));
				// The whole layer was read for this count and spot a moment ago and held no arrow: not again until either
				// changes or MISS_HOLD has passed.
				const auto clock = std::chrono::steady_clock::now();
				const bool missedHere = !book.arrow && book.missChildren == count && std::hypot(ownAt.x - book.missAt.x, ownAt.y - book.missAt.y) < 1.0 &&
				                        clock - book.missWhen < MISS_HOLD;
				if (!missedHere) {
					RaiseOwnArrow(layer, book, ownAt, now);
					if (!now.ownFound) {
						book.missChildren = count;
						book.missAt = ownAt;
						book.missWhen = clock;
					}
				} else {
					now.ownLooked = true;
					now.ownAt = ownAt;
					now.children = count;
				}
			}
			book.children = static_cast<std::uint32_t>(Member(layer, "numChildren").value_or(0.0));
			now.shown = static_cast<std::uint32_t>(drawn.size());
			std::scoped_lock l{ seenLock };
			seen[index] = now;
		}

		void Apply(RE::IMenu* a_menu, const std::vector<Target>& a_targets, const Target& a_self, double a_setting)
		{
			const auto movie = a_menu->uiMovie.get();
			GValue     menu;
			if (!movie || !movie->GetVariable(&menu, MENU_PATH) || !menu.IsDisplayObject()) {
				++noPage;
				return;
			}
			GValue page;
			GValue data;
			if (!menu.GetMember("CurrentPage", &page) || !page.IsDisplayObject() || !menu.GetMember("DataObj", &data) || !data.IsObject()) {
				++noPage;
				return;
			}
			std::uint32_t shown = 0;
			int           up = -1;
			for (const auto [name, map] : { std::pair{ "WorldMapHolder_mc", Map::kWorld }, std::pair{ "LocalMapHolder_mc", Map::kLocal } }) {
				GValue holder;
				if (!page.GetMember(name, &holder) || !holder.IsDisplayObject()) {
					continue;  // not the map page
				}
				GValue visible;
				if (holder.GetMember("visible", &visible) && visible.IsBoolean() && !visible.GetBoolean()) {
					continue;  // the other map is up; this one is brought up to date when it is
				}
				UpdateMap(movie, data, holder, map, a_targets, a_self, a_setting);
				up = static_cast<int>(map);
				std::scoped_lock l{ seenLock };
				shown += seen[static_cast<std::size_t>(map)].shown;
			}
			shownNow = shown;
			mapUp = up;
			++updates;
		}

		// The Pip-Boy menu's own update: the page's markers are written there by the engine and the page, and nothing
		// else touches its movie meanwhile (the compass's markers are written in the HUD's for the same reason).
		constexpr std::size_t ADVANCE_MOVIE_INDEX = 0x04;  // IMenu::AdvanceMovie
		using AdvanceFn = void (*)(RE::IMenu*, float, std::uint64_t);
		AdvanceFn originalAdvance = nullptr;

		void PipboyAdvance(RE::IMenu* a_this, float a_timeDelta, std::uint64_t a_time)
		{
			originalAdvance(a_this, a_timeDelta, a_time);
			++advances;
			if (Hud::LoadingScreenUp() || !Hud::IsSettled()) {
				updateQueued = false;
				return;
			}
			if (!updateQueued.exchange(false)) {
				return;
			}
			std::vector<Target> targets;
			Target              self;
			double              setting = 1.0;
			{
				std::scoped_lock l{ targetsLock };
				targets = latestTargets;
				self = latestSelf;
				setting = latestScale;
			}
			Apply(a_this, targets, self, setting);
		}

		// By the class's vtable, so the menu is never looked up (OpenMenus); the slot is PipboyMenu's own.
		void HookPipboy()
		{
			if (hookedVtable != 0) {
				return;
			}
			MainThread::Assert("FriendMap::HookPipboy");
			const auto vtable = RE::VTABLE::PipboyMenu[0].address();
			const auto slot = vtable + sizeof(void*) * ADVANCE_MOVIE_INDEX;
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), 0), "FriendMap: the Pip-Boy's update");
			originalAdvance = *reinterpret_cast<AdvanceFn*>(slot);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&PipboyAdvance));
			hookedVtable = vtable;
			REX::INFO("FriendMap: hooked the Pip-Boy's update (vtable {:X})", vtable);
		}
	}

	void Frame()
	{
		if (Hud::LoadingScreenUp() || !Hud::IsSettled()) {
			return;
		}
		HookPipboy();
		if (!OpenMenus::Open(OpenMenus::Menu::kPipboy)) {
			return;
		}
		Target self;
		auto   targets = Config::Get().friendsOnMap ? FindTargets(self) : std::vector<Target>{};
		if (targets.empty() && shownNow.load() == 0) {
			return;  // nobody to show and nothing showing: the Pip-Boy is not touched
		}
		{
			std::scoped_lock l{ targetsLock };
			latestTargets = std::move(targets);
			latestSelf = self;
			latestScale = Config::Get().friendsOnMapScale;
		}
		updateQueued = true;
	}

	std::string Probe()
	{
		// One line (the rig reads a reply's last line), each map's fields with its own prefix (w world, l local).
		std::string out = Describe();
		std::scoped_lock l{ seenLock };
		for (const auto map : { Map::kWorld, Map::kLocal }) {
			const auto& s = seen[static_cast<std::size_t>(map)];
			const char  p = map == Map::kWorld ? 'w' : 'l';
			out += std::format(" | {0}markers={1} {0}samples={2} {0}fitted={3} {0}used={4} {0}worst={5:.2f} {0}fallback={6} {0}scale={7:.1f},{8:.1f} {0}offset={9:.1f},{10:.1f} {0}markerScale={11:.3f} {0}shown={12}",
				p, s.markers, s.samples, s.fitted, s.used, s.worst, s.fallback, s.scale.x, s.scale.y, s.offset.x, s.offset.y, s.markerScale, s.shown);
			// Our own arrow: looked for, found (the layer's index of its children), on top after the update, our spot, and
			// how near the nearest friend's mark is to it; and the scale our marks were given.
			out += std::format(" {0}markScale={1:.3f} {0}ownLooked={2} {0}own={3} {0}ownTop={4} {0}ownIndex={5}/{6} {0}ownAt={7:.1f},{8:.1f} {0}ownNearest={9:.1f}", p, s.markScale,
				s.ownLooked, s.ownFound, s.ownTop, s.ownIndex, s.children, s.ownAt.x, s.ownAt.y, s.ownNearest);
			for (const auto& [id, at] : s.at) {
				out += std::format(" {}px{}={:.1f},{:.1f}", p, id, at.x, at.y);
			}
		}
		std::scoped_lock t{ targetsLock };
		for (const auto& target : latestTargets) {
			out += std::format(" | friend{0}: w{0}={1} wpos{0}={2:.0f},{3:.0f} l{0}={4} lpos{0}={5:.0f},{6:.0f} inside{0}={7}", target.id, target.world.shown, target.world.at.x,
				target.world.at.y, target.local.shown, target.local.at.x, target.local.at.y, target.inside);
		}
		return out;
	}

	std::string DoorsProbe(std::string_view a_args)
	{
		MainThread::Assert("FriendMap::DoorsProbe");
		std::uint32_t cellId = 0;
		if (!a_args.empty()) {
			std::from_chars(a_args.data(), a_args.data() + a_args.size(), cellId, 16);
		} else if (const auto player = RE::PlayerCharacter::GetSingleton(); player && player->GetParentCell()) {
			cellId = player->GetParentCell()->GetFormID();
		}
		ReadDoors();  // afresh: what the game holds now
		const auto& s = lastScan;
		std::string out = std::format("doors: reads={} table={} interiors={} refs={} inInteriors={} teleports={} unresolved={} toInterior={} toExterior={} noWorld={} | cell={:08X} known={}",
			reads, doors.Count(), doors.Interiors(), s.refs, s.interior, s.teleports, s.unresolved, s.toInterior, s.toExterior, s.noWorld, cellId, doors.Knows(cellId));
		const auto spot = [](const std::optional<FriendMapPlace::Spot>& a_spot) {
			return a_spot ? std::format("{:08X}@{:.0f},{:.0f}", a_spot->worldspace, a_spot->at.x, a_spot->at.y) : std::string{ "none" };
		};
		out += " byDoors=" + spot(doors.ExteriorOf(cellId)) + " byLocation=" + spot(LocationWayOut(cellId));
		const auto cell = RE::TESForm::GetFormByID<RE::TESObjectCELL>(cellId);
		out += " locations=";
		auto location = cell && cell->IsInterior() ? cell->GetLocation() : nullptr;
		for (int i = 0; location && i < 8; ++i, location = location->parentLoc) {
			const auto marker = location->worldLocMarker.get();
			out += std::format("{}{:08X}(marker={})", i ? ">" : "", location->GetFormID(), marker ? std::format("{:08X}", marker->GetFormID()) : std::string{ location->worldLocMarker ? "unresolved" : "none" });
		}
		// The cell's own doors, as the game holds them.
		std::vector<std::pair<std::uint32_t, RE::ObjectRefHandle>> here;
		{
			const auto& [map, lock] = RE::TESForm::GetAllForms();
			RE::BSAutoReadLock l{ lock };
			if (map && cell) {
				for (const auto& [id, form] : *map) {
					const auto ref = form ? form->As<RE::TESObjectREFR>() : nullptr;
					if (!ref || CellOf(*ref) != cell || !ref->extraList || here.size() >= 12) {
						continue;
					}
					const auto teleport = ref->extraList->GetByType<RE::ExtraTeleport>();
					if (const auto data = teleport ? teleport->teleportData : nullptr) {
						here.emplace_back(id, data->linkedDoor);
					}
				}
			}
		}
		out += " here=";
		for (std::size_t i = 0; i < here.size(); ++i) {
			const auto& [id, handle] = here[i];
			const auto linked = handle.get();
			const auto there = linked ? CellOf(*linked) : nullptr;
			out += std::format("{}{:08X}>{}", i ? "," : "", id,
				!handle ? std::string{ "nohandle" } :
				!linked ? std::string{ "unresolved" } :
				!there  ? std::format("{:08X}(nocell)", linked->GetFormID()) :
						  std::format("{:08X}({} {:08X} ws={:08X})", linked->GetFormID(), there->IsInterior() ? "in" : "out", there->GetFormID(), there->worldSpace ? there->worldSpace->GetFormID() : 0));
		}
		return out;
	}

	std::string Describe()
	{
		return std::format("friendmap: map={} shown={} made={} updates={} advances={} fitFailures={} noPage={} doors={} arrowRaises={}", mapUp.load() < 0 ? "none" : mapUp.load() == 0 ? "world" : "local", shownNow.load(), made.load(), updates.load(), advances.load(),
			fitFailures.load(), noPage.load(), doors.Count(), arrowRaises.load());
	}
}
