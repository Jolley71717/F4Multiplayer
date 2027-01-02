#include "game/ChoiceAsk.h"

#include "MainThread.h"
#include "Text.h"
#include "game/ConsoleQueue.h"
#include "game/Hud.h"
#include "game/QuestStageLayout.h"
#include "game/QuestSync.h"
#include "game/RemotePlayers.h"
#include "game/ScriptNames.h"
#include "game/Story.h"
#include "game/StoryNatives.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>

// The game's side of ChoiceAsk.h: the scripts' calls come from StoryNatives.cpp and the box from StageBoxes.cpp, both watched
// there already; nothing of the engine is hooked here.
//
// The box: Message.Show (+1114F30, ID 2252172) queues it with a callback object of its own that keeps the VM and the script's
// stack, and a press runs that one (+1115AD0, ID 2252177), which wakes the script with the button's number. So the callback in
// the queued box's data is exchanged for ours, which keeps the game's and hands it the button, the first one once it is known.
namespace ChoiceAsk
{
	namespace
	{
		constexpr std::uint32_t    RUNS = 1;  // TESQuest's flags
		constexpr std::uint32_t    BOARDING_BOX = 0x00219C20;   // the vertibird's warning before Mass Fusion, Fallout4.esm
		constexpr std::uint32_t    BOARDED = 0x001B2CE2;        // the global its script sets as the player gets in
		constexpr std::string_view BOARDING_SCRIPT = "BoS303WarningScript.";
		constexpr std::uint8_t     BROTHERHOOD = 1;
		constexpr auto             LOOK_EVERY = std::chrono::milliseconds(250);  // while nothing waits

		using Theirs = RE::BSTSmartPointer<RE::IMessageBoxCallback>;

		Asker                                                 asker;
		std::vector<std::vector<std::uint8_t>>                outgoing;
		std::map<std::uint32_t, Theirs>                       boxes;  // pressed and waiting for an answer, by our number
		std::uint32_t                                         lastBox = 0;
		bool                                                  linked = false;
		bool                                                  loading = false;  // from Loading to Loaded
		std::array<std::optional<decltype(Facts::done)>, CHOICES.size()> lastDone;  // for the log
		Clock::time_point                                     nextLook{};
		bool                                                  saidUnwatched = false;

		std::atomic<bool> boardingAsks{ false };  // Facts::asks of Mass Fusion, for the threads scripts and menus run on

		CalledElsewhere elsewhere;

		std::mutex          pressedLock;
		std::vector<Theirs> pressed;    // the first button of a box of ours, until Frame takes it
		std::uint32_t       world = 0;  // counts the loads: a box from before one is nobody's

		// The game's callback of a script's box, as Message.Show makes it (+1114F30, 0x20 bytes). CommonLibF4 has only its vtable.
		struct ScriptsCallback
		{
			std::uintptr_t vtable;    // 00
			std::uint32_t  refCount;  // 08
			std::uint32_t  pad0C;     // 0C
			std::uint32_t  stack;     // 10
			std::uint32_t  pad14;     // 14
			void*          vm;        // 18
		};
		static_assert(sizeof(ScriptsCallback) == 0x20);
		static_assert(offsetof(ScriptsCallback, stack) == 0x10);

		class Press final : public RE::IMessageBoxCallback
		{
		public:
			Press(Theirs a_theirs, std::uint32_t a_world) :
				theirs(std::move(a_theirs)), of(a_world)
			{}

			void operator()(std::uint8_t a_button) override
			{
				if (a_button == 0 && boardingAsks.load(std::memory_order_relaxed)) {
					const std::lock_guard l{ pressedLock };
					if (of == world && theirs) {
						pressed.push_back(std::move(theirs));
					}
					return;
				}
				{
					const std::lock_guard l{ pressedLock };
					if (of != world) {
						return;
					}
				}
				if (theirs) {
					(*theirs)(a_button);
				}
			}

