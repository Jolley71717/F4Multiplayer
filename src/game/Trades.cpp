#include "game/Trades.h"

#include "Text.h"
#include "game/BaseScripts.h"
#include "game/Downed.h"
#include "game/DropBook.h"
#include "game/Drops.h"
#include "game/EngineRefs.h"
#include "game/Equipment.h"
#include "game/FrameLoans.h"
#include "game/HookChain.h"
#include "game/Hud.h"
#include "game/ItemCopies.h"
#include "game/OpenMenus.h"
#include "game/RemotePlayers.h"
#include "game/Rides.h"
#include "game/SaveGuard.h"
#include "game/TradeBook.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <format>
#include <mutex>
#include <random>

namespace Trades
{
	namespace
	{
		using Clock = TradeBook::Clock;

		constexpr REL::ID OPEN_CONTAINER_MENU{ 2248608 };  // (TESObjectREFR*, int mode, bool waitForLid) (+103E540): asks for the container menu on it
		constexpr REL::ID SET_OWNER{ 2202623 };            // TESObjectREFR::SetOwner(TESForm*) (+562380)
		constexpr REL::ID LIST_FILTER{ 2248640 };          // the container menu's filter of what its lists show (+1041000)
		constexpr std::uint32_t CAPS = 0x0000000F;

		// The menu never came (another menu took over): the window is given up.
		constexpr auto OPEN_WAIT = std::chrono::seconds{ 5 };
		// A move of the menu's under way as the window must close is waited for this long; then the container is asked again.
		constexpr auto MOVE_WAIT = std::chrono::milliseconds{ 100 };
		// Our container lies this far below our player: out of sight, in their own cell.
		constexpr float BELOW = 1500.0f;

		thread_local bool applying = false;
		struct Guard
		{
			Guard() { applying = true; }
			~Guard() { applying = false; }
			Guard(const Guard&) = delete;
			Guard& operator=(const Guard&) = delete;
		};

		// The container, as the menu's thread asks after it. The menu's moves hold moveLock, and so does the emptying.
		std::timed_mutex           moveLock;
		bool                       accepts = false;  // under moveLock: its window is open
		std::mutex                 boxLock;
		RE::ObjectRefHandle        boxHandle;        // under boxLock
		std::atomic<std::uint32_t> boxId{ 0 };       // the last one made
		std::atomic<bool>          windowOpen{ false };
		std::vector<std::uint32_t> offered;  // under boxLock: the stand-ins a press on would open the window with

		bool                                   listening = false;
		std::uint32_t                          movesRefused = 0;  // under moveLock
		std::uint32_t                          refusedOwn = 0;    // changes OwnGear refused (must stay 0)
		std::vector<std::vector<std::uint8_t>> outgoing;
		std::map<std::uint32_t, std::string>   names;  // friends' names as last seen, for one who left

		RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

		RE::NiPointer<RE::TESObjectREFR> Box()
		{
			std::scoped_lock l{ boxLock };
			return boxHandle.get();
		}

		// A container of the game's own to make ours from: empty, with no script, not one that takes only some things, that
		// holds any weight and never fills again. From the game's data, the lowest id, so it is the same one each time.
		RE::TESObjectCONT* PickBase()
		{
			const auto data = RE::TESDataHandler::GetSingleton();
			if (!data) {
				return nullptr;
			}
			RE::TESObjectCONT* best = nullptr;
			for (const auto base : data->GetFormArray<RE::TESObjectCONT>()) {
				if (!base || (base->GetFormID() >> 24) != 0 || base->numContainerObjects != 0 || base->containsOnlyList || base->weight > 0.0f || BaseScripts::Of(base) ||
					(static_cast<std::uint8_t>(base->data.contFlags) & 0x2) != 0 || (best && best->GetFormID() < base->GetFormID())) {
					continue;
				}
				const auto model = base->GetModel();
				if (model && *model) {
					best = base;
				}
			}
			return best;
		}

