#pragma once

#include "BuiltStock.h"
#include "Protocol.h"
#include "RaidBook.h"
#include "SessionFile.h"
#include "WorkshopStore.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

// The shared session goes back with a save. Each save the host's game writes while it hosts keeps a copy of the session as it
// stands, under a random key the save's co-save record names. A host who later loads an earlier save of that character and
// hosts is asked whether to carry on or to go back to the session as it was at that save (docs/DESIGN.md, "Going back to an
// earlier save").
//
// Going back never cuts the numbered container changes: every friend's game and every save counts them. The log stays whole
// and what the HOST moved since the copy is undone at its end, by the host, so friends' games undo it and the host's own game
// (whose loaded save never had those moves) skips it as its own. What friends moved stays in the log, and the host's game
// takes it from its save on, as after any load. So nothing friends put away is lost and nothing they took comes back.
//
// Kept free of the game: src/net/Session.cpp asks and Server.cpp writes the copies (tests/SessionBackTests.cpp).
namespace SessionBack
{
	using Snapshot = SessionFile::Snapshot;
	using Items = std::map<std::uint32_t, std::int64_t>;

	inline constexpr std::uint32_t MAGIC = 0x42504D46;  // "FMPB"
	inline constexpr std::uint16_t VERSION = 1;
	inline constexpr std::uint16_t VERSION_BACK = 2;  // a copy gone back to: Info::own follows the save's name
	inline constexpr std::string_view EXTENSION = ".sessioncopy";
	inline constexpr std::size_t   MAX_SAVE_NAME = 512;
	inline constexpr std::size_t   MAX_COPIES = 100;
	inline constexpr std::uint64_t MAX_BYTES = 256ull << 20;
	inline constexpr std::size_t   MAX_RETURNS = 512;       // stacks given back to friends at once
	inline constexpr std::size_t   MAX_CHANGES = 60000;     // Server::Options::maxWorldEntries
	inline constexpr std::uint64_t NO_CHARACTER = ~0ull;    // the giver's world of what is given back: no world's, so no record takes it back
	inline constexpr std::uint64_t ALL_CHANGES = ~0ull;     // Info::own of a copy never gone back to

	// ---- the copies' files -------------------------------------------------------------------------------------------

	struct Info
	{
		std::uint64_t character = 0;
		std::uint64_t key = 0;
		std::uint64_t made = 0;  // nanoseconds, and always past every other copy's (NextMade)
		std::string   save;      // the save's file name without its extension
		// How many of the copy's container changes the save itself has. All of them, until the session goes back to the copy: from
		// then on the copy is the session as it was right after (GoBack), whose later changes the save's world hasn't had.
		std::uint64_t own = ALL_CHANGES;
	};

	struct Copy
	{
		Info     info;
		Snapshot session;
	};

	struct Found
	{
		std::filesystem::path path;
		Info                  info;
		std::uint64_t         bytes = 0;
	};

	[[nodiscard]] inline std::string FileName(std::uint64_t a_character, std::uint64_t a_key, bool a_dev)
	{
		return std::format("F4Multiplayer.{}{:016X}.{:016X}{}", a_dev ? "dev." : "", a_character, a_key, EXTENSION);
	}

	// Whether a file's name is one FileName makes, for this channel: the only files ever removed.
	[[nodiscard]] inline bool IsOurs(std::string_view a_name, bool a_dev)
	{
		const std::string_view prefix = a_dev ? "F4Multiplayer.dev." : "F4Multiplayer.";
		if (a_name.size() != prefix.size() + 33 + EXTENSION.size() || !a_name.starts_with(prefix) || !a_name.ends_with(EXTENSION)) {
			return false;
		}
		const auto ids = a_name.substr(prefix.size(), 33);
		return ids[16] == '.' && ids.find_first_not_of("0123456789ABCDEF.") == std::string_view::npos && std::ranges::count(ids, '.') == 1;
	}

	namespace detail
	{
		// Magic, version, character, key, made, the session's length, the checksum of the rest, the save's name's length.
		inline constexpr std::size_t HEADER = 4 + 2 + 8 * 5 + 2;

		inline std::uint64_t Sum(std::uint64_t a_sum, std::span<const std::uint8_t> a_bytes)
		{
			for (const auto byte : a_bytes) {
				a_sum = (a_sum ^ byte) * 0x100000001B3ull;
			}
			return a_sum;
		}

		template <class T>
		void Put(std::vector<std::uint8_t>& a_out, T a_value)
		{
			const auto at = a_out.size();
			a_out.resize(at + sizeof(T));
			std::memcpy(a_out.data() + at, &a_value, sizeof(T));
		}

		template <class T>
		T Get(std::span<const std::uint8_t> a_bytes, std::size_t& a_at)
		{
			T value{};
			std::memcpy(&value, a_bytes.data() + a_at, sizeof(T));
			a_at += sizeof(T);
			return value;
		}

		struct Head
		{
			Info          info;
			std::uint64_t length = 0;
			std::uint64_t sum = 0;
			std::size_t   size = 0;  // the header with the name
		};

		inline std::uint64_t SumOf(const Info& a_info, std::span<const std::uint8_t> a_session)
		{
			std::vector<std::uint8_t> ids;
			Put(ids, a_info.character);
			Put(ids, a_info.key);
			Put(ids, a_info.made);
			ids.insert(ids.end(), a_info.save.begin(), a_info.save.end());
			if (a_info.own != ALL_CHANGES) {
				Put(ids, a_info.own);
			}
			return Sum(Sum(0xCBF29CE484222325ull, ids), a_session);
		}

		inline std::optional<Head> ReadHead(std::span<const std::uint8_t> a_bytes)
		{
			std::size_t at = 0;
			if (a_bytes.size() < HEADER || Get<std::uint32_t>(a_bytes, at) != MAGIC) {
				return std::nullopt;
			}
			const auto version = Get<std::uint16_t>(a_bytes, at);
			if (version != VERSION && version != VERSION_BACK) {
				return std::nullopt;
			}
			Head head;
			head.info.character = Get<std::uint64_t>(a_bytes, at);
			head.info.key = Get<std::uint64_t>(a_bytes, at);
			head.info.made = Get<std::uint64_t>(a_bytes, at);
			head.length = Get<std::uint64_t>(a_bytes, at);
			head.sum = Get<std::uint64_t>(a_bytes, at);
			const std::size_t name = Get<std::uint16_t>(a_bytes, at);
			if (name > MAX_SAVE_NAME || a_bytes.size() - at < name) {
				return std::nullopt;
			}
			head.info.save.assign(reinterpret_cast<const char*>(a_bytes.data()) + at, name);
			at += name;
			if (version == VERSION_BACK) {
				if (a_bytes.size() - at < sizeof(std::uint64_t)) {
					return std::nullopt;
				}
				head.info.own = Get<std::uint64_t>(a_bytes, at);
			}
			head.size = at;
			return head;
		}

