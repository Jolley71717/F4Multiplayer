#include "game/PlayAlong.h"

#include "Config.h"
#include "DevCommands.h"
#include "Platform.h"
#include "game/Equipment.h"
#include "game/FriendBot.h"
#include "game/GameStop.h"
#include "game/Hud.h"
#include "game/NpcSync.h"
#include "game/OpenMenus.h"
#include "game/PadPlan.h"
#include "game/PlayAlongPlan.h"
#include "game/RemotePlayers.h"
#include "game/VirtualPad.h"
#include "net/Session.h"

#include <fstream>
#include <sstream>

namespace PlayAlong
{
	namespace
	{
		using Clock = PlayAlongPlan::Clock;

		constexpr std::string_view NOT_DEV = "error: play-along is dev channel only (bDevChannel)";

		bool Dev()
		{
			return Config::Get().devChannel;
		}

		void Log(const std::string& a_line)
		{
			REX::INFO("PlayAlong: {}", a_line);
		}

		// A HUD note for the developer at the keys: English, as the dev channel's replies are (src/TextEnglish.h: what only
		// a developer reads is not in the language files). No player sees one: every caller checks the dev channel first.
		void DevNote(const std::string& a_text)
		{
			Hud::Notify(a_text);
		}

		struct Place
		{
			std::uint32_t cell = 0;
			std::uint32_t worldspace = 0;
			friend bool operator==(const Place&, const Place&) = default;
		};

		Place PlaceOf(const RE::TESObjectCELL* a_cell)
		{
			if (!a_cell) {
				return {};
			}
			if (a_cell->IsInterior()) {
				return { a_cell->GetFormID(), 0 };
			}
			return { 0, a_cell->worldSpace ? a_cell->worldSpace->GetFormID() : 0 };
		}

		// ---- patrol ----

		std::vector<PlayAlongPlan::PatrolPoint> draft;  // patrol record's points, not saved yet
		Place                                   draftPlace;
		std::optional<PlayAlongPlan::PatrolRun> patrol;
		Clock::time_point                       nextPatrolStatus{};
		std::uint32_t                           patrolJumps = 0;

		std::filesystem::path CoursePath()
		{
			return Platform::GamePath("Data/F4SE/Plugins") / "F4Multiplayer-patrol.txt";
		}

		PlayAlongPlan::CourseFile LoadCourses()
		{
			std::ifstream file{ CoursePath(), std::ios::binary };
			if (!file) {
				return {};
			}
			std::stringstream text;
			text << file.rdbuf();
			return PlayAlongPlan::ParseCourses(text.str());
		}

		bool SaveCourses(const std::vector<PlayAlongPlan::Course>& a_courses)
		{
			std::ofstream file{ CoursePath(), std::ios::binary | std::ios::trunc };
			if (!file) {
				return false;
			}
			file << PlayAlongPlan::WriteCourses(a_courses);
			return static_cast<bool>(file);
		}

		void StopPatrol(std::string_view a_why)
		{
			if (!patrol) {
				return;
			}
			Log(std::format("patrol {} off ({}) after {} loops", patrol->Of().name, a_why, patrol->Loops()));
			patrol.reset();
			VirtualPad::LetGoAim();
		}

		std::string PatrolStatus()
		{
			if (!patrol) {
				return std::format("patrol=off draft={} points", draft.size());
			}
			const auto& point = patrol->Target();
			return std::format("patrol={} loop={} point={}/{} leg={} to=({:.0f},{:.0f},{:.0f}) jumps={} draft={} points", patrol->Of().name, patrol->Loops() + 1,
				patrol->Index() + 1, patrol->Of().points.size(), PlayAlongPlan::Name(point.leg), point.at.x, point.at.y, point.at.z, patrolJumps, draft.size());
		}

		void PressJump()
		{
			++patrolJumps;
			VirtualPad::Command(std::format("button {} 150", PadPlan::ButtonList(VirtualPad::ButtonFor("Jump", 0x8000))));
		}

		// ---- mark ----

		std::uint32_t                          marks = 0;
		std::vector<std::vector<std::uint8_t>> outgoing;
		bool                                   moveMode = false;