		RE::TESObjectCONT* Base()
		{
			static RE::TESObjectCONT* base = nullptr;
			static bool               looked = false;
			if (!looked) {
				looked = true;
				base = PickBase();
				if (base) {
					REX::INFO("Trades: the window's container is made from {:08X}", base->GetFormID());
				} else {
					REX::WARN("Trades: no plain empty container in the game's data: no window opens");
				}
			}
			return base;
		}

		// a_ref's stacks (of a_base; 0: of every base), in the engine's order, every one: RemoveItem takes a stack by its place.
		std::vector<TradeBook::Stack> StacksIn(RE::TESObjectREFR* a_ref, std::uint32_t a_base)
		{
			std::vector<TradeBook::Stack> out;
			const auto                    list = a_ref ? a_ref->inventoryList : nullptr;
			if (!list) {
				return out;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				const auto object = entry.object;
				if (!object || (a_base != 0 && object->GetFormID() != a_base)) {
					continue;
				}
				for (auto stack = entry.stackData.get(); stack; stack = stack->nextStack.get()) {
					const auto          extra = stack->extra.get();
					auto                item = ItemCopies::ItemOf(object, extra);
					DropBook::ItemFacts facts{ .kind = ItemCopies::KindOf(object), .count = 1 };
					facts.featured = ItemCopies::Featured(object);
					facts.questItem = extra && extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
					facts.runtimeBase = object->IsCreated();
					facts.runtimeMod = item && std::ranges::any_of(item->mods, [](const Protocol::ItemMod& a_mod) { return (a_mod.mod >> 24) == 0xFF; });
					TradeBook::Stack one{ .count = static_cast<std::int64_t>(stack->count), .equipped = stack->IsEquipped() };
					one.givable = item && DropBook::Judge(facts) == DropBook::Givable::kGive && !FrameLoans::IsLentItem(object->GetFormID(), item->name);
					if (item) {
						one.item = std::move(*item);
					} else {
						one.item.base = object->GetFormID();
					}
					out.push_back(std::move(one));
				}
				if (a_base != 0) {
					break;  // one entry per base
				}
			}
			return out;
		}

		std::int64_t CountIn(RE::TESObjectREFR* a_ref, RE::TESBoundObject* a_object)
		{
			return a_ref && a_object ? static_cast<std::int64_t>(a_ref->GetInventoryObjectCount(a_object)) : 0;
		}

		bool MayChange(RE::TESObjectREFR* a_ref)
		{
			if (Equipment::MayChange(a_ref, OwnGear::Change::kTrade)) {
				return true;
			}
			++refusedOwn;
			return false;
		}

		std::string Label(const Protocol::DroppedItem& a_item)
		{
			auto name = a_item.name;
			if (const auto form = name.empty() ? RE::TESForm::GetFormByID(a_item.base) : nullptr) {
				name = RE::TESFullName::GetFullName(*form);
			}
			return a_item.count > 1 ? std::format("{} ({})", name, a_item.count) : name;
		}