		inline std::vector<std::uint8_t> ReadBytes(const std::filesystem::path& a_path, std::size_t a_most)
		{
			std::error_code error;
			const auto      size = std::filesystem::is_regular_file(a_path, error) ? std::filesystem::file_size(a_path, error) : 0;
			std::ifstream   in{ a_path, std::ios::binary };
			if (error || !in || size == 0) {
				return {};
			}
			std::vector<std::uint8_t> bytes(static_cast<std::size_t>((std::min<std::uint64_t>)(size, a_most)));
			in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
			bytes.resize(static_cast<std::size_t>((std::max)(in.gcount(), std::streamsize{ 0 })));
			return bytes;
		}
	}

	// A temporary file first, then renamed. A write that fails or comes out short (a full disk) leaves nothing. The bytes written, 0 if not.
	inline std::size_t Write(const std::filesystem::path& a_folder, bool a_dev, Info a_info, const Snapshot& a_session)
	{
		if (a_info.save.size() > MAX_SAVE_NAME) {
			a_info.save.resize(MAX_SAVE_NAME);
		}
		const auto                session = SessionFile::Encode(a_session);
		std::vector<std::uint8_t> bytes;
		bytes.reserve(detail::HEADER + a_info.save.size() + sizeof(a_info.own) + session.size());
		detail::Put(bytes, MAGIC);
		detail::Put(bytes, a_info.own == ALL_CHANGES ? VERSION : VERSION_BACK);
		detail::Put(bytes, a_info.character);
		detail::Put(bytes, a_info.key);
		detail::Put(bytes, a_info.made);
		detail::Put(bytes, static_cast<std::uint64_t>(session.size()));
		detail::Put(bytes, detail::SumOf(a_info, session));
		detail::Put(bytes, static_cast<std::uint16_t>(a_info.save.size()));
		bytes.insert(bytes.end(), a_info.save.begin(), a_info.save.end());
		if (a_info.own != ALL_CHANGES) {
			detail::Put(bytes, a_info.own);
		}
		bytes.insert(bytes.end(), session.begin(), session.end());

		const auto                  path = a_folder / FileName(a_info.character, a_info.key, a_dev);
		const std::filesystem::path temp = path.string() + ".tmp";
		std::error_code             error;
		{
			std::ofstream out{ temp, std::ios::binary | std::ios::trunc };
			if (!out) {
				return 0;
			}
			out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
			out.close();
			if (out.fail()) {
				std::filesystem::remove(temp, error);
				return 0;
			}
		}
		if (const auto size = std::filesystem::file_size(temp, error); error || size != bytes.size()) {
			std::filesystem::remove(temp, error);
			return 0;
		}
		std::filesystem::rename(temp, path, error);
		if (error) {
			std::error_code ignored;
			std::filesystem::remove(temp, ignored);
			return 0;
		}
		return bytes.size();
	}

	// None for one that is missing, damaged, cut short, or not what its name says.
	[[nodiscard]] inline std::optional<Copy> Read(const std::filesystem::path& a_folder, std::uint64_t a_character, std::uint64_t a_key, bool a_dev)
	{
		const auto bytes = detail::ReadBytes(a_folder / FileName(a_character, a_key, a_dev), (std::numeric_limits<std::size_t>::max)());
		const auto head = detail::ReadHead(bytes);
		if (!head || head->info.character != a_character || head->info.key != a_key || bytes.size() - head->size != head->length) {
			return std::nullopt;
		}
		const auto session = std::span{ bytes }.subspan(head->size);
		if (detail::SumOf(head->info, session) != head->sum) {
			return std::nullopt;
		}
		auto snapshot = SessionFile::Decode(session);
		if (!snapshot) {
			return std::nullopt;
		}
		return Copy{ head->info, std::move(*snapshot) };
	}

	// This channel's copies, the oldest first, by their headers alone. One whose header can't be read is left out.
	[[nodiscard]] inline std::vector<Found> List(const std::filesystem::path& a_folder, bool a_dev)
	{
		std::vector<Found> out;
		std::error_code    error;
		for (std::filesystem::directory_iterator it{ a_folder, error }, end; !error && it != end; it.increment(error)) {
			const auto name = it->path().filename().string();
			if (!IsOurs(name, a_dev)) {
				continue;
			}
			const auto head = detail::ReadHead(detail::ReadBytes(it->path(), detail::HEADER + MAX_SAVE_NAME + sizeof(std::uint64_t)));
			std::error_code sizeError;
			const auto      size = std::filesystem::file_size(it->path(), sizeError);
			if (head && !sizeError && name == FileName(head->info.character, head->info.key, a_dev)) {
				out.push_back({ it->path(), head->info, size });
			}
		}
		std::ranges::sort(out, {}, [](const Found& a_found) { return a_found.info.made; });
		return out;
	}

	// The time to give a copy made at a_now: past every one there is, so two saves in one second (or a clock set back) keep their order.
	[[nodiscard]] inline std::uint64_t NextMade(const std::vector<Found>& a_copies, std::uint64_t a_now)
	{
		return a_copies.empty() ? a_now : (std::max)(a_now, a_copies.back().info.made + 1);
	}

	// Removes the copies whose save is gone or was written over, then the oldest past the caps. Each character's newest copy
	// stays for its save's absence. A saves folder that holds none of the known saves is not the right one (a mod manager's
	// profile, a moved folder): then no absence counts. a_saveExists: whether the folder holds the save of that name.
	inline std::size_t Prune(const std::filesystem::path& a_folder, bool a_dev, const std::function<bool(const std::string&)>& a_saveExists, std::size_t a_most = MAX_COPIES,
		std::uint64_t a_bytes = MAX_BYTES)
	{
		auto        copies = List(a_folder, a_dev);
		std::size_t removed = 0;
		std::map<std::uint64_t, std::uint64_t>                         newest;  // character -> made
		std::map<std::pair<std::uint64_t, std::string>, std::uint64_t> ofSave;
		std::vector<bool>                                              there(copies.size());
		bool                                                           rightFolder = false;
		for (std::size_t i = 0; i < copies.size(); ++i) {
			const auto& info = copies[i].info;
			newest[info.character] = info.made;  // (oldest first)
			ofSave[{ info.character, info.save }] = info.made;
			there[i] = !info.save.empty() && a_saveExists(info.save);
			rightFolder = rightFolder || there[i];
		}
		const auto remove = [&](const Found& a_copy) {
			std::error_code error;
			const bool      gone = std::filesystem::remove(a_copy.path, error);
			removed += gone ? 1 : 0;
			return gone;
		};
		std::vector<Found> left;
		std::uint64_t      total = 0;
		for (std::size_t i = 0; i < copies.size(); ++i) {
			const auto& info = copies[i].info;
			const bool  writtenOver = ofSave[{ info.character, info.save }] != info.made;
			const bool  saveGone = rightFolder && !there[i] && newest[info.character] != info.made;
			if ((writtenOver || saveGone) && remove(copies[i])) {
				continue;
			}
			total += copies[i].bytes;
			left.push_back(copies[i]);
		}
		// (The newest of all is never removed: it is the save just made.)
		for (std::size_t i = 0; i + 1 < left.size() && (left.size() - i > a_most || total > a_bytes); ++i) {
			if (remove(left[i])) {
				total -= left[i].bytes;
			}
		}
		return removed;
	}

