#pragma once

#include "game/QuestFilter.h"
#include "game/RemoteEdits.h"
#include "game/SpawnBook.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// Random encounters shared calm: the game that rolled one owns it, its actors are shared as spawns from the moment they
// stand (a man held at gunpoint and called a synth, travellers, a trader), the others mirror them, and a game that rolls
// its own encounter where a friend's already runs stops its own.
//
// An encounter is a quest of the misc type, started by a story manager event, whose editor id starts RE (RESceneLC01,
// RETravelKMK01, REObjectKMK02, RECampLC01, REChokepointSC01, REAssaultSC06, RECheckpoint02_SynthAttackers; the add-ons'
// after their prefix: DLC03RESceneKMK01, DLC04RETravelCT01, DLC01RESceneKMK02). Every actor of one is made at runtime by
// an alias of the quest as it starts (Fallout4.esm: 780 created NPC bases over 236 such quests), so each game's run makes
// its own, under ids that are that game's own (0xFF......): the usual spawn. Spawns shared one only once it was in combat
// or hostile to its player, so a calm scene stood in one game alone (a Nexus report on 0.13.2: the accusation of
// RESceneLC01, "Art and Art", whose accusor only aims). Now one of our runtime NPCs that an alias of a running encounter
// quest created is ours to share calm or not; the server tells it apart from a shared quest's paired creature
// (QuestActors.h) by the spawn's kind (Protocol::SpawnKind::kEncounter): an encounter quest is repeatable and every
// game's run is its own, so two games running RETravelKMK01 at two ends of the map both share theirs, and no twin
// refusal applies. A receiver takes a friend's word for the kind only when the quest named is an encounter in its own
// game's files. An encounter's run ends when its quest stops (REScript's own stop, once its player is far); an actor of
// it still standing then (a radstag, the surviving Art) is shared on, plain (reported again under its id, which the
// server passes on): no encounter runs at its spot any more.
//
// Each game rolls encounters for its own player: the trigger references (RETriggerScene, RETriggerTravel, ...) send a
// story event on the player's entering them (RETriggerScript), and the story manager picks one quest for it. Two players
// crossing one trigger together usually roll two different encounters at the same markers, sometimes the same one. A
// trigger rolls only its own kind of encounter (KindOf), so two runs of different kinds came from two triggers, and in
// one game both would run: only a friend's encounter of our run's kind collides. So where a friend's encounter of its
// kind already runs, ours is stopped (through the quest's own stop, which REScript itself calls on
// REParent's cleanup) and its actors removed (the quest's stop leaves some standing: a travelling group's dogs, a
// corpse), and our copies of theirs are placed: one encounter per spot. A spot is where an encounter's actors first
// stood, its markers, and a friend's encounter also holds where its actors stand now: a travelling merchant two cells
// on still holds the trigger he was rolled at, and the road he is on. Who was first is the server's order: every spawn
// message that arrives (a friend's kSpawned, our own grant in kActorOwners) is numbered as it comes, the same order in
// every game since the server sends them in the order it took them, so the two games decide alike and exactly one stops. Only a run just begun is stopped (STOP_WINDOW):
// past that its player is in it. A fight's window is shorter (FIGHT_STOP_WINDOW: an actor of the run seen fighting or
// hostile), and a run one of whose actors has hurt its player is never stopped: that player is in the fight, and a
// friend's encounter beside it runs too (WorldSync's hit watch tells Spawns, OursHurt). The encounter quests already running on the first in-world frame of a session, or
// after a load, are settled (Settle): the book can't tell when they began, and a long-running encounter must never be
// stopped partway for a friend's that came to stand beside it; every run first seen after that is fresh. Two
// encounters both met so run side by side until one ends on its own. A link failure is no load: our world and its runs
// go on, so the book keeps what it knows of them (LeftSession), a run's window counts only the time in a session, and a
// run it meets as we come back is fresh: each is judged against the spawns the welcome lists, none settled for having
// been rolled just before the failure or while out. (Such a run was settled on the rejoin and never gave way, while the
// friend's run had lost ours as its rival when the server let our spawn go: both stayed. specs/tla/README.md,
// EncounterRuns finding 3; the rig, 2026-12-04.) Such a run is judged by the book's record once a second too (Rejoined),
// not only as the scan meets one of its living actors: one whose actors had all died offered nothing afresh, and stood
// beside the friend's run of the same encounter rolled at its spot while we were out (the rig, 2026-12-05).
// Kept free of the game so it can be tested (tests/EncounterTests.cpp).
namespace Encounters
{
	using Clock = std::chrono::steady_clock;
	using RemoteEdits::Spot;

	// TESQuest::data.questType of the game's miscellaneous quests, which every random encounter is filed under (its
	// parents and bookkeeping are of type none, and one vertibird fight is a side quest; none of those makes a calm actor).
	inline constexpr std::int8_t QUEST_TYPE_MISC = 6;

	// A friend's encounter of our run's kind (MayCollide) this close to where one of our encounter's actors first stood
	// runs at the same spot (an encounter's markers lie within about a thousand units of its trigger; two triggers of one
	// kind are seldom closer than this: two of different kinds are, a camp's 2309 units from a checkpoint's on the rig).
	inline constexpr float COLLIDE_RANGE = 3000.0f;
	// Our encounter is stopped for a friend's only this soon after our game started it: past that its player is in it.
	inline constexpr auto STOP_WINDOW = std::chrono::seconds(20);
	// The same for a fight (an actor of the run seen fighting, or hostile to our player): a fight is under way at once,
	// and raiders vanishing from a player's sights twenty seconds in is worse than two fights side by side.
	inline constexpr auto FIGHT_STOP_WINDOW = std::chrono::seconds(10);
	// Back in a session this soon after we last heard the one we left, it was a link failure and its rejoin: our runs are
	// judged as they were, a window counting only the time in contact (Book::Settle). A failure is noticed after 20 s
	// of silence (STEAM_TIMEOUT), the reconnect is tried every 5 s and a connection may take some seconds more: about
	// half a minute in all. Away longer, a session was left and another joined: what runs is settled.
	inline constexpr auto AWAY_LIMIT = std::chrono::minutes(2);
	// A run's window counts only the time in contact with the session: up to this long past the last packet heard
	// (Book::Heard; in a session one comes every second at least, Party's heartbeat answered). Past that the link may be
	// dead, which is noticed only after STEAM_TIMEOUT, as long as the longest window: a run whose window ran on through that
	// silence would stand on the rejoin, its rival the friend's run the server kept, and both would stay.
	inline constexpr auto CONTACT_GRACE = std::chrono::seconds(2);
	// Back from a link failure, no run of ours gives way for this long. A friend's run that gave way to ours before the
	// failure is still in the welcome while its release is on its way (its stop waits for its start, its actors go,
	// then the release), and ours, granted afresh after it, would give way to it in turn: both stopped, nothing at the
	// spot (the TLA+ model found it, specs/tla/README.md, EncounterRuns finding 3). The windows don't count it.
	inline constexpr auto REJOIN_HOLD = std::chrono::seconds(5);
	// A gap this long between two of our world's frames (a loading screen, a stall) is not counted by the windows
	// (Book::Ran). While one is up the game does none of our frame work, the session's poll included, so a friend's spawn
	// sent meanwhile is read only as the frames come back, and our run must still be able to give way to it then.
	inline constexpr auto FRAME_GAP = std::chrono::seconds(1);
	// A friend's earlier run of the same encounter quest this close to where one of our run's actors first stood was
	// rolled at the same trigger: its actors stand at the same markers as ours, so each game withholds the other's copies
	// (OwnMadeNpcAt) and each player would see only their own NPCs. Ours gives way to it whatever its window (the order
	// alone decides: every game numbers the two alike), settled, hurt or not: findings 4 and 9 of the TLA+ model
	// (specs/tla/README.md, EncounterRuns), a fight whose actors hurt each player first, and a run that stood before a
	// link failure while a friend rolled at its spot, and a save loaded with the run under way. An encounter's markers lie
	// within about a thousand units of its trigger.
	// "At the same spot" is told by our run's own references once the game gave them (Book::OursMarked): its trigger
	// (the story event's reference) and the markers its aliases hold near it, which are the same references in every
	// game's run at that trigger, and the friend's actors were made at them. Where our actors stand is no measure: two
	// groups of an assault come from opposite sides, our actors first seen after a load stand where they had walked to,
	// and the friend's actor nearest ours may have died (the rig, 2026-12-05: REAssaultSC02 at Corvega, the host's live
	// actors 1300 to 1600 units from the VM's, both runs stayed). Only a run whose references the game could not read is
	// judged by where its actors first stood, as before.
	inline constexpr float SAME_SPOT = 1000.0f;
	// A run's references kept (Book::OursMarked): its trigger and the markers near it (an assault has 21).
	inline constexpr std::size_t MAX_MARKS = 32;

