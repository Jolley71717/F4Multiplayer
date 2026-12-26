// The TLA+ model of joining and the session's numbered container changes (specs/tla/JoinSync.tla) against the real code:
// every behaviour of the model (tests/JoinSyncVectors.h, from tools/tla/vectors.py) replayed twice. The games' steps go
// to two games' real LootSync::Loot (its ledger, ContainerLedger::Receiver, and what it puts into the world), whose count,
// waiting changes, request and world must be the model's after every step; the server's steps go to the real Server over
// a fake transport, which must send each game what the model's server sends, a restart from the session file included.
// A disagreement is a bug in the code or in the model (specs/tla/README.md, "Model-driven tests of the code").

#include "JoinSyncVectors.h"
#include "LootGame.h"
#include "TlaVectors.h"

#include <filesystem>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using TlaVectors::Step;
	using TlaVectors::Trace;

	constexpr int           PLAYERS = 2;  // 1 is the host's game (its link never fails; it restarts with the server)
	constexpr std::size_t   SHOWN = 6;    // failing traces shown in full; the rest are counted
	constexpr std::uint32_t CHEST = 0x0002C0A1;
	constexpr std::uint64_t SESSION = 0x7A0000000000105Full;  // the session of the games' replay (the server's gives its own)

	// The model's change c: one of item c put into the chest. Each change has an item of its own, so one that goes in
	// under another's number, or twice, shows in what the chest holds.
	std::uint32_t ItemOf(int a_c) { return 0x0000A100 + static_cast<std::uint32_t>(a_c); }
	Protocol::ContainerChange ChangeOf(int a_c) { return { CHEST, ItemOf(a_c), 1 }; }
	int ChangeIn(const Protocol::ContainerChange& a_change)
	{
		const auto c = static_cast<int>(a_change.item) - static_cast<int>(ItemOf(0));
		return a_change.container == CHEST && a_change.count == 1 && c >= 1 && c <= 64 ? c : 0;
	}

	// A message as the vectors write it (tools/tla/vectors.py, JoinSync).
	struct Msg
	{
		char                             t = '-';  // R L w W H G -
		int                              i = 0;    // a live change's number, a world state's first, a request's from
		int                              c = 0;    // a report's or a live change's change
		std::vector<std::pair<int, int>> s;        // a world state's changes: number, change
	};

	std::optional<Msg> ReadMsg(const std::string& a_text)
	{
		Msg out;
		if (a_text.empty()) {
			return std::nullopt;
		}
		out.t = a_text.front();
		const auto rest = a_text.substr(1);
		try {
			switch (out.t) {
			case '-':
			case 'w':
				return out;
			case 'R':
				out.c = std::stoi(rest);
				return out;
			case 'H':
			case 'G':
				out.i = std::stoi(rest);
				return out;
			case 'L':
				{
					const auto parts = TlaVectors::Split(rest, ":");
					out.i = std::stoi(parts.at(0));
					out.c = std::stoi(parts.at(1));
					return out;
				}
			case 'W':
				{
					const auto parts = TlaVectors::Split(rest, ":");
					out.i = std::stoi(parts.at(0));
					if (parts.at(1) != "-") {
						for (const auto& entry : TlaVectors::Split(parts.at(1), ",")) {
							const auto pair = TlaVectors::Split(entry, "=");
							out.s.emplace_back(std::stoi(pair.at(0)), std::stoi(pair.at(1)));
						}
					}
					return out;
				}
			default:
				return std::nullopt;
			}
		} catch (const std::exception&) {
			return std::nullopt;
		}
	}

	// A game's state after a step, as the model has it.
	struct GameState
	{
		char               state = 'i';  // i welcomed, j hello sent, o no link
		std::uint32_t      next = 0;
		std::size_t        waiting = 0;
		bool               asking = false;
		std::map<int, int> has;  // change -> times it went into the world
	};

	// One step of the model (tools/tla/vectors.py describes the line).
	struct ModelStep
	{
		std::string              act;
		int                      player = 0;
		Msg                      msg;
		bool                     sIn[PLAYERS + 1] = {};
		GameState                games[PLAYERS + 1];
		std::vector<int>         log;
		std::uint32_t            saved = 0;
		std::vector<std::string> sent[PLAYERS + 1];
		bool                     reach[PLAYERS + 1] = {};

		bool Server() const { return act == "report" || act == "hello" || act == "gap" || act == "pay" || act == "write" || act == "restart" || act == "leave"; }
	};

	std::optional<ModelStep> Read(const Step& a_step, std::string& a_error)
	{
		if (a_step.fields.size() != 6) {
			a_error = "not six fields";
			return std::nullopt;
		}
		ModelStep  out;
		const auto head = TlaVectors::Words(a_step.fields[0]);
		const auto games = TlaVectors::Split(a_step.fields[2], ";");
		const auto server = TlaVectors::Words(a_step.fields[3]);
		const auto sent = TlaVectors::Split(a_step.fields[4], ";");
		if (head.size() != 3 || a_step.fields[1].size() != PLAYERS || games.size() != PLAYERS || server.size() != 3 || sent.size() != PLAYERS ||
			a_step.fields[5].size() != PLAYERS) {
			a_error = "malformed";
			return std::nullopt;
		}
		try {
			out.act = head[0];
			out.player = std::stoi(head[1]);
			const auto msg = ReadMsg(head[2]);
			if (!msg || out.player < 1 || out.player > PLAYERS) {
				a_error = "no such player or message";
				return std::nullopt;
			}
			out.msg = *msg;
			for (int q = 1; q <= PLAYERS; ++q) {
				const auto i = static_cast<std::size_t>(q - 1);
				out.sIn[q] = a_step.fields[1][i] == '1';
				out.reach[q] = a_step.fields[5][i] == '1';
				out.sent[q] = TlaVectors::Words(sent[i]);
				const auto game = TlaVectors::Words(games[i]);
				if (game.size() != 5 || game[0].size() != 1) {
					a_error = "malformed game";
					return std::nullopt;
				}
				auto& state = out.games[q];
				state.state = game[0].front();
				state.next = static_cast<std::uint32_t>(std::stoul(game[1]));
				state.waiting = game[2] == "-" ? 0 : TlaVectors::Split(game[2], ",").size();
				state.asking = game[3] != "-";
				if (game[4] != "-") {
					for (const auto& c : TlaVectors::Split(game[4], ",")) {
						++state.has[std::stoi(c)];
					}
				}
			}
			if (server[0] != "-") {
				for (const auto& c : TlaVectors::Split(server[0], ",")) {
					out.log.push_back(std::stoi(c));
				}
			}
			out.saved = static_cast<std::uint32_t>(std::stoul(server[1]));
		} catch (const std::exception&) {
			a_error = "unreadable number";
			return std::nullopt;
		}
		return out;
	}

	std::string Joined(const std::vector<std::string>& a_words)
	{
		std::string out;
		for (const auto& word : a_words) {
			out += (out.empty() ? "" : " ") + word;
		}
		return out.empty() ? "(nothing)" : out;
	}

	struct Verdict
	{
		std::string failure;
		std::size_t steps = 0;
		bool        skipped = false;  // a trace this replay doesn't take (see ReplayServer)
	};

	// ---- the games: LootSync::Loot and its ledger, each in a LootTest::Game (its world: what the chest holds) ----

	struct GamesReplay
	{
		std::array<std::unique_ptr<LootTest::Game>, PLAYERS + 1> games;
		std::map<int, int>                                        makers;  // change -> the player who made it

		GamesReplay()
		{
			// The model starts with both games welcomed, their worlds caught up with an empty log.
			for (int q = 1; q <= PLAYERS; ++q) {
				games[q] = std::make_unique<LootTest::Game>(static_cast<PeerId>(q), 0xA0 + static_cast<std::uint64_t>(q));
				auto& g = *games[q];
				g.loot.Hello(g.now);
				g.loot.OnWelcome(SESSION, static_cast<std::uint32_t>(q));
				g.loot.CatchUp(0, {}, g.now, g);
			}
		}

		Protocol::IndexedContainerChange Numbered(int a_index, int a_c)
		{
			return { static_cast<std::uint32_t>(a_index), static_cast<std::uint32_t>(makers[a_c]), ChangeOf(a_c) };
		}

		// The step on its game; empty, or what went wrong.
		std::string Take(const ModelStep& a_s)
		{
			auto& g = *games[a_s.player];
			const auto& m = a_s.msg;
			if (a_s.act == "make") {
				// The player puts the item in: in the world at once, then reported (WorldSync's ContainerWatcher, FlushLoot).
				makers[m.c] = a_s.player;
				g.holders[CHEST][ItemOf(m.c)] += 1;
				g.moves.push_back({ CHEST, ItemOf(m.c), 1 });
				g.FlushLoot();
				g.outbox.clear();
			} else if (a_s.act == "live") {
				g.loot.Live(Numbered(m.i, m.c), g.now, g);
			} else if (a_s.act == "welcome") {
				g.loot.OnWelcome(SESSION, static_cast<std::uint32_t>(a_s.player));
			} else if (a_s.act == "world") {
				std::vector<Protocol::IndexedContainerChange> changes;
				for (const auto& [index, c] : m.s) {
					changes.push_back(Numbered(index, c));
				}
				g.loot.CatchUp(static_cast<std::uint32_t>(m.i), changes, g.now, g);
			} else if (a_s.act == "ask") {
				// Nothing has arrived for longer than the ledger waits before asking again (WorldSync's Frame calls Due).
				g.now += 61s;
				const auto request = g.loot.Due(g.now, g);
				if (!request) {
					return "the game doesn't ask for the gap";
				}
				if (request->containerFrom != static_cast<std::uint32_t>(m.i)) {
					return std::format("the game asks from {}, the model from {}", request->containerFrom, m.i);
				}
			} else if (a_s.act == "cdrop") {
				g.loot.OnDisconnected();
			} else if (a_s.act == "rejoin") {
				const auto request = g.loot.Hello(g.now);
				if (request.containerFrom != static_cast<std::uint32_t>(m.i)) {
					return std::format("the hello asks from {}, the model's from {}", request.containerFrom, m.i);
				}
			} else if (a_s.act == "restart") {
				// The host's game starts again from a save that matches the session file (the model's simplification): its
				// world as the file had it, its record's count the file's; it says hello and is welcomed at once, and the
				// world state from there is empty. Every other game's link is gone.
				auto& host = *games[1];
				host.holders.clear();
				for (const auto& [c, times] : a_s.games[1].has) {
					host.holders[CHEST][ItemOf(c)] = times;
				}
				host.loot.LoadRecord(SESSION, a_s.saved, {});
				const auto request = host.loot.Hello(host.now);
				host.loot.OnWelcome(SESSION, 1);
				host.loot.CatchUp(request.containerFrom, {}, host.now, host);
				for (int q = 2; q <= PLAYERS; ++q) {
					games[q]->loot.OnDisconnected();
				}
			} else if (!a_s.Server()) {
				return "unknown action";
			}
			return {};
		}

		// Each game against the model's after the step; empty, or the first difference.
		std::string Compare(const ModelStep& a_s)
		{
			for (int q = 1; q <= PLAYERS; ++q) {
				const auto& want = a_s.games[q];
				auto&       g = *games[q];
				const auto& numbers = g.loot.Numbers().Numbers();
				if (numbers.Next() != want.next) {
					return std::format("player {}'s count is {}, the model's {}", q, numbers.Next(), want.next);
				}
				if (numbers.Waiting() != want.waiting) {
					return std::format("player {} has {} changes waiting, the model {}", q, numbers.Waiting(), want.waiting);
				}
				// Out of the session the model forgets the request (ClientDrop); the ledger keeps it until the next hello asks anew.
				if (want.state != 'o' && numbers.Asking() != want.asking) {
					return std::format("player {} {} an answer; the model {}", q, numbers.Asking() ? "waits for" : "doesn't wait for", want.asking ? "does" : "doesn't");
				}
				for (int c = 1; c <= 64; ++c) {
					const auto it = want.has.find(c);
					const auto times = it != want.has.end() ? it->second : 0;
					if (g.In(CHEST, ItemOf(c)) != times) {
						return std::format("player {}'s world has change {} {} times, the model's {}", q, c, g.In(CHEST, ItemOf(c)), times);
					}
				}
			}
			return {};
		}
	};

	Verdict ReplayGames(const Trace& a_trace)
	{
		GamesReplay r;
		Verdict     out;
		for (const auto& step : a_trace.steps) {
			std::string error;
			const auto  s = Read(step, error);
			if (!s) {
				out.failure = std::format("unreadable step '{}': {}", step.text, error);
				return out;
			}
			++out.steps;
			if (auto failure = r.Take(*s); !failure.empty()) {
				out.failure = std::format("step {} '{}': {}", out.steps, step.text, failure);
				return out;
			}
			if (auto failure = r.Compare(*s); !failure.empty()) {
				out.failure = std::format("after step {} '{}': {}", out.steps, step.text, failure);
				return out;
			}
		}
		return out;
	}

	// ---- the server: the real Server over a FakeTransport (its players are the model's games), and its session file ----

	struct ServerReplay
	{
		TempSessionFile              file;
		std::filesystem::path        kept = file.path.string() + ".kept";  // the file as the model's server last wrote it
		Server::Options              options;
		std::unique_ptr<Fixture>     f;
		std::uint64_t                session = 0;
		std::map<int, std::uint32_t> ids;        // model player -> the server's player id
		std::map<int, std::uint32_t> reporters;  // change -> the id its reporter had when it was reported

		ServerReplay()
		{
			options.sessionFile = file.path.string();
			options.worldStateRefill = 1ms;  // no world state is owed: these models have none (Budget FALSE)
			options.saveInterval = std::chrono::hours{ 24 };  // the file is written only when the model's server writes it
		}

		~ServerReplay()
		{
			f.reset();
			std::error_code error;
			std::filesystem::remove(kept, error);
		}

		static Protocol::Hello HelloOf(int a_player, Protocol::WorldRequest a_world)
		{
			auto hello = Fixture::MakeHello(std::format("Player{}", a_player), 0xA0 + static_cast<std::uint64_t>(a_player));
			hello.world = a_world;
			return hello;
		}

		// The session file is written now (Server::RequestSave; the loop saves at the end of the round that sees it), and
		// kept as what a crash leaves.
		std::string Write()
		{
			// The save is the server loop's, on its own time: the file is taken away first, and is there again once written
			// (it is written beside and renamed over, whole).
			f->fake->Settle();
			std::error_code error;
			std::filesystem::remove(file.path, error);
			f->server.RequestSave();
			const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
			while (!std::filesystem::exists(file.path, error) && std::chrono::steady_clock::now() < until) {
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
			}
			std::filesystem::copy_file(file.path, kept, std::filesystem::copy_options::overwrite_existing, error);
			return error ? "the session file wasn't written" : "";
		}

		std::string Start()
		{
			f = std::make_unique<Fixture>(options);
			for (int q = 1; q <= PLAYERS; ++q) {
				const auto welcome = f->Join(static_cast<PeerId>(q), HelloOf(q, {}));
				if (!welcome) {
					return std::format("player {} wasn't welcomed at the start", q);
				}
				ids[q] = welcome->playerId;
				session = welcome->sessionId;
			}
			f->fake->Settle();
			for (int q = 1; q <= PLAYERS; ++q) {
				f->fake->Take(static_cast<PeerId>(q));
			}
			return Write();  // the model's file holds the empty log from the start
		}

		// The host's game stops without writing (a crash): what the file last held is what the server reads back. The host's
		// game is back at once, welcomed, its world as the file had it.
		std::string Restart(std::uint32_t a_saved)
		{
			f.reset();  // stopping writes the file: put the kept one back, as if it hadn't
			std::error_code error;
			std::filesystem::copy_file(kept, file.path, std::filesystem::copy_options::overwrite_existing, error);
			if (error) {
				return "the kept session file couldn't be put back";
			}
			f = std::make_unique<Fixture>(options);
			const auto welcome = f->Join(1, HelloOf(1, { session, a_saved, Protocol::WorldRequest::kHello }));
			if (!welcome) {
				return "the host's game wasn't welcomed after the restart";
			}
			if (welcome->sessionId != session) {
				return "the restarted server is in another session than the file's";
			}
			ids.clear();
			ids[1] = welcome->playerId;
			f->fake->Settle();
			f->fake->Take(1);
			return {};
		}

		// What the server sent a_player since the last call, as the model's messages (packets the model has no part in left out).
		std::vector<std::string> Sent(int a_player, std::string& a_wrong)
		{
			std::vector<std::string> out;
			const auto               change = [&](const Protocol::IndexedContainerChange& a_change) {
                const auto c = ChangeIn(a_change.change);
                if (c != 0 && reporters.contains(c) && reporters[c] != a_change.playerId && a_wrong.empty()) {
                    a_wrong = std::format("change {} (#{}) names player id {}, its reporter had {}", c, a_change.index, a_change.playerId, reporters[c]);
                }
                return c != 0 ? std::to_string(c) : std::string{ "?" };
			};
			for (const auto& packet : f->fake->Take(static_cast<PeerId>(a_player))) {
				if (packet.empty()) {
					continue;
				}
				const std::span<const std::uint8_t> data{ packet };
				switch (Protocol::PeekType(packet).value_or(MT{})) {
				case MT::kWelcome:
					if (const auto welcome = Protocol::DecodeWelcome(data)) {
						ids[a_player] = welcome->playerId;
					}
					out.push_back("w");
					break;
				case MT::kContainerChanged:
					if (const auto live = Protocol::DecodeIndexedContainerChange(data)) {
						out.push_back(std::format("L{}:{}", live->index, change(*live)));
					}
					break;
				case MT::kWorldState:
					if (const auto world = Protocol::DecodeWorldState(data)) {
						std::string changes;
						for (const auto& entry : world->containerChanges) {
							changes += std::format("{}{}={}", changes.empty() ? "" : ",", entry.index, change(entry));
						}
						out.push_back(std::format("W{}:{}", world->containerFirstIndex, changes.empty() ? "-" : changes));
					}
					break;
				default:
					break;
				}
			}
			return out;
		}

		// The server's step; empty, or what went wrong.
		std::string Take(const ModelStep& a_s)
		{
			const auto peer = static_cast<PeerId>(a_s.player);
			const auto& m = a_s.msg;
			if (a_s.act == "report") {
				if (ids.contains(a_s.player)) {
					reporters[m.c] = ids[a_s.player];
				}
				f->fake->Deliver(peer, Protocol::Encode(ChangeOf(m.c), MT::kReportContainer));
			} else if (a_s.act == "hello") {
				if (!a_s.sIn[a_s.player]) {
					f->fake->Connect(peer);  // a new connection; else a hello again on the one the server has (Steam's)
				}
				f->fake->Deliver(peer, Protocol::Encode(HelloOf(a_s.player, { session, static_cast<std::uint32_t>(m.i), Protocol::WorldRequest::kHello })));
			} else if (a_s.act == "gap") {
				f->fake->Deliver(peer, Protocol::Encode(Protocol::WorldRequest{ session, static_cast<std::uint32_t>(m.i), Protocol::WorldRequest::kGap }));
			} else if (a_s.act == "write") {
				return Write();
			} else if (a_s.act == "restart") {
				return Restart(a_s.saved);
			} else if (a_s.act == "leave") {
				f->fake->Drop(peer);
			} else {
				return std::format("'{}' isn't replayed on the server", a_s.act);  // pay: no world state is owed in these models
			}
			f->fake->Settle();
			return {};
		}
	};

	// The server's steps of a trace. A trace with world states owed is skipped: the server's world-state budget runs on its
	// clock and refills every player's at once, paying what it owes at its next round, so it can't be steered to the model's
	// order step by step (specs/tla/README.md, "JoinSync: replay tests").
	Verdict ReplayServer(const Trace& a_trace)
	{
		Verdict out;
		if (a_trace.name.find("Budget") != std::string::npos) {
			out.skipped = true;
			return out;
		}
		ServerReplay r;
		if (auto failure = r.Start(); !failure.empty()) {
			out.failure = failure;
			return out;
		}
		for (const auto& step : a_trace.steps) {
			std::string error;
			const auto  s = Read(step, error);
			if (!s) {
				out.failure = std::format("unreadable step '{}': {}", step.text, error);
				return out;
			}
			++out.steps;
			if (!s->Server()) {
				continue;  // a game's step: nothing reaches the server
			}
			if (auto failure = r.Take(*s); !failure.empty()) {
				out.failure = std::format("step {} '{}': {}", out.steps, step.text, failure);
				return out;
			}
			if (s->act == "restart") {
				continue;  // the model's restart sends nothing; the host's own welcome was taken by Restart
			}
			for (int q = 1; q <= PLAYERS; ++q) {
				std::string wrong;
				auto        got = r.Sent(q, wrong);
				if (!s->reach[q]) {
					continue;  // lost: the server no longer has them, or their game has no link
				}
				if (got != s->sent[q] || !wrong.empty()) {
					out.failure = std::format("step {} '{}': player {} was sent {}; the model sends {}{}", out.steps, step.text, q, Joined(got), Joined(s->sent[q]),
						wrong.empty() ? "" : " (" + wrong + ")");
					const auto log = r.f->LogLines();
					out.failure += "\n    the server's last log lines:";
					for (auto it = log.size() > 8 ? log.end() - 8 : log.begin(); it != log.end(); ++it) {
						out.failure += "\n      " + *it;
					}
					return out;
				}
			}
		}
		return out;
	}

	void ReplayAll(const char* a_what, Verdict (*a_replay)(const Trace&))
	{
		std::string source;
		const auto  traces = TlaVectors::Load("JoinSync", TlaVectors::JoinSync, source);
		REQUIRE(!traces.empty());
		std::size_t failed = 0, ran = 0, steps = 0, skipped = 0;
		for (const auto& trace : traces) {
			const auto verdict = a_replay(trace);
			if (verdict.skipped) {
				++skipped;
				continue;
			}
			++ran;
			steps += verdict.steps;
			if (verdict.failure.empty()) {
				continue;
			}
			if (++failed <= SHOWN) {
				std::string lines;
				for (const auto& step : trace.steps) {
					lines += "\n      " + step.text;
				}
				Test::Fail(__FILE__, __LINE__, std::format("{}: {} disagrees with the model: {}\n    the trace:{}", a_what, trace.name, verdict.failure, lines));
			}
		}
		std::printf("  %s: %zu traces of %s replayed (%zu steps), %zu skipped, %zu disagreed\n", a_what, ran, source.c_str(), steps, skipped, failed);
		CHECK(ran > 0);
		CHECK(failed == 0);
	}
}

TEST("model's joins: the real LootSync and ledger count, wait, ask and fill the world as the model's games do, step by step")
{
	ReplayAll("LootSync", ReplayGames);
}

TEST("model's joins: the real server numbers, welcomes and sends world states as the model's server does, step by step")
{
	ReplayAll("Server", ReplayServer);
}