	// ---- going back --------------------------------------------------------------------------------------------------

	struct Merged
	{
		Snapshot                                         session;
		std::set<std::pair<std::uint32_t, std::uint32_t>> undone;  // (quest, stage) the session had and has no more
		std::size_t                                      reversed = 0;   // container changes undone
		std::size_t                                      returned = 0;   // stacks given back to friends
		std::size_t                                      piecesGone = 0; // the host's settlement pieces built since
		std::size_t                                      relocked = 0;   // locks opened since that friends' games lock again
		bool                                             beyond = false; // something undone that a friend's running game can't take back
	};

	namespace detail
	{
		using Key = WorkshopStore::Key;

		template <class T>
		bool IsPrefix(const std::vector<T>& a_short, const std::vector<T>& a_long)
		{
			return a_short.size() <= a_long.size() && std::equal(a_short.begin(), a_short.end(), a_long.begin());
		}

		// What was moved at one built piece since the copy, in the stretches between its emptyings: player -> item -> count.
		using Stretch = std::map<std::uint32_t, Items>;

		inline bool Piece(const Protocol::WorkshopItem& a_item)
		{
			return a_item.op == Protocol::WorkshopOp::kPlaced && !Protocol::IsShareableRef(a_item.refId);
		}
	}

	// The session as it is after going back: a_copy's world with a_current's people, gifts and friends' own things. None with
	// a_why when it can't be done safely; the session then carries on. a_nonce: a random number that isn't 0. a_own: Info::own.
	[[nodiscard]] inline std::optional<Merged> Merge(const Snapshot& a_copy, const Snapshot& a_current, std::uint64_t a_hostIdentity, const std::function<std::uint64_t()>& a_nonce,
		std::string& a_why, std::size_t a_mostChanges = MAX_CHANGES, std::uint64_t a_own = ALL_CHANGES)
	{
		using detail::Key;
		const auto refuse = [&](std::string_view a_text) {
			a_why = a_text;
			return std::nullopt;
		};
		if (a_copy.sessionId != a_current.sessionId || a_current.sessionId == 0) {
			return refuse("the copy is of another session");
		}
		if (!detail::IsPrefix(a_copy.plugins, a_current.plugins) || (a_copy.plugins.empty() && (!a_current.plugins.empty() || a_copy.contentHash != a_current.contentHash))) {
			return refuse("the copy's plugins are not the session's");
		}
		if (!detail::IsPrefix(a_copy.containerChanges, a_current.containerChanges)) {
			return refuse("the session's container changes don't begin with the copy's");
		}
		const auto me = std::ranges::find(a_current.identities, a_hostIdentity, &std::pair<std::uint64_t, std::uint32_t>::first);
		if (a_hostIdentity == 0 || me == a_current.identities.end()) {
			return refuse("the session doesn't know the host");
		}
		const auto host = me->second;
		const auto isHosts = [&](std::uint32_t a_builder) { return WorkshopStore::PlayerOf(a_builder) == host; };

		Merged merged;
		auto&  out = merged.session;
		out = a_current;  // identities, accounts, chosen builders, gifts, storage's book and what waits for the host stay

		// The world is the copy's.
		out.deadActors = a_copy.deadActors;
		out.healable = a_copy.healable;
		out.hostDeaths = a_copy.hostDeaths;
		out.raidDead = RaidBook::WentBack(a_copy.raidDead, a_current.raidDead, host);
		out.refStates = a_copy.refStates;
		// A lock the copy doesn't know was first touched since. Where the session knows it was locked then (or went back to it
		// before), friends' games are told to lock it again; the host's own never is, its save has it as it was (Server's
		// sendWorldState). Of any other nothing is known, and nothing said.
		{
			std::set<std::uint32_t> known;
			for (const auto& state : a_copy.refStates) {
				known.insert(state.refId);
			}
			for (const auto& state : a_current.refStates) {
				if (state.mark != Protocol::RefState::kPlain && !known.contains(state.refId)) {
					out.refStates.push_back({ .refId = state.refId, .locked = Protocol::RefState::kYes, .mark = Protocol::RefState::kWentBack });
					merged.relocked += state.mark == Protocol::RefState::kWasLocked;
				}
			}
		}
		out.questStages = a_copy.questStages;
		out.questAliasDeaths = a_copy.questAliasDeaths;
		out.hostQuestAliasDeaths = a_copy.hostQuestAliasDeaths;
		out.storyPicks = a_copy.storyPicks;
		out.storyPrints = a_copy.storyPrints;
		out.storyAside = a_copy.storyAside;
		out.worldTime = a_copy.worldTime;
		out.markers = a_copy.markers;
		out.destructions = a_copy.destructions;
		out.objectPlaces = a_copy.objectPlaces;
		out.npcIdentities = a_copy.npcIdentities;
		out.npcLevel = a_copy.npcLevel;
		out.legendaryMult = a_copy.legendaryMult;
		out.rollLives = a_copy.rollLives;

		std::set<std::pair<std::uint32_t, std::uint32_t>> stages;
		for (const auto& stage : a_copy.questStages) {
			stages.emplace(stage.quest, static_cast<std::uint32_t>(stage.stage));
		}
		for (const auto& stage : a_current.questStages) {
			if (!stages.contains({ stage.quest, static_cast<std::uint32_t>(stage.stage) })) {
				merged.undone.emplace(stage.quest, static_cast<std::uint32_t>(stage.stage));
			}
		}

		// What a friend picked up or carried off since stays gone: they have it.
		{
			const auto pickerOf = [](const Snapshot& a_from, std::size_t a_i) { return a_i < a_from.pickers.size() ? a_from.pickers[a_i] : 0; };
			std::set<std::uint32_t> have(a_copy.pickedUp.begin(), a_copy.pickedUp.end());
			out.pickedUp = a_copy.pickedUp;
			out.pickers.clear();
			for (std::size_t i = 0; i < a_copy.pickedUp.size(); ++i) {
				out.pickers.push_back(pickerOf(a_copy, i));
			}
			for (std::size_t i = 0; i < a_current.pickedUp.size(); ++i) {
				if (pickerOf(a_current, i) != host && have.insert(a_current.pickedUp[i]).second) {
					out.pickedUp.push_back(a_current.pickedUp[i]);
					out.pickers.push_back(pickerOf(a_current, i));
				}
			}
			out.traps = a_copy.traps;
			for (const auto& trap : a_current.traps) {
				if (trap.state != Protocol::TrapState::kTaken || trap.playerId == host) {
					continue;
				}
				if (const auto it = std::ranges::find(out.traps, trap.refId, &Protocol::TrapState::refId); it == out.traps.end()) {
					out.traps.push_back(trap);
				} else {
					*it = trap;
				}
			}
		}

		// Settlements: the host's own pieces are its world's, so the copy's; a friend's stand in the friend's world, so as they
		// are now. A piece of the world has one mover: a friend's last word on it stands, else the copy's. At a settlement a
		// friend's game runs now (SettlementRunners.h) what the host had there from before has left the session, as its game was
		// told, and stays out: of the host's pieces there only those the session still has.
		std::set<Key> stoodThen;   // the host's pieces in the copy
		std::set<Key> friendsLost; // friends' pieces their own world went back from (a save loaded), not scrapped
		{
			std::set<std::uint32_t> friendsWord;
			std::set<Key>           still;  // the host's pieces the session has now
			const auto              takenOut = [&](const Protocol::WorkshopItem& a_item) {
				return std::ranges::binary_search(a_current.settlementRunners, a_item.workshop, {}, &Protocol::SettlementRunner::bench) && !still.contains({ a_item.playerId, a_item.refId });
			};
			for (const auto& item : a_current.workshopItems) {
				if (isHosts(item.playerId)) {
					still.insert({ item.playerId, item.refId });
				}
				if (Protocol::IsShareableRef(item.refId) && !isHosts(item.playerId)) {
					friendsWord.insert(item.refId);
				}
				if (item.op == Protocol::WorkshopOp::kLost && !isHosts(item.playerId)) {
					friendsLost.insert({ item.playerId, item.refId });
				}
			}
			out.workshopItems.clear();
			for (const auto& item : a_copy.workshopItems) {
				const bool world = Protocol::IsShareableRef(item.refId);
				if (world ? !friendsWord.contains(item.refId) : isHosts(item.playerId) && !takenOut(item)) {
					out.workshopItems.push_back(item);
				}
				if (detail::Piece(item) && isHosts(item.playerId)) {
					stoodThen.insert({ item.playerId, item.refId });
				}
			}
			for (const auto& item : a_current.workshopItems) {
				if (!isHosts(item.playerId)) {
					out.workshopItems.push_back(item);
				} else if (detail::Piece(item) && !stoodThen.contains({ item.playerId, item.refId })) {
					++merged.piecesGone;
				}
			}
			// A friend not yet told that the host's game built what they asked for keeps their own piece if that one is gone.
			std::erase_if(out.waitingOwed, [&](const Protocol::KeptOwed& a_owed) {
				return a_owed.piece.state == Protocol::WaitingPiece::State::kMade &&
				       std::ranges::none_of(stoodThen, [&](const Key& a_key) { return a_key.second == a_owed.piece.made; });
			});
		}

		// Containers (see the top of the file).
		auto&       log = out.containerChanges;
		const auto  then = a_copy.containerChanges.size();
		const auto  add = [&](std::uint32_t a_author, Protocol::ContainerChange a_change, std::int64_t a_count) {
			while (a_count != 0) {
				a_change.count = static_cast<std::int32_t>(std::clamp<std::int64_t>(a_count, -Protocol::MAX_ITEM_COUNT, Protocol::MAX_ITEM_COUNT));
				a_count -= a_change.count;
				log.push_back({ static_cast<std::uint32_t>(log.size()), a_author, a_change });
			}
		};
		std::map<std::uint32_t, Items> returns;  // player -> what they get back
		// What friends put in a piece that is gone, and nobody took out of it again but the host (whose own moves are undone).
		const auto giveBack = [&](const detail::Stretch& a_stretch) {
			Items pool;
			for (const auto& [player, items] : a_stretch) {
				if (player != host) {
					for (const auto& [item, count] : items) {
						pool[item] += count;
					}
				}
			}
			for (const auto& [player, items] : a_stretch) {
				if (player == host || player == 0) {
					continue;
				}
				for (const auto& [item, count] : items) {
					if (const auto back = (std::min)(count, pool[item]); back > 0) {
						returns[player][item] += back;
						pool[item] -= back;
					}
				}
			}
		};

		std::map<std::uint32_t, Protocol::StorageOwner> storage;
		for (const auto& owner : a_current.storageOwners) {
			storage[owner.container] = owner;
		}
		std::map<std::pair<std::uint32_t, std::uint32_t>, std::int64_t> plain;  // (container, item) -> the host's net
		std::map<Key, std::vector<detail::Stretch>>                    built;  // stretches between emptyings
		for (std::size_t i = then; i < a_current.containerChanges.size(); ++i) {
			const auto& [index, player, change] = a_current.containerChanges[i];
			if (Protocol::IsBuiltHolder(change)) {
				auto& stretches = built[{ change.builder, change.container }];
				if (stretches.empty()) {
					stretches.emplace_back();
				}
				if (change.item == Protocol::CONTAINER_EMPTIED) {
					stretches.emplace_back();
				} else {
					stretches.back()[player][change.item] += change.count;
				}
				continue;
			}
			if (player != host || change.item == Protocol::CONTAINER_EMPTIED) {
				continue;
			}
			// Storage the host's game keeps is its save's, and friends see it through the host's game: their own copies never
			// took the host's moves there while it was kept.
			if (const auto it = storage.find(change.container); it != storage.end() && (it->second.ownerId != 0 || i < it->second.since)) {
				continue;
			}
			plain[{ change.container, change.item }] += change.count;
		}
		for (const auto& [at, count] : plain) {
			add(host, { at.first, at.second, 0, 0 }, -count);
		}

		BuiltStock stockThen;
		stockThen.Rebuild(a_copy.containerChanges);
		std::set<Key> toldThen, toldNow;  // pieces whose contents the file holds beside the log (machines)
		for (const auto& contents : a_copy.builtContents) {
			stockThen.Restore(contents);
			toldThen.insert({ contents.builder, contents.refId });
		}
		BuiltStock stockNow;
		stockNow.Rebuild(a_current.containerChanges);
		for (const auto& contents : a_current.builtContents) {
			stockNow.Restore(contents);
			toldNow.insert({ contents.builder, contents.refId });
		}
		const auto held = [](const BuiltStock& a_stock, const Key& a_key) {
			Items items;
			for (const auto& packet : a_stock.Packets(a_key, a_key.first, 0)) {
				for (const auto& stack : packet.items) {
					items[stack.item] += stack.count;
				}
			}
			return items;
		};
		out.builtContents.clear();
		const auto tell = [&](const Key& a_key, const Items& a_items) {
			Protocol::BuiltContents contents{ a_key.first, a_key.second, static_cast<std::uint32_t>(log.size()), true, 0, {} };
			for (const auto& [item, count] : a_items) {
				if (count <= 0) {
					continue;
				}
				if (contents.items.size() == Protocol::MAX_BUILT_CONTENTS) {
					out.builtContents.push_back(std::exchange(contents, { a_key.first, a_key.second, contents.asOf, false, 0, {} }));
				}
				contents.items.push_back({ item, static_cast<std::int32_t>((std::min<std::int64_t>)(count, Protocol::MAX_ITEM_COUNT)) });
			}
			out.builtContents.push_back(std::move(contents));
		};
		const auto othersOf = [&](const detail::Stretch& a_stretch) {
			Items items;
			for (const auto& [player, moved] : a_stretch) {
				if (player != host) {
					for (const auto& [item, count] : moved) {
						items[item] += count;
					}
				}
			}
			return items;
		};

		// What friends moved in a piece after the save, in a copy gone back to before (Info::own): what the host's game hears of it there.
		const auto friendsSinceSave = [&](const Key& a_key) {
			Items items;
			for (auto i = (std::min<std::uint64_t>)(a_own, then); i < then; ++i) {
				const auto& [index, player, change] = a_copy.containerChanges[static_cast<std::size_t>(i)];
				if (!Protocol::IsBuiltHolder(change) || Key{ change.builder, change.container } != a_key) {
					continue;
				}
				if (change.item == Protocol::CONTAINER_EMPTIED) {
					items.clear();
				} else if (player != host) {
					items[change.item] += change.count;
				}
			}
			return items;
		};

		std::vector<std::pair<Key, Items>> contents;  // told once the log is whole
		// (A piece only machines moved things in since has no numbered change.)
		for (const auto& key : toldThen) {
			built.try_emplace(key);
		}
		for (const auto& key : toldNow) {
			built.try_emplace(key);
		}
		for (auto& [key, stretches] : built) {
			if (stretches.empty()) {
				stretches.emplace_back();
			}
			const bool emptied = stretches.size() > 1;
			const auto hostsIn = [&](const detail::Stretch& a_stretch) {
				const auto it = a_stretch.find(host);
				return it != a_stretch.end() ? it->second : Items{};
			};
			if (!isHosts(key.first)) {
				// A friend's piece. Where it was scrapped, its builder's game had what it held: what the host took out of it before is theirs too.
				const auto builder = WorkshopStore::PlayerOf(key.first);
				for (std::size_t i = 0; i + 1 < stretches.size() && !friendsLost.contains(key); ++i) {
					for (const auto& [item, count] : hostsIn(stretches[i])) {
						if (count < 0) {
							returns[builder][item] -= count;
						}
					}
				}
				const auto mine = hostsIn(stretches.back());
				for (const auto& [item, count] : mine) {
					add(host, { key.second, item, 0, key.first }, -count);
				}
				if (toldNow.contains(key)) {
					auto items = held(stockNow, key);
					for (const auto& [item, count] : mine) {
						items[item] -= count;
					}
					contents.emplace_back(key, std::move(items));
				}
				continue;
			}
			const bool stood = stoodThen.contains(key);
			if (stood && !emptied) {
				for (const auto& [item, count] : hostsIn(stretches[0])) {
					add(host, { key.second, item, 0, key.first }, -count);
				}
			} else {
				for (std::size_t i = stood ? 1 : 0; i < stretches.size(); ++i) {
					giveBack(stretches[i]);
				}
				// Every game's copy of the piece that goes starts again from its emptying (Server's builtGone). A piece emptied already
				// and not named since needs none.
				if (!stretches.back().empty() || !emptied || toldNow.contains(key)) {
					add(0, { key.second, Protocol::CONTAINER_EMPTIED, 0, key.first }, -1);
				}
				if (stood) {
					// It stands again as in the copy. The host's save has what it held, so that is told as the host's; what friends moved in
					// it before it went is before its emptying, where the host's game no longer takes it, so it is told anew.
					// In a copy gone back to before, what friends moved between the save and that going back is not in the save either.
					auto friends = friendsSinceSave(key);
					auto saves = held(stockThen, key);
					for (const auto& [item, count] : friends) {
						saves[item] -= count;
					}
					for (const auto& [item, count] : othersOf(stretches[0])) {
						friends[item] += count;
					}
					for (const auto& [item, count] : saves) {
						add(host, { key.second, item, 0, key.first }, count);
					}
					for (const auto& [item, count] : friends) {
						add(0, { key.second, item, 0, key.first }, count);
					}
				}
			}
			if (stood && (toldThen.contains(key) || (!emptied && toldNow.contains(key)))) {
				auto items = held(stockThen, key);
				for (const auto& [item, count] : othersOf(stretches[0])) {
					items[item] += count;
				}
				contents.emplace_back(key, std::move(items));
			}
		}
		if (log.size() > a_mostChanges) {
			return refuse("the session's container changes have no room for it");
		}
		for (const auto& [key, items] : contents) {
			tell(key, items);
		}
		merged.reversed = log.size() - a_current.containerChanges.size();

		// Given back as a trade waiting from the host (DropStore), of no world: the friend's game takes it as it joins.
		std::uint32_t nextDrop = 1;
		for (const auto& drop : out.drops) {
			nextDrop = (std::max)(nextDrop, drop.dropId + 1);
		}
		for (const auto& [player, items] : returns) {
			if (player == 0 || player == host) {
				continue;
			}
			for (const auto& [item, count] : items) {
				for (auto left = Protocol::IsShareableRef(item) ? count : 0; left > 0;) {
					Protocol::DroppedItem drop;
					drop.dropId = nextDrop++;
					drop.ownerId = host;
					drop.receiverId = player;
					drop.nonce = a_nonce();
					drop.base = item;
					drop.templateIndex = 0xFFFF;
					drop.count = static_cast<std::int32_t>((std::min<std::int64_t>)(left, Protocol::MAX_DROP_COUNT));
					drop.worldspace = 0x3C;  // a place is asked for (the Commonwealth); a trade lies nowhere
					drop.ownerCharacter = NO_CHARACTER;
					left -= drop.count;
					out.drops.push_back(std::move(drop));
					if (++merged.returned > MAX_RETURNS) {
						return refuse("too much would have to be given back to friends");
					}
				}
			}
		}

		// What a friend's running game keeps of what was undone: the server has no way to take a stage, a found place, a wreck, a
		// spent trap or something the host picked up back in it, so that game tells its player (Protocol::Welcome). Locks go back,
		// and so do the dead once the host's game runs them (a character of a story, which stays, is that game's to tell).
		{
			const auto undone = [](const auto& a_now, const auto& a_back, auto a_key) {
				using K = std::invoke_result_t<decltype(a_key), decltype(*a_now.begin())>;
				std::set<K> left;
				for (const auto& entry : a_back) {
					left.insert(a_key(entry));
				}
				return std::ranges::any_of(a_now, [&](const auto& a_entry) { return !left.contains(a_key(a_entry)); });
			};
			merged.beyond = !merged.undone.empty() ||
			                undone(a_current.markers, out.markers, [](const auto& a_marker) { return std::pair<std::uint32_t, std::uint8_t>{ a_marker }; }) ||
			                undone(a_current.destructions, out.destructions, [](const Protocol::Destruction& a_wreck) { return std::pair{ a_wreck.refId, a_wreck.destroyed }; }) ||
			                undone(a_current.traps, out.traps, [](const Protocol::TrapState& a_trap) { return std::pair{ a_trap.refId, a_trap.state }; }) ||
			                undone(a_current.pickedUp, out.pickedUp, [](std::uint32_t a_id) { return a_id; });
			++out.wentBack;
			if (merged.beyond) {
				out.wentBackBeyond = out.wentBack;
			}
		}
		return merged;
	}

