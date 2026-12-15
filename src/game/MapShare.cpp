#include "game/MapShare.h"

#include "game/ConsoleQueue.h"
#include "game/MapFlags.h"
#include "game/MapMarkerLayout.h"

#include "Config.h"
#include "game/Hud.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/Story.h"
#include "game/WorldSync.h"
#include "Text.h"
#include "trace/Mark.h"

namespace MapShare
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr auto POLL_INTERVAL = 2s;
		using MapFlags::CAN_TRAVEL;
		using MapFlags::SHARED;

		std::vector<std::uint32_t>                       markerIds;  // every map marker, found once
		bool                                             scanned = false;
		std::unordered_map<std::uint32_t, std::uint8_t>  known;      // flags last seen
		std::unordered_map<std::uint32_t, std::uint8_t>  landing;    // a friend's showmap on its way: the flags it leaves (MapFlags)
		bool                                             baselined = false;
		std::vector<Protocol::MarkersFound>              waiting;    // until we're in the world
		std::vector<std::vector<std::uint8_t>>           outgoing;
		Clock::time_point                                nextPoll{};
		Clock::time_point                                feedWindow{};
		int                                              feedShown = 0;
		std::uint32_t                                    reported = 0;
		std::uint32_t                                    applied = 0;
		Clock::time_point                                lastDiscovery{};

		const MapMarkerLayout::Mirror* MarkerData(std::uint32_t a_id)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			const auto extra = ref && ref->extraList ? ref->extraList->GetByType<RE::ExtraMapMarker>() : nullptr;
			return extra ? MapMarkerLayout::Of(extra->mapMarkerData) : nullptr;
		}

		std::optional<std::uint8_t> Flags(std::uint32_t a_id)
		{
			const auto data = MarkerData(a_id);
			return data ? std::optional{ static_cast<std::uint8_t>(data->flags & SHARED) } : std::nullopt;
		}

		std::string NameOf(std::uint32_t a_id)
		{
			const auto data = MarkerData(a_id);
			const auto name = data ? data->name.c_str() : nullptr;
			return name ? name : "";
		}

		// Map markers are persistent references: loaded with the game data and never deleted.
		void Scan()
		{
			scanned = true;
			const auto& [map, lock] = RE::TESForm::GetAllForms();
			RE::BSAutoReadLock l{ lock };
			if (!map) {
				return;
			}
			for (const auto& [id, form] : *map) {
				const auto ref = form ? form->As<RE::TESObjectREFR>() : nullptr;
				if (ref && Protocol::IsShareableRef(id) && ref->extraList && ref->extraList->GetByType<RE::ExtraMapMarker>()) {
					markerIds.push_back(id);
				}
			}
			REX::INFO("MapShare: {} map markers", markerIds.size());
		}

		void Poll()
		{
			Protocol::MarkersFound found;
			for (const auto id : markerIds) {
				const auto flags = Flags(id);
				if (!flags) {
					continue;
				}
				const auto on = landing.find(id);
				const auto counted = MapFlags::Count(*flags, on != landing.end() ? std::optional<std::uint8_t>{ on->second } : std::optional<std::uint8_t>{});
				if (on != landing.end() && counted.landed) {
					landing.erase(on);
				}
				auto&              last = known[id];
				const std::uint8_t gained = MapFlags::Gained(counted.flags, last);
				last = counted.flags;
				if (baselined && gained != 0) {
					found.markers.push_back({ id, *flags });
					lastDiscovery = Clock::now();
				}
			}
			baselined = true;
			for (std::size_t i = 0; i < found.markers.size(); i += Protocol::MAX_MARKERS_PER_PACKET) {
				const auto end = (std::min)(found.markers.size(), i + Protocol::MAX_MARKERS_PER_PACKET);
				outgoing.push_back(Protocol::Encode(Protocol::MarkersFound{ 0, { found.markers.begin() + i, found.markers.begin() + end } }, Protocol::MessageType::kReportMarkers));
				reported += static_cast<std::uint32_t>(end - i);
			}
		}

		void ApplyNow(const Protocol::MarkersFound& a_found)
		{
			std::vector<std::string> discovered;
			for (const auto& marker : a_found.markers) {
				const auto flags = Flags(marker.refId);
				const std::uint8_t want = marker.flags & SHARED;
				if (!flags || (*flags & want) == want) {
					continue;
				}
				// The console command records the change for the save (writing the flags wouldn't).
				Trace::Mark(Trace::MarkId::kMapApply, marker.refId, want);  // the engine trace's ring, when it records
				ConsoleQueue::Run(std::format("showmap {:08X}{}", marker.refId, (want & CAN_TRAVEL) ? " 1" : ""));
				// Not our discovery. The command is queued (it runs in the walk of the console queue, after this frame's work:
				// ConsoleQueue), so the marker reads its old flags until then: what it will leave is written down, for Poll.
				const auto expected = MapFlags::AfterShowMap(*flags, (want & CAN_TRAVEL) != 0);
				landing[marker.refId] = expected;
				known[marker.refId] = expected;
				++applied;
				if ((want & CAN_TRAVEL) && !(*flags & CAN_TRAVEL)) {
					discovered.push_back(NameOf(marker.refId));
				}
			}
			if (a_found.playerId == 0 || discovered.empty()) {
				return;
			}
			const auto who = RemotePlayers::NameOf(a_found.playerId);
			const auto now = Clock::now();
			if (now >= feedWindow) {
				feedWindow = now + 5s;
				feedShown = 0;
			}
			for (const auto& name : discovered) {
				if (!name.empty() && ++feedShown <= 3) {
					Hud::Notify(Text::Format("map.discovered", { { "player", who.empty() ? Text::Get("party.a_friend") : who }, { "place", name } }));
				}
			}
		}
	}

	void Frame()
	{
		// Not while the UI is held (a loading screen, a save or load, the moments after; see UiHold): the engine
		// is rebuilding its menus, the map among them, and a marker's change waits (Apply queues it).
		if (!Config::Get().shareMap || !WorldSync::InWorld() || !Hud::IsSettled() || Story::InOpening()) {
			return;
		}
		if (!scanned) {
			Scan();
		}
		for (const auto& found : std::exchange(waiting, {})) {
			ApplyNow(found);
		}
		const auto now = Clock::now();
		if (now >= nextPoll) {
			nextPoll = now + POLL_INTERVAL;
			Poll();
		}
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void Apply(const Protocol::MarkersFound& a_found)
	{
		if (!Config::Get().shareMap) {
			return;
		}
		if (!WorldSync::InWorld() || !Hud::IsSettled() || Story::InOpening() || !scanned) {
			if (waiting.size() < 256) {
				waiting.push_back(a_found);
			}
			return;
		}
		ApplyNow(a_found);
	}

	Clock::time_point LastDiscovery()
	{
		return lastDiscovery;
	}

	void Rebaseline()
	{
		known.clear();
		landing.clear();  // a load drops what the console still held of ours (ConsoleQueue)
		baselined = false;
	}

	void Reset()
	{
		waiting.clear();
		outgoing.clear();
	}

	std::string Describe()
	{
		std::size_t discovered = 0;
		for (const auto& [id, flags] : known) {
			discovered += (flags & CAN_TRAVEL) != 0;
		}
		return std::format("map: markers={} discovered={} reported={} applied={} waiting={}", markerIds.size(), discovered, reported, applied, waiting.size());
	}
}
