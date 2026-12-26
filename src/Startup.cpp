#include "Startup.h"

#include "EngineCheck.h"
#include "Log.h"
#include "oldgame/OldGame.h"
#include "Text.h"
#include "game/HookChain.h"
#include "game/Hud.h"

#include <REL/IDDB.h>
#include <Windows.h>
#include <ShlObj.h>

#include <chrono>
#include <fstream>

// wingdi.h defines ERROR, which collides with REX::ERROR.
#undef ERROR

namespace Startup
{
	namespace
	{
		static_assert(StartupCheck::GAME.major == F4SE::RUNTIME_LATEST.major() && StartupCheck::GAME.minor == F4SE::RUNTIME_LATEST.minor() &&
						  StartupCheck::GAME.build == F4SE::RUNTIME_LATEST.patch() && StartupCheck::GAME.sub == F4SE::RUNTIME_LATEST.build(),
			"StartupCheck::GAME must be the game CommonLibF4 is built for");

		constexpr std::size_t MOST_OTHER_LIBRARIES = 8;

		StartupCheck::Version From(const REL::Version& a_version)
		{
			return { a_version[0], a_version[1], a_version[2], a_version[3] };
		}

		// The folder the plugin is in, where CommonLib looks for the Address Library (REL::IDDB: the plugin's own
		// folder, by the same module name).
		std::filesystem::path PluginFolder()
		{
			wchar_t    buffer[MAX_PATH * 4];
			const auto length = GetModuleFileNameW(reinterpret_cast<HMODULE>(REX::W32::GetCurrentModule()), buffer, static_cast<DWORD>(std::size(buffer)));
			if (length == 0 || length >= std::size(buffer)) {
				return {};
			}
			return std::filesystem::path{ std::wstring_view{ buffer, length } }.parent_path();
		}

		// A file's name as ASCII, or nothing (an Address Library file's name is ASCII). Never path::string(): it throws
		// for a name the ANSI code page can't hold, and any mod's file in the folder could have one.
		std::optional<std::string> AsciiName(const std::filesystem::path& a_path)
		{
			const auto wide = a_path.filename().native();
			if (wide.size() > 64 || std::ranges::any_of(wide, [](wchar_t a_char) { return a_char > 0x7F; })) {
				return std::nullopt;
			}
			std::string ascii(wide.size(), '\0');
			std::ranges::transform(wide, ascii.begin(), [](wchar_t a_char) { return static_cast<char>(a_char); });
			return ascii;
		}

		void GatherLibrary(StartupCheck::Facts& a_facts)
		{
			// No answer (an unknown folder, a file system error) is "could not look", never a reason to turn the mod off.
			a_facts.libraryLooked = false;
			try {
				const auto folder = PluginFolder();
				if (folder.empty()) {
					return;
				}
				std::error_code ec;
				const auto      own = folder / StartupCheck::LibraryFile(a_facts.game);
				const bool      found = std::filesystem::is_regular_file(own, ec);  // a missing file is not an error
				if (ec) {
					return;
				}
				a_facts.libraryLooked = true;
				a_facts.libraryFound = found;
				if (found) {
					const auto    size = std::filesystem::file_size(own, ec);
					std::ifstream in{ own, std::ios::binary };
					std::uint64_t count = 0;
					if (!ec && in.read(reinterpret_cast<char*>(&count), sizeof(count))) {
						a_facts.libraryWhole = StartupCheck::LibraryWhole(size, count);
					} else if (!ec && in.is_open()) {
						a_facts.libraryWhole = false;  // shorter than its count
					}
				}
				for (std::filesystem::directory_iterator it{ folder, ec }, end; !ec && it != end; it.increment(ec)) {
					const auto name = AsciiName(it->path());
					const auto version = name ? StartupCheck::LibraryVersion(*name) : std::nullopt;
					if (version && *version != a_facts.game && a_facts.otherLibraries.size() < MOST_OTHER_LIBRARIES) {
						a_facts.otherLibraries.push_back(*version);
					}
				}
			} catch (...) {
				// what was learnt stays; the rest is unknown
			}
		}

