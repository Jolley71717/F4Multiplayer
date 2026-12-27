// The server an old Fallout 4 runs for friends who come through Steam (src/oldgame/HostOptions.h), as the game starts it.

#include "ServerFixture.h"
#include "Test.h"

#include "GameCheck.h"
#include "SessionFile.h"
#include "oldgame/HostOptions.h"

#include <fstream>

namespace
{
	using TestServer::Fixture;
	using TestServer::MT;
	using TestServer::Type;

	constexpr std::uint64_t HOST = 0xB055;

	Server::Options Options(std::string a_password = {})
	{
		return OldGameRules::HostOptions({ .password = std::move(a_password), .identity = HOST });
	}

	Protocol::Hello Old(Protocol::Hello a_hello)
	{
		a_hello.gameVersion = OldGameRules::GAME_VERSION;
		a_hello.contentHash = OldGameRules::SessionHash({ "Fallout4.esm" });
		return a_hello;
	}

	std::string Refusal(Fixture& a_f, PeerId a_peer, const Protocol::Hello& a_hello)
	{
		a_f.fake->Connect(a_peer);
		a_f.fake->Deliver(a_peer, Protocol::Encode(a_hello));
		const auto packet = a_f.fake->WaitFor(a_peer, Type(MT::kReject));
		const auto reject = packet ? Protocol::DecodeReject(*packet) : std::nullopt;
		return reject ? reject->reason : "";
	}

	// A folder of its own for one test.
	struct Folder
	{
		std::filesystem::path path = std::filesystem::temp_directory_path() / std::format("f4mp-oldhost-{:08X}{:08X}", std::random_device{}(), std::random_device{}());
		Folder() { std::filesystem::create_directories(path); }
		~Folder()
		{
			std::error_code error;
			std::filesystem::remove_all(path, error);
		}
	};
}

TEST("old game host: over UDP it is there for this machine alone, and its files are its own")
{
	const auto options = OldGameRules::HostOptions({ .port = 7781, .maxPlayers = 3, .identity = HOST, .folder = std::filesystem::path{ "somewhere" } });
	CHECK(options.udpLoopbackOnly);
	CHECK(options.port == 7781);
	CHECK(options.maxPlayers == 3u);
	CHECK(options.hostIdentity == HOST);
	CHECK(std::filesystem::path{ options.sessionFile }.filename().string() == OldGameRules::SESSION_FILE);
	CHECK(OldGameRules::HostOptions({}).sessionFile.empty());
}

// A Steam friend may come without entering the lobby, so without a look at its mark. The server alone refuses the wrong game then.
TEST("old game host: a current game that comes without the lobby is refused by the server, and friends on the same game are let in")
{
	Fixture f{ Options() };
	f.fake->SetLocal(1);
	CHECK(Refusal(f, 2, Old(Fixture::MakeHello("Early", 0xEA))) == Protocol::REJECT_HOST_NOT_READY);
	REQUIRE(f.Join(1, Old(f.HostHello("Host"))));
	CHECK(f.Join(3, Old(Fixture::MakeHello("Friend", 0xF1))));

	auto       current = Fixture::MakeHello("Current", 0xC0);  // 1.11.240 names no version
	const auto refusal = GameCheck::ReadRefusal(Refusal(f, 4, current));
	REQUIRE(refusal);
	CHECK(refusal->session == OldGameRules::GAME_VERSION);
	CHECK(refusal->you == GameCheck::TESTED);
	current.gameVersion = "1.10.984";
	CHECK(GameCheck::ReadRefusal(Refusal(f, 5, current)).has_value());
}

TEST("old game host: nobody is the host by its identity alone")
{
	Fixture f{ Options() };
	f.fake->SetLocal(1);
	REQUIRE(f.Join(1, Old(f.HostHello("Host"))));
	CHECK(Refusal(f, 2, Old(Fixture::MakeHello("Mallory", HOST))) == Server::HOST_IDENTITY_REFUSAL);
}

TEST("old game host: a crash while the session is written keeps the last good one")
{
	const Folder folder;
	const auto   options = OldGameRules::HostOptions({ .identity = HOST, .folder = folder.path });
	const std::filesystem::path file{ options.sessionFile };
	const auto   quiet = [](const std::string&) {};

	SessionFile::Snapshot session;
	session.sessionId = 0x51;
	session.contentHash = 7;
	REQUIRE(SessionFile::Save(file, session));

	// Cut short while the next one was written beside it.
	std::ofstream{ file.string() + ".tmp", std::ios::binary } << "half of a sess";
	auto kept = SessionFile::Recover(file, quiet);
	REQUIRE(kept);
	CHECK(kept->sessionId == 0x51u);

	// The next save goes over the leftover, and the one before is the backup should the file itself be damaged.
	session.sessionId = 0x52;
	REQUIRE(SessionFile::Save(file, session));
	std::ofstream{ file, std::ios::binary | std::ios::trunc } << "damaged";
	kept = SessionFile::Recover(file, quiet);
	REQUIRE(kept);
	CHECK(kept->sessionId == 0x51u);
}
