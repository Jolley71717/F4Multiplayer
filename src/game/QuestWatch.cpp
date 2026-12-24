#include "game/QuestWatch.h"

#include "game/ActorShake.h"
#include "game/DownRules.h"
#include "game/EnableParents.h"
#include "game/NpcSync.h"
#include "game/OurActs.h"
#include "game/QuestActors.h"
#include "game/SaveGuard.h"
#include "game/WorldSync.h"

#include <format>
#include <string>
#include <unordered_set>
#include <vector>

namespace QuestWatch
{
	namespace
	{
		// A watched quest as our game has it (its add-on loaded).
		struct Row
		{
			const Watched*                    watched = nullptr;
			std::uint32_t                     quest = 0;  // its form ID in our game
			std::array<std::uint32_t, EXTRAS> extras{};   // the extras' form IDs in our game (0: none)
			bool                              running = false;  // as of the last look
		};

		std::vector<Row>  rows;
		bool              resolved = false;
		Book              book;
		ActorShake::Book  shakes;
		std::unordered_set<std::uint32_t> boneless;  // said to have no bone to go by, until the next load
		Clock::time_point nextLook{};

		void Resolve()
		{
			if (resolved) {
				return;
			}
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!handler) {
				return;
			}
			resolved = true;
			for (const auto& watched : WATCHED) {
				const auto quest = handler->LookupFormID(watched.quest, watched.file);
				if (!quest) {
					continue;  // its add-on isn't loaded
				}
				Row row{ .watched = &watched, .quest = quest };
				for (std::size_t i = 0; i < EXTRAS; ++i) {
					if (watched.extras[i].id != 0) {
						row.extras[i] = handler->LookupFormID(watched.extras[i].id, watched.file);
					}
				}
				rows.push_back(row);
			}
			REX::INFO("QuestWatch: {} of {} watched quests are in this game (a quest's actors missing in one game are logged as they change, GitHub #865)", rows.size(), WATCHED.size());
		}

		// Who runs the NPC in a session: nobody (out of one, or not given yet), us, or a friend; and whether our game mirrors
		// it from theirs (its AI off, put where their game has it).
		std::string RunnerOf(std::uint32_t a_form)
		{
			const auto  session = NpcSync::SessionId(a_form);
			const auto  owner = session != 0 ? NpcSync::Owner(session) : 0;
			std::string out = owner == 0 ? "nobody" : owner == NpcSync::LocalPlayer() ? "us" : std::format("player {}", owner);
			if (session != 0 && NpcSync::Mirrored(session)) {
				out += ", mirrored here";
			}
			return out;
		}

		// What the line says of a reference that is there: its enable parent, cell and place, dead or not, its runner, and
		// what our mod last did to it.
		std::string Details(RE::TESObjectREFR* a_ref, Clock::time_point a_now)
		{
			const auto id = a_ref->GetFormID();
			std::string parentText = "none";
			if (!a_ref->IsDeleted()) {
				bool       opposite = false;
				const auto parent = EnableParents::ParentOf(a_ref, opposite);
				if (parent) {
					parentText = std::format("{:08X} {}{}", parent->GetFormID(), parent->IsDisabled() ? "off" : "on", opposite ? " (opposite)" : "");
				}
			}
			const auto cell = a_ref->GetParentCell();
			const auto actor = a_ref->As<RE::Actor>();
			return std::format("parent={} cell={:08X}{} at ({:.0f},{:.0f},{:.0f}) dead={} runner={}; ours: {}", parentText, cell ? cell->GetFormID() : 0,
				cell && cell->IsAttached() ? " (loaded)" : "", a_ref->data.location.x, a_ref->data.location.y, a_ref->data.location.z, actor && actor->IsDead(false), RunnerOf(id), OurActs::DescribeLast(id, a_now));
		}

		void Write(Say a_say, State a_state, const std::string& a_line)
		{
			const auto last = a_say == Say::kLogLast ? " (its last line until the next load)" : "";
			if (Missing(a_state)) {
				REX::WARN("{}{}", a_line, last);
			} else {
				REX::INFO("{}{}", a_line, last);
			}
		}