	// Whether going back changes anything a player would see: not the time of day, where a can rolled, or who an NPC was rolled as.
	[[nodiscard]] inline bool Differs(const Snapshot& a_current, const Merged& a_merged)
	{
		const auto& back = a_merged.session;
		const auto  same = [](const auto& a_a, const auto& a_b, auto a_key) {
            using K = std::invoke_result_t<decltype(a_key), decltype(*a_a.begin())>;
            std::set<K> a, b;
            for (const auto& entry : a_a) {
                a.insert(a_key(entry));
            }
            for (const auto& entry : a_b) {
                b.insert(a_key(entry));
            }
            return a == b;
		};
		return a_merged.reversed != 0 || a_merged.returned != 0 || a_merged.piecesGone != 0 || !a_merged.undone.empty() ||
		       !same(a_current.questStages, back.questStages, [](const Protocol::QuestStage& a_stage) { return std::pair{ a_stage.quest, a_stage.stage }; }) ||
		       !same(a_current.deadActors, back.deadActors, [](std::uint32_t a_id) { return a_id; }) ||
		       !same(a_current.raidDead, back.raidDead, [](const Protocol::RaidDead& a_dead) { return std::pair{ a_dead.settler, a_dead.raiders }; }) ||
		       !same(a_current.pickedUp, back.pickedUp, [](std::uint32_t a_id) { return a_id; }) ||
		       !same(a_current.refStates, back.refStates, [](const Protocol::RefState& a_state) { return std::tuple{ a_state.refId, a_state.open, a_state.locked }; }) ||
		       !same(a_current.markers, back.markers, [](const auto& a_marker) { return std::pair<std::uint32_t, std::uint8_t>{ a_marker }; }) ||
		       !same(a_current.traps, back.traps, [](const Protocol::TrapState& a_trap) { return std::pair{ a_trap.refId, a_trap.state }; }) ||
		       !same(a_current.destructions, back.destructions, [](const Protocol::Destruction& a_wreck) { return a_wreck.refId; }) ||
		       !same(a_current.questAliasDeaths, back.questAliasDeaths, [](const Protocol::QuestAliasKey& a_key) { return std::pair{ a_key.quest, a_key.alias }; }) ||
		       !same(a_current.workshopItems, back.workshopItems, [](const Protocol::WorkshopItem& a_item) {
				   return std::tuple{ a_item.playerId, a_item.refId, a_item.op, std::to_array(a_item.position), std::to_array(a_item.rotation) };
			   });
	}