	// Our run's references as the book keeps them (Book::OursMarked): a_trigger first (none: none kept, the run is judged
	// by its actors), then each of a_markers in the trigger's place within COLLIDE_RANGE of it (an encounter's markers lie
	// within about a thousand units of it; an alias that holds something far off, the player's home or a container in
	// another cell, says nothing of the spot), up to MAX_MARKS in all.
	inline std::vector<RemoteEdits::Spot> MarksOf(const std::optional<RemoteEdits::Spot>& a_trigger, std::span<const RemoteEdits::Spot> a_markers)
	{
		std::vector<RemoteEdits::Spot> out;
		if (!a_trigger) {
			return out;
		}
		out.push_back(*a_trigger);
		for (const auto& marker : a_markers) {
			if (out.size() >= MAX_MARKS) {
				break;
			}
			if (RemoteEdits::Within(RemoteEdits::Distance(*a_trigger, marker), COLLIDE_RANGE)) {
				out.push_back(marker);
			}
		}
		return out;
	}
	// Our player's time in a conversation or a scene is not counted by a window (Book::Talking), up to this long a run:
	// a stop held by the talk is carried out as it ends. Without it a talk that lasted the window out kept both runs (the
	// model's finding 2): with the same encounter each player saw only their own.
	inline constexpr auto TALK_LIMIT = std::chrono::minutes(2);
	// A friend's spawn is a rival only once it has been heard this long: a release already on its way (their game loaded a
	// save, or stopped that run) lands first, and our run doesn't give way to a run that is gone (the model's finding 10).
	inline constexpr auto RIVAL_SETTLE = std::chrono::seconds(1);
	// A friend's run that is itself later than another friend's run near it (three triggers in a chain) will give way to
	// that one: ours waits this long for it to go before it counts (Book::RivalOf). Without the wait the third run gave way
	// to the second, which then gave way to the first: nothing was left at the third trigger (the model's finding 1).
	inline constexpr auto CHAIN_WAIT = std::chrono::seconds(5);
	// A quest we stopped is left alone this long: the engine winds it down meanwhile, and its actors still seen are
	// removed, not offered.
	inline constexpr auto STOPPED_FOR = std::chrono::seconds(60);
	// Actors of one encounter whose spots are kept (a travelling group is three to eight).
	inline constexpr std::size_t MAX_ACTORS = 16;
	// Calm encounter actors one game shares at once: half its spawns (Protocol::MAX_SPAWNS_PER_PLAYER), a camp and a
	// travelling group, so a fight's raiders are never refused for a crowd of bystanders. A calm actor that turns hostile
	// or joins a fight is shared as any fight's spawn, past this.
	inline constexpr std::size_t MAX_CALM = 16;
	// An actor of our encounter is offered to the server only once it has stood alive this long since the scan first saw
	// it. Some encounters make corpses: their actors are made alive and killed by their own script as their 3D loads
	// (REAliasScript's OnLoad with StartsDead, RESceneCC_DN101's three dead raiders). Offered at once, they went out alive
	// and hostile, a friend's game stopped its own fight at the spot for them (the run that was first), and they died a
	// moment later: the friend's book forgot the dead spawns and placed nothing, so neither game had a fight there (the
	// rig, 2026-11-12). Dead by now, they are never offered, and are no run for a friend's to give way to. One already
	// fighting is offered at once: a corpse never fights.
	inline constexpr auto SHARE_SETTLE = std::chrono::seconds(3);

	// Our encounter actors waiting out SHARE_SETTLE, by their ids here, with when the scan first saw each.
	class ShareSettle
	{
	public:
		// Seen at most this many at once (a run is three to sixteen); past it the oldest waits start over.
		static constexpr std::size_t MAX = 256;
		// A wait not looked at this long is of an actor gone (dead, unloaded, offered): forgotten (Expire).
		static constexpr auto KEEP = std::chrono::seconds(60);
		// The scan looks at a loaded actor four times a second. One not looked at this long left (unloaded, or dead and
		// gone), and its id may name another actor by now (the game hands a deleted ref's id out again): seen again, it
		// waits afresh, so a corpse made under a reused id never inherits a wait it did not stand.
		static constexpr auto GAP = std::chrono::seconds(2);

		// The scan sees our encounter actor a_local standing alive (a_fighting: in combat). True once it may be offered:
		// fighting, or first seen SHARE_SETTLE ago, looked at since without a GAP. Seen afresh once forgotten.
		bool Ready(std::uint32_t a_local, Clock::time_point a_now, bool a_fighting)
		{
			if (a_fighting) {
				seen.erase(a_local);
				return true;
			}
			auto it = seen.find(a_local);
			if (it != seen.end() && a_now - it->second.lastSeen > GAP) {
				it->second.firstSeen = a_now;  // gone a while: a fresh wait
				++begun;
			}
			if (it == seen.end()) {
				if (seen.size() >= MAX) {
					seen.clear();
				}
				it = seen.emplace(a_local, Wait{ a_now, a_now }).first;
				++begun;
			}
			it->second.lastSeen = a_now;
			return a_now - it->second.firstSeen >= SHARE_SETTLE;
		}

