#include "server/ServerRun.h"

// Sending to one or all, each player's budgets, and finding a player.

namespace ServerParts
{
	void ServerRun::send(ConnectionKey a_key, const std::vector<std::uint8_t>& a_packet, bool a_reliable)
	{
		const auto transport = static_cast<std::size_t>(a_key >> 32);
		if (transport < transports.size()) {
			transports[transport]->Send(static_cast<PeerId>(a_key), a_packet, a_reliable);
		}
	}

	// A connection that counted as not yet in (JoinGuard::MayConnect) stops counting: welcomed, or gone.
	void ServerRun::settle(Player& a_player)
	{
		if (std::exchange(a_player.guardOpen, false)) {
			joinGuard.OnSettled(a_player.source);
		}
	}

	void ServerRun::disconnect(Player& a_player)
	{
		a_player.kicked = true;
		const auto transport = static_cast<std::size_t>(a_player.key >> 32);
		transports[transport]->Disconnect(static_cast<PeerId>(a_player.key));
	}

	std::string ServerRun::describe(ConnectionKey a_key)
	{
		return transports[static_cast<std::size_t>(a_key >> 32)]->Describe(static_cast<PeerId>(a_key));
	}

	// A player's connection stops using their budget (it is kept for when they come back).
	void ServerRun::unbindBudget(Player& a_player)
	{
		if (const auto it = budgets.find(a_player.budgetKey); a_player.budgetKey != BudgetKey{} && it != budgets.end()) {
			--it->second.connections;
			it->second.lastSeen = Clock::now();
		}
		a_player.budgetKey = {};
	}

	// The player's connection uses the budget kept under a_key from now on: a fresh one the first time.
	void ServerRun::bindBudget(Player& a_player, BudgetKey a_key)
	{
		if (a_player.budgetKey == a_key) {
			return;
		}
		unbindBudget(a_player);
		auto it = budgets.find(a_key);
		if (it == budgets.end()) {
			if (budgets.size() >= MAX_BUDGET_KEYS) {
				// The one unused longest goes. There is always one: far fewer connections are let in.
				auto oldest = budgets.end();
				for (auto entry = budgets.begin(); entry != budgets.end(); ++entry) {
					if (entry->second.connections == 0 && (oldest == budgets.end() || entry->second.lastSeen < oldest->second.lastSeen)) {
						oldest = entry;
					}
				}
				if (oldest != budgets.end()) {
					budgets.erase(oldest);
				}
			}
			it = budgets.emplace(a_key, Budget{}).first;
		}
		++it->second.connections;
		it->second.lastSeen = Clock::now();
		a_player.budgetKey = a_key;
	}

	// Looked up on every use. A connection's budget is never forgotten while it is connected, so this
	// only makes one if something went wrong.
	Budget& ServerRun::budgetOf(Player& a_player)
	{
		const auto [it, added] = budgets.try_emplace(a_player.budgetKey);
		if (added) {
			it->second.connections = 1;
		}
		return it->second;
	}

	// Sends to every welcomed player except a_except (0 = nobody excepted).
	void ServerRun::broadcast(const std::vector<std::uint8_t>& a_packet, bool a_reliable, ConnectionKey a_except)
	{
		std::exception_ptr failed;  // one it can't be sent to keeps it from nobody else
		for (const auto& [key, other] : players) {
			if (key != a_except && other.welcomed) {
				try {
					send(key, a_packet, a_reliable);
				} catch (...) {
					failed = std::current_exception();
				}
			}
		}
		if (failed) {
			std::rethrow_exception(failed);
		}
	}

	std::size_t ServerRun::welcomedCount()
	{
		std::size_t count = 0;
		for (const auto& [key, player] : players) {
			count += player.welcomed;
		}
		return count;
	}

	void ServerRun::reject(Player& a_player, std::string_view a_reason)
	{
		send(a_player.key, Protocol::Encode(Protocol::Reject{ std::string{ a_reason } }), true);
		disconnect(a_player);
	}

	// Counts an event against the player's budget. A flooding player loses the excess (logged once).
	bool ServerRun::allowEvent(Player& a_player)
	{
		if (!a_player.welcomed) {
			return false;
		}
		a_player.rate.Roll(Clock::now());
		if (++a_player.rate.events <= MAX_EVENTS_PER_SECOND) {
			return true;
		}
		if (!std::exchange(budgetOf(a_player).floodLogged, true)) {
			log(std::format("server: player {} sends too many events; dropping some", a_player.id));
		}
		return false;
	}

