// The TLA+ model of item pickups (specs/tla/ItemPickup.tla) against the real server: every server step of the model's
// behaviours (tests/ItemPickupVectors.h, from tools/tla/vectors.py) replayed on the real DropStore, whose book must be
// the model's sBook after each step, and on the real Server, which must send each game what the model's server sends.
// A disagreement is a bug in the code or in the model (specs/tla/README.md, "Model-driven tests of the code").

#include "ItemPickupVectors.h"
#include "ServerFixture.h"
#include "TlaVectors.h"

#include "DropStore.h"

using namespace TestServer;

namespace
{
	using TlaVectors::Step;
	using TlaVectors::Trace;

	constexpr int           PLAYERS = 2;
	constexpr std::uint64_t SESSION = 0x7A0000000000005Eull;
	constexpr std::size_t   SHOWN = 6;  // failing traces shown in full; the rest are counted

	// A model drop's nonce in the replay (the model has one id for the nonce and the drop id; the server gives its own).
	std::uint64_t NonceOf(int a_n) { return 0x7A00000000000000ull + static_cast<std::uint64_t>(a_n); }
	// Each model player's game says it plays this character (a record's DropRecord::character).
	std::uint64_t CharacterOf(int a_player) { return 0xC0 + static_cast<std::uint64_t>(a_player); }

	Protocol::DroppedItem Item(int a_n)
	{
		Protocol::DroppedItem item;
		item.nonce = NonceOf(a_n);
		item.base = 0x0004F46A;
		item.count = 1;
		item.worldspace = 0x0000003C;
		item.x = 100.0f * static_cast<float>(a_n);
		return item;
	}

	// One server step of the model (tools/tla/vectors.py describes the line).
	struct ModelStep
	{
		std::string              act;
		int                      player = 0;
		int                      n = 0;
		std::vector<int>         made, took;
		bool                     sIn[PLAYERS + 1] = {};
		bool                     reach[PLAYERS + 1] = {};
		std::vector<std::string> book;               // per drop 1..: n, o<owner>, l, t<taker>
		std::vector<std::string> sent[PLAYERS + 1];  // what each game was sent: w, p<n>, g<n>:<taker>, L<n,...>
	};

	std::vector<int> Ids(const std::string& a_list)
	{
		std::vector<int> out;
		if (a_list == "-") {
			return out;
		}
		for (const auto& id : TlaVectors::Split(a_list, ",")) {
			out.push_back(std::stoi(id));
		}
		return out;
	}

	std::optional<ModelStep> Read(const Step& a_step, std::string& a_error)
	{
		if (a_step.fields.size() != 5) {
			a_error = "not five fields";
			return std::nullopt;
		}
		ModelStep  out;
		const auto head = TlaVectors::Words(a_step.fields[0]);
		const auto sent = TlaVectors::Split(a_step.fields[4], ";");
		if (head.size() != 5 || a_step.fields[1].size() != PLAYERS || a_step.fields[2].size() != PLAYERS || sent.size() != PLAYERS) {
			a_error = "malformed";
			return std::nullopt;
		}
		out.act = head[0];
		out.player = std::stoi(head[1]);
		out.n = std::stoi(head[2]);
		out.made = Ids(head[3]);
		out.took = Ids(head[4]);
		for (int q = 1; q <= PLAYERS; ++q) {
			out.sIn[q] = a_step.fields[1][static_cast<std::size_t>(q - 1)] == '1';
			out.reach[q] = a_step.fields[2][static_cast<std::size_t>(q - 1)] == '1';
			out.sent[q] = TlaVectors::Words(sent[static_cast<std::size_t>(q - 1)]);
		}
		out.book = TlaVectors::Words(a_step.fields[3]);
		if (out.player < 1 || out.player > PLAYERS) {
			a_error = "no such player";
			return std::nullopt;
		}
		return out;
	}

