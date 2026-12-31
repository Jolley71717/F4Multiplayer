#include "game/ParkedSuits.h"

#include "game/EnableParents.h"
#include "game/Equipment.h"
#include "game/FrameKit.h"
#include "game/FrameLoans.h"
#include "game/FrameShare.h"
#include "game/NpcSync.h"
#include "game/SaveGuard.h"
#include "game/Spawns.h"
#include "game/SuitBook.h"
#include "game/RetryBudget.h"
#include "game/WorkshopSync.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ParkedSuits
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr auto        LOOK_INTERVAL = std::chrono::milliseconds(250);
		constexpr auto        PLACE_AGAIN = std::chrono::seconds(10);  // a frame not our player's by its place is asked again
		constexpr std::size_t MAX_INBOX = 64;
		constexpr std::size_t MAX_HEARD = 256;
		// A suit's pieces are the wearer's until the engine has them out of it: read in between, it holds none, and friends' games
		// would show it bare for a moment.
		constexpr auto        PIECES_BACK = std::chrono::seconds(1);

		std::mutex                 bookLock;  // the save's and the load's threads read and fill it
		SuitBook::Book             book;
		std::mutex                 inboxLock;
		std::vector<std::uint32_t> inbox;

		struct Heard
		{
			std::uint32_t player = 0;
			std::uint32_t base = 0;
			FrameKit::Kit kit;
		};
		std::unordered_map<std::uint32_t, FrameKit::Kit>     sent;
		std::unordered_set<std::uint32_t>                    sentWorn;  // told as worn, with no pieces told since
		std::unordered_map<std::uint32_t, Heard>             heard;     // the friends' suits a plugin placed, by the frame
		std::unordered_map<std::uint32_t, RE::ObjectRefHandle> hidden;  // our own frames not drawn now, and the friend's copy on each
		std::unordered_map<std::uint32_t, Clock::time_point> notByPlace;
		std::vector<std::vector<std::uint8_t>>               outgoing;
		Clock::time_point                                    nextLook{};
		Clock::time_point                                    nextRead{};
		std::optional<std::uint32_t>                         worn;                 // the frame our player was in at the last look (0: none); unset after a load
		std::unordered_map<std::uint32_t, Clock::time_point> outAt;                // when our player got out of each
		bool                                                 toldSuits = false;    // the server was told which placed frames are ours, as they are now
		std::uint32_t                                        usesSent = 0;
		std::uint32_t                                        kitsSent = 0, kitsHeard = 0, hides = 0, shown = 0;

		// Frames NPCs walked off in, which no player ever used. The host's game: each one it saw an NPC in, when last, and where it was
		// told to stand. Everyone else's: where the host's game says each stands, until ours does.
		struct NpcFrame
		{
			Clock::time_point                  inAt{};
			std::optional<FrameUseBook::Place> told;
		};
		struct LeftThere
		{
			std::uint32_t       base = 0;
			FrameUseBook::Place at;
			bool                done = false;
			bool                refused = false;  // logged once
		};
		std::unordered_map<std::uint32_t, NpcFrame>  npcFrames;
		std::unordered_map<std::uint32_t, LeftThere> leftThere;
		std::unordered_map<std::uint32_t, FrameShare::Spot> leftSpots;  // the same words' spots, kept once a player took the frame back
		RetryBudget::Budget                          leftBrings{ std::chrono::seconds(10) };
		std::uint32_t                                leftSent = 0, leftHeard = 0, leftMoved = 0;

		// A power armor frame of our world by its id here, a plugin's or one our game made.
		RE::TESObjectREFR* FrameOf(std::uint32_t a_id)
		{
			const auto ref = a_id != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(a_id) : nullptr;
			return ref && !ref->IsDeleted() && Equipment::IsPowerArmorFrame(ref->GetObjectReference()) ? ref : nullptr;
		}

		bool IsCopy(const RE::TESObjectREFR* a_frame)
		{
			const auto id = a_frame->GetFormID();
			return SaveGuard::Placed(a_frame) || Spawns::CopyIdOf(id) != 0 || FrameLoans::BorrowedCopy(id) || WorkshopSync::IsCopyMarked(*a_frame);
		}

		std::uint64_t UnixNow() { return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()); }

		SuitBook::Suit SuitOf(RE::TESObjectREFR* a_frame) { return { a_frame->GetFormID(), a_frame->GetObjectReference()->GetFormID() }; }

		void Note(RE::TESObjectREFR* a_frame, const char* a_why)
		{
			if (!a_frame || IsCopy(a_frame)) {
				return;
			}
			const auto       suit = SuitOf(a_frame);
			std::scoped_lock l{ bookLock };
			if (book.Note(suit)) {
				toldSuits = toldSuits && !Protocol::IsShareableRef(suit.id);  // one more to tell the server of
				REX::INFO("ParkedSuits: frame {:08X} (base {:08X}) is our player's own, {}; {} known", suit.id, suit.base, a_why, book.All().size());
			}
		}

		// In the build area of a settlement our player owns, as WorldSync's IsStorage asks it of a container.
		bool InOwnSettlement(RE::TESObjectREFR* a_frame)
		{
			const auto bench = RE::Workshop::FindNearestValidWorkshop(*a_frame);
			const auto owner = bench ? bench->GetOwner() : nullptr;
			const bool ours = owner && (owner->GetFormID() == 0x00000007 || owner->GetFormID() == 0x0001C21C);  // the player's NPC, PlayerFaction
			return ours && RE::Workshop::IsLocationWithinBuildableArea(*bench, a_frame->data.location);
		}

		// Our player got into a suit or out of it, or put a piece on it: theirs, from now. For one a plugin placed the server
		// keeps who used it last, whose suit it is in the session (common/FrameUseBook.h).
		void Used(RE::TESObjectREFR* a_frame, bool a_inSession, const char* a_why)
		{
			if (!a_frame || IsCopy(a_frame)) {
				return;
			}
			const bool told = toldSuits;
			Note(a_frame, a_why);
			const auto suit = SuitOf(a_frame);
			{
				std::scoped_lock l{ bookLock };
				book.Use(suit.id, UnixNow());
			}
			if (a_inSession && Protocol::IsShareableRef(suit.id)) {
				toldSuits = told;  // told by this
				outgoing.push_back(Protocol::Encode(Protocol::FrameUses{ .live = true, .uses = { { suit.id, suit.base, 0 } } }));
				++usesSent;
				REX::INFO("ParkedSuits: our player used frame {:08X} ({}); the server is told", suit.id, a_why);
			}
		}

		// The placed frames that are our player's by their save, as we join, after a load and when one more is known: also none.
		void TellSuits()
		{
			Protocol::FrameUses said;
			{
				std::scoped_lock l{ bookLock };
				// The latest ones, should there be more than a message holds.
				for (auto it = book.All().rbegin(); it != book.All().rend() && said.uses.size() < Protocol::MAX_FRAME_USES; ++it) {
					if (Protocol::IsShareableRef(it->id)) {
						said.uses.push_back({ it->id, it->base, book.UsedAt(it->id) });
					}
				}
			}
			REX::INFO("ParkedSuits: the server is told of the {} placed frames that are our player's by their save", said.uses.size());
			outgoing.push_back(Protocol::Encode(said));
			toldSuits = true;
		}

		void NoteUsed(bool a_inSession)
		{
			std::vector<std::uint32_t> putIn;
			{
				std::scoped_lock l{ inboxLock };
				putIn.swap(inbox);
			}
			for (const auto id : putIn) {
				Used(FrameOf(id), a_inSession, "they put a piece on it");
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return;
			}
			const auto in = Equipment::PowerArmorFrameOf(player);
			const auto inId = in ? in->GetFormID() : 0;
			Note(FrameOf(inId), "they are in it");
			if (const auto was = std::exchange(worn, inId); was && *was != inId) {
				if (*was != 0) {
					outAt[*was] = Clock::now();
					Used(FrameOf(*was), a_inSession, "they got out of it");
				}
				Used(FrameOf(inId), a_inSession, "they got into it");
			}
			if (const auto last = player->lastUsedPowerArmor.get()) {
				Note(FrameOf(last->GetFormID()), "the last they used");
			}
		}

		// What the frames a plugin placed hold, of those our game runs and our player calls theirs.
		void SendKits()
		{
			const auto ours = NpcSync::OwnParkedFrames();
			std::erase_if(sent, [&](const auto& a_entry) { return std::ranges::find(ours, a_entry.first) == ours.end(); });
			std::erase_if(sentWorn, [&](std::uint32_t a_id) { return std::ranges::find(ours, a_id) == ours.end(); });
			for (const auto id : ours) {
				const auto frame = FrameOf(id);
				if (frame && worn == id && !sentWorn.contains(id)) {
					// Whose suit it is goes out as they get in, before it stands anywhere else; what it holds once they are out.
					outgoing.push_back(Protocol::Encode(Protocol::FrameKit{ .spawnId = id, .base = frame->GetObjectReference()->GetFormID(), .worn = true }, Protocol::MessageType::kReportFrameKit));
					sentWorn.insert(id);
					sent.erase(id);
				}
				if (!frame || worn == id || frame->IsDisabled() || NpcSync::InFrame(frame)) {
					continue;  // worn, its pieces are on the wearer: friends keep the look it had
				}
				if (const auto out = outAt.find(id); out != outAt.end()) {
					if (Clock::now() - out->second < PIECES_BACK) {
						continue;
					}
					outAt.erase(out);
				}
				auto kit = FrameLoans::KitOf(frame);
				if (!kit) {
					continue;
				}
				const auto before = sent.find(id);
				if (!FrameKit::Due(before != sent.end() ? std::optional<FrameKit::Kit>{ before->second } : std::nullopt, *kit)) {
					continue;
				}
				outgoing.push_back(Protocol::Encode(Protocol::FrameKit{ .spawnId = id, .kit = *kit, .base = frame->GetObjectReference()->GetFormID() }, Protocol::MessageType::kReportFrameKit));
				sentWorn.erase(id);
				++kitsSent;
				REX::INFO("ParkedSuits: our player's frame {:08X} holds {} pieces; friends' games are told", id, FrameKit::PiecesOf(*kit).items.size());
				sent[id] = std::move(*kit);
			}
		}

		// ---- Ours, where nobody here ever touched it and a friend's copy stands on it (FrameShare::Double) ----------

		// What it holds, stack by stack; none when it has no list to read.
		std::optional<std::vector<FrameShare::Held>> HeldBy(RE::TESObjectREFR* a_frame)
		{
			const auto list = a_frame->inventoryList;
			if (!list) {
				return std::nullopt;
			}
			std::vector<FrameShare::Held> out;
			RE::BSAutoReadLock            l{ list->rwLock };
			for (auto& entry : list->data) {
				for (auto stack = entry.object ? entry.stackData.get() : nullptr; stack; stack = stack->nextStack.get()) {
					const auto extra = stack->extra.get();
					const auto level = extra ? extra->GetByType<RE::ExtraLeveledItem>() : nullptr;
					out.push_back({ .base = entry.object->GetFormID(), .count = stack->GetCount(), .list = level ? level->levItem : 0, .plain = !extra, .armor = entry.object->Is(RE::ENUM_FORM_ID::kARMO) });
				}
			}
			return out;
		}

		// What its base fills it with.
		std::vector<FrameShare::Given> GivenBy(RE::TESObjectREFR* a_frame)
		{
			std::vector<FrameShare::Given> out;
			const auto                     base = a_frame->GetObjectReference()->As<RE::TESFurniture>();
			if (const auto container = base ? base->GetContainer() : nullptr) {
				container->ForEachContainerObject([&](RE::ContainerObject& a_entry) {
					if (a_entry.obj && a_entry.count > 0) {
						out.push_back({ .base = a_entry.obj->GetFormID(), .count = static_cast<std::uint32_t>(a_entry.count), .list = a_entry.obj->Is(RE::ENUM_FORM_ID::kLVLI) });
					}
					return true;
				});
			}
			return out;
		}

		FrameShare::Double DoubleOf(RE::TESObjectREFR* a_frame)
		{
			FrameShare::Double out{ .ours = NpcSync::FrameFacts(a_frame) };
			const auto         id = a_frame->GetFormID();
			out.ours.mine = Mine(a_frame);
			{
				std::scoped_lock l{ bookLock };
				out.usedHere = book.UsedAt(id) != 0;
			}
			out.lent = FrameLoans::LentOut(id);
			auto flags = EnableParents::ChangeFlags(a_frame);
			// Moved by this mod to where an NPC of the host's left it: nobody here touched it for that.
			if (const auto left = leftSpots.find(id); flags != EnableChain::CHANGES_UNKNOWN && left != leftSpots.end() && RemoteEdits::Within(RemoteEdits::Distance(out.ours.at, left->second), FrameShare::SAME_SPOT)) {
				flags &= ~FrameShare::PLACE_CHANGED;
			}
			out.changed = false;
			if (flags == EnableChain::CHANGES_UNKNOWN || (flags & FrameShare::ITEMS_CHANGED) != 0) {
				const auto held = HeldBy(a_frame);
				out.changed = flags == EnableChain::CHANGES_UNKNOWN || FrameShare::ChangedHere(flags, held, GivenBy(a_frame));
				out.bare = FrameShare::Bare(held);
			}
			out.parented = a_frame->extraList && a_frame->extraList->HasType(RE::EXTRA_DATA_TYPE::kEnableStateParent);
			return out;
		}

		void Show(std::uint32_t a_id)
		{
			const auto frame = FrameOf(a_id);
			if (const auto root = frame ? frame->Get3D() : nullptr; root && root->GetAppCulled()) {
				root->SetAppCulled(false);
			}
			++shown;
			REX::INFO("ParkedSuits: our frame {:08X} is drawn again; no friend's suit stands on it", a_id);
		}

		void ShowAll()
		{
			for (const auto& [id, copy] : hidden) {
				Show(id);
			}
			hidden.clear();
		}

		// The host's game: where each frame it saw an NPC in stands, once nobody is in it, and again when it has moved.
		void SendLeft()
		{
			const auto now = Clock::now();
			for (auto& [id, seen] : npcFrames) {
				const auto frame = FrameOf(id);
				if (!frame || frame->IsDisabled() || NpcSync::InFrame(frame)) {
					seen.inAt = frame ? now : seen.inAt;
					continue;
				}
				if (now - seen.inAt < PIECES_BACK || !frame->Get3D() || NpcSync::Owner(id) != NpcSync::LocalPlayer()) {
					continue;
				}
				const auto facts = DoubleOf(frame);
				if (facts.ours.mine || facts.usedHere || facts.ours.wornHere || facts.ours.lastUsed || facts.lent || facts.ours.quest) {
					continue;
				}
				const auto&               at = facts.ours.at;
				const FrameUseBook::Place place{ at.cell, at.worldspace, at.x, at.y, at.z, facts.ours.heading };
				const auto                before = seen.told.value_or(FrameUseBook::Place{});
				if (!place.IsFinite() || !FrameShare::Moved(seen.told.has_value(), { before.cell, before.worldspace, before.x, before.y, before.z }, before.heading, at, place.heading)) {
					continue;
				}
				seen.told = place;
				++leftSent;
				outgoing.push_back(Protocol::Encode(Protocol::FrameKit{ .spawnId = id, .base = frame->GetObjectReference()->GetFormID(), .left = place }, Protocol::MessageType::kReportFrameKit));
				REX::INFO("ParkedSuits: an NPC left frame {:08X} at ({:.0f},{:.0f},{:.0f}) in {:08X}, and no player of ours ever used it; the others are told", id, at.x, at.y, at.z, at.cell ? at.cell : at.worldspace);
			}
		}

		// Everyone else's: our own untouched frame goes to where the host's game says an NPC left it, once that spot is in our sight.
		void FollowLeft()
		{
			for (auto& [id, left] : leftThere) {
				const auto frame = left.done ? nullptr : FrameOf(id);
				if (!frame || frame->GetObjectReference()->GetFormID() != left.base) {
					continue;
				}
				const RemoteEdits::Spot spot{ left.at.cell, left.at.worldspace, left.at.x, left.at.y, left.at.z };
				const auto              facts = DoubleOf(frame);
				if (!FrameShare::Moved(true, facts.ours.at, facts.ours.heading, spot, left.at.heading)) {
					left.done = true;
					leftBrings.Forget(id);
					continue;
				}
				if (!FrameShare::FollowsNpc(facts, WorldSync::ContainerMenuOn(id))) {
					if (!std::exchange(left.refused, true)) {
						REX::INFO("ParkedSuits: an NPC left frame {:08X} at ({:.0f},{:.0f},{:.0f}) in the host's game; ours stays where it is for now ({})", id, spot.x, spot.y, spot.z, DescribeFrame(frame));
					}
					continue;
				}
				if (!NpcSync::InSight(spot) || !RetryBudget::Go(leftBrings.Ask(id, Clock::now()))) {
					continue;
				}
				const auto move = NpcSync::MoveOwnFrame(frame, spot, left.at.heading, false, "which an NPC walked off in");
				leftMoved += move == NpcSync::OwnFrameMove::kNudged || move == NpcSync::OwnFrameMove::kBrought ? 1 : 0;
			}
		}

		// Made anew from the copies that stand now: whatever is not on it is shown.
		void HideDoubles()
		{
			std::unordered_map<std::uint32_t, RE::ObjectRefHandle> now;
			for (const auto& copy : Spawns::SuitCopies()) {
				const auto ref = copy.handle.get();
				const auto ours = ref && !ref->IsDeleted() && ref->Get3D() && !ref->Get3D()->GetAppCulled() && ref->GetParentCell() ? FrameOf(copy.id) : nullptr;
				const auto root = ours && ours != ref.get() ? ours->Get3D() : nullptr;
				if (!root || !FrameShare::Hides(DoubleOf(ours), NpcSync::StandsAt(ref.get()))) {
					continue;
				}
				now[copy.id] = copy.handle;
				if (!root->GetAppCulled()) {
					root->SetAppCulled(true);  // a new 3D too: a cell loaded again brings one, drawn
				}
				if (!hidden.contains(copy.id)) {
					++hides;
					REX::INFO("ParkedSuits: our frame {:08X}, which nobody here used in this session, is not drawn while our copy {:08X} of player {}'s suit stands on it", copy.id, ref->GetFormID(), copy.owner);
				}
			}
			for (const auto& [id, copy] : hidden) {
				if (!now.contains(id)) {
					Show(id);
				}
			}
			hidden = std::move(now);
		}
	}

	bool Mine(RE::TESObjectREFR* a_frame)
	{
		if (!a_frame || !Equipment::IsPowerArmorFrame(a_frame->GetObjectReference())) {
			return false;
		}
		const auto suit = SuitOf(a_frame);
		{
			std::scoped_lock l{ bookLock };
			if (book.Has(suit)) {
				return true;
			}
		}
		const auto now = Clock::now();
		if (const auto asked = notByPlace.find(suit.id); asked != notByPlace.end() && now - asked->second < PLACE_AGAIN) {
			return false;
		}
		// The settlement last: the nearest workbench is a search.
		SuitBook::Standing facts{ .copy = IsCopy(a_frame), .holdsItems = WorkshopSync::HoldsAnything(a_frame) };
		facts.ownSettlement = !facts.copy && facts.holdsItems && InOwnSettlement(a_frame);
		if (SuitBook::MineByPlace(facts)) {
			notByPlace.erase(suit.id);
			Note(a_frame, "parked in their settlement");
			return true;
		}
		notByPlace[suit.id] = now;
		return false;
	}

	void OnPutIn(std::uint32_t a_container)
	{
		std::scoped_lock l{ inboxLock };
		if (inbox.size() < MAX_INBOX && std::ranges::find(inbox, a_container) == inbox.end()) {
			inbox.push_back(a_container);
		}
	}

	void Frame(bool a_inSession)
	{
		const auto now = Clock::now();
		if (now < nextLook) {
			return;
		}
		nextLook = now + LOOK_INTERVAL;
		NoteUsed(a_inSession);
		if (!a_inSession) {
			return;
		}
		if (const auto player = RE::PlayerCharacter::GetSingleton(); !toldSuits && player && player->GetParentCell()) {
			TellSuits();
		}
		if (now >= nextRead) {
			nextRead = now + FrameKit::READ_INTERVAL;
			SendKits();
		}
		if (NpcSync::Hosting()) {
			SendLeft();
		} else {
			FollowLeft();
		}
		HideDoubles();
	}

	void OnNpcIn(std::uint32_t a_frame)
	{
		if (npcFrames.size() < MAX_HEARD || npcFrames.contains(a_frame)) {
			npcFrames[a_frame].inAt = Clock::now();
		}
	}

	bool KeepsSpot(std::uint32_t a_id, const RemoteEdits::Spot& a_spot)
	{
		const auto frame = FrameOf(a_id);
		// Where it stands first: the rest is asked of the save's and the world's books.
		return frame && RemoteEdits::Within(RemoteEdits::Distance(NpcSync::StandsAt(frame), a_spot), FrameShare::SAME_SPOT) && FrameShare::KeepsSpot(DoubleOf(frame), a_spot);
	}

	bool TakesState(const Protocol::ActorState& a_state, std::uint32_t a_owner)
	{
		const auto told = heard.find(a_state.refId);
		if (told == heard.end() || told->second.player != a_owner) {
			Spawns::DropPlacedSuit(a_state.refId);  // another's by now, and not told as a suit of theirs
			return false;
		}
		if (!Equipment::IsPowerArmorFrame(RE::TESForm::GetFormByID(told->second.base))) {
			return false;
		}
		if (Spawns::PlacedSuit(a_state, a_owner, told->second.base) == Spawns::Suit::kNew && !told->second.kit.empty()) {
			Spawns::OnFrameKit({ .playerId = a_owner, .spawnId = a_state.refId, .kit = told->second.kit });
		}
		return true;  // ours is never moved to where a friend's own suit stands, even with no room for a copy
	}

	std::vector<std::pair<std::uint32_t, RE::ObjectRefHandle>> Hidden()
	{
		return { hidden.begin(), hidden.end() };
	}

	void OnFrameKit(const Protocol::FrameKit& a_kit)
	{
		if (a_kit.left) {
			++leftHeard;
			if (NpcSync::Hosting()) {
				OnNpcIn(a_kit.spawnId);  // ours to say again, from where it stands now
			} else if (leftThere.size() < MAX_HEARD || leftThere.contains(a_kit.spawnId)) {
				leftThere[a_kit.spawnId] = { .base = a_kit.base, .at = *a_kit.left };
				leftSpots[a_kit.spawnId] = { a_kit.left->cell, a_kit.left->worldspace, a_kit.left->x, a_kit.left->y, a_kit.left->z };
				leftBrings.Forget(a_kit.spawnId);
			}
			return;
		}
		leftThere.erase(a_kit.spawnId);  // a player's now
		npcFrames.erase(a_kit.spawnId);
		if (a_kit.leftOver) {
			return;
		}
		if (!heard.contains(a_kit.spawnId) && heard.size() >= MAX_HEARD) {
			return;
		}
		++kitsHeard;
		auto& suit = heard[a_kit.spawnId];
		if (suit.player != a_kit.playerId) {
			suit = { .player = a_kit.playerId };
		}
		suit.base = a_kit.base;
		if (a_kit.worn) {
			return;  // its look stays as it was told last
		}
		suit.kit = a_kit.kit;
		if (Spawns::IsPlacedSuit(a_kit.spawnId)) {
			Spawns::OnFrameKit(a_kit);
		}
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void OnGameLoaded()
	{
		hidden.clear();  // on 3D of the world before
		for (auto& [id, seen] : npcFrames) {
			seen.told.reset();
		}
		for (auto& [id, left] : leftThere) {
			left.done = left.refused = false;
		}
		leftBrings.Clear();
		sent.clear();
		sentWorn.clear();
		notByPlace.clear();
		outAt.clear();
		worn.reset();  // in one as the save was made: no use of it now
		toldSuits = false;
	}

	void Reset()
	{
		ShowAll();
		npcFrames.clear();
		leftThere.clear();
		leftSpots.clear();
		leftBrings.Clear();
		heard.clear();
		sent.clear();
		sentWorn.clear();
		outgoing.clear();
		notByPlace.clear();
		toldSuits = false;
	}

	std::vector<std::uint8_t> SaveRecord()
	{
		std::scoped_lock l{ bookLock };
		return SuitBook::Encode(book.All());
	}

	void LoadRecord(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve)
	{
		const auto suits = SuitBook::Decode(a_bytes);
		if (!suits) {
			REX::WARN("ParkedSuits: the save's record of our player's suits could not be read ({} bytes); ignored", a_bytes.size());
			return;
		}
		std::scoped_lock l{ bookLock };
		for (const auto& suit : *suits) {
			const auto id = a_resolve(suit.id);
			const auto base = a_resolve(suit.base);
			if (id && base) {
				book.Note({ *id, *base });
			}
		}
		REX::INFO("ParkedSuits: the save names {} suits of our player's", suits->size());
	}

	std::vector<std::uint8_t> SaveTimes()
	{
		std::scoped_lock l{ bookLock };
		return SuitBook::EncodeTimes(SuitBook::TimesOf(book));
	}

	void LoadTimes(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve)
	{
		const auto times = SuitBook::DecodeTimes(a_bytes);
		if (!times) {
			REX::WARN("ParkedSuits: the save's record of when our player's suits were used could not be read ({} bytes); ignored", a_bytes.size());
			return;
		}
		std::scoped_lock l{ bookLock };
		for (const auto& time : *times) {
			if (const auto id = a_resolve(time.id)) {
				book.Use(*id, time.at);
			}
		}
	}

	void RevertRecord()
	{
		std::scoped_lock l{ bookLock };
		book.Clear();
	}

	std::string DescribeFrame(RE::TESObjectREFR* a_frame)
	{
		const auto id = a_frame->GetFormID();
		const auto facts = DoubleOf(a_frame);
		const auto root = a_frame->Get3D();
		std::uint32_t copy = 0;
		for (const auto& one : Spawns::SuitCopies()) {
			if (const auto ref = one.id == id ? one.handle.get() : nullptr) {
				copy = ref->GetFormID();
			}
		}
		const auto held = HeldBy(a_frame).value_or(std::vector<FrameShare::Held>{});
		const auto rolled = std::ranges::count_if(held, [](const FrameShare::Held& a_one) { return a_one.list != 0; });
		return std::format("stacks={} rolled={} changed={} bare={} changes={:08X} untouched={} mine={} usedHere={} lent={} drawn={} hidden={} copy={:08X}", held.size(), rolled, facts.changed, facts.bare, EnableParents::ChangeFlags(a_frame), FrameShare::Untouched(facts), facts.ours.mine, facts.usedHere, facts.lent,
			root && !root->GetAppCulled(), hidden.contains(id), copy);
	}

	std::string Describe()
	{
		std::scoped_lock l{ bookLock };
		return std::format("suits: own={} usesSent={} told={} kitsSent={} kitsHeard={} hides={} hiddenNow={} shownAgain={} npcLeftSent={} npcLeftHeard={} npcLeftMoved={}", book.All().size(), usesSent, toldSuits, kitsSent, kitsHeard, hides, hidden.size(), shown, leftSent, leftHeard, leftMoved);
	}
}