		private:
			Theirs        theirs;
			std::uint32_t of;
		};

		// The list's quests in our load order: made once, as the first script calls for a stage or the first session looks, with every
		// plugin long loaded. Any thread.
		const StoryChoices::Numbers& Ours()
		{
			static const auto numbers = StoryChoices::Numbers::Of([](std::string_view a_name) -> std::optional<std::uint8_t> {
				const auto handler = RE::TESDataHandler::GetSingleton();
				const auto form = handler ? handler->LookupFormID(0x800, a_name) : 0;
				return form != 0 && form >> 24 < 0xFE ? std::optional{ static_cast<std::uint8_t>(form >> 24) } : std::nullopt;
			});
			return numbers;
		}

		RE::TESQuest* QuestOf(std::uint32_t a_listed)
		{
			const auto form = Ours().Form(a_listed);
			return form ? RE::TESForm::GetFormByID<RE::TESQuest>(*form) : nullptr;
		}

		std::optional<StoryChoices::Place> PlaceOf(std::uint32_t a_quest, std::uint32_t a_stage)
		{
			const auto listed = Ours().Listed(a_quest);
			return listed ? StoryChoices::Find(*listed, a_stage) : std::nullopt;
		}

		AllFacts FactsNow()
		{
			AllFacts   all;
			const bool inWorld = !loading && WorldSync::InWorld();
			const bool others = linked && Story::Shared() && RemotePlayers::Any() && inWorld;
			for (std::uint8_t c = 0; c < all.size(); ++c) {
				auto& facts = all[c];
				facts.asks = others;
				for (std::uint8_t s = 0; s < CHOICES[c].sides.size(); ++s) {
					for (const auto& stage : CHOICES[c].sides[s].stages) {
						const auto quest = QuestOf(stage.quest);  // none without its add-on: never asked about
						facts.asks = facts.asks && quest && QuestSync::SharesHere(quest);
						facts.done[s] = facts.done[s] || (quest && QuestStageLayout::IsStageDone(quest, stage.stage));
					}
				}
				facts.alone = inWorld && !facts.asks;
			}
			// The vertibird's side is under way from the boarding until its stage comes, as long as its quest runs.
			auto&      fusion = all[StoryChoices::kMassFusion];
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(StoryChoices::BOS_MASS_FUSION);
			const auto boarded = RE::TESForm::GetFormByID<RE::TESGlobal>(BOARDED);
			fusion.aboard = !fusion.done[BROTHERHOOD] && quest && (quest->data.flags & RUNS) != 0 && boarded && boarded->value == 1.0f;
			return all;
		}

		void Wake(std::uint32_t a_stack, bool a_set)
		{
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!vm) {
				return;
			}
			RE::BSScript::Variable answer;
			answer = a_set;
			vm->ReturnFromLatent(a_stack, answer);
		}

		void Do(const Act& a_act)
		{
			const auto& who = a_act.who;
			switch (who.what) {
			case Waits::What::kScript:
				if (a_act.what == Act::Do::kGo) {
					REX::INFO("ChoiceAsk: {:08X} stage {}: the call is made now", who.quest, who.stage);
					StoryNatives::LetGo({ who.quest, who.id, who.stage }, true);
				} else {
					REX::INFO("ChoiceAsk: {:08X} stage {}: {}", who.quest, who.stage, a_act.what == Act::Do::kNo ? "refused, its script is told so" : "a save comes, its script goes on and the ask without it");
					Wake(who.id, a_act.what == Act::Do::kLeave);
				}
				break;
			case Waits::What::kBox:
				if (const auto it = boxes.find(who.id); it != boxes.end()) {
					const auto theirs = std::move(it->second);
					boxes.erase(it);
					REX::INFO("ChoiceAsk: the boarding box is answered {}", a_act.what == Act::Do::kGo ? "yes" : "no");
					(*theirs)(a_act.what == Act::Do::kGo ? std::uint8_t{ 0 } : std::uint8_t{ 1 });
				}
				break;
			case Waits::What::kOurs:
				if (a_act.what == Act::Do::kGo) {
					REX::INFO("ChoiceAsk: {:08X} stage {} is set by us: its script doesn't wait for it any more", who.quest, who.stage);
					ConsoleQueue::Run(std::format("setstage {:08X} {}", who.quest, who.stage));
				}
				break;
			}
		}