	// Messages compared as the model has them, each run of one kind in order of drop: the model's server sends a set's
	// messages in the order of its drop ids, the real one in the order of its own (which it gives as reports come).
	std::vector<std::string> Canonical(std::vector<std::string> a_messages)
	{
		const auto key = [](const std::string& a_message) {
			const auto end = a_message.find(':');
			return std::make_pair(a_message.front(), a_message.size() > 1 && a_message[1] != '-' && a_message.front() != 'L' ? std::stoi(a_message.substr(1, end - 1)) : 0);
		};
		for (std::size_t i = 0; i < a_messages.size();) {
			auto j = i + 1;
			while (j < a_messages.size() && a_messages[j].front() == a_messages[i].front()) {
				++j;
			}
			std::stable_sort(a_messages.begin() + static_cast<std::ptrdiff_t>(i), a_messages.begin() + static_cast<std::ptrdiff_t>(j),
				[&](const auto& a, const auto& b) { return key(a) < key(b); });
			i = j;
		}
		return a_messages;
	}

	std::string Joined(const std::vector<std::string>& a_words)
	{
		std::string out;
		for (const auto& word : a_words) {
			out += (out.empty() ? "" : " ") + word;
		}
		return out.empty() ? "(nothing)" : out;
	}

	// The replay of one trace, with what went wrong (empty: the code agreed with the model at every step).
	struct Verdict
	{
		std::string failure;
		std::size_t steps = 0;
	};

	// ---- the real DropStore, driven as Server.cpp's handlers drive it ----

	Verdict ReplayStore(const Trace& a_trace)
	{
		DropStore                    store;
		std::map<int, std::uint32_t> ids;     // model drop -> the store's drop id
		std::map<int, int>           owners;  // model drop -> its reporter
		Verdict                      out;
		for (const auto& step : a_trace.steps) {
			std::string error;
			const auto  s = Read(step, error);
			if (!s) {
				out.failure = std::format("unreadable step '{}': {}", step.text, error);
				return out;
			}
			const auto player = static_cast<std::uint32_t>(s->player);
			const auto id = [&](int a_n) { return ids.contains(a_n) ? ids[a_n] : 0xFFFF0000u + static_cast<std::uint32_t>(a_n); };
			if (s->act == "hello" || s->act == "leave") {
				store.DropOffers(player);  // leave, also before a hello on a welcomed connection (Server.cpp welcome)
			} else if (s->act == "report") {
				const auto added = store.Add(player, Item(s->n));
				if (added.outcome == DropStore::Outcome::kAdded) {
					ids[s->n] = added.drop->dropId;
					owners[s->n] = s->player;
				}
			} else if (s->act == "placed") {
				store.Confirm(player, id(s->n));
			} else if (s->act == "kept") {
				store.Keep(player, id(s->n));
			} else if (s->act == "take") {
				store.Take(player, id(s->n));
			} else if (s->act == "giveback") {
				store.GiveBack(player, id(s->n));
			} else if (s->act == "record") {
				Protocol::DropRecord record{ SESSION, {}, {}, CharacterOf(s->player) };
				for (const auto n : s->made) {
					record.made.push_back(NonceOf(n));
				}
				for (const auto n : s->took) {
					record.taken.push_back(id(n));
				}
				store.SetCharacter(player, record.character);  // handleDropRecord, before the answer
				store.Reconcile(player, record, SESSION);
			} else if (s->act != "ignore") {
				out.failure = std::format("step '{}': unknown action", step.text);
				return out;
			}
			++out.steps;
			// The book against the model's sBook.
			std::size_t offers = 0, lying = 0, taken = 0;
			for (std::size_t i = 0; i < s->book.size(); ++i) {
				const int   n = static_cast<int>(i) + 1;
				const auto& want = s->book[i];
				std::string got = "n";
				if (ids.contains(n)) {
					const auto sid = ids[n];
					auto       probe = store;  // a copy: Keep says whether it is an offer of that owner
					if (store.Find(sid)) {
						got = "l";
					} else if (const auto taker = store.TakerOf(sid); taker != 0) {
						got = std::format("t{}", taker);
					} else if (probe.Keep(static_cast<std::uint32_t>(owners[n]), sid)) {
						got = std::format("o{}", owners[n]);
					}
				}
				offers += want.front() == 'o';
				lying += want == "l";
				taken += want.front() == 't';
				if (got != want) {
					out.failure = std::format("after step {} '{}': drop {} is {} in the store, {} in the model", out.steps, step.text, n, got, want);
					return out;
				}
			}
			if (store.OfferCount() != offers || store.LyingCount() != lying || store.TakenCount() != taken) {
				out.failure = std::format("after step {} '{}': the store has {} offers, {} lying, {} taken; the model {}, {}, {}", out.steps, step.text, store.OfferCount(),
					store.LyingCount(), store.TakenCount(), offers, lying, taken);
				return out;
			}
		}
		return out;
	}

