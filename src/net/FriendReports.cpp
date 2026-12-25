#include "net/FriendReports.h"

#include "BugReport.h"
#include "Config.h"
#include "Name.h"
#include "Text.h"
#include "game/Hud.h"
#include "game/RemotePlayers.h"
#include "game/UiKeyNames.h"

#include <mutex>
#include <thread>

namespace FriendReports
{
	namespace
	{
		ReportShare::Asker                     asker;
		ReportShare::Sender                    sender;
		std::string                            ourFile;
		std::vector<std::vector<std::uint8_t>> outgoing;

		// A friend's report is scrubbed and saved on a thread of its own (it can be 2 MB); what came of it waits here.
		struct Saved
		{
			std::string   stamp;
			std::uint32_t player = 0;
			std::string   name;
			std::string   file;  // empty: it couldn't be saved
		};
		std::mutex         savedLock;
		std::vector<Saved> saved;

		void Post(Saved a_saved)
		{
			std::scoped_lock l{ savedLock };
			saved.push_back(std::move(a_saved));
		}

		std::string NameNow(std::uint32_t a_id)
		{
			const auto name = RemotePlayers::NameOf(a_id);
			return name.empty() ? Name::Shown({}, a_id) : name;
		}
	}

	Asked Ask(std::uint32_t a_own)
	{
		if (const auto now = asker.Now(); now == ReportShare::Asker::State::kAsking || now == ReportShare::Asker::State::kOpen) {
			return { ourFile };
		}
		// Ours is written before the server gives the mark its number, so this line is the moment in our own report.
		REX::INFO("Bug report mark: ours; the others' logs say \"asked by player {}\"", a_own);
		const auto result = BugReport::Write(BugReport::Why::kAsked);
		if (!result.written) {
			return {};
		}
		ourFile = result.file;
		asker.Ask(result.stamp);
		outgoing.push_back(Protocol::Encode(Protocol::ReportAsk{}));
		return { ourFile };
	}

	const ReportShare::Asker& Ours() { return asker; }
	const std::string&        OurFile() { return ourFile; }

	std::optional<Question> Waiting()
	{
		const auto& question = sender.Asked();
		return question ? std::optional{ Question{ question->serial, NameNow(question->asker) } } : std::nullopt;
	}

	bool No(std::uint64_t a_serial)
	{
		const auto answer = sender.No(a_serial);
		if (!answer) {
			return false;
		}
		REX::INFO("Bug report: we said no to sending ours");
		outgoing.push_back(Protocol::Encode(*answer));
		return true;
	}

	Sent Yes(std::uint64_t a_serial, std::string& a_file)
	{
		const auto question = sender.Asked();
		if (!question || question->serial != a_serial) {
			return Sent::kOver;
		}
		std::string text;
		const auto  result = BugReport::WriteForFriend(question->asker, text);
		a_file = result.file;
		const auto answer = sender.Yes(a_serial, std::move(text));
		if (!answer) {
			return Sent::kOver;
		}
		outgoing.push_back(Protocol::Encode(*answer));
		return answer->word == Protocol::ReportWord::kYes ? Sent::kSending : Sent::kFailed;
	}

	std::uint32_t Sending() { return sender.To(); }
	std::string   SendingTo() { return NameNow(sender.To()); }

	void Stop()
	{
		if (const auto answer = sender.Stop()) {
			REX::INFO("Bug report: we stopped sending ours");
			outgoing.push_back(Protocol::Encode(*answer));
		}
	}

	void OnAsked(const Protocol::ReportAsked& a_msg, std::uint32_t a_own)
	{
		REX::INFO("Bug report mark {}, asked by player {}", a_msg.ask, a_msg.playerId);
		asker.OnAsked(a_msg, a_own);
		if (sender.OnAsked(a_msg, a_own)) {
			Hud::Notify(Text::Format("report.asks", { { "player", NameNow(a_msg.playerId) }, { "key", UiKeyNames::Display(Config::Get().keyMenu) } }));
		}
	}

	void OnAnswer(const Protocol::ReportAnswer& a_msg, std::uint32_t a_own)
	{
		if (a_msg.playerId != a_own || a_msg.word == Protocol::ReportWord::kRefused) {
			asker.OnAnswer(a_msg, NameNow(a_msg.playerId));
		} else {
			sender.OnAnswer(a_msg, ReportShare::Clock::now());
		}
	}

	void OnPiece(const Protocol::ReportPiece& a_piece)
	{
		auto whole = asker.OnPiece(a_piece);
		if (!whole) {
			return;
		}
		const auto stamp = asker.Stamp();
		const auto player = whole->player;
		const auto name = NameNow(player);
		try {
			std::thread{ [stamp, player, name, text = std::move(whole->text)]() mutable {
				std::string file;
				try {
					file = BugReport::SaveFriend(stamp, player, ReportShare::Clean(std::move(text))).file;
				} catch (const std::exception& e) {
					REX::ERROR("Bug report: {}", e.what());
				}
				Post({ stamp, player, name, file });
			} }.detach();
		} catch (const std::exception& e) {
			REX::ERROR("Bug report: couldn't start saving player {}'s ({})", player, e.what());
			Post({ stamp, player, name, {} });
		}
	}

	void Frame(std::optional<std::size_t> a_queued)
	{
		std::vector<Saved> done;
		{
			std::scoped_lock l{ savedLock };
			done.swap(saved);
		}
		for (const auto& one : done) {
			asker.OnSaved(one.stamp, one.player, !one.file.empty());
			if (!one.file.empty()) {
				Hud::Notify(Text::Format("report.friend_saved", { { "player", one.name }, { "file", one.file } }));
			}
		}
		if (const auto piece = sender.Next(ReportShare::Clock::now(), a_queued)) {
			outgoing.push_back(Protocol::Encode(*piece));
		}
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void Reset()
	{
		asker.OnSessionEnded();
		sender.Reset();
		outgoing.clear();
	}

	std::string Describe()
	{
		constexpr std::array STAGES{ "waiting", "next", "sending", "received", "saved", "failed", "no", "cant", "stopped", "noanswer" };
		constexpr std::array STATES{ "idle", "asking", "open", "refused", "over" };
		auto                 out = std::format("ask={} asked={} sendingTo={}", STATES[static_cast<std::size_t>(asker.Now())], sender.Asked() ? sender.Asked()->asker : 0, sender.To());
		for (const auto& entry : asker.Friends()) {
			out += std::format(" player{}={}:{}/{}", entry.id, STAGES[static_cast<std::size_t>(entry.stage)], entry.got, entry.size);
		}
		return out;
	}
}
