#include "DevCommands.h"
#include "Runtime.h"

#include "Config.h"
#include "BugReport.h"
#include "net/FriendReports.h"
#include "CrashWatch.h"
#include "DevChannel.h"
#include "Log.h"
#include "net/Identity.h"
#include "net/Session.h"
#include "Protocol.h"
#include "RunMap.h"

#include <random>

#include "game/ActivateWatch.h"
#include "game/AimCheck.h"
#include "game/ArmPose.h"
#include "game/BenchWatch.h"
#include "game/ConsoleQueue.h"
#include "game/EffectTasks.h"
#include "game/EngineTrace.h"
#include "game/EventTap.h"
#include "game/CopyWatch.h"
#include "game/CrawlPose.h"
#include "game/Conversations.h"
#include "game/Dialogue.h"
#include "game/Drops.h"
#include "game/Gifts.h"
#include "game/EnemyList.h"
#include "game/EnemySpawn.h"
#include "game/Downed.h"
#include "game/Equipment.h"
#include "game/GrabSync.h"
#include "game/HostileHold.h"
#include "game/GameKeys.h"
#include "game/IdleFile.h"
#include "game/HostRules.h"
#include "game/RealTime.h"
#include "game/Face.h"
#include "game/FastLoad.h"
#include "game/FadeWatch.h"
#include "game/FrameClock.h"
#include "game/GameStop.h"
#include "game/MapMarkerLayout.h"
#include "game/Trades.h"
#include "game/UiMainMenuEntry.h"
#include "game/UiPages.h"
#include "game/UiPanel.h"
#include "game/MenuClock.h"
#include "game/MenuMessages.h"
#include "game/MenuBadges.h"
#include "game/PlacingPreview.h"
#include "game/PlayerOutOfWorld.h"
#include "game/PassengerSeat.h"
#include "game/VehicleModels.h"
#include "game/FriendMap.h"
#include "game/MenuIcons.h"
#include "game/MenuInput.h"
#include "game/MenuWatch.h"
#include "game/MirrorFrames.h"
#include "game/MouseCapture.h"
#include "game/Destructibles.h"
#include "game/MovedObjects.h"
#include "game/FrameStats.h"
#include "game/GpuWatch.h"
#include "game/UiDevHud.h"
#include "game/UiPingHud.h"
#include "game/UiTalkHud.h"
#include "game/Perf.h"
#include "game/GraphInfo.h"
#include "game/GraphProbe.h"
#include "game/Hotkeys.h"
#include "game/Hud.h"
#include "game/InjectInput.h"
#include "game/InertShots.h"
#include "game/InputLayers.h"
#include "game/Lifts.h"
#include "game/LinkedTargets.h"
#include "game/LooksMenu.h"
#include "game/MuzzleFlash.h"
#include "game/Companions.h"
#include "game/SettlementAttacks.h"
#include "game/SettlementGoals.h"
#include "game/NpcNaming.h"
#include "game/NpcSync.h"
#include "game/OpenMenus.h"
#include "game/Papyrus.h"
#include "game/Puppets.h"
#include "game/RemotePlayers.h"
#include "game/RollHook.h"
#include "game/Rides.h"
#include "game/Rolls.h"
#include "game/MemoryLounger.h"
#include "game/SaveGuard.h"
#include "game/Sneaking.h"
#include "game/Spawns.h"
#include "game/EnableParents.h"
#include "game/Story.h"
#include "game/StoryShare.h"
#include "game/SharedGates.h"
#include "game/SneakKey.h"
#include "game/SoundSnapshot.h"
#include "game/StandInSeat.h"
#include "game/SyncAnimMark.h"
#include "game/SyncAnimProbe.h"
#include "game/Storage.h"
#include "game/StateBuffer.h"
#include "game/DeathDrops.h"
#include "game/Traps.h"
#include "game/VatsTargets.h"
#include "game/QuestClassifierGame.h"
#include "game/QuestStageLayout.h"
#include "game/QuestSync.h"
#include "game/QuestStart.h"
#include "game/RadiantSync.h"
#include "game/Radio.h"
#include "game/Party.h"
#include "game/Voice.h"
#include "game/WeaponFire.h"
#include "game/VirtualPad.h"
#include "game/FriendBot.h"
#include "game/WeaponOut.h"
#include "game/WindowFocus.h"
#include "game/WorkshopResources.h"
#include "game/WorkshopSync.h"
#include "net/Session.h"

#include <numbers>
#include <set>
#include <unordered_map>
#include "steam/Steam.h"

// user32 (windows.h clashes with CommonLibF4's names).
extern "C" {
__declspec(dllimport) void __stdcall keybd_event(unsigned char a_vk, unsigned char a_scan, unsigned long a_flags, unsigned long long a_extra);
__declspec(dllimport) unsigned int __stdcall MapVirtualKeyA(unsigned int a_code, unsigned int a_mapType);
__declspec(dllimport) int __stdcall ShowWindow(void* a_window, int a_show);
__declspec(dllimport) int __stdcall SetForegroundWindow(void* a_window);
__declspec(dllimport) void* __stdcall GetForegroundWindow();
__declspec(dllimport) unsigned long __stdcall GetWindowThreadProcessId(void* a_window, unsigned long* a_processId);
__declspec(dllimport) unsigned long __stdcall GetCurrentThreadId();
__declspec(dllimport) int __stdcall AttachThreadInput(unsigned long a_attach, unsigned long a_to, int a_flag);
__declspec(dllimport) int __stdcall BringWindowToTop(void* a_window);
__declspec(dllimport) void __stdcall mouse_event(unsigned long a_flags, unsigned long a_dx, unsigned long a_dy, unsigned long a_data, unsigned long long a_extra);
__declspec(dllimport) int __stdcall EnumWindows(int(__stdcall* a_callback)(void*, long long), long long a_param);
__declspec(dllimport) int __stdcall IsWindowVisible(void* a_window);
__declspec(dllimport) void* __stdcall GetWindow(void* a_window, unsigned int a_command);
__declspec(dllimport) unsigned long __stdcall GetCurrentProcessId();
// the game's window back on a screen, and the cursor on a free point of it for a click (WindowFocus::Rect is a RECT,
// WindowFocus::Point a POINT)
__declspec(dllimport) int __stdcall IsIconic(void* a_window);
__declspec(dllimport) void* __stdcall MonitorFromWindow(void* a_window, unsigned long a_flags);
__declspec(dllimport) int __stdcall GetWindowRect(void* a_window, void* a_rect);
__declspec(dllimport) int __stdcall GetClientRect(void* a_window, void* a_rect);
__declspec(dllimport) int __stdcall ClientToScreen(void* a_window, void* a_point);
__declspec(dllimport) int __stdcall SetWindowPos(void* a_window, void* a_after, int a_x, int a_y, int a_cx, int a_cy, unsigned int a_flags);
__declspec(dllimport) int __stdcall GetCursorPos(void* a_point);
__declspec(dllimport) int __stdcall SetCursorPos(int a_x, int a_y);
__declspec(dllimport) void* __stdcall WindowFromPoint(WindowFocus::Point a_point);
__declspec(dllimport) void* __stdcall GetAncestor(void* a_window, unsigned int a_flags);
// a window named for an answer: its class and whether it is kept on top (user32), its process's image (kernel32)
__declspec(dllimport) int __stdcall GetClassNameA(void* a_window, char* a_name, int a_max);
__declspec(dllimport) long __stdcall GetWindowLongA(void* a_window, int a_index);
__declspec(dllimport) void* __stdcall OpenProcess(unsigned long a_access, int a_inherit, unsigned long a_pid);
__declspec(dllimport) int __stdcall QueryFullProcessImageNameA(void* a_process, unsigned long a_flags, char* a_name, unsigned long* a_size);
__declspec(dllimport) int __stdcall CloseHandle(void* a_handle);
// for MouseCapture: the raw input registrations, and a count of the WM_INPUT messages the game takes
__declspec(dllimport) unsigned int __stdcall GetRegisteredRawInputDevices(void* a_list, unsigned int* a_count, unsigned int a_size);
__declspec(dllimport) int __stdcall RegisterRawInputDevices(const void* a_list, unsigned int a_count, unsigned int a_size);
__declspec(dllimport) unsigned int __stdcall GetRawInputData(void* a_input, unsigned int a_command, void* a_data, unsigned int* a_size, unsigned int a_headerSize);
__declspec(dllimport) void* __stdcall SetWindowsHookExA(int a_id, long long(__stdcall* a_proc)(int, unsigned long long, long long), void* a_module, unsigned long a_thread);
__declspec(dllimport) long long __stdcall CallNextHookEx(void* a_hook, int a_code, unsigned long long a_wParam, long long a_lParam);
__declspec(dllimport) int __stdcall GetGUIThreadInfo(unsigned long a_thread, void* a_info);
__declspec(dllimport) int __stdcall IsWindow(void* a_window);
}

namespace DevCommands
{
	namespace
	{
		constexpr float TO_DEGREES = 180.0f / std::numbers::pi_v<float>;
		constexpr float TO_RADIANS = std::numbers::pi_v<float> / 180.0f;

		std::vector<std::string_view> SplitArgs(std::string_view a_args)
		{
			std::vector<std::string_view> out;
			while (!a_args.empty()) {
				const auto start = a_args.find_first_not_of(' ');
				if (start == std::string_view::npos) {
					break;
				}
				a_args.remove_prefix(start);
				const auto end = a_args.find(' ');
				out.push_back(a_args.substr(0, end));
				a_args.remove_prefix(end == std::string_view::npos ? a_args.size() : end);
			}
			return out;
		}

		std::optional<std::uint32_t> ParseHex(std::string_view a_str)
		{
			if (a_str.starts_with("0x") || a_str.starts_with("0X")) {
				a_str.remove_prefix(2);
			}
			std::uint32_t value{};
			const auto [ptr, ec] = std::from_chars(a_str.data(), a_str.data() + a_str.size(), value, 16);
			if (ec != std::errc{} || ptr != a_str.data() + a_str.size()) {
				return std::nullopt;
			}
			return value;
		}

		std::optional<float> ParseFloat(std::string_view a_str)
		{
			float value{};
			const auto [ptr, ec] = std::from_chars(a_str.data(), a_str.data() + a_str.size(), value);
			if (ec != std::errc{} || ptr != a_str.data() + a_str.size()) {
				return std::nullopt;
			}
			return value;
		}

		RE::TESObjectREFR* LookupRef(std::string_view a_hex);

		RE::TESObjectCELL* PlayerCell()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player ? player->GetParentCell() : nullptr;
		}

		std::string DescribeMovement(RE::TESObjectREFR* a_ref)
		{
			const auto actor = a_ref->As<RE::Actor>();
			if (!actor) {
				return {};
			}
			RE::NiPoint3 velocity;
			actor->GetLinearVelocity(velocity);
			const auto root = actor->Get3D();
			const auto w = root ? root->world.translate : RE::NiPoint3{};
			const auto values = RE::ActorValue::GetSingleton();
			const float health = values && values->health ? static_cast<RE::ActorValueOwner*>(actor)->GetActorValue(*values->health) : -1.0f;
			const auto base = actor->GetObjectReference();
			const auto npc = base ? base->As<RE::TESNPC>() : nullptr;
			return std::format(" base={:08X} female={} template={}", base ? base->GetFormID() : 0, npc && npc->IsFemale(), npc && npc->UsesTemplate()) +
			       std::format(" hp={:.0f} dead={}", health, actor->IsDead(false)) +
			       std::format(" owner={} companion={}", NpcSync::Owner(actor->GetFormID()), [&] {
				       const auto faction = RE::TESForm::GetFormByID<RE::TESFaction>(0x00023C01);  // CurrentCompanionFaction
				       return faction && actor->IsInFaction(faction);
			       }()) +
			       std::format(" vel=({:.0f},{:.0f},{:.0f}) moveMode={:04X} sneaking={} 3dWorld=({:.0f},{:.0f},{:.0f}) rx={:.1f}",
				velocity.x, velocity.y, velocity.z, static_cast<std::uint32_t>(static_cast<const RE::ActorState&>(*actor).moveMode), actor->IsSneaking(), w.x, w.y, w.z,
				actor->data.angle.x * TO_DEGREES) +  // looking down is positive
			       // in power armor (0, 1 getting in, 2 in it, 3 to 6 getting out, 7 out) and in furniture (0 not, 1 wanting to, 2 getting in, 3 in, 4 getting up)
			       std::format(" pa={} sit={}", Equipment::PowerArmorState(actor), static_cast<std::int32_t>(actor->DoGetSitSleepState()));
		}

		std::string DescribeRef(RE::TESObjectREFR* a_ref)
		{
			const auto& loc = a_ref->data.location;
			const auto  cell = a_ref->GetParentCell();
			const auto  lock = a_ref->GetLock();
			// Where it is drawn: the reference's place alone doesn't move its 3D.
			const auto  node = a_ref->Get3D();
			const auto  drawn = node ? std::format(" 3dx={:.1f} 3dy={:.1f} 3dz={:.1f}", node->world.translate.x, node->world.translate.y, node->world.translate.z) : std::string{};
			return std::format(
				"ref={:08X} x={:.1f} y={:.1f} z={:.1f} rz={:.1f} cell={:08X} 3d={} deleted={} disabled={} locked={}",
				a_ref->GetFormID(), loc.x, loc.y, loc.z, a_ref->data.angle.z * TO_DEGREES,
				cell ? cell->GetFormID() : 0, node != nullptr, a_ref->IsDeleted(), a_ref->IsDisabled(), lock ? ((lock->flags & std::to_underlying(RE::REFR_LOCK::Flags::kLocked)) ? "yes" : "no") : "-") + drawn + DescribeMovement(a_ref);
		}

		std::string Status(std::string_view)
		{
			const auto cell = PlayerCell();
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto location = player ? player->currentLocation : nullptr;
			return std::format("ingame={} god={} cell={:08X} interior={} worldspace={:08X} location={:08X} '{}'", cell != nullptr, player && player->IsGodMode(), cell ? cell->GetFormID() : 0,
				cell && cell->IsInterior(), cell && cell->worldSpace ? cell->worldSpace->GetFormID() : 0, location ? location->GetFormID() : 0,
				location && location->GetFullName() ? location->GetFullName() : "");
		}

		// frames: frame times since the last call (mean, worst, hitches over 100 ms), and the GPU watch's state (GpuWatch.h).
		std::string Frames(std::string_view)
		{
			// The renderer's own count next to ours: a trace on a game at 60 fps sampled only every third
			// frame, so either the game draws fewer frames than our task runs, or the task runs less.
			static std::uint32_t lastDrawn = 0;
			const auto           state = RE::BSGraphics::State::GetSingleton();
			const std::uint32_t  drawn = state ? state->frameCount : 0;
			auto                 result = std::format("{} drawn={} {} {}", FrameStats::Global().Take().Describe(), drawn - lastDrawn, FrameStats::TakeThreads(), GpuWatch::Describe());
			lastDrawn = drawn;
			return result;
		}

		// perf [reset]: what our own work cost per frame over the last minute or so of frames, part by part (Perf.h): the
		// median, 99th percentile and worst in ms, and the game's hitches with how many our work took half of. `reset` starts
		// the counts over.
		std::string PerfStats(std::string_view a_args)
		{
			if (a_args == "reset") {
				Perf::Global().Reset();
				return "reset";
			}
			if (!a_args.empty()) {
				const auto part = Perf::Global().DescribePart(a_args);
				return part.empty() ? std::string{ "error: no part of that name has run; usage: perf [reset | <part>]" } : part;
			}
			return Perf::Global().Describe();
		}

		// stall <seconds>: holds the game's main thread that long (up to 120 s), to see the hang watch
		// (iHangSeconds) at work without a real freeze. The channel stops waiting for the answer after 12 s.
		std::string Stall(std::string_view a_args)
		{
			const auto seconds = ParseFloat(a_args);
			if (!seconds || !(*seconds > 0.0f && *seconds <= 120.0f)) {
				return "error: usage: stall <seconds, up to 120>";
			}
			std::this_thread::sleep_for(std::chrono::duration<float>(*seconds));
			return std::format("stalled {} s", *seconds);
		}

		std::string Pos(std::string_view)
		{
			if (!PlayerCell()) {
				return "error: not in game";
			}
			return DescribeRef(RE::PlayerCharacter::GetSingleton());
		}

		// A reference's 3D, node by node, depth first from its root (at most 256): the order `nodes` lists them in and
		// `turnto ... aim node <i>` counts them by.
		std::vector<RE::NiAVObject*> NodeList(RE::NiAVObject* a_root)
		{
			std::vector<RE::NiAVObject*> out;
			std::vector<RE::NiAVObject*> stack;
			if (a_root) {
				stack.push_back(a_root);
			}
			while (!stack.empty() && out.size() < 256) {
				const auto node = stack.back();
				stack.pop_back();
				out.push_back(node);
				if (const auto parent = node->IsNode()) {
					// children pushed last to first, so the first child is listed first
					for (auto i = parent->children.size(); i > 0; --i) {
						if (const auto child = parent->children[static_cast<std::uint32_t>(i - 1)].get()) {
							stack.push_back(child);
						}
					}
				}
			}
			return out;
		}

		// nodes <refHex>: the reference's 3D node by node (depth first; the index turnto's "aim node" takes): its name, kind
		// (node, geom: a shape that is drawn), the world bound's centre and radius, and the collision body hung on it (its id,
		// layer, whether the cell's physics world holds it, and where the body stands, in game units). A piece's world bound
		// can be mostly air (the construction light's: a pick aimed at its centre meets nothing), its shapes and its body are
		// what a ray can hit.
		std::string Nodes(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			if (!ref) {
				return "error: no such reference";
			}
			const auto root = ref->Get3D();
			if (!root) {
				return std::format("{:08X}: no 3D", ref->GetFormID());
			}
			const auto  cell = ref->GetParentCell();
			const auto  world = cell ? cell->GetbhkWorld() : nullptr;
			const auto  list = NodeList(root);
			const auto& o = ref->data.location;
			std::string out = std::format("{:08X} at ({:.0f}, {:.0f}, {:.0f}): {} nodes", ref->GetFormID(), o.x, o.y, o.z, list.size());
			for (std::size_t i = 0; i < list.size(); ++i) {
				const auto  node = list[i];
				const auto& b = node->worldBound;
				const char* name = node->name.c_str();
				out += std::format("; #{} {} '{}' c=({:.0f}, {:.0f}, {:.0f}) r={:.0f}", i, node->IsGeometry() ? "geom" : (node->IsNode() ? "node" : "other"), name ? name : "", b.center.x, b.center.y,
					b.center.z, b.fRadius);
				const auto object = node->collisionObject.get();
				if (const auto collision = object ? object->IsbhkNPCollisionObject() : nullptr) {
					RE::hknpBodyId id{};
					collision->GetBodyId(id);
					std::uint32_t raw = 0;
					std::memcpy(&raw, &id, sizeof(raw));
					const auto body = collision->GetBody();
					const bool added = world && raw != 0x7FFFFFFF && world->IsBodyAdded(id);
					out += std::format(" body b{}", raw);
					if (body) {
						const auto& t = body->m_transform.m_translation;
						out += std::format(":L{} at ({:.0f}, {:.0f}, {:.0f})", body->m_collisionFilterInfo & 0x7F, t[0] * RE::HK_TO_BS_SCALE, t[1] * RE::HK_TO_BS_SCALE, t[2] * RE::HK_TO_BS_SCALE);
					}
					out += added ? "" : " (not in world)";
				}
			}
			return out;
		}

		// tints <refHex>. The tint layers (face makeup, dirt, freckles) on the actor's base NPC, read only, as Face sends
		// them. It lists each layer with a value above 0 (its template id, kind, value, and colour and swatch for a palette
		// layer) and counts all of them. Read on a friend's own player and on their stand-in here, it shows whether their
		// makeup reached the stand-in's face.
		//
		// tints pad <n>. Puts n blank layers (strength 0, on our race's templates our face does not use) ahead of our own
		// in the face we send, as a makeup mod's face holds them, so our real makeup sits past position n. Our own
		// character is not changed. `tints pad 0` turns it off. The next face check sends the padded face.
		std::string Tints(std::string_view a_args)
		{
			if (a_args.starts_with("pad")) {
				std::uint32_t count = 0;
				const auto    number = a_args.substr(3);
				const auto    begin = number.data() + number.find_first_not_of(' ');
				if (number.find_first_not_of(' ') == std::string_view::npos ||
					std::from_chars(begin, number.data() + number.size(), count).ec != std::errc{}) {
					return "error: usage: tints pad <n>";
				}
				const auto added = Face::SetDevTintPad(count);
				return count == 0 ? "tints pad: off" : std::format("tints pad: {} blank layers go ahead of our own (asked {})", added, count);
			}
			const auto ref = LookupRef(a_args);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			const auto npc = actor ? actor->GetNPC() : nullptr;
			if (!npc) {
				return "error: usage: tints <actorRefHex>";
			}
			const auto data = npc->tintingData;
			if (!data) {
				return std::format("{:08X} base {:08X}: no tint layers", ref->GetFormID(), npc->GetFormID());
			}
			std::size_t all = 0;
			std::string shown;
			for (const auto entry : data->entriesA) {
				if (!entry) {
					continue;
				}
				++all;
				if (entry->tintingValue == 0) {
					continue;
				}
				const auto kind = static_cast<int>(entry->GetType());
				shown += std::format(" {}:k{}:v{}", entry->idLink, kind, entry->tintingValue);
				if (kind == 1) {
					const auto p = static_cast<RE::BGSCharacterTint::PaletteEntry*>(entry);
					shown += std::format(":c{:08X}:s{}", p->tintingColor, p->swatchID);
				}
			}
			return std::format("{:08X} base {:08X}: {} tint layers, shown with a value:{}", ref->GetFormID(), npc->GetFormID(), all, shown.empty() ? " none" : shown);
		}

		// node <refHex> <name>. One named node of the reference's 3D, read only. It gives the node's local translate (where
		// it sits in its parent's frame), local scale and world translate. High Heels System lifts a character by
		// COM_Override's local z, so `node <ref> COM_Override` reads 0 with no lift. Read on a stand-in and on its friend's
		// own player, it says whether the lift reached the stand-in (StandInLoaded.h).
		std::string Node(std::string_view a_args)
		{
			const auto space = a_args.find(' ');
			const auto name = space == std::string_view::npos ? std::string_view{} : a_args.substr(space + 1);
			const auto ref = space == std::string_view::npos ? nullptr : LookupRef(a_args.substr(0, space));
			if (!ref || name.empty()) {
				return "error: usage: node <refHex> <name>";
			}
			const auto root = ref->Get3D();
			if (!root) {
				return std::format("{:08X}: no 3D", ref->GetFormID());
			}
			const auto node = root->GetObjectByName(RE::BSFixedString{ std::string{ name } });
			if (!node) {
				return std::format("{:08X}: no node '{}'", ref->GetFormID(), name);
			}
			const auto& l = node->local.translate;
			const auto& w = node->world.translate;
			return std::format("{:08X} '{}' local=({:.2f}, {:.2f}, {:.2f}) scale={:.3f} world=({:.0f}, {:.0f}, {:.0f})", ref->GetFormID(), name, l.x, l.y, l.z, node->local.scale, w.x, w.y, w.z);
		}

		// gunparts <actorHex>: the gun on the actor as its 3D is put together, read only. Under the skeleton's Weapon node
		// (third person, our player's too), every node and shape with where it sits in the Weapon node's own frame: the
		// local transforms composed down from there, so neither where the actor stands, which way it faces, nor its size
		// counts. A gun built whole sits the same in two games (its owner's player and its stand-in in a friend's game, the
		// same mods); one "taken apart" has its parts elsewhere. Each entry is name@(x,y,z) in whole game units ("+" before
		// a node, none before a shape), a culled one marked; spread= the furthest shape from the Weapon node. tools/rig/repro/
		// standin-gun-parts.sh compares the two games' answers by name.
		std::string GunParts(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return "error: usage: gunparts <actorHex>";
			}
			const auto root = actor->Get3D(false);
			if (!root) {
				return std::format("{:08X}: no 3D", actor->GetFormID());
			}
			const auto found = root->GetObjectByName(RE::BSFixedString{ "Weapon" });
			const auto weapon = found ? found->IsNode() : nullptr;
			if (!weapon) {
				return std::format("{:08X}: no Weapon node", actor->GetFormID());
			}
			struct Item
			{
				RE::NiAVObject* node;
				RE::NiTransform at;  // in the Weapon node's frame
			};
			std::vector<Item> stack;
			std::vector<std::string> entries;
			std::size_t shapes = 0;
			float spread = 0.0f;
			for (const auto& child : weapon->children) {
				if (child.get()) {
					stack.push_back({ child.get(), child->local });
				}
			}
			while (!stack.empty() && entries.size() < 200) {
				const auto [node, at] = stack.back();
				stack.pop_back();
				const auto& t = at.translate;
				const bool geom = node->IsGeometry() != nullptr;
				if (geom) {
					++shapes;
					spread = std::max(spread, std::sqrt(t.x * t.x + t.y * t.y + t.z * t.z));
				}
				entries.push_back(std::format("{}{}{}@({:.0f},{:.0f},{:.0f})", geom ? "" : "+", node->name.c_str() ? node->name.c_str() : "", node->GetAppCulled() ? "(culled)" : "", t.x, t.y, t.z));
				if (const auto parent = node->IsNode()) {
					for (const auto& child : parent->children) {
						if (child.get()) {
							stack.push_back({ child.get(), at * child->local });
						}
					}
				}
			}
			std::ranges::sort(entries);
			std::string out = std::format("{:08X} shapes={} spread={:.0f} parts=", actor->GetFormID(), shapes, spread);
			for (const auto& entry : entries) {
				out += entry + ";";
			}
			return out;
		}

		// turnto <refHex> <ms> [pitchDeg | aim [dz [side]] | aim node <i> [dz [side]]]: turns the player to face a reference over a time, like a hand on
		// the mouse would, instead of snapping (a snap is a smeared frame on video). Stepped by Frame(). With "aim", the
		// camera is pointed at the middle of the reference's 3D (its world bound's centre, dz units above it, side units to
		// the right of the line from the eye): yaw and pitch
		// from the camera, not the feet, which is what workshop mode's pick casts its ray from (600 units long: the reply
		// says the distance and whether it is inside that). "aim node <i>": the middle of the i-th node of its 3D (as `nodes`
		// lists them) instead of the whole bound's: one of its shapes, where a ray can meet the piece.
		struct Turn
		{
			float startYaw = 0.0f, endYaw = 0.0f, startPitch = 0.0f, endPitch = 0.0f;
			std::chrono::steady_clock::time_point start{}, end{};
			bool active = false;
		};
		Turn turn;

		std::string TurnTo(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			if (!player || !ref || args.size() < 2) {
				return "error: usage: turnto <refHex> <ms> [pitchDeg | aim [dz [side]] | aim node <i> [dz [side]]]";
			}
			constexpr float DEG = 180.0f / std::numbers::pi_v<float>;
			// "aim node <i>": the node's index taken out, so dz and side follow as for a plain aim
			std::optional<std::size_t> nodeIndex;
			std::vector<std::string_view> rest(args.begin(), args.end());
			if (rest.size() > 4 && rest[2] == "aim" && rest[3] == "node") {
				std::size_t parsed = 0;
				const auto [ptr, ec] = std::from_chars(rest[4].data(), rest[4].data() + rest[4].size(), parsed);
				if (ec != std::errc{} || ptr != rest[4].data() + rest[4].size()) {
					return "error: aim node wants a node's index (dev nodes <ref> lists them)";
				}
				nodeIndex = parsed;
				rest.erase(rest.begin() + 3, rest.begin() + 5);
			}
			constexpr float PICK_REACH = 600.0f;  // workshop mode's general pick ray (1.11.240: the constant at +2483E54)
			const bool      aim = rest.size() > 2 && rest[2] == "aim";
			RE::NiPoint3    me = player->data.location;
			RE::NiPoint3    to = ref->data.location;
			std::string     aimed;
			if (aim) {
				// From the eye workshop mode's pick casts from (Workshop::ContextData: GetEyeVector without the camera's offset),
				// not the camera: in third person, or with the camera bobbing, the two differ, and a ray aimed past the piece
				// from the camera can miss it from the eye.
				RE::NiPoint3 eye{}, looking{};
				player->GetEyeVector(eye, looking, false);
				const bool fromEye = eye.x != 0.0f || eye.y != 0.0f || eye.z != 0.0f;
				me = fromEye ? eye : RE::NiPoint3{ me.x, me.y, me.z + 120.0f };
				const auto      root = ref->Get3D();
				RE::NiAVObject* target = root;
				if (nodeIndex) {
					const auto list = NodeList(root);
					if (*nodeIndex >= list.size()) {
						return std::format("error: {:08X} has {} nodes, no #{}", ref->GetFormID(), list.size(), *nodeIndex);
					}
					target = list[*nodeIndex];
				}
				to = target ? target->worldBound.center : RE::NiPoint3{ to.x, to.y, to.z + 60.0f };
				if (rest.size() > 3) {
					to.z += std::stof(std::string{ rest[3] });
				}
				if (rest.size() > 4) {
					// side: that many units to the right of the line from the eye (left when negative), level: the rig tries a
					// piece's sides when a nearer piece stands in front of its middle
					const float side = std::stof(std::string{ rest[4] });
					const float flatX = to.x - me.x, flatY = to.y - me.y;
					const float flatLen = (std::max)(std::hypot(flatX, flatY), 1.0f);
					to.x += side * flatY / flatLen;
					to.y -= side * flatX / flatLen;
				}
				const float dist = std::sqrt((to.x - me.x) * (to.x - me.x) + (to.y - me.y) * (to.y - me.y) + (to.z - me.z) * (to.z - me.z));
				aimed = std::format(" aim from={} to={} radius={:.0f} dist={:.0f} inPick={}", fromEye ? "eye" : "feet+120",
					!target ? std::string{ "origin+60" } : (nodeIndex ? std::format("node#{}", *nodeIndex) : std::string{ "bound" }), target ? target->worldBound.fRadius : 0.0f, dist,
					dist <= PICK_REACH);
			}
			float yaw = std::atan2(to.x - me.x, to.y - me.y) * DEG;
			if (yaw < 0.0f) {
				yaw += 360.0f;
			}
			const float startYaw = player->data.angle.z * DEG;
			// Shortest way round.
			float delta = yaw - startYaw;
			while (delta > 180.0f) delta -= 360.0f;
			while (delta < -180.0f) delta += 360.0f;
			turn.startYaw = startYaw;
			turn.endYaw = startYaw + delta;
			turn.startPitch = player->data.angle.x * DEG;
			// Pitch: given in degrees, at the 3D's middle from the eye (aim), or toward the target's chest from the player's
			// eyes (down is positive).
			const float flat = (std::max)(std::hypot(to.x - me.x, to.y - me.y), 1.0f);
			if (aim) {
				turn.endPitch = -std::atan2(to.z - me.z, flat) * DEG;
			} else if (rest.size() > 2) {
				turn.endPitch = std::stof(std::string{ rest[2] });
			} else {
				const float dz = (to.z + 60.0f) - (me.z + 120.0f);  // measured: shots at a standing raider 240 away land from 6 to 18 degrees down, auto was 5
				turn.endPitch = -std::atan2(dz, flat) * DEG;
			}
			turn.start = std::chrono::steady_clock::now();
			turn.end = turn.start + std::chrono::milliseconds(std::stoi(std::string{ args[1] }));
			turn.active = true;
			return std::format("turning {:.1f} -> {:.1f} over {} ms (pitch {:.1f}){}", startYaw, turn.endYaw, args[1], turn.endPitch, aimed);
		}

		// A reference as a fault or an answer names it (src/game/AimCheck.h): its id, what its base is and its name.
		AimCheck::Seen SeenOf(RE::TESObjectREFR* a_ref)
		{
			const auto base = a_ref->GetObjectReference();
			return { a_ref->GetFormID(), std::string{ AimCheck::KindName(base ? static_cast<std::uint8_t>(base->GetFormType()) : 0) },
				base ? std::string{ RE::TESFullName::GetFullName(*base) } : std::string{} };
		}

		// A target named by a plan (AimCheck::ParseTarget): the reference with that form id, or the nearest loaded one
		// (within 4000 units, enabled) whose base's name holds the text. A reference has no editor id at run time
		// (src/game/AimCheck.h says where the game drops it), so a name is the only other way to say one.
		RE::TESObjectREFR* ResolveTarget(const AimCheck::Target& a_target)
		{
			if (a_target.id) {
				return LookupRef(std::format("{:08X}", a_target.id));
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto tes = RE::TES::GetSingleton();
			if (!player || !tes || !player->GetParentCell()) {
				return nullptr;
			}
			RE::TESObjectREFR* best = nullptr;
			float              bestDistance = 0.0f;
			const auto&        me = player->data.location;
			tes->ForEachReferenceInRange(me, 4000.0f, [&](RE::TESObjectREFR* a_ref) {
				const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
				if (!base || a_ref == player || a_ref->IsDisabled() || a_ref->IsDeleted() || !AimCheck::NameMatches(RE::TESFullName::GetFullName(*base), a_target)) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				const auto& at = a_ref->data.location;
				const float distance = (at.x - me.x) * (at.x - me.x) + (at.y - me.y) * (at.y - me.y) + (at.z - me.z) * (at.z - me.z);
				if (!best || distance < bestDistance) {
					best = a_ref;
					bestDistance = distance;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return best;
		}

		// crosshair [<refHex> | name:<text>]: what the activate pick is on, the reference a press would activate
		// (ActivateWatch::CrosshairTarget, +30F9FF8 read by +9942B0). With a target: "ok crosshair=..." when it is that
		// reference, else "error: aimed at 000022CB door 'Door', not 00002F25 npc 'Nick Valentine'". A plan's press and
		// the fast lane ask this first and refuse the press on an error (src/game/AimCheck.h).
		std::string Crosshair(std::string_view a_args)
		{
			std::optional<AimCheck::Seen> want;
			if (!a_args.empty()) {
				const auto target = AimCheck::ParseTarget(a_args);
				if (!target) {
					return "error: usage: crosshair [<refHex> | name:<text>]";
				}
				const auto ref = ResolveTarget(*target);
				if (!ref) {
					return std::format("error: no loaded reference {}", a_args);
				}
				want = SeenOf(ref);
			}
			const auto target = ActivateWatch::CrosshairTarget();
			const auto pick = !target ? AimCheck::Pick::kNoData : *target ? AimCheck::Pick::kRef : AimCheck::Pick::kNothing;
			return AimCheck::Verdict(pick, pick == AimCheck::Pick::kRef ? SeenOf(target->get()) : AimCheck::Seen{}, want);
		}

		// aimat <refHex | name:text> [ms] [try <n>]: turns the player to face a reference, the camera on the middle of its
		// 3D from the eye (turnto's aim: the engine's heading toward it, NiPoint3_GetZAngleFromVector +16B60A0), over ms
		// (default 300). Try n aims a little off the middle (AimCheck::Try): a plan that finds the crosshair on something
		// else asks again with the next try. The reply names the reference it aims at, then turnto's.
		std::string AimAt(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto target = args.empty() ? std::nullopt : AimCheck::ParseTarget(args[0]);
			// A name may hold blanks: "name:Nick Valentine 300" is the name "nick valentine" and 300 ms. The words after
			// the name that are numbers or "try" are the options.
			std::size_t optionsFrom = 1;
			std::optional<AimCheck::Target> named = target;
			if (target && target->id == 0) {
				optionsFrom = args.size();
				while (optionsFrom > 1 && (ParseFloat(args[optionsFrom - 1]) || args[optionsFrom - 1] == "try")) {
					--optionsFrom;
				}
				std::string text{ args[0] };
				for (std::size_t i = 1; i < optionsFrom; ++i) {
					text += " " + std::string{ args[i] };
				}
				named = AimCheck::ParseTarget(text);
			}
			if (!named) {
				return "error: usage: aimat <refHex | name:text> [ms] [try <n>]";
			}
			std::string ms = "300";
			std::size_t tryN = 0;
			for (std::size_t i = optionsFrom; i < args.size(); ++i) {
				if (args[i] == "try" && i + 1 < args.size()) {
					tryN = static_cast<std::size_t>(ParseFloat(args[++i]).value_or(0.0f));
				} else if (ParseFloat(args[i])) {
					ms = std::string{ args[i] };
				} else {
					return "error: usage: aimat <refHex | name:text> [ms] [try <n>]";
				}
			}
			const auto ref = ResolveTarget(*named);
			if (!ref) {
				return "error: no loaded reference " + std::string{ args[0] };
			}
			const auto offset = AimCheck::Try(tryN);
			const auto turned = TurnTo(std::format("{:08X} {} aim {:.0f} {:.0f}", ref->GetFormID(), ms, offset.dz, offset.side));
			return std::format("aiming at {} (try {}: dz {:.0f} side {:.0f}): {}", AimCheck::Describe(SeenOf(ref)), tryN, offset.dz, offset.side, turned);
		}

		// key <vk> <holdMs>: presses a key inside the game process (down now, up after holdMs, stepped by
		// Frame()), so two games can be driven at the same instant from a script; scheduled tasks on the
		// VM used to fire seconds late. focus: brings the game window to the front (a tapped Alt lifts
		// Windows' foreground lock), so a desktop capture shows the game and not whatever popped over it.
		//
		// Windows hands injected input to the window in front, whichever it is. So key, mouse and click send
		// only with the game in front, bringing it there first; input that can't get there is dropped (it
		// used to go to whatever window was in front: a console, or the window someone at the PC was using).
		// Their answer says whether the game was in front as the command came in (front=yes|no); focus says
		// whether it is now, and the tally of what became of the input so far (WindowFocus).

		WindowFocus::Tally inputTally;

		void KeyEvent(std::uint8_t a_vk, bool a_down)
		{
			const auto scan = static_cast<std::uint8_t>(MapVirtualKeyA(a_vk, 0));
			// The arrows, Insert/Delete/Home/End/PageUp/PageDown and the right-hand Ctrl/Alt are extended
			// keys: without the flag the game's input layer sees the numpad key with the same scan code.
			const bool extended = (a_vk >= 0x21 && a_vk <= 0x28) || a_vk == 0x2D || a_vk == 0x2E || a_vk == 0xA3 || a_vk == 0xA5 || a_vk == 0x6F;
			keybd_event(a_vk, scan, (a_down ? 0u : 2u) | 8u | (extended ? 1u : 0u), 0);  // KEYEVENTF_SCANCODE (| KEYEVENTF_KEYUP | KEYEVENTF_EXTENDEDKEY)
		}

		// Whether a window can be seen: not minimised, and on a screen (MONITOR_DEFAULTTONULL: none for one off them all).
		// Sends it no message.
		bool OnScreen(void* a_window)
		{
			return !IsIconic(a_window) && MonitorFromWindow(a_window, 0) != nullptr;
		}

		// The game's main window: the one the game made (RE::Main's hwnd), or, before that is set, this process's visible
		// top-level window that has no owner (not FindWindow by the title "Fallout4", which another process's window can
		// have too). The main window itself, not any window of the process: a message box the game or a plugin raises is
		// the process's too, and Enter would press its default button, a click hit one. Sends no window a message.
		void* GameWindow()
		{
			const auto main = RE::Main::GetSingleton();
			if (const auto window = main ? reinterpret_cast<void*>(main->hwnd) : nullptr; window && IsWindow(window)) {
				return window;
			}
			struct Search
			{
				unsigned long pid;
				void*         found;
			} search{ GetCurrentProcessId(), nullptr };
			EnumWindows(
				[](void* a_window, long long a_param) -> int {
					auto&         s = *reinterpret_cast<Search*>(a_param);
					unsigned long pid = 0;
					GetWindowThreadProcessId(a_window, &pid);
					if (pid == s.pid && IsWindowVisible(a_window) && !GetWindow(a_window, 4)) {  // GW_OWNER
						s.found = a_window;
						return 0;
					}
					return 1;
				},
				reinterpret_cast<long long>(&search));
			return search.found;
		}

		// Whether the game's main window is the one in front, where it can be seen: one in front but parked off every
		// screen takes keys, while a click lands on the window under the cursor (WindowFocus::Rect). Sends no window a
		// message, so it is safe on the game thread.
		bool GameInFront()
		{
			const auto front = GetForegroundWindow();
			return front && front == GameWindow() && OnScreen(front);
		}

		// The image path of a process ("" when it can't be read: a protected process).
		std::string ProcessImage(unsigned long a_pid)
		{
			const auto process = OpenProcess(0x1000u, 0, a_pid);  // PROCESS_QUERY_LIMITED_INFORMATION
			if (!process) {
				return {};
			}
			std::array<char, 260> path{};
			auto                  size = static_cast<unsigned long>(path.size());
			const bool            read = QueryFullProcessImageNameA(process, 0, path.data(), &size) != 0;
			CloseHandle(process);
			return read ? std::string{ path.data(), size } : std::string{};
		}

		// A window named for an answer (WindowFocus::WindowName): its process and window class, and whether it is kept on
		// top; never its title, which can hold a person's name. One of this process's own that is not the game's main
		// window (a message box) is said to be that. The calls read the window's class and styles and open its process:
		// none sends the window a message, so this is safe on the game thread.
		std::string WindowName(void* a_window)
		{
			if (!a_window) {
				return "no window";
			}
			unsigned long pid = 0;
			GetWindowThreadProcessId(a_window, &pid);
			std::array<char, 128> cls{};
			GetClassNameA(a_window, cls.data(), static_cast<int>(cls.size()));
			if (pid == GetCurrentProcessId()) {
				return std::format("the game's own other window [{}]", WindowFocus::Printable(cls.data()));
			}
			const bool topmost = (GetWindowLongA(a_window, -20) & 0x8) != 0;  // GWL_EXSTYLE, WS_EX_TOPMOST
			return WindowFocus::WindowName(ProcessImage(pid), pid, cls.data(), topmost);
		}

		// The window in front, for a report: "the game" for its main window, else that window's name (WindowName).
		std::string FrontWindowName()
		{
			const auto front = GetForegroundWindow();
			if (!front) {
				return "none";
			}
			if (front == GameWindow()) {
				return OnScreen(front) ? "the game" : "the game, its window minimised or off every screen";
			}
			return WindowName(front);
		}

		// A tapped Alt lifts Windows' foreground lock for the next SetForegroundWindow. (AttachThreadInput
		// would be stronger, but called on the game thread it hung the game.) Off the game thread only: the
		// window calls send messages to it. Tries a few times; returns whether the game ended up in front.
		bool BringGameToFront()
		{
			if (GameInFront()) {
				return true;
			}
			const auto window = GameWindow();
			if (!window) {
				return false;
			}
			for (int i = 0; i < WindowFocus::FRONT_TRIES; ++i) {
				KeyEvent(0x12, true);
				KeyEvent(0x12, false);
				ShowWindow(window, 9);  // SW_RESTORE
				if (MonitorFromWindow(window, 0) == nullptr) {
					WindowFocus::Rect was{};
					GetWindowRect(window, &was);
					SetWindowPos(window, nullptr, 0, 0, 0, 0, 0x0001u | 0x0004u | 0x0010u);  // SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
					REX::INFO("DevCommands: the game's window was off every screen (at {}, {}); moved to the primary screen's corner", was.left, was.top);
				}
				BringWindowToTop(window);
				SetForegroundWindow(window);
				std::this_thread::sleep_for(std::chrono::milliseconds(WindowFocus::FRONT_STEP_MS));
				if (GameInFront()) {
					return true;
				}
			}
			return false;
		}

		// Off the game thread: the game to the front if it isn't. Nothing when the input may not go (tallied as dropped and
		// logged with the window that was in front instead), else how it got to go, for the caller to tally once it is sent.
		std::optional<WindowFocus::Outcome> WinFront(const std::string& a_what)
		{
			const bool before = GameInFront();
			const bool after = before || BringGameToFront();
			const auto outcome = WindowFocus::Decide(before, after);
			if (outcome == WindowFocus::Outcome::kDropped) {
				const auto front = FrontWindowName();
				inputTally.Record(outcome, a_what, front);
				REX::WARN("DevCommands: {} not sent: the game isn't in front ({} is)", a_what, front);
				return std::nullopt;
			}
			return outcome;
		}

		// WinFront, with the input tallied as sent when it may go.
		bool SendToGame(const std::string& a_what)
		{
			const auto outcome = WinFront(a_what);
			if (outcome) {
				inputTally.Record(*outcome, a_what);
			}
			return outcome.has_value();
		}

		// For an answer: whether the game is in front as the command runs.
		std::string FrontNow()
		{
			return GameInFront() ? "front=yes" : std::format("front=no ({} is in front)", FrontWindowName());
		}

		std::string KeyPress(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto vk = args.empty() ? std::nullopt : ParseHex(args[0]);
			if (!vk || *vk == 0 || *vk > 255 || args.size() < 2) {
				return "error: usage: key <vkHex> <holdMs>";
			}
			// Window and input calls run on their own thread: on the game thread they stalled the game
			// (and with it the dev channel) on the VM.
			const auto key = static_cast<std::uint8_t>(*vk);
			const auto hold = std::stoi(std::string{ args[1] });
			std::thread([key, hold] {
				if (!SendToGame(std::format("key {:02X}", key))) {
					return;
				}
				KeyEvent(key, true);
				std::this_thread::sleep_for(std::chrono::milliseconds(hold));
				KeyEvent(key, false);  // whatever is in front by now: a key left down would stay down
			}).detach();
			return std::format("pressing {:02X} for {} ms {}", *vk, args[1], FrontNow());
		}

		// ---- the mouse's raw input registration (game/MouseCapture.h) ----
		struct RawDevice  // RAWINPUTDEVICE
		{
			std::uint16_t page;
			std::uint16_t usage;
			std::uint32_t flags;
			void*         target;
		};
		static_assert(sizeof(RawDevice) == 16);

		// The process's registrations, or nothing when they can't be read (more than the list holds, or an error): an
		// unread list is never taken for "no mouse registered", which would register one over the game's own.
		std::optional<std::vector<MouseCapture::Registration>> RawRegistrations()
		{
			std::array<RawDevice, 32> list{};
			unsigned int              count = static_cast<unsigned int>(list.size());
			const auto                n = GetRegisteredRawInputDevices(list.data(), &count, sizeof(RawDevice));
			if (n == static_cast<unsigned int>(-1) || n > list.size()) {
				return std::nullopt;
			}
			std::vector<MouseCapture::Registration> out;
			for (unsigned int i = 0; i < n; ++i) {
				out.push_back({ list[i].page, list[i].usage, list[i].flags, reinterpret_cast<std::uintptr_t>(list[i].target) });
			}
			return out;
		}

		// A raw input target that is still a window of this process (one gone, or another process's, is stale).
		bool LiveWindowOfOurs(std::uintptr_t a_window)
		{
			unsigned long pid = 0;
			const auto    window = reinterpret_cast<void*>(a_window);
			return IsWindow(window) != 0 && GetWindowThreadProcessId(window, &pid) != 0 && pid == GetCurrentProcessId();
		}

		// WM_INPUT messages the game's window thread took off its queue (a WH_GETMESSAGE hook on that thread only; it reads
		// each message's data and leaves the message to the game).
		std::atomic<std::uint32_t> rawMouse{ 0 };
		std::atomic<std::uint32_t> rawMouseDown{ 0 };  // left button downs
		std::atomic<std::uint32_t> rawKeys{ 0 };
		void*                      rawHook = nullptr;

		long long __stdcall RawCount(int a_code, unsigned long long a_wParam, long long a_lParam)
		{
			struct Msg
			{
				void*              window;
				unsigned int       message;
				unsigned long long wParam;
				long long          lParam;
			};
			if (a_code >= 0 && a_wParam == 1) {  // HC_ACTION, PM_REMOVE
				const auto msg = reinterpret_cast<const Msg*>(a_lParam);
				if (msg && msg->message == 0x00FF) {  // WM_INPUT
					std::array<std::uint8_t, 64> input{};  // RAWINPUTHEADER (24) + RAWMOUSE (24) or RAWKEYBOARD (16)
					unsigned int                 size = static_cast<unsigned int>(input.size());
					if (GetRawInputData(reinterpret_cast<void*>(msg->lParam), 0x10000003, input.data(), &size, 24) != static_cast<unsigned int>(-1)) {  // RID_INPUT
						const auto type = *reinterpret_cast<const std::uint32_t*>(input.data());
						if (type == 0) {  // RIM_TYPEMOUSE
							++rawMouse;
							if ((*reinterpret_cast<const std::uint16_t*>(input.data() + 28) & 0x0001) != 0) {  // usButtonFlags: RI_MOUSE_LEFT_BUTTON_DOWN
								++rawMouseDown;
							}
						} else if (type == 1) {  // RIM_TYPEKEYBOARD
							++rawKeys;
						}
					}
				}
			}
			return CallNextHookEx(nullptr, a_code, a_wParam, a_lParam);
		}

		std::atomic<bool> mouseFixWanted{ false };
		std::uint32_t     mouseFixed = 0;  // times the mouse was registered for the game's window (for `mousedev`)

		// With the window in front: the mouse registered for the game's window if it isn't (MouseCapture::Fix). Returns
		// what was done, for a report.
		std::string FixMouseIfLost()
		{
			if (!GameInFront()) {
				return "not in front";
			}
			const auto window = GameWindow();
			const auto read = RawRegistrations();
			if (!read) {
				return "registrations unreadable";
			}
			const auto& list = *read;
			const auto  fix = MouseCapture::Fix(list, reinterpret_cast<std::uintptr_t>(window), LiveWindowOfOurs);
			if (!fix) {
				return "ok";
			}
			const RawDevice device{ fix->page, fix->usage, fix->flags, reinterpret_cast<void*>(fix->target) };
			const bool      done = RegisterRawInputDevices(&device, 1, sizeof(RawDevice)) != 0;
			if (done) {
				++mouseFixed;
			}
			REX::INFO("DevCommands: the mouse wasn't registered for the game's window ({}); registering it (flags 0x{:X}) {}, {} time(s) so far",
				MouseCapture::Describe(list, reinterpret_cast<std::uintptr_t>(window)), fix->flags, done ? "worked" : "failed", mouseFixed);
			return done ? "registered" : "register failed";
		}

		// Off the game thread (the input threads): asks the next frame to check the mouse, and waits for it.
		void WantMouseCapture()
		{
			mouseFixWanted = true;
			for (int i = 0; i < 20 && mouseFixWanted.load(); ++i) {
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			}
		}

		// Each frame (dev channel only): the WM_INPUT count hooked once the window exists, and the mouse checked when an
		// input command asks and every 2 s while the window is in front, so a mouse lost to a focus change comes back before
		// the next click.
		void MouseFrame()
		{
			static const bool dev = Config::Get().devChannel;
			if (!dev) {
				return;
			}
			if (!rawHook) {
				if (const auto window = GameWindow()) {
					rawHook = SetWindowsHookExA(3, RawCount, nullptr, GetWindowThreadProcessId(window, nullptr));  // WH_GETMESSAGE
				}
			}
			static auto next = std::chrono::steady_clock::now();
			const auto  now = std::chrono::steady_clock::now();
			if (mouseFixWanted.exchange(false) || now >= next) {
				next = now + std::chrono::seconds(2);
				FixMouseIfLost();
			}
		}

		// mousedev [fix]: the game's raw input: its registrations, which window has the keyboard focus, the WM_INPUT
		// messages it took so far (mouse, left button downs, keyboard), and (fix) the mouse registered now if it wasn't.
		std::string MouseDev(std::string_view a_args)
		{
			struct GuiThreadInfo  // GUITHREADINFO
			{
				unsigned long cbSize;
				unsigned long flags;
				void*         active;
				void*         focus;
				void*         capture;
				void*         menuOwner;
				void*         moveSize;
				void*         caret;
				long          rect[4];
			};
			static_assert(sizeof(GuiThreadInfo) == 72);
			const auto    window = GameWindow();
			GuiThreadInfo info{};
			info.cbSize = sizeof(info);
			const auto thread = window ? GetWindowThreadProcessId(window, nullptr) : 0;
			const bool gui = thread != 0 && GetGUIThreadInfo(thread, &info) != 0;
			const auto whose = [&](void* a_window) { return !a_window ? "none" : (a_window == window ? "game" : "other"); };
			const auto  read = RawRegistrations();
			std::string out = std::format("raw={} front={} focus={} active={} hook={} wmInput mouse={} leftDown={} keys={} fixed={}",
				read ? MouseCapture::Describe(*read, reinterpret_cast<std::uintptr_t>(window)) : std::string{ "unreadable" }, GameInFront() ? "yes" : "no",
				gui ? whose(info.focus) : "?", gui ? whose(info.active) : "?", rawHook ? "on" : "off", rawMouse.load(), rawMouseDown.load(), rawKeys.load(), mouseFixed);
			if (a_args.find("fix") != std::string_view::npos) {
				out += " fix: " + FixMouseIfLost();
			}
			return out;
		}

		// mouse <dx> <dy>: moves the mouse by that much (relative units), to turn the camera; with the
		// free camera (tfc) this is the only way to aim it from a script. mouse wheel <delta>: turns the wheel (120 a notch;
		// below 0 toward you): the game's view, out of first person into third and back, as a real wheel does on the rig, where
		// a key sent for the view did not take (tools/rig: `controls` reads the camera back).
		std::string Mouse(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() == 2 && args[0] == "wheel") {
				const auto delta = std::stoi(std::string{ args[1] });
				std::thread([delta] {
					if (SendToGame("mouse")) {
						WantMouseCapture();
						mouse_event(0x0800u, 0, 0, static_cast<unsigned long>(delta), 0);  // MOUSEEVENTF_WHEEL
					}
				}).detach();
				return std::format("wheel {} {}", delta, FrontNow());
			}
			if (args.size() < 2) {
				return "error: usage: mouse <dx> <dy> | mouse wheel <delta>";
			}
			const auto dx = std::stoi(std::string{ args[0] });
			const auto dy = std::stoi(std::string{ args[1] });
			std::thread([dx, dy] {
				if (SendToGame("mouse")) {
					WantMouseCapture();
					mouse_event(1u, static_cast<unsigned long>(dx), static_cast<unsigned long>(dy), 0, 0);  // MOUSEEVENTF_MOVE
				}
			}).detach();
			return std::format("moving {}", FrontNow());
		}

		// The game's client area on the screen (no title bar, no borders), or nothing when it has none or is off every screen.
		std::optional<WindowFocus::Rect> ClientArea(void* a_window)
		{
			WindowFocus::Rect  client{};
			WindowFocus::Point origin{};
			if (!a_window || !OnScreen(a_window) || !GetClientRect(a_window, &client) || !ClientToScreen(a_window, &origin)) {
				return std::nullopt;
			}
			const WindowFocus::Rect on{ origin.x, origin.y, origin.x + client.right, origin.y + client.bottom };
			if (on.right <= on.left || on.bottom <= on.top) {
				return std::nullopt;
			}
			return on;
		}

		// The top-level window at a screen point. WindowFromPoint hit-tests the windows there (WM_NCHITTEST): off the game thread only.
		void* RootAt(long a_x, long a_y)
		{
			const auto hit = WindowFromPoint(WindowFocus::Point{ a_x, a_y });
			return hit ? GetAncestor(hit, 2) : nullptr;  // GA_ROOT
		}

		// Off the game thread: the cursor on a point of the game's client area that the game's main window is under, so the click lands
		// on the game and not on the window under the cursor: one on another screen or beside a smaller game window, or one kept on top
		// of the game (a system error box, 2026-11-10: every click of that day's rig run landed on it and took the front). The rule and
		// the points tried are tools/input.ps1's (WindowFocus::FindSpot). The cursor's own point stays when it is one; a free point is
		// moved to (SetCursorPos makes no raw mouse movement: the camera doesn't turn); with none free the click is refused: ok is
		// false, line says why (spot=covered|offscreen|nogame, as input.ps1 prints it) and cover names what is over the game.
		struct ClickSpot
		{
			bool        ok;
			std::string line;
			std::string cover;
		};

		ClickSpot PlaceCursorForClick(void* a_window)
		{
			if (!a_window) {
				return { false, "spot=nogame (the game has no window)", "no game window" };
			}
			const auto client = ClientArea(a_window);
			if (!client) {
				return { false, "spot=offscreen (the game's window is minimised, parked off every screen or has no client area; focus brings it back)", "the game's window off every screen" };
			}
			WindowFocus::Point cursor{};
			GetCursorPos(&cursor);
			std::vector<std::string> misses;  // what was under each point tried that the game's main window was not, in order
			const auto               found = WindowFocus::FindSpot(*client, cursor.x, cursor.y, [&](long a_x, long a_y) {
				const auto root = RootAt(a_x, a_y);
				if (root == a_window) {
					return true;
				}
				misses.push_back(WindowName(root));
				return false;
			});
			// the cursor's own point was tried first only when it is on the client area
			const auto why = WindowFocus::Contains(*client, cursor.x, cursor.y) && !misses.empty() ?
			                     std::format("the cursor's point {},{} was under {}", cursor.x, cursor.y, misses.front()) :
			                     std::format("the cursor {},{} was off the game's client area", cursor.x, cursor.y);
			switch (found.spot) {
			case WindowFocus::Spot::kKept:
				return { true, std::format("spot=ok {},{}", found.x, found.y), {} };
			case WindowFocus::Spot::kMoved:
				SetCursorPos(static_cast<int>(found.x), static_cast<int>(found.y));
				REX::INFO("DevCommands: the cursor was moved to {},{} for a click: {}", found.x, found.y, why);
				return { true, std::format("spot=moved {},{} ({})", found.x, found.y, why), {} };
			default:
				break;
			}
			std::set<std::string> covers{ misses.begin(), misses.end() };
			std::string           joined;
			for (const auto& c : covers) {
				joined += (joined.empty() ? "" : "; ") + c;
			}
			return { false, std::format("spot=covered (no point of the game's client area is free: covered by {}; {})", joined, why), joined };
		}

		// Off the game thread, just before a press: what is under the cursor if that is not the game's client area with its main window
		// there (a window that came up since the spot was found would take the press), else nothing.
		std::optional<std::string> CoverAtCursor(void* a_window)
		{
			WindowFocus::Point cursor{};
			GetCursorPos(&cursor);
			const auto client = ClientArea(a_window);
			if (!client || !WindowFocus::Contains(*client, cursor.x, cursor.y)) {
				return std::format("the cursor {},{} is off the game's client area", cursor.x, cursor.y);
			}
			const auto root = RootAt(cursor.x, cursor.y);
			return root == a_window ? std::nullopt : std::optional{ WindowName(root) };
		}

		// click <holdMs>: presses the left mouse button for that long (firing a drawn weapon in a test). Sent only with the cursor
		// on a point of the game no other window covers (PlaceCursorForClick, before anything is sent: a refused click sends
		// nothing, not even the Alt tap that wins the front) and the game in front; checked once more just before the press, after
		// the front is won (a click refused there sends no press, but the Alt tap, if one was needed, has gone out: the log says so).
		// A refused click is dropped and tallied like a key that could not reach the game, and only as dropped (`focus` shows it:
		// dropped=, lastDropped= over what covered the point) and logged. The answer can't say it: the checks hit-test other windows, so they run off
		// the game thread, and a command never waits for its thread (it deadlocked the game).
		std::string Click(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const int hold = args.empty() ? 60 : std::stoi(std::string{ args[0] });
			std::thread([hold] {
				const auto window = GameWindow();
				const auto spot = PlaceCursorForClick(window);
				if (!spot.ok) {
					inputTally.Record(WindowFocus::Outcome::kDropped, "click", spot.cover);
					REX::WARN("DevCommands: click not sent: {}", spot.line);
					return;
				}
				const auto outcome = WinFront("click");
				if (!outcome) {
					return;
				}
				WantMouseCapture();
				if (const auto cover = CoverAtCursor(window)) {
					inputTally.Record(WindowFocus::Outcome::kDropped, "click", *cover);
					REX::WARN("DevCommands: click not sent: {} is under the cursor now ({} when the spot was found){}", *cover, spot.line,
						*outcome == WindowFocus::Outcome::kSentAfterFront ? "; the Alt tap that brought the game to the front went out" : "");
					return;
				}
				inputTally.Record(*outcome, "click");  // only now: one refused above is dropped, never sent as well
				mouse_event(0x0002u, 0, 0, 0, 0);  // left down
				std::this_thread::sleep_for(std::chrono::milliseconds(hold));
				mouse_event(0x0004u, 0, 0, 0, 0);  // left up, whatever is in front by now: a button left down would stay down
			}).detach();
			return std::format("clicking for {} ms {}", hold, FrontNow());
		}

		// focus: asks for the game to come to the front if it isn't, and says whether it is in front as the
		// command runs (ask again a moment later for the request's effect) and what became of the input so far.
		std::string Focus(std::string_view)
		{
			// Never waited for: the window calls send messages to the game thread, which is the thread
			// running this command (waiting here deadlocked the game on 2026-10-09).
			const auto now = FrontNow();
			if (!GameInFront()) {
				std::thread([] {
					BringGameToFront();
					WantMouseCapture();
				}).detach();
			}
			return std::format("{} input: {}", now, inputTally.Describe());
		}

		// pa: the local player's power armor state as the status reports it.
		std::string PowerArmorInfo(std::string_view)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return "error: no player";
			}
			const auto middle = player->currentProcess ? player->currentProcess->middleHigh : nullptr;
			const auto occupied = middle ? middle->occupiedFurniture.get() : nullptr;
			const auto last = player->lastUsedPowerArmor.get();
			const auto base = occupied ? occupied->GetObjectReference() : nullptr;
			return std::format("engineSaysPA={} extraPA={} occupied={:08X} base={:08X} lastFrame={:08X}", RE::PowerArmor::PlayerInPowerArmor(), Equipment::InPowerArmor(player), occupied ? occupied->GetFormID() : 0, base ? base->GetFormID() : 0, last ? last->GetFormID() : 0);
		}

		// paframes [radius]: the power armor frames near the local player, each with whether the engine would let our player
		// into it and why not (Equipment::DescribeFrameUse), its distance, which game's it is (NpcSync::Owner), whether it
		// carries the keyword the workshop copies get (marked: a copy an older version left, FrameShare::Ghost) and whether
		// anything is in it.
		std::string PowerArmorFrames(std::string_view a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->GetParentCell()) {
				return "error: not in game";
			}
			const auto  args = SplitArgs(a_args);
			const float radius = args.empty() ? 3000.0f : ParseFloat(args[0]).value_or(3000.0f);
			std::string out;
			int         count = 0;
			RE::TES::GetSingleton()->ForEachReferenceInRange(player->data.location, radius, [&](RE::TESObjectREFR* a_ref) {
				if (!a_ref || count >= 20 || !Equipment::IsPowerArmorFrame(a_ref->GetObjectReference())) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				out += std::format("{}{} at {:.0f} owner={:08X} refOwned={} marked={} holds={}", count++ ? "; " : "", Equipment::DescribeFrameUse(a_ref), a_ref->data.location.GetDistance(player->data.location), NpcSync::Owner(a_ref->GetFormID()),
					a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kOwnership), WorkshopSync::IsCopyMarked(*a_ref), WorkshopSync::HoldsAnything(a_ref));
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return std::format("{} ({}; {})", count ? out : "none", Equipment::DescribeFrameMends(), Equipment::DescribePlayerUse());
		}

		// npcpa [refHex]: an actor's power armor as the engine has it (in, its state, its frame, its skeleton, its process level),
		// and for a mirror the frame copy it is shown in (MirrorFrames). Alone, MirrorFrames' counters.
		std::string NpcPowerArmor(std::string_view a_args)
		{
			if (a_args.empty()) {
				return MirrorFrames::Describe();
			}
			const auto id = ParseHex(a_args);
			const auto actor = id ? SaveGuard::LookUp<RE::Actor>(*id) : nullptr;
			return actor ? MirrorFrames::DescribeOf(actor) : "error: no such actor";
		}

		std::string Console(std::string_view a_args)
		{
			if (a_args.empty()) {
				return "error: usage: console <command>";
			}
			const std::string command{ a_args };
			REX::INFO("DevCommands: console {}", command);
			ConsoleQueue::Run(command);
			return "ok";
		}

		// findnpc <text>: lists NPC base forms whose name contains <text> (case-insensitive).
		std::string FindNpc(std::string_view a_args)
		{
			if (a_args.empty()) {
				return "error: usage: findnpc <text>";
			}

			const auto lower = [](std::string_view a_str) {
				std::string out{ a_str };
				std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				return out;
			};
			const auto needle = lower(a_args);

			std::string result;
			int         count = 0;
			for (const auto npc : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESNPC>()) {
				if (!npc) {
					continue;
				}
				const auto name = RE::TESFullName::GetFullName(*npc);
				if (name.empty() || lower(name).find(needle) == std::string::npos) {
					continue;
				}
				result += std::format("{}{:08X} '{}'", count ? "; " : "", npc->GetFormID(), name);
				if (++count == 15) {
					break;
				}
			}
			return count ? result : "no matches";
		}

		// findref <text>: actor references (loaded or not) whose name contains the text.
		std::string FindRef(std::string_view a_args)
		{
			if (a_args.empty()) {
				return "error: usage: findref <text>";
			}
			const auto lower = [](std::string_view a_str) {
				std::string out{ a_str };
				std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				return out;
			};
			const auto  needle = lower(a_args);
			std::string result;
			int         count = 0;
			const auto& [map, lock] = RE::TESForm::GetAllForms();
			RE::BSAutoReadLock l{ lock };
			if (!map) {
				return "no matches";
			}
			for (const auto& [id, form] : *map) {
				const auto actor = form ? form->As<RE::Actor>() : nullptr;
				const auto base = actor ? actor->GetObjectReference() : nullptr;
				if (!base || count >= 20 || (id >> 24) == 0xFF) {
					continue;
				}
				const auto name = RE::TESFullName::GetFullName(*base);
				if (name.empty() || lower(name).find(needle) == std::string::npos) {
					continue;
				}
				result += std::format("{}{:08X} '{}' dead={} 3d={}", count ? "; " : "", id, name, actor->IsDead(false), actor->Get3D() != nullptr);
				++count;
			}
			return count ? result : "no matches";
		}

		// safenpc [female|male]: lists named human NPC bases with no factions and no templates,
		// i.e. candidates for remote player stand-ins that won't drag in crimes or quests.
		std::string SafeNpc(std::string_view a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto playerRace = player ? player->race : nullptr;
			const bool wantFemale = a_args == "female";
			const bool wantMale = a_args == "male";

			std::string result;
			int         count = 0;
			for (const auto npc : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESNPC>()) {
				if (!npc || npc->UsesTemplate() || !npc->factions.empty() || npc->IsUnique()) {
					continue;
				}
				if (playerRace && npc->GetFormRace() != playerRace) {
					continue;
				}
				if ((wantFemale && !npc->IsFemale()) || (wantMale && npc->IsFemale())) {
					continue;
				}
				const auto name = RE::TESFullName::GetFullName(*npc);
				if (name.empty()) {
					continue;
				}
				result += std::format("{}{:08X} '{}'", count ? "; " : "", npc->GetFormID(), name);
				if (++count == 25) {
					break;
				}
			}
			return count ? result : "no matches";
		}

		// actors [radius]: lists loaded actors near the player, 200 at most (off=true: switched off or deleted, a copy on its way out).
		std::string Actors(std::string_view a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell) {
				return "error: not in game";
			}
			const float radius = ParseFloat(a_args).value_or(3000.0f);
			std::string out;
			int         count = 0;
			cell->ForEachReferenceInRange(player->data.location, radius, [&](RE::TESObjectREFR* a_ref) {
				const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
				if (actor && !actor->IsPlayerRef() && count < 200) {
					const auto base = actor->GetObjectReference();
					out += std::format("{}{:08X} '{}' dead={} off={}", count ? "; " : "", actor->GetFormID(), base ? RE::TESFullName::GetFullName(*base) : ""sv, actor->IsDead(false),
						actor->IsDisabled() || actor->IsDeleted());
					++count;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return count ? out : "none";
		}

		// scenes [radius]: the loaded actors near the player (every loaded cell) that are in a scene in this game (30 at
		// most): the actor, its name, the scene, the scene's flags (the record's, as CommonLibF4 reads them), the scene's
		// quest, the id the session knows the actor by (sid=, NpcSync::SessionId; 0 not shared), whether the
		// scene is the one a friend's stage started here (QuestSync::SessionScene), the player who runs the actor (owner=,
		// 0 nobody), whether it is dead, how far it is, and last how the session shares the scene's quest (QuestSync::Kind).
		// For the rig's ambient-talk step: a copy of an NPC a friend's game runs, in a scene in our game.
		std::string Scenes(std::string_view a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto tes = RE::TES::GetSingleton();
			if (!player || !player->GetParentCell() || !tes) {
				return "error: not in game";
			}
			const float radius = ParseFloat(a_args).value_or(3000.0f);
			std::string out;
			int         count = 0;
			tes->ForEachReferenceInRange(player->data.location, radius, [&](RE::TESObjectREFR* a_ref) {
				const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
				const auto scene = actor && !actor->IsPlayerRef() ? actor->GetCurrentScene() : nullptr;
				if (scene && count < 30) {
					const auto base = actor->GetObjectReference();
					const auto quest = scene->parentQuest;
					const auto sid = NpcSync::SessionId(actor->GetFormID());
					out += std::format("{}{:08X} '{}' scene={:08X} sceneFlags={:X} quest={:08X} sid={:08X} session={} owner={} dead={} dist={:.0f} kind={}", count ? "; " : "", actor->GetFormID(),
						base ? RE::TESFullName::GetFullName(*base) : ""sv, scene->GetFormID(), scene->flags, quest ? quest->GetFormID() : 0, sid, scene->GetFormID() == QuestSync::SessionScene(),
						NpcSync::Owner(sid), actor->IsDead(false), actor->data.location.GetDistance(player->data.location), QuestSync::Kind(quest));
					++count;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return count ? out : "none";
		}

		// trace start [hz] [probe] | trace stop: samples the player and every stand-in (position, heading,
		// speed) at a fixed rate into F4Multiplayer_trace.csv next to the dev token. Run in both
		// games at once and compare the files: the owner's path against the stand-in's copy of it
		// (lag, error) is what a movement-sync change has to keep or improve.
		// With probe, every engine update of every puppet with a target is written too (Puppets::ProbeRow), one row each,
		// as ep<id> for a friend's stand-in (id: the friend's) and en<form id> for a mirrored NPC, stamped with the engine
		// frame's time; and on each sample a row of our own player as our game moves and animates them (sme). The columns
		// after the usual seven:
		//   ep/en: frameMs putOk putX putY putZ foundX foundY foundZ drawnOk drawnX drawnY drawnZ ctrlState ctrlFlags support
		//          outVz dirRead speedRead animDriven dirSent dirPlayed dirReal flags mode err wallMs engAsked engApplied engCalls engHeld engAskedZ engAppliedZ moveMode gait feedDir feedSpeed
		//          frozenCh frozenEv freezeDir freezeSpeed graphDriven fwdState
		//          legs polls heldPoll chDir chSpeed queued engWay engAskX engAskY realX realY
		//          (x y z: where the update
		//          put it, rz: the heading it gave, speed: the sender's; found less put: what the engine did to it between our
		//          updates; dirPlayed: the Direction its legs were given, gliding the drawn one, -1 none; mode: 0 placed, 1 glided,
		//          2 put on its path while gliding, 3 moved by the engine with our step (puppetdrive move on; x y z and rz then the
		//          body's as the engine left it, dirReal the way it went since the update before, engApplied and engAppliedZ how
		//          far it really went in its own frame); err: gliding or moved by the engine, how far off its path it was before the
		//          step (across the ground alone, moved by the engine); engAsked,
		//          engApplied, engCalls: the engine's movement of it across the ground since the update before (Actor::ApplyMovementDelta,
		//          StandInMove.h), asked and applied, units, and how many calls; engHeld: 1 when puppetdrive engine hold or all was on;
		//          engAskedZ, engAppliedZ: the same up or down, units, below 0 down; moveMode: its friend's moveMode bits as sent,
		//          hex (0x40 walking, 0x80 running, 0x100 sprinting); gait: the gait its graph was last told, 0 walk, 1 jog, 2 run;
		//          dirRead, speedRead: the graph's Direction and Speed as the update began, what the engine's channels wrote over
		//          ours on the animation update before, so what its legs played; feedDir, feedSpeed: what those channels read
		//          from its process then, the movement direction as a turn and the desired speed, -1 not read: GraphChannels.h;
		//          frozenCh frozenEv: the process's freezeGraphLocomotionChannels and ...Events, 1 set, as the update began, before
		//          ours took the channels' holds off; freezeDir freezeSpeed: the graph's bFreezeDirectionUpdate and
		//          bFreezeSpeedUpdate then; graphDriven: its bGraphDriven; fwdState: its iSyncForwardState; -1 not read;
		//          legs: the puppetlegs mode (GraphChannels::Legs); polls: its post-channel functor's runs since our update before,
		//          as the engine's channels had just written its graph; heldPoll: the process's freezeGraphLocomotionChannels then, 1
		//          set; chDir chSpeed: what the Direction and Speed channels gave its graph then; queued: move actions we queued
		//          (puppetlegs action, all); engWay: the way the engine walked it since our update before, against its heading, a
		//          turn (a clip's root motion: 0.5 a backward clip), from the engine's steps as it asks them, in its own frame
		//          (before 2026-11-30 the heading was taken off them again: that column read the Direction fed less the heading);
		//          -1 not seen or none; engAskX engAskY: the steps asked of the engine's movement calls since our update before,
		//          summed in its own frame (+x right, +y ahead), units; realX realY: moved by the engine (mode 3, after another),
		//          the body's real step over that time in the same frame, 0 else)
		//   sme:   dirGraph dirReal firstPerson weaponDrawn sneaking moveMode sentHeading sentDir shaped
		//          (sentHeading, degrees, -1000 none yet, and sentDir: the heading and Direction our last state carried; shaped: 1
		//          when that was not our own but what a third-person body would do, in first person, game/BodyFacing.h);
		//          (moveMode: our ActorState::moveMode bits, hex; dirGraph: the Direction our graph has, which we send in third person;
		//          dirReal: the way the player went since the last sample, against their heading; -1 standing)
		// tools/rig/jitter.awk reads them.
		// The rows are stamped with the system clock as it read at `trace start`, run on by the steady clock: a step of the
		// system clock during a trace (a time service setting it; 2026-11-07 the VM's was set 1.9 s ahead and back within
		// 15 s) moves no row, and `trace stop` says how far the system clock stepped (wallStep=: its reading less the run-on
		// one), so a script lining two machines' traces up by their clocks' offset tells a step from a steady offset.
		struct Trace
		{
			bool                                  active = false;
			bool                                  probe = false;  // Puppets' probe rows, and our player's (sme)
			std::optional<RE::NiPoint3>           lastMe;         // our player's place at the last sample (sme's dirReal)
			std::chrono::milliseconds             gap{ 50 };
			std::chrono::steady_clock::time_point next{};
			std::chrono::steady_clock::time_point steady0{};
			double                                wall0 = 0.0;  // the system clock at steady0, ms since the epoch
			std::vector<std::string>              rows;

			// A steady-clock moment's stamp: the system clock at the start, run on by the steady clock.
			[[nodiscard]] double Stamp(std::chrono::steady_clock::time_point a_at) const
			{
				return wall0 + std::chrono::duration<double, std::milli>(a_at - steady0).count();
			}
		};
		Trace trace;

		// The probe's rows since the last sample (trace ... probe): see TraceCmd for the columns.
		void TraceProbe()
		{
			const auto rows = Puppets::DrainProbe();
			if (rows.empty()) {
				return;
			}
			std::unordered_map<std::uint32_t, std::uint32_t> friends;  // a stand-in's form ID: its friend's id
			for (const auto& info : RemotePlayers::List()) {
				if (info.actor) {
					friends[info.actor->GetFormID()] = info.id;
				}
			}
			const auto   steadyNow = std::chrono::steady_clock::now();
			const double msNow = trace.Stamp(steadyNow);
			const auto   stamp = [&](std::chrono::steady_clock::time_point a_at) { return msNow - std::chrono::duration<double, std::milli>(steadyNow - a_at).count(); };
			for (const auto& row : rows) {
				const auto it = friends.find(row.formId);
				const auto who = row.kind == Puppets::Kind::kPlayer && it != friends.end() ? std::format("ep{}", it->second) : std::format("en{:08X}", row.formId);
				trace.rows.push_back(std::format("{:.3f},{},{:.2f},{:.2f},{:.2f},{:.2f},{:.1f},{:.3f},{},{:.2f},{:.2f},{:.2f},{:.2f},{:.2f},{:.2f},{},{:.2f},{:.2f},{:.2f},{},{:X},{},{:.3f},{:.4f},{:.1f},{},{:.4f},{:.4f},{:.4f},{:X},{},{:.2f},{:.3f},{:.2f},{:.2f},{},{},{:.2f},{:.2f},{:X},{},{:.4f},{:.1f},{},{},{},{},{},{},{},{},{},{:.4f},{:.1f},{},{:.4f},{:.2f},{:.2f},{:.2f},{:.2f}",
					stamp(row.frameAt), who, row.target.x, row.target.y, row.target.z, row.heading * 57.29578f, row.speedSent, row.frameSeconds * 1000.0f,
					row.hasPut ? 1 : 0, row.put.x, row.put.y, row.put.z, row.found.x, row.found.y, row.found.z,
					row.hasDrawn ? 1 : 0, row.drawn.x, row.drawn.y, row.drawn.z,
					row.hasController ? row.controllerState : -1, row.controllerFlags, row.supportCount, row.outVelocityZ,
					row.directionRead, row.speedRead, row.animationDriven ? 1 : 0, row.directionSent, row.directionPlayed, row.directionReal, row.flags, static_cast<int>(row.mode), row.error, stamp(row.at), row.engine.asked, row.engine.applied, row.engine.calls, row.engineHeld ? 1 : 0, row.engine.askedZ, row.engine.appliedZ, row.moveMode, row.gait, row.feedDirection, row.feedSpeed, row.channelsFrozen, row.eventsFrozen, row.freezeDirection, row.freezeSpeed, row.graphDriven, row.forwardState,
					GraphChannels::NameOf(row.legs), row.polls, row.heldAtPoll, row.channelDirection, row.channelSpeed, row.actionsQueued, row.engineWay,
					row.engine.askedX, row.engine.askedY, row.realX, row.realY));
			}
		}

		double WallMs()
		{
			return std::chrono::duration<double, std::milli>(std::chrono::system_clock::now().time_since_epoch()).count();
		}

		std::string TraceCmd(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (!args.empty() && args[0] == "start") {
				const float hz = args.size() > 1 ? ParseFloat(args[1]).value_or(20.0f) : 20.0f;
				const bool  probe = std::ranges::find(args, std::string_view{ "probe" }) != args.end();
				trace = {};
				trace.probe = probe;
				Puppets::SetProbe(false);  // rows of an earlier probe dropped
				Puppets::SetProbe(probe);
				// Up to every frame (a rate over the frame rate samples each frame once): smoothness is a frame-by-frame thing.
				trace.gap = std::chrono::milliseconds{ static_cast<int>(1000.0f / std::clamp(hz, 1.0f, 500.0f)) };
				trace.steady0 = std::chrono::steady_clock::now();
				trace.wall0 = WallMs();
				trace.active = true;
				trace.rows.push_back("ms,who,x,y,z,rz,speed");
				return std::format("tracing every {} ms{}", trace.gap.count(), probe ? ", with the puppets' probe" : "");
			}
			if (!args.empty() && args[0] == "stop") {
				// How far the system clock moved from the run-on stamps since the start: 0, give or take a millisecond, when
				// nothing set it. None unless this trace is running: a stop whose start was lost would otherwise measure from
				// an earlier trace's start (wall0 outlives a stop).
				const auto step = trace.active && trace.wall0 > 0.0 ? std::format(" wallStep={:.0f}", WallMs() - trace.Stamp(std::chrono::steady_clock::now())) : std::string{};
				if (trace.active && trace.probe) {
					TraceProbe();
				}
				Puppets::SetProbe(false);
				trace.active = false;
				const auto path = DevChannel::DevFile("F4Multiplayer_trace.csv");
				if (path.empty()) {
					return "error: no documents folder";
				}
				std::ofstream file{ path, std::ios::trunc };
				for (const auto& row : trace.rows) {
					file << row << '\n';
				}
				const auto count = trace.rows.size();
				trace.rows.clear();
				return std::format("{} rows -> {}{}", count, path.string(), step);
			}
			return "error: usage: trace start [hz] | trace stop";
		}

		// netsim [off | <lagMs> [jitterMs] [lossPercent] [spikeMs] [spikePercent] [unordered] | stamp wall|frame|previous |
		// place wall|frame | lead <percent>]: friends' movement states come in as over a worse connection (NetSim.h): a LAN
		// rig drawn as over Steam's relays, for the trace. No arguments: as it is. stamp, place: what our states are stamped
		// with and where stand-ins are placed on their paths (FrameClock.h); lead: the quantile of recent leads stand-ins are
		// drawn behind by (StateBuffer::LEAD_QUANTILE; 100 is the furthest); to measure one against another.
		std::string NetSimCmd(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto describe = [] {
				return std::format("{} stamp={} place={} lead={:.0f}", RemotePlayers::DescribeNetSim(), FrameClock::StampName(FrameClock::GetStamp()),
					FrameClock::PlaceName(FrameClock::GetPlace()), StateBuffer::leadQuantile.load(std::memory_order_relaxed) * 100.0f);
			};
			if (args.size() == 2 && args[0] == "lead") {
				const auto percent = ParseFloat(args[1]);
				if (!percent || *percent < 50.0f || *percent > 100.0f) {
					return "error: usage: netsim lead <50-100>";
				}
				StateBuffer::leadQuantile.store(*percent / 100.0f, std::memory_order_relaxed);
				return describe();
			}
			if (args.size() == 2 && args[0] == "stamp") {
				if (args[1] == "wall") {
					FrameClock::SetStamp(FrameClock::Stamp::kWall);
				} else if (args[1] == "frame") {
					FrameClock::SetStamp(FrameClock::Stamp::kFrame);
				} else if (args[1] == "previous") {
					FrameClock::SetStamp(FrameClock::Stamp::kPrevious);
				} else {
					return "error: usage: netsim stamp wall|frame|previous";
				}
				return describe();
			}
			if (args.size() == 2 && args[0] == "place") {
				if (args[1] == "wall") {
					FrameClock::SetPlace(FrameClock::Place::kWall);
				} else if (args[1] == "frame") {
					FrameClock::SetPlace(FrameClock::Place::kFrame);
				} else {
					return "error: usage: netsim place wall|frame";
				}
				return describe();
			}
			if (args.empty()) {
				return describe();
			}
			NetSim::Settings settings;
			if (args[0] != "off") {
				const auto number = [&](std::size_t a_index) { return a_index < args.size() ? ParseFloat(args[a_index]) : std::optional<float>{ 0.0f }; };
				const auto lag = number(0), jitter = number(1), loss = number(2), spike = number(3), spikes = number(4);
				if (!lag || !jitter || !loss || !spike || !spikes || *lag < 0.0f || *lag > 2000.0f || *jitter < 0.0f || *jitter > 2000.0f || *loss < 0.0f || *loss > 100.0f || *spike < 0.0f ||
					*spike > 2000.0f || *spikes < 0.0f || *spikes > 100.0f) {
					return "error: usage: netsim [off | <lagMs> [jitterMs] [lossPercent] [spikeMs] [spikePercent] [unordered] | stamp wall|frame|previous | place wall|frame | lead <percent>]";
				}
				settings.lagMs = static_cast<int>(*lag);
				settings.jitterMs = static_cast<int>(*jitter);
				settings.lossPercent = *loss;
				settings.spikeMs = static_cast<int>(*spike);
				settings.spikePercent = *spikes;
				settings.ordered = !(args.size() > 5 && args[5] == "unordered");
			}
			RemotePlayers::SetNetSim(settings);
			return describe();
		}

		void TraceFrame()
		{
			if (!trace.active) {
				return;
			}
			if (trace.probe) {
				TraceProbe();  // every row since the last frame, whatever the sample rate
			}
			const auto now = std::chrono::steady_clock::now();
			if (now < trace.next) {
				return;
			}
			trace.next = now + trace.gap;
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->GetParentCell()) {
				return;
			}
			const auto ms = std::llround(trace.Stamp(now));
			const auto row = [&](std::string_view a_who, RE::Actor* a_actor) {
				const auto& p = a_actor->data.location;
				float speed = 0.0f;
				{
					RE::NiPoint3 v;
					a_actor->GetLinearVelocity(v);
					speed = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
				}
				trace.rows.push_back(std::format("{},{},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f}", ms, a_who, p.x, p.y, p.z, a_actor->data.angle.z * 57.29578f, speed));
			};
			row("me", player);
			// Our own player as our game moves and animates them (trace ... probe): the Direction their graph has, which is the one
			// we send, against the way they really went since the last sample; the camera, the weapon and the sneak, which may
			// change what that Direction means.
			if (trace.probe) {
				static const RE::BSFixedString& directionVar = *new RE::BSFixedString{ "Direction" };
				const auto& p = player->data.location;
				float       dirGraph = -1.0f;
				static_cast<const RE::IAnimationGraphManagerHolder*>(player)->GetGraphVariableImplFloat(directionVar, dirGraph);
				float dirReal = -1.0f;
				if (trace.lastMe) {
					const float dx = p.x - trace.lastMe->x;
					const float dy = p.y - trace.lastMe->y;
					if (dx * dx + dy * dy >= 0.01f) {
						dirReal = (std::atan2(dx, dy) - player->data.angle.z) / (2.0f * std::numbers::pi_v<float>);
						dirReal -= std::floor(dirReal);
						dirReal = dirReal >= 1.0f ? 0.0f : dirReal;
					}
				}
				trace.lastMe = p;
				const auto  camera = RE::PlayerCamera::GetSingleton();
				const bool  first = camera && camera->currentState && static_cast<int>(camera->currentState->id.underlying()) == RE::CameraStates::kFirstPerson;
				const auto  process = player->currentProcess;
				const float speed = process && process->middleHigh ? process->middleHigh->animationSpeed : 0.0f;
				// What our last state carried (Session::LastSentFacing): the body friends are shown, in first person not our own.
				const auto  sent = Session::LastSentFacing();
				trace.rows.push_back(std::format("{},sme,{:.2f},{:.2f},{:.2f},{:.2f},{:.1f},{:.4f},{:.4f},{},{},{},{:X},{:.2f},{:.4f},{}", ms, p.x, p.y, p.z, player->data.angle.z * 57.29578f, speed, dirGraph, dirReal,
					first ? 1 : 0, WeaponOut(*player) ? 1 : 0, player->IsSneaking() ? 1 : 0,
					static_cast<std::uint16_t>(static_cast<const RE::ActorState&>(*player).moveMode),
					sent ? sent->heading * 57.29578f : -1000.0f, sent ? sent->direction : -1.0f, sent && sent->shaped ? 1 : 0));
			}
			// Stamps from the steady clock on the trace's own clock, to a fraction of a millisecond (the whole one the rows above
			// are stamped with is 5% of a frame at 48 fps).
			const auto   steadyNow = std::chrono::steady_clock::now();
			const double msNow = trace.Stamp(steadyNow);
			// A stand-in as its engine update last put it, stamped with that moment: what was drawn, and when.
			for (const auto& info : RemotePlayers::List()) {
				if (!info.actor) {
					continue;
				}
				const auto put = Puppets::LastPut(info.actor);
				if (!put) {
					row(std::format("p{}", info.id), info.actor);
					continue;
				}
				const double stamp = msNow - std::chrono::duration<double, std::milli>(steadyNow - put->at).count();
				trace.rows.push_back(std::format("{:.3f},p{},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f}", stamp, info.id, put->position.x, put->position.y, put->position.z, info.actor->data.angle.z * 57.29578f, 0.0f));
				// The same place at the time on its path it was put at (FrameClock.h, the engine's frame): how far it stepped each
				// frame against how far the engine moved all else in that frame.
				const double placedStamp = msNow - std::chrono::duration<double, std::milli>(steadyNow - put->placedAt).count();
				trace.rows.push_back(std::format("{:.3f},fp{},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f}", placedStamp, info.id, put->position.x, put->position.y, put->position.z, info.actor->data.angle.z * 57.29578f, 0.0f));
				// And at the times of the frame the timer had marked at that update (tp) and the one before (qp): which the engine
				// drew everything else at shows as the even one.
				for (const auto& [who, when] : { std::pair{ "tp", put->frameAt }, std::pair{ "qp", put->previousAt } }) {
					const double frameStamp = msNow - std::chrono::duration<double, std::milli>(steadyNow - when).count();
					trace.rows.push_back(std::format("{:.3f},{}{},{:.1f},{:.1f},{:.1f},{:.1f},0.0", frameStamp, who, info.id, put->position.x, put->position.y, put->position.z, info.actor->data.angle.z * 57.29578f));
				}
			}
			// The player's place now at the time of the frame the engine's timer last timed (fme) and the one before (qme):
			// which of the two moved them here shows as the even one. And the timer itself (tim: its frame time, the same
			// before the time multiplier, both in ms, and its time), to check it is read right.
			{
				const auto& p = player->data.location;
				const double frameStamp = msNow - std::chrono::duration<double, std::milli>(steadyNow - FrameClock::Now()).count();
				const double previousStamp = msNow - std::chrono::duration<double, std::milli>(steadyNow - FrameClock::Previous()).count();
				trace.rows.push_back(std::format("{:.3f},fme,{:.1f},{:.1f},{:.1f},{:.1f},0.0", frameStamp, p.x, p.y, p.z, player->data.angle.z * 57.29578f));
				trace.rows.push_back(std::format("{:.3f},qme,{:.1f},{:.1f},{:.1f},{:.1f},0.0", previousStamp, p.x, p.y, p.z, player->data.angle.z * 57.29578f));
				const auto timer = FrameClock::Read();
				trace.rows.push_back(std::format("{:.3f},tim,{:.3f},{:.3f},{},0.0,0.0", msNow, timer.delta * 1000.0f, timer.realDelta * 1000.0f, timer.lastTime));
			}
			// Every other actor nearby (shared NPCs have the same form ID in both games, so the two files
			// line up by it): a mirrored NPC drifting up or sinking shows as a height error over time.
			RE::TES::GetSingleton()->ForEachReferenceInRange(player->data.location, 3000.0f, [&](RE::TESObjectREFR* a_ref) {
				const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
				if (actor && !actor->IsPlayerRef() && !Puppets::IsPuppet(actor) && actor->Get3D() && Protocol::IsShareableRef(actor->GetFormID())) {
					row(std::format("n{:08X}{}", actor->GetFormID(), actor->IsDead(false) ? "d" : ""), actor);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			if (trace.rows.size() > 200000) {
				trace.active = false;
			}
		}

		// fuzz <rounds> [seed]: feeds the session's packet handler, on this game thread, messages of every
		// server-to-client type: well-formed ones whose form IDs are real nearby references of every kind
		// (so a death lands on a door, a loot change on an activator, an explosion with a weapon as its
		// base) mixed with made-up IDs, and plain random bytes. The game must shrug all of it off. Run
		// with a crash logger attached; the counters in `net status` show what the handlers did with it.
		std::string Fuzz(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const int rounds = args.empty() ? 10 : std::stoi(std::string{ args[0] });
			std::mt19937 rng{ args.size() > 1 ? static_cast<std::uint32_t>(std::stoul(std::string{ args[1] })) : std::random_device{}() };
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell) {
				return "error: not in game";
			}
			// Real IDs of everything around: references of every type, their bases, and the odd ones.
			std::vector<std::uint32_t> refs{ 0, 0x14, 0xFF000001, 0xFFFFFFFF, 0x00000007, 0x0001D162 };
			std::vector<std::uint32_t> bases{ 0, 0x14, 0x0004A9C1, 0x000EEBED, 0x00004822, 0x0000003C };
			RE::TES::GetSingleton()->ForEachReferenceInRange(player->data.location, 4000.0f, [&](RE::TESObjectREFR* a_ref) {
				if (a_ref && refs.size() < 400) {
					refs.push_back(a_ref->GetFormID());
					if (const auto base = a_ref->GetObjectReference()) {
						bases.push_back(base->GetFormID());
					}
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			auto pick = [&](const std::vector<std::uint32_t>& a_from) { return a_from[rng() % a_from.size()]; };
			auto u32 = [&] { return static_cast<std::uint32_t>(rng()); };
			using namespace Protocol;
			using MT = MessageType;
			std::size_t sent = 0;
			auto inject = [&](std::vector<std::uint8_t> a_packet) { Session::InjectPacket(a_packet); ++sent; };
			for (int round = 0; round < rounds; ++round) {
				inject(Encode(ActorDeath{ pick(refs), 2, (rng() & 1) != 0 }, MT::kActorDied));
				inject(Encode(ActorHealth{ pick(refs), static_cast<float>(rng() % 200) / 100.0f - 0.5f }, MT::kActorHealth));
				inject(Encode(IndexedContainerChange{ u32() % 1000, 2, ContainerChange{ pick(refs), pick(bases), static_cast<std::int32_t>(rng() % 7) - 3 } }));
				inject(Encode(RefPickedUp{ pick(refs), 2 }, MT::kRefPickedUp));
				inject(Encode(RefPickedUp{ pick(refs), 2, true, cell->IsInterior() ? cell->GetFormID() : 0u, cell->IsInterior() ? 0u : (cell->worldSpace ? cell->worldSpace->GetFormID() : 0x3Cu),
							   { player->data.location.x + static_cast<float>(rng() % 6000) - 3000.0f, player->data.location.y, player->data.location.z } },
					MT::kRefPickedUp));
				inject(Encode(RefState{ pick(refs), static_cast<std::uint8_t>(rng() % 3), static_cast<std::uint8_t>(rng() % 3) }, MT::kRefStateChanged));
				inject(Encode(Activation{ 2, pick(refs) }, MT::kActivation));
				inject(Encode(Explosion{ 2, pick(bases), player->data.location.x + static_cast<float>(rng() % 600) - 300.0f, player->data.location.y + static_cast<float>(rng() % 600) - 300.0f, player->data.location.z,
							   cell->IsInterior() ? cell->GetFormID() : 0u, cell->IsInterior() ? 0u : (cell->worldSpace ? cell->worldSpace->GetFormID() : 0u) },
					MT::kExplosion));
				inject(Encode(QuestStage{ pick(bases), static_cast<std::uint16_t>(rng() % 300) }, MT::kQuestStage));
				{
					Protocol::Equipment equipment{ 2, {} };
					for (int i = 0; i < static_cast<int>(rng() % 6); ++i) {
						equipment.items.push_back(pick(bases));
					}
					inject(Encode(equipment, MT::kPlayerEquipment));
				}
				inject(Encode(std::vector<ActorOwner>{ { pick(refs), static_cast<std::uint32_t>(rng() % 3) }, { pick(refs), 2 } }));
				// Random bytes under every server-to-client type. The session's
				// own bookkeeping messages are left out: a random "player left" or "joined" would drop a real
				// friend from the list or add a phantom for the rest of the session, which is noise, not a find.
				for (std::uint16_t type = 101; type <= 133; ++type) {
					const auto t = static_cast<MT>(type);
					if (t == MT::kWelcome || t == MT::kPlayerJoined || t == MT::kPlayerLeft || t == MT::kReject) {
						continue;
					}
					Protocol::Writer packet{ t };
					for (auto left = rng() % 48; left > 0; --left) {
						packet.U8(static_cast<std::uint8_t>(rng()));
					}
					inject(packet.Data());
				}
			}
			return std::format("fuzz: {} packets over {} rounds with {} refs and {} bases; still here", sent, rounds, refs.size(), bases.size());
		}

		// refs <typeNumber> [radius] [text]: nearby references of a form type (27 = activator, 32 = door), with the
		// base name, for finding a real button or lever to test with (console-spawned refs are never shared). Disabled
		// and deleted ones are left out: a plan that places and disables one a round would otherwise fill the 40.
		std::string Refs(std::string_view a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell) {
				return "error: not in game";
			}
			const auto args = SplitArgs(a_args);
			int        type = -1;
			if (args.empty() || std::from_chars(args[0].data(), args[0].data() + args[0].size(), type).ec != std::errc{}) {
				return "error: usage: refs <typeNumber> [radius] [text]";
			}
			const float radius = args.size() > 1 ? ParseFloat(args[1]).value_or(3000.0f) : 3000.0f;
			std::string text;
			for (std::size_t i = 2; i < args.size(); ++i) {
				text += (i > 2 ? " " : "") + std::string{ args[i] };
			}
			std::string out;
			int         count = 0;
			// TES-level: the loaded area including persistent refs (doors, buttons), not just the cell array.
			RE::TES::GetSingleton()->ForEachReferenceInRange(player->data.location, radius, [&](RE::TESObjectREFR* a_ref) {
				const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
				if (!base || static_cast<int>(base->GetFormType()) != type || count >= 40 || a_ref->IsDisabled() || a_ref->IsDeleted()) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				const std::string_view editorId = base->GetFormEditorID();
				const std::string_view fullName = RE::TESFullName::GetFullName(*base);
				if (text.empty() || editorId.find(text) != std::string_view::npos || fullName.find(text) != std::string_view::npos) {
					const auto& pos = a_ref->data.location;
					out += std::format("{}{:08X} base={:08X} '{}' {} at {:.0f} {:.0f} {:.0f}", count ? "; " : "", a_ref->GetFormID(), base->GetFormID(), fullName, editorId, pos.x, pos.y, pos.z);
					++count;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return count ? out : "none";
		}

		// containers [radius]: lists nearby container references.
		std::string Containers(std::string_view a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell) {
				return "error: not in game";
			}
			const float radius = ParseFloat(a_args).value_or(2000.0f);
			std::string out;
			int         count = 0;
			cell->ForEachReferenceInRange(player->data.location, radius, [&](RE::TESObjectREFR* a_ref) {
				const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
				if (base && base->Is(RE::ENUM_FORM_ID::kCONT) && count < 30) {
					out += std::format("{}{:08X} '{}'", count ? "; " : "", a_ref->GetFormID(), RE::TESFullName::GetFullName(*base));
					++count;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return count ? out : "none";
		}

		// doors [radius]: lists nearby doors with open state (1 open .. 4 closing) and lock (L locked, U unlocked, - none).
		std::string Doors(std::string_view a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell) {
				return "error: not in game";
			}
			const float radius = ParseFloat(a_args).value_or(2000.0f);
			std::string out;
			int         count = 0;
			cell->ForEachReferenceInRange(player->data.location, radius, [&](RE::TESObjectREFR* a_ref) {
				const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
				if (base && base->Is(RE::ENUM_FORM_ID::kDOOR) && a_ref->Get3D() && count < 30) {
					const auto lock = a_ref->GetLock();
					const char lockChar = !lock ? '-' : (lock->flags & std::to_underlying(RE::REFR_LOCK::Flags::kLocked)) ? 'L' : 'U';
					out += std::format("{}{:08X} '{}' open={} lock={}", count ? "; " : "", a_ref->GetFormID(), RE::TESFullName::GetFullName(*base),
						std::to_underlying(RE::BGSOpenCloseForm::GetOpenState(a_ref)), lockChar);
					++count;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return count ? out : "none";
		}

		// findgear <text>: weapons and armor whose name contains text.
		std::string FindGear(std::string_view a_args)
		{
			if (a_args.empty()) {
				return "error: usage: findgear <text>";
			}
			const auto lower = [](std::string_view a_str) {
				std::string out{ a_str };
				std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				return out;
			};
			const auto  needle = lower(a_args);
			std::string result;
			int         count = 0;
			const auto  scan = [&](auto& a_forms) {
				for (const auto form : a_forms) {
					if (!form) {
						continue;
					}
					const auto name = RE::TESFullName::GetFullName(*form);
					if (count < 15 && !name.empty() && lower(name).find(needle) != std::string::npos) {
						result += std::format("{}{:08X} '{}'", count++ ? "; " : "", form->GetFormID(), name);
					}
				}
			};
			const auto data = RE::TESDataHandler::GetSingleton();
			scan(data->GetFormArray<RE::TESObjectWEAP>());
			scan(data->GetFormArray<RE::TESObjectARMO>());
			return count ? result : "none";
		}

		// equipped [refHex]: armor and weapons an actor (default: the player) has equipped.
		std::string Equipped(std::string_view a_args)
		{
			RE::Actor* actor = RE::PlayerCharacter::GetSingleton();
			if (!a_args.empty()) {
				const auto id = ParseHex(a_args);
				actor = id ? SaveGuard::LookUp<RE::Actor>(*id) : nullptr;
			}
			if (!actor) {
				return "error: no such actor";
			}
			// The weapon state's own value too (RE::WEAPON_STATE: 4 wants to sheathe, 5 sheathing), which drawn= reads as away.
			std::string out = std::format("drawn={} weaponState={}", WeaponOut(*actor), std::to_underlying(static_cast<const RE::ActorState&>(*actor).weaponState) & 0x7);
			for (const auto id : Equipment::Read(actor)) {
				const auto form = RE::TESForm::GetFormByID(id);
				out += std::format(" {:08X} '{}'", id, form ? RE::TESFullName::GetFullName(*form) : ""sv);
			}
			// The mods on the copies worn (what the gear report sends, and what a stand-in's copy was built with).
			for (const auto& item : Equipment::ReadMods(actor)) {
				out += std::format(" mods[{:08X}]=", item.item);
				for (const auto& mod : item.mods) {
					out += std::format("{:08X},", mod.mod);
				}
			}
			// The effects on the armor worn (a friend's stand-in's are 0, StandInGear::LeaveOffEffects).
			out += " effects=" + Equipment::WornEffects(actor);
			// The engine's own list (a throwable shows up here and not above on an NPC), and its 3D; what hangs in its hands.
			return out + " held:" + Equipment::DescribeHeld(actor) + " hands:" + Equipment::DescribeHands(actor);
		}

		// biped [refHex]: which worn piece and addon hold each armor slot of an actor's body (default: the player), with a model
		// or not, and the slots more than one piece wants. The same on a friend's stand-in as on the friend.
		std::string Biped(std::string_view a_args)
		{
			RE::Actor* actor = RE::PlayerCharacter::GetSingleton();
			if (!a_args.empty()) {
				const auto id = ParseHex(a_args);
				actor = id ? SaveGuard::LookUp<RE::Actor>(*id) : nullptr;
			}
			return actor ? Equipment::DescribeBiped(actor) : "error: no such actor";
		}

		// inventory [refHex]: what an actor (default: the player) carries and wears, read only: stack and item counts, a
		// checksum of every stack, the Pip-Boy (and whether it is worn), the caps, and the equipped armor and weapons.
		// Taken before and after a friend joins, the two must match.
		std::string Inventory(std::string_view a_args)
		{
			RE::Actor* actor = RE::PlayerCharacter::GetSingleton();
			if (!a_args.empty()) {
				const auto id = ParseHex(a_args);
				actor = id ? SaveGuard::LookUp<RE::Actor>(*id) : nullptr;
			}
			if (!actor) {
				return "error: no such actor";
			}
			return Equipment::DescribeInventory(actor);
		}

		// contents <refHex>: every stack a container, a corpse or any reference holds ("<form> x<count>"), or "no inventory" when
		// the engine has made none for it yet (a container never loaded in this game). Read only.
		std::string Contents(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			if (!ref) {
				return "error: usage: contents <refHex>";
			}
			const auto list = ref->inventoryList;
			if (!list) {
				return std::format("{:08X}: no inventory", ref->GetFormID());
			}
			std::string out = std::format("{:08X}:", ref->GetFormID());
			std::size_t stacks = 0;
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				if (entry.object && stacks++ < 60) {
					out += std::format(" {:08X}x{}", entry.object->GetFormID(), entry.GetCount());
				}
			}
			return stacks ? out + std::format(" ({} stacks)", stacks) : out + " empty";
		}
		// drops [loseplaced]: what lies in the session to be taken, our copies of it and our world's record (Drops).
		// loseplaced: our next drop's kPlaced isn't sent (as one lost with the link; then `net drop`).
		std::string DropsList(std::string_view a_args)
		{
			if (a_args == "loseplaced") {
				Drops::DevLoseNextPlaced();
				return "ok";
			}
			return Drops::List();
		}

		// traps [refHex]: the world traps around our player we watch, and what the session holds of them (Traps); with a
		// reference, what it was taken for and the scripts bound to it now.
		// deathdrops [<refHex>]: alone, the counters (as in `net status`); with an actor, its dropped-item list: each entry's base,
		// whether it lies in the world, how far from the body and whether the session puts it back (DeathDropRules.h).
		std::string DeathDropsCommand(std::string_view a_args)
		{
			if (SplitArgs(a_args).empty()) {
				return DeathDrops::Describe();
			}
			const auto id = ParseHex(a_args);
			return id ? DeathDrops::DescribeBody(*id) : "error: usage: deathdrops [<refHex>]";
		}

		std::string TrapsList(std::string_view a_args)
		{
			if (a_args == "probe on" || a_args == "probe off") {
				return Traps::Probe(a_args == "probe on");
			}
			if (!a_args.empty()) {
				const auto id = ParseHex(a_args);
				return id ? Traps::Why(*id) : "error: usage: traps [refHex]";
			}
			return Traps::List() + " | " + Traps::Describe();
		}

		// dropitem <baseHex> [count]: our player drops that item, as from the Pip-Boy (the console's drop, which the
		// engine runs with no menu open, so Drops is told to take the next item lost as dropped).
		std::string DropItem(std::string_view a_args)
		{
			const auto space = a_args.find(' ');
			const auto base = ParseHex(a_args.substr(0, space));
			const auto count = space == std::string_view::npos ? std::optional<float>{ 1.0f } : ParseFloat(a_args.substr(space + 1));
			if (!base || !count || *count < 1.0f || !RE::TESForm::GetFormByID(*base)) {
				return "error: usage: dropitem <baseHex> [count]";
			}
			Drops::DevDropNext();
			ConsoleQueue::Run(std::format("player.drop {:08X} {}", *base, static_cast<int>(*count)));
			return "ok";
		}

		// itemmods <baseHex>: every stack of that item our player carries, with its mods (to compare a given item with the
		// giver's).
		std::string ItemModsCommand(std::string_view a_args)
		{
			const auto base = ParseHex(a_args);
			return base ? Drops::ItemMods(*base) : "error: usage: itemmods <baseHex>";
		}

		// equipstack <baseHex> <n>: our player equips its n-th stack (from 1) of that item through the engine's equip manager,
		// as the Pip-Boy equips one copy of several: each differently modded copy of a gun is a stack of its own, and the
		// console's equipitem takes any of them (the rig's gun swap of a stand-in, steps.sh _gear_swap). Answers what
		// `equipped` answers after it.
		std::string EquipStack(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto base = args.size() == 2 ? ParseHex(args[0]) : std::nullopt;
			// A whole number from 1, digits only: no sign, fraction, exponent, nan or inf; a stack count is never near the cap.
			constexpr std::uint32_t MAX_STACK = 10000;
			std::uint32_t           nth = 0;
			if (args.size() == 2) {
				const auto [ptr, ec] = std::from_chars(args[1].data(), args[1].data() + args[1].size(), nth);
				if (ec != std::errc{} || ptr != args[1].data() + args[1].size()) {
					nth = 0;
				}
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto list = player ? player->inventoryList : nullptr;
			if (!base || nth < 1 || nth > MAX_STACK || !list) {
				return "error: usage: equipstack <baseHex> <n from 1>";
			}
			const auto                              want = nth - 1;
			RE::TESBoundObject*                     object = nullptr;
			RE::BSTSmartPointer<RE::TBO_InstanceData> data;
			std::uint32_t                           stacks = 0;
			{
				RE::BSAutoReadLock l{ list->rwLock };
				for (auto& item : list->data) {
					if (!item.object || item.object->GetFormID() != *base) {
						continue;
					}
					object = item.object;
					for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++stacks) {
						if (stacks == want) {
							if (const auto extra = stack->extra ? stack->extra->GetByType<RE::ExtraInstanceData>() : nullptr) {
								data = extra->data;
							}
						}
					}
					break;
				}
			}
			const auto manager = RE::ActorEquipManager::GetSingleton();
			if (!object || want >= stacks || !manager) {
				return std::format("error: {} stack(s) of {:08X}, no stack {}", stacks, *base, want + 1);
			}
			const auto              weapon = object->As<RE::TESObjectWEAP>();
			const RE::BGSEquipSlot* slot = weapon ? (weapon->weaponData.equipSlot ? weapon->weaponData.equipSlot : weapon->equipSlot) : nullptr;
			const RE::BGSObjectInstance instance{ object, data.get() };
			const bool accepted = manager->EquipObject(player, instance, want, 1, slot, false, false, false, true, false);
			return std::format("accepted={} stack={}/{} ", accepted, want + 1, stacks) + Equipped({});
		}

		// activate <refHex>: our player activates the reference, as pressing E on it (its script's block, if any, holds).
		std::string ActivateCommand(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!ref || !player) {
				return "error: usage: activate <refHex>";
			}
			const bool done = ref->ActivateRef(player, nullptr, 1, false, false, false);
			return std::format("activated={}", done);
		}

		// activatetext <refHex>: the prompt the game would show over the reference, as its base's GetActivateText
		// (TESBoundObject's slot 0x60) writes it, hooks and all. A hostile copy reads its name alone (Puppets).
		std::string ActivateTextCommand(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			const auto base = ref ? ref->GetObjectReference() : nullptr;
			if (!base) {
				return "error: usage: activatetext <refHex>";
			}
			RE::BSString text;
			const bool shown = base->GetActivateText(ref, text);
			return std::format("shown={} text='{}'", shown, text.c_str() ? text.c_str() : "");
		}

		// handthrowable on|off|model: shows the grenade in the hand of a stand-in replaying a friend's throw, from its
		// wind-up to its release, by drawing the engine's own culled WeaponLeft (HandThrowable.h, docs/GRENADE-IN-HAND.md).
		// Each start follows bGrenadeInHand (on by default); off takes every one out at once. model also hangs the model
		// database's own node on a hand the engine gave no WeaponLeft (an experiment: the rig never showed one).
		std::string HandThrowableCommand(std::string_view a_args)
		{
			if (a_args != "on" && a_args != "off" && a_args != "model") {
				return "error: usage: handthrowable on|off|model";
			}
			WeaponFire::SetHandThrowables(a_args != "off", a_args == "model");
			return std::format("handthrowable={}", !WeaponFire::HandThrowables() ? "off" : WeaponFire::HandModelFallback() ? "model" : "on");
		}

		// trails on|off|status | trails tracer always|engine: a friend's stand-in's plain bullet or beam is launched inert so we see it
		// fly (AttackKind::ShotReplay, InertShot::Swaps); off holds it as before. Follows bFriendShotTrails (on by default) at each
		// start. `tracer always` sets the launch data's tracer flag on those launches, so every one is a tracer (the engine makes every
		// tracerFrequency-th of an actor's one, InertShot::PROJECTILE_TRACER; an experiment, off at every start).
		// `trails mode graph|refused|always`: who launches the trail (InertShot::Mode). graph: the stand-in's firing animation alone
		// (the default at every start); refused: we launch it for a replay the graph refused (automatic fire's later rounds);
		// always: we launch every one and the graph's own fire is held. Not yet seen on the rig: an experiment.
		std::string TrailsCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() == 2 && args[0] == "tracer" && (args[1] == "always" || args[1] == "engine")) {
				InertShots::SetForceTracer(args[1] == "always");
			} else if (args.size() == 2 && args[0] == "mode" && (args[1] == "graph" || args[1] == "refused" || args[1] == "always")) {
				InertShots::SetDirectMode(args[1] == "graph" ? InertShot::Mode::kGraph : args[1] == "refused" ? InertShot::Mode::kRefused : InertShot::Mode::kAlways);
			} else if (args.size() == 1 && (args[0] == "on" || args[0] == "off")) {
				WeaponFire::SetShotTrails(args[0] == "on");
			} else if (!(args.size() == 1 && args[0] == "status")) {
				return "error: usage: trails on|off|status | trails tracer always|engine | trails mode graph|refused|always";
			}
			const auto mode = InertShots::DirectMode();
			return std::format("trails={} inertHook={} tracer={} mode={}", WeaponFire::ShotTrails() ? "on" : "off", InertShots::Installed() ? "on" : "off", InertShots::ForceTracer() ? "always" : "engine",
				mode == InertShot::Mode::kGraph ? "graph" : mode == InertShot::Mode::kRefused ? "refused" : "always");
		}

		// launchlog [n]: the next n (default 20, at most 200) launches of anyone's projectile written to the log in full: every field of the
		// launch data, what the inert hook did, the projectile made and its first frames (InertShots::LogLaunches). `launchlog 0` stops it.
		// Read-only.
		std::string LaunchLogCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			int        n = 20;
			if (args.size() == 1) {
				int parsed = 0;
				if (std::from_chars(args[0].data(), args[0].data() + args[0].size(), parsed).ec != std::errc{} || parsed < 0) {
					return "error: usage: launchlog [n]";
				}
				n = std::min(parsed, 200);
			} else if (!args.empty()) {
				return "error: usage: launchlog [n]";
			}
			InertShots::LogLaunches(n);
			return std::format("launchlog={} inertHook={}", InertShots::LaunchesToLog(), InertShots::Installed() ? "on" : "off");
		}

		// refresh3d <refHex>: a probe for the throwable's 3D, the fallback if AttachWeapon leaves the biped's
		// grenade slot empty: the engine's own 3D refresh of a reference (what it rebuilds on a stand-in is
		// not known, so it is run by hand on the rig, with `equipped` before and after). Dev only.
		std::string Refresh3D(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			if (!ref || !ref->Get3D()) {
				return "error: usage: refresh3d <refHex> (a loaded reference)";
			}
			ref->UpdateReference3D();
			return "ok";
		}

		// combat <refHex>: whether an actor is in combat and whom it targets.
		std::string Combat(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto id = args.empty() ? std::nullopt : ParseHex(args[0]);
			const auto actor = id ? SaveGuard::LookUp<RE::Actor>(*id) : nullptr;
			if (!actor) {
				return "error: usage: combat <actorHex> [otherHex]";
			}
			if (args.size() > 1) {
				const auto otherId = ParseHex(args[1]);
				const auto other = otherId ? SaveGuard::LookUp<RE::Actor>(*otherId) : nullptr;
				return other ? NpcSync::DescribePair(actor, other) : "error: no such other actor";
			}
			const auto target = actor->currentCombatTarget.get();
			return std::format("inCombat={} target={:08X} dead={} hp={:.0f}", actor->IsInCombat(), target ? target->GetFormID() : 0, actor->IsDead(false),
				RE::ActorValue::GetSingleton()->health ? static_cast<RE::ActorValueOwner*>(actor)->GetActorValue(*RE::ActorValue::GetSingleton()->health) : -1.0f);
		}

		// What the enemies command reads of one actor (src/game/EnemyList.h).
		EnemyList::Seen SeeActor(RE::PlayerCharacter* a_player, RE::Actor* a_actor)
		{
			EnemyList::Seen seen;
			seen.id = a_actor->GetFormID();
			const auto base = a_actor->GetObjectReference();
			seen.base = base ? base->GetFormID() : 0;
			seen.name = base ? std::string{ RE::TESFullName::GetFullName(*base) } : std::string{};
			const auto& at = a_actor->data.location;
			const auto& me = a_player->data.location;
			seen.x = at.x;
			seen.y = at.y;
			seen.z = at.z;
			seen.distance = std::sqrt((at.x - me.x) * (at.x - me.x) + (at.y - me.y) * (at.y - me.y) + (at.z - me.z) * (at.z - me.z));
			seen.dead = a_actor->IsDead(false);
			seen.standIn = Puppets::IsPuppet(a_actor) || RemotePlayers::PlayerIdFor(seen.id) != 0;
			seen.companion = NpcSync::IsOurCompanion(a_actor);  // in the current companion faction here (a friend's may be only in theirs)
			seen.owner = NpcSync::Owner(seen.id);
			seen.runsHere = EnemyList::RunsHere(seen.owner, NpcSync::LocalPlayer());
			if (seen.dead || seen.standIn) {
				return seen;
			}
			seen.hostile = a_actor->GetHostileToActor(a_player);
			seen.inCombat = a_actor->IsInCombat();
			const auto target = a_actor->currentCombatTarget.get();
			seen.target = target ? target->GetFormID() : 0;
			seen.targetPlayer = seen.target == Protocol::PLAYER_REF_ID ? NpcSync::LocalPlayer() : RemotePlayers::PlayerIdFor(seen.target);
			if (a_actor->Get3D()) {
				bool picked = false;
				seen.lineOfSight = a_player->HasLOSToTarget(a_actor, &picked);
			}
			return seen;
		}

		// The loaded actors within a_radius of a point, in every loaded cell: outdoors an enemy across the cell
		// border counts too.
		std::vector<EnemyList::Seen> SeeActors(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_center, float a_radius)
		{
			std::vector<EnemyList::Seen> out;
			RE::TES::GetSingleton()->ForEachReferenceInRange(a_center, a_radius, [&](RE::TESObjectREFR* a_ref) {
				const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
				if (actor && !actor->IsPlayerRef() && !actor->IsDisabled() && out.size() < 200) {
					out.push_back(SeeActor(a_player, actor));
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return out;
		}

		// enemies [radius] | enemies like <baseHex|any> <x> <y> [within]: the actors near the player hostile to it, or
		// fighting a player, nearest first, with whether the player can see them (los), what they fight as a session
		// player number (targetPlayer) and who runs them (owner, here). `like` finds this game's actor for one another
		// game listed, by base and place: an actor made at runtime (made=true) has another form ID in each game.
		std::string Enemies(std::string_view a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell) {
				return "error: not in game";
			}
			const auto args = SplitArgs(a_args);
			if (!args.empty() && args[0] == "like") {
				const auto base = args.size() > 1 ? (args[1] == "any" ? std::optional<std::uint32_t>{ 0 } : ParseHex(args[1])) : std::nullopt;
				const auto x = args.size() > 2 ? ParseFloat(args[2]) : std::nullopt;
				const auto y = args.size() > 3 ? ParseFloat(args[3]) : std::nullopt;
				const float within = args.size() > 4 ? ParseFloat(args[4]).value_or(EnemyList::LIKE_WITHIN) : EnemyList::LIKE_WITHIN;
				if (!base || !x || !y || !(within > 0.0f && within <= 10000.0f)) {
					return "error: usage: enemies like <baseHex|any> <x> <y> [within]";
				}
				const RE::NiPoint3 spot{ *x, *y, player->data.location.z };
				// The search reaches as far up and down as across: the spot's height is the player's, not the actor's.
				const auto found = EnemyList::Like(SeeActors(player, spot, within * 2.0f), *base, *x, *y, within);
				return found ? EnemyList::Describe(*found) : "none";
			}
			const float radius = args.empty() ? 3000.0f : ParseFloat(args[0]).value_or(-1.0f);
			if (!(radius > 0.0f && radius <= 20000.0f)) {
				return "error: usage: enemies [radius] | enemies like <baseHex|any> <x> <y> [within]";
			}
			return EnemyList::List(SeeActors(player, player->data.location, radius));
		}

		// quests [text | edid:text | running:N | started]: story/faction/side quests with a stage set (or
		// whose name contains text); every quest whose editor ID contains text (internal ones too, with
		// the editor ID shown and whether a session shares it: QuestSync::Kind); running quests of type N;
		// quests the player has started (an objective shown in the Pip-Boy). started=yes/no says which
		// ones count.
		std::string Quests(std::string_view a_args)
		{
			std::string out;
			int         count = 0;
			std::optional<int> runningType;
			if (a_args.starts_with("running:")) {
				int type = 0;
				std::from_chars(a_args.data() + 8, a_args.data() + a_args.size(), type);
				runningType = type;
			}
			const bool startedOnly = a_args == "started";
			std::string_view edid;
			if (a_args.starts_with("edid:")) {
				edid = a_args.substr(5);
			}
			for (const auto quest : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESQuest>()) {
				if (!quest || count >= 25) {
					continue;
				}
				const std::string_view name = quest->GetFullName() ? quest->GetFullName() : "";
				const bool started = QuestSync::PlayerStarted(quest);
				if (!edid.empty()) {
					const std::string_view id = quest->formEditorID.c_str() ? quest->formEditorID.c_str() : "";
					if (id.find(edid) == std::string_view::npos) {
						continue;
					}
					out += std::format("{}{:08X} {} '{}' type={} stage={} running={} shared={}", count++ ? "; " : "", quest->GetFormID(), id, name, quest->data.questType,
						quest->currentStage, (quest->data.flags & 1) != 0, QuestSync::Kind(quest));
					continue;
				}
				if (runningType) {
					if (quest->data.questType != *runningType || !(quest->data.flags & 1)) {
						continue;
					}
				} else if (startedOnly) {
					if (!started) {
						continue;
					}
				} else if (quest->data.questType <= 0 || quest->data.questType == 6 ||
						   (a_args.empty() ? quest->currentStage == 0 : name.find(a_args) == std::string_view::npos)) {
					continue;
				}
				out += std::format("{}{:08X} '{}' type={} stage={} flags={:04X} started={}", count++ ? "; " : "", quest->GetFormID(), name, quest->data.questType,
					quest->currentStage, quest->data.flags, started ? "yes" : "no");
			}
			return count ? out : "none";
		}

		// objectives <questHex>: the quest's stage and objectives (index, state 0 = not shown yet).
		std::string Objectives(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			const auto quest = id ? RE::TESForm::GetFormByID<RE::TESQuest>(*id) : nullptr;
			if (!quest) {
				return "error: usage: objectives <questHex>";
			}
			std::string out = std::format("stage={} flags={:04X}", quest->currentStage, quest->data.flags);
			for (const auto objective : quest->objectives) {
				if (objective) {
					out += std::format("; {} state={} '{}'", objective->index, static_cast<int>(objective->state), objective->displayText.c_str());
				}
			}
			return out;
		}

		// stages <questHex>: the quest's stages done in this game, whether a session shares it, and the
		// ones from friends still waiting to be set here (read only).
		std::string Stages(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			const auto quest = id ? RE::TESForm::GetFormByID<RE::TESQuest>(*id) : nullptr;
			if (!quest) {
				return "error: usage: stages <questHex>";
			}
			const auto list = [](const std::vector<std::uint16_t>& a_stages) {
				std::string out;
				for (const auto stage : a_stages) {
					out += std::format("{}{}", out.empty() ? "" : ",", stage);
				}
				return out.empty() ? std::string("none") : out;
			};
			const auto done = QuestStageLayout::Done(quest);
			const auto drive = QuestSync::DriveText(quest);  // a companion's quest: how its owner's stages would be set here now
			return std::format("stage={} flags={:04X} type={} shared={} stages={} done({})={} waiting={}", quest->currentStage, quest->data.flags, quest->data.questType,
				QuestSync::Kind(quest), QuestStageLayout::Count(quest), done.size(), list(done), list(QuestSync::Waiting(quest->GetFormID()))) +
			       (drive.empty() ? std::string{} : " " + drive);
		}

		// questlog <questHex>: what our player's journal holds of the quest: its log entries as stage:entry, newest first,
		// the entry the Pip-Boy describes the quest by, and how many entries the journal holds in all (read only).
		std::string QuestLog(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			const auto quest = id ? RE::TESForm::GetFormByID<RE::TESQuest>(*id) : nullptr;
			if (!quest) {
				return "error: usage: questlog <questHex>";
			}
			return QuestStageLayout::JournalText(quest);
		}

		// global <globalHex>: a global variable's value (read only).
		std::string Global(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			const auto global = id ? RE::TESForm::GetFormByID<RE::TESGlobal>(*id) : nullptr;
			if (!global) {
				return "error: usage: global <globalHex>";
			}
			return std::format("{:08X} {}", *id, global->GetValue());
		}

		// aliases <questHex>: the quest's aliases, how each is filled (its definition as this game holds it) and what fills
		// it here, and how forced aliases read (RadiantSync); read only.
		std::string Aliases(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			const auto quest = id ? RE::TESForm::GetFormByID<RE::TESQuest>(*id) : nullptr;
			if (!quest) {
				return "error: usage: aliases <questHex>";
			}
			return RadiantSync::DumpAliases(quest);
		}

		// aliasforce <questHex> <alias> <refHex>: puts that reference in a running quest's alias, as its own script would.
		std::string AliasForceCommand(std::string_view a_args)
		{
			const auto    args = SplitArgs(a_args);
			const auto    id = args.size() == 3 ? ParseHex(args[0]) : std::nullopt;
			const auto    ref = args.size() == 3 ? ParseHex(args[2]) : std::nullopt;
			const auto    quest = id ? RE::TESForm::GetFormByID<RE::TESQuest>(*id) : nullptr;
			std::uint32_t alias = 0;
			if (!quest || !ref || std::from_chars(args[1].data(), args[1].data() + args[1].size(), alias).ec != std::errc{}) {
				return "error: usage: aliasforce <questHex> <alias> <refHex>";
			}
			return RadiantSync::ForceAliasRefNow(quest, alias, *ref) ? "ok" : "error: not made (the quest doesn't run, or has no such alias)";
		}

		// radiantstart <questHex> <refHex|-> [locationHex|-] [alias=formHex ...]: starts a radiant quest as the story manager's event
		// would, for the rig (the console's startquest can't fill these): its aliases filled from the event forced to that reference
		// (the settlement's workshop, the quest giver) and that location (`-` with a reference: the reference's own location), and
		// any alias named as alias=formHex (the alias ID as `aliases` prints it, the form's hex) forced to that form; all put back
		// once it has started. Then it is this game's own run, shared with friends like any (RadiantSync).
		std::string RadiantStart(std::string_view a_args)
		{
			const auto usage = "error: usage: radiantstart <questHex> <refHex|-> [locationHex|-] [alias=formHex ...] (the alias=form pairs may come anywhere)";
			const auto orNone = [](std::string_view a_text) { return a_text == "-" ? std::optional<std::uint32_t>{ 0 } : ParseHex(a_text); };
			std::vector<std::string_view>                        positional;
			std::vector<std::pair<std::uint32_t, std::uint32_t>> aliases;
			for (const auto arg : SplitArgs(a_args)) {
				const auto eq = arg.find('=');
				if (eq == std::string_view::npos) {
					positional.push_back(arg);
					continue;
				}
				std::uint32_t id = 0;
				const auto    text = arg.substr(0, eq);
				const auto    form = ParseHex(arg.substr(eq + 1));
				if (std::from_chars(text.data(), text.data() + text.size(), id).ec != std::errc{} || !form) {
					return usage;
				}
				aliases.emplace_back(id, *form);
			}
			const auto quest = positional.empty() ? std::nullopt : ParseHex(positional[0]);
			const auto ref = positional.size() > 1 ? orNone(positional[1]) : std::optional<std::uint32_t>{ 0 };
			auto       loc = positional.size() > 2 ? orNone(positional[2]) : std::optional<std::uint32_t>{ 0 };
			if (!quest || !ref || !loc || positional.size() > 3) {
				return usage;
			}
			// No location named with a reference: the reference's own, as the story manager's event gives a settlement attack
			// its workbench's (the rig starts an add-on's attack so: `radiantstart <quest> <bench> - 1=<bench>`).
			if (*loc == 0 && *ref != 0) {
				const auto at = SaveGuard::LookUp<RE::TESObjectREFR>(*ref);
				const auto location = at ? at->GetCurrentLocation() : nullptr;
				loc = location ? location->GetFormID() : 0;
			}
			return RadiantSync::StartWithEvent(RE::TESForm::GetFormByID<RE::TESQuest>(*quest), *ref, *loc, aliases);
		}

		// storyevent <keywordHex> <refHex> [value1] [value2]: Keyword.SendStoryEvent with that reference's location, for the rig: the
		// story manager starts the quest an add-on starts so, its aliases and its script's OnStoryScript as in play (a Nuka-World raid: its
		// keyword, the settlement's workbench, the gang). Whether a quest started shows in the quest.
		std::string StoryEvent(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto id = args.size() >= 2 && args.size() <= 4 ? ParseHex(args[0]) : std::nullopt;
			const auto keyword = id ? RE::TESForm::GetFormByID<RE::BGSKeyword>(*id) : nullptr;
			const auto ref = keyword ? LookupRef(args[1]) : nullptr;
			const auto whole = [](std::string_view a_text, std::int32_t& a_out) {
				const auto [end, error] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), a_out);
				return error == std::errc{} && end == a_text.data() + a_text.size();
			};
			std::int32_t value1 = 0;
			std::int32_t value2 = 0;
			if (!ref || (args.size() > 2 && !whole(args[2], value1)) || (args.size() > 3 && !whole(args[3], value2))) {
				return "error: usage: storyevent <keywordHex> <refHex> [value1] [value2]";
			}
			const auto location = ref->GetCurrentLocation();
			if (!location) {
				return "error: that reference is in no location";
			}
			const auto self = Papyrus::BoundObject(keyword, "Keyword", true);
			const auto where = Papyrus::BoundObject(location, "Location", true);
			const bool sent = self && where && Papyrus::CallOn(self, "SendStoryEvent", [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
				a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 5 };
				a_out[0] = where;
				a_out[3] = value1;
				a_out[4] = value2;
			});
			return sent ? std::format("sent: {:08X} at location {:08X}, values {} {}", keyword->GetFormID(), location->GetFormID(), value1, value2) : "error: could not send (no script object)";
		}

		// queststart <questHex>: starts a quest through the engine's own start (QuestStart), for the rig: the console's
		// `startquest` does nothing for a quest the story manager starts from an event (a change-location quest such as
		// FFGoodneighbor08 or DLC01Lair_ChangeLocation, a radiant job). Its aliases fill as their definitions say, with no event:
		// a quest with an alias filled from the event needs `radiantstart` instead.
		std::string QuestStartCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto id = args.size() == 1 ? ParseHex(args[0]) : std::nullopt;
			const auto quest = id ? RE::TESForm::GetFormByID<RE::TESQuest>(*id) : nullptr;
			if (!quest) {
				return "error: usage: queststart <questHex>";
			}
			const auto result = QuestStart::Start(quest);
			REX::INFO("DevCommands: queststart {:08X}: {}", quest->GetFormID(), result.started ? "started" : result.why);
			if (result.started) {
				return std::format("ok: {:08X} is running", quest->GetFormID());
			}
			return std::format("{}: {:08X} didn't start: {}", result.wait ? "wait" : "error", quest->GetFormID(), result.why);
		}

		// draw on|off: draws or holsters the player's weapon.
		std::string Draw(std::string_view a_args)
		{
			// draw on|off [actorHex]
			const auto args = SplitArgs(a_args);
			const auto ref = args.size() > 1 ? LookupRef(args[1]) : RE::PlayerCharacter::GetSingleton();
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor || !actor->Get3D() || args.empty()) {
				return "error: usage: draw on|off [actorHex]";
			}
			actor->DrawWeaponMagicHands(args[0] == "on");
			return "ok";
		}

		// items [radius]: lists nearby loose items that can be picked up.
		std::string Items(std::string_view a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell) {
				return "error: not in game";
			}
			const float radius = ParseFloat(a_args).value_or(2000.0f);
			std::string out;
			int         count = 0;
			cell->ForEachReferenceInRange(player->data.location, radius, [&](RE::TESObjectREFR* a_ref) {
				const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
				using F = RE::ENUM_FORM_ID;
				if (base && !a_ref->IsDisabled() && base->Is(F::kMISC, F::kWEAP, F::kALCH, F::kAMMO, F::kARMO, F::kBOOK, F::kNOTE) && count < 30) {
					out += std::format("{}{:08X} '{}'", count ? "; " : "", a_ref->GetFormID(), RE::TESFullName::GetFullName(*base));
					++count;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return count ? out : "none";
		}

		// count <refHex> <itemHex>: how many of an item a container/actor holds.
		std::string Count(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.size() < 2 ? nullptr : LookupRef(args[0]);
			const auto itemId = args.size() < 2 ? std::nullopt : ParseHex(args[1]);
			const auto item = itemId ? RE::TESForm::GetFormByID(*itemId) : nullptr;
			if (!ref || !item) {
				return "error: usage: count <refHex> <itemHex>";
			}
			std::uint32_t n = 0;
			ref->GetItemCount(n, item, false);
			return std::format("{}", n);
		}

		// av <refHex> <avifHex>: a reference's actor value now (a companion's affinity, CA_Affinity 000A1B80; a workbench's build
		// budget). Read only.
		std::string ActorValueCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.size() < 2 ? nullptr : LookupRef(args[0]);
			const auto infoId = args.size() < 2 ? std::nullopt : ParseHex(args[1]);
			const auto info = infoId ? RE::TESForm::GetFormByID<RE::ActorValueInfo>(*infoId) : nullptr;
			if (!ref || !info) {
				return "error: usage: av <refHex> <avifHex>";
			}
			return std::format("{}", static_cast<RE::ActorValueOwner&>(*ref).GetActorValue(*info));
		}

		// factions <refHex>: the game's changes to an actor's factions ("<faction>:<rank>", rank -1: taken out of one its base
		// has), what a reset clears. Read only.
		std::string FactionsCommand(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return "error: usage: factions <actorHex>";
			}
			const auto changes = actor->extraList ? actor->extraList->GetByType<RE::ExtraFactionChanges>() : nullptr;
			std::string out = std::format("{:08X}:", actor->GetFormID());
			std::size_t n = 0;
			if (changes) {
				for (const auto& change : changes->factionChanges) {
					if (change.faction) {
						out += std::format(" {:08X}:{}", change.faction->GetFormID(), change.rank);
						++n;
					}
				}
			}
			return n ? out + std::format(" ({} changes)", n) : out + " none";
		}

		// infaction <refHex> <factionHex>: whether the actor is in the faction now, by the game's own IsInFaction (its base's
		// factions with the changes on top), which `factions` can't say: AddToFaction need not show in the changes it lists.
		// Read only.
		std::string InFactionCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.size() < 2 ? nullptr : LookupRef(args[0]);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			const auto factionId = args.size() < 2 ? std::nullopt : ParseHex(args[1]);
			const auto faction = factionId ? RE::TESForm::GetFormByID<RE::TESFaction>(*factionId) : nullptr;
			if (!actor || !faction) {
				return "error: usage: infaction <actorHex> <factionHex>";
			}
			return std::format("{:08X} in {:08X}: {}", actor->GetFormID(), faction->GetFormID(), actor->IsInFaction(faction));
		}

		// playerenemies: the factions whose record says the player is their enemy (what Faction.SetPlayerEnemy sets and IsPlayerEnemy
		// reads), in form ID order, so two readings compare as text. Read only.
		std::string PlayerEnemiesCommand(std::string_view)
		{
			constexpr std::uint32_t    PLAYER_IS_ENEMY = 1u << 3;
			std::vector<std::uint32_t> found;
			for (const auto faction : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESFaction>()) {
				if (faction && (faction->data.flags & PLAYER_IS_ENEMY) != 0) {
					found.push_back(faction->GetFormID());
				}
			}
			std::ranges::sort(found);
			std::string out = std::format("playerenemies={}", found.size());
			for (const auto id : found) {
				out += std::format(" {:08X}", id);
			}
			return out;
		}

		// barterinfo <actorHex>: whether the barter menu is open, and the chest it shows for that vendor: the merchant container of
		// the vendor faction the engine worked out when it opened (Actor::vendorFaction), else the actor's own things. The menu is
		// not looked up (OpenMenus says it is up); `menu BarterMenu hide` closes it. Read only.
		std::string BarterInfoCommand(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return "error: usage: barterinfo <actorHex>";
			}
			if (!OpenMenus::Open(OpenMenus::Menu::kBarter)) {
				return "barter closed";
			}
			std::uint32_t chest = actor->GetFormID();
			if (const auto faction = actor->vendorFaction; faction && faction->vendorData.merchantContainer) {
				const auto raw = reinterpret_cast<std::uintptr_t>(faction->vendorData.merchantContainer);
				chest = raw <= 0xFFFFFFFFull ? static_cast<std::uint32_t>(raw) : faction->vendorData.merchantContainer->GetFormID();
			}
			return std::format("barter open vendor={:08X} chest={:08X} | {}", actor->GetFormID(), chest, Rolls::DescribeVendor(actor));
		}

		// vendorinfo <actorHex> [reset]: what makes an actor a vendor here: its cached vendor faction, the vendor factions it is in (`told=`, what a report says)
		// (`told=`: what a report says), every faction with a merchant container it is in now with that container and its stacks
		// (`in=`), and how many we put it in from a friend's report (`synced=`). reset: its cached vendor faction forgotten first, so the next barter works it out again.
		std::string VendorInfoCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return "error: usage: vendorinfo <actorHex> [reset]";
			}
			if (args.size() > 1 && args[1] == "reset") {
				Rolls::ForgetVendorCache(actor);
			}
			return Rolls::DescribeVendor(actor);
		}

		// vendorsync [on|off]: whether a settler's store (an NPC's vendor factions) is told to the other games and taken from
		// theirs (protocol 86). Off, each game's own scripts decide alone, as before; the rig uses it for its "before".
		std::string VendorSyncCommand(std::string_view a_args)
		{
			if (a_args == "on" || a_args == "off") {
				Rolls::SetVendorSync(a_args == "on");
			} else if (!a_args.empty()) {
				return "error: usage: vendorsync [on|off]";
			}
			return std::format("vendorsync {}", Rolls::VendorSync() ? "on" : "off");
		}

		// near <factionHex> [radius]: the faction's members that a held hostile stage counts as near (QuestSync's FactionNear),
		// read the same way: among the actors in the game's high process (every loaded cell, not only the player's, unlike
		// `actors`), alive, enabled, not a friend's stand-in, not following a player, within the radius (default
		// HostileHold::RANGE). "near <faction> within <r>: <n>" and the first 20 as "<ref> '<name>'". Read only.
		std::string NearCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto factionId = args.empty() ? std::nullopt : ParseHex(args[0]);
			const auto faction = factionId ? RE::TESForm::GetFormByID<RE::TESFaction>(*factionId) : nullptr;
			const auto radius = args.size() < 2 ? std::optional<float>{ HostileHold::RANGE } : ParseFloat(args[1]);
			if (!faction || !radius || *radius <= 0.0f) {
				return "error: usage: near <factionHex> [radius]";
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto lists = RE::ProcessLists::GetSingleton();
			if (!player || !lists) {
				return "error: not in game";
			}
			const auto& me = player->data.location;
			std::string list;
			std::size_t count = 0;
			for (const auto& handle : lists->highActorHandles) {
				const auto ptr = handle.get();
				const auto actor = ptr.get();
				if (!actor || actor->IsPlayerRef() || Puppets::IsPuppet(actor) || !actor->IsInFaction(faction)) {
					continue;
				}
				if (!HostileHold::Counts(!actor->IsDead(false), actor->IsDisabled(), NpcSync::IsOurCompanion(actor) || Companions::FollowsFriend(actor->GetFormID()))) {
					continue;
				}
				const auto& at = actor->data.location;
				const float dx = at.x - me.x, dy = at.y - me.y, dz = at.z - me.z;
				if (dx * dx + dy * dy + dz * dz > *radius * *radius) {
					continue;
				}
				if (count < 20) {
					const auto base = actor->GetObjectReference();
					list += std::format("{}{:08X} '{}'", count ? "; " : " ", actor->GetFormID(), base ? RE::TESFullName::GetFullName(*base) : ""sv);
				}
				++count;
			}
			return std::format("near {:08X} within {:.0f}: {}{}", faction->GetFormID(), *radius, count, list);
		}

		// spawn <baseHex> [distance]: places a copy of an NPC base in front of the player.
		std::string Spawn(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto baseID = args.empty() ? std::nullopt : ParseHex(args[0]);
			if (!baseID) {
				return "error: usage: spawn <baseHex> [distance]";
			}
			const auto npc = RE::TESForm::GetFormByID<RE::TESNPC>(*baseID);
			if (!npc) {
				return std::format("error: {:08X} is not an NPC base form", *baseID);
			}
			const auto cell = PlayerCell();
			if (!cell) {
				return "error: not in game";
			}

			const auto  player = RE::PlayerCharacter::GetSingleton();
			const float distance = args.size() > 1 ? ParseFloat(args[1]).value_or(150.0f) : 150.0f;
			const float heading = player->data.angle.z;

			RE::NEW_REFR_DATA data;
			data.location = player->data.location;
			data.location.x += std::sin(heading) * distance;
			data.location.y += std::cos(heading) * distance;
			data.direction = { 0.0f, 0.0f, heading + std::numbers::pi_v<float> };
			data.object = npc;
			data.interior = cell->IsInterior() ? cell : nullptr;
			data.world = cell->IsInterior() ? nullptr : cell->worldSpace;
			data.clearStillLoadingFlag = true;

			const auto handle = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(data);
			const auto ref = handle.get();
			if (!ref) {
				return "error: CreateReferenceAtLocation failed";
			}
			REX::INFO("DevCommands: spawned {:08X} from base {:08X}", ref->GetFormID(), *baseID);
			return DescribeRef(ref.get());
		}

		// spawnenemies <baseHex> <n> <radius>: n NPCs of a base round the player at radius, facing it (src/game/EnemySpawn.h).
		// They are made at runtime, as a random encounter's are, so a session shares the hostile ones like an ambush.
		std::string SpawnEnemies(std::string_view a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = PlayerCell();
			if (!player || !cell) {
				return "error: not in game";
			}
			const bool interior = cell->IsInterior();
			const auto order = EnemySpawn::Parse(a_args, interior);
			if (!order) {
				return EnemySpawn::Usage(interior);
			}
			const auto npc = RE::TESForm::GetFormByID<RE::TESNPC>(order->base);
			if (!npc) {
				return std::format("error: {:08X} is not an NPC base form (findnpc lists them)", order->base);
			}
			// A second of a named character confuses its quests, and the session shares no copy of one (Spawns::BaseOk).
			if (npc->IsUnique() || RemotePlayers::IsStandInBase(order->base)) {
				return std::format("error: {:08X} is a unique character or a friend's stand-in", order->base);
			}
			const auto& at = player->data.location;
			// Outdoors each is set on the ground where it stands, found with the engine's own pick (a ray through the
			// cell's physics world, the same call its placement and its picking use), rather than at the player's height:
			// at 4000 units a hillside is hundreds of units up or down, and one set inside a hill never dropped out of it.
			// Indoors the player's floor is kept (EnemySpawn::REACH_UP).
			const auto reach = EnemySpawn::GroundReach(at.z);
			const EnemySpawn::Ground ground = [&](float a_x, float a_y) -> std::optional<float> {
				if (interior) {
					return std::nullopt;
				}
				RE::bhkPickData pick;
				pick.SetStartEnd({ a_x, a_y, reach.top }, { a_x, a_y, reach.bottom });
				static_cast<void>(cell->Pick(pick));  // what it hit is not needed, only where
				if (!pick.HasHit()) {
					return std::nullopt;
				}
				return EnemySpawn::HitHeight(reach, pick.GetHitFraction());
			};
			std::vector<std::uint32_t> placed;
			for (const auto& spot : EnemySpawn::Ring(at.x, at.y, at.z, player->data.angle.z, order->count, order->radius, ground)) {
				RE::NEW_REFR_DATA data;
				data.location = { spot.x, spot.y, spot.z };
				data.direction = { 0.0f, 0.0f, spot.heading };
				data.object = npc;
				data.interior = cell->IsInterior() ? cell : nullptr;
				data.world = cell->IsInterior() ? nullptr : cell->worldSpace;
				data.clearStillLoadingFlag = true;
				const auto ref = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(data).get();
				if (ref) {
					placed.push_back(ref->GetFormID());
				}
			}
			REX::INFO("DevCommands: spawnenemies placed {} of {} from base {:08X}", placed.size(), order->count, order->base);
			return EnemySpawn::Answer(*order, RE::TESFullName::GetFullName(*npc), placed);
		}

		RE::TESObjectREFR* LookupRef(std::string_view a_hex)
		{
			const auto id = ParseHex(a_hex);
			return id ? SaveGuard::LookUp<RE::TESObjectREFR>(*id) : nullptr;
		}

		// refinfo <refHex>
		std::string RefInfo(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			if (!ref) {
				return "error: no such reference";
			}
			const auto actor = ref->As<RE::Actor>();
			// An actor's health: now, its maximum as the session's fractions take it (permanent), its base, and the three
			// modifiers; and who runs it.
			std::string health;
			if (const auto values = RE::ActorValue::GetSingleton(); actor && values && values->health) {
				const auto& owner = static_cast<RE::ActorValueOwner&>(*actor);
				const auto& info = *values->health;
				health = std::format(" hp={:.1f} permHp={:.1f} baseHp={:.1f} modPerm={:.1f} modTemp={:.1f} modDamage={:.1f} owner={} dead={}", owner.GetActorValue(info),
					owner.GetPermanentActorValue(info), owner.GetBaseActorValue(info), owner.GetModifier(RE::ACTOR_VALUE_MODIFIER::kPermanent, info),
					owner.GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, info), owner.GetModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, info),
					NpcSync::Owner(NpcSync::SessionId(actor->GetFormID())), actor->IsDead(false));
			}
			return DescribeRef(ref) + std::format(" formFlags={:08X} extraFlags={:X}", ref->formFlags, Equipment::ExtraFlagsOf(ref)) + (actor ? " ghost=" + CopyWatch::GhostState(actor) : std::string{}) + health;
		}

		// A reference by its id here, or by a spawn id the session knows: our own spawn, or our copy of a friend's
		// (Spawns::LocalOf). A copy's own id is the game's; a rig plan knows the owner's spawn id from the owner's log.
		RE::TESObjectREFR* LookupRefOrSpawn(std::string_view a_hex)
		{
			const auto id = ParseHex(a_hex);
			if (!id) {
				return nullptr;
			}
			const auto local = Protocol::IsSpawnRef(*id) ? Spawns::LocalOf(*id) : 0u;
			return SaveGuard::LookUp<RE::TESObjectREFR>(local != 0 ? local : *id);
		}

		// The cell (interior) or worldspace a reference is in, 0 for none.
		std::uint32_t SpaceOf(const RE::TESObjectREFR* a_ref)
		{
			const auto cell = a_ref->GetParentCell();
			if (!cell) {
				return 0;
			}
			return cell->IsInterior() ? cell->GetFormID() : (cell->worldSpace ? cell->worldSpace->GetFormID() : 0);
		}

		// describe <refHex|spawnHex>: a reference as the engine holds it, as key=value words for a test to judge (the fast
		// lane's `expect engine`, docs/FASTLANE.md), never our own bookkeeping of it. A spawn id names our copy of it.
		// The fields of DescribeRef (where it is, where its 3D is drawn, 3d=, disabled=, an actor's movement and health),
		// its base, and what its own inventory list holds (a power armor frame's pieces are its inventory): stacks= and
		// items= (the count of every stack).
		std::string Describe(std::string_view a_args)
		{
			const auto ref = LookupRefOrSpawn(a_args);
			if (!ref) {
				return "error: usage: describe <refHex|spawnHex> (no such reference)";
			}
			std::size_t   stacks = 0;
			std::uint64_t items = 0;
			if (const auto list = ref->inventoryList) {
				RE::BSAutoReadLock l{ list->rwLock };
				for (auto& entry : list->data) {
					if (entry.object) {
						++stacks;
						items += entry.GetCount();
					}
				}
			}
			const auto base = ref->GetObjectReference();
			return DescribeRef(ref) + (ref->As<RE::Actor>() ? std::string{} : std::format(" base={:08X}", base ? base->GetFormID() : 0)) +
			       std::format(" stacks={} items={} space={:08X}", stacks, items, SpaceOf(ref));
		}

		// sharewhy <refHex>: why our runtime NPC is or isn't shared as a spawn (Spawns::DescribeShare).
		std::string ShareWhy(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			return id ? Spawns::DescribeShare(*id) : "error: usage: sharewhy <refHex>";
		}

		// npcname <refHex> [text|-]: the name an NPC shows, and whether a player gave it (NpcNaming.h). With a text, names it
		// as the robot workbench's own window does.
		std::string NpcNameCommand(std::string_view a_args)
		{
			const auto space = a_args.find(' ');
			const auto id = ParseHex(a_args.substr(0, space));
			const auto actor = id ? SaveGuard::LookUp<RE::Actor>(*id) : nullptr;
			if (!actor) {
				return "error: usage: npcname <refHex of an NPC here> [text|-]";
			}
			return NpcNaming::Command(actor, space == std::string_view::npos ? std::string_view{} : a_args.substr(space + 1));
		}

		// sharehold on|off: our game offers no new spawn while on (Spawns::HoldNewShares).
		std::string ShareHold(std::string_view a_args)
		{
			if (a_args != "on" && a_args != "off") {
				return "error: usage: sharehold on|off";
			}
			Spawns::HoldNewShares(a_args == "on");
			return std::format("sharehold={}", a_args);
		}

		// gap <ref|spawn> <ref|spawn> | gap <ref|spawn> <x> <y>: how far apart two references stand (in 3D), or a reference
		// from a point (in x and y), and whether the two are in one cell or worldspace (always, for a point). A spawn id names
		// our copy of it. "gap=<units> sameSpace=<bool> a=<id> at=(<x>,<y>,<z>) b=<id|point>", at= where a stands. The rig reads whether a copy walks beside the NPC
		// it follows, and whether either moved from where it stood.
		std::string Gap(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto a = args.size() == 2 || args.size() == 3 ? LookupRefOrSpawn(args[0]) : nullptr;
			if (!a) {
				return "error: usage: gap <refHex|spawnHex> <refHex|spawnHex> | gap <refHex|spawnHex> <x> <y> (no such reference)";
			}
			const auto& at = a->data.location;
			if (args.size() == 3) {
				const auto x = ParseFloat(args[1]);
				const auto y = ParseFloat(args[2]);
				if (!x || !y) {
					return "error: usage: gap <refHex|spawnHex> <x> <y>";
				}
				return std::format("gap={:.1f} sameSpace=true a={:08X} at=({:.0f},{:.0f},{:.0f}) b=({:.0f},{:.0f})", std::hypot(at.x - *x, at.y - *y), a->GetFormID(), at.x, at.y, at.z, *x, *y);
			}
			const auto b = LookupRefOrSpawn(args[1]);
			if (!b) {
				return "error: usage: gap <refHex|spawnHex> <refHex|spawnHex> (no such reference)";
			}
			const auto space = SpaceOf(a);
			return std::format("gap={:.1f} sameSpace={} a={:08X} at=({:.0f},{:.0f},{:.0f}) b={:08X}", at.GetDistance(b->data.location), space != 0 && space == SpaceOf(b), a->GetFormID(), at.x, at.y, at.z, b->GetFormID());
		}

		// enablechain <refHex>: what switching the reference on would take here, as a friend's game running it would ask
		// (EnableParents::Plan; nothing is switched), and, for an enable parent, the references it switches (the first 64):
		// each as id:on|off, with :npc for an actor and :dead for a dead one, joined by '+'; '?' for a handle that names no
		// reference here. The plan's text comes last (it has spaces). The ghoul pack's repro (ghoul-pack-marker.sh) reads
		// which ghouls a marker wakes from it.
		std::string EnableChainCommand(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			if (!ref) {
				return "error: usage: enablechain <refHex> (no such reference)";
			}
			std::string kids;
			std::uint32_t count = 0;
			EnableParents::ForEachChild(ref, [&](const RE::ObjectRefHandle& a_handle) {
				if (count++ >= 64) {
					return;
				}
				const auto child = a_handle.get();
				if (!child) {
					kids += kids.empty() ? "?" : "+?";
					return;
				}
				const auto actor = child->As<RE::Actor>();
				kids += std::format("{}{:08X}:{}{}{}", kids.empty() ? "" : "+", child->GetFormID(), child->IsDisabled() ? "off" : "on", actor ? ":npc" : "",
					actor && actor->IsDead(false) ? ":dead" : "");
			});
			const auto plan = EnableParents::Plan(ref, Story::Shared());
			return std::format("ref={:08X} disabled={} kidCount={} kids={} verdict={} switches={} target={:08X} plan={}", ref->GetFormID(), ref->IsDisabled(), count,
				kids.empty() ? "none" : kids, std::to_underlying(plan.verdict), EnableChain::SwitchesOn(plan), plan.target, EnableParents::Describe(plan));
		}

		// openstate <refHex>: a reference's open state as the game reads it (none, open, opening, closed, closing; a gear door, an
		// elevator, a lid), whether its 3D is loaded (an unloaded door doesn't take an open animation), disabled and its cell.
		std::string OpenState(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			if (!ref) {
				return "error: usage: openstate <refHex> (no such reference)";
			}
			using Open = RE::BGSOpenCloseForm::OPEN_STATE;
			const auto  state = RE::BGSOpenCloseForm::GetOpenState(ref);
			const char* name = "none";
			switch (state) {
			case Open::kOpen:
				name = "open";
				break;
			case Open::kOpening:
				name = "opening";
				break;
			case Open::kClosed:
				name = "closed";
				break;
			case Open::kClosing:
				name = "closing";
				break;
			default:
				break;
			}
			const auto  cell = ref->GetParentCell();
			const auto  root = ref->Get3D();
			// A gear door's open pose isn't in the state the game reads (it stays "closed" after the door's animation): the 3D's
			// own bound moves, so it is read too. Compare it with the same door's before the stage that opens it.
			const auto  bound = root ? std::format(" bound=({:.0f},{:.0f},{:.0f}) r={:.0f}", root->worldBound.center.x, root->worldBound.center.y, root->worldBound.center.z, root->worldBound.fRadius) :
			                           std::string{};
			return std::format("ref={:08X} open={} ({}) 3d={} disabled={} cell={:08X}", ref->GetFormID(), name, std::to_underlying(state), root != nullptr, ref->IsDisabled(),
				cell ? cell->GetFormID() : 0) + bound;
		}

		// standin <refHex>: how an actor is drawn, for a stand-in a friend cannot see: its 3D (loaded, culled, fade, flags, how
		// many children drawn and culled, the face node), its cell against the player's (and the cell's state), its process
		// level, and whose stand-in it is.
		std::string StandIn(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return "error: usage: standin <actorRefHex>";
			}
			const auto cell = actor->GetParentCell();
			const auto ours = PlayerCell();
			const auto player = RE::PlayerCharacter::GetSingleton();
			std::string out = std::format("ref={:08X} player={} disabled={} deleted={} cell={:08X} ourCell={} cellState={} interior={} process={} dist={:.0f}", actor->GetFormID(),
				RemotePlayers::PlayerIdFor(actor->GetFormID()), actor->IsDisabled(), actor->IsDeleted(), cell ? cell->GetFormID() : 0, cell == ours,
				cell ? static_cast<int>(cell->cellState) : -1, cell && cell->IsInterior(), actor->currentProcess ? static_cast<int>(actor->currentProcess->processLevel) : -1,
				player ? player->data.location.GetDistance(actor->data.location) : 0.0f);
			const auto root = actor->Get3D();
			if (!root) {
				return out + " 3d=none";
			}
			std::size_t children = 0, culled = 0, drawn = 0;
			if (const auto node = root->IsNode()) {
				for (const auto& child : node->children) {
					++children;
					if (!child) {
						continue;
					}
					if (child->GetAppCulled()) {
						++culled;
					} else {
						++drawn;
					}
				}
			}
			out += std::format(" 3d='{}' culled={} fade={:.2f} flags={:X} scale={:.2f} children={} drawn={} childrenCulled={} face={} at=({:.0f},{:.0f},{:.0f}) off={:.0f}", root->name.c_str(),
				root->GetAppCulled(), root->fadeAmount, root->GetFlags(), root->world.scale, children, drawn, culled, actor->GetFaceNodeSkinned() != nullptr, root->world.translate.x,
				root->world.translate.y, root->world.translate.z, root->world.translate.GetDistance(actor->data.location));
			return out;
		}

		// questverdicts <questHex>: the quest classifier's verdicts on a quest's stages, as its shadow mode logged them at data load
		// (QuestClassifierGame.h), or why it has none.
		// questverdicts run: judges now (the lane tools/fastlane/questclassifier.lane).
		std::string QuestVerdicts(std::string_view a_args)
		{
			if (a_args == "run") {
				return QuestClassifierGame::Run();
			}
			const auto id = ParseHex(a_args);
			return id ? QuestClassifierGame::Describe(*id) : "error: usage: questverdicts <questHex> | run";
		}

		// stories [on | off | ini]: the stories of quest mods shared (StoryShare). on and off stand for the host's bShareModQuests in
		// this run of the game alone, from the next start of hosting (net stophost, net host): nothing is written, so a test has
		// nothing to put back. ini: the file's value again.
		std::string Stories(std::string_view a_args)
		{
			if (!a_args.empty()) {
				if (a_args != "on" && a_args != "off" && a_args != "ini") {
					return "error: usage: stories [on | off | ini]";
				}
				StoryShare::SetForThisRun(a_args == "ini" ? std::nullopt : std::optional{ a_args == "on" });
				return std::format("set={}, from the next start of hosting", a_args);
			}
			return StoryShare::Describe();
		}

		// scripts <refHex>: the script objects bound to a reference, as the VM's ForEachBoundObject visits them. Walked
		// twice, the visitor answering kContinue and then kStop each time, so the visit counts show which of the two the
		// engine takes as "go on" (WorldSync counts the scripts on doors and gates this way).
		std::string ScriptsCommand(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!ref || !vm) {
				return "error: usage: scripts <refHex>";
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), ref);
			if (handle == handles.EmptyHandle()) {
				return std::format("{:08X} no handle", ref->GetFormID());
			}
			const auto walk = [&](RE::BSContainer::ForEachResult a_answer) {
				std::string names;
				int         visits = 0;
				const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
					const auto  type = a_object ? a_object->type.get() : nullptr;
					const char* name = type ? type->GetName() : nullptr;
					names += std::format("{}{}", visits++ ? "," : "", name && *name ? name : "?");
					return a_answer;
				} };
				vm->ForEachBoundObject(handle, visit);
				return std::format("{} [{}]", visits, names);
			};
			return std::format("{:08X} 3d={} continue={} stop={}", ref->GetFormID(), ref->Get3D() != nullptr, walk(RE::BSContainer::ForEachResult::kContinue),
				walk(RE::BSContainer::ForEachResult::kStop));
		}

		// gate <refHex>: what a two-state gate's script (Default2StateActivator, SharedGates) says of it.
		std::string Gate(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			if (!ref) {
				return "error: no such reference";
			}
			// The two-state script itself, or one of the scripts that extend it which SharedGates shares (CHILDREN).
			auto object = Papyrus::BoundObject(ref, SharedGates::SCRIPT, false);
			for (std::size_t i = 0; !object && i < SharedGates::CHILDREN.size(); ++i) {
				object = Papyrus::BoundObject(ref, SharedGates::CHILDREN[i].script, false);
			}
			if (!object) {
				return std::format("{:08X} 3d={} no Default2StateActivator object (nor one extending it)", ref->GetFormID(), ref->Get3D() != nullptr);
			}
			const auto flag = [&](const char* a_name) {
				const auto var = object->GetProperty(RE::BSFixedString{ a_name });
				return !var ? std::string("?") : var->is<bool>() ? std::string(RE::BSScript::get<bool>(*var) ? "1" : "0") : std::string("-");
			};
			const auto type = object->type.get();
			return std::format("{:08X} 3d={} script={} state={} isOpen={} isAnimating={} doOnce={} setDefault={}", ref->GetFormID(), ref->Get3D() != nullptr,
				type ? type->GetName() : "?", object->currentState.c_str() ? object->currentState.c_str() : "", flag("isOpen"), flag("isAnimating"), flag("doOnce"),
				flag("shouldSetDefaultState"));
		}

		// scriptvars <refHex|questHex> <Script> <property...>: a script's state and the named properties' values (an object's
		// form id, an array's length), read without calling into the VM. A quest's script too (an id that is no reference's),
		// and a script that extends the one named where none has that very name (a job's own script by MinRecruitQuestScript).
		std::string ScriptVars(std::string_view a_args)
		{
			const auto                         args = SplitArgs(a_args);
			const auto                         ref = args.empty() ? nullptr : LookupRef(args[0]);
			const std::optional<std::uint32_t> formId = args.empty() ? std::optional<std::uint32_t>{} : ParseHex(args[0]);
			const auto                         quest = !ref && formId ? RE::TESForm::GetFormByID<RE::TESQuest>(*formId) : nullptr;
			if ((!ref && !quest) || args.size() < 2) {
				return "error: usage: scriptvars <refHex|questHex> <Script> <property...>";
			}
			const std::uint32_t id = ref ? ref->GetFormID() : quest->GetFormID();
			// The bound script of that name, found as `scripts` lists them (FindBoundObject misses some, workshop scripts among them).
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm) {
				return "error: no VM";
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = ref ? handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), ref) :
									   handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
			const auto  lower = [](std::string_view a_text) {
				std::string text{ a_text };
				std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				return text;
			};
			const auto                 wanted = lower(args[1]);
			RE::BSScript::Object*      object = nullptr;
			RE::BSScript::Object*      extending = nullptr;  // the first whose type extends the one named
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				const auto  type = a_object ? a_object->type.get() : nullptr;
				const char* name = type ? type->GetName() : nullptr;
				if (name && lower(name) == wanted) {
					object = a_object;
					return Papyrus::BOUND_NEXT;
				}
				for (auto parent = type ? type->GetParent() : nullptr; parent && !extending; parent = parent->GetParent()) {
					const char* parentName = parent->GetName();
					if (parentName && lower(parentName) == wanted) {
						extending = a_object;
					}
				}
				return Papyrus::BOUND_NEXT;
			} };
			if (handle != handles.EmptyHandle()) {
				vm->ForEachBoundObject(handle, visit);
			}
			if (!object) {
				object = extending;
			}
			if (!object) {
				return std::format("{:08X} no {} object", id, args[1]);
			}
			std::string out = std::format("{:08X} {} state='{}'", id, args[1], object->currentState.c_str() ? object->currentState.c_str() : "");
			for (std::size_t i = 2; i < args.size(); ++i) {
				const RE::BSScript::Variable* var = object->GetProperty(RE::BSFixedString{ std::string{ args[i] }.c_str() });
				if (!var) {
					// A script variable (a property with its own getter keeps its value in "::<name>_var"): the object's variables
					// hold its parents' first, the oldest parent's at the front.
					std::vector<const RE::BSScript::ObjectTypeInfo*> chain;
					for (auto cls = object->type.get(); cls; cls = cls->GetParent()) {
						chain.insert(chain.begin(), cls);
					}
					const auto    mangled = lower(std::format("::{}_var", args[i]));
					const auto    plain = lower(args[i]);
					std::uint32_t offset = 0;
					for (const auto cls : chain) {
						const auto infos = cls->GetVariableIter();
						for (std::uint32_t v = 0; infos && v < cls->GetNumVariables() && !var; ++v) {
							const auto name = lower(infos[v].name.c_str() ? infos[v].name.c_str() : "");
							if (name == mangled || name == plain) {
								var = std::addressof(object->variables[offset + v]);
							}
						}
						offset += cls->GetNumVariables();
					}
				}
				std::string value = "?";
				if (!var) {
					value = "(none)";
				} else if (var->is<std::nullptr_t>()) {
					value = "None";
				} else if (var->is<bool>()) {
					value = RE::BSScript::get<bool>(*var) ? "true" : "false";
				} else if (var->is<std::int32_t>()) {
					value = std::to_string(RE::BSScript::get<std::int32_t>(*var));
				} else if (var->is<float>()) {
					value = std::format("{:.2f}", RE::BSScript::get<float>(*var));
				} else if (var->is<RE::BSFixedString>()) {
					value = std::format("'{}'", RE::BSScript::get<RE::BSFixedString>(*var).c_str());
				} else if (var->is<RE::BSScript::Object>()) {
					const auto held = RE::BSScript::get<RE::BSScript::Object>(*var);
					value = held ? std::format("{:08X}", static_cast<std::uint32_t>(held->GetHandle())) : "None";
				} else if (var->is<RE::BSScript::Array>()) {
					const auto array = RE::BSScript::get<RE::BSScript::Array>(*var);
					value = array ? std::format("[{}]", array->size()) : "None";
				}
				out += std::format(" {}={}", args[i], value);
			}
			return out;
		}

		// setpos <refHex> <x> <y> <z> [rz degrees]
		std::string SetPos(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() < 4) {
				return "error: usage: setpos <refHex> <x> <y> <z> [rz]";
			}
			const auto ref = LookupRef(args[0]);
			const auto x = ParseFloat(args[1]);
			const auto y = ParseFloat(args[2]);
			const auto z = ParseFloat(args[3]);
			if (!ref || !x || !y || !z) {
				return "error: bad reference or coordinates";
			}

			const RE::NiPoint3 pos{ *x, *y, *z };
			const auto         actor = ref->As<RE::Actor>();
			if (actor && Puppets::IsPuppet(actor)) {
				const float heading = args.size() > 4 ? ParseFloat(args[4]).value_or(0.0f) * TO_RADIANS : actor->data.angle.z;
				Puppets::SetTarget(actor, Puppets::Motion{ .position = pos, .heading = heading });
			} else if (actor) {
				actor->SetPosition(pos, true);
				if (args.size() > 4) {
					if (const auto rz = ParseFloat(args[4])) {
						actor->SetHeading(*rz * TO_RADIANS);
					}
				}
			} else {
				ref->SetLocationOnReference(pos);
				ref->Update3DPosition(true);  // and where it is drawn and collides
			}
			return DescribeRef(ref);
		}

		// puppet <refHex> [0|1]: takes an actor out of AI control (or gives it back).
		std::string Puppet(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor || actor->IsPlayerRef()) {
				return "error: usage: puppet <actorRefHex> [0|1] (not the player)";
			}
			if (args.size() > 1 && args[1] == "0") {
				Puppets::Unregister(actor, actor->GetFormID());
				return "released";
			}
			Puppets::Register(actor);
			Puppets::SetTarget(actor, Puppets::Motion{ .position = actor->data.location, .heading = actor->data.angle.z });
			return std::format("puppeted niFlags={:08X} boolFlags={:08X} moreFlags={:08X}",
				actor->niFlags.flags, actor->boolFlags.underlying(), actor->moreFlags);
		}

		// puppetvoice [mask]: how stand-ins are kept from speaking their own lines (StandInVoice.h: 1 the "can speak" flag cleared
		// each frame, 2 a line the engine has one saying ended as it is seen; 3 both, the default; 0 neither), and what it is.
		std::string PuppetVoice(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (!args.empty()) {
				const auto mode = ParseHex(args[0]);
				if (!mode || *mode > 3) {
					return "error: usage: puppetvoice [0-3]";
				}
				Puppets::SetVoiceMode(*mode);
			}
			return std::format("voiceMode={} ({})", Puppets::VoiceMode(), Puppets::Describe());
		}

		// puppetdrive [place|glide] [direction drawn|sent] [engine let|hold|all|air] [clock wall|frame] [vertical path|glide] [move on|off]: how every puppet's update moves it to its path
		// (Puppets::Drive: put on it every frame, as shipped up to 0.29, or glided along it, the default, MotionDrive.h), where a gliding person's legs'
		// Direction comes from (the way it is drawn going, the default, or the one its owner's game sent), and whether the engine's
		// own walk of a puppet we place is let through (as shipped up to 0.29), held across the ground, held up and down too (all), or up and down only while its friend is in the air (air,
		// the default, StandInMove.h). Gliding, each step is taken on the time
		// its update runs (wall, the default) or on the engine frame timer's (frame, as PR 686 had it), and its height comes from
		// its path (path, the default) or is glided with the rest (glide, as PR 686 had it). move on moves a live gliding puppet with
		// the engine's own movement step instead of putting it on its path every frame, its swim started and stopped by the
		// engine's own call (EngineDrive.h; off, the default, is today's way); with it on, steps are on the time the update runs
		// whatever the clock, and each move on or off counts afresh. With no argument, all six, the engine's movement calls on
		// puppets held and let through so far, and the move mode's counts, for all puppets and for each.
		std::string PuppetDrive(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			for (std::size_t i = 0; i < args.size(); ++i) {
				if (args[i] == "place") {
					Puppets::SetDrive(Puppets::Drive::kPlace);
				} else if (args[i] == "glide") {
					Puppets::SetDrive(Puppets::Drive::kGlide);
				} else if (args[i] == "direction" && i + 1 < args.size() && (args[i + 1] == "drawn" || args[i + 1] == "sent")) {
					Puppets::SetLegsFrom(args[++i] == "drawn" ? Puppets::LegsFrom::kDrawn : Puppets::LegsFrom::kSent);
				} else if (args[i] == "engine" && i + 1 < args.size() && (args[i + 1] == "let" || args[i + 1] == "hold" || args[i + 1] == "all" || args[i + 1] == "air")) {
					const auto& mode = args[i + 1];
					Puppets::SetEngineMove(mode == "all" ? StandInMove::Mode::kAll : mode == "air" ? StandInMove::Mode::kAir : mode == "hold" ? StandInMove::Mode::kHold : StandInMove::Mode::kLet);
					++i;
				} else if (args[i] == "clock" && i + 1 < args.size() && (args[i + 1] == "wall" || args[i + 1] == "frame")) {
					Puppets::SetGlideClock(args[++i] == "wall" ? Puppets::GlideClock::kWall : Puppets::GlideClock::kFrame);
				} else if (args[i] == "vertical" && i + 1 < args.size() && (args[i + 1] == "path" || args[i + 1] == "glide")) {
					Puppets::SetGlideVertical(args[++i] == "path" ? Puppets::GlideVertical::kPath : Puppets::GlideVertical::kGlide);
				} else if (args[i] == "move" && i + 1 < args.size() && (args[i + 1] == "on" || args[i + 1] == "off")) {
					if (!Puppets::SetEngineDriven(args[++i] == "on")) {
						return "error: the movement step is not hooked (see the log); puppetdrive move stays off";
					}
				} else {
					return "error: usage: puppetdrive [place|glide] [direction drawn|sent] [engine let|hold|all|air] [clock wall|frame] [vertical path|glide] [move on|off]";
				}
			}
			return std::format("drive={} direction={} clock={} vertical={} {}", Puppets::GetDrive() == Puppets::Drive::kGlide ? "glide" : "place",
				Puppets::GetLegsFrom() == Puppets::LegsFrom::kDrawn ? "drawn" : "sent", Puppets::GetGlideClock() == Puppets::GlideClock::kWall ? "wall" : "frame", Puppets::GetGlideVertical() == Puppets::GlideVertical::kPath ? "path" : "glide",
				Puppets::DescribeEngineMove());
		}

		// puppetlegs [process|thaw|channel|post|action|all|events]: how a puppet's legs' Speed and Direction are got to its
		// graph (GraphChannels::Legs; events by default), so one rig session tries each: the process's fields only (50c448829), and
		// the holds taken off (thaw: a4c3feb28), the channels' kept values set to ours (channel), the graph's written after the
		// channels ran (post), the engine's move actions queued (action), channel, post and action together (all), or post with
		// the graph's Forward or Backward locomotion told by its iSyncDirection and runForwardStart/runbackstart events (events). With
		// no argument, the mode (and with events, how many move events were sent and taken).
		std::string PuppetLegs(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() > 1) {
				return "error: usage: puppetlegs [process|thaw|channel|post|action|all|events]";
			}
			if (args.size() == 1) {
				const auto legs = GraphChannels::LegsNamed(args[0]);
				if (!legs) {
					return "error: usage: puppetlegs [process|thaw|channel|post|action|all|events]";
				}
				Puppets::SetLegs(*legs);
			}
			return Puppets::DescribeLegs();
		}

		// sneakwalk [owners|reported]: whether a crouched stand-in with its weapon away is fed the Speed its owner's own graph plays
		// at that pace (the default) or the reported speed as before (Puppets::SetSneakWalk), to compare on the rig. Without an
		// argument, the setting.
		std::string SneakWalkCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() == 1 && (args[0] == "owners" || args[0] == "reported")) {
				Puppets::SetSneakWalk(args[0] == "owners");
			} else if (!args.empty()) {
				return "error: usage: sneakwalk [owners|reported]";
			}
			return Puppets::DescribeSneakWalk();
		}

		// legsprobe start [me] [standins] [<formid hex>...] | stop | mark <text> | vars [<name>...]: the dev graph probe
		// (GraphProbe.h; off until started). start watches our player and every friend's stand-in (or those named, up to four):
		// every event sent to their graphs and whether it was taken, every event the graphs sent out, and every change of their
		// locomotion and sync variables. mark puts a row of the rig's own between takes; stop writes the rows to
		// F4Multiplayer_legs.csv (ms,who,kind,name,value,taken,thread); vars says which variables each graph lacks and which
		// one has and another lacks. With no argument, whether it runs and its rows.
		std::string LegsProbe(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty()) {
				return GraphProbe::Status();
			}
			if (args[0] == "stop" && args.size() == 1) {
				return GraphProbe::Stop(DevChannel::DevFile("F4Multiplayer_legs.csv"));
			}
			if (args[0] == "mark" && args.size() > 1) {
				auto text = a_args.substr(a_args.find("mark") + 4);
				text.remove_prefix(std::min(text.find_first_not_of(' '), text.size()));
				return GraphProbe::Mark(text);
			}
			if (args[0] == "vars") {
				std::vector<std::string> extra;
				for (std::size_t i = 1; i < args.size(); ++i) {
					extra.emplace_back(args[i]);
				}
				return GraphProbe::Variables(extra);
			}
			if (args[0] != "start") {
				return "error: usage: legsprobe [start [me] [standins] [<formid hex>...]|stop|mark <text>|vars [<name>...]]";
			}
			std::vector<GraphProbe::Who> who;
			const bool everyone = args.size() == 1;
			for (std::size_t i = everyone ? 0 : 1; i < (everyone ? 1 : args.size()); ++i) {
				const auto arg = everyone ? std::string_view{} : args[i];
				if (everyone || arg == "me") {
					if (const auto player = RE::PlayerCharacter::GetSingleton()) {
						who.push_back({ player, "me" });
					}
				}
				if (everyone || arg == "standins") {
					for (const auto& info : RemotePlayers::List()) {
						if (info.actor) {
							who.push_back({ info.actor, std::format("p{}", info.id) });
						}
					}
				}
				if (!everyone && arg != "me" && arg != "standins") {
					const auto id = ParseHex(arg);
					const auto actor = id ? SaveGuard::LookUp<RE::Actor>(*id) : nullptr;
					if (!actor) {
						return std::format("error: {} is no actor", arg);
					}
					who.push_back({ actor, std::format("{:08X}", *id) });
				}
			}
			return GraphProbe::Start(who);
		}

		// standindraw [off|once|hold|fade|reset]: culls the 3D of every friend's stand-in (once: of those standing now; hold: every frame), or
		// fades it out every frame (fade: a fade spot's path, counted only within 800 units), so the steps for a friend who is near
		// and not shown can be seen (StandInDraw.h: said, built again, placed again, placed plain, left, retried, capped); off
		// places fresh ones and forgets what was tried, the hourly budget kept; with no argument, the mode, the counts and each
		// friend's budget; reset (rig only) leaves every friend's watch as a load does, its budgets full.
		std::string StandInDrawTest(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			return RemotePlayers::SetDrawTest(args.empty() ? std::string_view{} : std::string_view{ args[0] });
		}

		// standinpass [on|off]: our player let through a friend's stand-in it is held by or that is put inside its body
		// (StandInPass.h; on by default), or never (off: as before, for a test); with no argument, the counts and each
		// friend's state (through and why, how long pushed, the controller's let-through flag, how far apart).
		std::string StandInPassTest(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			return RemotePlayers::SetPassTest(args.empty() ? std::string_view{} : std::string_view{ args[0] });
		}

		// standinfactions: the factions our player is in, and each friend's and their stand-in's (StandInFactions.h). Read only.
		std::string StandInFactionsCommand(std::string_view)
		{
			return RemotePlayers::DescribeFactions();
		}

		// lifts [on|off|reset]: a friend's press sends our lift to the floor theirs went to, and a friend on a lift's car is drawn on
		// our own car (Lifts.h, PlatformRide.h; on by default), or as before (off: for a test). Each starts the counts again, and
		// no argument only says them. rideGapMost: the furthest a stand-in stood above or below its place on our car, on or off.
		std::string LiftsTest(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			return Lifts::SetTest(args.empty() ? std::string_view{} : std::string_view{ args[0] });
		}

		// presspast [on|off]: our player's E on a friend's stand-in goes on to the door our look meant behind it (PressPast.h; on
		// by default), or does nothing (off: as before, for a test); with no argument, the mode and the counts.
		std::string PressPastTest(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			return Puppets::SetPressPast(args.empty() ? std::string_view{} : std::string_view{ args[0] });
		}

		// weapontail [on|off|bare]: puppets' updates end as Actor::Update does, so a weapon equipped drawn is shown and its
		// drawn action played once its subgraph has loaded (Puppets::FinishSubgraphSwitches; on by default), or not (off: as
		// before, for a test); bare: the tail with no holster-and-redraw after an equip (Puppets::RedrawWeapon does nothing)
		// and no ask again from DrawMatch (only the first ask for each state), for a rig step that changes weapons drawn and
		// fires, to see whether the tail alone keeps the weapon in hand. With no argument, the mode, the weapon and default
		// subgraph switches it finished, the calls that left one open and the asks bare skipped.
		std::string WeaponTailTest(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			return Puppets::SetWeaponTail(args.empty() ? std::string_view{} : std::string_view{ args[0] });
		}

		// ccflags <actorHex> [+bit|-bit]: an actor's character controller: its flags (hex), the bits set, its shape's radius
		// and height, and its body's collision layer and group; +bit or -bit sets or clears that flag bit first (0-31). For
		// reading what lets characters through one another (the engine's down start sets bit 27).
		std::string CharacterControllerFlags(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return "error: usage: ccflags <actorHex> [+bit|-bit]";
			}
			const auto process = actor->currentProcess;
			const auto controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
			if (!controller) {
				return std::format("{:08X}: no character controller", actor->GetFormID());
			}
			if (args.size() >= 2 && args[1].size() >= 2 && (args[1][0] == '+' || args[1][0] == '-')) {
				int bit = -1;
				const auto text = args[1].substr(1);
				std::from_chars(text.data(), text.data() + text.size(), bit);
				if (bit < 0 || bit > 31) {
					return "error: a bit is 0-31";
				}
				if (args[1][0] == '+') {
					controller->flags |= 1u << bit;
				} else {
					controller->flags &= ~(1u << bit);
				}
			}
			std::string bits;
			for (int i = 0; i < 32; ++i) {
				if (controller->flags & (1u << i)) {
					bits += std::format("{}{}", bits.empty() ? "" : ",", i);
				}
			}
			std::string out = std::format("{:08X}: flags={:08X} bits={} radius={:.1f} height={:.1f} state={}", actor->GetFormID(), controller->flags, bits.empty() ? "none" : bits,
				controller->radius * RE::HK_TO_BS_SCALE, controller->height * RE::HK_TO_BS_SCALE, static_cast<std::int32_t>(controller->context.m_currentState));
			if (const auto body = controller->GetBodyImpl()) {
				const RE::CFilter filter{ body->m_collisionFilterInfo };
				out += std::format(" layer={} group={} noCollision={}", static_cast<std::int32_t>(filter.GetCollisionLayer()), filter.GetSystemGroup(), filter.QNoCollision());
			} else {
				out += " body=none";
			}
			return out;
		}

		// paclimb <puppetHex> setup <frameHex> | start [ai] | out | getup | finish | [status] [ai]: the engine's own animated climb into a
		// power armor frame and out of it, a step at a time, on a puppet (`puppet` makes one; a friend's own stand-in is driven by
		// their status each frame): Equipment::ClimbSetUp and the rest say what each step is. setup: the frame as its current
		// furniture, its marker picked and the puppet put at the entry point. start: the furniture start, asked again until the
		// sit state leaves 0. out: the exit begun and stepped to state 5. getup: InitiateGetUpPackage. finish: the exit's finish,
		// once the get-up is done. With `ai` the engine's own update, AI and all, runs on it for 6 s (Puppets::AllowAI). Each
		// answers with the states; the log has every change of them (Equipment::ClimbFrame).
		std::string PaClimb(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor || actor->IsPlayerRef()) {
				return "error: usage: paclimb <puppetHex> setup <frameHex> | start | out | getup | finish | status [ai]";
			}
			const std::string_view what = args.size() > 1 ? std::string_view{ args[1] } : std::string_view{ "status" };
			const bool             ai = std::find(args.begin(), args.end(), "ai") != args.end();
			if (ai) {
				Puppets::AllowAI(actor, std::chrono::milliseconds(6000));
			}
			if (what == "setup") {
				const auto frame = args.size() > 2 ? LookupRef(args[2]) : nullptr;
				return frame ? Equipment::ClimbSetUp(actor, frame) : "error: usage: paclimb <puppetHex> setup <frameHex>";
			}
			if (what == "start") {
				return Equipment::ClimbStart(actor);
			}
			if (what == "out") {
				return Equipment::ClimbOutBegin(actor);
			}
			if (what == "getup") {
				return Equipment::ClimbGetUp(actor);
			}
			if (what == "finish") {
				return Equipment::ClimbOutFinish(actor);
			}
			return Equipment::ClimbStatus(actor);
		}

		// seat <actorHex> <furnitureHex> [snap|activate] [ai] | seat <actorHex> stand|hold|free: sends a puppet (a stand-in, or an
		// actor `puppet` made one) into furniture the way a friend's stand-in is sent (Puppets::Enter), stands it up
		// (Puppets::StandUp), or holds or frees it by hand; then what the puppet's furniture state is. A friend's own stand-in
		// is also driven by their status each frame, so try it on another puppet, or on theirs while they use no furniture (it
		// is stood up again the moment it is in, which the log says: "stood up out of furniture"). With `ai` the engine's own
		// update, AI and all, runs on it for StandInSeat::ENTRY_WAIT after the ask (Puppets::AllowAI, as a stand-in climbing
		// into power armor is given): the look at whether work furniture, which takes no stand-in, takes one whose AI runs.
		std::string Seat(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor || !Puppets::IsRegistered(actor) || args.size() < 2) {
				return "error: usage: seat <puppetHex> <furnitureHex> [snap|activate] [ai] | seat <puppetHex> stand|hold|free";
			}
			if (args[1] == "stand") {
				Puppets::StandUp(actor);
			} else if (args[1] == "hold" || args[1] == "free") {
				Puppets::Hold(actor, args[1] == "hold");
			} else {
				const auto furniture = LookupRef(args[1]);
				if (!furniture) {
					return "error: no such furniture reference";
				}
				const auto has = [&](std::string_view a_word) { return std::find(args.begin() + 2, args.end(), a_word) != args.end(); };
				const bool ai = has("ai");
				const auto way = has("activate") ? Puppets::Entry::kActivate : Puppets::Entry::kSnap;
				if (!Puppets::Enter(actor, furniture, way)) {
					return "error: refused at once (no 3D, no free place, or activation is only for plain furniture)";
				}
				if (ai) {
					Puppets::AllowAI(actor, std::chrono::duration_cast<std::chrono::milliseconds>(StandInSeat::ENTRY_WAIT));
				}
			}
			return Puppets::Describe(actor);
		}

		// rideseat <riderHex> <birdHex> <seat> [engine|fixed] | rideseat <riderHex> [reset] | rideseat <riderHex> out: puts a puppet in
		// a vertibird's seat (gunner, pilot, copilot, passenger, slot1, slot2) as a friend's stand-in is (Rides), by the engine's
		// passenger path alone or its controller alone, or says how well it sits: how far off its seat it was drawn each frame.
		std::string RideSeat(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			const auto rider = ref ? ref->As<RE::Actor>() : nullptr;
			if (!rider) {
				return "error: usage: rideseat <riderHex> <birdHex> <seat> [engine|fixed] | rideseat <riderHex> [reset|out]";
			}
			if (args.size() == 1 || args[1] == "reset") {
				return Rides::DescribeRider(rider, args.size() > 1);
			}
			if (args[1] == "out" && rider == RE::PlayerCharacter::GetSingleton()) {  // set-up: off at once, as before a move
				return std::format("off={}", Rides::GetOurPlayerOff());
			}
			if (!Puppets::IsRegistered(rider)) {
				return "error: only a puppet";
			}
			if (args[1] == "out") {
				return Rides::Dev(rider, nullptr, "out", "");
			}
			const auto bird = LookupRef(args[1]);
			return Rides::Dev(rider, bird ? bird->As<RE::Actor>() : nullptr, args.size() > 2 ? args[2] : "passenger", args.size() > 3 ? args[3] : "");
		}

		// lounger: each memory lounger's way in as MemoryLounger sees it (the sit and seated stages, the sit stage's layer, our
		// player in furniture, stuck or not, the lounger) and what its guard asked (seats, the give-back).
		std::string Lounger(std::string_view)
		{
			return MemoryLounger::Describe();
		}

		// benchwatch: our player's ways into crafting benches since the game started, by how each ended (the menu, or why
		// none came), and the last one (BenchWatch).
		std::string BenchWatchCommand(std::string_view)
		{
			return BenchWatch::Describe();
		}

		// pathto <actorHex> <refHex> [speed 0-1]: the actor walks (0) or runs (1, the default) to the reference on its own AI,
		// by Papyrus Actor.PathToReference (latent: the VM runs it until the actor arrives or gives up). For the rig: a
		// companion recruited by console never follows its player, so a run of theirs is asked for this way.
		std::string PathTo(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.size() >= 2 ? LookupRef(args[0]) : nullptr;
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			const auto target = args.size() >= 2 ? LookupRef(args[1]) : nullptr;
			if (!actor || !target || actor->IsPlayerRef()) {
				return "error: usage: pathto <actorHex> <refHex> [speed 0-1] (not the player)";
			}
			const float speed = args.size() > 2 ? std::clamp(ParseFloat(args[2]).value_or(1.0f), 0.0f, 1.0f) : 1.0f;
			const auto  self = Papyrus::BoundObject(actor, "Actor", true);
			const auto  to = Papyrus::BoundObject(target, "ObjectReference", true);
			const bool  asked = self && to && Papyrus::CallOn(self, "PathToReference", [&](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
				a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 2 };
				a_out[0] = to;
				a_out[1] = speed;
			});
			if (!asked) {
				return "error: could not ask (no script object)";
			}
			return std::format("asked: {:08X} paths to {:08X} at speed {:.2f}, {:.0f} units away", actor->GetFormID(), target->GetFormID(), speed,
				actor->data.location.GetDistance(target->data.location));
		}

		// companions: what the Followers quest's aliases hold, whose the server says each is, and what waits (Companions.cpp).
		std::string CompanionsCommand(std::string_view)
		{
			return Companions::List();
		}

		// attacks: the settlement attack quests running here (a mirror of the host's or our own), what the host's game said
		// of their settlements, and the host's live attacks (SettlementAttacks.cpp).
		std::string AttacksCommand(std::string_view)
		{
			return SettlementAttacks::List();
		}

		// scriptping [n] [ms] | status | stop: times the script VM's answer as a script sees it. Every ms (at least one
		// frame) a call of Utility.GetCurrentRealTime is dispatched with a callback; the round trip from the dispatch to
		// the callback (steady clock, on our side) is logged per ping with the copies of workshop pieces made by then, so
		// a rig run lines the delay up with the copies coming in. Diagnostic only: nothing of the game's own paths.
		struct ScriptPing
		{
			bool                                  active = false;
			std::uint32_t                         left = 0;
			std::chrono::milliseconds             every{ 250 };
			std::chrono::steady_clock::time_point next{};
			std::uint32_t                         seq = 0;
			std::atomic<std::uint32_t>            answered{ 0 };
			std::atomic<std::uint32_t>            cancelled{ 0 };
			std::atomic<std::uint32_t>            maxMicros{ 0 };
			std::atomic<std::uint64_t>            sumMicros{ 0 };
		};
		ScriptPing scriptPing;

		class PingAnswer final :
			public RE::BSScript::IStackCallbackFunctor
		{
		public:
			PingAnswer(std::uint32_t a_seq, std::uint32_t a_copies) :
				seq(a_seq), copies(a_copies), sent(std::chrono::steady_clock::now())
			{}

			void CallQueued() override {}
			void CallCanceled() override
			{
				if (!given.exchange(true)) {
					++scriptPing.cancelled;
					REX::INFO("DevCommands: scriptping {} (copies {} at the send) cancelled by the VM", seq, copies);
				}
			}
			void StartMultiDispatch() override {}
			void EndMultiDispatch() override {}
			void operator()(RE::BSScript::Variable) override
			{
				if (given.exchange(true)) {
					return;
				}
				const auto micros = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - sent).count());
				++scriptPing.answered;
				scriptPing.sumMicros += micros;
				auto seen = scriptPing.maxMicros.load();
				while (micros > seen && !scriptPing.maxMicros.compare_exchange_weak(seen, micros)) {}
				REX::INFO("DevCommands: scriptping {} (copies {} at the send) answered in {:.1f} ms", seq, copies, micros / 1000.0);
			}

		private:
			std::uint32_t                         seq;
			std::uint32_t                         copies;
			std::chrono::steady_clock::time_point sent;
			std::atomic<bool>                     given{ false };
		};

		bool ParseCount(std::string_view a_text, std::uint32_t& a_out)
		{
			const auto [end, ec] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), a_out);
			return ec == std::errc{} && end == a_text.data() + a_text.size();
		}

		void ScriptPingFrame()
		{
			auto& p = scriptPing;
			if (!p.active || std::chrono::steady_clock::now() < p.next) {
				return;
			}
			p.next = std::chrono::steady_clock::now() + p.every;
			const auto seq = ++p.seq;
			const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> answer{ new PingAnswer(seq, WorkshopSync::CopiesMade()) };
			if (!Papyrus::CallStatic("Utility", "GetCurrentRealTime", [](RE::BSScrapArray<RE::BSScript::Variable>&) {}, answer)) {
				REX::WARN("DevCommands: scriptping {} not dispatched (no VM)", seq);
			}
			if (p.left != 0 && --p.left == 0) {
				p.active = false;
			}
		}

		std::string ScriptPingCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			auto& p = scriptPing;
			const auto status = [&] {
				const auto answered = p.answered.load();
				return std::format("scriptping: active={} sent={} answered={} cancelled={} maxMs={:.1f} meanMs={:.1f} copies={}", p.active, p.seq, answered, p.cancelled.load(),
					p.maxMicros.load() / 1000.0, answered ? p.sumMicros.load() / 1000.0 / answered : 0.0, WorkshopSync::CopiesMade());
			};
			if (!args.empty() && args[0] == "status") {
				return status();
			}
			if (!args.empty() && args[0] == "stop") {
				p.active = false;
				return status();
			}
			std::uint32_t n = 240;
			std::uint32_t ms = 250;
			if (args.size() > 0 && !ParseCount(args[0], n)) {
				return "error: usage: scriptping [n] [ms] | status | stop (n 0 = until stop)";
			}
			if (args.size() > 1 && (!ParseCount(args[1], ms) || ms == 0)) {
				return "error: usage: scriptping [n] [ms] | status | stop (n 0 = until stop)";
			}
			p.seq = 0;
			p.answered = 0;
			p.cancelled = 0;
			p.maxMicros = 0;
			p.sumMicros = 0;
			p.left = n;
			p.every = std::chrono::milliseconds{ ms };
			p.next = std::chrono::steady_clock::now();
			p.active = true;
			return std::format("scriptping: {} pings {} ms apart started", n == 0 ? std::string{ "endless" } : std::to_string(n), ms);
		}

		// papyrus <refHex> <Script> <Function> [bool...]: calls a Papyrus method with bool args.
		std::string CallPapyrus(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			if (!ref || args.size() < 3) {
				return "error: usage: papyrus <refHex> <Script> <Function> [0|1 ...]";
			}

			std::vector<char> bools;
			for (std::size_t i = 3; i < args.size(); ++i) {
				bools.push_back(args[i] == "1" || args[i] == "true");
			}

			if (bools.size() > 2) {
				return "error: at most 2 bool arguments";
			}

			// Names that end: the game's string is made from the pointer alone, so a word of the line would run on to the line's
			// end ("Actor IsDisabled").
			const std::string script{ args[1] }, function{ args[2] };
			// The handle type must match the object's real script type.
			const auto call = [&](auto* a_object) {
				switch (bools.size()) {
				case 0:
					return Papyrus::CallMethod(a_object, script, function, true);
				case 1:
					return Papyrus::CallMethod(a_object, script, function, true, static_cast<bool>(bools[0]));
				default:
					return Papyrus::CallMethod(a_object, script, function, true, static_cast<bool>(bools[0]), static_cast<bool>(bools[1]));
				}
			};

			const auto actor = ref->As<RE::Actor>();
			const bool ok = actor ? call(actor) : call(ref);
			return ok ? "dispatched" : "error: dispatch failed";
		}

		// flags <refHex> [ni|bool|more] [set|clear] [maskHex]: reads or edits actor flag words.
		std::string Flags(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return "error: usage: flags <actorRefHex> [ni|bool|more set|clear maskHex]";
			}

			if (args.size() >= 4) {
				const auto mask = ParseHex(args[3]);
				if (!mask) {
					return "error: bad mask";
				}
				std::uint32_t* word = nullptr;
				if (args[1] == "ni") {
					word = &actor->niFlags.flags;
				} else if (args[1] == "bool") {
					word = reinterpret_cast<std::uint32_t*>(&actor->boolFlags);
				} else if (args[1] == "more") {
					word = &actor->moreFlags;
				} else {
					return "error: field must be ni, bool or more";
				}
				*word = args[2] == "set" ? (*word | *mask) : (*word & ~*mask);
			}

			const auto values = RE::ActorValue::GetSingleton();
			const float health = values && values->health ? static_cast<RE::ActorValueOwner*>(actor)->GetActorValue(*values->health) : -1.0f;
			return std::format("niFlags={:08X} boolFlags={:08X} moreFlags={:08X} lifeState={} health={:.1f} dead={}",
				actor->niFlags.flags, actor->boolFlags.underlying(), actor->moreFlags,
				static_cast<std::uint32_t>(static_cast<RE::ActorState&>(*actor).lifeState), health, actor->IsDead(false));
		}

		// remove <refHex>: disables and deletes a reference we spawned.
		// facemask <bits>: which pieces of a friend's face to apply (see Face::SetParts), then rebuilds the stand-ins.
		std::string FaceMask(std::string_view a_args)
		{
			const auto mask = ParseHex(a_args);
			if (!mask) {
				return "error: usage: facemask <hexBits> (1 head parts, 2 hair, 4 body, 8 sliders, 10 bones, 20 tints, 40 body tint)";
			}
			Face::SetParts(*mask);
			RemotePlayers::RebuildFaces();
			return std::format("faces rebuilt with mask {:X}", *mask);
		}

		// looks <playerId>: what LooksMenu sliders and overlays were set on a friend's stand-in (and refused, their overlay
		// mod missing here) and the skin it wears; what LooksMenu holds for it is asked for and goes to the log.
		std::string Looks(std::string_view a_args)
		{
			std::uint32_t player = 0;
			const auto    end = a_args.data() + a_args.size();
			if (a_args.empty() || std::from_chars(a_args.data(), end, player).ptr != end) {
				return "error: usage: looks <playerId>";
			}
			const auto actor = SaveGuard::LookUp<RE::Actor>(RemotePlayers::ActorIdOf(player));
			return actor ? LooksMenu::Look(actor) : std::format("error: player {} has no stand-in here now", player);
		}

		// friendlight <hex>: the light form placed at a friend's stand-in while their Pip-Boy light is on.
		std::string FriendLight(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			if (!id) {
				return "error: usage: friendlight <formHex>";
			}
			RemotePlayers::SetLightForm(*id);
			return std::format("friend light form {:08X}", *id);
		}

		// wsreport <refHex> [workshopHex] [scrap] | place <baseHex> <workshopHex> [scrap|quiet]: reports a reference (or a
		// new one of that base, put a step in front of the player) as if just placed (or scrapped) in workshop mode.
		// A new one needs its workbench: the others' games place a copy only once its workbench is loaded there. "quiet" only
		// makes the reference and prints it, for wsfinish to place it with the engine's own steps (the rig's stand-in for a
		// build in workshop mode: the budget, the scripts and the placed event as the engine does them). A new container is
		// emptied, as workshop mode empties what it builds before it says it is placed.
		std::string WsReport(std::string_view a_args)
		{
			auto args = SplitArgs(a_args);
			RE::TESObjectREFR* ref = nullptr;
			const bool quiet = args.size() >= 4 && args[0] == "place" && args[3] == "quiet";
			if (args.size() >= 2 && args[0] == "place") {
				const auto baseId = ParseHex(args[1]);
				const auto base = baseId ? RE::TESForm::GetFormByID<RE::TESBoundObject>(*baseId) : nullptr;
				const auto player = RE::PlayerCharacter::GetSingleton();
				const auto cell = player ? player->GetParentCell() : nullptr;
				if (!base || !cell) {
					return "error: no such base form, or not in game";
				}
				if (args.size() < 3 || !LookupRef(args[2])) {
					return "error: usage: wsreport place <baseHex> <workshopHex> [scrap]";
				}
				RE::NEW_REFR_DATA data;
				data.location = player->data.location;
				data.location.x += 120.0f * std::sin(player->data.angle.z);
				data.location.y += 120.0f * std::cos(player->data.angle.z);
				data.object = base;
				data.interior = cell->IsInterior() ? cell : nullptr;
				data.world = cell->IsInterior() ? nullptr : cell->worldSpace;
				data.clearStillLoadingFlag = true;
				ref = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(data).get().get();
				if (ref) {
					WorkshopSync::EmptyAsBuilt(*ref);
				}
				args.erase(args.begin(), args.begin() + 2);
			} else {
				ref = args.empty() ? nullptr : LookupRef(args[0]);
				if (!args.empty()) {
					args.erase(args.begin());
				}
			}
			if (!ref) {
				return "error: usage: wsreport <refHex> [workshopHex] [scrap|quiet] | place <baseHex> <workshopHex> [scrap|quiet]";
			}
			if (quiet) {
				return std::format("placed {:08X} (not reported)", ref->GetFormID());
			}
			const auto workshop = !args.empty() && args[0] != "scrap" ? LookupRef(args[0]) : nullptr;
			const bool scrap = !args.empty() && args.back() == "scrap";
			WorkshopSync::Report(ref, workshop, scrap ? Protocol::WorkshopOp::kScrapped : Protocol::WorkshopOp::kPlaced);
			return std::format("reported {:08X} ({})", ref->GetFormID(), scrap ? "scrapped" : "placed");
		}

		// wswire <fromHex> <toHex>: a wire strung from one reference to the other as the game strings one: a wire
		// reference made at the first, its ends connected (SplineUtils::ConnectSpline), the connection added to the
		// first one's workbench's power grid (Workshop::ExtraData::AddConnection, 2194998, as F4SE's AttachWire
		// does), and the wire made one of the workbench's items. For the rig, whose scripts can't aim workshop
		// mode's wiring; the wire is reported like a placed one with wsreport.
		std::string WsWire(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto from = args.size() == 2 ? LookupRef(args[0]) : nullptr;
			const auto to = args.size() == 2 ? LookupRef(args[1]) : nullptr;
			if (!from || !to || from == to) {
				return "error: usage: wswire <fromHex> <toHex>";
			}
			// Under the shared workshop's rule, a wire between two copies of the host's pieces is asked of the host, as workshop
			// mode's wiring is (SharedWorkshop.h): no wire of ours.
			if (const auto asked = WorkshopSync::RequestWireForDev(from, to)) {
				return *asked;
			}
			const auto keyword = RE::TESForm::GetFormByID<RE::BGSKeyword>(0x00054BA6);  // WorkshopItemKeyword
			const auto bench = keyword ? LinkedTargets::Linked(*from, keyword) : nullptr;
			const auto data = bench && bench->extraList ? bench->extraList->GetByType<RE::Workshop::ExtraData>() : nullptr;
			const auto spline = RE::TESForm::GetFormByID<RE::TESBoundObject>(0x0001D971);  // the workshop's power wire
			if (!data || !spline) {
				return "error: the first reference isn't one of a workbench's items (with its workshop data)";
			}
			// Workshop::ExtraData::AddConnection, 1.11.240's (old-gen and next-gen not read yet).
			constexpr REL::ID ADD_CONNECTION{ 0, 0, 2194998 };
			if (!Runtime::Has(ADD_CONNECTION)) {
				return "error: the workshop's wire connection is not known on " + Runtime::Describe();
			}
			RE::NEW_REFR_DATA place;
			place.location = from->data.location;
			place.direction = from->data.angle;
			place.object = spline;
			const auto cell = from->GetParentCell();
			place.interior = cell && cell->IsInterior() ? cell : nullptr;
			place.world = cell && !cell->IsInterior() ? cell->worldSpace : nullptr;
			place.clearStillLoadingFlag = true;
			const auto wire = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(place).get();
			if (!wire) {
				return "error: no wire made";
			}
			using add_t = void (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&, RE::TESObjectREFR&, RE::TESObjectREFR*);
			static Runtime::Relocation<add_t> addConnection{ ADD_CONNECTION };
			RE::SplineUtils::ConnectSpline(from, 0, to, 0, wire.get());
			// Its shape, as the workshop's own wiring gives it (+38DB50): ConnectSpline only links the ends, and a wire whose 3D
			// loaded before the links had none ever (no geometry, bound radius 0).
			const bool checked = WorkshopSync::ShapeWireForDev(*wire, *from, *to);
			addConnection(data, *from, *to, wire.get());
			// The radiator half of the engine's own wiring (a pylon's receivers in range gathered), as the host's wire for a
			// friend runs it: so the rig's host-side wire powers what the player's own would.
			const auto radiators = WorkshopSync::GatherAtRadiatorsForDev(*from, *to, *bench);
			wire->SetLinkedRef(bench, keyword);
			if (const auto tasks = RE::TaskQueueInterface::GetSingleton()) {
				tasks->QueueRebuildBendableSpline(*wire, false, nullptr);
			}
			return std::format("wire {:08X} (shaped{}; radiators: {})", wire->GetFormID(), checked ? "" : ", the workshop's wire check says no", radiators);
		}

		// wsres: a friend's pieces counted in our settlements (WorkshopResources). wsres av <refHex>: the reference's settlement
		// values (value, base, modifiers); wsres mod <refHex> <av> base|perm|temp|damage <delta>; wsres pip [text]: the Pip-Boy's
		// workshop data; wsres find <text>: buildable objects by name; wsres can <refHex>: the engine's CanProduceForWorkshop
		// on a piece; wsres sum <benchHex>: a workbench's pieces summed as its recount sums them; wsres state: the mirror;
		// wsres counted <refHex>: every figure the recount goes through that isn't 0, the population among them; wsres people
		// <benchHex>: the actors linked to the workbench, disabled or not, ours or copies. Read only, both.
		std::string WsRes(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() == 2 && args[0] == "av") {
				return WorkshopResources::DescribeValues(LookupRef(args[1]));
			}
			if (args.size() == 5 && args[0] == "mod") {
				const auto delta = ParseFloat(args[4]);
				if (!delta) {
					return "error: bad delta";
				}
				return WorkshopResources::ModValue(LookupRef(args[1]), args[2], args[3], *delta);
			}
			if (!args.empty() && args[0] == "pip") {
				return WorkshopResources::DescribePipboy(args.size() > 1 ? args[1] : std::string_view{});
			}
			if (args.size() >= 2 && args[0] == "find") {
				return WorkshopResources::FindBuildable(a_args.substr(a_args.find(args[1])));
			}
			if (args.size() == 2 && args[0] == "can") {
				return WorkshopResources::DescribeProduce(LookupRef(args[1]));
			}
			if (args.size() == 2 && args[0] == "sum") {
				return WorkshopResources::SumPieces(LookupRef(args[1]));
			}
			if (args.size() == 2 && args[0] == "counted") {
				return WorkshopResources::DescribeCounted(LookupRef(args[1]));
			}
			if (args.size() == 2 && args[0] == "people") {
				return WorkshopResources::DescribePeople(LookupRef(args[1]));
			}
			if (args.size() == 1 && args[0] == "state") {
				return WorkshopSync::DescribeResources();
			}
			return "error: usage: wsres av <refHex> | mod <refHex> <av> base|perm|temp|damage <delta> | pip [text] | find <text> | can <refHex> | sum <benchHex> | counted <refHex> | people <benchHex> | state";
		}

		// wsnumbers [<benchHex>]: the host's settlement figures (WorkshopNumbers.h): the counters, and the figures at the
		// workbench (none given: the one workshop mode is open at) as key=value; the host's game prints what it tells, a
		// friend's what it heard, both what their own world's workbench counts (own...). wsnumbers bar on|off: a friend's
		// workshop bar shows the host's figures, or asks the engine as if unpatched.
		std::string WsNumbers(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() == 2 && args[0] == "bar" && (args[1] == "on" || args[1] == "off")) {
				WorkshopSync::SetBarForDev(args[1] == "on");
				return WorkshopSync::DescribeNumbers(nullptr);
			}
			if (args.empty()) {
				return WorkshopSync::DescribeNumbers(nullptr);
			}
			if (args.size() == 1) {
				if (const auto ref = LookupRef(args[0])) {
					return WorkshopSync::DescribeNumbers(ref);
				}
			}
			return "error: usage: wsnumbers [<benchHex>] | bar on|off";
		}

		// wsracks <refHex>: one of our armor racks, and why friends are told or not told what it wears (WorkshopSync::DescribeRack).
		std::string WsRacks(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			return WorkshopSync::DescribeRack(args.size() == 1 ? LookupRef(args[0]) : nullptr);
		}

		// wsputaway: what is put away of our own pieces at the host's settlements. wsputaway <refHex> cull|collision|both|off: one
		// reference hidden or shown by hand (the experiment: what a hidden generator, lamp or table does). wsputaway near
		// <benchHex> [radius]: what would be hidden of the settlement's own things there had a friend scrapped them.
		std::string WsPutAway(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty()) {
				return WorkshopSync::DescribePutAway();
			}
			if (args[0] == "near") {
				const auto radius = args.size() == 3 ? ParseFloat(args[2]) : std::optional<float>{ 4000.0f };
				if (args.size() < 2 || args.size() > 3 || !radius || *radius <= 0.0f) {
					return "error: usage: wsputaway near <benchHex> [radius]";
				}
				return WorkshopSync::DescribeClearable(LookupRef(args[1]), *radius);
			}
			const auto ref = LookupRef(args[0]);
			if (!ref || args.size() > 2) {
				return "error: usage: wsputaway [<refHex> [cull|collision|both|off]] | near <benchHex> [radius]";
			}
			return WorkshopSync::PutAwayByHand(ref, args.size() == 2 ? args[1] : std::string_view{ "status" });
		}

		// wsinfo <refHex>: what the reference is to the workshop (see WorkshopSync::DescribeRef).
		std::string WsInfo(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			return ref ? WorkshopSync::DescribeRef(ref) : "error: usage: wsinfo <refHex>";
		}

		// wslink <refHex> <benchHex>: links the reference to the workbench as one of its workshop items, as workshop mode's
		// build does (so a console-placed piece passes for one built here: two saves that share a past hold the same).
		std::string WsLink(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.size() == 2 ? LookupRef(args[0]) : nullptr;
			const auto bench = args.size() == 2 ? LookupRef(args[1]) : nullptr;
			const auto keyword = RE::TESForm::GetFormByID<RE::BGSKeyword>(0x00054BA6);  // WorkshopItemKeyword
			if (!ref || !bench || !keyword || !WorkshopSync::IsWorkbenchAnchor(bench)) {
				return "error: usage: wslink <refHex> <benchHex> (a workbench)";
			}
			ref->SetLinkedRef(bench, keyword);
			return WorkshopSync::DescribeRef(ref);
		}

		// wsunlink <refHex>: takes only the workshop item link off the reference, as the pieces of issue 1458 stood (built, in
		// place, and tied to no workbench), and says which workbench the engine named before and now. A second call reads
		// whether it is still loose. For the rig: nothing of ours leaves a piece so (Unbuild takes the location's part off too).
		std::string WsUnlink(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			const auto keyword = RE::TESForm::GetFormByID<RE::BGSKeyword>(0x00054BA6);  // WorkshopItemKeyword
			if (!ref || !keyword) {
				return "error: usage: wsunlink <refHex>";
			}
			const auto named = [&] {
				const auto bench = LinkedTargets::Linked(*ref, keyword);
				return bench ? bench->GetFormID() : 0u;
			};
			const auto before = named();
			ref->SetLinkedRef(nullptr, keyword);
			return std::format("bench before={:08X} now={:08X} | {}", before, named(), WorkshopSync::DescribeRef(ref));
		}

		// wsbenches [refHex]: the workbenches the host's walk for scrapped junk found (or this one), and
		// whether you stand in each one's build area; for any other reference, what the walk makes of it.
		std::string WsBenches(std::string_view a_args)
		{
			const auto ref = a_args.empty() ? nullptr : LookupRef(a_args);
			if (!a_args.empty() && !ref) {
				return "error: no such reference";
			}
			return WorkshopSync::DescribeBenches(ref);
		}

		// wsgrid [benchHex]: the power grids of this workbench (or every one seen), and any friend's copy or deleted
		// reference they name.
		std::string WsGrid(std::string_view a_args)
		{
			const auto ref = a_args.empty() ? nullptr : LookupRef(a_args);
			if (!a_args.empty() && !ref) {
				return "error: no such reference";
			}
			return WorkshopSync::DescribeGrids(ref);
		}

		// wspower: settlement power across games. wspower block on|off: whether friends' copies are kept out of workshop
		// mode's reach (off: to try the repair); wspower audit: look for copies on our grids now; wspower copies: each copy and whose piece it is; wspower show <refHex>
		// on|off: show the reference powered or not, as a friend's copy is shown; wspower want <builderId> <theirRef> on|off: what their game said
		// of the piece, as the relay says it (the copy is then shown so, and unpowered for a save).
		std::string WsPower(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty()) {
				return WorkshopSync::DescribePower();
			}
			if (args[0] == "block" && args.size() == 2 && (args[1] == "on" || args[1] == "off")) {
				WorkshopSync::SetBlockCopies(args[1] == "on");
				return WorkshopSync::DescribePower();
			}
			if (args[0] == "copies" && args.size() == 1) {
				return WorkshopSync::DescribeCopies();
			}
			if (args[0] == "hushlog" && args.size() == 2 && (args[1] == "on" || args[1] == "off")) {
				return WorkshopSync::SetHushLogForDev(args[1] == "on");
			}
			if (args[0] == "audit" && args.size() == 1) {
				return WorkshopSync::AuditNow();
			}
			if (args[0] == "show" && args.size() == 3 && (args[2] == "on" || args[2] == "off")) {
				const auto ref = LookupRef(args[1]);
				if (!ref) {
					return "error: no such reference";
				}
				return WorkshopSync::ShowPoweredForDev(ref, args[2] == "on") ? "ok" : "rejected";
			}
			if (args[0] == "want" && args.size() == 4 && (args[3] == "on" || args[3] == "off")) {
				const auto player = ParseHex(args[1]);
				const auto theirRef = ParseHex(args[2]);
				if (!player || !theirRef) {
					return "error: usage: wspower want <builderIdHex> <theirRefHex> on|off";
				}
				return WorkshopSync::SetPowerWantForDev(*player, *theirRef, args[3] == "on") ? "ok" : "error: too many pieces kept";
			}
			return "error: usage: wspower [block on|off | audit | copies | hushlog on|off | show <refHex> on|off | want <builderIdHex> <theirRefHex> on|off]";
		}

		// wsuse: using what someone built across games (BuiltUse.h). No argument: the counters. wsuse <refHex>: what a reference
		// is to it (its use, whether it's a switch, its open state, and a copy's key and wants or our piece's power).
		// wsuse copy <theirRefHex>: our copy of a piece by its builder's reference ID.
		std::string WsUse(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty()) {
				return WorkshopSync::DescribeBuiltUse();
			}
			if (args[0] == "copy" && args.size() == 2) {
				const auto theirRef = ParseHex(args[1]);
				return theirRef ? WorkshopSync::FindCopyForDev(*theirRef) : "error: usage: wsuse copy <theirRefHex>";
			}
			if (args.size() == 1) {
				return WorkshopSync::DescribeBuiltUseOf(LookupRef(args[0]));
			}
			return "error: usage: wsuse [<refHex> | copy <theirRefHex>]";
		}

		// wsdamage: settlement pieces' damage across games (WorkshopDamage.h). No argument: the counters. wsdamage <refHex>:
		// one reference's damage here, and what is said of it (a piece of ours) or wanted of it (a copy). wsdamage mirror
		// on|off: the mirror's kill switch (off: copies are left as this game has them). wsdamage wreck <refHex>: a piece of
		// ours left destroyed, as the engine's damage leaves one, without the damage (for a test that can't shoot it down).
		// wsdamage repairs on|off: the host's side refuses friends' repairs (off), as with bSharedWorkshopEdit off. wsdamage
		// cost <refHex>: what a piece of ours costs to repair, each line as <count>x<component>/<its loose item>, and whether
		// its workbench can pay it.
		std::string WsDamage(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty()) {
				return WorkshopSync::DescribeDamage();
			}
			if (args[0] == "mirror" && args.size() == 2 && (args[1] == "on" || args[1] == "off")) {
				WorkshopSync::SetDamageMirrorForDev(args[1] == "on");
				return WorkshopSync::DescribeDamage();
			}
			if (args[0] == "repairs" && args.size() == 2 && (args[1] == "on" || args[1] == "off")) {
				WorkshopSync::SetRepairsForDev(args[1] == "on");
				return WorkshopSync::DescribeDamage();
			}
			if (args[0] == "wreck" && args.size() == 2) {
				return WorkshopSync::WreckForDev(LookupRef(args[1]));
			}
			if (args[0] == "cost" && args.size() == 2) {
				return WorkshopSync::RepairCostForDev(LookupRef(args[1]));
			}
			if (args.size() == 1) {
				return WorkshopSync::DescribeDamageOf(LookupRef(args[0]));
			}
			return "error: usage: wsdamage [<refHex> | mirror on|off | repairs on|off | wreck <refHex> | cost <refHex>]";
		}

		// wsfinish <refHex> <benchHex>: the shared workshop's finish (SharedWorkshop::FINISH_STEPS, the engine's own placement steps)
		// run now on a reference of ours (a console-placed piece) as one of the workbench's pieces: linked, budgeted, static,
		// snapped, wireless, terminals, navmesh, power and resources recounted, and the placed event (our sink reports it). For the
		// rig's probe of the host's side without a friend's request.
		std::string WsFinish(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.size() == 2 ? LookupRef(args[0]) : nullptr;
			const auto bench = args.size() == 2 ? LookupRef(args[1]) : nullptr;
			if (!ref || !bench || !WorkshopSync::IsWorkbenchAnchor(bench)) {
				return "error: usage: wsfinish <refHex> <benchHex> (a workbench)";
			}
			return WorkshopSync::FinishForDev(ref, bench);
		}

		// wsscrap <refHex> [engine]: a piece of ours scrapped as the engine's scrap does, short of the yield (the rig's cleanup of
		// test pieces: off the grids, links, budget and workbench, told to the workshop scripts, reported for the friends' copies,
		// deleted); with "engine", the engine's own scrap (Workshop::ScrapReference inside the bench and budget scopes, the yield
		// into the workbench), the way a friend's scrap request is served: its probe outside workshop mode.
		std::string WsScrap(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			if (!ref || args.size() > 2 || (args.size() == 2 && args[1] != "engine")) {
				return "error: usage: wsscrap <refHex> [engine]";
			}
			return WorkshopSync::ScrapForDev(ref, args.size() == 2);
		}

		// wsstore <refHex>: a piece of ours stored with the engine's own store (Workshop::DestroyItem with its store flag inside the
		// bench and budget scopes: into the workbench's stored list), the way a friend's store request is served: its probe outside
		// workshop mode.
		std::string WsStore(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			return ref ? WorkshopSync::StoreForDev(ref) : "error: usage: wsstore <refHex>";
		}

		// wsmove <refHex> <x> <y> <z> <headingDeg>: a move without the engine's grab (the heading in degrees, as refinfo's rz).
		// On our copy of the host's piece: the copy put there and its move asked of the host (a friend's side of a drop). On a
		// piece of ours: moved with the steps a friend's request runs, refused as that request would be (the host's probe).
		std::string WsMove(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.size() == 5 ? LookupRef(args[0]) : nullptr;
			const auto x = ref ? ParseFloat(args[1]) : std::nullopt;
			const auto y = ref ? ParseFloat(args[2]) : std::nullopt;
			const auto z = ref ? ParseFloat(args[3]) : std::nullopt;
			const auto heading = ref ? ParseFloat(args[4]) : std::nullopt;
			if (!ref || !x || !y || !z || !heading) {
				return "error: usage: wsmove <refHex> <x> <y> <z> <headingDeg>";
			}
			return WorkshopSync::MoveForDev(ref, { *x, *y, *z }, *heading / TO_DEGREES);
		}

		// wsstack <childHex> <parentHex>: the child linked to the parent as a piece stacked on it (what the engine's placement does for a
		// floor under a wall); the rig has no placement that stacks.
		std::string WsStack(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto child = args.size() == 2 ? LookupRef(args[0]) : nullptr;
			const auto parent = args.size() == 2 ? LookupRef(args[1]) : nullptr;
			return child && parent ? WorkshopSync::StackForDev(child, parent) : "error: usage: wsstack <childHex> <parentHex>";
		}

		// wsstored <benchHex> [use <refHex>]: the workbench's stored list (each base and its count); "use <ref>" takes one of that
		// reference's base off the list as placing a stored piece does (the rig's stand-in for the host placing a stored piece back).
		std::string WsStored(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto bench = args.empty() ? nullptr : LookupRef(args[0]);
			const auto use = args.size() == 3 && args[1] == "use" ? LookupRef(args[2]) : nullptr;
			if (!bench || (args.size() != 1 && (args.size() != 3 || !use))) {
				return "error: usage: wsstored <benchHex> [use <refHex>]";
			}
			return WorkshopSync::StoredForDev(bench, use);
		}

		// wsmode [on|off|host]: the shared workshop forced on or off in this game (host: back to the host's rule), and its state
		// (SharedWorkshop.h: requests, answers, pending pieces, the workbenches the answers taught). wsmode hold|serve, on the
		// host's game: its friends' requests are taken but not made or answered until serve (the rig's save in the pending
		// window: the friend's piece pending for as long as the check needs; a friend's request unanswered for
		// SharedWorkshop::ANSWER_WAIT is taken as refused there). wsmode lose: builds and wires made, their answers never sent
		// (a lost answer) until serve. Leaving the session serves again. wsmode pick [<refHex>|off]:
		// workshop mode's general pick, its last run (the ray, each hit and what the pick made of it) and where the watched piece
		// stands from it; with a reference, that piece watched (each change of what the pick hits logged), off to stop.
		std::string WsMode(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			// wsmode scraptest <refHex>: the engine's scrap test of that reference, as the Scrap key asks it, and its parts.
			if (!args.empty() && args[0] == "scraptest") {
				const auto ref = args.size() == 2 ? LookupRef(args[1]) : nullptr;
				return ref ? WorkshopSync::ScrapTestForDev(ref) : "error: usage: wsmode scraptest <refHex>";
			}
			if (!args.empty() && args[0] == "pick") {
				if (args.size() == 1) {
					return WorkshopSync::PickForDev(std::nullopt);
				}
				if (args.size() == 2 && args[1] == "off") {
					return WorkshopSync::PickForDev(nullptr);
				}
				const auto ref = args.size() == 2 ? LookupRef(args[1]) : nullptr;
				return ref ? WorkshopSync::PickForDev(ref) : "error: usage: wsmode pick [<refHex>|off]";
			}
			if (args.size() == 1 && (args[0] == "on" || args[0] == "off" || args[0] == "host")) {
				WorkshopSync::SetSharedModeForDev(args[0] == "host" ? std::nullopt : std::optional{ args[0] == "on" });
			} else if (args.size() == 1 && (args[0] == "hold" || args[0] == "serve")) {
				WorkshopSync::HoldAnswersForDev(args[0] == "hold");
				WorkshopSync::LoseAnswersForDev(false);  // (serve ends a lose too)
			} else if (args.size() == 1 && args[0] == "lose") {
				WorkshopSync::LoseAnswersForDev(true);  // builds and wires made, their answers never sent: a lost answer (until serve)
			} else if (args.size() == 2 && args[0] == "grab" && (args[1] == "on" || args[1] == "off")) {
				WorkshopSync::SetGrabForDev(args[1] == "on");  // workshop mode picks the host's copies up here (a move asked of the host)
			} else if (!args.empty()) {
				return "error: usage: wsmode [on|off|host|hold|lose|serve|grab on|off|pick [<refHex>|off]|scraptest <refHex>]";
			}
			return WorkshopSync::DescribeShared() + " | " + WorkshopSync::DescribeSettlers() + " | " + WorkshopSync::DescribeBenchUse();
		}

		// ghosts: the ledger of the ghosts we set against friends' explosions (GhostLedger), its counts and what is still
		// open; ghosts <refHex>: that actor's ghost as the engine and its extra data read it.
		std::string Ghosts(std::string_view a_args)
		{
			if (a_args.empty()) {
				return WeaponFire::DescribeGhosts();
			}
			const auto ref = LookupRef(a_args);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return "error: usage: ghosts [<refHex>]";
			}
			const auto npc = actor->GetNPC();
			const auto player = RE::PlayerCharacter::GetSingleton();
			return std::format("{:08X} ghost={} baseGhost={} questAlias={} hostile={} shareable={} dead={} loaded={} owner={}", actor->GetFormID(), CopyWatch::GhostState(actor),
				npc && npc->IsGhost(), actor->extraList && actor->extraList->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray), player && actor->GetHostileToActor(player),
				Protocol::IsShareableRef(actor->GetFormID()), actor->IsDead(false), actor->Get3D() != nullptr, NpcSync::Owner(NpcSync::SessionId(actor->GetFormID())));
		}

		// gear <refHex>: an NPC's armor and weapons here (worn, carried, the worn items' mods) under the session's id for it, and
		// its owner's last report: the line two games compare for one NPC (a spawn by its spawn id, sid=, in both).
		std::string Gear(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			return id ? NpcSync::DescribeGear(*id) : "error: usage: gear <refHex>";
		}

		// mirror <refHex>: why an NPC is or isn't mirrored here.
		std::string Mirror(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			return id ? NpcSync::DescribeMirror(*id) : "error: usage: mirror <refHex>";
		}

		// sneaking [refHex]: how our player and the friends sneak, as their games say, and what the NPC has noticed of each.
		std::string SneakCommand(std::string_view a_args)
		{
			return Sneaking::Describe(ParseHex(a_args).value_or(0));
		}

		// rolls [show|pick <refHex>]: the session's rolls of leveled NPCs (docs/SHARED-ROLLS.md). Alone, the counters;
		// show, an NPC's roll as our game built it and whether the session has one of it (the line two games compare);
		// pick, what the session's deterministic pick of it is now (made nowhere).
		std::string RollsCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty()) {
				return RollHook::Describe();
			}
			const auto ref = args.size() == 2 ? LookupRef(args[1]) : nullptr;
			if (!ref || (args[0] != "show" && args[0] != "pick")) {
				return "error: usage: rolls [show|pick <refHex>]";
			}
			if (args[0] == "pick") {
				return RollHook::DescribePick(ref);
			}
			const auto actor = ref->As<RE::Actor>();
			if (!actor) {
				return "error: not an actor";
			}
			const auto session = NpcSync::RollOf(actor->GetFormID());
			return std::format("{:08X} {} session={}{}", actor->GetFormID(), Rolls::Describe(actor), RollHook::Knows(actor->GetFormID()) ? "kept" : "none",
				session ? std::format(" runner={} legendary={}", session->playerId, (session->flags & Protocol::NpcIdentity::kLegendary) != 0) : std::string{});
		}

		// motion <refHex>: the engine's movement numbers for an actor (what its locomotion graph is fed).
		std::string MotionInfo(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			const auto process = actor ? actor->currentProcess : nullptr;
			const auto middle = process ? process->middleHigh : nullptr;
			const auto high = process ? process->high : nullptr;
			if (!middle || !high) {
				return "error: no process data";
			}
			return std::format("desiredSpeed={:.1f} animationSpeed={:.1f} pathCur=({:.0f},{:.0f},{:.0f}) pathDesired=({:.0f},{:.0f},{:.0f}) output=({:.0f},{:.0f},{:.0f})", middle->desiredSpeed, middle->animationSpeed, high->pathingCurrentMovementSpeed.x, high->pathingCurrentMovementSpeed.y, high->pathingCurrentMovementSpeed.z, high->pathingDesiredMovementSpeed.x, high->pathingDesiredMovementSpeed.y, high->pathingDesiredMovementSpeed.z, 0.0f, 0.0f, 0.0f);
		}

		// sneak on|off [actorHex]: crouches or stands the player (or an actor), as the sneak key would.
		std::string Sneak(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty() || (args[0] != "on" && args[0] != "off")) {
				return "error: usage: sneak on|off [actorHex]";
			}
			RE::Actor* actor = RE::PlayerCharacter::GetSingleton();
			if (args.size() > 1) {
				const auto ref = LookupRef(args[1]);
				actor = ref ? ref->As<RE::Actor>() : nullptr;
			}
			if (!actor) {
				return "error: no such actor";
			}
			actor->SetSneaking(args[0] == "on");
			return std::format("sneaking={}", actor->IsSneaking());
		}

		// piplight on|off: the player's Pip-Boy light.
		std::string PipLight(std::string_view a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || (a_args != "on" && a_args != "off")) {
				return "error: usage: piplight on|off";
			}
			player->ShowPipboyLight(a_args == "on", false);
			return std::format("pip-boy light {} (on={})", a_args, player->IsPipboyLightOn());
		}

		std::string Remove(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			if (!ref) {
				return "error: no such reference";
			}
			if (!ref->IsCreated()) {
				return "error: refusing to delete a reference from a plugin file";
			}
			if (const auto actor = ref->As<RE::Actor>()) {
				Puppets::Unregister(actor, actor->GetFormID());
			}
			EffectTasks::Retire(ref);  // an actor's effects go with its AI process (EffectTask.h)
			ref->Disable();
			ref->SetDelete(true);
			return "ok";
		}

		// graph <refHex> get <var> [<var>...] | setf <var> <float> | setb <var> <0|1> | seti <var> <int>
		std::string Graph(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			if (!ref || args.size() < 3) {
				return "error: usage: graph <refHex> get <var>... | setf|setb|seti <var> <value>";
			}
			const auto holder = static_cast<RE::IAnimationGraphManagerHolder*>(ref);

			if (args[1] == "get") {
				std::string out;
				for (std::size_t i = 2; i < args.size(); ++i) {
					// A copy: BSFixedString reads a view up to a NUL, which for any name but the last is the rest of the line.
					const RE::BSFixedString name{ std::string{ args[i] }.c_str() };
					float                   f = 0.0f;
					std::int32_t            n = 0;
					bool                    b = false;
					// The float getter copies any variable's raw bits, so a bool or an int read through it showed 0:
					// those named like one (bAimActive, iSyncIdleLocomotion) are read as one first.
					if (args[i].starts_with('b') && holder->GetGraphVariableImplBool(name, b)) {
						out += std::format("{}={}b ", args[i], b);
					} else if (args[i].starts_with('i') && holder->GetGraphVariableImplInt(name, n)) {
						out += std::format("{}={}i ", args[i], n);
					} else if (holder->GetGraphVariableImplFloat(name, f)) {
						out += std::format("{}={:.3f} ", args[i], f);
					} else if (holder->GetGraphVariableImplInt(name, n)) {
						out += std::format("{}={}i ", args[i], n);
					} else if (holder->GetGraphVariableImplBool(name, b)) {
						out += std::format("{}={}b ", args[i], b);
					} else {
						out += std::format("{}=? ", args[i]);
					}
				}
				// "?" for everything has two causes, told apart here: no graph to read, or no variable by that name in it.
				RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
				if (!holder->GetAnimationGraphManagerImpl(manager) || !manager) {
					out += "(no animation graph manager: see anim)";
				}
				return out;
			}

			if (args.size() < 4) {
				return "error: missing value";
			}
			const RE::BSFixedString name{ std::string{ args[2] }.c_str() };
			bool                    ok = false;
			if (args[1] == "setf") {
				ok = holder->SetGraphVariableFloat(name, ParseFloat(args[3]).value_or(0.0f));
			} else if (args[1] == "setb") {
				ok = holder->SetGraphVariableBool(name, args[3] == "1");
			} else if (args[1] == "seti") {
				ok = holder->SetGraphVariableInt(name, static_cast<int>(ParseFloat(args[3]).value_or(0.0f)));
			}
			return ok ? "ok" : "error: set failed";
		}

		// anim <refHex> [<var>...]: what the reference's animation graph is (GraphInfo): its race's behaviour project, whether
		// it has a graph manager and graphs in it, the locomotion variables a stand-in is driven by (and any named) as the graph
		// reads them, its leg bone's rotation (run it twice: a graph that plays moves it) and the puppet's state.
		std::string Anim(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			if (!ref) {
				return "error: usage: anim <refHex> [<var>...]";
			}
			const std::vector<std::string_view> more(args.begin() + 1, args.end());
			return GraphInfo::Describe(ref, more);
		}

		// aim <refHex> [pitchDeg|clear]: where an actor aims (Puppets::DescribeAim): its angles, the point the engine
		// gives its weapon aim and the pitch that point is at, a stand-in's owner's pitch or the pitch a mirrored NPC's
		// owner's copy aims at (ownerAim), and the aim modifier's variables (bAimActive while it turns the arms). With
		// a pitch, gives it a point that far up (+) or down (-) along its heading; with clear, forgets its point. A
		// stand-in or a mirrored NPC gets its owner's again on its next update.
		std::string AimCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return "error: usage: aim <actorRefHex> [pitchDeg|clear]";
			}
			if (args.size() < 2) {
				return Puppets::DescribeAim(actor);
			}
			if (args[1] == "clear") {
				return Puppets::AimAt(actor, std::nullopt);
			}
			const auto pitch = ParseFloat(args[1]);
			return pitch ? Puppets::AimAt(actor, *pitch) : "error: usage: aim <actorRefHex> [pitchDeg|clear]";
		}

		// event <refHex> <animEvent>: sends an animation graph event (e.g. a locomotion start).
		std::string AnimEvent(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.size() < 2 ? nullptr : LookupRef(args[0]);
			if (!ref) {
				return "error: usage: event <refHex> <eventName>";
			}
			const auto holder = static_cast<RE::IAnimationGraphManagerHolder*>(ref);
			// A copy: BSFixedString reads a view up to a NUL, which for a name with more after it is the rest of the line.
			return holder->NotifyAnimationGraphImpl(RE::BSFixedString{ std::string{ args[1] }.c_str() }) ? "ok" : "rejected";
		}

		// throw <actorHex>: the actor performs the engine's throw action (ActionThrow 00004E32) with the throwable it holds,
		// as an NPC's AI does in combat. A test shortcut: a fight that throws a grenade on cue.
		std::string Throw(std::string_view a_args)
		{
			const auto ref = LookupRef(a_args);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			const auto action = RE::TESForm::GetFormByID<RE::BGSAction>(0x00004E32);
			if (!actor || !action) {
				return "error: usage: throw <actorHex>";
			}
			return actor->PerformAction(action, nullptr) ? "thrown" : "refused";
		}

		// hitevents [on|off]: whether CopyWatch hears our player's hit events. Off drops each as it comes, as another plugin's
		// sink that stops them before ours did in a player's game (CopyHealth::HitEvents), so the rig can play that game.
		std::string HitEventsCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (!args.empty()) {
				if (args[0] != "on" && args[0] != "off") {
					return "error: usage: hitevents [on|off]";
				}
				CopyWatch::DropPlayerHits(args[0] == "off");
			}
			return std::format("our player's hit events reach CopyWatch: {}", CopyWatch::DroppingPlayerHits() ? "no (dropped)" : "yes");
		}

		// eventtap [handle|front|starve on|off]: the event tap's counters and the sinks on the hit event source (game/EventTap.h). The
		// rig plays a game whose hits another plugin's sink stops: starve puts a sink of ours first that stops every hit, handle off
		// leaves the hits our sink never gets unhandled (as before the tap), front off puts our sink last (as a late registration).
		std::string EventTapCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() == 2 && (args[1] == "on" || args[1] == "off")) {
				const bool on = args[1] == "on";
				if (args[0] == "handle") {
					EventTap::SetHandling(on);
				} else if (args[0] == "front") {
					if (!EventTap::SetFront(on)) {
						return "error: the hit sink is not registered";
					}
				} else if (args[0] == "starve") {
					if (!EventTap::SetStarve(on)) {
						return "error: the hit source is not there";
					}
				} else {
					return "error: usage: eventtap [handle|front|starve on|off]";
				}
			} else if (!args.empty()) {
				return "error: usage: eventtap [handle|front|starve on|off]";
			}
			return EventTap::Status();
		}

		// projoff <end|delete> [shooterHex]: the live projectiles within 3000 of the player that the shooter (our player by
		// default) fired, ended as WeaponFire ends a stand-in's own grenade (end: nothing goes off, the HUD's grenade marker
		// clears) or disabled and deleted as it once was (delete: the marker stays, the bug of 2026-10-15).
		std::string ProjOff(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (args.empty() || (args[0] != "end" && args[0] != "delete") || !player) {
				return "error: usage: projoff <end|delete> [shooterHex]";
			}
			const auto shooter = args.size() > 1 ? LookupRef(args[1]) : player;
			std::vector<RE::ObjectRefHandle> found;
			RE::TES::GetSingleton()->ForEachReferenceInRange(player->data.location, 3000.0f, [&](RE::TESObjectREFR* a_ref) {
				const auto projectile = a_ref ? a_ref->As<RE::Projectile>() : nullptr;
				if (projectile && !projectile->IsDisabled() && (projectile->flags & WeaponFire::PROJECTILE_ENDED) == 0 && projectile->shooter.get().get() == shooter) {
					found.push_back(projectile->GetHandle());
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			std::string out;
			for (const auto& handle : found) {
				const auto ref = handle.get();
				const auto projectile = ref ? ref->As<RE::Projectile>() : nullptr;
				if (!projectile) {
					continue;
				}
				if (args[0] == "end") {
					projectile->flags |= WeaponFire::PROJECTILE_ENDED;
				} else {
					projectile->Disable();
					projectile->SetDelete(true);
				}
				out += std::format("{}{:08X} timer={:.2f} flags={:X}", out.empty() ? "" : "; ", projectile->GetFormID(), projectile->explosionTimer, projectile->flags);
			}
			return out.empty() ? "none" : out;
		}

		// animlog on|off [actorHex]: records the player's (and that actor's) animation events; returns what was recorded so far.
		std::string AnimLog(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() > 1) {
				const auto ref = LookupRef(args[1]);
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				WeaponFire::LogActor(actor);
			}
			return WeaponFire::LogAnimationEvents(!args.empty() && args[0] == "on");
		}

		// party list|pick|go|ping|enemy|going: what the multiplayer hotkeys do (enemy: the second tap of the ping key; going: its hold).
		std::string PartyCommand(std::string_view a_args)
		{
			if (a_args == "list") {
				Party::ShowPlayerList();
			} else if (a_args == "pick") {
				Party::PickTeleportTarget();
			} else if (a_args == "go") {
				Party::TeleportToTarget();
			} else if (a_args == "ping") {
				Party::TouchPing({});
			} else if (a_args == "enemy") {
				Party::TouchPing({ PingGestures::Meaning::kEnemy, true });
			} else if (a_args == "going") {
				Party::TouchPing({ PingGestures::Meaning::kGoing, false });
			} else if (!a_args.empty()) {
				return "error: usage: party [list|pick|go|ping|enemy|going]";
			}
			return Party::Describe();
		}

		// forms <typeNumber> [text]: forms of a type (ENUM_FORM_ID) whose editor ID contains the text.
		std::string Forms(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			// The text to match is everything after the type, so "Power Armor" works as two words.
			std::string text;
			for (std::size_t i = 1; i < args.size(); ++i) {
				text += (i > 1 ? " " : "") + std::string{ args[i] };
			}
			int        type = -1;
			if (args.empty() || std::from_chars(args[0].data(), args[0].data() + args[0].size(), type).ec != std::errc{}) {
				return "error: usage: forms <typeNumber> [text]";
			}
			std::string out;
			int         count = 0;
			const auto& [map, lock] = RE::TESForm::GetAllForms();
			RE::BSAutoReadLock l{ lock };
			if (!map) {
				return "none";
			}
			for (const auto& [id, form] : *map) {
				if (!form || static_cast<int>(form->GetFormType()) != type || count >= 40) {
					continue;
				}
				const std::string_view editorId = form->GetFormEditorID();
				const auto named = form->As<RE::TESFullName>();
				const std::string_view fullName = named && named->GetFullName() ? named->GetFullName() : "";  // most editor IDs are stripped at runtime; the name is not
				if (!text.empty() && editorId.find(text) == std::string_view::npos && fullName.find(text) == std::string_view::npos) {
					continue;
				}
				out += std::format("{:08X}:{}:{} ", id, editorId, fullName);
				++count;
			}
			return out.empty() ? "none" : out;
		}

		// lights [minRadius]: light forms (LIGH) with their radius, color, flags, cone and fade, to pick one.
		std::string Lights(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			int        minRadius = 0;
			if (!args.empty()) {
				std::from_chars(args[0].data(), args[0].data() + args[0].size(), minRadius);
			}
			std::string out;
			int         count = 0;
			const auto& [map, lock] = RE::TESForm::GetAllForms();
			RE::BSAutoReadLock l{ lock };
			if (!map) {
				return "none";
			}
			for (const auto& [id, form] : *map) {
				const auto light = form ? form->As<RE::TESObjectLIGH>() : nullptr;
				if (!light || static_cast<int>(light->data.radius) < minRadius || (id >> 24) >= 0x02 || count >= 40) {
					continue;
				}
				out += std::format("{:08X} r={} c={:06X} f={:04X} fov={:.0f} fade={:.1f} | ", id, light->data.radius, light->data.color & 0xFFFFFF, light->data.flags.underlying(), light->data.fov, light->fade);
				++count;
			}
			return out.empty() ? "none" : out;
		}

		// named <typeNumber> <text>: forms of a type whose name contains the text, with their keywords.
		std::string Named(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			int        type = -1;
			if (args.size() < 2 || std::from_chars(args[0].data(), args[0].data() + args[0].size(), type).ec != std::errc{}) {
				return "error: usage: named <typeNumber> <text>";
			}
			std::string out;
			int         count = 0;
			const auto& [map, lock] = RE::TESForm::GetAllForms();
			RE::BSAutoReadLock l{ lock };
			if (!map) {
				return "none";
			}
			for (const auto& [id, form] : *map) {
				if (!form || static_cast<int>(form->GetFormType()) != type || count >= 20) {
					continue;
				}
				const auto name = RE::TESFullName::GetFullName(*form);
				if (name.find(args[1]) == std::string_view::npos) {
					continue;
				}
				out += std::format("{:08X}'{}'", id, name);
				if (const auto keywords = form->As<RE::BGSKeywordForm>()) {
					for (std::uint32_t i = 0; i < keywords->GetNumKeywords(); ++i) {
						const auto keyword = keywords->GetKeywordAt(i).value_or(nullptr);
						out += std::format(" k{:08X}", keyword ? keyword->GetFormID() : 0);
					}
				}
				out += "; ";
				++count;
			}
			return out.empty() ? "none" : out;
		}

		double GfxNumber(const Scaleform::GFx::Value& a_value)
		{
			return a_value.IsNumber() ? a_value.GetNumber() : a_value.IsInt() ? a_value.GetInt() : a_value.IsUInt() ? a_value.GetUInt() : -1.0;
		}

		void DumpGfx(Scaleform::GFx::Value& a_object, const std::string& a_path, int a_depth)
		{
			Scaleform::GFx::Value count;
			if (!a_object.IsDisplayObject() || !a_object.GetMember("numChildren", &count)) {
				return;
			}
			const int children = static_cast<int>(GfxNumber(count));
			for (int i = 0; i < children && i < 60; ++i) {
				Scaleform::GFx::Value child;
				Scaleform::GFx::Value index{ i };
				if (!a_object.Invoke("getChildAt", &child, &index, 1)) {
					continue;
				}
				Scaleform::GFx::Value name, x, y, width, visible, opacity;
				child.GetMember("name", &name);
				child.GetMember("x", &x);
				child.GetMember("y", &y);
				child.GetMember("width", &width);
				child.GetMember("visible", &visible);
				child.GetMember("alpha", &opacity);
				const std::string path = a_path + "." + (name.IsString() ? name.GetString() : std::format("#{}", i));
				Scaleform::GFx::Value text, height, color, embed;
				child.GetMember("height", &height);
				std::string extra;
				if (child.GetMember("text", &text) && text.IsString()) {
					child.GetMember("textColor", &color);
					child.GetMember("embedFonts", &embed);
					Scaleform::GFx::Value format, font, size;
					if (child.Invoke("getTextFormat", &format, nullptr, 0)) {
						format.GetMember("font", &font);
						format.GetMember("size", &size);
					}
					extra = std::format(" text='{}' color={:06X} embed={} font='{}' size={}", text.GetString(), static_cast<std::uint32_t>(GfxNumber(color)),
						embed.IsBoolean() && embed.GetBoolean(), font.IsString() ? font.GetString() : "?", GfxNumber(size));
				}
				// Its filters: how the game's own text gets its shadow.
				Scaleform::GFx::Value filters;
				if (child.GetMember("filters", &filters) && filters.IsArray()) {
					for (std::uint32_t f = 0; f < filters.GetArraySize(); ++f) {
						Scaleform::GFx::Value filter, distance, angle, alpha, blurX, blurY, strength, shade;
						if (filters.GetElement(f, &filter)) {
							filter.GetMember("distance", &distance);
							filter.GetMember("angle", &angle);
							filter.GetMember("alpha", &alpha);
							filter.GetMember("blurX", &blurX);
							filter.GetMember("blurY", &blurY);
							filter.GetMember("strength", &strength);
							filter.GetMember("color", &shade);
							extra += std::format(" filter[distance={} angle={} alpha={} blur={}/{} strength={} color={:06X}]", GfxNumber(distance), GfxNumber(angle), GfxNumber(alpha),
								GfxNumber(blurX), GfxNumber(blurY), GfxNumber(strength), static_cast<std::uint32_t>(GfxNumber(shade)));
						}
					}
				}
				REX::INFO("gfx: {} x={:.1f} y={:.1f} w={:.1f} h={:.1f} visible={} alpha={:.2f}{}", path, GfxNumber(x), GfxNumber(y), GfxNumber(width), GfxNumber(height),
					visible.IsBoolean() && visible.GetBoolean(), GfxNumber(opacity), extra);
				if (a_depth > 1) {
					DumpGfx(child, path, a_depth - 1);
				}
			}
		}

		// The gfx commands look a menu up through the UI, which takes a reference to it (the plugin's other lookup is
		// the HUD's, to hook it: see OpenMenus). Here, on the main thread between frames, the reference is let go
		// before the command returns, with the UI's own map still holding the menu: never the last one, and so
		// never the one that destroys a closing menu. As F4SE UI tasks these ran on a job thread beside the main
		// thread's drawing, where a reference taken to a closing workshop menu could hand the engine's deadlock
		// (the menu destroyed mid-draw) its moment.

		// gfx <menu> <path> [depth]: logs a menu's display objects under path (e.g. HUDMenu root 2).
		std::string Gfx(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() < 2) {
				return "error: usage: gfx <menu> <path> [depth]";
			}
			int depth = 1;
			if (args.size() > 2) {
				std::from_chars(args[2].data(), args[2].data() + args[2].size(), depth);
			}
			// The one guard on the UI (UiHold): a movie being torn down is not read either.
			if (!Hud::IsSettled()) {
				return std::format("error: the UI is held ({})", UiHold::Name(Hud::Holding()));
			}
			const std::string menuName{ args[0] };
			const std::string path{ args[1] };
			const auto        ui = RE::UI::GetSingleton();
			const auto        menu = ui ? ui->GetMenu(menuName) : nullptr;
			const auto        movie = menu ? menu->uiMovie.get() : nullptr;
			if (!movie) {
				return std::format("error: no movie for {}", menuName);
			}
			Scaleform::GFx::Value object;
			if (!movie->GetVariable(&object, path.c_str())) {
				return std::format("error: no {}", path);
			}
			const auto type = static_cast<int>(object.GetType());
			REX::INFO("gfx: {} type={}", path, type);
			DumpGfx(object, path, depth);
			return std::format("{} type={} (its objects are in the log)", path, type);
		}

		// gfxset <menu> <path> <member> <value>: sets a property (a number, true/false, or text).
		std::string GfxSet(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() < 4) {
				return "error: usage: gfxset <menu> <path> <member> <value>";
			}
			if (!Hud::IsSettled()) {
				return std::format("error: the UI is held ({})", UiHold::Name(Hud::Holding()));
			}
			const std::string menuName{ args[0] };
			const std::string path{ args[1] };
			const std::string member{ args[2] };
			const std::string text{ args[3] };
			const auto        ui = RE::UI::GetSingleton();
			const auto        menu = ui ? ui->GetMenu(menuName) : nullptr;
			const auto        movie = menu ? menu->uiMovie.get() : nullptr;
			Scaleform::GFx::Value object;
			if (!movie || !movie->GetVariable(&object, path.c_str())) {
				return std::format("error: no {}", path);
			}
			Scaleform::GFx::Value value;
			double                number = 0.0;
			if (text == "true" || text == "false") {
				value = Scaleform::GFx::Value(text == "true");
			} else if (std::from_chars(text.data(), text.data() + text.size(), number).ec == std::errc{}) {
				value = Scaleform::GFx::Value(number);
			} else {
				value = Scaleform::GFx::Value(text.c_str());
			}
			const bool set = object.SetMember(member, value);
			REX::INFO("gfxset: {}.{} = {} -> {}", path, member, text, set);
			return std::format("{}.{} = {} -> {}", path, member, text, set);
		}

		// muzzle mode off|refused|always | muzzle hold <s> | muzzle watch <actorHex> | muzzle <actorHex> [tree] | muzzle show
		// <actorHex>: when a replayed shot gets our flash (the engine draws its own for an animated one); what an actor's
		// gun flashes and where, and the engine's flash object for it; show ours on any actor now.
		std::string Muzzle(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() == 2 && args[0] == "mode") {
				const auto mode = args[1] == "off" ? MuzzleFlash::Mode::kOff : (args[1] == "always" ? MuzzleFlash::Mode::kAlways : MuzzleFlash::Mode::kRefused);
				if (args[1] != "off" && args[1] != "always" && args[1] != "refused") {
					return "error: usage: muzzle mode off|refused|always";
				}
				MuzzleFlash::SetMode(mode);
				return MuzzleFlash::Describe();
			}
			if (!args.empty() && args[0] == "watch") {
				const auto ref = args.size() > 1 ? LookupRef(args[1]) : nullptr;
				return MuzzleFlash::Watch(ref ? ref->GetFormID() : 0, ref ? 90 : 0);
			}
			if (args.size() == 2 && args[0] == "hold") {
				float seconds = 0.0f;
				std::from_chars(args[1].data(), args[1].data() + args[1].size(), seconds);
				MuzzleFlash::SetHold(seconds);
				return std::format("hold={:.2f} ", seconds) + MuzzleFlash::Describe();
			}
			if (args.size() == 2 && args[0] == "show") {
				const auto ref = LookupRef(args[1]);
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (!actor) {
					return "error: no such actor";
				}
				MuzzleFlash::OnShot(actor, false);
				return MuzzleFlash::Describe() + " | " + MuzzleFlash::DescribeActor(actor, false);
			}
			const auto ref = args.empty() ? nullptr : LookupRef(args[0]);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return "error: usage: muzzle mode off|refused|always | muzzle hold <seconds> | muzzle <actorHex> [tree] | muzzle show <actorHex>";
			}
			return MuzzleFlash::DescribeActor(actor, args.size() > 1 && args[1] == "tree");
		}

		// weapsound <actorHex>: the sound fields of the actor's equipped weapon (instance and base).
		// proj <projectileHex|actorHex>: a projectile record (an actor's: what its gun fires), its flags, explosion, speed and
		// model, and whether InertShots holds an inert copy of it (a stand-in's or a copy's shot of it flies with no blast).
		// For an actor also whether its gun carries an enchantment that lands on a hit (enchantedOnHit: a stand-in's shots of
		// such a gun are held; the rig's trails step rolls another copy) and how many shots a second the
		// engine says it fires (shotsPerSecond).
		std::string Proj(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			const auto form = id ? RE::TESForm::GetFormByID(*id) : nullptr;
			const auto actor = form ? form->As<RE::Actor>() : nullptr;
			const auto projectile = actor ? MuzzleFlash::GunProjectile(actor) : form ? form->As<RE::BGSProjectile>() : nullptr;
			if (!projectile) {
				return "error: usage: proj <projectileHex|actorHex> (a loaded actor holding a gun)";
			}
			const auto& data = projectile->data;
			return std::format("projectile={:08X} '{}' flags={:X} motion={:X} explosion={:08X} proximity={:.1f} timer={:.2f} speed={:.0f} range={:.0f} force={:.1f} lifetime={:.1f} model='{}' goesOff={} inertCopy={} enchantmentExplodes={} enchantedOnHit={}",
				projectile->GetFormID(), projectile->GetFullName() ? projectile->GetFullName() : "", data.flags, (data.flags >> 16) & 0x7F, data.explosionType ? data.explosionType->GetFormID() : 0,
				data.explosionProximity, data.explosionTimer, data.speed, data.range, data.force, data.lifetime, projectile->GetModel() ? projectile->GetModel() : "",
				data.explosionType != nullptr || (data.flags & 0x2) != 0, InertShots::HasCopy(projectile), actor && MuzzleFlash::GunEnchantmentExplodes(actor), actor && MuzzleFlash::GunEnchanted(actor)) + (actor ? std::format(" shotsPerSecond={:.2f} ", MuzzleFlash::GunRate(actor)) + MuzzleFlash::DescribeLoad(actor) : "");
		}

		std::string WeapSound(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			const auto actor = id ? SaveGuard::LookUp<RE::Actor>(*id) : nullptr;
			const auto process = actor ? actor->currentProcess : nullptr;
			const auto middle = process ? process->middleHigh : nullptr;
			if (!middle) {
				return "error: usage: weapsound <actorHex> (loaded actor)";
			}
			const auto sound = [](const RE::BGSSoundDescriptorForm* a_form) { return a_form ? a_form->GetFormID() : 0; };
			std::string out;
			RE::BSAutoLock l{ middle->equippedItemsLock };
			for (const auto& equipped : middle->equippedItems) {
				const auto weapon = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
				if (!weapon) {
					continue;
				}
				const auto instance = static_cast<RE::TESObjectWEAP::InstanceData*>(equipped.item.instanceData.get());
				const auto& base = weapon->weaponData;
				out += std::format("weap={:08X} base: attack={:08X} 2d={:08X} loop={:08X} fail={:08X}", weapon->GetFormID(), sound(base.attackSound), sound(base.attackSound2D),
					sound(base.attackLoop), sound(base.attackFailSound));
				if (const auto data = static_cast<RE::EquippedWeaponData*>(equipped.data.get())) {
					const auto mapping = data->attackSoundData;
					out += std::format(" equipped: kssm={:08X} descriptor={:08X} tail={:08X} vats={:08X} handle={:X}", mapping ? mapping->GetFormID() : 0,
						sound(mapping ? mapping->descriptor : nullptr), sound(mapping ? mapping->exteriorTail : nullptr), sound(mapping ? mapping->vatsDescriptor : nullptr),
						data->attackSound.soundID);
				}
				if (instance) {
					out += std::format(" instance: attack={:08X} 2d={:08X} loop={:08X} fail={:08X} keywords:", sound(instance->attackSound), sound(instance->attackSound2D),
						sound(instance->attackLoop), sound(instance->attackFailSound));
					if (instance->keywords) {
						for (std::uint32_t i = 0; i < instance->keywords->GetNumKeywords(); ++i) {
							const auto keyword = instance->keywords->GetKeywordAt(i).value_or(nullptr);
							out += std::format(" {:08X}", keyword ? keyword->GetFormID() : 0);
						}
					}
				}
				out += "; ";
			}
			return out.empty() ? "no weapon" : out;
		}

		// playsound <soundHex> [flagsHex] [refHex]: plays a sound descriptor at a reference (default
		// the player) through the audio manager, with the given usage flags (default 10).
		std::string PlaySoundCmd(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto soundId = args.empty() ? std::nullopt : ParseHex(args[0]);
			const auto sound = soundId ? RE::TESForm::GetFormByID<RE::BGSSoundDescriptorForm>(*soundId) : nullptr;
			const auto flags = args.size() > 1 ? ParseHex(args[1]).value_or(0x10) : 0x10;
			const auto refId = args.size() > 2 ? ParseHex(args[2]) : std::nullopt;
			RE::TESObjectREFR* ref = refId ? SaveGuard::LookUp<RE::TESObjectREFR>(*refId) : RE::PlayerCharacter::GetSingleton();
			const auto audio = RE::BSAudioManager::GetSingleton();
			if (!sound || !ref || !audio) {
				return "error: usage: playsound <soundHex> [flagsHex] [refHex]";
			}
			RE::BSSoundHandle handle;
			if (!audio->GetSoundHandle(handle, sound, 0.0f, flags)) {
				return "no handle";
			}
			handle.SetPosition(ref->data.location);
			if (const auto root = ref->Get3D()) {
				handle.SetObjectToFollow(root);
			}
			const bool played = handle.Play();
			return std::format("handle={:X} played={}", handle.soundID, played);
		}

		// sounds: every sound the audio manager holds (its handle ID), the reference whose 3D it follows, if any, and that
		// reference's distance from the player. One that follows the player is marked PLAYER: it is heard wherever the player
		// goes. Which sound each one is isn't read (the engine's BSGameSound is not mapped; its first 0x180 bytes hold no
		// pointer to its descriptor). Copied while the audio thread runs (SoundSnapshot), so a dev probe only: a node
		// freed meanwhile can print a wrong name.
		std::string Sounds(std::string_view)
		{
			const auto audio = RE::BSAudioManager::GetSingleton();
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!audio || !player) {
				return "error: no audio manager";
			}
			std::array<SoundSnapshot::Row, 64> rows{};
			bool                     more = false;
			const auto               count = SoundSnapshot::Take(audio, rows.data(), rows.size(), &more);
			std::string out = std::format("sounds={} following={}", audio->soundMap.size(), audio->movingRefrMap.size());
			for (std::size_t i = 0; i < count; ++i) {
				const auto& row = rows[i];
				out += std::format(" | {:X}", row.id);
				if (!row.follows) {
					continue;
				}
				// The user data of a reference's 3D root is the reference: taken only if it is a form the game knows by
				// the ID its head holds.
				RE::TESObjectREFR* ref = nullptr;
				for (std::uint32_t at = 0; at < row.chain && !ref; ++at) {
					const auto form = row.userData[at] ? RE::TESForm::GetFormByID(row.formId[at]) : nullptr;
					if (form && reinterpret_cast<std::uintptr_t>(form) == row.userData[at]) {
						ref = form->As<RE::TESObjectREFR>();
					}
				}
				out += std::format(" follows {}", row.node[0] ? row.node : "?");
				if (ref) {
					out += std::format(" of {:08X}{} at {:.0f}", ref->GetFormID(), ref == player ? " PLAYER" : "", ref->data.location.GetDistance(player->data.location));
				}
			}
			if (more) {
				out += " ...";
			}
			return out;
		}

		// gs <text>: game settings whose name contains the text (case-sensitive), with their values.
		std::string GameSettings(std::string_view a_args)
		{
			const auto collection = RE::GameSettingCollection::GetSingleton();
			if (!collection || a_args.empty()) {
				return "error: usage: gs <text>";
			}
			std::vector<std::string> found;
			for (const auto& [key, setting] : collection->settings) {
				if (!setting) {
					continue;
				}
				const auto name = setting->GetKey();
				if (name.find(a_args) == std::string_view::npos) {
					continue;
				}
				switch (setting->GetType()) {
				case RE::Setting::SETTING_TYPE::kFloat:
					found.push_back(std::format("{}={}", name, setting->GetFloat()));
					break;
				case RE::Setting::SETTING_TYPE::kInt:
					found.push_back(std::format("{}={}", name, setting->GetInt()));
					break;
				case RE::Setting::SETTING_TYPE::kBinary:
					found.push_back(std::format("{}={}", name, setting->GetBinary()));
					break;
				default:
					found.push_back(std::string(name));
					break;
				}
			}
			std::ranges::sort(found);
			std::string out;
			for (const auto& entry : found | std::views::take(60)) {
				out += entry + "; ";
			}
			return out.empty() ? "none" : out;
		}

		// idles <text>: idle animations whose editor ID, event or file contains the text.
		std::string Idles(std::string_view a_args)
		{
			if (a_args.empty()) {
				return "error: usage: idles <text>";
			}
			std::string out;
			int         count = 0;
			const auto& [map, lock] = RE::TESForm::GetAllForms();
			RE::BSAutoReadLock l{ lock };
			if (!map) {
				return "none";
			}
			const auto text = [](const RE::BSFixedString& a_str) { return std::string_view{ a_str.c_str() ? a_str.c_str() : "" }; };
			for (const auto& [id, form] : *map) {
				const auto idle = form ? form->As<RE::TESIdleForm>() : nullptr;
				if (!idle || count >= 25) {
					continue;
				}
				const std::string_view editorId = idle->formEditorID.c_str() ? idle->formEditorID.c_str() : "";
				const auto event = text(idle->animEventName);
				const auto file = text(idle->animFileName);
				if (editorId.find(a_args) == std::string_view::npos && event.find(a_args) == std::string_view::npos && file.find(a_args) == std::string_view::npos) {
					continue;
				}
				out += std::format("{:08X} {} ev={} file={} graph={}; ", id, editorId, event, file, text(idle->behaviorGraphName));
				++count;
			}
			return out.empty() ? "none" : out;
		}

		// edid <formHex>: a form's editor ID (most forms have none at runtime).
		std::string EditorId(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			const auto form = id ? RE::TESForm::GetFormByID(*id) : nullptr;
			return form ? std::format("'{}' type={}", form->GetFormEditorID(), static_cast<int>(form->GetFormType())) : "error: no such form";
		}

		// log [level info|debug | flush | path]: the plugin log's level (sLogLevel until the game restarts).
		std::string LogCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty() || (args.size() == 1 && args[0] == "level")) {
				return std::format("level {}", Log::Level());
			}
			if (args.size() == 2 && args[0] == "level") {
				return Log::SetLevel(args[1]) ? "ok" : "error: log level info|debug";
			}
			if (args.size() == 1 && args[0] == "flush") {
				Log::Flush();
				return "ok";
			}
			if (args.size() == 1 && args[0] == "path") {
				const auto text = Log::Path().u8string();
				return std::string{ text.begin(), text.end() };
			}
			return "error: log [level info|debug | flush | path]";
		}

#ifdef F4MP_RUN_MAP
		// runmap [clear | write <name>]: which of our own code ran (common/RunMap.h; test builds only). write: every block, to
		// F4Multiplayer_runmap_<name>.txt beside the log. The server in this game is counted with it.
		std::string RunMapCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto counts = RunMap::Count();
			if (args.empty()) {
				return counts ? std::format("blocks={} ran={}", counts->blocks, counts->ran) : "error: the flags and their table don't belong together";
			}
			if (args.size() == 1 && args[0] == "clear") {
				RunMap::Clear();
				return "cleared";
			}
			if (args.size() == 2 && args[0] == "write" && std::ranges::all_of(args[1], [](unsigned char a_c) { return std::isalnum(a_c) || a_c == '-' || a_c == '_'; })) {
				const auto folder = Identity::DataFolder();
				if (!folder) {
					return "error: no folder to write in";
				}
				const auto error = RunMap::Write(*folder / std::format("F4Multiplayer_runmap_{}.txt", args[1]));
				return error.empty() && counts ? std::format("written blocks={} ran={}", counts->blocks, counts->ran) : "error: " + error;
			}
			return "error: usage: runmap [clear | write <name>] (letters, digits, - and _)";
		}
#endif

		// net [connect <address> | leave | stophost | host | back [carry|go] | direct [on|off]]: leave and stophost are the in-game menu's Leave and Stop
		// hosting (the session ends here, as a player's would); host starts hosting again.
		std::string Net(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() == 2 && args[0] == "connect") {
				Session::ConnectTo(std::string(args[1]));
				return "ok";
			}
			if (args.size() == 1 && args[0] == "drop") {
				// As the link dropping: the session ends here, and the connection is tried again (in ~5 s).
				return Session::DropConnection() ? "dropped" : "error: not connected";
			}
			if (args.size() == 1 && args[0] == "leave") {
				Session::Leave();
				return "left";
			}
			if (!args.empty() && args.size() <= 2 && args[0] == "back") {
				return Session::DevBack(args.size() == 2 ? args[1] : std::string_view{});  // back [carry | go]: an earlier save's question
			}
			if (args.size() == 1 && args[0] == "stophost") {
				Session::StopHosting();
				return "stopped hosting";
			}
			if (args.size() == 1 && args[0] == "direct") {
				return Config::Get().directJoin ? "direct=on" : "direct=off";  // the setting, not whether the port is open
			}
			if (args.size() == 2 && args[0] == "direct" && (args[1] == "on" || args[1] == "off")) {
				// Joins by address on or off at run time (the menu's switch): the rig checks that nobody else is dropped.
				const auto error = Session::SetDirectJoin(args[1] == "on");
				return error.empty() ? std::string{ "direct=" } + std::string{ args[1] } : "error: " + error;
			}
			if (args.size() == 1 && args[0] == "host") {
				const auto error = Session::StartHosting();
				return error.empty() ? "hosting" : "error: " + error;
			}
			return Session::Describe();
		}

		// mods [ask | forms [formHex]]: our mods compared with the host's, as far as known (ask: asks the host for its list again;
		// forms: our form IDs against the session's plugin table).
		std::string Mods(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (!args.empty() && args[0] == "ask") {
				switch (Session::AskHostMods()) {
				case Session::AskResult::kAsked:
					return "asked";
				case Session::AskResult::kTooSoon:
					return "error: asked or told less than 5 s ago (the server would not answer)";
				case Session::AskResult::kNotJoined:
					break;
				}
				return "error: not in a session we joined";
			}
			// mods forms [formHex]: our form IDs against the session's plugin table, and one ID both ways.
			if (!args.empty() && args[0] == "forms") {
				return Session::DescribeForms(args.size() > 1 ? ParseHex(args[1]) : std::nullopt);
			}
			return Session::DescribeMods();
		}

		// hostctl: the host controls' state as our server last told it (lock, password set, bans by alias).
		std::string HostCtl(std::string_view)
		{
			return Session::DescribeHostControls();
		}

		// hotkeys: why a hotkey may do nothing (focus, menu mode, chords, each key's state).
		// hotkeys press chat|together|togetherlist: does what that key does, also on a PC whose screen is locked.
		std::string HotkeysCommand(std::string_view a_args)
		{
			if (const auto args = SplitArgs(a_args); !args.empty()) {
				return args.size() == 2 && args[0] == "press" && Hotkeys::Press(args[1]) ? "pressed" : "error: usage: hotkeys [press chat|together|togetherlist]";
			}
			return Hotkeys::Describe();
		}

		// steam [invite | join <lobby or Steam ID> | friends | refresh | selftest send|recv | buffer <KB>|default]
		// buffer: what Steam lets wait for one player, set small before anyone joins so that it refuses messages (steam/SendQueue.h).
		std::string SteamCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty()) {
				return Steam::Describe();
			}
			if (args[0] == "invite") {
				return Steam::OpenInviteDialog() ? "ok" : "error: no lobby";
			}
			if (args[0] == "friends") {
				return Steam::DescribeFriends();
			}
			if (args[0] == "refresh") {
				return std::format("asked {} friends; run `steam friends` in a moment", Steam::RefreshFriends());
			}
			if (args[0] == "join" && args.size() > 1) {
				std::uint64_t id = 0;
				std::from_chars(args[1].data(), args[1].data() + args[1].size(), id);
				Steam::Join(id);
				return "ok";
			}
			if (args[0] == "selftest" && args.size() > 1) {
				return Steam::SelfTest(args[1] == "send");
			}
			if (args[0] == "buffer" && args.size() == 2) {
				if (args[1] == "default") {
					return Steam::SetSendBuffer(std::nullopt);
				}
				std::int32_t kilobytes = 0;
				std::from_chars(args[1].data(), args[1].data() + args[1].size(), kilobytes);
				return Steam::SetSendBuffer(kilobytes);
			}
			return "error: usage: steam [invite | join <id> | friends | refresh | selftest send|recv | buffer <KB>|default]";
		}

		// mpmenu [open | close | panel | box | press <buttonIndex> | type <text> | mouse <x> <y> [click]]: the multiplayer menu, driven without the keyboard. type is for the password page. open is
		// the menu key's, in the middle of the screen; panel is the Multiplayer entry's, beside the main menu's list; box is the message box
		// it falls back to. Button 0 is the page's way back and the rows are 1 and up.
		std::string MpMenu(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (!args.empty() && args[0] == "open") {
				::UiPages::OpenFromKey();
				return "opened";
			}
			if (!args.empty() && args[0] == "box") {
				::UiPages::Open();
				return "opened";
			}
			if (!args.empty() && args[0] == "close") {
				UiPanel::Close();
				return "closed";
			}
			if (!args.empty() && args[0] == "panel") {
				UiMainMenuEntry::OpenPanel();
				return "opened";
			}
			if (args.size() >= 3 && args[0] == "mouse") {
				float x = 0.0f;
				float y = 0.0f;
				std::from_chars(args[1].data(), args[1].data() + args[1].size(), x);
				std::from_chars(args[2].data(), args[2].data() + args[2].size(), y);
				UiMainMenuEntry::PanelMouse(x, y, args.size() > 3 && args[3] == "click");
				return "passed";
			}
			if (args.size() == 2 && args[0] == "type") {
				for (const char character : args[1]) {
					::UiPages::PanelTyped(0, static_cast<unsigned char>(character));
				}
				return "typed";
			}
			if (args.size() == 2 && args[0] == "press") {
				int index = -1;
				std::from_chars(args[1].data(), args[1].data() + args[1].size(), index);
				if (index < 0 || index > 255) {
					return "error: usage: mpmenu press <0-255>";
				}
				::UiPages::Press(static_cast<std::uint32_t>(index));
				return "pressed";
			}
			return ::UiPages::Describe();
		}

		// topics <npcBaseHex>: topics with lines conditioned on that speaker (for `say`).
		std::string Topics(std::string_view a_args)
		{
			const auto parsed = ParseHex(a_args);
			if (!parsed) {
				return "error: usage: topics <npcBaseHex>";
			}
			const auto id = *parsed;
			std::set<std::uint32_t> topics;
			const auto& [map, lock] = RE::TESForm::GetAllForms();
			RE::BSAutoReadLock l{ lock };
			if (!map) {
				return "none";
			}
			for (const auto& [formId, form] : *map) {
				const auto info = form ? form->As<RE::TESTopicInfo>() : nullptr;
				if (info && info->parentTopic && topics.size() < 20) {
					const auto speaker = info->GetSpeaker();
					if (speaker && speaker->GetFormID() == id) {
						topics.insert(info->parentTopic->GetFormID());
					}
				}
			}
			std::string out;
			for (const auto topic : topics) {
				out += std::format("{:08X} ", topic);
			}
			return out.empty() ? "none" : out;
		}

		// say <refHex> <topicHex>: the actor says a line from the topic (the console's Say; the Papyrus route crashes).
		std::string Say(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.size() == 2 ? LookupRef(args[0]) : nullptr;
			const auto topicId = args.size() == 2 ? ParseHex(args[1]) : std::nullopt;
			const auto topic = ref && topicId ? RE::TESForm::GetFormByID<RE::TESTopic>(*topicId) : nullptr;
			if (!topic) {
				return "error: usage: say <refHex> <topicHex>";
			}
			ConsoleQueue::Run(std::format("{:08X}.say {:08X}", ref->GetFormID(), topic->GetFormID()));
			return "dispatched";
		}

		// npcvoice <actorHex>: what the game knows about the actor's current line.
		std::string NpcVoice(std::string_view a_args)
		{
			const auto id = ParseHex(a_args);
			const auto actor = id ? SaveGuard::LookUp<RE::Actor>(*id) : nullptr;
			if (!actor) {
				return "error: usage: npcvoice <actorHex>";
			}
			const auto process = actor->currentProcess;
			const auto high = process ? process->high : nullptr;
			if (!high) {
				return std::format("talking={} voiceTimer={:.2f} high=none", actor->IsTalking(), actor->voiceTimer);
			}
			const char* text = high->strVoiceSubtitle.c_str();
			return std::format("talking={} voiceTimer={:.2f} state={} elapsed={:.2f} hpTimer={:.2f} subtitle='{}' lastGreeting={:08X} greetingTopic={:08X} sound={:X}",
				actor->IsTalking(), actor->voiceTimer, static_cast<int>(high->voiceState.get()), high->voiceTimeElapsed, high->voiceTimer, text ? text : "",
				high->lastGreeting ? high->lastGreeting->GetFormID() : 0, high->lastGreeting && high->lastGreeting->parentTopic ? high->lastGreeting->parentTopic->GetFormID() : 0, high->soundHandle[0].soundID);
		}

		// voiceline <actorHex> [infoHex response voiceTypeHex [flagsHex [priority]]]: the recorded line the
		// actor is saying as Conversations reports it, or that recording played at the actor the way a
		// friend's line is (a plain 3D sound; flags and priority for GetSoundHandleByFile, default 10 and 128).
		std::string VoiceLine(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto id = args.empty() ? std::nullopt : ParseHex(args[0]);
			const auto actor = id ? SaveGuard::LookUp<RE::Actor>(*id) : nullptr;
			if (!actor || (args.size() != 1 && args.size() < 4)) {
				return "error: usage: voiceline <actorHex> [infoHex response voiceTypeHex [flagsHex [priority]]]";
			}
			if (args.size() == 1) {
				return ::Conversations::DescribeLine(actor);
			}
			const auto info = ParseHex(args[1]);
			int        response = 0;
			std::from_chars(args[2].data(), args[2].data() + args[2].size(), response);
			const auto voiceType = ParseHex(args[3]);
			const auto flags = args.size() > 4 ? ParseHex(args[4]).value_or(0x10) : 0x10;
			int        priority = 128;
			if (args.size() > 5) {
				std::from_chars(args[5].data(), args[5].data() + args[5].size(), priority);
			}
			if (!info || !voiceType || response < 1 || response > 255 || priority < 0 || priority > 255) {
				return "error: usage: voiceline <actorHex> [infoHex response voiceTypeHex [flagsHex [priority]]]";
			}
			return ::Conversations::PlayLine(actor, *info, static_cast<std::uint8_t>(response), *voiceType, flags, static_cast<std::uint8_t>(priority));
		}

		// god on|off: sets god mode (the console's tgm only toggles, so a script that ran it twice left
		// the player mortal and a test grenade killed them).
		std::string God(std::string_view a_args)
		{
			const bool want = a_args == "on";
			if (!want && a_args != "off") {
				return "error: usage: god on|off";
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (player && player->IsGodMode() != want) {
				ConsoleQueue::Run("tgm");
			}
			return std::format("god={}", player && player->IsGodMode());
		}

		// menu <name> [hide|force|cancel]: opens (or closes) a menu, e.g. PauseMenu, PipboyMenu (force: for the Pip-Boy).
		// Not the dialogue or the workshop menu (MenuMessages): the conversation and workshop mode are left through the
		// game's own ways (`workshop enter` and `workshop exit` for the workshop). cancel: a tap of the menu's Cancel (Tab)
		// handed to that menu alone (MenuInput), as QuestSync closes a settlement list a friend's stage opened; the list
		// is never hidden.
		std::string Menu(std::string_view a_args)
		{
			const auto space = a_args.find(' ');
			const std::string name{ a_args.substr(0, space) };
			const auto how = space != std::string_view::npos ? a_args.substr(space + 1) : std::string_view{};
			const auto queue = RE::UIMessageQueue::GetSingleton();
			if (name.empty() || !queue) {
				return "error: usage: menu <name> [hide|force|cancel]";
			}
			if (how == "cancel") {
				if (!Hud::IsSettled()) {
					return std::format("error: the UI is held ({})", UiHold::Name(Hud::Holding()));
				}
				const auto why = ::MenuInput::Tap(name, "Cancel", ::MenuInput::TAB);
				return why.empty() ? "cancel pressed (released in a moment)" : std::format("error: {}", why);
			}
			if (const auto reason = MenuMessages::Refusal(name, !how.empty())) {
				return std::format("error: {}", reason);
			}
			queue->AddMessage(name, how == "force" ? RE::UI_MESSAGE_TYPE::kForceHide : how == "hide" ? RE::UI_MESSAGE_TYPE::kHide : RE::UI_MESSAGE_TYPE::kShow);
			return "queued";
		}

		// paused: whether the game is paused, and by what.
		// timescale: the game's time multiplier and timer, VATS's state, what stops the game, and the menus made in real
		// time so far (game/RealTime.h). For VATS in real time (bRealTimeVats).
		std::string TimeScale(std::string_view)
		{
			return RealTime::Describe();
		}

		// vatstime [pretend on|off]: who in the session is in VATS, each friend's time multiplier, the host's group VATS speed
		// and whether its slow motion is on (game/VatsTime.h). pretend on: our player counts as in VATS for the report and
		// the group's slow motion, without the game's VATS, so a rig can check a friend's game slows (its timescale) and
		// comes back; off ends it.
		std::string VatsTimeCommand(std::string_view a_args)
		{
			return RealTime::VatsTimeCommand(a_args);
		}

		// vatstargets: how often each was left out, the VATS menu's own targets while it is open (form ID@distance, "(friend)"
		// for a stand-in, "(friend's companion)" for a friend's companion, "(current)"), the potential target list (the
		// gather's scratch) and the friends' companions the hook knows (game/VatsTargets.h). vatstargets skip on|off:
		// bVatsSkipsFriends for this run; vatstargets companions on|off: bVatsSkipsFriendsCompanions for this run.
		std::string VatsTargetsCommand(std::string_view a_args)
		{
			if (a_args == "skip on" || a_args == "skip off") {
				VatsTargets::SetSkipFriends(a_args == "skip on");
			} else if (a_args == "companions on" || a_args == "companions off") {
				VatsTargets::SetSkipFriendsCompanions(a_args == "companions on");
			} else if (!a_args.empty()) {
				return "usage: vatstargets [skip on|off | companions on|off]";
			}
			// The VATS menu, for its own targets: looked up only while OpenMenus says it is up and the UI is settled (the
			// one guard on the UI, as the gfx commands), and let go before the command returns.
			const auto ui = RE::UI::GetSingleton();
			const auto menu = ui && OpenMenus::Open(OpenMenus::Menu::kVats) && Hud::IsSettled() ? ui->GetMenu("VATSMenu"sv) : nullptr;
			return VatsTargets::DescribeTargets(menu.get());
		}

		// menuclock on [seconds] | off: logs the clocks a menu could stop, each frame for a while after any menu opens
		// or closes (game/MenuClock.h), to find what stops the world under a menu. Nothing: the
		// state and the clocks now.
		std::string MenuClockCommand(std::string_view a_args)
		{
			return MenuClock::Command(a_args);
		}

		// rules: the session's rules this game plays by (the host's, from the welcome), and the down state they limit.
		// rules cut on|off: for this run, a get-up's camera goes to its view at once, with no transition (Downed::SetHelpUpCut).
		// rules set perPlayerLoot|sharedStorage on|off: the host's game only: that rule for the session as it runs, every game
		// told (Session::DevSetRule, kSessionRules; the ini is left as it is), so the rig tries a rule both ways without hosting
		// again or restarting. The games play by it once their `rules` say so.
		// rules set storageGear on: weapons and armor in shared storage too, as the host's menu turns it on (never off as it runs).
		std::string Rules(std::string_view a_args)
		{
			if (a_args.starts_with("set ")) {
				const auto words = SplitArgs(a_args.substr(4));
				const bool gear = words.size() == 2 && words[0] == "storageGear" && words[1] == "on";
				if (!gear && (words.size() != 2 || (words[0] != "perPlayerLoot" && words[0] != "sharedStorage") || (words[1] != "on" && words[1] != "off"))) {
					return "usage: rules set perPlayerLoot|sharedStorage on|off, or rules set storageGear on";
				}
				if (auto error = Session::DevSetRule(std::string{ words[0] }, words[1] == "on"); !error.empty()) {
					return "error: " + error;
				}
				return std::format("set: {} {} (every game is told; read rules to see it played by)", words[0], words[1]);
			}
			if (a_args == "cut on" || a_args == "cut off") {
				Downed::SetHelpUpCut(a_args == "cut on");
			} else if (!a_args.empty()) {
				return "usage: rules [cut on|off | set perPlayerLoot|sharedStorage on|off]";
			}
			return std::format("inSession={} {} | {}", HostRules::InSession(), HostRules::Describe(HostRules::Get()), Downed::Describe());
		}

		std::string Paused(std::string_view)
		{
			const auto main = RE::Main::GetSingleton();
			const auto ui = RE::UI::GetSingleton();
			const auto player = RE::PlayerCharacter::GetSingleton();
			return std::format("freezeTime={} gameActive={} menuMode={} freezeFramePause={} pauseMenu={} pipboy={} difficulty={} sit={} scene={}", main ? main->freezeTime : false, main ? main->gameActive : false,
				GameStop::MenuMode().value_or(0), ui ? ui->freezeFramePause : 0, OpenMenus::Open(OpenMenus::Menu::kPause), OpenMenus::Open(OpenMenus::Menu::kPipboy), player ? static_cast<int>(player->GetDifficultyLevel()) : -1,
				player ? static_cast<int>(player->DoGetSitSleepState()) : -1, player && player->GetCurrentScene());
		}

		// menus: the menus open now and for how long, and how often each opened and closed, kept from their own
		// events (game/MenuLog.h has the line's fields). It takes no reference to any menu, so the stress loop
		// asks it every second without changing which thread destroys a closing one.
		std::string Menus(std::string_view)
		{
			if (!MenuWatch::Installed()) {
				return "error: the menu watch isn't running (it starts once the game's data is loaded, with the dev channel on)";
			}
			return MenuWatch::Describe();
		}

		// menuicons: each friend's menu (their status), the spot over their stand-in's head, the engine's projection of it
		// and where its icon goes on the HUD (MenuIcons); read only.
		std::string MenuIconsCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (!args.empty() && args[0] == "layer") {
				if (args.size() < 3) {
					return "error: usage: menuicons layer <path> <class>";
				}
				return MenuIcons::Layer(std::string(args[1]), std::string(args[2]));
			}
			if (!args.empty() && args[0] == "opt") {
				if (args.size() < 3) {
					return "error: usage: menuicons opt scale|readd|remake 0|1";
				}
				return MenuIcons::Opt(std::string(args[1]), args[2] == "1" || args[2] == "on");
			}
			return MenuIcons::Probe() + " " + MenuIcons::Describe();
		}

		// menubadges [copy on|off]: the badge over a friend in their Pip-Boy (MenuBadges): the model (and why it is not
		// used), who wears it, and how often it was hung and taken off. `copy on` (off at every start) hangs our own copy
		// of a model with collision, the collision taken off the copy, instead of refusing it; applied on the next frame.
		std::string MenuBadgesCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty()) {
				return MenuBadges::Describe();
			}
			if (args.size() != 2 || args[0] != "copy" || (args[1] != "on" && args[1] != "off")) {
				return "error: usage: menubadges [copy on|off]";
			}
			MenuBadges::SetCopy(args[1] == "on");
			return std::format("menubadges copy={} (from the next frame: the badge comes off and the model is asked for again)", MenuBadges::CopyWanted() ? "on" : "off");
		}

		// placing: the pieces friends hold in workshop mode, shown here (PlacingPreview), and ours as the others are told of it.
		std::string PlacingCommand(std::string_view)
		{
			const auto held = WorkshopSync::HeldPiece();
			return PlacingPreview::Describe() + (held ? std::format("; ours base={:08X} at=({:.0f},{:.0f},{:.0f}) canPlace={}", held->base, held->position[0], held->position[1], held->position[2], held->canPlace) : "; ours none");
		}

		// friendmap: friends on the Pip-Boy's maps (FriendMap): what the last update of each map read of the page's markers,
		// the fit it made from them, and where each friend goes; read only, friend IDs and no names.
		// friendmap [doors [cellHex]]: what the friends' marks on the Pip-Boy's maps last found and drew; doors: the
		// interiors' doors read afresh and that interior's way out (ours by default).
		std::string FriendMapCommand(std::string_view a_args)
		{
			if (a_args.starts_with("doors")) {
				auto rest = a_args.substr(5);
				while (!rest.empty() && rest.front() == ' ') {
					rest.remove_prefix(1);
				}
				return FriendMap::DoorsProbe(rest);
			}
			return FriendMap::Probe();
		}

		// input <userEvent> [hold=<ms>] [device=key|mouse|pad] [id=<hex>]: hands a button press to the game's
		// own input receivers, the menus' (MenuControls) and then the player's controls (PlayerControls), and
		// its release once the hold is over (Frame). Past Windows, DirectInput and the control map, which a key
		// from `key` goes through: see game/InjectInput.h. Without an id the button is the one the control map
		// gives the event in the uppermost input context that has it (`controls` lists them).

		InjectInput::Releases inputReleases;

		// Whether the object is the game's of that class: its vtable is one of the class's.
		template <std::size_t N>
		bool IsGameObject(const void* a_object, const std::array<REL::ID, N>& a_vtables)
		{
			if (!a_object) {
				return false;
			}
			const auto vtable = *static_cast<const std::uintptr_t*>(a_object);
			return std::ranges::any_of(a_vtables, [&](const REL::ID& a_id) { return a_id.address() == vtable; });
		}

		std::string_view HandledName(std::int32_t a_handled)
		{
			switch (a_handled) {
			case 0:
				return "unhandled";
			case 1:
				return "continue";
			case 2:
				return "stop";
			default:
				return "?";
			}
		}

		// The key the control map gives a user event on a device: in the uppermost input context that has
		// it (the priority stack's last is the uppermost), else in any context. a_context: where it was found.
		std::optional<std::int32_t> ControlMapKey(std::string_view a_event, InjectInput::Device a_device, int& a_context)
		{
			const auto map = RE::ControlMap::GetSingleton();
			if (!map) {
				return std::nullopt;
			}
			const auto device = static_cast<std::size_t>(a_device);  // the game's numbering: keyboard 0, mouse 1, gamepad 2
			const auto find = [&](std::int32_t a_id) -> std::optional<std::int32_t> {
				if (a_id < 0 || a_id >= static_cast<std::int32_t>(RE::UserEvents::INPUT_CONTEXT_ID::kTotal) || !map->controlMaps[a_id]) {
					return std::nullopt;
				}
				for (const auto& mapping : map->controlMaps[a_id]->deviceMappings[device]) {
					if (mapping.eventID == a_event) {
						a_context = a_id;
						return mapping.inputKey;
					}
				}
				return std::nullopt;
			};
			const auto& stack = map->contextPriorityStack;
			for (auto i = stack.size(); i-- > 0;) {
				if (const auto key = find(static_cast<std::int32_t>(stack[i].get()))) {
					return key;
				}
			}
			for (std::int32_t id = 0; id < static_cast<std::int32_t>(RE::UserEvents::INPUT_CONTEXT_ID::kTotal); ++id) {
				if (const auto key = find(id)) {
					return key;
				}
			}
			return std::nullopt;
		}

		// One button event to the receivers, as the game's input code hands them a frame's events: the menus
		// first, the player's controls unless a menu stopped it. Returns what each did with it.
		std::string DeliverButton(const InjectInput::Press& a_press, bool a_down)
		{
			auto& event = ::MenuInput::NewEvent(static_cast<std::int32_t>(a_press.device), a_press.userEvent, a_press.id ? static_cast<std::int32_t>(*a_press.id) : -1, a_down,
				InjectInput::ReleaseHeldSecs(a_press));
			const auto input = reinterpret_cast<const RE::InputEvent*>(&event);
			std::string out;
			const auto  menus = RE::MenuControls::GetSingleton();
			if (IsGameObject(menus, RE::VTABLE::MenuControls)) {
				menus->PerformInputProcessing(input);
				out = std::format("menus={}", HandledName(event.handled));
			} else {
				out = "menus=missing";
			}
			const auto player = RE::PlayerControls::GetSingleton();
			if (event.handled == 2) {
				out += " player=skipped";
			} else if (IsGameObject(player, RE::VTABLE::PlayerControls)) {
				player->PerformInputProcessing(input);
				out += std::format(" player={}", HandledName(event.handled));
			} else {
				out += " player=missing";
			}
			return out;
		}

		std::string Input(std::string_view a_args)
		{
			auto parsed = InjectInput::Parse(a_args);
			if (const auto error = std::get_if<std::string>(&parsed)) {
				return error->starts_with("error: ") ? *error : "error: " + *error;
			}
			auto press = std::get<InjectInput::Press>(std::move(parsed));
			int  context = -1;
			if (!press.id) {
				const auto key = ControlMapKey(press.userEvent, press.device, context);
				if (!key) {
					return std::format("error: the control map has no {} for that device; give id=<hex>", press.userEvent);
				}
				press.id = static_cast<std::uint32_t>(*key);
			}
			std::string out;
			for (const auto& held : inputReleases.Pressed(press, std::chrono::steady_clock::now())) {
				out += std::format("released the held {} first ({}); ", held.userEvent, DeliverButton(held, false));
			}
			out += std::format("pressed {} id={:X}{} {}; release in {} ms", press.userEvent, *press.id, context >= 0 ? std::format(" context={:X}", context) : "",
				DeliverButton(press, true), press.hold.count());
			return out;
		}

		void InputFrame()
		{
			if (!inputReleases.Waiting()) {
				return;
			}
			for (const auto& press : inputReleases.Due(std::chrono::steady_clock::now())) {
				const auto what = DeliverButton(press, false);
				REX::DEBUG("DevCommands: released {}: {}", press.userEvent, what);
			}
		}

		// The input contexts the control map has stacked, uppermost last, by number (UserEvents::INPUT_CONTEXT_ID).
		std::string ContextStack()
		{
			const auto map = RE::ControlMap::GetSingleton();
			if (!map) {
				return "none";
			}
			std::string out;
			for (const auto& context : map->contextPriorityStack) {
				out += std::format("{}{:X}", out.empty() ? "" : ",", static_cast<std::int32_t>(context.get()));
			}
			return out.empty() ? "none" : out;
		}

		// The sneak key's way through the game, for `controls`: what holds it back by name (SneakKey.h), then what that is
		// read from. A key that does nothing with "blocked=none" is the graph's: the stance and the graph disagree.
		std::string SneakFacts()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto controls = RE::PlayerControls::GetSingleton();
			if (!player || !controls) {
				return "sneak: none";
			}
			const auto&     state = static_cast<RE::ActorState&>(*player);
			SneakKey::Facts facts{ .lifeState = state.lifeState, .knockState = state.knockState, .meleeAttackState = state.meleeAttackState,
				.swimming = state.IsSwimming() };
			std::string   off;  // the layers in use with the sneaking event off, by debug name
			constexpr auto sneaking = RE::UserEvents::USER_EVENT_FLAG::kSneaking;
			facts.layersLetSneak = InputLayers::Lets(sneaking);
			const auto forced = InputLayers::Read().forcedUser;
			InputLayers::Each([&](const InputLayers::Layer& a_layer) {
				// A slot nothing but the manager holds is let go: the cache leaves it out, though its name may linger.
				if (*a_layer.name && a_layer.held && (a_layer.user & static_cast<std::uint32_t>(sneaking)) == 0) {
					off += std::format("{}'{}'", off.empty() ? "" : ",", a_layer.name);
				}
			});
			const auto handler = reinterpret_cast<const RE::BSInputEventUser*>(controls->sneakHandler);
			facts.handlerOn = handler && handler->inputEventHandlingEnabled;
			const auto camera = RE::PlayerCamera::GetSingleton();
			const int  view = camera && camera->currentState ? static_cast<int>(camera->currentState->id.underlying()) : -1;
			facts.dialogueCamera = view == RE::CameraStates::kDialogue;
			facts.firstPerson = view == RE::CameraStates::kFirstPerson;
			if (const auto values = RE::ActorValue::GetSingleton()) {
				auto& owner = static_cast<RE::ActorValueOwner&>(*player);
				if (values->leftMobiltyCondition) {
					facts.leftLeg = owner.GetActorValue(*values->leftMobiltyCondition);
				}
				if (values->rightMobilityCondition) {
					facts.rightLeg = owner.GetActorValue(*values->rightMobilityCondition);
				}
			}
			static const RE::BSFixedString& inSneak = *new RE::BSFixedString{ "iIsInSneak" };
			int                            graphSneak = -1;
			static_cast<RE::IAnimationGraphManagerHolder*>(player)->GetGraphVariableImplInt(inSneak, graphSneak);
			return std::format("sneak: blocked={} sneaking={} stance={} forceSneak={} iIsInSneak={} handler={} layersOff={} forced={:X} life={} knock={} melee={} legs={:.0f}/{:.0f} camera={}",
				SneakKey::Blocking(facts), player->IsSneaking(), static_cast<std::uint32_t>(state.stance), static_cast<std::uint32_t>(state.forceSneak), graphSneak,
				facts.handlerOn, off.empty() ? "none" : off, forced, facts.lifeState, facts.knockState, facts.meleeAttackState, facts.leftLeg, facts.rightLeg, view);
		}

		// Where a key that reaches the game can still stop short of its player: the input manager's polling, the keys and buttons
		// the devices hold down now (device:code=seconds), the player controls' block, which of its handlers take no events, and
		// the move and look the handlers made of the input this frame. For a game whose Pip-Boy opens on Tab while its player
		// neither moves, turns nor fires (2026-11-01: a fresh game, about one in three, holds W down and moves (0,0)).
		std::string PlayerInputFacts()
		{
			const auto input = RE::BSInputDeviceManager::GetSingleton();
			const auto controls = RE::PlayerControls::GetSingleton();
			if (!controls) {
				return "player: no controls";
			}
			std::string held;
			if (input) {
				for (std::size_t i = 0; i < 3; ++i) {  // keyboard, mouse, gamepad
					if (const auto device = input->devices[i]) {
						for (const auto& [code, button] : device->deviceButtons) {
							if (button && button->heldDownSecs > 0.0f) {
								held += std::format("{}{}:{:X}={:.1f}", held.empty() ? "" : ",", i, button->keyCode, button->heldDownSecs);
							}
						}
					}
				}
			}
			// each a PlayerInputHandler, whose BSInputEventUser is at its start (the classes are only declared here)
			const std::array<std::pair<const char*, const void*>, 14> handlers{ { { "movement", controls->movementHandler }, { "look", controls->lookHandler },
				{ "sprint", controls->sprintHandler }, { "readyWeapon", controls->readyWeaponHandler }, { "autoMove", controls->autoMoveHandler },
				{ "toggleRun", controls->toggleRunHandler }, { "activate", controls->activateHandler }, { "jump", controls->jumpHandler },
				{ "attack", controls->attackHandler }, { "run", controls->runHandler }, { "sneak", controls->sneakHandler },
				{ "togglePOV", controls->togglePOVHandler }, { "meleeThrow", controls->meleeThrowHandler }, { "grabRotation", controls->grabRotationHandler } } };
			std::string off;
			for (const auto& [name, handler] : handlers) {
				if (handler && !static_cast<const RE::BSInputEventUser*>(handler)->inputEventHandlingEnabled) {
					off += std::format("{}{}", off.empty() ? "" : ",", name);
				}
			}
			// The activate handler's own state (0x38 bytes, made in PlayerControls' constructor +DDCCB0, ID 2234820; mirrored in
			// tools/engine-audit/types/F4MPTypes.h as ActivateHandler_F4MP). Its button handler (+DDF390, ID 2234876, then
			// +DE0E40, ID 2234894) activates on the release only if it saw the press begin (pressSeen, +30), and it notes the
			// begin only while inQuickContainer (+18) is clear. A tap lost after a crafting bench is read here.
			std::string activate = "?";
			if (const auto handler = reinterpret_cast<const std::byte*>(controls->activateHandler)) {
				const auto byteAt = [&](std::size_t a_offset) { return static_cast<int>(std::to_integer<std::uint8_t>(handler[a_offset])); };
				activate = std::format("pick={} qc={} pressSeen={} holdDone={} exitHoldDone={} holdActed={} grabHeld={} disableLayer={}", ActivateWatch::CrosshairRef(), byteAt(0x18), byteAt(0x30), byteAt(0x31),
					byteAt(0x32), byteAt(0x33), byteAt(0x34), *reinterpret_cast<void* const*>(handler + 0x28) != nullptr);
			}
			const auto& d = controls->data;
			return std::format("player: polling={} held={} block={} movement={} handlersOff={} activate=({}) move=({:.2f},{:.2f}) look=({:.2f},{:.2f})", input ? (input->pollingEnabled ? "on" : "off") : "?",
				held.empty() ? "none" : held, controls->blockPlayerInput, QuestSync::MovementOff() ? "off" : "on", off.empty() ? "none" : off, activate, d.moveInputVec.x, d.moveInputVec.y, d.lookInputVec.x, d.lookInputVec.y);
		}

		// syncmark [set]: the player's synced-animation mark and its guard (SyncAnimMark.h). set turns the mark on with no
		// synced animation behind it, as a bad start does, to make a stuck save: the guard clears it at the next game start.
		// syncanims: paired animations (kill moves, sync kills, paired enters) seen starting, and the last few (SyncAnimProbe.h).
		std::string SyncAnims(std::string_view)
		{
			return SyncAnimProbe::Describe();
		}

		// pairidle <actorHex> <idleHex> <targetHex> [untested]: plays an idle on the actor with the target through its AI process, if
		// the idle's own conditions hold; untested: whether or not they do, as a friend's kill move is replayed (find kill moves with
		// `idles KillMove`).
		std::string PairIdle(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto usage = "error: usage: pairidle <actorHex> <idleHex> <targetHex> [untested]";
			const bool untested = args.size() == 4 && args[3] == "untested";
			if (args.size() != 3 && !untested) {
				return usage;
			}
			const auto actorRef = LookupRef(args[0]);
			const auto actor = actorRef ? actorRef->As<RE::Actor>() : nullptr;
			const auto idleId = ParseHex(args[1]);
			const auto idle = idleId ? RE::TESForm::GetFormByID<RE::TESIdleForm>(*idleId) : nullptr;
			const auto target = LookupRef(args[2]);
			if (!actor || !idle || !target) {
				return usage;
			}
			return SyncAnimProbe::PlayPaired(actor, idle, target, !untested);
		}

		// pairstop <actorHex> [<otherHex>]: takes the actors out of their paired animation at once, so a grab is cut off early.
		std::string PairStop(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty() || args.size() > 2) {
				return "error: usage: pairstop <actorHex> [<otherHex>]";
			}
			std::string said;
			for (const auto& arg : args) {
				const auto ref = LookupRef(arg);
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				said += std::format("{}{}={}", said.empty() ? "" : " ", arg, !actor ? "no actor" : GrabSync::TakeOut(actor) ? "taken out" : "in no pair");
			}
			return said;
		}

		// armpose <actorHex> left|right <x> <y> <z> | armpose <actorHex> off | armpose: holds the actor's hand at a place in the world,
		// our player's too (seen in third person); then every arm held (ArmPose.h).
		std::string ArmPoseCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty()) {
				return ArmPose::Describe();
			}
			const auto ref = LookupRef(args[0]);
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (actor && args.size() == 2 && args[1] == "off") {
				return ArmPose::Release(actor);
			}
			const auto x = args.size() == 5 ? ParseFloat(args[2]) : std::nullopt;
			const auto y = args.size() == 5 ? ParseFloat(args[3]) : std::nullopt;
			const auto z = args.size() == 5 ? ParseFloat(args[4]) : std::nullopt;
			if (!actor || !x || !y || !z || (args[1] != "left" && args[1] != "right")) {
				return "error: usage: armpose <actorHex> left|right <x> <y> <z> | armpose <actorHex> off | armpose";
			}
			return ArmPose::Hold(actor, args[1] == "left", *x, *y, *z);
		}

		// nopush <actorHex> on|off: other people don't push the actor and the actor doesn't push them. The character controller's own
		// flag (kNoCharacterCollisions): the engine's contact test (+18B9800, ID 2278651) then lets the two bodies through each other.
		// The world and all else still stop them. The engine sets and clears it itself for some states of an actor (+C83F80).
		std::string NoPushCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.size() == 2 ? LookupRef(args[0]) : nullptr;
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor || (args[1] != "on" && args[1] != "off")) {
				return "error: usage: nopush <actorHex> on|off";
			}
			const auto process = actor->currentProcess;
			const auto controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
			if (!controller) {
				return "error: no character controller (not loaded?)";
			}
			constexpr auto flag = std::to_underlying(RE::CHARACTER_FLAGS::kNoCharacterCollisions);
			const bool     was = (controller->flags & flag) != 0;
			controller->flags = args[1] == "on" ? controller->flags | flag : controller->flags & ~flag;
			return std::format("ok: nopush {} for {:08X} (was {})", args[1], actor->GetFormID(), was ? "on" : "off");
		}

		// idlefile <actorHex> <path.hkx> [once] | idlefile <actorHex> stop: plays one of the game's animation files on the actor, our
		// player too (in third person), over and over unless `once` (IdleFile.h).
		std::string IdleFileCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			const auto ref = args.size() >= 2 ? LookupRef(args[0]) : nullptr;
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			const bool once = args.size() == 3 && args[2] == "once";
			if (!actor || (args.size() != 2 && !once)) {
				return "error: usage: idlefile <actorHex> <path.hkx> [once] | idlefile <actorHex> stop";
			}
			return args[1] == "stop" ? IdleFile::Stop(actor) : IdleFile::Play(actor, args[1], !once);
		}

		std::string SyncMark(std::string_view a_args)
		{
			if (a_args == "set") {
				return SyncAnimMark::SetForTest();
			}
			if (!a_args.empty()) {
				return "error: usage: syncmark [set]";
			}
			return SyncAnimMark::Describe();
		}

		// controls [contextHex]: the control map's stack of input contexts (uppermost last), and with a context,
		// its user events and their keys (keyboard, mouse, pad), for `input`. 0 is gameplay, 1 menu navigation,
		// 10 workshop (UserEvents::INPUT_CONTEXT_ID has the rest). Without one, also the player's synced-animation mark (on,
		// the player gets no input: SyncAnimMark.h).
		std::string Controls(std::string_view a_args)
		{
			const auto map = RE::ControlMap::GetSingleton();
			if (!map) {
				return "error: no control map";
			}
			// controls watch [seconds]: each press and release of the next seconds (10 by default) logged with what the player's
			// input gate and activate handler made of it (ActivateWatch.h), for a tap lost after a crafting bench.
			if (a_args.starts_with("watch")) {
				const auto rest = a_args.substr(5);
				const int  seconds = rest.empty() ? 10 : std::atoi(std::string{ rest }.c_str());
				return ActivateWatch::Arm(seconds);
			}
			auto out = std::format("stack={}", ContextStack());
			if (a_args == "workshop") {
				// controls workshop: workshop mode's keyboard bindings (the Workshop and WorkshopAddendum input contexts), as
				// "event=vk" in hex: the engine's keyboard mappings hold the virtual key itself (Tab is 9, Enter D, R 52), which
				// is what `key` takes, for the rig to press the real keys. The events are the pad's names: workshop mode's menu
				// handler (1.11.240) stores on Cancel, scraps on XButton, strings a wire on YButton, and grabs, repairs or assigns
				// on Accept (or Activate), by what is highlighted.
				for (const auto context : { RE::UserEvents::INPUT_CONTEXT_ID::kWorkshop, RE::UserEvents::INPUT_CONTEXT_ID::kWorkshopAddendum }) {
					const auto mappings = map->controlMaps[std::to_underlying(context)];
					if (!mappings) {
						continue;
					}
					for (const auto& mapping : mappings->deviceMappings[std::to_underlying(RE::INPUT_DEVICE::kKeyboard)]) {
						out += std::format(" {}={:X}", mapping.eventID.c_str(), static_cast<std::uint32_t>(mapping.inputKey));
					}
				}
				return out;
			}
			if (a_args.empty()) {
				// The input enable layers (scripts' DisablePlayerControls, a conversation's, the game's own)
				// in use, by debug name, with each one's user event and other event flags.
				std::string held;
				const auto  layers = InputLayers::Each([&](const InputLayers::Layer& a_layer) {
					if (*a_layer.name) {  // else a free slot
						held += std::format(" {}'{}'={:X}/{:X}", a_layer.index, a_layer.name, a_layer.user, a_layer.other);
					}
				});
				const auto masks = InputLayers::Read();
				out += std::format(" layers={}{} cached={:08X}/{:08X} forced={:08X}/{:08X}", layers, held, masks.cachedUser, masks.cachedOther, masks.forcedUser, masks.forcedOther);
				return out + " | " + PlayerInputFacts() + " | " + SyncAnimMark::Describe() + " | " + SneakFacts();
			}
			const auto id = ParseHex(a_args);
			if (!id || *id >= static_cast<std::uint32_t>(RE::UserEvents::INPUT_CONTEXT_ID::kTotal)) {
				return "error: usage: controls [contextHex below 21]";
			}
			const auto context = map->controlMaps[*id];
			if (!context) {
				return out + " context=none";
			}
			constexpr std::array DEVICES{ "key", "mouse", "pad" };
			for (std::size_t device = 0; device < DEVICES.size(); ++device) {
				out += std::format(" {}:", DEVICES[device]);
				for (const auto& mapping : context->deviceMappings[device]) {
					out += std::format(" {}={:X}", mapping.eventID.c_str(), mapping.inputKey);
				}
			}
			return out;
		}

		// workshop: whether workshop mode is up (its menu, from the menu watch) and the workbench nearest the
		// player. workshop enter [benchHex]: starts workshop mode at that workbench, or the nearest the game
		// lets the player use. workshop exit [reentry]: asks the game to leave it. workshop junk [radius]: the
		// nearest references workshop mode would let the player scrap, inside the workbench's build area.
		// workshop select <refHex>: makes it the highlighted piece. workshop scrap <refHex> [itemHex count]...: scraps it
		// with the game's own scrap (Workshop::ScrapReference), as if the player had. The components it gives the workbench
		// are the ones its caller hands it (workshop mode's scrap works them out from the piece's recipe first): the
		// pairs given, or none.
		std::string Workshop(std::string_view a_args)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->GetParentCell()) {
				return "error: not in game";
			}
			const auto args = SplitArgs(a_args);
			const auto bench = RE::Workshop::FindNearestValidWorkshop(*player);
			const auto mode = [&] {
				return std::format("menu={} for={:.1f} bench={:08X} inArea={} {}", MenuWatch::IsOpen("WorkshopMenu"sv),
					std::chrono::duration<float>(MenuWatch::OpenFor("WorkshopMenu"sv)).count(), bench ? bench->GetFormID() : 0,
					bench && RE::Workshop::IsLocationWithinBuildableArea(*bench, player->data.location), WorkshopSync::HeldForDev());
			};
			if (args.empty()) {
				return mode();
			}
			if (args[0] == "enter") {
				const auto target = args.size() > 1 ? LookupRef(args[1]) : bench;
				if (!target || !WorkshopSync::IsWorkbenchAnchor(target)) {
					return "error: no workbench (stand in a settlement's build area, or give one)";
				}
				RE::Workshop::StartWorkshop(target);
				return std::format("entering at {:08X}", target->GetFormID());
			}
			if (args[0] == "exit") {
				RE::Workshop::RequestExitWorkshop(args.size() > 1 && args[1] == "reentry");
				return "exit requested";
			}
			if (args[0] == "junk") {
				if (!bench) {
					return "error: no workbench near";
				}
				const float radius = args.size() > 1 ? ParseFloat(args[1]).value_or(1500.0f) : 1500.0f;
				std::vector<std::pair<float, RE::TESObjectREFR*>> found;
				RE::TES::GetSingleton()->ForEachReferenceInRange(player->data.location, radius, [&](RE::TESObjectREFR* a_ref) {
					if (a_ref && a_ref != player && !a_ref->As<RE::Actor>() && !a_ref->IsDisabled() && !a_ref->IsDeleted() && a_ref->GetObjectReference() &&
						RE::Workshop::IsLocationWithinBuildableArea(*bench, a_ref->data.location) && WorkshopSync::WorkshopModeScraps(*a_ref)) {
						found.emplace_back(a_ref->data.location.GetDistance(player->data.location), a_ref);
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
				std::ranges::sort(found, {}, &std::pair<float, RE::TESObjectREFR*>::first);
				std::string out;
				for (std::size_t i = 0; i < found.size() && i < 8; ++i) {
					const auto [distance, ref] = found[i];
					const auto base = ref->GetObjectReference();
					out += std::format("{}{:08X} base={:08X} '{}' dist={:.0f}", i ? "; " : "", ref->GetFormID(), base->GetFormID(), RE::TESFullName::GetFullName(*base), distance);
				}
				return out.empty() ? "none" : out;
			}
			if ((args[0] == "select" && args.size() == 2) || (args[0] == "scrap" && args.size() >= 2 && args.size() % 2 == 0)) {
				const auto ref = LookupRef(args[1]);
				if (!ref || ref->IsDeleted()) {
					return "error: no such reference";
				}
				if (!MenuWatch::IsOpen("WorkshopMenu"sv)) {
					return "error: not in workshop mode";
				}
				// The game takes the handle by value, which for a class with its own copy the compiler hands over as
				// a pointer to a copy: the library's by-value declaration put the handle itself where the pointer
				// goes, and the game read memory at the handle's value (it crashed selecting a generator).
				using SelectFn = void (*)(const RE::ObjectRefHandle*);
				static REL::Relocation<SelectFn> select{ RE::ID::Workshop::SetSelectedEditItem };
				const auto handle = ref->GetHandle();
				select(&handle);
				if (args[0] == "select") {
					return std::format("selected {:08X}", ref->GetFormID());
				}
				if (!WorkshopSync::WorkshopModeScraps(*ref)) {
					return "error: workshop mode doesn't scrap that";
				}
				// The library declares it with a handle smart pointer it doesn't define; that is the game's
				// intrusive pointer to the reference, as NiPointer is.
				using ScrapFn = void (*)(const RE::Workshop::ContextData&, RE::NiPointer<RE::TESObjectREFR>&, RE::BSTArray<RE::BSTTuple<RE::TESBoundObject*, std::uint32_t>>*);
				static REL::Relocation<ScrapFn> scrap{ RE::ID::Workshop::ScrapReference };
				const RE::Workshop::ContextData context{ player };
				RE::NiPointer<RE::TESObjectREFR> target{ ref };
				RE::BSTArray<RE::BSTTuple<RE::TESBoundObject*, std::uint32_t>> rewards;
				for (std::size_t i = 2; i + 1 < args.size(); i += 2) {
					const auto itemId = ParseHex(args[i]);
					const auto item = itemId ? RE::TESForm::GetFormByID<RE::TESBoundObject>(*itemId) : nullptr;
					std::uint32_t count = 0;
					std::from_chars(args[i + 1].data(), args[i + 1].data() + args[i + 1].size(), count);
					if (!item || count == 0) {
						return "error: workshop scrap <refHex> [itemHex count]...";
					}
					rewards.push_back(RE::BSTTuple<RE::TESBoundObject*, std::uint32_t>{ item, count });
				}
				scrap(context, target, &rewards);
				return std::format("scrapped {:08X} disabled={} deleted={} parts={}", ref->GetFormID(), ref->IsDisabled(), ref->IsDeleted(), rewards.size());
			}
			return "error: usage: workshop [enter [benchHex] | exit [reentry] | junk [radius] | select <refHex> | scrap <refHex>]";
		}

		// The dialogue menu as the UI holds it, for telling a menu that ignores input from input that never
		// reached it: whether it is on the menu stack and the uppermost menu, whether it handles input at all,
		// whether its option buttons are shown, and the input context it put up. Takes a reference to the
		// menu for the moment it reads it, here on the main thread (the stress loop doesn't ask this).
		std::string DialogueMenuState()
		{
			const auto ui = RE::UI::GetSingleton();
			if (!ui) {
				return "menu=none";
			}
			const auto menu = ui->GetMenu("DialogueMenu"sv);
			if (!menu || !IsGameObject(menu.get(), RE::VTABLE::DialogueMenu)) {
				return "menu=none";
			}
			const auto dialogue = static_cast<RE::DialogueMenu*>(menu.get());
			const auto& stack = ui->menuStack;
			const char* top = !stack.empty() && stack.back() ? stack.back()->menuName.c_str() : "";
			return std::format("menu=yes onStack={} uppermost={} topMenu='{}' handlesInput={} buttonsShown={} lookingAtPlayer={} context={:X} menuContext={:X} layer={} flags={:08X}",
				dialogue->OnStack(), !stack.empty() && stack.back().get() == menu.get(), top ? top : "", dialogue->inputEventHandlingEnabled, dialogue->areButtonsShown,
				dialogue->isLookingAtPlayer, static_cast<std::int32_t>(dialogue->currentContext), static_cast<std::int32_t>(dialogue->inputContext.get()),
				dialogue->inputLayer != nullptr, dialogue->menuFlags.underlying());
		}

		// dialogue [menu]: the conversation the player is in, and whether the speaker is saying something; the
		// input the game lets through now (the enable manager's user event flags) and the stacked input
		// contexts. With menu, the dialogue menu itself (DialogueMenuState). dialogue reset [scene]: the reset a
		// conversation ends with, and with scene overSceneActor cleared too (Dialogue::ResetForTest).
		std::string Dialogue(std::string_view a_args)
		{
			if (a_args == "menu") {
				return DialogueMenuState();
			}
			if (a_args == "reset" || a_args == "reset scene") {
				return ::Dialogue::ResetForTest(a_args == "reset scene");
			}
			if (!a_args.empty()) {
				return "error: usage: dialogue [menu|reset|reset scene]";
			}
			const auto topics = ::Dialogue::TopicManager();  // not RE::MenuTopicManager::GetSingleton(): see game/Dialogue.cpp
			if (!topics) {
				return "none";
			}
			const auto speaker = topics->speaker.get();
			const auto actor = speaker ? speaker->As<RE::Actor>() : nullptr;
			const auto last = topics->lastSpeaker.get();
			const bool dialogueMenu = OpenMenus::Open(OpenMenus::Menu::kDialogue);
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto scene = player ? player->GetCurrentScene() : nullptr;
			return std::format("last={:08X} dialogueMenu={} menuOpen={} inDialogue={} allowInput={} speaker={:08X} talking={} voiceTimer={:.2f} overSceneActor={} playerScene={:08X} inputFlags={:08X} contexts={} {}",
				last ? last->GetFormID() : 0, dialogueMenu, topics->menuOpen, RE::IsPlayerInDialogue(), topics->allowInput, speaker ? speaker->GetFormID() : 0,
				speaker ? speaker->IsTalking() : false, actor ? actor->voiceTimer : -1.0f, topics->overSceneActor, scene ? scene->GetFormID() : 0,
				InputLayers::Read().cachedUser, ContextStack(), ::Dialogue::Describe());
		}

		// markers [text|formid]: map markers (name from their data, or the one with that form ID) with the first bytes of their data
		// (the first is the marker's flags, MapMarkerLayout: 01 seen, 02 can travel).
		std::string Markers(std::string_view a_args)
		{
			std::string result;
			int         count = 0;
			int         total = 0;
			const auto& [map, lock] = RE::TESForm::GetAllForms();
			RE::BSAutoReadLock l{ lock };
			if (!map) {
				return "none";
			}
			for (const auto& [id, form] : *map) {
				const auto ref = form ? form->As<RE::TESObjectREFR>() : nullptr;
				const auto extra = ref && ref->extraList ? ref->extraList->GetByType<RE::ExtraMapMarker>() : nullptr;
				if (!extra || !extra->mapMarkerData) {
					continue;
				}
				++total;
				const auto marker = MapMarkerLayout::Of(extra->mapMarkerData);
				const auto bytes = reinterpret_cast<const std::uint8_t*>(extra->mapMarkerData);  // for the hex dump below
				const std::string_view markerName = marker->name.c_str() ? marker->name.c_str() : "";
				if (!a_args.empty() && markerName.find(a_args) == std::string_view::npos && std::format("{:08X}", id) != a_args) {
					continue;
				}
				if (count >= 12) {
					continue;
				}
				std::string hex;
				for (int i = 0x10; i < 0x14; ++i) {
					hex += std::format("{:02X}{}", bytes[i], (i % 4 == 3) ? " " : "");
				}
				result += std::format("{}{:08X} '{}' [{}]", count++ ? "; " : "", id, markerName, hex);
			}
			return std::format("{} markers: {}", total, result);
		}

		// voice [talk|loop on|off]: record without the key, or hear our own voice.
		std::string VoiceCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.size() == 2 && (args[0] == "talk" || args[0] == "loop")) {
				(args[0] == "talk" ? Voice::SetForceTalk : Voice::SetLoopback)(args[1] == "on");
			} else if (!args.empty()) {
				return "error: usage: voice [talk|loop on|off]";
			}
			return Voice::Describe();
		}

		// echo on|off [dx dy]: a puppet mirrors the local player, offset by (dx, dy).
		std::string Echo(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty() || (args[0] != "on" && args[0] != "off")) {
				return "error: usage: echo on|off [dx dy]";
			}
			const float dx = args.size() > 1 ? ParseFloat(args[1]).value_or(150.0f) : 150.0f;
			const float dy = args.size() > 2 ? ParseFloat(args[2]).value_or(0.0f) : 0.0f;
			Session::SetEcho(args[0] == "on", dx, dy);
			return "ok";
		}

		// The reference poison disabled, and when: it is deleted only a while later.
		std::uint32_t                         poisonId = 0;
		std::chrono::steady_clock::time_point poisonDisabledAt{};

		// The fade guard (FadeWatch): its state; "in" fades the screen back in; "stuck" fades it out to stay, as the
		// session's doing, for the guard to fade back in after FadeGuard::STUCK_AFTER of play.
		std::string FadeCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty()) {
				return std::format("{} faderMenu={}", FadeWatch::Describe(), OpenMenus::Open(OpenMenus::Menu::kFader));
			}
			if (args[0] == "in") {
				return FadeWatch::FadeIn() ? "queued" : "error: no script VM";
			}
			if (args[0] == "stuck") {
				FadeWatch::Arm("faded the screen out to stay (dev command)");
				return FadeWatch::FadeOutAndStay() ? "queued" : "error: no script VM";
			}
			return "error: fade [in | stuck]";
		}

		// saveguard [strays | rtti <global offset> | exclude <ref> | poison <ref> <save name>]
		// strays lists each stray with whose it is and what a save and a load would do with it.
		// rtti names the class of the object a global of the game's points to (checks an address).
		// poison deletes a created reference and saves at once, the way a stand-in reached saves: the first
		// call disables it, a call a second or more later deletes it and saves. (Disabling and deleting in
		// one frame crashed a physics job still handling its collision; see RemotePlayers' graveyard.)
		std::string ObjectsCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			std::string joined;
			for (const auto& arg : args) {
				joined += (joined.empty() ? "" : " ") + std::string(arg);
			}
			return MovedObjects::Command(joined);
		}

		// destruct: what is shared of destructible objects (Destructibles: cars, barrels); `near [radius]` lists those around the
		// player with their health and stages, `probe <ref>` one.
		std::string DestructCommand(std::string_view a_args)
		{
			const auto  args = SplitArgs(a_args);
			std::string joined;
			for (const auto& arg : args) {
				joined += (joined.empty() ? "" : " ") + std::string(arg);
			}
			return Destructibles::Command(joined);
		}

		// gifts: weapons and armor given through a container (Gifts.h): status; list; view <ref> / close (what the container menu's
		// show and close do); count <ref> <item>; take / put <ref> <item> [count] (a transfer as the menu makes one).
		std::string GiftsCommand(std::string_view a_args)
		{
			const auto  args = SplitArgs(a_args);
			std::string joined;
			for (const auto& arg : args) {
				joined += (joined.empty() ? "" : " ") + std::string(arg);
			}
			return Gifts::Command(joined);
		}

		// trade: giving a friend an item directly (Trades.h): status; open <player id> (the press on them); close (as our player
		// closes the window: what is in it is given); back <player id> (what they haven't taken yet, taken back).
		std::string TradeCommand(std::string_view a_args)
		{
			const auto  args = SplitArgs(a_args);
			std::string joined;
			for (const auto& arg : args) {
				joined += (joined.empty() ? "" : " ") + std::string(arg);
			}
			return Trades::Command(joined);
		}

		// report: writes the bug report now, as the menu's About page does (BugReport.h), and says where (the user's folder
		// as %USERPROFILE%). For the rig: the report's file can then be read back and checked for what it must not hold.
		// report friends asks the others for theirs too, as the button beside it does, and report status says how that goes and
		// whether we are asked. There is no command that says yes: that is the player's, in the menu.
		std::string BugReportCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (!args.empty() && args[0] == "status") {
				return FriendReports::Describe();
			}
			if (!args.empty() && args[0] == "friends") {
				if (Session::LocalId() == 0) {
					return "error: not in a session";
				}
				const auto file = FriendReports::Ask(Session::LocalId()).file;
				return file.empty() ? "error: ours couldn't be written" : "report=" + file;
			}
			const auto result = BugReport::Write(BugReport::Why::kDev);
			return result.written ? "report=" + result.shown : "error: " + result.error;
		}

		// crashtest <read|write|cpp|stack|abort|terminate> [thread]: crashes the game on purpose, for the crash report's rig test (CrashReport.h).
		// On the main thread (this handler runs there; the channel then times out waiting for it), or with `thread` on a
		// plain thread made for it. cpp always takes a thread of its own: the channel's and the frame's guards would catch a
		// throw here. Dev channel only, as every command here.
		std::string CrashTest(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			std::optional<CrashWatch::Kind> kind;
			if (!args.empty()) {
				if (args[0] == "read") {
					kind = CrashWatch::Kind::kRead;
				} else if (args[0] == "write") {
					kind = CrashWatch::Kind::kWrite;
				} else if (args[0] == "cpp") {
					kind = CrashWatch::Kind::kCpp;
				} else if (args[0] == "stack") {
					kind = CrashWatch::Kind::kStack;
				} else if (args[0] == "abort") {
					kind = CrashWatch::Kind::kAbort;
				} else if (args[0] == "terminate") {
					kind = CrashWatch::Kind::kTerminate;
				}
			}
			if (!kind) {
				return "error: crashtest <read|write|cpp|stack|abort|terminate> [thread]";
			}
			const bool ownThread = args.size() > 1 && args[1] == "thread";
			if (*kind == CrashWatch::Kind::kCpp || ownThread) {
				CrashWatch::CrashOnNewThread(*kind);
				return "ok: crashing on a thread of its own";
			}
			CrashWatch::CrashNow(*kind);
		}

		// storage: shared storage (Storage.h): status; owners; keeper <ref>; view <ref> / close (what the container menu's show and close do);
		// count <ref> <item>; take / put <ref> <item> [count] (a transfer between our player and the container, as the menu makes one);
		// gear: whether our half of weapons and armor in the pile is on; rule <ref> [everyone |
		// owner | chosen [+<player id>] [-<player id>] ...]: who may use it, asked of the server as its owner; without one, how it is.
		std::string StorageCommand(std::string_view a_args)
		{
			const auto  args = SplitArgs(a_args);
			std::string joined;
			for (const auto& arg : args) {
				joined += (joined.empty() ? "" : " ") + std::string(arg);
			}
			return Storage::Command(joined);
		}

		std::string SaveGuardCommand(std::string_view a_args)
		{
			const auto args = SplitArgs(a_args);
			if (args.empty()) {
				return SaveGuard::Describe();
			}
			if (args[0] == "strays") {
				return SaveGuard::ListStrays();
			}
			if (args[0] == "rtti" && args.size() > 1) {
				const auto offset = ParseHex(args[1]);
				if (!offset) {
					return "error: rtti <hex offset>";
				}
				const auto object = SaveGuard::ReadGlobal(*offset);
				if (!object) {
					return "error: that address can't be read";
				}
				return std::format("{:X} -> {} {}", *offset, *object, SaveGuard::TypeName(*object));
			}
			if (args[0] == "exclude" && args.size() > 1) {
				const auto ref = LookupRef(args[1]);
				if (!ref) {
					return "error: no such reference";
				}
				return SaveGuard::Exclude(ref) ? "removed" : "no record";
			}
			if (args[0] == "poison" && args.size() > 2) {
				const auto ref = LookupRef(args[1]);
				if (!ref) {
					return "error: no such reference";
				}
				if (!ref->IsCreated()) {
					return "error: refusing to delete a reference from a plugin file";
				}
				const auto now = std::chrono::steady_clock::now();
				if (poisonId != ref->GetFormID() || !ref->IsDisabled()) {
					EffectTasks::Retire(ref);
					ref->Disable();
					poisonId = ref->GetFormID();
					poisonDisabledAt = now;
					return "disabled; poison it again in a second to delete it and save";
				}
				if (now - poisonDisabledAt < 1s) {
					return "error: disabled less than a second ago; try again";
				}
				poisonId = 0;
				ref->SetDelete(true);
				ConsoleQueue::Run(std::format("save {}", args[2]));
				return "ok";
			}
			return "error: saveguard [strays | rtti <offset> | exclude <ref> | poison <ref> <name>]";
		}

		// devhud [on|off]: the developer HUD's state, turned on or off for this run if asked (the ini is left alone).
		std::string DevHudState(std::string_view a_args)
		{
			if (a_args == "on" || a_args == "off") {
				Config::Mutable().developerHud = a_args == "on";
			}
			return UiDevHud::Describe();
		}

		std::string TalkHudState(std::string_view)
		{
			return UiTalkHud::Describe();
		}

		std::string PingHudState(std::string_view)
		{
			return UiPingHud::Describe();
		}

		struct Entry
		{
			std::string_view name;
			Handler          handler;
		};

		constexpr std::array COMMANDS{
			Entry{ "status", Status },
			Entry{ "devhud", DevHudState },
			Entry{ "talkhud", TalkHudState },
			Entry{ "pinghud", PingHudState },
			Entry{ "frames", Frames },
			Entry{ "perf", PerfStats },
			Entry{ "stall", Stall },
			Entry{ "pos", Pos },
			Entry{ "console", Console },
			Entry{ "turnto", TurnTo },
			Entry{ "aimat", AimAt },
			Entry{ "crosshair", Crosshair },
			Entry{ "nodes", Nodes },
			Entry{ "node", Node },
			Entry{ "tints", Tints },
			Entry{ "gunparts", GunParts },
			Entry{ "key", KeyPress },
			Entry{ "focus", Focus },
			Entry{ "pad", VirtualPad::Command },
			Entry{ "walkto", VirtualPad::WalkTo },
			Entry{ "friendbot", FriendBot::Command },
			Entry{ "travelto", FriendBot::Travel },
			Entry{ "mouse", Mouse },
			Entry{ "click", Click },
			Entry{ "mousedev", MouseDev },
			Entry{ "pa", PowerArmorInfo },
			Entry{ "paframes", PowerArmorFrames },
			Entry{ "npcpa", NpcPowerArmor },
			Entry{ "findnpc", FindNpc },
			Entry{ "findref", FindRef },
			Entry{ "spawn", Spawn },
			Entry{ "spawnenemies", SpawnEnemies },
			Entry{ "safenpc", SafeNpc },
			Entry{ "actors", Actors },
			Entry{ "scenes", Scenes },
			Entry{ "containers", Containers },
			Entry{ "count", Count },
			Entry{ "av", ActorValueCommand },
			Entry{ "factions", FactionsCommand },
			Entry{ "infaction", InFactionCommand },
			Entry{ "playerenemies", PlayerEnemiesCommand },
			Entry{ "vendorinfo", VendorInfoCommand },
			Entry{ "barterinfo", BarterInfoCommand },
			Entry{ "vendorsync", VendorSyncCommand },
			Entry{ "near", NearCommand },
			Entry{ "items", Items },
			Entry{ "doors", Doors },
			Entry{ "draw", Draw },
			Entry{ "quests", Quests },
			Entry{ "objectives", Objectives },
			Entry{ "goals", [](std::string_view) { return SettlementGoals::Describe(); } },
			Entry{ "stages", Stages },
			Entry{ "questlog", QuestLog },
			Entry{ "aliases", Aliases },
			Entry{ "aliasforce", AliasForceCommand },
			Entry{ "radiantstart", RadiantStart },
			Entry{ "queststart", QuestStartCommand },
			Entry{ "storyevent", StoryEvent },
			Entry{ "questverdicts", QuestVerdicts },
			Entry{ "stories", Stories },
			Entry{ "global", Global },
			Entry{ "combat", Combat },
			Entry{ "enemies", Enemies },
			Entry{ "equipped", Equipped },
			Entry{ "biped", Biped },
			Entry{ "inventory", Inventory },
			Entry{ "contents", Contents },
			Entry{ "drops", DropsList },
			Entry{ "traps", TrapsList },
			Entry{ "deathdrops", DeathDropsCommand },
			Entry{ "dropitem", DropItem },
			Entry{ "activate", ActivateCommand },
			Entry{ "activatetext", ActivateTextCommand },
			Entry{ "itemmods", ItemModsCommand },
			Entry{ "equipstack", EquipStack },
			Entry{ "refresh3d", Refresh3D },
			Entry{ "handthrowable", HandThrowableCommand },
			Entry{ "trails", TrailsCommand },
			Entry{ "launchlog", LaunchLogCommand },
			Entry{ "enginetrace", EngineTrace::Command },
			Entry{ "findgear", FindGear },
			Entry{ "refinfo", RefInfo },
			Entry{ "describe", Describe },
			Entry{ "gap", Gap },
			Entry{ "sharewhy", ShareWhy },
			Entry{ "npcname", NpcNameCommand },
			Entry{ "sharehold", ShareHold },
			Entry{ "openstate", OpenState },
			Entry{ "enablechain", EnableChainCommand },
			Entry{ "gate", Gate },
			Entry{ "scriptvars", ScriptVars },
			Entry{ "scripts", ScriptsCommand },
			Entry{ "setpos", SetPos },
			Entry{ "breakpos", PlayerOutOfWorld::BreakPosition },
			Entry{ "paclimb", PaClimb },
			Entry{ "puppet", Puppet },
			Entry{ "puppetvoice", PuppetVoice },
			Entry{ "puppetdrive", PuppetDrive },
			Entry{ "puppetlegs", PuppetLegs },
			Entry{ "sneakwalk", SneakWalkCommand },
			Entry{ "legsprobe", LegsProbe },
			Entry{ "standin", StandIn },
			Entry{ "standindraw", StandInDrawTest },
			Entry{ "standinpass", StandInPassTest },
			Entry{ "standinfactions", StandInFactionsCommand },
			Entry{ "lifts", LiftsTest },
			Entry{ "presspast", PressPastTest },
			Entry{ "weapontail", WeaponTailTest },
			Entry{ "ccflags", CharacterControllerFlags },
			Entry{ "seat", Seat },
			Entry{ "rideseat", RideSeat },
			Entry{ "lounger", Lounger },
			Entry{ "benchwatch", BenchWatchCommand },
			Entry{ "pathto", PathTo },
			Entry{ "papyrus", CallPapyrus },
			Entry{ "scriptping", ScriptPingCommand },
			Entry{ "companions", CompanionsCommand },
			Entry{ "attacks", AttacksCommand },
			Entry{ "flags", Flags },
			Entry{ "net", Net },
			Entry{ "log", LogCommand },
#ifdef F4MP_RUN_MAP
			Entry{ "runmap", RunMapCommand },
#endif
			Entry{ "echo", Echo },
			Entry{ "voice", VoiceCommand },
			Entry{ "markers", Markers },
			Entry{ "dialogue", Dialogue },
			Entry{ "topics", Topics },
			Entry{ "say", Say },
			Entry{ "npcvoice", NpcVoice },
			Entry{ "voiceline", VoiceLine },
			Entry{ "menu", Menu },
			Entry{ "mpmenu", MpMenu },
			Entry{ "mods", Mods },
			Entry{ "hostctl", HostCtl },
			Entry{ "god", God },
			Entry{ "hotkeys", HotkeysCommand },
			Entry{ "paused", Paused },
			Entry{ "timescale", TimeScale },
			Entry{ "vsync", FastLoad::Command },
			Entry{ "vatstime", VatsTimeCommand },
			Entry{ "vatstargets", VatsTargetsCommand },
			Entry{ "menuclock", MenuClockCommand },
			Entry{ "rules", Rules },
			Entry{ "idles", Idles },
			Entry{ "steam", SteamCommand },
			Entry{ "animlog", AnimLog },
			Entry{ "party", PartyCommand },
			Entry{ "edid", EditorId },
			Entry{ "forms", Forms },
			Entry{ "refs", Refs },
			Entry{ "trace", TraceCmd },
			Entry{ "netsim", NetSimCmd },
			Entry{ "fuzz", Fuzz },
			Entry{ "named", Named },
			Entry{ "lights", Lights },
			Entry{ "gfx", Gfx },
			Entry{ "gfxset", GfxSet },
			Entry{ "weapsound", WeapSound },
			Entry{ "proj", Proj },
			Entry{ "muzzle", Muzzle },
			Entry{ "playsound", PlaySoundCmd },
			Entry{ "sounds", Sounds },
			Entry{ "radio", [](std::string_view a_args) { return Radio::Command(a_args); } },
			Entry{ "gs", GameSettings },
			Entry{ "graph", Graph },
			Entry{ "anim", Anim },
			Entry{ "aim", AimCommand },
			Entry{ "event", AnimEvent },
			Entry{ "throw", Throw },
			Entry{ "projoff", ProjOff },
			Entry{ "hitevents", HitEventsCommand },
			Entry{ "eventtap", EventTapCommand },
			Entry{ "remove", Remove },
			Entry{ "facemask", FaceMask },
			Entry{ "looks", Looks },
			Entry{ "friendlight", FriendLight },
			Entry{ "piplight", PipLight },
			Entry{ "sneak", Sneak },
			Entry{ "motion", MotionInfo },
			Entry{ "gear", Gear },
			Entry{ "mirror", Mirror },
			Entry{ "sneaking", SneakCommand },
			Entry{ "rolls", RollsCommand },
			Entry{ "ghosts", Ghosts },
			Entry{ "wsreport", WsReport },
			Entry{ "saveguard", SaveGuardCommand },
			Entry{ "fade", FadeCommand },
			Entry{ "wsbenches", WsBenches },
			Entry{ "wslink", WsLink },
			Entry{ "wsunlink", WsUnlink },
			Entry{ "wsinfo", WsInfo },
			Entry{ "wsputaway", WsPutAway },
			Entry{ "wsracks", WsRacks },
			Entry{ "wsres", WsRes },
			Entry{ "wsnumbers", WsNumbers },
			Entry{ "wswire", WsWire },
			Entry{ "wsgrid", WsGrid },
			Entry{ "wspower", WsPower },
			Entry{ "wsdamage", WsDamage },
			Entry{ "wsuse", WsUse },
			Entry{ "wsfinish", WsFinish },
			Entry{ "wsmode", WsMode },
			Entry{ "wsscrap", WsScrap },
			Entry{ "wsstore", WsStore },
			Entry{ "wsmove", WsMove },
			Entry{ "wsstack", WsStack },
			Entry{ "wsstored", WsStored },
			Entry{ "menus", Menus },
			Entry{ "menuicons", MenuIconsCommand },
			Entry{ "menubadges", MenuBadgesCommand },
			Entry{ "placing", PlacingCommand },
			Entry{ "vehicles", [](std::string_view) { return VehicleModels::Describe(); } },
			Entry{ "vehiclebody", [](std::string_view) { return VehicleModels::DescribeOurs(); } },
			Entry{ "vehicleseat", [](std::string_view a_args) { return PassengerSeat::Command(a_args); } },
			Entry{ "friendmap", FriendMapCommand },
			Entry{ "input", Input },
			Entry{ "controls", Controls },
			Entry{ "syncmark", SyncMark },
			Entry{ "syncanims", SyncAnims },
			Entry{ "armpose", ArmPoseCommand },
			Entry{ "idlefile", IdleFileCommand },
			Entry{ "crawlpose", [](std::string_view) { return CrawlPose::Describe(); } },
			Entry{ "nopush", NoPushCommand },
			Entry{ "gamekeys", [](std::string_view) { return GameKeys::Describe(); } },
			Entry{ "pairidle", PairIdle },
			Entry{ "pairstop", PairStop },
			Entry{ "workshop", Workshop },
			Entry{ "objects", ObjectsCommand },
			Entry{ "destruct", DestructCommand },
			Entry{ "gifts", GiftsCommand },
			Entry{ "trade", TradeCommand },
			Entry{ "storage", StorageCommand },
			Entry{ "crashtest", CrashTest },
			Entry{ "report", BugReportCommand },
		};
	}

	void Frame()
	{
		TraceFrame();
		GraphProbe::Frame();
		InputFrame();
		MenuClock::Frame();
		MouseFrame();
		VirtualPad::Frame();
		FriendBot::Frame();
		ScriptPingFrame();
		Radio::DevFrame();
		if (!turn.active) {
			return;
		}
		const auto now = std::chrono::steady_clock::now();
		float t = turn.end > turn.start ? std::chrono::duration<float>(now - turn.start).count() / std::chrono::duration<float>(turn.end - turn.start).count() : 1.0f;
		t = std::clamp(t, 0.0f, 1.0f);
		const float eased = t * t * (3.0f - 2.0f * t);  // smoothstep: slow start, slow stop
		float yaw = turn.startYaw + (turn.endYaw - turn.startYaw) * eased;
		while (yaw < 0.0f) yaw += 360.0f;
		while (yaw >= 360.0f) yaw -= 360.0f;
		const float pitch = turn.startPitch + (turn.endPitch - turn.startPitch) * eased;
		ConsoleQueue::Run(std::format("player.setangle z {:.2f}", yaw));
		ConsoleQueue::Run(std::format("player.setangle x {:.2f}", pitch));
		if (t >= 1.0f) {
			turn.active = false;
		}
	}

	Handler Find(std::string_view a_name)
	{
		for (const auto& entry : COMMANDS) {
			if (entry.name == a_name) {
				return entry.handler;
			}
		}
		return nullptr;
	}

	std::string Help()
	{
		std::string out = "commands: ping, help, texwait, havoknan, formtype";
		for (const auto& entry : COMMANDS) {
			out += ", ";
			out += entry.name;
		}
		return out;
	}
}