		// It was offered (or will never be): its wait is over.
		void Forget(std::uint32_t a_local) { seen.erase(a_local); }

		// Waits not looked at for KEEP go: their actors died, unloaded or were offered meanwhile.
		void Expire(Clock::time_point a_now)
		{
			expired += static_cast<std::uint32_t>(std::erase_if(seen, [&](const auto& a_entry) { return a_now - a_entry.second.lastSeen >= KEEP; }));
		}

		[[nodiscard]] std::size_t Size() const { return seen.size(); }
		// Waits begun, and waits that ended with the actor never offered (it died, unloaded or went meanwhile: Expire).
		[[nodiscard]] std::uint32_t Begun() const { return begun; }
		[[nodiscard]] std::uint32_t Expired() const { return expired; }

		void Clear() { seen.clear(); }

	private:
		struct Wait
		{
			Clock::time_point firstSeen{};
			Clock::time_point lastSeen{};
		};
		std::unordered_map<std::uint32_t, Wait> seen;
		std::uint32_t                           begun = 0, expired = 0;
	};

	// Whether this is a name the game gives its random encounters: RE and a capital or an underscore (RESceneLC01,
	// REChokepointSC01, RECheckpoint02_SynthAttackers, REScene_VertibirdKMK01), after the add-on's prefix in an add-on's
	// files (DLC03RESceneKMK01, DLC04RETravelCT01). Not ReconScopeQuest or RelayTowerQuest.
	inline bool IsEncounterName(std::string_view a_editorId)
	{
		const auto name = QuestFilter::WithoutAddOnPrefix(a_editorId);
		return name.size() > 2 && name[0] == 'R' && name[1] == 'E' && (name[2] == '_' || std::isupper(static_cast<unsigned char>(name[2])));
	}

	// The kind of encounter a quest is, which is the kind of trigger that rolls it. Each RETrigger* reference sends its
	// story event with its own type keyword (REEncounterTypeAssault, Camp, Checkpoint, Chokepoint, Object, Scene, Travel,
	// TreasureHunt), and every quest node of the story manager's RE branches asks for one of those keywords (GetEventData;
	// Fallout4.esm read 2026-11-14): RECampQuests asks Camp, RECheckpointEventQuests Checkpoint, and so on, and the
	// add-ons' nodes are split by kind the same way. One node takes two: RESceneQuests (and its night, urban and
	// vertibird nodes) is asked by a Scene or an Object trigger, so an Object trigger rolls scenes too, and the two are one
	// kind here. A quest named by none of these words (DLC03REVertibirdKMK01; REActorAttach01, which a dead actor's event
	// starts) is of no known kind, and collides with any, as every encounter did before kinds.
	enum class Kind : std::uint8_t
	{
		kUnknown,
		kAssault,
		kCamp,
		kCheckpoint,
		kChokepoint,
		kScene,  // scenes and objects: an Object trigger rolls either
		kTravel,
		kTreasureHunt,
	};

	// The kind by the quest's editor id: the word after RE (after an add-on's prefix). RECamprj03 a camp,
	// RECheckpoint09_Raiders a checkpoint, REObjectKMK02 and REScene_VertibirdKMK01 scenes, DLC04RETravelCT01 travellers.
	inline Kind KindOf(std::string_view a_editorId)
	{
		if (!IsEncounterName(a_editorId)) {
			return Kind::kUnknown;
		}
		const auto name = QuestFilter::WithoutAddOnPrefix(a_editorId).substr(2);
		struct Word
		{
			std::string_view word;
			Kind             kind;
		};
		static constexpr Word WORDS[] = { { "Assault", Kind::kAssault }, { "Camp", Kind::kCamp }, { "Checkpoint", Kind::kCheckpoint }, { "Chokepoint", Kind::kChokepoint },
			{ "Scene", Kind::kScene }, { "Object", Kind::kScene }, { "Travel", Kind::kTravel }, { "TreasureHunt", Kind::kTreasureHunt } };
		for (const auto& word : WORDS) {
			if (name.starts_with(word.word)) {
				return word.kind;
			}
		}
		return Kind::kUnknown;
	}

	// Whether two encounters could have come from one trigger: of one kind, or either of no known kind.
	inline bool MayCollide(Kind a_ours, Kind a_theirs)
	{
		return a_ours == Kind::kUnknown || a_theirs == Kind::kUnknown || a_ours == a_theirs;
	}

	// What the running game holds in TESQuest::eventID for a quest no story manager event starts.
	inline constexpr std::uint32_t NO_STORY_EVENT = 0xFFFFFFFF;

	// Whether a quest's event (TESQuest::eventID, as the running game holds it) names a story manager event. The record's
	// ENAM is a word ('SCPT', the script event a trigger's RETriggerScript sends; 'OAAT' an actor's attaching; 'CLOC' a
	// change of location), and TESQuest's load reads it in as it is, but the quest's InitItemImpl (1.11.240, +669943 to
	// +669964) turns it into the event's index in BGSStoryEventManager's registered events (a small number), or all
	// ones when the word names no registered event; a quest with no ENAM holds all ones from the start (+668556). So any
	// value but all ones is an event, and that is the engine's own test too: the console's startquest (+5C6E29) and
	// Papyrus's Quest.Start and Quest.SetStage on a stopped quest refuse a quest whose event is not all ones. (Read as a
	// word, as this did until 2026-11-12, no running quest's event ever passed: DLC01Lair_ChangeLocation's CLOC was not
	// named as its refusal's cause, and only a story node's list told encounters.)
	inline bool IsStoryEvent(std::uint32_t a_event)
	{
		return a_event != NO_STORY_EVENT;
	}

	// An encounter quest: a misc quest named so that a story manager event starts (IsStoryEvent of TESQuest::eventID:
	// 'SCPT' for the 205 of Fallout4.esm's a trigger's RETriggerScript sends, 'OAAT' for REActorAttach01 and 02). The
	// system's bookkeeping is no encounter, whatever its name: REFactionShared and the RETreasureHuntSCnn_Reward quests
	// (misc, but nothing starts them: they run from the game's start or are set going by a stage), REParent and
	// RECorpseSwarmCreator (type none), the RECheckpoint*_Init side quests; nor is REAssault_VertibirdKMK01 (a side
	// quest), whose vertibird fight is shared as any fight.
	inline bool IsEncounter(std::int8_t a_type, std::uint32_t a_event, std::string_view a_editorId)
	{
		return a_type == QUEST_TYPE_MISC && IsStoryEvent(a_event) && IsEncounterName(a_editorId);
	}