		std::string SessionLine()
		{
			const auto status = Session::GetStatus();
			std::string_view link = "none";
			switch (status.link) {
			case Session::Status::Link::kConnecting:
				link = "connecting";
				break;
			case Session::Status::Link::kConnected:
				link = "connected";
				break;
			case Session::Status::Link::kJoined:
				link = "joined";
				break;
			default:
				break;
			}
			return std::format("link={} id={} hosting={} players={} follow={} assist={} patrol={}", link, NpcSync::LocalPlayer(), status.hosting,
				RemotePlayers::List().size() + 1, FriendBot::Following() ? "on" : "off", FriendBot::Assisting() ? "on" : "off", patrol ? patrol->Of().name : std::string{ "off" });
		}

		// The running quests a player has under way (a type, a stage past 0), by form id; at most MAX_STAGES of them.
		std::vector<std::pair<std::uint32_t, std::uint16_t>> QuestStages()
		{
			constexpr std::size_t                                MAX_STAGES = 60;
			std::vector<std::pair<std::uint32_t, std::uint16_t>> out;
			const auto                                           data = RE::TESDataHandler::GetSingleton();
			if (!data) {
				return out;
			}
			for (const auto quest : data->GetFormArray<RE::TESQuest>()) {
				if (quest && (quest->data.flags & 1) != 0 && quest->data.questType > 0 && quest->currentStage > 0) {
					out.emplace_back(quest->GetFormID(), quest->currentStage);
				}
			}
			std::ranges::sort(out);
			if (out.size() > MAX_STAGES) {
				out.resize(MAX_STAGES);
			}
			return out;
		}

