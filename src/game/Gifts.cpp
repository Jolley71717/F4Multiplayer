#include "game/Gifts.h"

#include "MainThread.h"
#include "Platform.h"
#include "Text.h"
#include "game/BaseScripts.h"
#include "game/Drops.h"
#include "game/Equipment.h"
#include "game/FrameLoans.h"
#include "game/GearStacks.h"
#include "game/GiftBook.h"
#include "game/GiftNotes.h"
#include "game/Hud.h"
#include "game/OpenMenus.h"
#include "game/SaveGuard.h"
#include "game/StandInGear.h"
#include "game/Storage.h"
#include "game/WorkshopSync.h"
#include "game/WorldSync.h"

#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <format>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <vector>

namespace Gifts
{
	std::optional<std::vector<GiftBook::Stack>> ReadStacks(RE::TESObjectREFR* a_ref, std::uint32_t a_base)
	{
		const auto list = a_ref ? a_ref->inventoryList : nullptr;
		if (!list) {
			return std::nullopt;
		}
		std::vector<GiftBook::Stack> out;
		std::vector<std::uint32_t>   seen;  // one entry per base, as the engine keeps them and Remove counts stacks (Drops::StacksOf)
		RE::BSAutoReadLock           l{ list->rwLock };
		for (auto& item : list->data) {
			const auto object = item.object;
			if (!object || (a_base != 0 && object->GetFormID() != a_base)) {
				continue;
			}
			const auto type = object->GetFormType();
			if (type != RE::ENUM_FORM_ID::kWEAP && type != RE::ENUM_FORM_ID::kARMO) {
				continue;
			}
			if (std::ranges::find(seen, object->GetFormID()) != seen.end()) {
				continue;
			}
			seen.push_back(object->GetFormID());
			for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
				GiftBook::Stack entry{ .base = object->GetFormID(),
					.kind = type == RE::ENUM_FORM_ID::kWEAP ? LootScope::Item::kWeapon : LootScope::Item::kArmor,
					.count = static_cast<std::int32_t>(stack->count),
					.templateIndex = StandInGear::NO_TEMPLATE };
				const auto extra = stack->extra.get();
				const auto instance = extra ? extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
				if (instance && instance->values) {
					entry.templateIndex = instance->itemIndex;
					for (const auto& data : instance->GetIndexData()) {
						if (!data.disabled && data.objectID != 0) {
							entry.mods.push_back({ data.objectID, data.index, data.rank });
						}
					}
				}
				if (extra) {
					if (extra->HasType(RE::EXTRA_DATA_TYPE::kHealth)) {
						if (const auto health = extra->GetHealthPerc(); std::isfinite(health)) {
							entry.health = std::clamp(health, 0.0f, 1.0f);
						}
					}
					// The player's own name only (a modded weapon's made-up name isn't one: it changes with how it is shown).
					if (const auto text = extra->GetByType<RE::ExtraTextDisplayData>();
						text && text->ownerInstance.get() == RE::ExtraTextDisplayData::DisplayDataType::kCustomName && !text->displayName.empty()) {
						entry.name = text->displayName.c_str();
					}
					entry.quest = extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
				}
				entry.equipped = stack->IsEquipped();
				out.push_back(std::move(entry));
			}
		}
		return out;
	}

	namespace
	{
		using Clock = GiftBook::Clock;
		using GiftBook::PLAYER;

		// The container menu is gone this long (its close event missed, or another menu took over) and our view closes.
		constexpr auto MENU_GONE = std::chrono::seconds{ 1 };

		thread_local bool applying = false;

		struct Guard
		{
			Guard() { applying = true; }
			~Guard() { applying = false; }
			Guard(const Guard&) = delete;
			Guard& operator=(const Guard&) = delete;
		};

		std::mutex                 inboxLock;
		GiftBook::Inbox            inbox;                  // under inboxLock
		GiftBook::Inbox            awayInbox;              // what someone else than our player took out of it
		std::atomic<bool>          listening{ false };     // welcomed: the menu's entry points post
		std::atomic<std::uint32_t> viewed{ 0 };            // the container our view watches (0: none): only its moves are kept

		struct Counts
		{
			std::uint32_t refusedOwn = 0;  // inventory changes OwnGear refused (must stay 0)
			std::uint32_t inboxDropped = 0;
		} counts;

		bool glancing = false;  // main thread: our view is the quick list's, not a menu's

		RE::TESObjectREFR* Ref(std::uint32_t a_id)
		{
			if (a_id == PLAYER) {
				return RE::PlayerCharacter::GetSingleton();
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			return ref && !ref->IsDeleted() ? ref : nullptr;
		}

		RE::TESBoundObject* Object(std::uint32_t a_item)
		{
			const auto form = RE::TESForm::GetFormByID(a_item);
			return form ? form->As<RE::TESBoundObject>() : nullptr;
		}

		std::int64_t CountIn(RE::TESObjectREFR* a_ref, RE::TESBoundObject* a_object)
		{
			return a_ref && a_object ? static_cast<std::int64_t>(a_ref->GetInventoryObjectCount(a_object)) : 0;
		}

		// The quick list keeps quiet about what is taken from it (+A0A5C0 holds this over its take), and so do we about the take
		// held back and granted under it. The container menu hides the messages itself.
		struct Quiet
		{
			explicit Quiet(std::uint32_t a_id)
			{
				if (glancing && a_id == PLAYER) {
					context.emplace(true, true);
				}
			}

			std::optional<RE::PlayerCharacter::ScopedInventoryChangeMessageContext> context;
		};

		// The change OwnGear judges: our player's take of a gift, or a gift's copy in a container.
		bool MayChange(RE::TESObjectREFR* a_ref, std::uint32_t a_id)
		{
			if (Equipment::MayChange(a_ref, a_id == PLAYER ? OwnGear::Change::kGiftTake : OwnGear::Change::kGiftCopy)) {
				return true;
			}
			++counts.refusedOwn;
			return false;
		}

		// The open menu draws its lists again; the quick list does by itself.
		void RedrawMenu()
		{
			if (!glancing) {
				Equipment::RedrawContainerMenu();
			}
		}

		std::string_view TextKey(GiftBook::Notice a_notice)
		{
			switch (a_notice) {
			case GiftBook::Notice::kGiven:
				return "gifts.given";
			case GiftBook::Notice::kTakenFirst:
				return "gifts.taken_first";
			default:
				return "gifts.not_given";
			}
		}

		std::vector<std::vector<std::uint8_t>> outgoing;

		class GameEngine final :
			public GiftBook::Engine
		{
		public:
			std::optional<std::vector<GiftBook::Stack>> Stacks(std::uint32_t a_ref, std::uint32_t a_base) override
			{
				auto stacks = ReadStacks(Ref(a_ref), a_base);
				if (stacks) {
					for (auto& stack : *stacks) {
						stack.lent = FrameLoans::IsLentItem(stack.base, stack.name);
					}
				}
				return stacks;
			}

			bool Remove(std::uint32_t a_ref, std::uint32_t a_base, std::uint32_t a_stack) override
			{
				const auto ref = Ref(a_ref);
				const auto object = Object(a_base);
				if (!ref || !object || !MayChange(ref, a_ref)) {
					return false;
				}
				const auto before = CountIn(ref, object);
				if (before <= 0) {
					return false;
				}
				Guard                              guard;
				Quiet                              quiet{ a_ref };
				RE::TESObjectREFR::RemoveItemData data{ object, 1 };
				data.stackData.push_back(a_stack);
				ref->RemoveItem(data);
				RedrawMenu();  // the open menu shows it gone now, not at the player's next move
				return CountIn(ref, object) == before - 1;
			}

			bool Add(std::uint32_t a_ref, const Protocol::DroppedItem& a_item) override
			{
				const auto ref = Ref(a_ref);
				const auto object = Object(a_item.base);
				if (!ref || !object || !MayChange(ref, a_ref)) {
					return false;
				}
				const auto before = CountIn(ref, object);
				Guard      guard;
				Quiet      quiet{ a_ref };
				const bool added = Drops::AddOneTo(ref, a_item) && CountIn(ref, object) == before + 1;
				RedrawMenu();  // a copy put in, or a take granted, shows in the open menu now
				return added;
			}

			LootScope::HolderFacts Holder(std::uint32_t a_ref) override
			{
				auto facts = WorldSync::HolderFactsOf(a_ref);
				if (const auto ref = GiftBook::GiftPlace(facts) ? Ref(a_ref) : nullptr) {
					facts.ownPuts = BaseScripts::Handles(*ref, "OnItemAdded");
					facts.pileGear = Storage::GearOpen() && Storage::KeeperOf(a_ref) != StorageView::Keeper::kNone;
				}
				return facts;
			}

			// A container a player built: our own piece, or our copy of a friend's (WorkshopSync's copy book).
			std::optional<std::pair<std::uint32_t, std::uint32_t>> BuiltKey(std::uint32_t a_ref) override
			{
				const auto ref = Protocol::IsBuiltHolderRef(a_ref) ? Ref(a_ref) : nullptr;
				return ref ? WorkshopSync::BuiltContainerKey(*ref) : std::nullopt;
			}

			std::optional<GiftBook::Place> PlaceOf(std::uint32_t a_ref) override
			{
				const auto ref = Ref(a_ref);
				const auto cell = ref ? ref->GetParentCell() : nullptr;
				if (!cell) {
					return std::nullopt;
				}
				GiftBook::Place place;
				if (cell->IsInterior()) {
					place.cell = cell->GetFormID();
				} else if (cell->worldSpace) {
					place.worldspace = cell->worldSpace->GetFormID();
				} else {
					return std::nullopt;
				}
				const auto& at = ref->data.location;
				if (!Protocol::InWorld(at.x) || !Protocol::InWorld(at.y) || !Protocol::InWorld(at.z)) {
					return std::nullopt;
				}
				place.x = at.x;
				place.y = at.y;
				place.z = at.z;
				return place;
			}

			bool Placeable(const Protocol::DroppedItem& a_item) override { return Drops::CanPlace(a_item); }

			std::optional<LootScope::Item> KindOf(std::uint32_t a_base) override
			{
				const auto object = Object(a_base);
				if (!object) {
					return std::nullopt;
				}
				switch (object->GetFormType()) {
				case RE::ENUM_FORM_ID::kWEAP:
					return LootScope::Item::kWeapon;
				case RE::ENUM_FORM_ID::kARMO:
					return LootScope::Item::kArmor;
				default:
					return std::nullopt;
				}
			}

			void Send(std::vector<std::uint8_t> a_packet) override { outgoing.push_back(std::move(a_packet)); }

			void Notify(GiftBook::Notice a_notice) override { Hud::Notify(Text::Get(TextKey(a_notice))); }

			void Home(std::size_t a_got) override
			{
				REX::INFO("Gifts: {} of our player's own came back to them", a_got);
				if (a_got != 0) {
					Hud::Notify(Text::Format("gifts.home", { { "n", a_got } }));
				}
			}

			std::uint64_t NewNonce() override
			{
				static std::mt19937_64 random{ (std::uint64_t{ std::random_device{}() } << 32) | std::random_device{}() };
				std::uint64_t          nonce = 0;
				while (nonce == 0) {
					nonce = random();
				}
				return nonce;
			}

			Clock::time_point Now() override { return Clock::now(); }

			void Made(std::uint64_t a_nonce) override { Drops::RecordMade(a_nonce); }
			bool HasMade(std::uint64_t a_nonce) override { return Drops::HasMade(a_nonce); }
			void Took(std::uint32_t a_dropId) override { Drops::RecordTook(a_dropId); }
			bool HasTaken(std::uint32_t a_dropId) override { return Drops::HasTaken(a_dropId); }
		};

		GameEngine        engine;
		GiftBook::Client  client{ engine };  // main thread
		bool              devView = false;   // `gifts view`: a view with no menu, until `gifts close`
		std::optional<Clock::time_point> menuGoneSince;

		// The quick list, read from the copy of its state the game keeps for the favorites' keys (it is set and cleared with
		// the list: +A0FE40 tells +A05910, from the list's own refresh, +A07610). The list draws the container's inventory and
		// draws it again on the container's change event (+A09060), so a copy put in shows, and is taken as any item is (+A0A5C0).
		constexpr auto    GLANCE_RETRY = std::chrono::milliseconds{ 500 };  // a container that shows no gift is asked about again
		constexpr auto    GLANCE_READ = std::chrono::milliseconds{ 100 };   // its inventory is read this often, or on a move
		std::uint32_t     glanced = 0;       // the container last asked about
		Clock::time_point glancedAt{};
		Clock::time_point glanceRead{};

		// The container the quick list shows (0: none, or a list of something else than what lies in a container).
		std::uint32_t QuickListContainer()
		{
			const auto favorites = RE::FavoritesManager::GetSingleton();
			if (!favorites) {
				return 0;
			}
			RE::ObjectRefHandle shown;
			{
				auto&            sink = favorites->quickContainerMode;
				RE::BSAutoLock   l{ sink.dataLock };
				const auto&      state = sink.eventDataStruct.optionalValue;
				if (!state.has_value()) {
					return 0;
				}
				const auto& list = state.value();
				const auto  mode = list.mode.get();
				// A take goes by containerRef, the rows by inventoryRef: another reference (a settlement's workbench) is no gift's place.
				if ((mode != RE::QuickContainerMode::kLoot && mode != RE::QuickContainerMode::kStealing) || list.isLocked || list.containerRef != list.inventoryRef) {
					return 0;
				}
				shown = list.containerRef;
			}
			const auto ref = shown.get();
			return ref && !ref->IsDeleted() ? ref->GetFormID() : 0;
		}

		// The container our view watches, for the event watch's thread.
		void Publish()
		{
			viewed = client.Viewing().value_or(0);
		}

		// Our player's moves the event watch saw, before anything here looks at the container.
		// True: there were some.
		bool Drain()
		{
			GiftBook::Inbox moves;
			GiftBook::Inbox away;
			bool            any = false;
			{
				std::scoped_lock l{ inboxLock };
				std::swap(moves, inbox);
				std::swap(away, awayInbox);
				counts.inboxDropped += moves.TakeDropped() + away.TakeDropped();
			}
			moves.Drain([&any](std::uint32_t a_holder, std::uint32_t a_base, std::int32_t a_count) {
				any = true;
				client.Moved(a_holder, a_base, a_count);
			});
			away.Drain([&any](std::uint32_t a_holder, std::uint32_t a_base, std::int32_t a_count) {
				any = true;
				client.MovedAway(a_holder, a_base, a_count);
			});
			return any;
		}

		void Close()
		{
			Drain();
			client.Close();
			devView = false;
			glancing = false;
			menuGoneSince.reset();
			Publish();
		}

		// The view follows the quick list: open while the list shows a container a gift lies in, closed the frame it no longer
		// does (at once, not after a while: our player may be on their way out of the cell).
		void Glance(Clock::time_point a_now)
		{
			const auto shown = QuickListContainer();
			if (glancing && client.Viewing() != shown) {
				Close();
			}
			if (shown == 0) {
				glanced = 0;
				return;
			}
			if (client.Viewing() || (shown == glanced && a_now - glancedAt < GLANCE_RETRY)) {
				return;
			}
			glanced = shown;
			glancedAt = a_now;
			glancing = client.Glance(shown);
			glanceRead = a_now;
		}

		// The cell of the container we view is about to detach (kPreDetach), before it can unload: under a quick list our player can
		// travel, and the frame that would close the view comes after the loading screen.
		class CellSink :
			public RE::BSTEventSink<RE::CellAttachDetachEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::CellAttachDetachEvent& a_event, RE::BSTEventSource<RE::CellAttachDetachEvent>*) override
			{
				if (viewed.load() != 0 && a_event.cell && a_event.type == RE::CellAttachDetachEvent::EVENT_TYPE::kPreDetach) {
					if (MainThread::IsMain()) {
						Leaving(a_event.cell);
					} else {
						++offThread;
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			std::atomic<std::uint32_t> offThread{ 0 };

		private:
			static void Leaving(const RE::TESObjectCELL* a_cell)
			{
				const auto viewing = client.Viewing();
				const auto ref = viewing ? Ref(*viewing) : nullptr;
				if (ref && ref->parentCell == a_cell) {
					Close();
				}
			}
		};
		CellSink cellSink;

		// ---- playing alone (GiftNotes.h) ------------------------------------------------------------------------

		constexpr std::string_view NOTES_FILE = "Data/F4SE/Plugins/F4Multiplayer.gifts";
		constexpr auto             NOTE_EVERY = std::chrono::seconds{ 5 };
		constexpr auto             SOLO_LOOK = std::chrono::milliseconds{ 250 };

		std::optional<GiftNotes::Book> notes;          // read at its first use
		std::uint64_t                  session = 0;    // the one we are welcomed in
		Clock::time_point              notedAt{};
		Clock::time_point              soloLookedAt{};
		std::set<std::uint32_t>        told;           // containers our player was told of since the last load or session

		GiftNotes::Book& Notes()
		{
			if (!notes) {
				notes = GiftNotes::ReadFile(Platform::GamePath(NOTES_FILE));
			}
			return *notes;
		}

		// Where the session's gifts lie, for when our player plays alone. Nothing before the server's list is in: an empty
		// list then would read as "none left".
		void NoteDown()
		{
			if (session == 0 || !client.Listed() || !Notes().Note(Drops::WorldKey(), session, GiftNotes::PlacesOf(client.Lying(), client.LocalId()))) {
				return;
			}
			if (!GiftNotes::WriteFile(Platform::GamePath(NOTES_FILE), Notes())) {
				static bool said = false;
				if (!std::exchange(said, true)) {
					REX::WARN("Gifts: {} could not be written: a chest opened alone won't say what lies in it in the session", NOTES_FILE);
				}
			}
		}

		// Our player, alone, looks into a_ref: told once of what lies in it in their session.
		void TellAlone(std::uint32_t a_ref)
		{
			if (a_ref == 0 || told.contains(a_ref)) {
				return;
			}
			if (const auto n = Notes().In(Drops::WorldKey(), a_ref); n != 0) {
				told.insert(a_ref);
				Hud::NotifyToRead(Text::Format("gifts.in_session", { { "n", n } }));
			}
		}

		std::uint32_t ParseHex(std::string_view a_text)
		{
			std::uint32_t value = 0;
			std::from_chars(a_text.data(), a_text.data() + a_text.size(), value, 16);
			return value;
		}
	}

	void OnWelcome(std::uint32_t a_playerId, std::uint64_t a_sessionId, bool a_rule)
	{
		session = a_sessionId;
		told.clear();
		client.Welcome(a_playerId, a_rule);
		listening = true;
		REX::INFO("Gifts: weapons and armor put in a container are {}", a_rule ? "given (the host's bContainerGifts)" : "kept in our game (the host's bContainerGifts off)");
	}

	bool OnPlaced(const Protocol::DroppedItem& a_drop)
	{
		Drain();
		const bool ours = client.Placed(a_drop);
		Publish();
		return ours;
	}

	bool Claiming(std::uint32_t a_dropId)
	{
		return client.Claiming(a_dropId);
	}

	void ContainerGoing(std::uint32_t a_ref)
	{
		if (a_ref != 0 && client.Viewing() == a_ref) {
			Close();  // our copies out first: what the container holds as it goes must be none of the session's gifts
		}
	}

	bool OnGone(const Protocol::DropGone& a_gone)
	{
		Drain();
		const bool ours = client.Gone(a_gone);
		Publish();
		return ours;
	}

	void OnList(const Protocol::DropList& a_list)
	{
		Drain();
		client.List(a_list);
		Publish();
	}

	void Install()
	{
		RE::CellAttachDetachEventSource::CellAttachDetachEventSourceSingleton::GetSingleton().source.RegisterSink(&cellSink);
	}

	void Travelling()
	{
		if (glancing) {
			Close();
		}
	}

	void AloneFrame()
	{
		const auto now = Clock::now();
		if (now - soloLookedAt < SOLO_LOOK || Notes().Empty()) {
			return;
		}
		soloLookedAt = now;
		TellAlone(QuickListContainer());
	}

	std::size_t Own()
	{
		return client.Own().size();
	}

	void TakeHome()
	{
		Drain();
		client.TakeHome();
		Publish();
	}

	void Frame()
	{
		const bool moved = Drain();
		const auto now = Clock::now();
		if (now - notedAt >= NOTE_EVERY) {
			notedAt = now;
			NoteDown();
		}
		if (!devView && !OpenMenus::Open(OpenMenus::Menu::kContainer)) {
			Glance(now);
		}
		if (glancing && OpenMenus::Open(OpenMenus::Menu::kContainer)) {
			Close();  // another container's menu, or a trade: not the list's any more (this container's own took the view over, OnMenuShown)
		}
		if (glancing) {
			// Play goes on under a quick list, as it doesn't under the menu: what the container holds isn't read every frame.
			if (!moved && now - glanceRead < GLANCE_READ) {
				Publish();
				return;
			}
			glanceRead = now;
		} else if (client.Viewing() && !devView) {
			if (OpenMenus::Open(OpenMenus::Menu::kContainer)) {
				menuGoneSince.reset();
			} else if (!menuGoneSince) {
				menuGoneSince = Clock::now();
			} else if (Clock::now() - *menuGoneSince > MENU_GONE) {
				Close();
			}
		}
		client.Frame();
		Publish();
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void BeforeSaveOrLoad()
	{
		Close();
		client.BeforeSaveOrLoad();
	}

	void OnGameLoaded()
	{
		{
			std::scoped_lock l{ inboxLock };
			inbox.Clear();
			awayInbox.Clear();
		}
		client.GameLoaded();
		told.clear();
		devView = false;
		glancing = false;
		glanced = 0;
		menuGoneSince.reset();
		Publish();
	}

	void Reset()
	{
		listening = false;
		Drain();
		NoteDown();
		session = 0;
		client.Reset();
		outgoing.clear();
		devView = false;
		glancing = false;
		glanced = 0;
		menuGoneSince.reset();
		Publish();
	}

	void OnMenuShown(RE::ObjectRefHandle a_container)
	{
		if (!listening) {
			MainThread::Post([a_container] {
				if (const auto ref = listening ? nullptr : a_container.get()) {
					TellAlone(ref->GetFormID());
				}
			});
			return;
		}
		MainThread::Post([a_container] {
			if (const auto ref = a_container.get()) {
				Drain();
				devView = false;
				glancing = false;  // the menu's from here on, also of the container the quick list showed
				menuGoneSince.reset();
				client.Open(ref->GetFormID());
				Publish();
			}
		});
	}

	void OnMenuClosed()
	{
		if (!listening) {
			return;
		}
		MainThread::Post([] {
			if (!devView) {
				Close();
			}
		});
	}

	void OnMoved(std::uint32_t a_holder, std::uint32_t a_base, std::int32_t a_count)
	{
		// Only the container our view watches: a move anywhere else changes nothing here (and the host's rule off, with no
		// gift in it, no container is watched).
		if (!listening || a_holder == 0 || a_holder != viewed.load()) {
			return;
		}
		std::scoped_lock l{ inboxLock };
		inbox.Add(a_holder, a_base, a_count);
	}

	void OnMovedAway(std::uint32_t a_holder, std::uint32_t a_base, std::int32_t a_count)
	{
		if (!listening || a_holder == 0 || a_holder != viewed.load()) {
			return;
		}
		std::scoped_lock l{ inboxLock };
		awayInbox.Add(a_holder, a_base, a_count);
	}

	bool Applying()
	{
		return applying;
	}

	std::optional<std::vector<GiftBook::Stack>> AllStacks(std::uint32_t a_holder, std::uint32_t a_base)
	{
		return engine.Stacks(a_holder, a_base);
	}

	bool Touches(std::uint32_t a_holder, const GiftBook::Class& a_class)
	{
		return client.Touches(a_holder, a_class);
	}

	std::optional<std::vector<GiftBook::Stack>> OwnStacks(std::uint32_t a_holder)
	{
		auto       stacks = engine.Stacks(a_holder, 0);
		const auto copies = stacks ? client.CopiesAmong(a_holder, *stacks) : std::nullopt;
		return copies ? GearStacks::WithoutCopies(std::move(*stacks), *copies) : std::nullopt;
	}

	std::optional<std::int64_t> OwnCount(std::uint32_t a_holder, const Protocol::GearEntry& a_entry)
	{
		const auto stacks = engine.Stacks(a_holder, a_entry.base);
		const auto copies = stacks ? client.CopiesOf(a_holder, GearStacks::GiftClassOf(a_entry), *stacks) : std::nullopt;
		return copies ? std::optional{ (std::max)(GearStacks::CountOf(*stacks, a_entry) - *copies, std::int64_t{ 0 }) } : std::nullopt;
	}

	bool GivesIn(std::uint32_t a_holder)
	{
		return client.Gives(a_holder);
	}

	std::string Describe()
	{
		const auto& s = client.Counters();
		const auto  viewing = client.Viewing();
		return std::format("gifts={} viewing={} copies={} claims={} puts={} lying={} views={} ownPuts={} put={} notGiven={} overflow={} reported={} refused={} given={} kept={} "
						   "lateOffers={} shown={} unplaceable={} notGear={} addUndone={} copyMissing={} taken={} takenByNpc={} unsignaled={} unheld={} received={} giveFailed={} takenFirst={} givenBack={} takenBack={} "
						   "dupRisk={} loosened={} strays={}/{} offThread={} inboxDropped={} ownRefused={} {}",
			client.Rule() ? "on" : "off", viewing ? std::format("{:08X}{}", *viewing, glancing ? "(quick list)" : "") : "-", client.Copies(), client.Claims(), client.Puts(), client.Lying().size(), s.views, s.ownPuts,
			s.puts, s.notGiven, s.overflow, s.reported, s.refused, s.given, s.kept, s.lateOffers, s.shown, s.unplaceable, s.notGear, s.addUndone, s.copyMissing, s.taken, s.takenByNpc,
			s.unsignaled, s.unheld, s.received,
			s.giveFailed, s.takenFirst, s.givenBack, s.takenBack, s.dupRisk, s.loosened, s.straysOut, s.strays, cellSink.offThread.load(), counts.inboxDropped, counts.refusedOwn, Equipment::DescribeContainerRedraw());
	}

	std::string Command(std::string_view a_args)
	{
		std::vector<std::string_view> args;
		for (std::size_t at = 0; at < a_args.size();) {
			const auto end = a_args.find(' ', at);
			const auto word = a_args.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at);
			if (!word.empty()) {
				args.push_back(word);
			}
			if (end == std::string_view::npos) {
				break;
			}
			at = end + 1;
		}
		if (args.empty() || args[0] == "status") {
			return Describe();
		}
		if (args[0] == "list") {
			std::string out = std::format("lying={}", client.Lying().size());
			for (const auto& [id, drop] : client.Lying()) {
				out += std::format("; gift {} base={:08X} mods={} health={:.2f} name='{}' in {:08X}{} owner={} shown={} claiming={}", id, drop.base, drop.mods.size(), drop.health,
					drop.name, drop.holder, drop.holderBuilder != 0 ? std::format(" built by {:08X}", drop.holderBuilder) : "", drop.ownerId, client.Shows(id) ? "yes" : "no",
					client.Claiming(id) ? "yes" : "no");
			}
			return out;
		}
		if (args[0] == "close") {
			Close();
			return "closed";
		}
		if (args.size() < 2) {
			return "error: gifts [status | list | view <ref> | close | count <ref> <item> | take <ref> <item> [count] | put <ref> <item> [count]]";
		}
		const auto id = ParseHex(args[1]);
		const auto ref = Ref(id);
		if (!ref) {
			return std::format("error: no reference {:08X}", id);
		}
		if (args[0] == "view") {
			Drain();
			client.Open(id);
			glancing = false;
			Publish();
			devView = client.Viewing() == id;
			return devView ? std::format("viewing {:08X}: {} copies", id, client.Copies()) : std::format("not viewed: {:08X} is no gift's place (or the session isn't on)", id);
		}
		if (args.size() < 3) {
			return "error: missing item";
		}
		const auto item = ParseHex(args[2]);
		const auto object = Object(item);
		if (!object) {
			return std::format("error: no item {:08X}", item);
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (args[0] == "count") {
			return std::format("{:08X} holds {} of {:08X}; our player {}", id, CountIn(ref, object), item, CountIn(player, object));
		}
		std::int32_t count = 1;
		if (args.size() > 3) {
			std::from_chars(args[3].data(), args[3].data() + args[3].size(), count);
		}
		if (count <= 0 || !player) {
			return "error: count";
		}
		// A transfer between our player and the container, as the menu makes one (its event comes to OnMoved).
		if (args[0] == "take") {
			RE::TESObjectREFR::RemoveItemData data{ object, (std::min)(count, static_cast<std::int32_t>(CountIn(ref, object))) };
			data.otherContainer = player;
			if (data.count > 0) {
				ref->RemoveItem(data);
			}
			return std::format("took {}", data.count);
		}
		if (args[0] == "put") {
			RE::TESObjectREFR::RemoveItemData data{ object, (std::min)(count, static_cast<std::int32_t>(CountIn(player, object))) };
			data.otherContainer = ref;
			if (data.count > 0) {
				player->RemoveItem(data);
			}
			return std::format("put {}", data.count);
		}
		return "error: unknown gifts command";
	}
}
