#pragma once

#include "Protocol.h"
#include "ReportShare.h"

// Friends' logs in one bug report: the menu's button asks the others in the session for theirs, each is asked in their own
// game, and the report of each who says yes comes through the server and lands beside ours (ReportShare.h has the rules,
// BugReport.h writes the files, common/ReportBook.h is the server's side). Never without that player's own yes, each time.
// Main thread only.
namespace FriendReports
{
	// Writes our own report now and asks the others for theirs. file: ours; empty: it couldn't be written, and nobody is asked.
	struct Asked
	{
		std::string file;
	};
	Asked Ask(std::uint32_t a_own);

	// How our own ask goes, for the menu.
	[[nodiscard]] const ReportShare::Asker& Ours();
	[[nodiscard]] const std::string&        OurFile();

	// The question waiting for the player's answer: its number (ReportShare::Sender::Question) and who asks.
	struct Question
	{
		std::uint64_t serial = 0;
		std::string   name;
	};
	[[nodiscard]] std::optional<Question> Waiting();

	// The player's answer to the question a page was drawn for. False: that question is over, and nothing was sent.
	bool No(std::uint64_t a_serial);

	enum class Sent
	{
		kOver,    // that question is over: nothing was made or sent
		kFailed,  // our report couldn't be written: nothing is sent
		kSending,
	};
	// a_file: the copy of what is sent.
	Sent Yes(std::uint64_t a_serial, std::string& a_file);

	// Whom our report goes to, from the yes until its last piece is sent (0: nobody), their name, and taking the yes back.
	[[nodiscard]] std::uint32_t Sending();
	[[nodiscard]] std::string   SendingTo();
	void                        Stop();

	void OnAsked(const Protocol::ReportAsked& a_msg, std::uint32_t a_own);
	void OnAnswer(const Protocol::ReportAnswer& a_msg, std::uint32_t a_own);
	void OnPiece(const Protocol::ReportPiece& a_piece);

	// a_queued: bytes sent reliably and not there yet (ClientConnection::QueuedReliable).
	void Frame(std::optional<std::size_t> a_queued);
	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// The connection is gone.
	void Reset();

	// For the dev channel.
	[[nodiscard]] std::string Describe();
}