	// ---- as hosting starts -------------------------------------------------------------------------------------------

	struct Change
	{
		Info   info;  // as the copy is written once gone back to
		Merged merged;
	};

	// What going back from a_kept to the save's copy (a_key) would make of the session, if that changes something a player sees.
	// None with a_why, for the log, and never empty then.
	[[nodiscard]] inline std::optional<Change> Compare(const std::filesystem::path& a_folder, bool a_dev, std::uint64_t a_character, std::uint64_t a_key, const Snapshot& a_kept,
		std::uint64_t a_hostIdentity, const std::function<std::uint64_t()>& a_nonce, std::string& a_why)
	{
		auto copy = Read(a_folder, a_character, a_key, a_dev);
		if (!copy) {
			a_why = "the save's copy of the session is gone or can't be read";
			return std::nullopt;
		}
		auto merged = Merge(copy->session, a_kept, a_hostIdentity, a_nonce, a_why, MAX_CHANGES, copy->info.own);
		if (!merged) {
			return std::nullopt;
		}
		if (!Differs(a_kept, *merged)) {
			a_why = "nothing a player sees has changed since the save";
			return std::nullopt;
		}
		copy->info.own = (std::min<std::uint64_t>)(copy->info.own, copy->session.containerChanges.size());
		return Change{ std::move(copy->info), std::move(*merged) };
	}

