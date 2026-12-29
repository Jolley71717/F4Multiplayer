// The TLA+ model of two players at one container and one door (specs/tla/ContainerDoor.tla) against the real code: every
// behaviour of the model (tests/ContainerDoorVectors.h, from tools/tla/vectors.py) replayed on two games and the real
// Server over a fake transport. The container's moves go through each game's real LootSync::Loot (the report, the
// ledger, the friend's move put into our copy: LootTest::Game) and the server's numbering; the door's through
// DoorShare (the watcher's OnLook, the Book that tells news from a repeat, Heard) and the server's refStates, with the
// glue WorldSync puts round them (OfferRefState) done here as it does it. Each game's copy, what its player carries, its
// door and what its watcher holds as said must be the model's after every step, and the server must send each game what
// the model's sends. A disagreement is a bug in the code or in the model (specs/tla/README.md, "Model-driven tests of
// the code").

#include "ContainerDoorVectors.h"
#include "LootGame.h"
#include "TlaVectors.h"

#include "game/DoorShare.h"

#include <deque>

using namespace TestServer;

namespace
{
	using TlaVectors::Step;
	using TlaVectors::Trace;
	using Protocol::RefState;

	constexpr int           PLAYERS = 2;
	constexpr std::size_t   SHOWN = 6;  // failing traces shown in full; the rest are counted
	constexpr std::uint32_t CHEST = 0x0002C0A1;  // an ordinary container (not storage, not a body)
	constexpr std::uint32_t ITEM = 0x0000A101;   // a misc item: shared in every game's copy (LootScope)
	constexpr std::uint32_t DOOR = 0x0002D0D0;   // a plain door, no lock

	// One step of the model (tools/tla/vectors.py, ContainerDoor, describes the line).
	struct ModelStep
	{
		std::string              act;
		int                      player = 0;
		std::string              msg;
		std::int64_t             cnt[PLAYERS + 1] = {};
		std::int64_t             inv[PLAYERS + 1] = {};
		int                      door[PLAYERS + 1] = {};
		int                      said[PLAYERS + 1] = {};
		int                      heard[PLAYERS + 1] = {};  // -1: nothing
		int                      server = -1;              // -1: none
		std::vector<std::string> sent[PLAYERS + 1];

		bool Server() const { return act == "move" || act == "report" || act == "repeat"; }
	};