	// The same, told first by the story manager's own word: a_listed says whether one of its quest nodes lists the quest
	// (BGSStoryManagerQuestNode::children, which the game reads once), which is what "a story event starts it" means;
	// the quest's event decides only when no node could be read (a_listed empty).
	inline bool IsEncounter(std::int8_t a_type, std::optional<bool> a_listed, std::uint32_t a_event, std::string_view a_editorId)
	{
		if (a_listed) {
			return a_type == QUEST_TYPE_MISC && *a_listed && IsEncounterName(a_editorId);
		}
		return IsEncounter(a_type, a_event, a_editorId);
	}

	// A friend's encounter spawn, as the book sees it (Spawns builds these from its copies).
	struct Theirs
	{
		std::uint32_t spawnId = 0;
		std::uint32_t quest = 0;   // the encounter quest their game rolled
		std::uint32_t player = 0;  // whose
		Spot          at;          // where their game had it as it was shared: its encounter's spot (not where it has walked to)
		std::uint64_t seq = 0;     // its number in the server's order (Book::Next as it arrived)
		bool          over = false;  // it died, or their game let it go (its encounter over, it is shared on plain: not an encounter spawn any more)
		std::optional<Spot> now;   // where it stands now (its states), if known: a travelling group counts where it is as well as where it began
		Kind          kind = Kind::kUnknown;  // its quest's kind in our game's files (KindOf)
		bool          unique = false;          // its actor is a named character (TESNPC::IsUnique): one of it in the world
		Clock::time_point heard{};             // when its spawn came (none: long ago): a rival only RIVAL_SETTLE after
		bool          dead = false;  // over because it died (not let go of): its run still ran where it was shared
	};

	// Friends' encounter spawns as the book judges them, from our records of friends' spawns (Spawns' SpawnBook::Theirs)
	// and the number each arrived as (a_seq, by spawn id): only those still of the encounter kind (one whose encounter
	// ended was shared on plain by its owner and taken so, Theirs::Rekind: no encounter runs at its spot any more), over
	// once dead or let go of, at the spot it was shared at and where its owner's game has it now, of the kind
	// a_kindOf(quest) gives (our game has the same files: KindOf of the quest's editor id here).
	template <class KindFn>
	std::vector<Theirs> TheirsOf(const SpawnBook::Theirs& a_book, const std::unordered_map<std::uint32_t, std::uint64_t>& a_seq, KindFn&& a_kindOf)
	{
		std::vector<Theirs> out;
		for (const auto id : a_book.Ids()) {
			const auto copy = a_book.Find(id);
			if (!copy || copy->spawn.kind != Protocol::SpawnKind::kEncounter) {
				continue;
			}
			const auto& spawn = copy->spawn;
			const auto  seq = a_seq.find(id);
			out.push_back({ id, spawn.quest, spawn.playerId, Spot{ spawn.cell, spawn.worldspace, spawn.x, spawn.y, spawn.z }, seq != a_seq.end() ? seq->second : 0, copy->dead || copy->gone, copy->at,
				a_kindOf(spawn.quest), false, {}, copy->dead && !copy->gone });
		}
		return out;
	}

	// The same with no kind known: each collides with any.
	inline std::vector<Theirs> TheirsOf(const SpawnBook::Theirs& a_book, const std::unordered_map<std::uint32_t, std::uint64_t>& a_seq)
	{
		return TheirsOf(a_book, a_seq, [](std::uint32_t) { return Kind::kUnknown; });
	}

	// The friend's encounter ours gives way to.
	struct Rival
	{
		std::uint32_t spawnId = 0;
		std::uint32_t quest = 0;
		std::uint32_t player = 0;
		float         distance = 0.0f;  // from the nearest of ours
		bool          same = false;     // the same encounter quest at our spot, or a named character's anywhere: whatever our window
	};

	// What holds every stop of ours for the moment, whichever run it is: the world's runs are not settled yet (Settle is
	// to come, on Spawns' first in-world frame), or our player is in a conversation or a scene (a stop removes every
	// actor of the run, the speaker among them, whichever of them the scan is looking at). Ours stays meanwhile, judged
	// again next time it is seen while the window lasts; past the window it stays for good.
	struct Holds
	{
		bool unsettled = false;
		bool talking = false;
	};

	class Book
	{
	public:
		// The next number in the server's order: given to every spawn message as it arrives, a friend's spawn or our grant.
		std::uint64_t Next() { return ++seq; }

		// What Settle made of the quests running as the world came up: settled, or (back after a link failure, LeftSession)
		// fresh: begun while we were out, as far as the book can tell. A quest whose run the book knows already is in neither.
		// rejoin: it was a rejoin (back within AWAY_LIMIT), not a session's start.
		struct Met
		{
			std::vector<std::uint32_t> settled;
			std::vector<std::uint32_t> fresh;
			bool                       rejoin = false;
		};

		// The encounter quests running already as the book first looks (the first in-world frame of a session, or after a
		// load): settled, never stopped, whatever comes to stand beside them. A run the book knows of one is settled too.
		// Back in a session within AWAY_LIMIT of leaving one (LeftSession: a link failure and its rejoin to the same server),
		// the book watched our world until then: the runs it knows stay as they were (settled or not, hurt or not), and a
		// run it doesn't know is fresh (begun while we were out, as far as it can tell). Each is judged against the spawns
		// the welcome lists, which all come before its grant, once the hold is over (Held). A run's window counts only the
		// time in contact (Contact): what it had of it as contact was lost is what it has left past the hold (one first
		// seen after that, in the silence before the failure was noticed, has all of it, as a fresh run does). One whose
		// window ran out in contact stood (and may have been shared as standing): it stands still. Away longer (a session
		// left and another joined), what runs is settled, as at a session's start.
		Met Settle(std::span<const std::uint32_t> a_quests, Clock::time_point a_now)
		{
			Met        met;
			const bool back = left && a_now - *left <= AWAY_LIMIT;
			met.rejoin = back;
			if (back) {
				const auto resume = a_now + REJOIN_HOLD;  // where the windows go on
				for (auto& [quest, run] : ours) {
					if (!run.settled && !run.hurt && *left - run.firstSeen < WindowOf(run)) {
						run.firstSeen = resume - std::max(Clock::duration::zero(), *left - run.firstSeen);
					}
					run.rejoined = true;
				}
				holdUntil = resume;
			}
			for (const auto quest : a_quests) {
				if (back) {
					if (!IsStopped(quest, a_now) && ours.try_emplace(quest, Run{ .firstSeen = a_now + REJOIN_HOLD, .rejoined = true }).second) {
						met.fresh.push_back(quest);
					}
					continue;
				}
				ours.try_emplace(quest, Run{ .firstSeen = a_now }).first->second.settled = true;
				met.settled.push_back(quest);
			}
			left.reset();
			watching = true;
			ran = a_now;
			return met;
		}