	// Spends one from a joiner's own rate budget (kept across rejoins: see Budget) and all joiners': false
	// when either is empty.
	bool ServerRun::spend(Player& a_player, TokenBucket RateBudget::*a_kind, Clock::time_point a_now)
	{
		return (budgetOf(a_player).rates.*a_kind).Take(a_now) && (joinersBudget.*a_kind).Take(a_now);
	}

	// Whether the player's budget has a world state for them now.
	bool ServerRun::worldStateReady(Player& a_player)
	{
		auto&      budget = budgetOf(a_player);
		const auto now = Clock::now();
		if (budget.worldStateRefill == Clock::time_point{}) {
			budget.worldStateRefill = now;
		}
		const auto elapsed = std::chrono::duration<double>(now - budget.worldStateRefill).count();
		const auto refill = std::chrono::duration<double>(options.worldStateRefill).count();
		budget.worldStateTokens = (std::min)(WORLD_STATE_BUCKET, budget.worldStateTokens + (refill > 0.0 ? elapsed / refill : WORLD_STATE_BUCKET));
		budget.worldStateRefill = now;
		return budget.worldStateTokens >= 1.0;
	}

	// Counts a world state the player gets (a hello, or kRequestWorldState after a load) against their budget.
	bool ServerRun::allowWorldState(Player& a_player)
	{
		if (!worldStateReady(a_player)) {
			return false;
		}
		budgetOf(a_player).worldStateTokens -= 1.0;
		return true;
	}

	// Whether a_player's game may add one more entry to a_table this run. Everyone but the host's own
	// game has a share of each table, kept in their budget, so one player (or a reconnect under a new
	// identity) can't fill a table for everyone. Logged once per player and table.
	bool ServerRun::withinShare(Player& a_player, Table a_table)
	{
		auto& budget = budgetOf(a_player);
		if (a_player.local) {
			return true;
		}
		const auto share = a_table == kContainers   ? options.maxContainerChangesPerPlayer :
		                   a_table == kWorkshop     ? options.maxWorkshopItemsPerPlayer :
		                   a_table == kObjectPlaces ? ObjectMovers::PlacesShare(options.maxObjectPlacesPerPlayer, maxObjectPlaces) :
		                                              options.maxWorldEntriesPerPlayer;
		if (budget.added[a_table] < share) {
			return true;
		}
		if (!std::exchange(budget.shareLogged[a_table], true)) {
			log(std::format("server: player {} has added {} {} entries this run, their share; no more of theirs are kept", a_player.id, budget.added[a_table], TABLE_NAMES[a_table]));
		}
		return false;
	}

	// The connection of the welcomed player a_id, or 0.
	ConnectionKey ServerRun::keyOfPlayer(std::uint32_t a_id)
	{
		for (const auto& [key, other] : players) {
			if (other.welcomed && !other.kicked && other.id == a_id) {
				return key;
			}
		}
		return 0;
	}

	// The player whose game brings a dead NPC back (handleClaims): the host's own game when it is here. On a dedicated
	// server, which has no host's game, the player here longest (the lowest id, as handleTime picks the clock), or no
	// camp cleared in an earlier session would ever fill again. With a host's identity set and its game away, no one.
	const Player* ServerRun::hostPlayer()
	{
		const Player* host = nullptr;
		for (const auto& [key, other] : players) {
			if (other.welcomed && other.local && (!host || other.id < host->id)) {
				host = &other;
			}
		}
		if (host || options.hostIdentity != 0) {
			return host;
		}
		for (const auto& [key, other] : players) {
			if (other.welcomed && (!host || other.id < host->id)) {
				host = &other;
			}
		}
		return host;
	}

	// Whether a spot is within a_range of where the player is, in the same interior cell or worldspace, or of where they
	// were before they last changed place, if that was within LEFT_GRACE (a report their game made as they went). A player
	// who hasn't said where they are yet is near nothing.
	bool ServerRun::nearLately(const Player& a_player, std::uint32_t a_cell, std::uint32_t a_worldspace, float a_x, float a_y, float a_z, float a_range)
	{
		const auto within = [&](const Protocol::PlayerState& a_state) {
			if (a_state.cell != a_cell || a_state.worldspace != a_worldspace) {
				return false;
			}
			const float dx = a_x - a_state.x, dy = a_y - a_state.y, dz = a_z - a_state.z;
			return dx * dx + dy * dy + dz * dz <= a_range * a_range;  // NaN fails
		};
		if (!a_player.hasState) {
			return false;
		}
		return within(a_player.state) || (a_player.leftAt != Clock::time_point{} && Clock::now() - a_player.leftAt <= LEFT_GRACE && within(a_player.leftState));
	}