	struct Offer
	{
		std::filesystem::path folder;
		std::filesystem::path session;  // the kept session's file
		bool                  dev = false;
		Info                  info;    // as the copy is written once gone back to
		Merged                merged;
	};

	// What the host is to be asked about, if anything: the loaded save has a copy (a_key) of this character's session, and going
	// back to it would change something a player sees. Whether it is the newest copy doesn't matter: a host who played on without
	// saving and loads their last save is behind the session too. a_why: why not, for the log, and never empty then.
	[[nodiscard]] inline std::optional<Offer> Look(const std::filesystem::path& a_folder, bool a_dev, std::uint64_t a_character, std::uint64_t a_key, const std::filesystem::path& a_session,
		std::uint64_t a_hostIdentity, const std::function<std::uint64_t()>& a_nonce, std::string& a_why)
	{
		a_why.clear();
		if (a_key == 0) {
			a_why = "the save has no copy of the session (made before hosting, or by an older version)";
			return std::nullopt;
		}
		std::error_code error;
		if (!std::filesystem::exists(a_session, error)) {
			a_why = "no session is kept for this character";
			return std::nullopt;
		}
		const auto kept = SessionFile::Load(a_session);
		if (!kept) {
			a_why = "the kept session can't be read";
			return std::nullopt;
		}
		auto change = Compare(a_folder, a_dev, a_character, a_key, *kept, a_hostIdentity, a_nonce, a_why);
		if (!change) {
			return std::nullopt;
		}
		return Offer{ a_folder, a_session, a_dev, std::move(change->info), std::move(change->merged) };
	}