		// What a side is, for the player.
		std::string_view WhatOf(std::uint8_t a_choice, std::uint8_t a_side)
		{
			if (a_choice == StoryChoices::kMassFusion) {
				return a_side == BROTHERHOOD ? "choice.fusion_brotherhood" : "choice.fusion_institute";
			}
			if (a_choice != StoryChoices::kCabotHouse) {
				return "choice.experiment";
			}
			return a_side == 0 ? "choice.lorenzo_killed" : "choice.lorenzo_freed";
		}

		void Carry(const Out& a_out)
		{
			for (const auto& ask : a_out.send) {
				REX::INFO("ChoiceAsk: {}", ask.side == NO_SIDE ? std::format("story choice {} is given back", ask.choice) : std::format("asks (#{}) for side {} of story choice {}", ask.number, ask.side, ask.choice));
				outgoing.push_back(Protocol::Encode(ask));
			}
			for (const auto& line : a_out.log) {
				REX::INFO("ChoiceAsk: {}", line);
			}
			for (const auto& told : a_out.told) {
				const auto name = told.playerId != 0 ? RemotePlayers::NameOf(told.playerId) : std::string{};
				const auto what = Text::Get(WhatOf(told.choice, told.side));
				Hud::Notify(name.empty() ? Text::Format("choice.made", { { "what", what } }) : Text::Format("choice.made_by", { { "player", name }, { "what", what } }));
			}
			for (const auto& act : a_out.acts) {
				Do(act);
			}
		}

		// A script's call for a stage of the list, on the main thread.
		Gate Ask(const StoryChoices::Place& a_place, std::uint32_t a_quest, std::uint16_t a_stage, std::uint32_t a_stack, const std::string& a_by)
		{
			Out        out;
			const auto gate = asker.OnStage(a_place, { .id = a_stack, .quest = a_quest, .stage = a_stage }, FactsNow()[a_place.choice], Clock::now(), out);
			REX::INFO("ChoiceAsk: {:08X} stage {} is called for by {}: {}", a_quest, a_stage, a_by.empty() ? "a script that can't be told" : a_by, Words(gate));
			Carry(out);
			return gate;
		}

		// The calls that came on another thread: their scripts sleep, so each is made or answered here.
		void Decide(const std::vector<CalledElsewhere::Call>& a_calls)
		{
			for (const auto& call : a_calls) {
				const auto place = PlaceOf(call.quest, call.stage);
				const auto gate = place ? Ask(*place, call.quest, call.stage, call.stack, call.by) : Gate::kAlone;
				if (Goes(gate)) {
					StoryNatives::LetGo({ call.quest, call.stack, call.stage }, true);
				} else if (gate == Gate::kRefused) {
					Wake(call.stack, false);
				}
			}
		}