	std::optional<ModelStep> Read(const Step& a_step, std::string& a_error)
	{
		if (a_step.fields.size() != 8) {
			a_error = "not eight fields";
			return std::nullopt;
		}
		ModelStep  out;
		const auto head = TlaVectors::Words(a_step.fields[0]);
		const auto cnt = TlaVectors::Words(a_step.fields[1]);
		const auto inv = TlaVectors::Words(a_step.fields[2]);
		const auto sent = TlaVectors::Split(a_step.fields[7], ";");
		if (head.size() != 3 || cnt.size() != PLAYERS || inv.size() != PLAYERS || a_step.fields[3].size() != PLAYERS || a_step.fields[4].size() != PLAYERS ||
			a_step.fields[5].size() != PLAYERS || a_step.fields[6].size() != 1 || sent.size() != PLAYERS) {
			a_error = "malformed";
			return std::nullopt;
		}
		const auto state = [](char a_c) { return a_c == '-' ? -1 : a_c - '0'; };
		try {
			out.act = head[0];
			out.player = std::stoi(head[1]);
			out.msg = head[2];
			if (out.player < 1 || out.player > PLAYERS) {
				a_error = "no such player";
				return std::nullopt;
			}
			for (int q = 1; q <= PLAYERS; ++q) {
				const auto i = static_cast<std::size_t>(q - 1);
				out.cnt[q] = std::stoll(cnt[i]);
				out.inv[q] = std::stoll(inv[i]);
				out.door[q] = state(a_step.fields[3][i]);
				out.said[q] = state(a_step.fields[4][i]);
				out.heard[q] = state(a_step.fields[5][i]);
				out.sent[q] = TlaVectors::Words(sent[i]);
			}
			out.server = state(a_step.fields[6][0]);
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
	};

	// Something the server sent a game, on its way: as the model writes it, and what the game is handed.
	struct Incoming
	{
		std::string           text;  // empty: the game's own move numbered (its echo, which the model leaves out)
		LootTest::Packets     packets;
		std::optional<RefState> door;  // a door's state (kRefStateChanged, or a world state's entry)
	};

	struct Replay
	{
		static Server::Options Untimed()
		{
			Server::Options options;
			options.worldStateRefill = std::chrono::milliseconds(1);  // a world state is never owed: the model repeats at once
			return options;
		}

		Fixture                                                   f{ Untimed() };
		std::array<std::unique_ptr<LootTest::Game>, PLAYERS + 1> games;
		std::map<std::uint32_t, int>                              players;  // the server's player id -> model player
		std::array<std::deque<LootTest::Packets>, PLAYERS + 1>   c2s;      // each game's reports, the server not yet reading them
		std::array<std::deque<Incoming>, PLAYERS + 1>            s2c;      // what the server sent each game, not yet read
		// The door in each game: the engine's state, and the watcher's (WorldSync's Watched: what it last said or took)
		// and the session's word as the game knows it (WorldSync's refBook).
		std::array<int, PLAYERS + 1>                              door{};
		std::array<int, PLAYERS + 1>                              said{};
		std::array<DoorShare::Book, PLAYERS + 1>                  book;

		// A door with no lock, as the model has it: an unlock said again is passed on (Server.cpp, handleRefState), an open state is not.
		static RefState Door(int a_open) { return { DOOR, static_cast<std::uint8_t>(a_open), RefState::kUnknown, 0 }; }

		// Both games join with the container holding a_items of the item in their copies (the model's Init).
		std::string Start(std::int64_t a_items)
		{
			for (int q = 1; q <= PLAYERS; ++q) {
				games[q] = std::make_unique<LootTest::Game>(static_cast<PeerId>(q), 0xA0 + static_cast<std::uint64_t>(q));
				games[q]->holders[CHEST][ITEM] = a_items;
				players[games[q]->Join(f, std::format("Player{}", q))] = q;
			}
			f.fake->Settle();
			for (int q = 1; q <= PLAYERS; ++q) {
				games[q]->Handle(nullptr, f.fake->Take(static_cast<PeerId>(q)));  // the joins' world states
				games[q]->outbox.clear();
			}
			return {};
		}

		int Who(std::uint32_t a_id) const
		{
			const auto it = players.find(a_id);
			return it != players.end() ? it->second : -1;
		}

		// What the server sent each game since the last call, queued, and as the model writes it.
		std::array<std::vector<std::string>, PLAYERS + 1> Collect()
		{
			std::array<std::vector<std::string>, PLAYERS + 1> out;
			for (int q = 1; q <= PLAYERS; ++q) {
				for (auto& packet : f.fake->Take(static_cast<PeerId>(q))) {
					if (packet.empty()) {
						continue;
					}
					const std::span<const std::uint8_t> data{ packet };
					Incoming in;
					switch (Protocol::PeekType(packet).value_or(MT{})) {
					case MT::kContainerChanged:
						if (const auto change = Protocol::DecodeIndexedContainerChange(data)) {
							if (change->change.item == Protocol::CONTAINER_EMPTIED && Who(change->playerId) != q) {
								// A friend's take that left the container bare of the session's things is followed by its
								// emptying (LootSync::Report; TryEmpty here): the model has none, so it goes with the take.
								if (!s2c[q].empty() && s2c[q].back().text.starts_with("c-1:")) {
									s2c[q].back().packets.push_back(std::move(packet));
									continue;
								}
								in.text = "emptied";
							} else if (Who(change->playerId) != q) {
								in.text = std::format("c{:+d}:{}", change->change.count, Who(change->playerId));
							}
						} else {
							in.text = "?";
						}
						break;
					case MT::kRefStateChanged:
						if (const auto state = Protocol::DecodeRefState(data); state && state->refId == DOOR) {
							in.door = *state;
							in.text = std::format("d{}:{}", state->open, state->playerId == 0 ? 0 : Who(state->playerId));
						} else {
							continue;
						}
						break;
					case MT::kWorldState:
						if (const auto world = Protocol::DecodeWorldState(data)) {
							for (const auto& state : world->refStates) {
								if (state.refId == DOOR) {
									in.door = state;
									in.text = std::format("d{}:{}", state.open, state.playerId == 0 ? 0 : Who(state.playerId));
								}
							}
							if (!world->containerChanges.empty()) {
								in.text += "+changes";  // the model's world state holds only the door
							}
							if (in.text.empty()) {
								continue;
							}
						} else {
							in.text = "?";
						}
						break;
					default:
						continue;
					}
					if (!in.text.empty()) {
						out[q].push_back(in.text);
					}
					in.packets.push_back(std::move(packet));
					s2c[q].push_back(std::move(in));
				}
			}
			return out;
		}

		// A game's own moves, numbered, as they come to the front: its ledger counts them (they are in its world already).
		void DrainEchoes()
		{
			for (int q = 1; q <= PLAYERS; ++q) {
				while (!s2c[q].empty() && s2c[q].front().text.empty()) {
					games[q]->Handle(nullptr, s2c[q].front().packets);
					s2c[q].pop_front();
				}
			}
		}

		// The player moves one of the item (a_count -1 a take, +1 a put) in their own game; the frame reports it.
		std::string Move(int a_player, std::int32_t a_count)
		{
			auto& g = *games[a_player];
			auto& have = g.holders[CHEST][ITEM];
			auto& carried = g.carried[ITEM];
			if ((a_count < 0 ? have : carried) <= 0) {
				return "nothing to move";
			}
			have += a_count;
			carried -= a_count;
			g.moves.push_back({ CHEST, ITEM, a_count });
			g.FlushLoot();
			LootTest::Packets reports;
			for (auto& packet : std::exchange(g.outbox, {})) {
				if (LootTest::IsType(packet, MT::kReportContainer)) {
					reports.push_back(std::move(packet));
				}
			}
			// The move, and after a take that left the container bare of the session's things its emptying (LootSync::Report).
			const auto emptied = [](const std::vector<std::uint8_t>& a_packet) {
				const auto change = Protocol::DecodeContainerChange(a_packet);
				return change && change->item == Protocol::CONTAINER_EMPTIED;
			};
			if (reports.empty() || reports.size() > 2 || emptied(reports.front()) || (reports.size() == 2 && (a_count > 0 || !emptied(reports.back())))) {
				return std::format("the game sent {} reports of the move", reports.size());
			}
			c2s[a_player].push_back(std::move(reports));
			return {};
		}

		// The step; empty, or what went wrong. a_before is the model's state before it (heard: what the game knew).
		std::string Take(const ModelStep& a_s, const ModelStep& a_before)
		{
			const auto q = a_s.player;
			auto&      g = *games[q];
			if (a_s.act == "take" || a_s.act == "put") {
				return Move(q, a_s.act == "take" ? -1 : 1);
			}
			if (a_s.act == "toggle") {
				door[q] = 1 - door[q];
				return {};
			}
			if (a_s.act == "look") {
				// The watcher reads the door: our player near it, the reports not paced (the model's Look).
				DoorShare::Watch watch;
				watch.quiet = true;
				watch.seen = true;
				watch.changed = door[q] != said[q];
				watch.near = true;
				if (DoorShare::OnLook(watch) != DoorShare::Look::kSend) {
					return "the watcher doesn't report the door";
				}
				said[q] = door[q];
				book[q].Sent(Door(door[q]));
				c2s[q].push_back({ Protocol::Encode(Door(door[q]), MT::kReportRefState) });
				return {};
			}
			if (a_s.Server()) {
				if (a_s.act == "repeat") {
					// The game asks for the world state (a gap, a rejoin, a load); its answer holds the door's state.
					const auto from = g.loot.Numbers().Numbers().Next();
					f.fake->Deliver(static_cast<PeerId>(q), Protocol::Encode(Protocol::WorldRequest{ g.sessionId, from, Protocol::WorldRequest::kGap }));
				} else {
					if (c2s[q].empty()) {
						return "the game sent nothing";
					}
					for (auto& packet : c2s[q].front()) {
						f.fake->Deliver(static_cast<PeerId>(q), std::move(packet));
					}
					c2s[q].pop_front();
				}
				f.fake->Settle();
				const auto sent = Collect();
				for (int p = 1; p <= PLAYERS; ++p) {
					if (sent[p] != a_s.sent[p]) {
						return std::format("player {} was sent {}; the model sends {}", p, Joined(sent[p]), Joined(a_s.sent[p]));
					}
				}
				return {};
			}
			// A game reads what the server sent it.
			if (s2c[q].empty()) {
				return "nothing came";
			}
			auto in = std::move(s2c[q].front());
			s2c[q].pop_front();
			if (in.text != a_s.msg) {
				return std::format("it reads {}, the model {}", in.text, a_s.msg);
			}
			if (a_s.act == "changed") {
				g.Handle(nullptr, in.packets);  // LootSync::Live: the friend's move goes into our copy
				g.outbox.clear();
				// Numbered before our own moves of the item, it went in before them (LootSync::TryApply): an item our player
				// put back after a take that lost the race is taken out again, and that take is reported with the frame's
				// report (the model's RecvChanged sends it at once).
				g.FlushLoot();
				LootTest::Packets reports;
				for (auto& packet : std::exchange(g.outbox, {})) {
					if (LootTest::IsType(packet, MT::kReportContainer)) {
						reports.push_back(std::move(packet));
					}
				}
				if (reports.size() > 1) {
					return std::format("the game sent {} reports after a friend's move", reports.size());
				}
				if (!reports.empty()) {
					c2s[q].push_back(std::move(reports));
				}
				return {};
			}
			if (!in.door) {
				return "not a door's state";
			}
			if (a_s.act == "refuse") {
				return {};  // their stand-in is far from the door here (WorldSync::OfferRefState): nothing changes
			}
			if (a_s.act != "door") {
				return "unknown action";
			}
			// WorldSync::OfferRefState: only news is applied (DoorShare::Book), what the watcher holds as said is the
			// state (DoorShare::Heard), and the door is set to it.
			const auto news = book[q].Take(*in.door);
			const auto modelNews = in.door->playerId != 0 || a_before.heard[q] != in.door->open;
			if (news != modelNews) {
				return std::format("the game takes it as {}; the model {}", news ? "news" : "a repeat", modelNews ? "news" : "a repeat");
			}
			if (news) {
				said[q] = DoorShare::Heard(*in.door, Door(said[q]), true).open;
				door[q] = in.door->open;
			}
			return {};
		}

		// Each game against the model's after the step; empty, or the first difference.
		std::string Compare(const ModelStep& a_s)
		{
			for (int q = 1; q <= PLAYERS; ++q) {
				const auto& g = *games[q];
				if (g.In(CHEST, ITEM) != a_s.cnt[q]) {
					return std::format("player {}'s copy holds {}, the model's {}", q, g.In(CHEST, ITEM), a_s.cnt[q]);
				}
				const auto carried = g.carried.contains(ITEM) ? g.carried.at(ITEM) : 0;
				if (carried != a_s.inv[q]) {
					return std::format("player {} carries {}, the model's {}", q, carried, a_s.inv[q]);
				}
				if (door[q] != a_s.door[q] || said[q] != a_s.said[q]) {
					return std::format("player {}'s door is {} and its watcher's {}; the model's {} and {}", q, door[q], said[q], a_s.door[q], a_s.said[q]);
				}
			}
			return {};
		}
	};

	Verdict ReplayTrace(const Trace& a_trace)
	{
		Verdict out;
		// The model's Init: the container holds Items (2 in the container model, 1 in the door model, where it isn't used).
		const auto items = a_trace.name.ends_with("_Container") ? 2 : 1;
		Replay     r;
		if (auto failure = r.Start(items); !failure.empty()) {
			out.failure = failure;
			return out;
		}
		ModelStep before;
		for (int q = 1; q <= PLAYERS; ++q) {
			before.cnt[q] = items;
			before.heard[q] = -1;
		}
		for (const auto& step : a_trace.steps) {
			std::string error;
			const auto  s = Read(step, error);
			if (!s) {
				out.failure = std::format("unreadable step '{}': {}", step.text, error);
				return out;
			}
			++out.steps;
			if (auto failure = r.Take(*s, before); !failure.empty()) {
				out.failure = std::format("step {} '{}': {}", out.steps, step.text, failure);
				return out;
			}
			r.DrainEchoes();
			if (auto failure = r.Compare(*s); !failure.empty()) {
				out.failure = std::format("after step {} '{}': {}", out.steps, step.text, failure);
				return out;
			}
			before = *s;
		}
		return out;
	}
}

TEST("model's container and door: the real LootSync, DoorShare and server move, report and take as the model's do, step by step")
{
	std::string source;
	const auto  traces = TlaVectors::Load("ContainerDoor", TlaVectors::ContainerDoor, source);
	REQUIRE(!traces.empty());
	std::size_t failed = 0, steps = 0;
	for (const auto& trace : traces) {
		const auto verdict = ReplayTrace(trace);
		steps += verdict.steps;
		if (verdict.failure.empty()) {
			continue;
		}
		if (++failed <= SHOWN) {
			std::string lines;
			for (const auto& step : trace.steps) {
				lines += "\n      " + step.text;
			}
			Test::Fail(__FILE__, __LINE__, std::format("{} disagrees with the model: {}\n    the trace:{}", trace.name, verdict.failure, lines));
		}
	}
	std::printf("  %zu traces of %s replayed (%zu steps), %zu disagreed\n", traces.size(), source.c_str(), steps, failed);
	CHECK(failed == 0);
}