		// The mark's line, from what this game knows now: where we are, every friend's stand-in and last reported spot, the
		// quests' stages and the session.
		std::string WriteMark(std::uint32_t a_number, std::uint32_t a_by, bool a_ours, std::string a_note)
		{
			PlayAlongPlan::MarkFacts mark;
			mark.number = a_number;
			mark.by = a_by;
			mark.ours = a_ours;
			mark.note = PlayAlongPlan::CleanNote(a_note);
			mark.time = std::format("{:%F %T}Z", std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now()));
			if (const auto player = RE::PlayerCharacter::GetSingleton()) {
				const auto& at = player->data.location;
				mark.at = { at.x, at.y, at.z };
				const auto place = PlaceOf(player->GetParentCell());
				mark.cell = place.cell;
				mark.worldspace = place.worldspace;
			}
			for (const auto& info : RemotePlayers::List()) {
				PlayAlongPlan::MarkFriend f;
				f.id = info.id;
				if (info.actor && info.actor->GetParentCell() && !info.actor->IsDisabled()) {
					const auto& at = info.actor->data.location;
					f.standIn = PlayAlongPlan::Point{ at.x, at.y, at.z };
					f.inPowerArmor = Equipment::InPowerArmor(info.actor);
				}
				if (const auto reported = RemotePlayers::PositionOf(info.id)) {
					f.reported = PlayAlongPlan::Point{ reported->x, reported->y, reported->z };
				}
				if (info.state) {
					f.cell = info.state->cell;
					f.worldspace = info.state->worldspace;
				}
				mark.friends.push_back(std::move(f));
			}
			mark.stages = QuestStages();
			mark.session = SessionLine();
			const auto line = PlayAlongPlan::FormatMark(mark);
			Log(line);
			return line;
		}
	}

	std::string FollowCommand(std::string_view a_args)
	{
		if (!Dev()) {
			return std::string{ NOT_DEV };
		}
		auto parsed = PlayAlongPlan::ParseFollow(a_args);
		if (const auto error = std::get_if<std::string>(&parsed)) {
			return *error;
		}
		const auto& command = std::get<PlayAlongPlan::FollowCommand>(parsed);
		switch (command.kind) {
		case PlayAlongPlan::FollowCommand::Kind::kStatus:
			return FriendBot::FollowStatus();
		case PlayAlongPlan::FollowCommand::Kind::kOff:
			{
				auto reply = FriendBot::FollowOff();
				if (patrol) {
					reply += std::format("; patrol {} still drives the pad: patrol off stops it", patrol->Of().name);
				}
				return reply;
			}
		case PlayAlongPlan::FollowCommand::Kind::kOn:
			StopPatrol("follow");
			return FriendBot::Follow(command.player, command.followProcedure, command.allowTravel);
		}
		return {};
	}

	std::string AssistCommand(std::string_view a_args)
	{
		if (!Dev()) {
			return std::string{ NOT_DEV };
		}
		auto parsed = PlayAlongPlan::ParseAssist(a_args);
		if (const auto error = std::get_if<std::string>(&parsed)) {
			return *error;
		}
		if (const auto on = std::get<std::optional<bool>>(parsed)) {
			FriendBot::SetAssist(*on);
		}
		return std::format("assist={}{}", FriendBot::Assisting() ? "on" : "off", FriendBot::Following() ? "" : " (it takes effect with follow)");
	}

	std::string PatrolCommand(std::string_view a_args)
	{
		if (!Dev()) {
			return std::string{ NOT_DEV };
		}
		auto parsed = PlayAlongPlan::ParsePatrol(a_args);
		if (const auto error = std::get_if<std::string>(&parsed)) {
			return *error;
		}
		const auto& command = std::get<PlayAlongPlan::PatrolCommand>(parsed);
		using Kind = PlayAlongPlan::PatrolCommand::Kind;
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto cell = player ? player->GetParentCell() : nullptr;
		switch (command.kind) {
		case Kind::kStatus:
			return PatrolStatus();
		case Kind::kOff:
			StopPatrol("patrol off");
			return PatrolStatus();
		case Kind::kClear:
			draft.clear();
			return "the draft is empty";
		case Kind::kRecord:
			{
				if (!cell) {
					return "error: not in game";
				}
				const auto place = PlaceOf(cell);
				if (!draft.empty() && !(place == draftPlace)) {
					return "error: the draft's points are in another place (patrol clear first)";
				}
				draftPlace = place;
				const auto& at = player->data.location;
				draft.push_back({ command.leg, { at.x, at.y, at.z } });
				return std::format("point {}: {} to ({:.0f},{:.0f},{:.0f}); patrol save <name> keeps the course", draft.size(), PlayAlongPlan::Name(command.leg), at.x, at.y, at.z);
			}
		case Kind::kSave:
			{
				if (draft.empty()) {
					return "error: no points (patrol record adds where you stand)";
				}
				auto file = LoadCourses();
				PlayAlongPlan::PutCourse(file.courses, { command.name, draftPlace.cell, draftPlace.worldspace, draft });
				if (!SaveCourses(file.courses)) {
					return std::format("error: could not write {}", CoursePath().filename().string());
				}
				Log(std::format("course {} saved: {} points (cell {:08X} world {:08X})", command.name, draft.size(), draftPlace.cell, draftPlace.worldspace));
				return std::format("course {} saved with {} points to {}", command.name, draft.size(), CoursePath().filename().string());
			}
		case Kind::kList:
			{
				const auto  file = LoadCourses();
				std::string out = std::format("{} courses", file.courses.size());
				for (const auto& course : file.courses) {
					out += std::format("; {} ({} points, cell {:08X} world {:08X})", course.name, course.points.size(), course.cell, course.worldspace);
				}
				if (file.skipped > 0) {
					out += std::format("; {} lines not read", file.skipped);
				}
				return out;
			}
		case Kind::kStart:
			{
				if (!cell) {
					return "error: not in game";
				}
				const auto file = LoadCourses();
				const auto it = std::ranges::find(file.courses, command.name, &PlayAlongPlan::Course::name);
				if (it == file.courses.end() || it->points.empty()) {
					return std::format("error: no course '{}' with points in {}", command.name, CoursePath().filename().string());
				}
				if (!(PlaceOf(cell) == Place{ it->cell, it->worldspace })) {
					return std::format("error: course {} is in cell {:08X} world {:08X}; we are elsewhere", it->name, it->cell, it->worldspace);
				}
				FriendBot::StopFollow("a patrol");
				StopPatrol("another patrol");
				patrol.emplace(*it, Clock::now());
				patrolJumps = 0;
				Log(std::format("patrol {} on: {} points in a loop", it->name, it->points.size()));
				return PatrolStatus();
			}
		}
		return {};
	}

	std::string MarkCommand(std::string_view a_args)
	{
		if (!Dev()) {
			return std::string{ NOT_DEV };
		}
		const auto note = PlayAlongPlan::CleanNote(a_args);
		const auto number = ++marks;
		const auto by = NpcSync::LocalPlayer();
		const auto line = WriteMark(number, by, true, note);
		if (by != 0) {
			outgoing.push_back(Protocol::Encode(Protocol::DevMark{ 0, number, note }, Protocol::MessageType::kReportDevMark));
		}
		DevNote(std::format("MARK {} written{}", number, by != 0 ? " (asked of the others too)" : ""));
		return line;
	}

	void MarkKey()
	{
		if (Dev()) {
			MarkCommand("");
		}
	}

	void MoveModeKey()
	{
		if (!Dev()) {
			return;
		}
		// `puppetdrive move on|off` is the stand-ins' engine movement mode's own dev command; called by its name, so a build
		// without it answers with its usage (an error) and nothing changes.
		const bool on = !moveMode;
		const auto handler = DevCommands::Find("puppetdrive");
		const auto answer = handler ? handler(on ? "move on" : "move off") : std::string{ "error: no puppetdrive command" };
		Log(std::format("movement mode key: puppetdrive move {} -> {}", on ? "on" : "off", answer));
		if (answer.starts_with("error")) {
			DevNote("Stand-in engine movement: not in this build");
			return;
		}
		moveMode = on;
		DevNote(std::format("Stand-in engine movement: {}", on ? "on" : "off"));
	}

	void Frame()
	{
		if (!patrol) {
			return;
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto cell = player ? player->GetParentCell() : nullptr;
		if (!cell) {
			StopPatrol("not in game");
			return;
		}
		if (Hud::LoadingScreenUp() || GameStop::Now() || OpenMenus::AnyOpen({ OpenMenus::Menu::kConsole, OpenMenus::Menu::kDialogue, OpenMenus::Menu::kPipboy })) {
			VirtualPad::LetGoAim();  // a menu or a load: hands off until it is gone
			return;
		}
		if (!(PlaceOf(cell) == Place{ patrol->Of().cell, patrol->Of().worldspace })) {
			StopPatrol("we left the course's place");
			return;
		}
		const auto  now = Clock::now();
		const auto& me = player->data.location;
		const auto  out = patrol->Step(now, { me.x, me.y, me.z });
		if (!out.log.empty()) {
			Log(out.log);
		}
		if (out.what == PlayAlongPlan::PatrolRun::Do::kJump) {
			PressJump();
		}
		const auto& point = patrol->Target();
		const auto  leg = PlayAlongPlan::SteerFor(point.leg);
		PadPlan::SteerSettings settings;
		settings.speed = leg.push;
		settings.radius = leg.radius * 0.5f;  // the run's own radius decides arrival; the sticks keep pushing until then
		settings.slowest = point.leg == PlayAlongPlan::Leg::kWalk ? 0.6f : 1.0f;
		const auto sticks = PadPlan::Steer(point.at.x - me.x, point.at.y - me.y, player->data.angle.z * PadPlan::TO_DEGREES, settings);
		VirtualPad::Steer(sticks.leftX, sticks.leftY, sticks.rightX, leg.sprint ? VirtualPad::ButtonFor("Sprint", 0x0040) : std::uint16_t{ 0 });
		if (now >= nextPatrolStatus) {
			nextPatrolStatus = now + std::chrono::seconds(5);
			Log(std::format("status {} at=({:.0f},{:.0f},{:.0f})", PatrolStatus(), me.x, me.y, me.z));
		}
	}

	void OnRemoteMark(const Protocol::DevMark& a_mark)
	{
		if (!Dev()) {
			return;  // a player's game: a developer's mark is nothing to it
		}
		WriteMark(a_mark.number, a_mark.playerId, false, a_mark.note);
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}
}