	// ---- the real Server (a FakeTransport's players are the model's games) ----

	struct ServerReplay
	{
		// A hello answered at once however often it comes: the model has no time, so its rejoins come as fast as it
		// likes, where the real server answers a game saying hello again and again only as its budget refills.
		static Server::Options Untimed()
		{
			Server::Options options;
			options.worldStateRefill = std::chrono::milliseconds(1);
			return options;
		}

		Fixture                            f{ Untimed() };
		std::map<int, std::uint32_t>       playerIds;   // model player -> the server's player id
		std::map<std::uint32_t, int>       players;     // ... and back
		std::map<int, std::uint32_t>       ids;         // model drop -> the server's drop id
		std::map<std::uint32_t, int>       drops;       // ... and back
		std::uint64_t                      session = 0;

		static Protocol::Hello HelloOf(int a_player) { return Fixture::MakeHello(std::format("Player{}", a_player), 0xA0 + static_cast<std::uint64_t>(a_player)); }

		std::uint32_t Id(int a_n) const
		{
			const auto it = ids.find(a_n);
			return it != ids.end() ? it->second : 0xFFFF0000u + static_cast<std::uint32_t>(a_n);
		}

		std::string DropName(std::uint32_t a_dropId) const
		{
			const auto it = drops.find(a_dropId);
			return it != drops.end() ? std::to_string(it->second) : std::format("?{}", a_dropId);
		}

		std::string PlayerName(std::uint32_t a_playerId) const
		{
			if (a_playerId == 0) {
				return "0";
			}
			const auto it = players.find(a_playerId);
			return it != players.end() ? std::to_string(it->second) : std::format("?{}", a_playerId);
		}

		void Welcomed(int a_player, const Protocol::Welcome& a_welcome)
		{
			playerIds[a_player] = a_welcome.playerId;
			players[a_welcome.playerId] = a_player;
			session = a_welcome.sessionId;
		}

		// What the server sent a_player since the last call, as the model's messages (packets the model has no part in
		// left out).
		std::vector<std::string> Sent(int a_player)
		{
			std::vector<std::string> out;
			for (const auto& packet : f.fake->Take(static_cast<PeerId>(a_player))) {
				if (packet.empty()) {
					continue;
				}
				const std::span<const std::uint8_t> data{ packet };
				switch (Protocol::PeekType(packet).value_or(MT{})) {
				case MT::kWelcome:
					if (const auto welcome = Protocol::DecodeWelcome(data)) {
						Welcomed(a_player, *welcome);
					}
					out.push_back("w");
					break;
				case MT::kDropPlaced:
					if (const auto item = Protocol::DecodeDroppedItem(data)) {
						if (item->dropId != 0 && item->nonce > NonceOf(0) && item->nonce <= NonceOf(1000)) {
							const int n = static_cast<int>(item->nonce - NonceOf(0));
							ids[n] = item->dropId;
							drops[item->dropId] = n;
						}
						out.push_back("p" + DropName(item->dropId));
					}
					break;
				case MT::kDropGone:
					if (const auto gone = Protocol::DecodeDropGone(data)) {
						out.push_back("g" + DropName(gone->dropId) + ":" + PlayerName(gone->takerId));
					}
					break;
				case MT::kDropList:
					if (const auto list = Protocol::DecodeDropList(data)) {
						std::vector<int> listed;
						std::string      unknown;
						for (const auto& drop : list->drops) {
							if (const auto it = drops.find(drop.dropId); it != drops.end()) {
								listed.push_back(it->second);
							} else {
								unknown += std::format(",?{}", drop.dropId);
							}
						}
						std::ranges::sort(listed);
						std::string text;
						for (const auto n : listed) {
							text += (text.empty() ? "" : ",") + std::to_string(n);
						}
						out.push_back("L" + (text.empty() && unknown.empty() ? std::string{ "-" } : text + unknown));
					}
					break;
				default:
					break;
				}
			}
			return out;
		}
	};