		// One alias's (or extra's) look: a_ref what it holds (null: nothing), a_what how the slot is named in the line.
		void LookAt(const Row& a_row, std::uint32_t a_slot, const std::string& a_what, RE::TESObjectREFR* a_ref, std::uint32_t a_absent, Clock::time_point a_now)
		{
			State state = State::kAway;
			if (a_ref) {
				const auto cell = a_ref->GetParentCell();
				state = Judge({ .filled = true, .deleted = a_ref->IsDeleted(), .disabled = a_ref->IsDisabled(), .has3D = a_ref->Get3D() != nullptr,
					.cellAttached = cell && cell->IsAttached() });
			} else if (a_absent == 0) {
				state = State::kEmpty;  // an alias that holds nothing (an extra not in memory is only not loaded)
			}
			const auto ref = a_ref ? a_ref->GetFormID() : a_absent;
			const auto say = book.Look(KeyOf(a_row.quest, a_slot), ReadingOf(state, ref), a_now);
			if (say == Say::kNothing) {
				return;
			}
			auto line = std::format("QuestWatch: {} {:08X} {}: ", a_row.watched->edid, a_row.quest, a_what);
			if (a_ref) {
				line += std::format("{:08X} {}; {}", ref, Name(state), Details(a_ref, a_now));
			} else if (state == State::kEmpty) {
				line += std::format("empty; the quest: {}", OurActs::DescribeLast(a_row.quest, a_now));
			} else {
				line += std::format("{:08X} not loaded (not in memory); ours: {}", ref, OurActs::DescribeLast(ref, a_now));
			}
			Write(say, state, line);
		}

		// (a signed field of 4 bits: kFireSighted, 8, would read -8)
		bool Fires(const RE::ActorState& a_state)
		{
			const auto gun = static_cast<std::uint32_t>(a_state.gunState) & 0xF;
			return gun == static_cast<std::uint32_t>(RE::GUN_STATE::kFire) || gun == static_cast<std::uint32_t>(RE::GUN_STATE::kFireSighted);
		}

		// The bone a body hangs on; null for a skeleton with neither.
		RE::NiAVObject* BodyBone(RE::NiAVObject* a_root)
		{
			static const RE::BSFixedString COM{ "COM" };
			static const RE::BSFixedString PELVIS{ "Pelvis" };
			const auto                     com = a_root->GetObjectByName(COM);
			return com ? com : a_root->GetObjectByName(PELVIS);
		}

