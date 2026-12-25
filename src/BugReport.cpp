#include "BugReport.h"

#include "Log.h"
#include "Protocol.h"
#include "ReportBundle.h"
#include "ReportScrub.h"
#include "Text.h"
#include "game/Hud.h"
#include "game/WorldSync.h"
#include "steam/Steam.h"

#include <Windows.h>
#include <ShlObj.h>

#include <chrono>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

// wingdi.h defines ERROR, which collides with REX::ERROR.
#undef ERROR

namespace BugReport
{
	namespace
	{
		std::mutex          namesLock;
		ReportScrub::Known  machine;  // Install's: the user's folders and name, the computer's name
		ReportScrub::Known  seen;     // Note's
		std::size_t         players = 0;
		std::size_t         friends = 0;
		std::mutex          writing;  // one report at a time

		std::optional<std::chrono::steady_clock::time_point> dataReadyAt;
		bool                                                 startupChecked = false;

		// The notice about the launch before, until our player is in the world: written while the game starts, it was gone
		// before anyone looked (GitHub #817).
		std::mutex  noticeLock;
		std::string notice;

		constexpr auto STEAM_WAIT = std::chrono::seconds{ 20 };

		std::string Convert(std::wstring_view a_text, UINT a_codePage)
		{
			if (a_text.empty()) {
				return {};
			}
			const int size = WideCharToMultiByte(a_codePage, 0, a_text.data(), static_cast<int>(a_text.size()), nullptr, 0, nullptr, nullptr);
			std::string out(size > 0 ? static_cast<std::size_t>(size) : 0, '\0');
			if (size > 0) {
				WideCharToMultiByte(a_codePage, 0, a_text.data(), static_cast<int>(a_text.size()), out.data(), size, nullptr, nullptr);
			}
			return out;
		}

		std::wstring KnownFolder(const KNOWNFOLDERID& a_id)
		{
			PWSTR path = nullptr;
			std::wstring out;
			if (SUCCEEDED(SHGetKnownFolderPath(a_id, 0, nullptr, &path)) && path) {
				out = path;
			}
			CoTaskMemFree(path);
			return out;
		}

		// a_text as UTF-8 (what our log and most others write) and, when it differs, in the system's code page (what
		// a program writing plain char strings logs a non-ASCII user name in).
		void AddBoth(std::vector<ReportScrub::Known::Entry>& a_to, std::wstring_view a_text, std::string_view a_label)
		{
			for (const UINT page : { CP_UTF8, CP_ACP }) {
				auto text = Convert(a_text, page);
				if (!text.empty() && std::ranges::none_of(a_to, [&](const auto& a_entry) { return a_entry.text == text; })) {
					a_to.push_back({ std::move(text), std::string{ a_label } });
				}
			}
		}

		bool Under(std::wstring_view a_path, std::wstring_view a_folder)
		{
			return !a_folder.empty() && a_path.size() >= a_folder.size() &&
			       CompareStringOrdinal(a_path.data(), static_cast<int>(a_folder.size()), a_folder.data(), static_cast<int>(a_folder.size()), TRUE) == CSTR_EQUAL;
		}

		std::string Label(std::string_view a_kind, std::size_t a_index)
		{
			if (a_index < 26) {
				return std::format("<{} {}>", a_kind, static_cast<char>('A' + a_index));
			}
			return std::format("<{} {}>", a_kind, a_index + 1);
		}

		ReportScrub::Known Snapshot()
		{
			std::scoped_lock l{ namesLock };
			auto known = machine;
			known.names.insert(known.names.end(), seen.names.begin(), seen.names.end());
			return known;
		}

		std::string_view WhyText(Why a_why)
		{
			switch (a_why) {
			case Why::kAsked:
				return "asked for in the menu";
			case Why::kDev:
				return "asked for by the dev channel";
			case Why::kAfterCrash:
				return "at start-up, for the crash or hang of an earlier launch";
			default:
				return "right after a hang report";
			}
		}
	}

	namespace
	{
		// What a report says of itself, and its stamp.
		std::pair<ReportBundle::Facts, std::string> Now(std::string a_why)
		{
			SYSTEMTIME time{};
			GetLocalTime(&time);
			return { ReportBundle::Facts{
						 .version = std::format("{}", F4SE::GetPluginVersion()),
						 .time = std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}", time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond),
						 .why = std::move(a_why),
					 },
				std::format("{:04}-{:02}-{:02}_{:02}-{:02}-{:02}", time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond) };
		}