		std::vector<Theirs> TakePressed()
		{
			const std::lock_guard l{ pressedLock };
			return std::exchange(pressed, {});
		}
	}

	bool Lists(std::uint32_t a_quest, std::uint32_t a_stage) { return PlaceOf(a_quest, a_stage).has_value(); }

	Verdict StageCalled(std::uint32_t a_quest, std::uint16_t a_stage, std::uint32_t a_stack, const std::string& a_by)
	{
		const auto place = PlaceOf(a_quest, a_stage);
		if (!place) {
			return Verdict::kCall;
		}
		if (!MainThread::IsMain()) {
			return place->asked != StoryChoices::Stage::Asked::kReported && elsewhere.Keep(place->choice, { a_quest, a_stage, a_stack, a_by }) ? Verdict::kHeld : Verdict::kCall;
		}
		const auto gate = Ask(*place, a_quest, a_stage, a_stack, a_by);
		return Goes(gate) ? Verdict::kCall : gate == Gate::kRefused ? Verdict::kRefused : Verdict::kHeld;
	}

	void FriendStage(std::uint32_t a_quest, std::uint16_t a_stage)
	{
		if (const auto place = PlaceOf(a_quest, a_stage)) {
			REX::INFO("ChoiceAsk: {:08X} stage {} is set here for a friend", a_quest, a_stage);
			asker.FriendSets(*place, Clock::now());
		}
	}

	bool WrapsBox(std::uint32_t a_message, std::string_view a_script)
	{
		return a_message == BOARDING_BOX && a_script.size() > BOARDING_SCRIPT.size() && ScriptNames::Same(a_script.substr(0, BOARDING_SCRIPT.size()), BOARDING_SCRIPT) &&
		       boardingAsks.load(std::memory_order_relaxed) && Hud::IsSettled();
	}

	void WrapBox(std::uint32_t a_stack)
	{
		bool wrapped = false;
		if (const auto manager = RE::MessageMenuManager::GetSingleton()) {
			std::uint32_t now = 0;
			{
				const std::lock_guard l{ pressedLock };
				now = world;
			}
			RE::BSAutoReadLock l{ manager->messageRWLock };  // the list is only read, and the one box changed is this script's own
			const auto         callbackOf = [&](std::size_t a_index) -> const ScriptsCallback* {
				const auto box = manager->messages[static_cast<std::uint32_t>(a_index)];
				return box ? reinterpret_cast<const ScriptsCallback*>(box->callback.get()) : nullptr;
			};
			const auto ours = BoxOf(
				manager->messages.size(), RE::VTABLE::GameScript____ScriptMessageBoxCallback[0].address(), a_stack,
				[&](std::size_t a_index) {
					const auto callback = callbackOf(a_index);
					return callback ? callback->vtable : 0;
				},
				[&](std::size_t a_index) { return callbackOf(a_index)->stack; });
			if (ours) {
				const auto box = manager->messages[static_cast<std::uint32_t>(*ours)];
				box->callback = RE::BSTSmartPointer<RE::IMessageBoxCallback>{ new Press(box->callback, now) };
				wrapped = true;
			}
		}
		if (wrapped) {
			REX::INFO("ChoiceAsk: the boarding box is shown: its yes waits for the server");
		} else {
			REX::WARN("ChoiceAsk: the boarding box could not be told among the game's: it works as in a game alone");
		}
	}

	void OnAnswer(const ChoiceAnswer& a_answer)
	{
		REX::INFO("ChoiceAsk: answer #{} for story choice {}: {}", a_answer.number, a_answer.choice, a_answer.side == NO_SIDE ? std::string{ "open" } : std::format("side {}, player {}", a_answer.side, a_answer.playerId));
		Out out;
		asker.OnAnswer(a_answer, FactsNow(), Clock::now(), out);
		Carry(out);
	}

	void Frame(bool a_inSession)
	{
		linked = a_inSession;
		Decide(elsewhere.Take());
		auto       ours = TakePressed();
		const auto now = Clock::now();
		if (!linked) {
			boardingAsks = false;
			for (const auto& theirs : ours) {  // pressed as the link went
				(*theirs)(0);
			}
			if (asker.Keeps() && now >= nextLook) {
				nextLook = now + LOOK_EVERY;
				Out out;
				asker.Frame(FactsNow(), now, out);
				Carry(out);
			}
			return;
		}
		if (ours.empty() && asker.Waiting() == 0 && now < nextLook) {
			return;
		}
		nextLook = now + LOOK_EVERY;
		const auto all = FactsNow();
		for (std::uint8_t c = 0; c < all.size(); ++c) {
			if (lastDone[c] && *lastDone[c] != all[c].done) {
				std::string sides;
				for (std::uint8_t s = 0; s < CHOICES[c].sides.size(); ++s) {
					sides += std::format("{}side {} {}", s == 0 ? "" : ", ", s, all[c].done[s]);
				}
				REX::INFO("ChoiceAsk: story choice {}: done here now: {}", c, sides);
			}
			lastDone[c] = all[c].done;
		}
		boardingAsks = all[StoryChoices::kMassFusion].asks;
		std::uint32_t open = 0;
		for (std::uint8_t c = 0; c < all.size(); ++c) {
			open |= CouldAsk(c, all[c]) ? 1u << c : 0u;
		}
		elsewhere.Open(open);
		// Without the watch (a script type not linked yet, or another plugin's hook in its place) a stage's call isn't seen: it goes on
		// as the game has it, unasked.
		if (open != 0) {
			if (!StoryNatives::KeepStages() && !std::exchange(saidUnwatched, true)) {
				REX::WARN("ChoiceAsk: the scripts' calls for a stage aren't watched now: story choices are made unasked until they are");
			}
		}
		Out out;
		for (auto& theirs : ours) {
			const auto number = ++lastBox;
			const auto gate = asker.OnBox(StoryChoices::kMassFusion, BROTHERHOOD, number, all[StoryChoices::kMassFusion], now, out);
			REX::INFO("ChoiceAsk: yes pressed in the boarding box: {}", Words(gate));
			if (Goes(gate) || gate == Gate::kRefused) {
				(*theirs)(Goes(gate) ? std::uint8_t{ 0 } : std::uint8_t{ 1 });
			} else {
				boxes.emplace(number, std::move(theirs));
			}
		}
		asker.Frame(all, now, out);
		Carry(out);
	}

	void LinkLost()
	{
		linked = false;
		boardingAsks = false;
		Decide(elsewhere.Shut());
		Out out;
		asker.LinkLost(out);
		Carry(out);
		outgoing.clear();
	}

	void SessionOver()
	{
		linked = false;
		boardingAsks = false;
		Decide(elsewhere.Shut());
		Out out;
		asker.SessionOver(out);
		Carry(out);
		outgoing.clear();
		lastDone = {};
	}

	void BeforeSave()
	{
		for (const auto& theirs : TakePressed()) {  // not asked yet: its own no
			(*theirs)(1);
		}
		Decide(elsewhere.Shut());  // and none comes in behind it: until the next look a call goes on as the game has it
		Out out;
		asker.BeforeSave(MainThread::IsMain(), Clock::now(), out);
		Carry(out);
		// The game marks the stage done within the call (TESQuest::SetStage +66B550, ID 2207743, by +683340, ID 2208063).
		for (const auto& act : out.acts) {
			if (act.what == Act::Do::kGo && act.who.what == Waits::What::kScript) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(act.who.quest);
				if (quest && QuestStageLayout::IsStageDone(quest, act.who.stage)) {
					REX::INFO("ChoiceAsk: {:08X} stage {} is done as the save comes", act.who.quest, act.who.stage);
				} else {
					REX::WARN("ChoiceAsk: {:08X} stage {} isn't done as the save comes: the save lacks it", act.who.quest, act.who.stage);
				}
			}
		}
	}

	void Loading()
	{
		loading = true;
		boardingAsks = false;
		asker.Loading();
		(void)elsewhere.Shut();  // never called: their scripts are the old world's
		outgoing.clear();
		lastDone = {};
		std::vector<Theirs> gone;
		{
			const std::lock_guard l{ pressedLock };
			++world;
			gone = std::exchange(pressed, {});
		}
		boxes.clear();  // let go of, never called: their scripts are the old world's
	}

	void Loaded() { loading = false; }

	std::vector<std::vector<std::uint8_t>> TakeOutgoing() { return std::exchange(outgoing, {}); }
}
