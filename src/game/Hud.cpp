#include "game/Hud.h"

#include "HangWatch.h"
#include "game/NoticeHold.h"
#include "game/SaveLoadHold.h"

namespace Hud
{
	namespace
	{
		using Clock = UiHold::Clock;

		// The one guard (UiHold): the loading screen's events and the load's end go in here, and every UI write
		// asks it. The save or load itself, from its start to its end, it reads from the save/load hold (main.cpp),
		// which begins before the loading screen's event comes.
		UiHold::Guard guard{ SaveLoadHold::Global() };
		// Messages wait here for the HUD's own update (OnHudAdvance). Our frame task runs on the game's job threads,
		// twice a frame, while the main thread draws the HUD: a message written from there raced the HUD's own text
		// layout (the crashes in Scaleform's TreeText with no plugin frame).
		UiHold::Queue queue;

		class MenuWatcher :
			public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (a_event.menuName == "LoadingMenu"sv) {
					guard.LoadingScreen(a_event.opening, Clock::now());
					HangWatch::SetLoading(a_event.opening);
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		MenuWatcher watcher;

		// The sound a notice plays: none, as the game's own notices (Papyrus Debug.Notification, the XP and quest
		// lines) ask for it: a null name. The HUD hands the name to UIUtils::PlayMenuSound (ID 2249707, 1.11.240: +1086570)
		// when the notice shows, which looks it up among the sounds' editor IDs by a hash of the name (that lookup: ID
		// 2214760, +828B60). A null name is never
		// looked up, but "" is: its hash is 0, the key of any sound whose editor ID was set empty (a mod's record, or an
		// editor-ID loader), and that sound played on the player, unstopped. A looping one (a generator's hum, rushing
		// water) stacked with each notice until a load. The HUD's own update (HUDMessages, its slot 4 at +9D2310) shows the
		// next message through +9D2730, which passes the message's sound to PlayMenuSound as it is, null included; the
		// message's movie clip (HUDMenu.swf's HUDMessageItem) plays nothing. So a notice is silent, however many come at
		// once: ClickWatch doesn't count them (a friend downed and helped up a few times in a row read as a repeating
		// sound). Tests (NoticeSoundTests) keep every notice on this null name.
		constexpr const char* NOTICE_SOUND = nullptr;

		void Show(const std::string& a_clean)
		{
			RE::SendHUDMessage::ShowHUDMessage(a_clean.c_str(), NOTICE_SOUND, false, false);
		}

		// The notice to be read (NotifyToRead), those withdrawn (Withdraw), those given in turn, and the lock on them.
		std::mutex            holdLock;
		NoticeHold::Hold      hold;
		NoticeHold::Withdrawn withdrawn;
		NoticeHold::InTurn    inTurn;

		using GValue = Scaleform::GFx::Value;

		bool Flag(const GValue& a_object, const char* a_name)
		{
			GValue value;
			return a_object.GetMember(a_name, &value) && value.IsBoolean() && value.GetBoolean();
		}

		int Number(const GValue& a_value)
		{
			return a_value.GetType() == GValue::ValueType::kInt ? a_value.GetInt() : a_value.GetType() == GValue::ValueType::kUInt ? static_cast<int>(a_value.GetUInt()) : a_value.IsNumber() ? static_cast<int>(a_value.GetNumber()) : 0;
		}

		// HUDMenu.swf's Messages, the notices' part of the HUD. False when the HUD has none (a movie of another make).
		bool MessagesOf(RE::IMenu* a_hud, GValue& a_messages)
		{
			const auto movie = a_hud->uiMovie.get();
			return movie && movie->GetVariable(&a_messages, "root.HUDNotificationsGroup_mc.Messages_mc") && a_messages.IsDisplayObject();
		}

		// Calls a_look(item, text, messages) for each notice on the HUD until it says true. HUDMenu.swf's Messages keeps a HUDMessageItem
		// child for each notice shown, a new one each time: its data.messageText is the text the engine gave it (+9D2730, ID
		// 2220631). False when the HUD has no such movie (one of another make).
		template <class Look>
		bool EachNotice(RE::IMenu* a_hud, Look&& a_look)
		{
			GValue messages;
			if (!MessagesOf(a_hud, messages)) {
				return false;
			}
			GValue children;
			if (messages.GetMember("numChildren", &children)) {
				const int count = Number(children);
				for (int i = 0; i < count; ++i) {
					const GValue arg{ static_cast<double>(i) };
					GValue       item;
					GValue       data;
					GValue       text;
					if (messages.Invoke("getChildAt", &item, &arg, 1) && item.IsDisplayObject() && item.GetMember("data", &data) && data.IsObject() &&
						data.GetMember("messageText", &text) && text.IsString() && a_look(item, text.GetString(), messages)) {
						break;
					}
				}
			}
			return true;
		}

		// Hides the withdrawn notices, and sends each to its end when it may go there. Every update, as the clip shows itself
		// when it first draws its text and when it starts to fade in.
		void HideWithdrawn(RE::IMenu* a_hud)
		{
			std::scoped_lock l{ holdLock };
			if (withdrawn.Any(NoticeHold::Clock::now())) {
				EachNotice(a_hud, [](GValue& a_item, const char* a_text, const GValue& a_messages) {
					if (withdrawn.Hides(a_text)) {
						a_item.SetMember("visible", GValue{ false });
						GValue frame;
						GValue shown;
						a_messages.GetMember("ShownCount", &shown);
						if (a_item.GetMember("currentFrame", &frame) &&
							NoticeHold::MayEnd(Flag(a_item, "fadeInStarted"), Flag(a_item, "fadeOutStarted"), Flag(a_messages, "CanAddMessage"), Number(shown), Number(frame))) {
							const GValue end{ static_cast<double>(NoticeHold::END_FRAME) };
							const bool   done = a_item.Invoke("gotoAndPlay", nullptr, &end, 1);
							REX::INFO("Hud: a withdrawn notice's clip is sent from frame {} to its end{}", Number(frame), done ? "" : ", but did not go");
						}
					}
					return false;
				});
			}
		}

		// Gives the HUD the next of the notices shown in turn, when it is due.
		void GiveNextInTurn(RE::IMenu* a_hud)
		{
			std::scoped_lock l{ holdLock };
			if (inTurn.Idle()) {
				return;
			}
			bool there = false;
			if (!inTurn.Given().empty()) {
				EachNotice(a_hud, [&](GValue& a_item, const char* a_text, const GValue&) {
					there = inTurn.Given() == a_text && !Flag(a_item, "fullyFadedOut");
					return there;
				});
			}
			GValue     messages;
			GValue     shown;
			const bool known = MessagesOf(a_hud, messages) && messages.GetMember("ShownCount", &shown);
			const bool free = queue.Size() == 0 && (!known || Number(shown) == 0);
			if (const auto next = inTurn.Next(NoticeHold::Clock::now(), there, free)) {
				queue.Push(*next, true);
			}
		}

		// Stops the notice to be read before it fades, and plays it on. Its clip's fadeOutStarted is set as it goes to its
		// "FadeOut" part (still at full strength there). A HUD movie of another make without them leaves the notice as short
		// as any.
		void HoldNotice(RE::IMenu* a_hud)
		{
			std::scoped_lock l{ holdLock };
			if (hold.Text().empty()) {
				return;
			}
			GValue item;
			bool   there = false;
			if (!EachNotice(a_hud, [&](GValue& a_item, const char* a_text, const GValue&) {
					there = hold.Text() == a_text && !Flag(a_item, "fullyFadedOut");
					if (there) {
						item = a_item;
					}
					return there;
				})) {
				return;
			}
			switch (hold.Update(NoticeHold::Clock::now(), there, there && Flag(item, "fadeOutStarted"))) {
			case NoticeHold::Step::kStop:
				{
					const GValue label{ "FadeOut" };  // its first frame, however far a slow frame took it
					const bool   done = item.Invoke("gotoAndStop", nullptr, &label, 1);
					REX::INFO("Hud: a notice to be read is held on the HUD{}", done ? "" : ", but its clip did not stop");
				}
				break;
			case NoticeHold::Step::kPlay:
				item.Invoke("play", nullptr, nullptr, 0);
				REX::INFO("Hud: the notice to be read was held its time and plays on");
				break;
			default:
				break;
			}
		}
	}

