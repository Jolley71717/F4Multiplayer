#include "server/ServerRun.h"

// What the host decides: kicks, bans, the lock, the password, the rules, the console, and bug reports.

namespace ServerParts
{
	// Writes the bans (when there's a file for them); false when it couldn't, which the log says.
	bool ServerRun::saveBans()
	{
		if (options.banFile.empty()) {
			return true;
		}
		if (!bans.Save(banPath)) {
			log(std::format("server: could not write the bans to {}; they hold until the server stops", banPath.filename().string()));
			return false;
		}
		return true;
	}

	// The host controls' state for the host's game (kHostInfo): the newest bans first.
	Protocol::HostInfo ServerRun::hostInfo(Protocol::HostResult a_result, Protocol::HostAction a_action)
	{
		Protocol::HostInfo info;
		info.locked = locked;
		info.password = !password.empty();
		info.result = a_result;
		info.action = a_action;
		info.bans = static_cast<std::uint32_t>(bans.Size());
		for (const auto& [key, player] : players) {
			if (player.awaiting && !player.kicked) {
				info.waiting.push_back({ player.askId, player.askName });
			}
		}
		std::ranges::sort(info.waiting, {}, &Protocol::HostInfo::Waiting::id);
		if (info.waiting.size() > Protocol::MAX_WAITING_SENT) {
			info.waiting.resize(Protocol::MAX_WAITING_SENT);
		}
		for (auto it = bans.Entries().rbegin(); it != bans.Entries().rend() && info.list.size() < Protocol::MAX_BANS_SENT; ++it) {
			info.list.push_back({ it->Id(), it->Alias(), it->name, it->bannedAt });
		}
		return info;
	}

	// To the host's game, if it is in the session: after any change (from its menu or the console).
	void ServerRun::tellHost(Protocol::HostResult a_result, Protocol::HostAction a_action)
	{
		const auto packet = Protocol::Encode(hostInfo(a_result, a_action));
		for (const auto& [key, player] : players) {
			if (player.local && player.welcomed && !player.kicked) {
				send(key, packet, true);
			}
		}
	}

	// Friends' logs in one bug report (common/ReportBook.h).
	void ServerRun::sayReports(const std::vector<ReportBook::Word>& a_words)
	{
		for (const auto& word : a_words) {
			if (const auto to = playerById(word.to); to && to->welcomed) {
				send(to->key, Protocol::Encode(word.answer), true);
			}
		}
	}

