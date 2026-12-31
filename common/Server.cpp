#include "Server.h"

#include "server/ServerRun.h"

// Every line goes through Redact::Scrub: the lines below name players by ID and mask addresses
// already, so this only catches what a transport's description or an error text brings in.
Server::Server(LogFn a_log) :
	log([a_log = std::move(a_log)](std::string_view a_line) { a_log(Redact::Scrub(a_line)); })
{}

Server::~Server()
{
	Stop();
}

bool Server::Start(const Options& a_options, std::vector<std::unique_ptr<ServerTransport>> a_extraTransports)
{
	if (running) {
		return true;
	}
	Stop();  // one that stopped by itself (Running) is tidied up first

	options = a_options;

	// The host's token for this run: a hosted server never runs without one (HostToken).
	hostToken.fill(0);
	hasHostToken = false;
	if (options.hostIdentity != 0) {
		if (!JoinProof::Random(hostToken)) {
			log("server: the host's token could not be made; the server does not start");
			return false;
		}
		hasHostToken = true;
	}

	// The allowed addresses: an entry that can't be read is left out and said, never read as everyone; a list with none
	// that can be read is refused (it would let in nobody, and a host who wrote one meant to let somebody in).
	const auto allow = AddressAllowList::Parse(options.allowedAddresses);
	for (const auto& bad : allow.Errors()) {
		log(std::format("server: allowed address {} of {} is left out: {}", bad.index, allow.Entries(), bad.reason));
	}
	if (!allow.Usable()) {
		log(std::format("server: none of the {} allowed address(es) can be read, so the server does not start: correct them, or leave "
						"the list empty to let every address join", allow.Entries()));
		return false;
	}

	// Allow a couple of extra connections so full servers can still send a rejection.
	std::string error;
	// A port a network can reach gets a few more, so a couple of idle strangers can't hold every one (JoinGuard).
	auto        enet = EnetServerTransport::Create(options.port, options.Seats() + 2 + (options.udpLoopbackOnly ? 0 : 6), options.udpLoopbackOnly, error);
	if (!enet) {
		log("server: " + error);
		return false;
	}
	enet->SetAllowList(allow, log);
	if (!allow.AllowsAll()) {
		log(std::format("server: joins over UDP only from the {} allowed address(es) and this machine", allow.Ranges().size()));
	}
	transports.clear();
	transports.push_back(std::move(enet));
	for (auto& transport : a_extraTransports) {
		transports.push_back(std::move(transport));
	}

	stopRequested = false;
	handOutAsked = false;
	handedOut = false;
	running = true;
	thread = std::thread([this] {
		try {
			Run();
		} catch (...) {
			// (Run guards each message and step itself: this is one before its loop, such as a session file it can't work with.)
			log(std::format("server: failed and stops: {}", PartGuard::What()));
			for (const auto& transport : transports) {
				try {
					transport->Close();
				} catch (...) {
					log(std::format("server: a transport could not be closed: {}", PartGuard::What()));
				}
			}
		}
		running = false;  // whoever hosts sees it (Running) when the server stopped by itself
	});
	// The story's choice too: a joiner whose story progress never reaches the host's game is first asked for this line.
	log(std::format("server: listening on UDP port {}{} (max {} players, {} transports, {} story{})", options.port,
		options.udpLoopbackOnly ? " (this machine only)" : "", options.maxPlayers, transports.size(), options.sharedStory ? "shared" : "own",
		options.sharedStory && options.rules.quests == Protocol::QuestRule::kSafe ? ", safe quests too" : ""));
	const auto kept = (std::min)(options.maxObjectPlaces, ObjectMovers::MAX_PLACES);
	log(std::format("server: a joiner's share this run: {} world entries, {} container changes, {} built objects, {} moved object places of {}",
		options.maxWorldEntriesPerPlayer, options.maxContainerChangesPerPlayer, options.maxWorkshopItemsPerPlayer,
		ObjectMovers::PlacesShare(options.maxObjectPlacesPerPlayer, kept), kept));
	if (const float group = TimeScaleBook::GroupSpeed(options.groupVatsSpeed > 0.0f, options.groupVatsSpeed); group > 0.0f) {
		log(std::format("server: group VATS slow motion on: while anyone is in VATS, every game runs at x{:.2f}", group));
	}
	return true;
}

std::span<const std::uint8_t> Server::HostToken() const
{
	return hasHostToken ? std::span<const std::uint8_t>{ hostToken } : std::span<const std::uint8_t>{};
}

void Server::Stop()
{
	if (!running && !thread.joinable()) {
		return;  // (one that stopped by itself has its thread to end still)
	}
	stopRequested = true;
	if (thread.joinable()) {
		thread.join();
	}
	transports.clear();
	running = false;
	log("server: stopped");
}

std::string Server::SetDirect(bool a_open, std::vector<std::string> a_ips)
{
	if (!running) {
		return "the server is not running";
	}
	auto request = std::make_shared<DirectRequest>();
	request->open = a_open;
	request->ips = std::move(a_ips);
	std::unique_lock lock{ directMutex };
	directRequest = request;
	if (!directDone.wait_for(lock, std::chrono::seconds(5), [&] { return request->done; })) {
		directRequest.reset();
		return "the server did not answer";
	}
	return request->error;
}

void Server::Run()
{
	ServerParts::t_clock = &testClock;
	ServerParts::ServerRun{ *this }.Run();
}