		class GameEngine final :
			public TradeBook::Engine
		{
		public:
			bool Open(std::uint32_t a_friend) override
			{
				const auto player = Player();
				const auto cell = player ? player->GetParentCell() : nullptr;
				const auto base = Base();
				const auto name = NameOf(a_friend);
				if (!cell || !base || (!cell->IsInterior() && !cell->worldSpace)) {
					return false;
				}
				RE::NEW_REFR_DATA data;
				data.location = { player->data.location.x, player->data.location.y, player->data.location.z - BELOW };
				data.object = base;
				data.interior = cell->IsInterior() ? cell : nullptr;
				data.world = cell->IsInterior() ? nullptr : cell->worldSpace;
				data.extra = RE::BSTSmartPointer<RE::ExtraDataList>{ new RE::ExtraDataList() };
				if (!name.empty()) {
					data.extra->SetOverrideName(name.c_str());  // the window's title
				}
				data.clearStillLoadingFlag = true;
				data.initializeScripts = false;
				const auto handle = EngineRefs::CreateReferenceAtLocation(data);
				const auto ref = handle.get();
				if (!ref) {
					REX::WARN("Trades: the window's container couldn't be made");
					return false;
				}
				SaveGuard::Track(ref.get());
				// Our player's own, so the window never opens as stealing (in a cell someone owns).
				static REL::Relocation<void (*)(RE::TESObjectREFR*, RE::TESForm*)> setOwner{ SET_OWNER };
				setOwner(ref.get(), player->GetObjectReference());
				placedAt = Clock::now();
				{
					std::scoped_lock l{ boxLock };
					boxHandle = handle;
				}
				boxId = ref->GetFormID();
				{
					std::scoped_lock l{ moveLock };
					accepts = true;
				}
				windowOpen = true;
				static REL::Relocation<void (*)(RE::TESObjectREFR*, std::int32_t, bool)> openMenu{ OPEN_CONTAINER_MENU };
				openMenu(ref.get(), 0, false);
				REX::INFO("Trades: the window asked for with player {}, on our container {:08X}", a_friend, ref->GetFormID());
				return true;
			}

			std::vector<TradeBook::Stack> Holds() override { return StacksIn(Box().get(), 0); }

			bool Return() override
			{
				std::unique_lock l{ moveLock, MOVE_WAIT };
				if (!l.owns_lock()) {
					return false;
				}
				accepts = false;  // no move of the menu's from here on (Move): none can start, and none is under way
				l.unlock();       // before the first stack: the game sends its events as they move, and the menu's thread may want the lock
				windowOpen = false;
				const auto box = Box();
				if (!box) {
					if (boxId.load() != 0 && holding) {
						REX::WARN("Trades: our container {:08X} went before it was emptied", boxId.load());
					}
					holding = false;
					return true;
				}
				const auto player = Player();
				if (!player) {
					return false;
				}
				Guard guard;
				// A stack at a time, the items as they are: the engine moves the stack itself, with its mods, condition and name.
				for (int i = 0; i < 4096; ++i) {
					RE::TESBoundObject* object = nullptr;
					std::int32_t        count = 0;
					if (const auto list = box->inventoryList) {
						RE::BSAutoReadLock r{ list->rwLock };
						for (auto& entry : list->data) {
							if (const auto stack = entry.stackData.get(); entry.object && stack && stack->count > 0) {
								object = entry.object;
								count = static_cast<std::int32_t>(stack->count);
								break;
							}
						}
					}
					if (!object) {
						break;
					}
					holding = true;
					const auto before = CountIn(box.get(), object);
					if (!MayChange(box.get()) || !MayChange(player)) {
						return false;
					}
					RE::TESObjectREFR::RemoveItemData data{ object, count };
					data.stackData.push_back(0);
					data.otherContainer = player;
					box->RemoveItem(data);
					if (CountIn(box.get(), object) >= before) {
						REX::WARN("Trades: {} of {:08X} would not leave our container {:08X}; asked again", count, object->GetFormID(), box->GetFormID());
						return false;
					}
				}
				if (!StacksIn(box.get(), 0).empty()) {
					return false;
				}
				holding = false;
				RE::ObjectRefHandle handle;
				{
					std::scoped_lock b{ boxLock };
					handle = std::exchange(boxHandle, {});
				}
				RemotePlayers::Discard(handle, placedAt);
				return true;
			}

			std::vector<TradeBook::Stack> Carried(std::uint32_t a_base) override { return StacksIn(Player(), a_base); }

			bool Remove(std::uint32_t a_base, std::uint32_t a_stack, std::int32_t a_count) override
			{
				const auto player = Player();
				const auto object = ItemCopies::InventoryObject(a_base);
				if (!player || !object || !MayChange(player)) {
					return false;
				}
				const auto                        before = CountIn(player, object);
				Guard                             guard;
				RE::TESObjectREFR::RemoveItemData data{ object, a_count };
				data.stackData.push_back(a_stack);
				player->RemoveItem(data);
				return CountIn(player, object) == before - a_count;
			}

			bool Add(const Protocol::DroppedItem& a_item) override
			{
				const auto player = Player();
				const auto object = ItemCopies::InventoryObject(a_item.base);
				if (!player || !object || !MayChange(player)) {
					return false;
				}
				auto one = a_item;
				one.count = 1;  // the stack's count is the inventory's, not its extra data's
				const auto before = CountIn(player, object);
				Guard      guard;
				player->AddObjectToContainer(object, ItemCopies::ExtraFor(one, object), a_item.count, nullptr, RE::ITEM_REMOVE_REASON::kNone);
				return CountIn(player, object) > before;
			}

			bool Placeable(const Protocol::DroppedItem& a_item) override
			{
				// What a trade never gives (a key, a note, a bobblehead) comes only from a modified game, and is never made here.
				const auto object = ItemCopies::InventoryObject(a_item.base);
				return object && DropBook::Receivable(ItemCopies::KindOf(object), ItemCopies::Featured(object)) && ItemCopies::Placeable(a_item);
			}

			bool Ready() override
			{
				const auto player = Player();
				return player && player->GetParentCell() && player->inventoryList && !player->IsDead(false);
			}

			bool Beside(std::uint32_t a_friend) override { return Ready() && !Downed::IsDown() && RemotePlayers::Up(a_friend); }

			std::optional<TradeBook::Place> Here() override
			{
				const auto player = Player();
				const auto cell = player ? player->GetParentCell() : nullptr;
				if (!cell) {
					return std::nullopt;
				}
				TradeBook::Place place;
				if (cell->IsInterior()) {
					place.cell = cell->GetFormID();
				} else if (cell->worldSpace) {
					place.worldspace = cell->worldSpace->GetFormID();
				} else {
					return std::nullopt;
				}
				const auto& at = player->data.location;
				if (!Protocol::InWorld(at.x) || !Protocol::InWorld(at.y) || !Protocol::InWorld(at.z)) {
					return std::nullopt;
				}
				place.x = at.x;
				place.y = at.y;
				place.z = at.z;
				return place;
			}

			void Send(std::vector<std::uint8_t> a_packet) override { outgoing.push_back(std::move(a_packet)); }

			void Notify(TradeBook::Notice a_notice, std::uint32_t a_friend, const Protocol::DroppedItem& a_item, std::size_t a_n) override
			{
				const bool one = a_n == 1;
				const auto key = [&]() -> std::string_view {
					switch (a_notice) {
					case TradeBook::Notice::kGave:
						return one ? "trade.gave" : "trade.gave_many";
					case TradeBook::Notice::kReceived:
						return one ? "trade.received" : "trade.received_many";
					case TradeBook::Notice::kWaits:
						return one ? "trade.waits" : "trade.waits_many";
					case TradeBook::Notice::kBack:
						return one ? "trade.back" : "trade.back_many";
					default:
						return one ? "trade.not_given" : "trade.not_given_many";
					}
				}();
				auto name = NameOf(a_friend);
				if (name.empty()) {
					name = Text::Get("trade.friend_gone");
				}
				Hud::Notify(Text::Format(key, { { "player", name }, { "item", Label(a_item) }, { "n", a_n } }));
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

		private:
			Clock::time_point placedAt{};
			bool              holding = false;  // something is in the container still
		};

		GameEngine        engine;
		TradeBook::Client client{ engine };
		Clock::time_point openedAt{};
		bool              menuSeen = false;

		bool OpenFriend(std::uint32_t a_friend)
		{
			if (!listening || OpenMenus::Open(OpenMenus::Menu::kWorkshop) || OpenMenus::Open(OpenMenus::Menu::kContainer) || !client.Open(a_friend)) {
				return false;
			}
			openedAt = Clock::now();
			menuSeen = false;
			return true;
		}

		// The container must be empty now: what stays in it goes with it. Each try waits for a move of the menu's (MOVE_WAIT).
		void EmptyNow()
		{
			for (int i = 0; i < 5 && !client.Settle(); ++i) {
			}
			if (client.Returning()) {
				REX::ERROR("Trades: our container couldn't be emptied before it must go");
			}
		}

		// Our player's caps in the container menu's list: the game lists caps (and keys) only on the container's side. Shown
		// on our player's side too while the container is ours: caps alone.
		using FilterFn = bool (*)(const void*, RE::BGSInventoryItem*, std::int32_t);
		FilterFn originalFilter = nullptr;

		bool FilterHook(const void* a_this, RE::BGSInventoryItem* a_item, std::int32_t a_stack)
		{
			return originalFilter(a_this, a_item, a_stack) || (windowOpen.load() && a_item && a_item->object && a_item->object->GetFormID() == CAPS);
		}
	}