		// Our game left the session at a_now (its link failed, or it was dropped), having last heard the server at
		// a_lastHeard: contact was lost CONTACT_GRACE after that, or at a_now if sooner. Our world goes on, and so do its runs: the book keeps each (its start, settled, hurt, a fight, its
		// kind, where its actors first stood) and the stops it made, so a run rolled a moment before is judged as one as we
		// come back, not settled (Settle). A run's grant goes: the server let our spawns go as it lost us, and the run's
		// actors are offered afresh as we come back, granted after every spawn the welcome lists (each numbered by Next as
		// it comes). The stops booked and not carried out yet (a_unstopped: the game drops them as the session ends) are
		// undone: their runs run on, met afresh as we come back. Only a book that watched a session's world (Settle) has
		// left one: a connection that failed before the world came up in a session, or again before it came up after a
		// rejoin, changes nothing.
		void LeftSession(Clock::time_point a_now, Clock::time_point a_lastHeard, std::span<const std::uint32_t> a_unstopped = {})
		{
			for (auto& [quest, run] : ours) {
				run.grant.reset();
			}
			for (const auto quest : a_unstopped) {
				stopped.erase(quest);
				std::erase_if(doomed, [&](const Doomed& a_doomed) { return a_doomed.quest == quest; });
			}
			if (watching) {
				left = (std::min)(a_lastHeard + CONTACT_GRACE, a_now);
				watching = false;
			}
			holdUntil.reset();
			heard.reset();
			ran.reset();
			talkAt.reset();
		}

		// We left for another server (or for none: the player left the session): no rejoin follows, and the next session's
		// world is met as at a session's start, what runs then settled (Settle). The runs and stops are kept as they are.
		void ServerChanged()
		{
			left.reset();
			watching = false;
			holdUntil.reset();
			heard.reset();
			ran.reset();
			talkAt.reset();
		}

		// A frame of our world in a session ran at a_now. A gap since the last one past FRAME_GAP (a loading screen, a stall:
		// no frame work and no packets read meanwhile) is taken out of every window still open: each run has as much of it
		// left as when the gap began. Without it a window ran out through a loading screen of 20 s, and the friend's earlier
		// spawn read as it ended found our run past giving way: both stayed (the TLA+ model's EncounterRuns finding 5). A
		// window that had run out before the gap stays out. Settle starts the count afresh (the time away is its own).
		void Ran(Clock::time_point a_now)
		{
			if (ran && a_now - *ran > FRAME_GAP) {
				const auto gap = a_now - *ran;
				for (auto& [quest, run] : ours) {
					if (!run.settled && !run.hurt) {
						run.firstSeen += gap;
					}
				}
			}
			ran = a_now;
		}

		// A frame of our world in a session ran at a_now with our player in a conversation or a scene (a_talking), or not.
		// The time talking is taken out of every window still open, up to TALK_LIMIT a run: our run is not stopped while
		// its player talks (Holds::talking), and is judged again as the talk ends, with the window it had as the talk
		// began. A window that ran out before stays out; a gap between frames is Ran's.
		void Talking(bool a_talking, Clock::time_point a_now)
		{
			if (a_talking && talkAt && a_now > *talkAt && a_now - *talkAt <= FRAME_GAP) {
				const auto gap = a_now - *talkAt;
				for (auto& [quest, run] : ours) {
					if (run.settled || run.hurt || run.talked >= TALK_LIMIT || Contact(*talkAt) - run.firstSeen >= WindowOf(run)) {
						continue;
					}
					const auto taken = (std::min)(Clock::duration{ gap }, Clock::duration{ TALK_LIMIT } - run.talked);
					run.firstSeen += taken;
					run.talked += taken;
				}
			}
			if (a_talking) {
				talkAt = a_now;
			} else {
				talkAt.reset();
			}
		}

		// A packet of the session came at a_at: the windows run on (Contact), and the hold after a rejoin ends only once
		// one has come past it (Held).
		void Heard(Clock::time_point a_at) { heard = a_at; }

		// The time the windows have counted to at a_now: a_now in contact, or CONTACT_GRACE past the last packet heard in a
		// silence (a link that may be dead: noticed only after STEAM_TIMEOUT). Nothing heard yet (out of a session, or
		// the book not told of packets), a_now.
		[[nodiscard]] Clock::time_point Contact(Clock::time_point a_now) const { return heard ? (std::min)(a_now, *heard + CONTACT_GRACE) : a_now; }

		// Whether no run of ours gives way yet: back from a link failure, REJOIN_HOLD is not over, or nothing has been
		// heard from the server since it ran out (the link failing again inside the hold: what the book holds of friends'
		// runs may be stale, a release among what never came). A held run is not past giving way (MayGiveWay).
		[[nodiscard]] bool Held(Clock::time_point a_now) const { return holdUntil && (a_now < *holdUntil || !heard || *heard < *holdUntil); }

		// Whether we left a session's world (LeftSession) and have not come back to one yet (Settle).
		[[nodiscard]] bool Away() const { return left.has_value(); }
		// When we last heard the session we left, while Away.
		[[nodiscard]] std::optional<Clock::time_point> LeftAt() const { return left; }

		// One of our encounter actors (a_local, of quest a_quest) was seen in the scan, standing at a_at. The first sighting
		// of a quest's actor is when our run of it started, as far as the book can tell (one running before the book looked
		// was settled by Settle), and where the actor first stood is where it stays for the book: the run's spot is its
		// markers, wherever its actors walk to. True when it is a run's; false for an actor of a quest we stopped lately
		// (IsStopped), which makes no new run and is not offered. Which of those the game removes is the game's call
		// (the stopped run's, which it knows from the stop; not a fresh roll's of the same quest within STOPPED_FOR).
		// a_fight: the actor is fighting or hostile to our player, which makes the run a fight for good (FIGHT_STOP_WINDOW).
		// a_kind: the quest's kind (KindOf): only a friend's encounter of that kind collides with the run.
		bool OursSeen(std::uint32_t a_quest, std::uint32_t a_local, const Spot& a_at, Clock::time_point a_now, bool a_fight = false, Kind a_kind = Kind::kUnknown)
		{
			if (IsStopped(a_quest, a_now)) {
				return false;
			}
			auto& run = ours.try_emplace(a_quest, Run{ .firstSeen = a_now }).first->second;
			run.fight = run.fight || a_fight;
			if (run.kind == Kind::kUnknown) {
				run.kind = a_kind;
			}
			if (!std::ranges::contains(run.actors, a_local, &Actor::local) && run.actors.size() < MAX_ACTORS) {
				run.actors.push_back({ a_local, a_at });
			}
			return true;
		}

		// Where our run of a_quest is, by the references its start filled its aliases with (MarksOf: its trigger, then its
		// markers near it), the same in every game's run at that trigger: what tells a friend's run of the same encounter
		// at our trigger (RivalOf). Taken once a run (the first look that reads them), and kept through a link failure; a
		// run with none kept is judged by where its actors first stood. False when the book doesn't know the run or has its
		// references already.
		bool OursMarked(std::uint32_t a_quest, std::span<const Spot> a_marks)
		{
			const auto it = ours.find(a_quest);
			if (it == ours.end() || it->second.marked) {
				return false;
			}
			it->second.marked = true;
			it->second.marks.assign(a_marks.begin(), a_marks.begin() + static_cast<std::ptrdiff_t>((std::min)(a_marks.size(), MAX_MARKS)));
			return true;
		}