		void GatherSteam(StartupCheck::Facts& a_facts)
		{
			// The game's own steam_api64.dll (Fallout4.exe imports it). Its SteamAPI_IsSteamRunning isn't asked here: at F4SE's
			// load it was seen to say no while Steam ran. The session looks once the game's data is ready, when the game has
			// called SteamAPI_Init (+11C4580, ID 2255123).
			a_facts.steamLibrary = GetModuleHandleW(L"steam_api64.dll") != nullptr;
		}

		StartupCheck::Facts Gather(const F4SE::QueryInterface* a_f4se)
		{
			StartupCheck::Facts facts;
			facts.game = From(a_f4se->RuntimeVersion());
			facts.f4se = From(a_f4se->F4SEVersion());
			GatherLibrary(facts);
			GatherSteam(facts);
			return facts;
		}

		std::wstring Wide(std::string_view a_text)
		{
			if (a_text.empty()) {
				return {};
			}
			const auto   size = MultiByteToWideChar(CP_UTF8, 0, a_text.data(), static_cast<int>(a_text.size()), nullptr, 0);
			std::wstring wide(static_cast<std::size_t>((std::max)(size, 0)), L'\0');
			if (size > 0) {
				MultiByteToWideChar(CP_UTF8, 0, a_text.data(), static_cast<int>(a_text.size()), wide.data(), size);
			}
			return wide;
		}

		// The box, before the game has a window: the player reads it; a next-gen F4SE may then ask whether to go on without a plugin that failed to load (the text says to choose the answer that keeps playing). An old-gen F4SE asks nothing.
		void Show(const StartupCheck::Facts& a_facts, StartupCheck::Problem a_problem)
		{
			const auto message = StartupCheck::Message(a_facts, a_problem);
			const auto title = Text::Get("startup.title");
			MessageBoxW(nullptr, Wide(message).c_str(), Wide(title).c_str(), MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
		}

		// A log of our own, where CommonLib's would be, for a launch that never opens CommonLib's (F4SE::Init needs
		// F4SE 0.7.1's save folder name, and the wrong game should not get as far). The previous logs are kept.
		void WriteOwnLog(const F4SE::QueryInterface* a_f4se, const StartupCheck::Facts& a_facts)
		{
			const auto folder = a_facts.f4se >= StartupCheck::F4SE_SAVE_FOLDER ? a_f4se->GetSaveFolderName() : "Fallout4"sv;
			(void)Log::RotateBeforeInit(folder.empty() ? "Fallout4"sv : folder);
			if (Log::Path().empty()) {
				return;
			}
			std::ofstream out{ Log::Path(), std::ios::binary | std::ios::trunc };
			if (!out) {
				return;
			}
			const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
			out << std::format("F4Multiplayer {} ({:%F %T} UTC)\n", Text::OwnVersion(), now);
			for (const auto& line : StartupCheck::Lines(a_facts)) {
				out << (line.warn ? "[W] " : "[I] ") << line.text << '\n';
			}
		}
	}

	StartupCheck::Version GetGameVersion()
	{
		return From(REX::FModule::GetExecutingModule().GetFileVersion());
	}

	bool GameAllowed(const F4SE::QueryInterface* a_f4se)
	{
		if (!a_f4se || a_f4se->IsEditor()) {
			return false;
		}
		if (GameVersions::SupportOf(From(a_f4se->RuntimeVersion())) != GameVersions::Support::kRefused && From(a_f4se->F4SEVersion()) >= StartupCheck::F4SE_SAVE_FOLDER) {
			return true;  // the load checks the rest, with CommonLib's log open (F4SE names its save folder)
		}
		// The wrong game (or an F4SE older than the load needs) is declined whatever happens on the way to the box: nothing here may throw out of F4SE's call.
		try {
			const auto facts = Gather(a_f4se);
			WriteOwnLog(a_f4se, facts);
			Text::Load();  // the game's language (the ini is not read for a game the mod won't run in)
			Show(facts, StartupCheck::Check(facts));
		} catch (...) {
		}
		return false;
	}