		void Done(Result& a_result, const std::filesystem::path& a_path, const ReportScrub::Known& a_known)
		{
			a_result.written = true;
			a_result.file = Convert(a_path.filename().wstring(), CP_UTF8);
			a_result.shown = ReportScrub::Line(Convert(a_path.wstring(), CP_UTF8), a_known);
		}
	}

	void Install()
	{
		std::scoped_lock l{ namesLock };
		const auto profile = KnownFolder(FOLDERID_Profile);
		AddBoth(machine.paths, profile, "%USERPROFILE%");
		// Documents, OneDrive and the like moved off the profile (another drive, a folder named after the user).
		wchar_t env[MAX_PATH]{};
		if (const auto n = GetEnvironmentVariableW(L"USERPROFILE", env, MAX_PATH); n > 0 && n < MAX_PATH && !Under(env, profile)) {
			AddBoth(machine.paths, env, "%USERPROFILE%");
		}
		for (const auto& [folder, label] : { std::pair{ KnownFolder(FOLDERID_Documents), "%DOCUMENTS%" }, std::pair{ KnownFolder(FOLDERID_LocalAppData), "%LOCALAPPDATA%" },
				 std::pair{ KnownFolder(FOLDERID_RoamingAppData), "%APPDATA%" } }) {
			if (!folder.empty() && !Under(folder, profile)) {
				AddBoth(machine.paths, folder, label);
			}
		}
		wchar_t name[256]{};
		if (DWORD size = 256; GetUserNameW(name, &size) && name[0] != L'\0') {
			if (!ReportScrub::IsCommonUserName(Convert(name, CP_UTF8))) {
				AddBoth(machine.names, name, "%USERNAME%");
			}
		}
		wchar_t computer[MAX_COMPUTERNAME_LENGTH + 1]{};
		if (DWORD size = MAX_COMPUTERNAME_LENGTH + 1; GetComputerNameW(computer, &size) && computer[0] != L'\0') {
			AddBoth(machine.names, computer, "%COMPUTERNAME%");
		}
		REX::INFO("Bug report: the menu's About page writes one (F4Multiplayer-report-<date>_<time>.txt next to this log); {} folder(s) and {} name(s) of this PC are taken out of it",
			machine.paths.size(), machine.names.size());
	}

	void Note(std::string_view a_name, Name a_kind, std::string_view a_alsoAs)
	{
		// Trimmed; a one-letter name is left alone (it would take that letter out wherever it stands as a word), and so
		// is "Player 3" (the log's own "player 3" is no one's name).
		const auto usable = [](std::string_view a_text) -> std::optional<std::string_view> {
			while (!a_text.empty() && (a_text.front() == ' ' || a_text.front() == '\t')) {
				a_text.remove_prefix(1);
			}
			while (!a_text.empty() && (a_text.back() == ' ' || a_text.back() == '\t')) {
				a_text.remove_suffix(1);
			}
			if (a_text.size() < 2 || ReportScrub::IsNumberedPlayer(a_text)) {
				return std::nullopt;
			}
			return a_text;
		};
		std::vector<std::string_view> texts;
		for (const auto text : { a_name, a_alsoAs }) {
			if (const auto kept = usable(text); kept && std::ranges::find(texts, *kept) == texts.end()) {
				texts.push_back(*kept);
			}
		}
		std::scoped_lock l{ namesLock };
		std::erase_if(texts, [&](std::string_view a_text) { return std::ranges::any_of(seen.names, [&](const auto& a_entry) { return a_entry.text == a_text; }); });
		if (texts.empty()) {
			return;
		}
		std::string label;
		switch (a_kind) {
		case Name::kOwn:
			label = std::string{ ReportScrub::YOU };
			break;
		case Name::kPlayer:
			label = Label("player", players++);
			break;
		case Name::kFriend:
			label = Label("friend", friends++);
			break;
		}
		for (const auto text : texts) {
			seen.names.push_back({ std::string{ text }, label });
		}
	}

	Result Write(Why a_why)
	{
		Result          result;
		std::unique_lock lock{ writing, std::try_to_lock };
		if (!lock.owns_lock()) {
			result.error = "busy: another one is being written";
			return result;
		}
		const auto& log = Log::Path();
		if (log.empty()) {
			result.error = "the log's folder is unknown";
			REX::WARN("Bug report: not written: {}", result.error);
			Hud::Notify(Text::Get("report.failed"));
			return result;
		}
		Log::Flush();  // the log's last lines are in the report too
		const auto known = Snapshot();
		const auto [facts, stamp] = Now(std::string{ WhyText(a_why) });
		ReportBundle::Written written;
		try {
			written = ReportBundle::Write(log.parent_path(), Convert(log.filename().wstring(), CP_UTF8), stamp, facts, known);
		} catch (const std::exception& e) {
			written.error = e.what();
		}
		if (written.path.empty()) {
			result.error = ReportScrub::Line(written.error, known);
			REX::WARN("Bug report: not written ({}): {}", WhyText(a_why), result.error);
			Hud::Notify(Text::Get("report.failed"));
			return result;
		}
		Done(result, written.path, known);
		result.stamp = stamp;
		REX::INFO("Bug report: wrote {} ({})", result.shown, WhyText(a_why));
		const bool afterProblem = a_why == Why::kAfterCrash || a_why == Why::kHang;
		if (afterProblem) {
			std::scoped_lock l{ noticeLock };
			notice = Text::Format("report.after_problem", { { "file", result.file } });  // shown by Frame
		} else {
			Hud::Notify(Text::Format("report.written", { { "file", result.file } }));
		}
		return result;
	}

	Result WriteForFriend(std::uint32_t a_player, std::string& a_text)
	{
		Result           result;
		std::scoped_lock lock{ writing };
		a_text.clear();
		const auto& log = Log::Path();
		if (log.empty()) {
			result.error = "the log's folder is unknown";
			REX::WARN("Bug report: ours for player {}'s not written: {}", a_player, result.error);
			return result;
		}
		Log::Flush();
		const auto known = Snapshot();
		auto [facts, stamp] = Now(std::format("for player {}'s bug report", a_player));
		facts.sent = true;
		ReportBundle::Sent sent;
		try {
			sent = ReportBundle::WriteSent(log.parent_path(), Convert(log.filename().wstring(), CP_UTF8), stamp, facts, known, Protocol::MAX_REPORT_BYTES);
		} catch (const std::exception& e) {
			sent = { { {}, e.what() }, {} };
		}
		if (sent.written.path.empty()) {
			result.error = ReportScrub::Line(sent.written.error, known);
			REX::WARN("Bug report: ours for player {}'s not written: {}", a_player, result.error);
			return result;
		}
		Done(result, sent.written.path, known);
		result.stamp = stamp;
		a_text = std::move(sent.text);
		REX::INFO("Bug report: wrote {} ({} bytes), what player {} is sent for theirs", result.shown, a_text.size(), a_player);
		return result;
	}

	Result SaveFriend(const std::string& a_stamp, std::uint32_t a_player, std::string_view a_text)
	{
		Result           result;
		std::scoped_lock lock{ writing };
		const auto       known = Snapshot();
		ReportBundle::Written written;
		try {
			written = ReportBundle::SaveFriend(Log::Path().parent_path(), a_stamp, a_player, a_text, known);
		} catch (const std::exception& e) {
			written = { {}, e.what() };
		}
		if (written.path.empty()) {
			result.error = ReportScrub::Line(written.error, known);
			REX::WARN("Bug report: player {}'s not saved: {}", a_player, result.error);
			return result;
		}
		Done(result, written.path, known);
		REX::INFO("Bug report: player {}'s saved as {}", a_player, result.shown);
		return result;
	}

	void OnDataReady()
	{
		dataReadyAt = std::chrono::steady_clock::now();
	}

	void Frame()
	{
		if (std::scoped_lock l{ noticeLock }; !notice.empty() && WorldSync::InWorld() && Hud::IsSettled()) {
			Hud::NotifyToRead(std::exchange(notice, {}));
		}
		if (startupChecked || !dataReadyAt) {
			return;
		}
		// Our own Steam name goes into the report's scrub: wait for Steam a little (Steam.cpp notes it once it is up).
		if (!Steam::Available() && std::chrono::steady_clock::now() - *dataReadyAt < STEAM_WAIT) {
			return;
		}
		startupChecked = true;
		const auto& log = Log::Path();
		if (log.empty()) {
			return;
		}
		bool due = false;
		try {
			due = ReportBundle::NeedsReport(log.parent_path(), Convert(log.filename().wstring(), CP_UTF8));
		} catch (const std::exception& e) {
			REX::WARN("Bug report: couldn't look for an earlier launch's crash ({})", e.what());
		}
		if (!due) {
			return;
		}
		REX::INFO("Bug report: an earlier launch's crash or hang is in no bug report yet; writing one");
		try {
			std::thread{ [] {
				try {
					Write(Why::kAfterCrash);
				} catch (const std::exception& e) {
					REX::ERROR("Bug report: {}", e.what());
				}
			} }.detach();
		} catch (const std::exception& e) {
			REX::ERROR("Bug report: couldn't start writing one ({})", e.what());
		}
	}
}
