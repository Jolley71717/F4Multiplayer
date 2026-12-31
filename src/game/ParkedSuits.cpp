#include "game/ParkedSuits.h"

#include "game/Equipment.h"
#include "game/FrameKit.h"
#include "game/FrameLoans.h"
#include "game/NpcSync.h"
#include "game/SaveGuard.h"
#include "game/Spawns.h"
#include "game/SuitBook.h"
#include "game/WorkshopSync.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <mutex>
#include <optional>
#include <unordered_map>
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

		std::mutex                 bookLock;  // the save's and the load's threads read and fill it
		SuitBook::Book             book;
		std::mutex                 inboxLock;
		std::vector<std::uint32_t> inbox;

		struct Heard
		{
			std::uint32_t player = 0;
			FrameKit::Kit kit;
			std::uint32_t number = 0;
		};
		struct Drawn
		{
			const void*                root = nullptr;  // the 3D it was drawn on, compared only
			std::uint32_t              number = 0;
			std::vector<std::uint32_t> mods;  // as the frame listed them once drawn: other ones there mean the engine drew ours again
		};
		std::unordered_map<std::uint32_t, FrameKit::Kit>     sent;
		std::unordered_map<std::uint32_t, Heard>             heard;
		std::unordered_map<std::uint32_t, Drawn>             drawn;
		std::unordered_map<std::uint32_t, Clock::time_point> notByPlace;
		std::vector<std::vector<std::uint8_t>>               outgoing;
		Clock::time_point                                    nextLook{};
		Clock::time_point                                    nextRead{};
		std::uint32_t                                        numbered = 0;
		std::uint32_t                                        kitsSent = 0, kitsHeard = 0, shown = 0, putBack = 0;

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

		SuitBook::Suit SuitOf(RE::TESObjectREFR* a_frame) { return { a_frame->GetFormID(), a_frame->GetObjectReference()->GetFormID() }; }

		void Note(RE::TESObjectREFR* a_frame, const char* a_why)
		{
			if (!a_frame || IsCopy(a_frame)) {
				return;
			}
			const auto       suit = SuitOf(a_frame);
			std::scoped_lock l{ bookLock };
			if (book.Note(suit)) {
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

		void NoteUsed()
		{
			std::vector<std::uint32_t> putIn;
			{
				std::scoped_lock l{ inboxLock };
				putIn.swap(inbox);
			}
			for (const auto id : putIn) {
				Note(FrameOf(id), "they put a piece on it");
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return;
			}
			if (const auto worn = Equipment::PowerArmorFrameOf(player)) {
				Note(FrameOf(worn->GetFormID()), "they are in it");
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
			for (const auto id : ours) {
				const auto frame = FrameOf(id);
				if (!frame || frame->IsDisabled() || NpcSync::InFrame(frame)) {
					continue;  // worn, its pieces are on the wearer: friends keep the look it had
				}
				auto kit = FrameLoans::KitOf(frame);
				if (!kit) {
					continue;
				}
				const auto before = sent.find(id);
				if (!FrameKit::Due(before != sent.end() ? std::optional<FrameKit::Kit>{ before->second } : std::nullopt, *kit)) {
					continue;
				}
				outgoing.push_back(Protocol::Encode(Protocol::FrameKit{ 0, id, *kit }, Protocol::MessageType::kReportFrameKit));
				++kitsSent;
				REX::INFO("ParkedSuits: our player's frame {:08X} holds {} pieces; friends' games are told", id, FrameKit::PiecesOf(*kit).items.size());
				sent[id] = std::move(*kit);
			}
		}

		void PutBack(std::uint32_t a_id)
		{
			const auto was = drawn.find(a_id);
			if (was == drawn.end()) {
				return;
			}
			const auto frame = FrameOf(a_id);
			if (frame && frame->Get3D() && frame->Get3D() == was->second.root) {
				Equipment::DrawOwnPieces(frame);
				++putBack;
				REX::INFO("ParkedSuits: frame {:08X} shows our own pieces again", a_id);
			}
			drawn.erase(was);
		}

		void PutAllBack()
		{
			while (!drawn.empty()) {
				PutBack(drawn.begin()->first);
			}
		}

		void ShowKits()
		{
			for (const auto& [id, kit] : heard) {
				const auto frame = FrameOf(id);
				const auto root = frame ? frame->Get3D() : nullptr;
				const auto was = drawn.find(id);
				const bool same = was != drawn.end() && root && was->second.root == root;
				const SuitBook::LookFacts facts{ .heard = true,
					.theirs = NpcSync::Owner(id) == kit.player,
					.here = root != nullptr,
					.inUse = frame && (frame->IsDisabled() || NpcSync::InFrame(frame)),
					.shown = same && was->second.number == kit.number && Equipment::FrameLook(frame) == was->second.mods,
					.drawn = same };
				switch (SuitBook::ChooseLook(facts)) {
				case SuitBook::Look::kLeave:
					break;
				case SuitBook::Look::kOurs:
					PutBack(id);
					break;
				case SuitBook::Look::kTheirs:
					{
						const auto on = Equipment::DrawFramePieces(frame, kit.kit);
						drawn[id] = { root, kit.number, Equipment::FrameLook(frame) };
						++shown;
						REX::INFO("ParkedSuits: our frame {:08X} shows player {}'s pieces ({} parts drawn); what it holds here is as it was", id, kit.player, on);
						break;
					}
				}
			}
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
		NoteUsed();
		if (!a_inSession) {
			return;
		}
		if (now >= nextRead) {
			nextRead = now + FrameKit::READ_INTERVAL;
			SendKits();
		}
		ShowKits();
	}

	void OnFrameKit(const Protocol::FrameKit& a_kit)
	{
		if (!heard.contains(a_kit.spawnId) && heard.size() >= MAX_HEARD) {
			return;
		}
		++kitsHeard;
		heard[a_kit.spawnId] = { a_kit.playerId, a_kit.kit, ++numbered };
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void BeforeSaveOrLoad()
	{
		PutAllBack();
	}

	void OnGameLoaded()
	{
		drawn.clear();  // on 3D of the world before
		sent.clear();
		notByPlace.clear();
	}

	void Reset()
	{
		PutAllBack();
		heard.clear();
		sent.clear();
		outgoing.clear();
		notByPlace.clear();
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

	void RevertRecord()
	{
		std::scoped_lock l{ bookLock };
		book.Clear();
	}

	std::string Describe()
	{
		std::scoped_lock l{ bookLock };
		return std::format("suits: own={} kitsSent={} kitsHeard={} shown={} drawnNow={} putBack={}", book.All().size(), kitsSent, kitsHeard, shown, drawn.size(), putBack);
	}
}