	StartupCheck::Facts LogFacts(const F4SE::QueryInterface* a_f4se)
	{
		const auto facts = Gather(a_f4se);
		for (const auto& line : StartupCheck::Lines(facts)) {
			if (line.warn) {
				REX::WARN("{}", line.text);
			} else {
				REX::INFO("{}", line.text);
			}
		}
		return facts;
	}

	bool OldGameReady(const F4SE::QueryInterface* a_f4se)
	{
		const auto facts = Gather(a_f4se);
		const auto file = StartupCheck::LibraryFile(facts.game);
		REX::INFO("Startup: Fallout 4 {} (old-gen), F4SE {}", StartupCheck::Name(facts.game), StartupCheck::Name(facts.f4se));
		if (const auto problem = StartupCheck::LibraryProblem(facts); problem != StartupCheck::Problem::kNone) {
			REX::ERROR("Startup: Address Library: {} in Data/F4SE/Plugins is {}. Install the Address Library's file for {}. The mod is off for this launch", file,
				problem == StartupCheck::Problem::kLibraryDamaged ? "cut off or empty" : "missing", StartupCheck::Name(facts.game));
			Log::Flush();
			return false;
		}
		(void)REL::IDDB::GetSingleton();
		REX::INFO("Startup: Address Library: {} read", file);
		return true;
	}

	bool Allowed(const StartupCheck::Facts& a_facts)
	{
		if (const auto problem = StartupCheck::Check(a_facts); problem != StartupCheck::Problem::kNone) {
			Log::Flush();
			Show(a_facts, problem);
			return false;
		}
		// CommonLib reads the file on the first REL::ID: here, rather than in the middle of a hook's install. Its own
		// checks (a known bad download) still close the game with its box, but the log names the file first.
		(void)REL::IDDB::GetSingleton();
		REX::INFO("Startup: Address Library read");
		if (!EngineCheck::Allowed(a_facts.game)) {
			Log::Flush();
			Show(a_facts, GameVersions::SupportOf(a_facts.game) == GameVersions::Support::kLookedAt ? StartupCheck::Problem::kOnlyLookedAt : StartupCheck::Problem::kEngineDiffers);
			return false;
		}
		return true;
	}

	void LogSites()
	{
		if (EngineCheck::Experimental()) {
			REX::INFO("Startup: hook sites on this experimental game version: {}", HookChain::DescribeSites());
		}
	}

	void TellExperimental()
	{
		static bool told = false;
		if (told || !EngineCheck::Experimental()) {
			return;
		}
		told = true;
		LogSites();
		const auto game = GetGameVersion();
		Hud::NotifyToRead(Text::Format("startup.experimental", { { "have", StartupCheck::Name(game) }, { "need", StartupCheck::Name(StartupCheck::GAME) } }));
	}
}

// F4SE's query. An old-gen F4SE (0.6.x, for 1.10.163) loads only a plugin that has one, and calls it before the load:
// without it the mod was skipped with nothing in our log. A next-gen F4SE goes by F4SEPlugin_Version (CommonLib's) and
// may call this too; on the game the mod is built for it says yes and the load does the rest.
F4SE_EXPORT bool F4SEPlugin_Query(const F4SE::QueryInterface* a_f4se, F4SE::PluginInfo* a_info)
{
	if (a_info) {
		a_info->infoVersion = F4SE::PluginInfo::kVersion;
		a_info->name = "F4Multiplayer";
		const auto data = F4SE::PluginVersionData::GetSingleton();
		a_info->version = data ? data->GetPluginVersion().pack() : 0;
	}
	return OldGame::Wanted(a_f4se) || Startup::GameAllowed(a_f4se);
}