	bool LoadingScreenUp()
	{
		return guard.LoadingScreenUp(Clock::now());
	}

	void OnGameLoaded()
	{
		guard.GameLoaded(Clock::now());
	}

	bool IsSettled()
	{
		return guard.Settled(Clock::now());
	}

	UiHold::Hold Holding()
	{
		return guard.Why(Clock::now());
	}

	void Install()
	{
		if (const auto ui = RE::UI::GetSingleton()) {
			ui->RegisterSink<RE::MenuOpenCloseEvent>(&watcher);
		}
	}

	void ShowNext()
	{
		if (const auto message = queue.Pop(IsSettled())) {
			Show(*message);
		}
	}

	void OnHudAdvance(RE::IMenu* a_hud, bool a_free)
	{
		if (IsSettled()) {
			HideWithdrawn(a_hud);
			if (a_free) {
				HoldNotice(a_hud);
			}
			GiveNextInTurn(a_hud);
		}
		ShowNext();
	}

	void Notify(const std::string& a_message)
	{
		// Not logged at any level: many of these name players (and carry their chat), and players attach the
		// log to public bug reports. What the log needs is logged by the callers, by player ID.
		{
			std::scoped_lock l{ holdLock };
			withdrawn.Asked(UiHold::Queue::Clean(a_message));
		}
		queue.Push(a_message, IsSettled());
	}

	void NotifyInTurn(const std::string& a_message)
	{
		const auto       clean = UiHold::Queue::Clean(a_message);
		std::scoped_lock l{ holdLock };
		withdrawn.Asked(clean);
		inTurn.Push(clean);
	}

	void Withdraw(const std::string& a_message)
	{
		const auto       clean = UiHold::Queue::Clean(a_message);
		std::scoped_lock l{ holdLock };  // over the queue too, or one given in turn could go in between
		inTurn.Remove(clean);
		queue.Remove(clean);
		withdrawn.Add(clean, NoticeHold::Clock::now());
	}

	void NotifyToRead(const std::string& a_message)
	{
		{
			std::scoped_lock l{ holdLock };
			hold.Expect(UiHold::Queue::Clean(a_message));  // the text as the HUD gets it
		}
		Notify(a_message);
	}

	std::string Describe()
	{
		return std::format("hud: {} hold={}", queue.Describe(), UiHold::Name(Holding()));
	}
}