	[[nodiscard]] inline std::filesystem::path Waiting(const std::filesystem::path& a_session) { return a_session.string() + ".back"; }

	// Ends a going back the game was stopped in the middle of. The kept session was set aside and the new one not in its place
	// yet: it goes there now. Before that nothing had changed, and what was written is dropped. False: the session's file is
	// missing while the one for its place can't be moved, so nothing may be hosted yet.
	[[nodiscard]] inline bool Finish(const std::filesystem::path& a_session)
	{
		std::error_code error;
		const auto      waiting = Waiting(a_session);
		if (!std::filesystem::exists(waiting, error)) {
			return true;
		}
		if (std::filesystem::exists(a_session, error)) {
			std::filesystem::remove(waiting, error);
			return true;
		}
		std::filesystem::rename(waiting, a_session, error);
		return !error;
	}

	// Whether a going back only waits for its last rename: the kept session is set aside, the new one not in its place yet.
	[[nodiscard]] inline bool Owed(const std::filesystem::path& a_session)
	{
		std::error_code error;
		return std::filesystem::exists(Waiting(a_session), error) && !std::filesystem::exists(a_session, error);
	}

	// Sets the kept session aside (never deleted) and puts the merged one in its place. False: the kept one stands as it was, or
	// (the rename alone failed) Finish still has to end it. The save's copy becomes the merged session and the newest copy: loading
	// that save again finds nothing changed, and going back to it later undoes and gives back only what came after this.
	inline bool GoBack(const Offer& a_offer, const std::function<void(const std::string&)>& a_log)
	{
		const auto      waiting = Waiting(a_offer.session);
		std::error_code error;
		std::filesystem::remove(waiting, error);
		if (!SessionFile::Save(waiting, a_offer.merged.session) || !SessionFile::Load(waiting)) {
			std::filesystem::remove(waiting, error);
			a_log("the session as it was at the save could not be written; the kept one carries on");
			return false;
		}
		if (!SessionFile::SetEarlierAside(a_offer.session, a_log)) {
			std::filesystem::remove(waiting, error);
			a_log("the kept session could not be set aside; it carries on");
			return false;
		}
		// Before the last rename, which Finish makes at the next start if it fails now. The copy as it was would give friends their
		// things a second time, so one that can't be written anew goes, and its save then carries on.
		auto info = a_offer.info;
		info.made = NextMade(List(a_offer.folder, a_offer.dev), info.made);
		if (Write(a_offer.folder, a_offer.dev, info, a_offer.merged.session) == 0) {
			std::filesystem::remove(a_offer.folder / FileName(info.character, info.key, a_offer.dev), error);
			a_log("the save's copy of the session could not be written anew; loading that save again carries on");
		}
		if (!Finish(a_offer.session)) {
			a_log("the kept session is set aside, but the one from the save could not take its place yet");
			return false;
		}
		a_log(std::format("the session is back at the save's copy {:016X} ({} dead, {} quest stages undone, {} of the host's container moves undone, {} stacks given back to friends, {} settlement pieces gone, {} locks locked again for friends)",
			a_offer.info.key, a_offer.merged.session.deadActors.size(), a_offer.merged.undone.size(), a_offer.merged.reversed, a_offer.merged.returned, a_offer.merged.piecesGone, a_offer.merged.relocked));
		return true;
	}

	// The copy for a save made after hosting stopped, in the world that was hosted: the kept session as it stands on disk, which
	// nothing moves on until this character is hosted again. a_saveSession: the session the save's world is in (another one once we
	// joined a friend). False: that save has no copy.
	inline bool KeepStopped(const std::filesystem::path& a_folder, bool a_dev, Info a_info, const std::filesystem::path& a_session, std::uint64_t a_saveSession, std::uint64_t a_now,
		const std::function<bool(const std::string&)>& a_saveExists)
	{
		const auto kept = SessionFile::Load(a_session);
		if (!kept || kept->sessionId == 0 || kept->sessionId != a_saveSession) {
			return false;
		}
		a_info.made = NextMade(List(a_folder, a_dev), a_now);
		if (Write(a_folder, a_dev, std::move(a_info), *kept) == 0) {
			return false;
		}
		Prune(a_folder, a_dev, a_saveExists);
		return true;
	}

	// ---- the loaded world's key (the co-save record 'BACK') ----------------------------------------------------------

	class World
	{
	public:
		static constexpr std::uint32_t LENGTH = 8;

		void Revert() { saved = 0; }
		void Loaded(std::span<const std::uint8_t> a_bytes)
		{
			saved = 0;
			if (a_bytes.size() == LENGTH) {
				std::memcpy(&saved, a_bytes.data(), LENGTH);
			}
		}
		// The load (or new game) is done. a_hosting: hosting goes on through it (a death reload), which never asks.
		void Started(bool a_hosting)
		{
			key = std::exchange(saved, 0);
			hosted = a_hosting;
		}
		// The key of the save being loaded, before Started; 0: none.
		[[nodiscard]] std::uint64_t SavedKey() const { return saved; }
		// Hosting runs in this world: it goes its own way from here.
		void Hosting() { hosted = true; }
		// The key of a save made now with a copy, or 0 for one without.
		void Saving(std::uint64_t a_copy) { next = a_copy; }
		// The key to look for as hosting starts; 0: nothing to ask.
		[[nodiscard]] std::uint64_t ToAsk() const { return hosted ? 0 : key; }
		// Whether this world was hosted, or loaded in the middle of hosting: its loaded save's copy says nothing of it any more.
		[[nodiscard]] bool Hosted() const { return hosted; }
		// The key the last load brought, whether or not it may be asked about; 0: none.
		[[nodiscard]] std::uint64_t LoadedKey() const { return key; }
		// The record of the save being written: its own copy's key, or the loaded save's while nothing was hosted since.
		[[nodiscard]] std::vector<std::uint8_t> Save()
		{
			const auto                value = hosted ? std::exchange(next, 0) : key;
			std::vector<std::uint8_t> out;
			if (value != 0) {
				detail::Put(out, value);
			}
			return out;
		}