	Verdict ReplayServer(const Trace& a_trace)
	{
		ServerReplay r;
		Verdict      out;
		// The model starts with both games in the session.
		for (int q = 1; q <= PLAYERS; ++q) {
			const auto welcome = r.f.Join(static_cast<PeerId>(q), ServerReplay::HelloOf(q));
			if (!welcome) {
				out.failure = std::format("player {} wasn't welcomed at the start", q);
				return out;
			}
			r.Welcomed(q, *welcome);
		}
		r.f.fake->Settle();
		for (int q = 1; q <= PLAYERS; ++q) {
			r.f.fake->Take(static_cast<PeerId>(q));
		}
		for (const auto& step : a_trace.steps) {
			std::string error;
			const auto  s = Read(step, error);
			if (!s) {
				out.failure = std::format("unreadable step '{}': {}", step.text, error);
				return out;
			}
			const auto peer = static_cast<PeerId>(s->player);
			if (s->act == "hello") {
				if (!s->sIn[s->player]) {
					r.f.fake->Connect(peer);  // a new connection; else a hello again on the one the server has (Steam's)
				}
				r.f.fake->Deliver(peer, Protocol::Encode(ServerReplay::HelloOf(s->player)));
			} else if (s->act == "leave") {
				r.f.fake->Drop(peer);
			} else if (s->act == "report") {
				const auto item = Item(s->n);
				StandAt(r.f, peer, item.cell, item.worldspace, item.x, item.y, item.z);  // a drop is kept only near its dropper
				r.f.fake->Deliver(peer, Protocol::Encode(item, MT::kReportDrop));
			} else if (s->act == "placed" || s->act == "kept" || s->act == "take" || s->act == "giveback") {
				const auto op = s->act == "placed" ? Protocol::DropClaim::kPlaced
				              : s->act == "kept"   ? Protocol::DropClaim::kKept
				              : s->act == "take"   ? Protocol::DropClaim::kTake
				                                   : Protocol::DropClaim::kGiveBack;
				r.f.fake->Deliver(peer, Protocol::Encode(Protocol::ClaimDrop{ r.Id(s->n), op }));
			} else if (s->act == "record") {
				Protocol::DropRecord record{ r.session, {}, {}, CharacterOf(s->player) };
				for (const auto n : s->made) {
					record.made.push_back(NonceOf(n));
				}
				for (const auto n : s->took) {
					record.taken.push_back(r.Id(n));
				}
				r.f.fake->Deliver(peer, Protocol::Encode(record));
			} else if (s->act != "ignore") {
				out.failure = std::format("step '{}': unknown action", step.text);
				return out;
			}
			r.f.fake->Settle();
			++out.steps;
			for (int q = 1; q <= PLAYERS; ++q) {
				auto got = r.Sent(q);
				if (!s->reach[q]) {
					continue;  // lost: the server no longer has them, their game left the session, or it is on a new connection whose hello the server hasn't read
				}
				const auto want = Canonical(s->sent[q]);
				got = Canonical(std::move(got));
				if (got != want) {
					out.failure = std::format("step {} '{}': player {} was sent {}; the model sends {}", out.steps, step.text, q, Joined(got), Joined(want));
					const auto log = r.f.LogLines();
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

	// Replays every trace with a_replay; the test fails with the first few that disagree, each with its steps.
	void ReplayAll(const char* a_what, Verdict (*a_replay)(const Trace&), std::size_t a_most = SIZE_MAX)
	{
		std::string source;
		const auto  traces = TlaVectors::Load("ItemPickup", TlaVectors::ItemPickup, source);
		REQUIRE(!traces.empty());
		std::size_t failed = 0, ran = 0, steps = 0;
		for (const auto& trace : traces) {
			if (ran == a_most) {
				break;
			}
			++ran;
			const auto verdict = a_replay(trace);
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
		std::printf("  %s: %zu traces of %s replayed (%zu steps), %zu disagreed\n", a_what, ran, source.c_str(), steps, failed);
		CHECK(failed == 0);
	}
}

TEST("model's item pickups: the real DropStore's book is the model's sBook after every server step of its behaviours")
{
	ReplayAll("DropStore", ReplayStore);
}

TEST("model's item pickups: the real server sends each game what the model's server sends, step by step")
{
	ReplayAll("Server", ReplayServer);
}