	// The same for a spot their game names with no cell or worldspace (where an NPC fell there): its coordinates are those
	// of the space they are in, or were in as they left it, so it is measured from each.
	bool ServerRun::nearPointLately(const Player& a_player, float a_x, float a_y, float a_z, float a_range)
	{
		const auto& now = a_player.state;
		const auto& left = a_player.leftState;
		return nearLately(a_player, now.cell, now.worldspace, a_x, a_y, a_z, a_range) || nearLately(a_player, left.cell, left.worldspace, a_x, a_y, a_z, a_range);
	}

	// Whether a_player is, or lately was, within a_range of where a_other is, or lately was (either may have gone through a
	// door as the report was made). Nobody is near a player who hasn't said where they are. Two aboard one bird are beside each
	// other wherever their games fly it (Protocol::RideTogether).
	bool ServerRun::nearPlayerLately(const Player& a_player, const Player& a_other, float a_range)
	{
		if (!a_player.hasState || !a_other.hasState) {
			return false;
		}
		if (a_player.ride && a_other.ride && Protocol::RideTogether(*a_player.ride, *a_other.ride)) {
			return true;
		}
		const auto near = [&](const Protocol::PlayerState& a_at) { return nearLately(a_player, a_at.cell, a_at.worldspace, a_at.x, a_at.y, a_at.z, a_range); };
		return near(a_other.state) || (a_other.leftAt != Clock::time_point{} && Clock::now() - a_other.leftAt <= LEFT_GRACE && near(a_other.leftState));
	}

	// A report no honest game makes, refused: logged once a connection for each kind (a_kind), so a modified game's flood
	// is one line, and a game that sends one by mistake is still seen.
	void ServerRun::refusedOnce(Player& a_player, std::string_view a_kind, std::string_view a_what)
	{
		if (a_player.refusalsLogged.size() < 64 && a_player.refusalsLogged.emplace(a_kind).second) {
			log(std::format("server: refused player {}'s {}: {} (said once a connection)", a_player.id, a_kind, a_what));
		}
	}

	// A player's game's numbering of forms against the session's: what of the session's their game can name (the same as its own
	// edge says, FormTranslate.h). None while their list or the session's isn't known: nothing is held against them then. Made
	// once (it changes only as the session's table grows).
	const FormIds::Mapper* ServerRun::numberingOf(Player& a_player)
	{
		if (a_player.plugins.empty() || sessionTable.empty()) {
			return nullptr;
		}
		if (!a_player.numbering || a_player.numberingFor != sessionTableVersion) {
			a_player.numbering.emplace(a_player.plugins, sessionTable);
			a_player.numberingFor = sessionTableVersion;
		}
		return &*a_player.numbering;
	}

	Player* ServerRun::playerById(std::uint32_t a_id)
	{
		const auto key = keyOfPlayer(a_id);
		const auto it = key != 0 ? players.find(key) : players.end();
		return it != players.end() ? &it->second : nullptr;
	}

	std::string ServerRun::tlaNonce(std::uint64_t a_nonce)
	{
		return std::format("{:016X}", a_nonce);
	}

	std::string ServerRun::tlaDrop(std::uint32_t a_dropId)
	{
		return std::to_string(a_dropId);
	}

	// The shared workshop (SessionRules::sharedWorkshop): a friend's build or wire at one of the host's settlements, sent to the
	// host's own game alone, which performs it on its pieces and answers. Only the host's own game (local: the game this server
	// runs in) can own a settlement, so with none here (a dedicated server, the host's game not yet in) the friend is told so
	// at once, and their piece stays their own. Against the event budget, as any report; the answer is not (a reply to a
	// request the server itself sent on, bounded by the asker's budget).
	Player* ServerRun::localHost()
	{
		for (auto& [key, other] : players) {
			if (other.welcomed && other.local) {
				return &other;
			}
		}
		return nullptr;
	}

	// Whether a spot is within a_range of where the player last said they were, in the same interior cell or worldspace. A
	// player who hasn't said where they are yet is near nothing.
	bool ServerRun::nearPlayer(const Player& a_player, std::uint32_t a_cell, std::uint32_t a_worldspace, float a_x, float a_y, float a_z, float a_range)
	{
		if (!a_player.hasState || a_player.state.cell != a_cell || a_player.state.worldspace != a_worldspace) {
			return false;
		}
		const float dx = a_x - a_player.state.x;
		const float dy = a_y - a_player.state.y;
		const float dz = a_z - a_player.state.z;
		return dx * dx + dy * dy + dz * dz <= a_range * a_range;  // NaN fails
	}

	// --- Host controls: the host's own game (kHostCommand) or the dedicated server's console. a_by says which, in the
	// log ("the host", "the console"). Every line names players by number and bans by alias, never by name.

	std::uint64_t ServerRun::nowUnix()
	{
		return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
	}
}