	void Install()
	{
		if (originalFilter) {
			return;
		}
		const auto slot = RE::VTABLE::nsContainerMenu__ValidFunc[0].address();
		const auto found = *reinterpret_cast<const std::uintptr_t*>(slot);
		HookChain::Note(HookChain::AtSlot(found, LIST_FILTER.address()), "Trades: what the container menu lists");
		originalFilter = reinterpret_cast<FilterFn>(found);
		REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&FilterHook));
	}

	void OnWelcome(std::uint32_t a_playerId)
	{
		client.Welcome(a_playerId);
		listening = true;
	}

	void OnTrade(const Protocol::Trade& a_trade)
	{
		client.Placed(a_trade);
	}

	bool OnGone(const Protocol::DropGone& a_gone)
	{
		return client.Gone(a_gone);
	}

	void Frame()
	{
		std::vector<std::uint32_t> now;
		const bool                 canOpen = Base() && engine.Ready() && !Downed::IsDown() && !OpenMenus::Open(OpenMenus::Menu::kWorkshop) && !Rides::WeRide();
		for (const auto& player : RemotePlayers::List()) {
			if (auto& name = names[player.id]; name != player.name) {
				name = player.name;
			}
			if (const auto standIn = canOpen && RemotePlayers::Up(player.id) && !Rides::FriendRides(player.id) ? RemotePlayers::ActorIdOf(player.id) : 0; standIn != 0) {
				now.push_back(standIn);
			}
		}
		{
			std::scoped_lock l{ boxLock };
			offered.swap(now);
		}
		if (const auto with = client.With()) {
			const bool shown = OpenMenus::Open(OpenMenus::Menu::kContainer);
			menuSeen = menuSeen || shown;
			if (!RemotePlayers::Has(*with)) {
				CloseNow("the friend left");
			} else if (!engine.Ready() || Downed::IsDown()) {
				CloseNow("our player is down");
			} else if (!shown && menuSeen) {
				client.Close(true);
			} else if (!shown && Clock::now() - openedAt > OPEN_WAIT) {
				CloseNow("its menu never came");
			}
		}
		client.Frame();
	}

	void Settle()
	{
		(void)client.Settle();
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void CloseNow(std::string_view a_why)
	{
		if (!client.With()) {
			if (client.Returning()) {
				EmptyNow();
			}
			return;
		}
		client.Close(false);
		EmptyNow();
		Equipment::CloseContainerMenu();
		REX::INFO("Trades: the window closed: {}; what was in it is back with our player{}", a_why, client.Returning() ? " as soon as it can be moved" : "");
	}

	void BeforeMove()
	{
		const auto player = client.With() || client.Returning() ? Player() : nullptr;
		if (player && DropBook::MoveStarting(player->queuedTargetLoc.isValid, player->queuedFlightLoc.isValid)) {
			CloseNow("our player is moved");
		}
	}

	void OnGameLoaded()
	{
		{
			std::scoped_lock l{ moveLock };
			accepts = false;
		}
		windowOpen = false;
		{
			std::scoped_lock l{ boxLock };
			boxHandle = {};
		}
		boxId = 0;  // the loaded world's own by now
		client.GameLoaded();
	}

	void Reset()
	{
		CloseNow("the session ended");
		client.Reset();
		listening = false;
		{
			std::scoped_lock l{ boxLock };
			offered.clear();
		}
		outgoing.clear();
		names.clear();
	}

	bool OpenWith(std::uint32_t a_standIn)
	{
		const auto id = RemotePlayers::PlayerIdFor(a_standIn);
		return id != 0 && OpenFriend(id);
	}

	bool Offers(std::uint32_t a_standIn)
	{
		std::scoped_lock l{ boxLock };
		return std::ranges::find(offered, a_standIn) != offered.end();
	}

	bool Applying()
	{
		return applying;
	}

	bool IsBox(std::uint32_t a_ref)
	{
		return a_ref != 0 && a_ref == boxId.load();
	}

	bool IsBox(RE::ObjectRefHandle a_ref)
	{
		std::scoped_lock l{ boxLock };
		return static_cast<bool>(a_ref) && a_ref == boxHandle;
	}

	std::uint32_t Move(RE::ObjectRefHandle a_ref, const std::function<std::uint32_t()>& a_move)
	{
		const auto ref = a_ref.get();
		if (!ref || !IsBox(ref->GetFormID())) {
			return a_move();
		}
		std::scoped_lock l{ moveLock };
		if (!accepts) {
			++movesRefused;
			return 0;
		}
		return a_move();
	}

	std::map<std::uint32_t, std::size_t> Waits()
	{
		return client.Waits();
	}

	std::string NameOf(std::uint32_t a_friend)
	{
		if (auto name = RemotePlayers::NameOf(a_friend); !name.empty()) {
			return name;
		}
		const auto it = names.find(a_friend);
		return it != names.end() ? it->second : std::string{};
	}

	void TakeBack(std::uint32_t a_friend)
	{
		client.TakeBack(a_friend);
	}

	std::string Describe()
	{
		const auto& s = client.Counters();
		return std::format("trades={} tradeWindow={} tradesPending={} tradesWaiting={} tradesReported={} tradesNotGivable={} tradesRefused={} tradesPlaced={} tradesKept={} tradesLate={} tradesGave={} "
						   "tradesReceived={} tradesBack={} tradesGiveFailed={} tradesUnplaceable={} tradesReturnWaits={} tradeMovesRefused={} tradeOwnRefused={}",
			s.opened, client.With() ? "open" : client.Returning() ? "returning" : "-", client.Pending(), client.Waiting(), s.reported, s.notGivable, s.refused, s.placed, s.kept, s.lateOffers, s.gave,
			s.received, s.back, s.giveFailed, s.unplaceable, s.returnWaits, movesRefused, refusedOwn);
	}

	std::string Command(std::string_view a_args)
	{
		const auto space = a_args.find(' ');
		const auto what = a_args.substr(0, space);
		const auto rest = space == std::string_view::npos ? std::string_view{} : a_args.substr(space + 1);
		std::uint32_t id = 0;
		std::from_chars(rest.data(), rest.data() + rest.size(), id);
		if (what.empty() || what == "status") {
			auto out = Describe();
			for (const auto& [friendId, n] : client.Waits()) {
				out += std::format("; {} waiting for player {}", n, friendId);
			}
			return out;
		}
		if (what == "open" && id != 0) {
			return OpenFriend(id) ? "opened" : "error: not now (no such friend up here, or a menu is open)";
		}
		if (what == "close") {
			if (!client.With()) {
				return "error: no window is open";
			}
			Equipment::CloseContainerMenu();  // as our player closes it: what is in it is given
			return "closing";
		}
		if (what == "back" && id != 0) {
			client.TakeBack(id);
			return "asked";
		}
		return "error: usage: trade [status | open <player id> | close | back <player id>]";
	}
}