		// One frame of the row's references that are up, or down and getting up again, with their 3D in: what throws one about
		// (ActorShake.h). A corpse lies where its physics leaves it, and is nobody's to run.
		void WatchShakes(const Row& a_row, Clock::time_point a_now)
		{
			for (std::size_t i = 0; i < EXTRAS; ++i) {
				const auto ref = a_row.extras[i] ? SaveGuard::LookUp(a_row.extras[i]) : nullptr;
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				const auto root = actor && !actor->IsDeleted() && !actor->IsDisabled() ? actor->Get3D() : nullptr;
				if (!root) {
					continue;
				}
				const auto& state = static_cast<const RE::ActorState&>(*actor);
				const auto  life = static_cast<std::int32_t>(state.lifeState);
				if (actor->IsDead(false) && !DownRules::IsDownState(life)) {
					continue;
				}
				const auto  id = actor->GetFormID();
				const auto  session = NpcSync::SessionId(id);
				const auto& at = actor->data.location;
				const auto& middle = root->worldBound.center;
				const auto  bone = BodyBone(root);
				if (!bone && boneless.insert(id).second) {
					REX::INFO("QuestWatch: {} '{}' {:08X} has neither a COM nor a Pelvis bone: whether its body is off its place isn't judged", a_row.watched->edid, a_row.watched->extras[i].label, id);
				}
				const auto body = bone ? bone->world.translate : RE::NiPoint3{};
				const auto report = shakes.Frame(id,
					{ .place = { at.x, at.y, at.z },
						 .body = { body.x, body.y, body.z },
						 .drawn = { middle.x, middle.y, middle.z },
						 .bone = bone != nullptr,
						 .root = reinterpret_cast<std::uintptr_t>(root),
						 .runner = session != 0 ? NpcSync::Owner(session) : 0,
						 .mirrored = session != 0 && NpcSync::Mirrored(session),
						 .down = life != 0,
						 .knocked = static_cast<std::uint32_t>(state.knockState) != 0,
						 .beaten = life == DownRules::LIFE_ESSENTIAL_DOWN,
						 .firing = Fires(state) },
					a_now);
				if (!report) {
					continue;
				}
				const auto& counts = report->counts;
				const auto  scene = actor->GetCurrentScene();
				const auto  line = std::format(
					"QuestWatch: {} '{}' {:08X} moves: {}. {} frames, jumps={} (back={}, longest {:.0f}), runner changes={}, mirror changes={}, 3D made again={}, falls={}, down or knocked frames={}, "
					"body off frames={} (its bone's farthest {:.0f}, the middle of all drawn {:.0f}), firing frames={}, not finite={}, scene={:08X}; {}{}",
					a_row.watched->edid, a_row.watched->extras[i].label, id, ActorShake::Name(report->kind), counts.frames, counts.jumps, counts.back, counts.longest, counts.runners, counts.mirrors,
					counts.rebuilt, counts.falls, counts.knocked, counts.bodyOff, counts.farthest, counts.farthestDrawn, counts.firing, counts.notFinite, scene ? scene->GetFormID() : 0, Details(actor, a_now),
					report->last ? " (its last such line until the next load)" : "");
				if (report->kind == ActorShake::Kind::kSteady) {
					REX::INFO("{}", line);
				} else {
					REX::WARN("{}", line);
				}
			}
		}

		// Whether the quest runs.
		bool LookAt(const Row& a_row, Clock::time_point a_now)
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_row.quest);
			if (!quest) {
				return false;
			}
			const bool running = (quest->data.flags & QuestActors::QUEST_RUNNING) != 0;
			const auto stage = static_cast<std::uint32_t>(quest->currentStage);
			if (const auto say = book.Look(KeyOf(a_row.quest, QUEST_SLOT), QuestReading(running, stage), a_now); say != Say::kNothing) {
				Write(say, State::kFine, std::format("QuestWatch: {} {:08X} {}, stage {}; ours: {}", a_row.watched->edid, a_row.quest, running ? "runs" : "does not run", stage,
										   OurActs::DescribeLast(a_row.quest, a_now)));
			}
			if (!running) {
				return false;
			}
			for (const auto alias : quest->aliases) {
				const char* type = alias ? alias->QType().c_str() : nullptr;
				if (!type || QuestActors::KindOf(type) != QuestActors::AliasKind::kRef) {
					continue;  // a location, or a collection (not read here)
				}
				const auto held = quest->GetAliasedRef(alias->aliasID).get();
				if (held && held->IsPlayerRef()) {
					continue;
				}
				const char* aliasText = alias->aliasName.c_str();
				LookAt(a_row, alias->aliasID, std::format("alias {} '{}'", alias->aliasID, aliasText ? aliasText : ""), held.get(), 0, a_now);
			}
			for (std::size_t i = 0; i < EXTRAS; ++i) {
				if (const auto id = a_row.extras[i]) {
					LookAt(a_row, EXTRA_SLOT + static_cast<std::uint32_t>(i), std::format("ref '{}'", a_row.watched->extras[i].label), SaveGuard::LookUp(id), id, a_now);
				}
			}
			return true;
		}
	}

	void Frame()
	{
		const auto now = Clock::now();
		if (!WorldSync::InWorld()) {
			return;
		}
		for (const auto& row : rows) {
			if (row.running) {
				WatchShakes(row, now);
			}
		}
		if (now < nextLook) {
			return;
		}
		nextLook = now + SCAN_EVERY;
		Resolve();
		for (auto& row : rows) {
			row.running = LookAt(row, now);
		}
	}

	void OnGameLoaded()
	{
		book.Forget();
		shakes.Forget();
		boneless.clear();
		for (auto& row : rows) {
			row.running = false;
		}
		nextLook = {};
	}
}