		// Whether the game has looked for our run of a_quest's references (OursMarked), found or not.
		[[nodiscard]] bool Marked(std::uint32_t a_quest) const
		{
			const auto it = ours.find(a_quest);
			return it != ours.end() && it->second.marked;
		}

		// The server granted one of our encounter actors of a_quest its spawn id, the a_seq-th spawn message to arrive. The
		// first grant is the run's place in the order.
		void OursGranted(std::uint32_t a_quest, std::uint64_t a_seq)
		{
			const auto it = ours.find(a_quest);
			if (it != ours.end() && (!it->second.grant || a_seq < *it->second.grant)) {
				it->second.grant = a_seq;
			}
		}

		// One of our run's actors hurt our player: the run is never stopped from now on (MayStop), whatever came before it
		// at the spot. Its player is in that fight; a friend's encounter beside it runs too. True the first time.
		bool OursHurt(std::uint32_t a_quest)
		{
			const auto it = ours.find(a_quest);
			if (it == ours.end() || it->second.hurt) {
				return false;
			}
			it->second.hurt = true;
			it->second.fight = true;
			return true;
		}

		// Our run of a_quest is over (the quest no longer runs here): forgotten. Seen running again later, it is a new run.
		void OursOver(std::uint32_t a_quest)
		{
			ours.erase(a_quest);
		}

		// We stopped our run of a_quest: left alone for STOPPED_FOR, and its actors seen so far are the game's to remove
		// (Doomed): the quest's own stop leaves some standing.
		void Stopped(std::uint32_t a_quest, Clock::time_point a_now)
		{
			stopped[a_quest] = a_now;
			if (const auto it = ours.find(a_quest); it != ours.end()) {
				for (const auto& actor : it->second.actors) {
					Doom(a_quest, actor.local);
				}
				ours.erase(it);
			}
		}

		// An actor of a run we stopped, for the game to remove.
		struct Doomed
		{
			std::uint32_t local = 0;
			std::uint32_t quest = 0;

			bool operator==(const Doomed&) const = default;
		};

		// The actors of runs we stopped that the game is to remove, each once (Stopped). Those of a quest in a_held stay for a
		// later take: its stop waits for its start to be done (Spawns' StopPending, StopDue).
		std::vector<Doomed> TakeDoomed(std::span<const std::uint32_t> a_held = {})
		{
			if (a_held.empty()) {
				return std::exchange(doomed, {});
			}
			std::vector<Doomed> out;
			std::erase_if(doomed, [&](const Doomed& a_doomed) {
				if (std::ranges::contains(a_held, a_doomed.quest)) {
					return false;
				}
				out.push_back(a_doomed);
				return true;
			});
			return out;
		}

		// Whether a stop of our run of a_quest leaves its actor a_local standing (a_doomed: TakeDoomed's, the run's actors the
		// scan met, every one of them met alive): a corpse of one of them died in the run, our player's kill or a friend's.
		// Removed, it took its loot with it, and a death of a shared one not reported yet went as a release (the friends'
		// copies vanished instead of dying, the kill counted in one game only). A run that hurt our player, or is past its
		// window, gives way to an earlier run of the same encounter at its spot (RivalOf), so a stop can come after a fight
		// began. A corpse never met alive (one an encounter places dead) is removed as before, and so is every living actor:
		// a corpse withholds no copy of a friend's (Spawns' OwnMadeNpcAt looks for the living), and is no run.
		[[nodiscard]] static bool KeepsCorpse(std::span<const Doomed> a_doomed, std::uint32_t a_quest, std::uint32_t a_local, bool a_dead)
		{
			return a_dead && std::ranges::any_of(a_doomed, [&](const Doomed& a_one) { return a_one.local == a_local && a_one.quest == a_quest; });
		}

		[[nodiscard]] bool IsStopped(std::uint32_t a_quest, Clock::time_point a_now) const
		{
			const auto it = stopped.find(a_quest);
			return it != stopped.end() && a_now - it->second < STOPPED_FOR;
		}

		// Whether our run of a_quest could give way to a friend's now: known, not settled, none of its actors has hurt our
		// player (OursHurt), within its window of its start (STOP_WINDOW, a fight's FIGHT_STOP_WINDOW), not stopped
		// already, and nothing holding every stop (a_holds, and REJOIN_HOLD back from a link failure: Held). RivalOf says
		// to which, if any; what it needs of theirs is gathered only when this holds.
		[[nodiscard]] bool MayStop(std::uint32_t a_quest, Clock::time_point a_now, Holds a_holds = {}) const
		{
			return !a_holds.unsettled && !a_holds.talking && !Held(a_now) && MayGiveWay(a_quest, a_now);
		}

		// The same, the holds aside: our run of a_quest may yet give way, now or once what holds it is over (the hold after
		// a rejoin among them). EncounterRuns asks it before it drops a friend's shared run of the same encounter as one our
		// game runs as its own: a held run of ours is still to be judged, so theirs waits (RunBook::Judge).
		[[nodiscard]] bool MayGiveWay(std::uint32_t a_quest, Clock::time_point a_now) const
		{
			const auto it = ours.find(a_quest);
			return it != ours.end() && !it->second.settled && !it->second.hurt && !IsStopped(a_quest, a_now) && Contact(a_now) - it->second.firstSeen < WindowOf(it->second);
		}

		// Whether our run of a_quest stands for good: known, not stopped, and past giving way to anyone's (settled, an actor
		// of it hurt our player, or its window over). Only such a run is shared as a run (EncounterRuns.h): a friend's game
		// never follows one of ours that may yet be stopped. Holds don't count: they put a stop off, they don't make a run stand.
		// Nor does a silence: the window counts only the time in contact (Contact), as Settle does on a rejoin.
		[[nodiscard]] bool Stands(std::uint32_t a_quest, Clock::time_point a_now) const
		{
			const auto it = ours.find(a_quest);
			return it != ours.end() && !IsStopped(a_quest, a_now) && (it->second.settled || it->second.hurt || Contact(a_now) - it->second.firstSeen >= WindowOf(it->second));
		}