	private:
		std::uint64_t saved = 0;
		std::uint64_t key = 0;
		std::uint64_t next = 0;
		bool          hosted = false;
	};

	// ---- a load in the middle of hosting -------------------------------------------------------------------------------

	// What the server's thread found for the save a_key was loaded from (Server::CheckBack), so the load waits for nothing.
	struct Behind
	{
		std::uint64_t key = 0;
		bool          differs = false;  // going back to that save would change something a player sees
		bool          quests = false;   // ... quest stages among it: a mission that went on, or failed, since the save
	};

	// The host is asked whether to carry on or to go back when quests would go back with the save, at every such load: a mission
	// failed since is why they loaded it. For anything else once for each hosted session, so reloading after a death doesn't nag.
	class LoadAsk
	{
	public:
		// Hosting started: a new hosted session.
		void Hosting()
		{
			told = false;
			asked = 0;
		}
		// A save with a_key was loaded in the middle of hosting. True: the server is to compare.
		[[nodiscard]] bool OnLoad(std::uint64_t a_key)
		{
			asked = a_key;
			return asked != 0;
		}
		// The server's answer. True: ask the player now. An answer about a load before the last one counts for nothing.
		[[nodiscard]] bool OnAnswer(const Behind& a_answer)
		{
			if (asked == 0 || a_answer.key != asked) {
				return false;
			}
			asked = 0;
			if (!a_answer.differs || (told && !a_answer.quests)) {
				return false;
			}
			told = true;
			return true;
		}

	private:
		bool          told = false;
		std::uint64_t asked = 0;  // the loaded save's key the server compares now
	};

	// The host said yes: the session's stages and dead are in the loaded world by then, so the same save is loaded once more, and as
	// that load ends hosting stops and starts again in the clean world, going back with it. Friends' games join again by themselves.
	class LoadAgain
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr auto LOADS_WITHIN = std::chrono::seconds{ 60 };

		void Ask(std::uint64_t a_character, std::uint64_t a_key, Clock::time_point a_now)
		{
			character = a_character;
			key = a_key;
			until = a_now + LOADS_WITHIN;
			agreed = 0;
		}
		// A message box is up. It can be the game's own, asking whether to load a save made without Creations (+BF9980): the
		// load waits for the player's answer there, so the time runs from when the box is gone.
		void OnBoxOpen(Clock::time_point a_now)
		{
			if (key != 0 && a_now <= until) {
				until = (std::max)(until, a_now + LOADS_WITHIN);
			}
		}
		// A load began: in time, whatever it is.
		void OnLoadBegins(Clock::time_point a_now)
		{
			if (key != 0 && a_now <= until) {
				until = Clock::time_point::max();
			}
		}
		enum class Loaded
		{
			kNotAsked,  // no load was waited for
			kSame,      // the save asked for: hosting is to stop now
			kOther,     // another world (an autosave took the save's slot, or the player loaded something else): it is over, and they are told
		};
		// A load ended with this world.
		[[nodiscard]] Loaded OnLoaded(bool a_newGame, std::uint64_t a_character, std::uint64_t a_key)
		{
			const auto wanted = std::exchange(key, 0);
			const bool same = wanted != 0 && !a_newGame && a_character == character && a_key == wanted;
			agreed = same ? a_key : 0;
			return same ? Loaded::kSame : wanted != 0 ? Loaded::kOther : Loaded::kNotAsked;
		}
		// The load never began. True once.
		[[nodiscard]] bool Late(Clock::time_point a_now)
		{
			if (key == 0 || a_now <= until) {
				return false;
			}
			key = 0;
			return true;
		}
		// Hosting starts and the save a_key was loaded from is behind the session: whether the player said yes to that one already.
		[[nodiscard]] bool TakeYes(std::uint64_t a_key) { return a_key != 0 && std::exchange(agreed, 0) == a_key; }
		[[nodiscard]] bool Waiting() const { return key != 0; }

	private:
		std::uint64_t     character = 0;
		std::uint64_t     key = 0;     // the copy's key of the save to load again; 0: none
		std::uint64_t     agreed = 0;  // loaded again: hosting goes back without a question
		Clock::time_point until{};
	};

	// ---- the question ------------------------------------------------------------------------------------------------

	// Hosting waits for the answer, for ANSWER_WITHIN at most: whatever the box does, it then starts and carries on.
	class Question
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr auto ANSWER_WITHIN = std::chrono::seconds{ 120 };
		static constexpr std::uint32_t CARRY_ON = 0;  // the box's first button, which Tab presses
		static constexpr std::uint32_t GO_BACK = 1;

		enum class Step
		{
			kNone,
			kShow,     // put the box up (once)
			kCarryOn,
			kGoBack,
			kTimeUp,   // carry on, unanswered
		};

		void Ask(Clock::time_point a_now)
		{
			++serial;
			asked = a_now;
			shown = false;
			answer.reset();
		}
		void Drop() { asked.reset(); }

		// A press of box a_serial. False: that question is over.
		bool Answer(std::uint32_t a_serial, std::uint32_t a_button)
		{
			if (!asked || a_serial != serial || answer) {
				return false;
			}
			answer = a_button;
			return true;
		}

		Step Next(Clock::time_point a_now, bool a_canShow)
		{
			if (!asked) {
				return Step::kNone;
			}
			if (answer) {
				asked.reset();
				return *answer == GO_BACK ? Step::kGoBack : Step::kCarryOn;
			}
			if (a_now - *asked >= ANSWER_WITHIN) {
				asked.reset();
				return Step::kTimeUp;
			}
			if (!shown && a_canShow) {
				shown = true;
				return Step::kShow;
			}
			return Step::kNone;
		}

		[[nodiscard]] bool          Open() const { return asked.has_value(); }
		[[nodiscard]] bool          Shown() const { return asked && shown; }
		[[nodiscard]] std::uint32_t Serial() const { return serial; }

	private:
		std::uint32_t                    serial = 0;
		std::optional<Clock::time_point> asked;
		std::optional<std::uint32_t>     answer;
		bool                             shown = false;
	};
}