	void ServerRun::handleAskReports(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player) || !Protocol::DecodeReportAsk(a_data)) {
			return;
		}
		const auto now = Clock::now();
		auto&      last = budgetOf(a_player).reportAskAt;
		if (reports.Open() || (last && now - *last < ReportBook::ASK_EVERY)) {
			send(a_player.key, Protocol::Encode(Protocol::ReportAnswer{ 0, a_player.id, Protocol::ReportWord::kRefused }), true);
			return;
		}
		last = now;
		std::vector<ReportBook::Friend> friends;
		for (auto& [key, other] : players) {
			if (other.welcomed && !other.kicked && other.id != a_player.id) {
				const auto& no = budgetOf(other).reportNoAt;
				friends.push_back({ other.id, no && now - *no < ReportBook::NO_HOLDS });
			}
		}
		std::vector<ReportBook::Word> words;
		const auto                    ask = reports.Ask(a_player.id, friends, now, words);
		log(std::format("Bug report mark {}, asked by player {}", ask, a_player.id));
		for (const auto& [key, other] : players) {
			if (other.welcomed && !other.kicked) {
				send(key, Protocol::Encode(Protocol::ReportAsked{ ask, a_player.id, reports.Asks(other.id) }), true);
			}
		}
		sayReports(words);
	}

	void ServerRun::handleReportAnswer(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto answer = Protocol::DecodeReportAnswer(a_data);
		if (!answer) {
			return;
		}
		const auto                    now = Clock::now();
		std::vector<ReportBook::Word> words;
		if (reports.Answer(a_player.id, *answer, now, words) && answer->word == Protocol::ReportWord::kNo) {
			budgetOf(a_player).reportNoAt = now;
		}
		sayReports(words);
	}

	// Own budget (the book's): only the one player whose turn it is may send any, and nothing of it is kept.
	void ServerRun::handleReportPiece(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || !reports.Sends(a_player.id)) {
			return;
		}
		auto                          piece = Protocol::DecodeReportPiece(a_data);
		std::vector<ReportBook::Word> words;
		if (const auto to = reports.Piece(a_player.id, piece ? &*piece : nullptr, Clock::now(), words); to != 0) {
			if (const auto asker = playerById(to)) {
				piece->playerId = a_player.id;
				send(asker->key, Protocol::Encode(*piece), true);
			}
		}
		sayReports(words);
	}

	// Drops the player of that number with the reason (and, a_ban, bans them first, with every other connection of theirs).
	Protocol::HostResult ServerRun::removePlayer(std::uint32_t a_id, bool a_ban, std::string_view a_by)
	{
		using Protocol::HostResult;
		const auto it = std::ranges::find_if(players, [&](const auto& a_entry) { return a_entry.second.welcomed && !a_entry.second.kicked && a_entry.second.id == a_id; });
		if (it == players.end()) {
			return HostResult::kNoSuchPlayer;
		}
		if (it->second.local) {
			return HostResult::kNotTheHost;
		}
		auto& target = it->second;
		auto  result = HostResult::kDone;
		// Removed, not dropped: a locked session doesn't take them back (see handleHello).
		if (target.helloId != 0) {
			removed.insert(target.helloId);
		}
		if (target.transportId != 0) {
			removedAccounts.insert(target.transportId);
		}
		if (!a_ban) {
			log(std::format("server: player {} was kicked by {}", target.id, a_by));
		} else if (const auto entry = bans.Add(target.transportId, target.helloId, nowUnix(), target.name); !entry) {
			log(std::format("server: player {} could not be banned (their game and connection name no account{}); kicked instead", target.id,
				bans.Size() >= BanList::MAX_BANS ? ", or the ban list is full" : ""));
			result = HostResult::kNoIdentity;
		} else {
			log(std::format("server: player {} was banned by {} ({}; {} banned)", target.id, a_by, entry->Alias(), bans.Size()));
			if (target.source != 0 && target.transportId == 0) {
				bannedSources[entry->Id()] = target.source;  // a joiner by address: their address too, for this run
			}
			if (!saveBans()) {
				result = HostResult::kNotSaved;
			}
		}
		const auto reason = a_ban && result != HostResult::kNoIdentity ? Protocol::RemovedReason::kBanned : Protocol::RemovedReason::kKicked;
		const auto tell = [&](Player& a_player) {
			send(a_player.key, Protocol::Encode(Protocol::Removed{ reason }), true);
			disconnect(a_player);
		};
		// Their other connections (the same account, still connected another way) go with a ban.
		if (reason == Protocol::RemovedReason::kBanned) {
			for (auto& [key, other] : players) {
				if (key != target.key && !other.local && !other.kicked && other.welcomed && bans.Find(other.transportId, other.helloId)) {
					log(std::format("server: player {} is the same account; dropped with the ban", other.id));
					tell(other);
				}
			}
		}
		tell(target);
		return result;
	}

	Protocol::HostResult ServerRun::unban(std::uint64_t a_id, std::string_view a_by)
	{
		if (a_id == 0) {
			const auto lifted = bans.Clear();
			bannedSources.clear();
			log(std::format("server: every ban lifted by {} ({})", a_by, lifted));
		} else {
			const auto alias = BanList::AliasOf(a_id);
			if (!bans.Remove(a_id)) {
				return Protocol::HostResult::kNoSuchBan;
			}
			bannedSources.erase(a_id);
			log(std::format("server: {} unbanned by {} ({} banned)", alias, a_by, bans.Size()));
		}
		return saveBans() ? Protocol::HostResult::kDone : Protocol::HostResult::kNotSaved;
	}

	Protocol::HostResult ServerRun::setLocked(bool a_locked, std::string_view a_by)
	{
		if (std::exchange(locked, a_locked) != a_locked) {
			log(a_locked ? std::format("server: the session was locked by {}: nobody new can join", a_by) : std::format("server: the session was unlocked by {}", a_by));
		}
		return Protocol::HostResult::kDone;
	}

	// Never the password itself in the log.
	Protocol::HostResult ServerRun::setPassword(std::string_view a_password, std::string_view a_by)
	{
		password = std::string{ a_password.substr(0, Protocol::MAX_PASSWORD_LENGTH) };
		joinKey.reset();  // made again, under the new password, at the next challenge
		log(password.empty() ? std::format("server: the password was removed by {}", a_by) : std::format("server: the password was changed by {}", a_by));
		return Protocol::HostResult::kDone;
	}

	// The host's answer for a joiner by address who waits (a_askId: HostInfo::Waiting::id).
	Protocol::HostResult ServerRun::decideJoin(std::uint32_t a_askId, bool a_admit, std::string_view a_by)
	{
		const auto it = std::ranges::find_if(players, [&](const auto& a_entry) { return a_entry.second.awaiting && !a_entry.second.kicked && a_entry.second.askId == a_askId; });
		if (it == players.end()) {
			return Protocol::HostResult::kNoSuchPlayer;
		}
		auto& player = it->second;
		player.awaiting = false;
		auto hello = std::exchange(player.askHello, {});
		if (a_admit) {
			log(std::format("server: {} let a joiner by address in", a_by));
			player.approved = true;
			welcome(player, hello);
		} else {
			log(std::format("server: {} turned a joiner by address away", a_by));
			reject(player, Protocol::REJECT_JOIN_REFUSED);
		}
		return Protocol::HostResult::kDone;
	}

	// The host changed the rules that may change as the session runs (Protocol::LiveRules): played by from here, and every
	// game told of what it plays by itself.
	Protocol::HostResult ServerRun::setRules(const Protocol::LiveRules& a_asked, std::string_view a_by)
	{
		auto       rules = options.rules.Clamped().WithLive(a_asked.rules);
		const bool on = rules.sharedStorage;
		rules.sharedStorage = options.rules.sharedStorage;
		const bool begins = on != rules.sharedStorage && turnStorage(rules, on);
		const bool fire = std::exchange(options.friendlyFire, a_asked.friendlyFire) != a_asked.friendlyFire;
		const auto before = std::exchange(options.rules, rules);
		if (fire || before != rules) {
			broadcast(Protocol::Encode(Protocol::SessionRulesChanged{ rules, options.friendlyFire }), true, 0);
			log(std::format("server: {} changed the rules as the session runs{}", a_by, fire ? options.friendlyFire ? ": friendly fire is on" : ": friendly fire is off" : ""));
		}
		if (begins) {
			storageBegins();
		}
		accessChanged();  // (who may use a container counts with the rule on alone)
		settleGifts();  // (those that lay in shared containers while the rule was off)
		if (before.npcLevel != rules.npcLevel || before.legendary != rules.legendary) {
			updateSessionLevel(0);  // for the enemies rolled from now on
		}
		if (const auto speed = TimeScaleBook::GroupSpeed(a_asked.groupVatsSpeed > 0.0f, a_asked.groupVatsSpeed); speed != groupVatsSpeed) {
			groupVatsSpeed = speed;
			broadcast(Protocol::Encode(timeScales.Table(groupVatsSpeed)), true, 0);
			log(std::format("server: {} set group VATS slow motion to {}", a_by, speed > 0.0f ? std::format("x{:.2f}", speed) : std::string{ "off" }));
		}
		if (const auto most = std::clamp<std::size_t>(a_asked.maxPlayers, 1, options.Seats()); most != options.maxPlayers) {
			options.maxPlayers = most;
			log(std::format("server: {} set the most players to {}", a_by, most));
		}
		if (options.sharedRadio != a_asked.sharedRadio) {
			// The Pip-Boys' books go on as they are, so turned on again it is all told; the stations' games say theirs again.
			if (options.sharedRadio) {
				std::vector<RadioBook::Word> words;
				for (const auto& [key, player] : players) {
					radio.Left(player.id, words);
				}
				tellRadio(words);
			}
			options.sharedRadio = a_asked.sharedRadio;
			for (const auto& [key, player] : players) {
				tellPipBoy(player, options.sharedRadio);
			}
			log(std::format("server: {} turned the shared radio {}", a_by, options.sharedRadio ? "on" : "off"));
		}
		if (options.saveSession != a_asked.saveSession) {
			options.saveSession = a_asked.saveSession;
			if (options.saveSession) {
				saveRequested = true;  // all the server holds, this tick: what changed while it was off too
			} else {
				(void)saveRetry.Succeeded();  // a save that kept failing is not tried again
			}
			log(std::format("server: {} turned keeping the session {}", a_by, options.saveSession ? "on: saved from now on" : "off: its file stays as last saved"));
		}
		return Protocol::HostResult::kDone;
	}

	Protocol::HostResult ServerRun::hostCommand(const Protocol::HostCommand& a_command, std::string_view a_by)
	{
		using Protocol::HostAction;
		switch (a_command.action) {
		case HostAction::kKick:
			return removePlayer(a_command.playerId, false, a_by);
		case HostAction::kBan:
			return removePlayer(a_command.playerId, true, a_by);
		case HostAction::kUnban:
			return unban(a_command.ban, a_by);
		case HostAction::kLock:
			return setLocked(true, a_by);
		case HostAction::kUnlock:
			return setLocked(false, a_by);
		case HostAction::kSetPassword:
			return setPassword(a_command.password, a_by);
		case HostAction::kAdmit:
			return decideJoin(a_command.playerId, true, a_by);
		case HostAction::kRefuse:
			return decideJoin(a_command.playerId, false, a_by);
		case HostAction::kSetRules:
			return setRules(a_command.rules, a_by);
		}
		return Protocol::HostResult::kNone;
	}

	// A host command or request from someone other than the host: refused, and said in the log (at most once per
	// BUDGET_LOG_INTERVAL a player, with how many came since).
	void ServerRun::refuseNotHost(Player& a_player)
	{
		++a_player.hostRefused;
		if (const auto now = Clock::now(); a_player.hostRefusedLogged == Clock::time_point{} || now - a_player.hostRefusedLogged >= BUDGET_LOG_INTERVAL) {
			log(std::format("server: player {} is not the host: their host command{} refused", a_player.id,
				a_player.hostRefused > 1 ? std::format("s ({} since the last line) were", a_player.hostRefused) : std::string{ " was" }));
			a_player.hostRefusedLogged = now;
			a_player.hostRefused = 0;
		}
	}

	void ServerRun::handleHostCommand(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		if (!a_player.local) {
			refuseNotHost(a_player);
			return;
		}
		if (const auto command = Protocol::DecodeHostCommand(a_data)) {
			tellHost(hostCommand(*command, "the host"), command->action);
		}
	}

	// The dedicated server's console (Server::Console). The answers go to the log, so they name nobody.
	// The dev channel's rule change (Server::DevRule): the rule set for the session as it runs, and every game told.
	void ServerRun::devRule(std::string_view a_rule, bool a_on)
	{
		auto& rules = options.rules;
		bool  begins = false;
		if (a_rule == "perPlayerLoot") {
			rules.perPlayerLoot = a_on;
		} else if (a_rule == "sharedStorage") {
			begins = rules.sharedStorage != a_on && turnStorage(rules, a_on);
		} else if (a_rule == "storageGear") {
			if (!a_on || !options.storagePile) {
				log("server: dev: storageGear stays as it is (it is only ever turned on, and with the one pile)");
				return;
			}
			options.storageGear = true;
			server.SetDevGearOn();  // names of weapons and armor are taken from here on
			settleGifts();
			log("server: dev: storageGear on until this server stops; each game turns its own half on");
			return;
		} else {
			log(std::format("server: dev: no rule '{}' to set (perPlayerLoot, sharedStorage, storageGear)", a_rule));
			return;
		}
		broadcast(Protocol::Encode(Protocol::SessionRulesChanged{ rules.Clamped(), options.friendlyFire }), true, 0);
		if (begins) {
			storageBegins();
		}
		accessChanged();
		settleGifts();
		log(std::format("server: dev: {} {} for the session as it runs; every game told", a_rule, a_on ? "on" : "off"));
	}

	// The allowed addresses changed (the host's menu, the console): every UDP listener takes them for its next connection.
	// Players already in stay. A list that would let in nobody but this machine is refused and the old one kept.
	bool ServerRun::setAllowed(const std::string& a_text, std::string_view a_who)
	{
		const auto allow = AddressAllowList::Parse(a_text);
		if (!allow.Usable()) {
			log(std::format("server: {} gave allowed addresses none of which can be read; the list stays as it was", a_who));
			return false;
		}
		options.allowedAddresses = a_text;
		for (auto& transport : transports) {
			if (const auto enet = dynamic_cast<EnetServerTransport*>(transport.get())) {
				enet->SetAllowList(allow, log);
			}
		}
		if (allow.AllowsAll()) {
			log(std::format("server: {} turned the allowed addresses off: every address can join", a_who));
		} else {
			log(std::format("server: {} set the allowed addresses: {} (and this machine)", a_who, allow.Ranges().size()));
		}
		return true;
	}

	void ServerRun::console(std::string_view a_line)
	{
		std::vector<std::string_view> words;
		for (std::string_view rest = a_line; !rest.empty();) {
			const auto start = rest.find_first_not_of(" \t\r\n");
			if (start == std::string_view::npos) {
				break;
			}
			rest.remove_prefix(start);
			const auto end = rest.find_first_of(" \t\r\n");
			words.push_back(rest.substr(0, end));
			rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end);
		}
		if (words.empty()) {
			return;
		}
		const auto command = words[0];
		const auto number = [&](std::uint32_t& a_out) {
			return words.size() == 2 && std::from_chars(words[1].data(), words[1].data() + words[1].size(), a_out).ec == std::errc{};
		};
		const auto said = [&](Protocol::HostResult a_result, std::string_view a_what) {
			switch (a_result) {
			case Protocol::HostResult::kNoSuchPlayer:
				log(std::format("server: console: no player {} in the session (players lists them)", a_what));
				break;
			case Protocol::HostResult::kNotTheHost:
				log("server: console: that is the host's own game");
				break;
			case Protocol::HostResult::kNoSuchBan:
				log(std::format("server: console: no ban {} (bans lists them)", a_what));
				break;
			default:
				break;
			}
		};
		std::uint32_t id = 0;
		if (command == "help") {
			log("server: console: players | kick <n> | ban <n> | bans | unban <n | ~alias | all> | password <text> (- removes it) | lock | unlock | "
				"allowed | allow <address | range | all> | disallow <n | address | range> | clock <n | auto>");
		} else if (command == "clock" && words.size() == 2 && words[1] == "auto") {
			clockKeeper.reset();
			log("server: console: the session's clock is the host's game's, else the lowest player number's");
		} else if (command == "clock" && number(id)) {
			clockKeeper = id;
			log(std::format("server: console: player {}'s game keeps the session's clock while they are here (unless the host's game is)", id));
		} else if (command == "players") {
			log(std::format("server: console: {} in the session{}{}", welcomedCount(), locked ? ", locked" : "", password.empty() ? ", no password" : ", password set"));
			const auto now = Clock::now();
			for (const auto& [key, player] : players) {
				if (player.welcomed && !player.kicked) {
					log(std::format("server: console: player {}{}: {}, here {} min", player.id, player.local ? " (the host)" : "", describe(key),
						std::chrono::duration_cast<std::chrono::minutes>(now - player.connectedAt).count()));
				}
			}
		} else if ((command == "kick" || command == "ban") && number(id)) {
			const auto result = removePlayer(id, command == "ban", "the console");
			said(result, words[1]);
			tellHost(Protocol::HostResult::kNone, command == "ban" ? Protocol::HostAction::kBan : Protocol::HostAction::kKick);
		} else if (command == "bans" || (command == "unban" && words.size() == 1)) {
			log(std::format("server: console: {} banned{}", bans.Size(), bans.Size() ? " (unban <n> lifts one)" : ""));
			for (std::size_t i = 0; i < bans.Entries().size(); ++i) {
				const auto& entry = bans.Entries()[i];
				const std::chrono::year_month_day day{ std::chrono::floor<std::chrono::days>(std::chrono::sys_seconds{ std::chrono::seconds{ entry.bannedAt } }) };
				log(std::format("server: console: ban {}: {}, banned {:04}-{:02}-{:02}", i + 1, entry.Alias(), static_cast<int>(day.year()), static_cast<unsigned>(day.month()),
					static_cast<unsigned>(day.day())));
			}
		} else if (command == "unban" && words.size() == 2) {
			std::uint64_t target = 0;
			if (words[1] == "all") {
				target = 0;
			} else if (const auto entry = bans.FindAlias(words[1])) {
				target = entry->Id();
			} else if (std::uint32_t index = 0; std::from_chars(words[1].data(), words[1].data() + words[1].size(), index).ec == std::errc{} && index >= 1 && index <= bans.Size()) {
				target = bans.Entries()[index - 1].Id();
			} else {
				said(Protocol::HostResult::kNoSuchBan, words[1]);
				return;
			}
			unban(target, "the console");
			tellHost(Protocol::HostResult::kNone, Protocol::HostAction::kUnban);
		} else if (command == "password") {
			if (words.size() == 1) {
				log(password.empty() ? "server: console: no password (password <text> sets one)" : "server: console: a password is set (password - removes it)");
				return;
			}
			// The rest of the line, as typed (spaces and all).
			auto text = a_line.substr(a_line.find("password") + 8);
			text.remove_prefix((std::min)(text.size(), text.find_first_not_of(" \t")));
			while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n')) {
				text.remove_suffix(1);
			}
			setPassword(text == "-" ? std::string_view{} : text, "the console");
			tellHost(Protocol::HostResult::kNone, Protocol::HostAction::kSetPassword);
		} else if ((command == "lock" || command == "unlock") && words.size() == 1) {
			setLocked(command == "lock", "the console");
			tellHost(Protocol::HostResult::kNone, command == "lock" ? Protocol::HostAction::kLock : Protocol::HostAction::kUnlock);
		} else if (command == "allowed" && words.size() == 1) {
			// Masked, as every address in this output is: an entry is named by its number for disallow.
			const auto allow = AddressAllowList::Parse(options.allowedAddresses);
			if (allow.AllowsAll()) {
				log("server: console: every address can join (allow <address or range> starts a list)");
				return;
			}
			log(std::format("server: console: {} allowed, and this machine (disallow <n> takes one off)", allow.Ranges().size()));
			for (std::size_t i = 0; i < allow.Ranges().size(); ++i) {
				log(std::format("server: console: allowed {}: {}", i + 1, AddressAllowList::Masked(allow.Ranges()[i])));
			}
		} else if ((command == "allow" || command == "disallow") && words.size() == 2) {
			auto allow = AddressAllowList::Parse(options.allowedAddresses);
			if (command == "allow" && words[1] == "all") {
				setAllowed({}, "the console");
				return;
			}
			std::optional<AddressAllowList::Range> range;
			std::uint32_t index = 0;
			const auto [indexEnd, indexError] = std::from_chars(words[1].data(), words[1].data() + words[1].size(), index);
			if (command == "disallow" && indexError == std::errc{} && indexEnd == words[1].data() + words[1].size()) {
				if (index >= 1 && index <= allow.Ranges().size()) {
					range = allow.Ranges()[index - 1];
				} else {
					log("server: console: no such entry (allowed lists them)");
					return;
				}
			} else {
				std::string reason;
				range = AddressAllowList::ParseOne(words[1], reason);
				if (!range) {
					log("server: console: " + reason);
					return;
				}
			}
			if (command == "allow" ? !allow.Add(*range) : !allow.Remove(*range)) {
				log(command == "allow" ? "server: console: that is on the list already" : "server: console: that is not on the list (allowed lists it)");
				return;
			}
			if (command == "disallow" && allow.AllowsAll()) {
				log("server: console: that was the last one, so the list is off: every address can join again");
			}
			setAllowed(allow.ToText(), "the console");
		} else {
			log("server: console: unknown command (help lists them)");
		}
	}
}