		// The friend's encounter our run of a_quest gives way to, if any. Within our run's window (MayStop): a live spawn of
		// theirs of our run's kind (MayCollide: a friend's camp beside our checkpoint came from another trigger, and in one
		// game both would run; rig run 4, 2026-11-12, stopped a checkpoint for a camp 2309 units off) whose spot, or the
		// place it stands now, is within COLLIDE_RANGE of where one of our run's actors first stood, whose number in the
		// server's order is below our run's first grant (or our run has none yet). The nearest when several. Where theirs
		// stands now counts too: a travelling merchant two cells on holds his trigger and the road he is on, so a second
		// merchant is not rolled beside him (the rig, PR 337). Only the later run ever gives way, whatever each game sees of
		// the other's positions, so the two games never both stop.
		// Whatever our run's window, settled or hurt: an earlier run of the same encounter quest at our trigger (each game
		// would withhold the other's copies): a spawn of that run, live or dead, shared within SAME_SPOT of our run's
		// trigger or one of its markers (OursMarked), or, for a run whose references the game could not read, within
		// SAME_SPOT of where one of our actors first stood; or anywhere in the same place when its actor is a named
		// character (BaseOk places no copy of one while our game runs that encounter). Only the holds (a_holds, the hold
		// after a rejoin) put it off.
		// A friend's spawn counts only RIVAL_SETTLE after it came (a release on its way lands first), and a friend's run
		// that is itself later than another friend's near it (Kept) only once it has stood CHAIN_WAIT more: it is to give
		// way to that one, and ours to stay.
		std::optional<Rival> RivalOf(std::uint32_t a_quest, std::span<const Theirs> a_theirs, Clock::time_point a_now, Holds a_holds = {})
		{
			const auto it = ours.find(a_quest);
			if (it == ours.end() || a_holds.unsettled || a_holds.talking || Held(a_now) || IsStopped(a_quest, a_now)) {
				return std::nullopt;
			}
			const auto&          run = it->second;
			const bool           open = MayGiveWay(a_quest, a_now);
			std::optional<Rival> best;
			std::vector<bool>    kept;  // Kept, worked out once a candidate needs it
			for (std::size_t i = 0; i < a_theirs.size(); ++i) {
				const auto& theirs = a_theirs[i];
				if (theirs.over || theirs.quest == 0 || (run.grant && theirs.seq >= *run.grant) || !MayCollide(run.kind, theirs.kind) || a_now - theirs.heard < RIVAL_SETTLE) {
					continue;
				}
				const bool same = theirs.quest == a_quest;
				if (!open && !same) {
					continue;
				}
				std::optional<Rival> found;
				const auto consider = [&](const Spot& a_ours, const Spot& a_theirs, float a_range, bool a_same) {
					const float distance = RemoteEdits::Distance(a_ours, a_theirs);  // NaN in another place
					if (RemoteEdits::Within(distance, a_range) && (!found || distance < found->distance)) {
						found = Rival{ theirs.spawnId, theirs.quest, theirs.player, distance, a_same };
					}
				};
				for (const auto& actor : run.actors) {
					if (open) {
						consider(actor.at, theirs.at, COLLIDE_RANGE, same && theirs.unique);
						if (theirs.now) {
							consider(actor.at, *theirs.now, COLLIDE_RANGE, same && theirs.unique);
						}
					}
					if (same && (theirs.unique || run.marks.empty())) {
						consider(actor.at, theirs.at, theirs.unique ? (std::numeric_limits<float>::max)() : SAME_SPOT, true);
					}
				}
				if (same && !theirs.unique && !run.marks.empty()) {
					// The same trigger, by our run's references (SAME_SPOT): any spawn of their run of it, the dead among them, was
					// made at its markers, which are ours too when the trigger is. A dead one counts only shared within
					// COLLIDE_RANGE of theirs (a run's actors are made at markers about a thousand units from its trigger): an
					// earlier run of the same quest that ended leaves its dead on the book (only those standing are shared on
					// plain), and its corpses at our trigger say nothing of their run now at another.
					for (const auto& one : a_theirs) {
						if (one.player != theirs.player || one.quest != theirs.quest || (one.over && !one.dead)) {
							continue;
						}
						if (one.dead && !RemoteEdits::Within(RemoteEdits::Distance(one.at, theirs.at), COLLIDE_RANGE)) {
							continue;
						}
						for (const auto& mark : run.marks) {
							consider(mark, one.at, SAME_SPOT, true);
						}
					}
				}
				if (!found || (best && found->distance >= best->distance)) {
					continue;
				}
				if (kept.empty()) {
					kept = Kept(a_theirs);
				}
				if (!kept[i]) {
					const auto wait = chainWaits.try_emplace(theirs.spawnId, a_now).first;
					if (a_now - wait->second < CHAIN_WAIT) {
						continue;
					}
				}
				best = found;
			}
			return best;
		}

		// Which friends' encounter spawns belong to a run that is kept, as our book has them (true by index): the runs (a
		// player's spawns of one quest) taken in the server's order, each kept unless an earlier kept run of another
		// player's collides with it (of a kind that collides, within COLLIDE_RANGE where each was shared or stands now, or a
		// named character's of the same quest anywhere in the place). A run not kept is to give way to that one in its own
		// game. Over spawns and those of no known number hold nothing.
		[[nodiscard]] static std::vector<bool> Kept(std::span<const Theirs> a_theirs)
		{
			struct FriendRun
			{
				std::uint32_t            player = 0, quest = 0;
				std::uint64_t            seq = 0;
				std::vector<std::size_t> spawns;
			};
			std::vector<FriendRun> runs;
			std::vector<std::size_t> runOf(a_theirs.size(), SIZE_MAX);
			for (std::size_t i = 0; i < a_theirs.size(); ++i) {
				const auto& theirs = a_theirs[i];
				if (theirs.over || theirs.quest == 0 || theirs.seq == 0) {
					continue;
				}
				auto found = std::ranges::find_if(runs, [&](const FriendRun& a_run) { return a_run.player == theirs.player && a_run.quest == theirs.quest; });
				if (found == runs.end()) {
					runs.push_back({ theirs.player, theirs.quest, theirs.seq, {} });
					found = runs.end() - 1;
				}
				found->seq = (std::min)(found->seq, theirs.seq);
				found->spawns.push_back(i);
				runOf[i] = static_cast<std::size_t>(found - runs.begin());
			}
			std::vector<std::size_t> order(runs.size());
			for (std::size_t r = 0; r < runs.size(); ++r) {
				order[r] = r;
			}
			std::ranges::sort(order, [&](std::size_t a_l, std::size_t a_r) { return runs[a_l].seq < runs[a_r].seq; });
			const auto collide = [&](const Theirs& a_one, const Theirs& a_other) {
				if (!MayCollide(a_one.kind, a_other.kind)) {
					return false;
				}
				const float range = a_one.quest == a_other.quest && (a_one.unique || a_other.unique) ? (std::numeric_limits<float>::max)() : COLLIDE_RANGE;
				const auto  within = [&](const Spot& a_l, const Spot& a_r) { return RemoteEdits::Within(RemoteEdits::Distance(a_l, a_r), range); };
				return within(a_one.at, a_other.at) || (a_one.now && within(*a_one.now, a_other.at)) || (a_other.now && within(a_one.at, *a_other.now)) ||
				       (a_one.now && a_other.now && within(*a_one.now, *a_other.now));
			};
			std::vector<bool> keptRun(runs.size(), true);
			for (std::size_t n = 0; n < order.size(); ++n) {
				const auto& later = runs[order[n]];
				for (std::size_t m = 0; m < n && keptRun[order[n]]; ++m) {
					const auto& earlier = runs[order[m]];
					if (!keptRun[order[m]] || earlier.player == later.player || earlier.seq == later.seq) {
						continue;
					}
					for (const auto l : later.spawns) {
						if (std::ranges::any_of(earlier.spawns, [&](std::size_t e) { return collide(a_theirs[l], a_theirs[e]); })) {
							keptRun[order[n]] = false;
							break;
						}
					}
				}
			}
			std::vector<bool> out(a_theirs.size(), true);
			for (std::size_t i = 0; i < a_theirs.size(); ++i) {
				if (runOf[i] != SIZE_MAX) {
					out[i] = keptRun[runOf[i]];
				}
			}
			return out;
		}

		// Stops past STOPPED_FOR are forgotten. Runs are kept until OursOver (the quest stopped running) or Clear.
		void Expire(Clock::time_point a_now)
		{
			std::erase_if(stopped, [&](const auto& a_entry) { return a_now - a_entry.second >= STOPPED_FOR; });
			std::erase_if(chainWaits, [&](const auto& a_entry) { return a_now - a_entry.second >= STOPPED_FOR; });
		}

		// Whether the book knows our run of a_quest.
		[[nodiscard]] bool Knows(std::uint32_t a_quest) const { return ours.contains(a_quest); }

		// Our runs kept through a link failure, or met running as we came back (Settle on a rejoin), and not stopped since:
		// the game judges each by the book's own record of it (RivalOf), once a second, besides as the scan looks at one of
		// its living actors. A run whose actors all died before the failure (its fight over) offers nothing afresh, so
		// none of it is granted in the new session and no look of the scan judges it: it stood beside the friend's run of
		// the same encounter rolled at its spot while we were out, which the server had granted first (the rig,
		// 2026-12-05: neither gave way). Judged so, it gives way to that run as a run with living actors does, its
		// corpses kept (KeepsCorpse), and the friend's game, which never heard of it again, keeps its run.
		[[nodiscard]] std::vector<std::uint32_t> Rejoined(Clock::time_point a_now) const
		{
			std::vector<std::uint32_t> out;
			for (const auto& [quest, run] : ours) {
				if (run.rejoined && !IsStopped(quest, a_now)) {
					out.push_back(quest);
				}
			}
			std::ranges::sort(out);
			return out;
		}

		// Whether our run of a_quest is a fight (an actor of it seen fighting or hostile), and whether an actor of it hurt
		// our player.
		[[nodiscard]] bool Fight(std::uint32_t a_quest) const
		{
			const auto it = ours.find(a_quest);
			return it != ours.end() && it->second.fight;
		}
		[[nodiscard]] bool Hurt(std::uint32_t a_quest) const
		{
			const auto it = ours.find(a_quest);
			return it != ours.end() && it->second.hurt;
		}

		// Whether our run of a_quest is settled: met already under way, never stopped.
		[[nodiscard]] bool Settled(std::uint32_t a_quest) const
		{
			const auto it = ours.find(a_quest);
			return it != ours.end() && it->second.settled;
		}

		// Where our run of a_quest was first seen (for the log), or nothing.
		[[nodiscard]] std::optional<Clock::time_point> StartedAt(std::uint32_t a_quest) const
		{
			const auto it = ours.find(a_quest);
			return it != ours.end() ? std::optional{ it->second.firstSeen } : std::nullopt;
		}

		// The quests of our runs (for the check that each still runs).
		[[nodiscard]] std::vector<std::uint32_t> Quests() const
		{
			std::vector<std::uint32_t> out;
			out.reserve(ours.size());
			for (const auto& [quest, run] : ours) {
				out.push_back(quest);
			}
			return out;
		}

		[[nodiscard]] std::size_t Size() const { return ours.size(); }

		// A load: what the book knew is of another world (Spawns settles what runs as it next looks). A session's end or a
		// link failure is none: LeftSession.
		void Clear()
		{
			ours.clear();
			stopped.clear();
			doomed.clear();
			left.reset();
			watching = false;
			holdUntil.reset();
			heard.reset();
			ran.reset();
			talkAt.reset();
			chainWaits.clear();
		}

	private:
		void Doom(std::uint32_t a_quest, std::uint32_t a_local)
		{
			if (!std::ranges::contains(doomed, a_local, &Doomed::local)) {
				doomed.push_back({ a_local, a_quest });
			}
		}

		struct Actor
		{
			std::uint32_t local = 0;
			Spot          at;  // where it first stood
		};
		struct Run
		{
			Clock::time_point            firstSeen{};
			bool                         settled = false;  // met already under way: never stopped
			bool                         fight = false;    // an actor of it seen fighting or hostile: FIGHT_STOP_WINDOW
			bool                         hurt = false;     // an actor of it hurt our player: never stopped
			std::optional<std::uint64_t> grant;            // the number of the first grant of one of its actors
			Kind                         kind = Kind::kUnknown;  // its quest's kind (KindOf)
			std::vector<Actor>           actors;
			std::vector<Spot>            marks;            // its trigger and markers (OursMarked): its spot
			bool                         marked = false;   // the game looked for them (OursMarked)
			Clock::duration              talked{};  // the time our player talked that the window didn't count (Talking), up to TALK_LIMIT
			bool                         rejoined = false;  // kept through a link failure or met as we came back (Settle): judged by the book too (Rejoined)
		};
		static Clock::duration WindowOf(const Run& a_run)
		{
			return a_run.fight ? Clock::duration{ FIGHT_STOP_WINDOW } : Clock::duration{ STOP_WINDOW };
		}
		std::unordered_map<std::uint32_t, Run>               ours;     // our encounter runs, by quest
		std::unordered_map<std::uint32_t, Clock::time_point> stopped;  // quests we stopped, and when
		std::vector<Doomed>                                  doomed;   // actors of stopped runs for the game to remove (TakeDoomed)
		std::uint64_t                                        seq = 0;
		std::optional<Clock::time_point>                     left;     // when contact with the session we left was lost (LeftSession), until we are back (Settle)
		std::optional<Clock::time_point>                     heard;      // the last packet of a session (Heard)
		bool                                                 watching = false;  // a session's world came up since the last load or leaving (Settle)
		std::optional<Clock::time_point>                     holdUntil;         // back from a link failure: no run gives way before (REJOIN_HOLD)
		std::optional<Clock::time_point>                     ran;               // our world's last frame in a session (Ran)
		std::optional<Clock::time_point>                     talkAt;            // our world's last frame with our player talking (Talking)
		std::unordered_map<std::uint32_t, Clock::time_point> chainWaits;        // friends' spawns of runs not kept, and since when our runs wait on them (RivalOf)
	};
}
