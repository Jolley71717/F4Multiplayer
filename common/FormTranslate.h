#pragma once

#include "FormIds.h"
#include "Protocol.h"
#include "StoryWire.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <tuple>
#include <vector>

// Each game's edge between its own form IDs and the session's (FormIds.h): every packet a game sends goes through
// Translate(kToSession) and every packet it gets through Translate(kToLocal), before anything reads it, so the rest of
// the game only ever sees its own IDs, and the server only the session's. With the same plugins in the same places
// (the usual case) nothing is decoded at all.
//
// What has no ID on the other side (a form of a plugin that game lacks) is skipped, never guessed:
// - a message about it is dropped: an NPC's death, a door, a shot by it, a friend standing in a mod's cell;
// - an entry of a list is left out: one NPC of a batch of states, an item someone wears, a head part;
// - a detail becomes 0, which every message reads as none: a gun's sound, the weather, a hair colour, a location;
// - a container change the server numbered keeps its number, emptied (Protocol::IsEmpty): the ledger counts it and
//   applies nothing, so the count of changes stays the server's;
// - a weapon or armor a game names by its place in a list keeps that place, blank (Protocol::IsBlankGear): the ones after it
//   keep their numbers.
// Result says what was skipped, and which IDs had none, for the log. Free of the game: tests/FormTranslateTests.cpp.
namespace FormTranslate
{
	enum class Way
	{
		kToSession,  // ours, going out
		kToLocal,    // the session's, coming in
	};

	struct Result
	{
		enum class Kind
		{
			kSame,     // send or read the packet as it is
			kChanged,  // send or read `packet` instead
			kDropped,  // its subject has no ID on the other side: neither
		};
		Kind                       kind = Kind::kSame;
		std::vector<std::uint8_t>  packet;
		std::uint32_t              entries = 0;  // list entries left out (and container changes emptied, gear made blank)
		std::uint32_t              fields = 0;   // details set to none
		std::vector<std::uint32_t> unmapped;     // the IDs that had none, in the numbering they came in (the first few)
		// The players whose state was left out of a PlayerStates because the cell or worldspace it names has no ID on this
		// side: they are somewhere this game lacks, which is not the same as their states not coming (RemotePlayers).
		std::vector<std::uint32_t> placeless;
	};

	inline constexpr std::size_t MAX_UNMAPPED_KEPT = 8;

	namespace detail
	{
		using Protocol::MessageType;

		struct Context
		{
			const FormIds::Mapper& mapper;
			Way                    way;
			Result&                out;
			bool                   changed = false;

			std::optional<std::uint32_t> Map(std::uint32_t a_id)
			{
				auto mapped = way == Way::kToSession ? mapper.ToSession(a_id) : mapper.ToLocal(a_id);
				if (!mapped && out.unmapped.size() < MAX_UNMAPPED_KEPT && !std::ranges::contains(out.unmapped, a_id)) {
					out.unmapped.push_back(a_id);
				}
				return mapped;
			}

			// What the message is about (0 stays 0): false when it has no ID on the other side.
			bool Key(std::uint32_t& a_id)
			{
				if (a_id == 0) {
					return true;
				}
				const auto mapped = Map(a_id);
				if (!mapped) {
					return false;
				}
				changed = changed || *mapped != a_id;
				a_id = *mapped;
				return true;
			}

			// A detail: none (0) when it has no ID on the other side. False then.
			bool Detail(std::uint32_t& a_id)
			{
				if (Key(a_id)) {
					return true;
				}
				a_id = 0;
				++out.fields;
				changed = true;
				return false;
			}

			// The entries a_keep keeps (it maps their IDs as it goes).
			template <class T, class Keep>
			void Entries(std::vector<T>& a_list, Keep a_keep)
			{
				const auto left = std::erase_if(a_list, [&](T& a_entry) { return !a_keep(a_entry); });
				out.entries += static_cast<std::uint32_t>(left);
				changed = changed || left != 0;
			}

			void Ids(std::vector<std::uint32_t>& a_list)
			{
				Entries(a_list, [&](std::uint32_t& a_id) { return Key(a_id); });
			}

			// A container change: both its IDs, or emptied (a numbered one) / dropped (a report).
			bool Change(Protocol::ContainerChange& a_change)
			{
				auto container = a_change.container;
				auto item = a_change.item;
				if (Key(container) && Key(item)) {
					a_change.container = container;
					a_change.item = item;
					return true;
				}
				return false;
			}

			void Numbered(Protocol::IndexedContainerChange& a_change)
			{
				if (!Change(a_change.change)) {
					a_change.change = {};
					++out.entries;
					changed = true;
				}
			}

			bool Place(std::uint32_t& a_cell, std::uint32_t& a_worldspace) { return Key(a_cell) && Key(a_worldspace); }
		};

		// The packet a translated message makes, or the verdict.
		template <class T, class Decode, class Map, class Encode>
		void Apply(std::span<const std::uint8_t> a_packet, Context& a_ctx, Decode a_decode, Map a_map, Encode a_encode)
		{
			auto msg = a_decode(a_packet);
			if (!msg) {
				return;  // as it is: the reader refuses it as it would have
			}
			if (!a_map(static_cast<T&>(*msg))) {
				a_ctx.out.kind = Result::Kind::kDropped;
				return;
			}
			if (a_ctx.changed) {
				a_ctx.out.kind = Result::Kind::kChanged;
				a_ctx.out.packet = a_encode(static_cast<const T&>(*msg));
			}
		}

		inline bool MapWorn(Context& a_ctx, std::vector<std::uint32_t>& a_items, std::vector<Protocol::ItemMods>& a_mods)
		{
			a_ctx.Ids(a_items);
			// The mods of an item left out go with it (its ID has none either); the rest follow their item's new ID.
			a_ctx.Entries(a_mods, [&](Protocol::ItemMods& a_entry) {
				if (!a_ctx.Key(a_entry.item)) {
					return false;
				}
				a_ctx.Entries(a_entry.mods, [&](Protocol::ItemMod& a_mod) { return a_ctx.Key(a_mod.mod); });
				return true;
			});
			return true;
		}

		inline bool MapEquipment(Context& a_ctx, Protocol::Equipment& a_msg) { return MapWorn(a_ctx, a_msg.items, a_msg.mods); }

		// Furniture whose base has no ID on the other side is no seat there; a reference with none is found by base and place.
		inline void MapSeat(Context& a_ctx, std::optional<Protocol::Seat>& a_seat)
		{
			if (!a_seat) {
				return;
			}
			if (!a_ctx.Key(a_seat->base)) {
				a_seat.reset();
				++a_ctx.out.fields;
				a_ctx.changed = true;
			} else {
				a_ctx.Detail(a_seat->ref);
			}
		}

		inline bool MapStatus(Context& a_ctx, Protocol::PlayerStatus& a_msg)
		{
			a_ctx.Detail(a_msg.location);
			a_ctx.Detail(a_msg.cell);
			a_ctx.Detail(a_msg.powerArmorFrame);
			a_ctx.Detail(a_msg.powerArmorFrameRef);
			a_ctx.Detail(a_msg.talkingTo);  // none when the NPC has no id here: no claim on it
			if (a_msg.parked) {
				auto& parked = *a_msg.parked;
				if (!a_ctx.Key(parked.base) || !a_ctx.Place(parked.cell, parked.worldspace)) {
					a_msg.parked.reset();
					++a_ctx.out.fields;
					a_ctx.changed = true;
				} else {
					a_ctx.Detail(parked.ref);  // none: found by base and place, as one made in their game
				}
			}
			MapSeat(a_ctx, a_msg.seat);
			return true;
		}

		inline bool MapLine(Context& a_ctx, Protocol::Line& a_msg)
		{
			if (!a_ctx.Key(a_msg.speaker)) {
				return false;
			}
			// A line whose recording is of a plugin we lack is shown as text only.
			if (!a_ctx.Detail(a_msg.info)) {
				a_msg.response = 0;
				a_msg.voiceType = 0;
			} else {
				a_ctx.Detail(a_msg.voiceType);
			}
			return true;
		}

		inline bool MapFace(Context& a_ctx, Protocol::Face& a_msg)
		{
			if (!a_ctx.Key(a_msg.race)) {
				return false;  // the look only applies to a stand-in of the same race
			}
			a_ctx.Ids(a_msg.headParts);
			a_ctx.Detail(a_msg.hairColor);
			a_ctx.Detail(a_msg.facialHairColor);
			a_ctx.Detail(a_msg.faceDetails);
			a_ctx.Detail(a_msg.skin);  // the race's skin, as without a skin of their own (LooksMenu's overlays name no form)
			return true;
		}

		// An item given by dropping it: its base, every mod and its place, or not at all. A copy without one of its mods
		// would be another item (the giver's legendary, say, as a plain gun), and the receiving game makes a copy only of
		// an item whose base and every mod it has anyway (Drops). A gift's container too: a game that lacks it never hears
		// of the gift (GiftBook).
		inline bool MapDrop(Context& a_ctx, Protocol::DroppedItem& a_item)
		{
			if (!a_ctx.Key(a_item.base) || !a_ctx.Place(a_item.cell, a_item.worldspace)) {
				return false;
			}
			if (a_item.holder != 0 && !a_ctx.Key(a_item.holder)) {
				return false;
			}
			return std::ranges::all_of(a_item.mods, [&](Protocol::ItemMod& a_mod) { return a_ctx.Key(a_mod.mod); });
		}

		// The first of the item's forms, its base or a mod, that has no ID here; 0: it has them all.
		inline std::uint32_t LackedOf(const Protocol::DroppedItem& a_item, const FormIds::Mapper& a_mapper)
		{
			if (!a_mapper.ToLocal(a_item.base)) {
				return a_item.base;
			}
			const auto mod = std::ranges::find_if(a_item.mods, [&](const Protocol::ItemMod& a_mod) { return !a_mapper.ToLocal(a_mod.mod); });
			return mod != a_item.mods.end() ? mod->mod : 0;
		}

		// Gear in shared storage: its base and every mod, or not at all, as a drop. A number (GearNames::first,
		// GearNumbers::Numbered::number) is no form, though the session's look like runtime ones: never translated.
		inline bool MapGear(Context& a_ctx, Protocol::GearEntry& a_entry)
		{
			return a_ctx.Key(a_entry.base) && std::ranges::all_of(a_entry.mods, [&](Protocol::ItemMod& a_mod) { return a_ctx.Key(a_mod.mod); });
		}

		// A lent frame's kit: an item whose base or any mod the other side lacks is left out, as a drop of it would be (the
		// borrower wears fewer pieces; the return says those were not found, and the owner's stay as they are). The slots
		// of the rest stay, so the return still answers for each by the owner's number.
		inline bool MapLending(Context& a_ctx, Protocol::FrameLending& a_msg)
		{
			if (!a_ctx.Key(a_msg.spawnId)) {
				return false;  // a placed frame of a plugin the other side lacks (a spawn id stays)
			}
			a_ctx.Entries(a_msg.kit, [&](Protocol::LentItem& a_item) {
				return a_ctx.Key(a_item.base) && std::ranges::all_of(a_item.mods, [&](Protocol::ItemMod& a_mod) { return a_ctx.Key(a_mod.mod); });
			});
			return true;
		}

		// The pieces on a frame a game made (0.33.0). An item whose base or any mod the other side lacks is left out, as in
		// a loan's kit, and the copy there shows one piece fewer.
		inline bool MapFrameKit(Context& a_ctx, Protocol::FrameKit& a_msg)
		{
			if (!a_ctx.Key(a_msg.spawnId)) {
				return false;  // a frame of a plugin the other side lacks (a spawn id stays)
			}
			if (a_msg.base != 0 && !a_ctx.Key(a_msg.base)) {
				return false;  // or a frame placed from a base of one
			}
			if (a_msg.left && !a_ctx.Place(a_msg.left->cell, a_msg.left->worldspace)) {
				return false;  // or left in a place the other side lacks
			}
			a_ctx.Entries(a_msg.kit, [&](Protocol::LentItem& a_item) {
				return a_ctx.Key(a_item.base) && std::ranges::all_of(a_item.mods, [&](Protocol::ItemMod& a_mod) { return a_ctx.Key(a_mod.mod); });
			});
			return true;
		}

		// What a player rides (0.35.0). A bird or a quest of a plugin the other side lacks is left unnamed (a spawn id stays): they
		// ride something no game here has.
		inline bool MapRide(Context& a_ctx, Protocol::Ride& a_msg)
		{
			a_ctx.Detail(a_msg.vehicle);
			if (a_msg.quest != 0 && !a_ctx.Detail(a_msg.quest)) {
				a_msg.alias = 0;
			}
			return true;
		}

		// A return's place, or none (both 0): the owner's game then puts its frame back where it was lent from.
		inline bool MapReturn(Context& a_ctx, Protocol::FrameReturn& a_msg)
		{
			if (!a_ctx.Key(a_msg.spawnId)) {
				return false;  // as MapLending
			}
			auto cell = a_msg.cell;
			auto worldspace = a_msg.worldspace;
			if (a_ctx.Place(cell, worldspace)) {
				a_msg.cell = cell;
				a_msg.worldspace = worldspace;
			} else {
				a_msg.cell = 0;
				a_msg.worldspace = 0;
				++a_ctx.out.fields;
				a_ctx.changed = true;
			}
			return true;
		}

		// A pickup's place, or none when its cell or worldspace has no ID on the other side: the pickup still goes, judged
		// by the receiver's own copy of the item (RemoteEdits::PickupNear).
		inline bool MapPickupPlace(Context& a_ctx, Protocol::RefPickedUp& a_msg)
		{
			if (!a_msg.placed) {
				return true;
			}
			auto cell = a_msg.cell;
			auto worldspace = a_msg.worldspace;
			if (a_ctx.Place(cell, worldspace)) {
				a_msg.cell = cell;
				a_msg.worldspace = worldspace;
			} else {
				a_msg.placed = false;
				a_msg.cell = 0;
				a_msg.worldspace = 0;
				a_msg.position = {};
				++a_ctx.out.fields;
				a_ctx.changed = true;
			}
			return true;
		}

		// A ping: its place, or not at all. For an NPC or an item, the target and its base are details (a ping of one the
		// other game can't name shows as its name at the spot); a friend's target is a player id, no form.
		inline bool MapPing(Context& a_ctx, Protocol::Ping& a_msg)
		{
			if (!a_ctx.Place(a_msg.cell, a_msg.worldspace)) {
				return false;
			}
			if (a_msg.kind == Protocol::PingKind::kActor || a_msg.kind == Protocol::PingKind::kItem) {
				a_ctx.Detail(a_msg.target);
				a_ctx.Detail(a_msg.base);
			}
			return true;
		}

		// A radiant's start: its quest, or not at all. A fill the other side can't name becomes RADIANT_UNSHARED_REF, which
		// no game resolves (a location included): the receiver treats it as one it doesn't have (RadiantRules::MakePlan
		// falls back for an alias each game picks, and leaves the others), never as an empty alias, which a left-out fill or
		// 0 would read as.
		inline bool MapRadiantStart(Context& a_ctx, Protocol::RadiantStart& a_msg)
		{
			if (!a_ctx.Key(a_msg.quest)) {
				return false;
			}
			for (auto& fill : a_msg.fills) {
				if (fill.form == 0 || fill.form == Protocol::RADIANT_UNSHARED_REF) {
					continue;
				}
				if (!a_ctx.Key(fill.form)) {
					fill.form = Protocol::RADIANT_UNSHARED_REF;
					++a_ctx.out.fields;
					a_ctx.changed = true;
				}
			}
			return true;
		}

		// A planned quest's picks: what the other side can't name is said to be so, never left out.
		inline bool MapStoryPicks(Context& a_ctx, Protocol::StoryPicks& a_msg)
		{
			if (!a_ctx.Key(a_msg.quest)) {
				return false;
			}
			for (auto& fill : a_msg.fills) {
				if (fill.form != 0 && fill.form != Protocol::RADIANT_UNSHARED_REF && !a_ctx.Key(fill.form)) {
					fill.form = Protocol::RADIANT_UNSHARED_REF;
					++a_ctx.out.fields;
					a_ctx.changed = true;
				}
			}
			return true;
		}

		inline bool MapWorkshopItem(Context& a_ctx, Protocol::WorkshopItem& a_item)
		{
			return a_ctx.Key(a_item.refId) && a_ctx.Key(a_item.base) && a_ctx.Key(a_item.workshop);
		}

		// A slot whose NPC the other side lacks becomes 0 with its bit kept (the roll is not whole there). Without the NPC it
		// was placed as there is no roll to make: the slots go. A faction it lacks is left out.
		inline bool MapIdentity(Context& a_ctx, Protocol::NpcIdentity& a_msg)
		{
			if (!a_ctx.Key(a_msg.refId)) {
				return false;
			}
			if (a_msg.originalBase != 0 && !a_ctx.Detail(a_msg.originalBase)) {
				a_msg.mask = 0;
				a_msg.templates = {};
			}
			for (auto& slot : a_msg.templates) {
				a_ctx.Detail(slot);
			}
			a_ctx.Entries(a_msg.factions, [&](Protocol::FactionRank& a_entry) { return a_ctx.Key(a_entry.faction); });
			return true;
		}

		// A stage: its quest, or not at all; a global it carries that the other side can't name is left out (the receiver
		// then sets no stage that needed it: StageRules::PlanCarry).
		inline bool MapQuestStage(Context& a_ctx, Protocol::QuestStage& a_stage)
		{
			if (!a_ctx.Key(a_stage.quest)) {
				return false;
			}
			a_ctx.Entries(a_stage.globals, [&](Protocol::StageGlobal& a_global) { return a_ctx.Key(a_global.global); });
			return true;
		}

		inline bool MapWorldState(Context& a_ctx, Protocol::WorldState& a_msg)
		{
			a_ctx.Ids(a_msg.deadActors);
			for (auto& change : a_msg.containerChanges) {
				a_ctx.Numbered(change);
			}
			a_ctx.Ids(a_msg.pickedUp);
			a_ctx.Entries(a_msg.refStates, [&](Protocol::RefState& a_state) { return a_ctx.Key(a_state.refId); });
			a_ctx.Entries(a_msg.questStages, [&](Protocol::QuestStage& a_stage) { return MapQuestStage(a_ctx, a_stage); });
			a_ctx.Entries(a_msg.raidDead, [&](Protocol::RaidDead& a_dead) { return a_ctx.Key(a_dead.settler); });
			return true;
		}

		// Raids on settlements, less those whose workbench the other side can't name and the settlers it can't, in order again.
		inline void MapRaids(Context& a_ctx, std::vector<Protocol::SettlementRaid>& a_raids)
		{
			a_ctx.Entries(a_raids, [&](Protocol::SettlementRaid& a_raid) {
				a_ctx.Ids(a_raid.settlers);
				std::ranges::sort(a_raid.settlers);
				return a_ctx.Key(a_raid.bench);
			});
			std::ranges::sort(a_raids, {}, [](const Protocol::SettlementRaid& a_raid) { return std::tuple{ a_raid.bench, a_raid.raider, a_raid.over }; });
		}
	}

	// A packet in the other numbering (see the top). Every message type is here: one added to the enum and not here stops
	// the build (C4062 made an error for this switch; gcc's -Wswitch), so no new message carries raw form IDs by mistake.
#ifdef _MSC_VER
#	pragma warning(push)
#	pragma warning(error : 4062)
#else
#	pragma GCC diagnostic push
#	pragma GCC diagnostic error "-Wswitch"
#endif
	inline Result Translate(std::span<const std::uint8_t> a_packet, const FormIds::Mapper& a_mapper, Way a_way)
	{
		using namespace Protocol;
		using detail::Apply;
		Result out;
		if (a_mapper.Identity()) {
			return out;
		}
		const auto type = PeekType(a_packet);
		if (!type) {
			return out;
		}
		detail::Context ctx{ a_mapper, a_way, out };
		const auto      as = [&](auto a_encode) { return [a_encode, t = *type](const auto& a_msg) { return a_encode(a_msg, t); }; };
		const auto      plain = [](const auto& a_msg) { return Protocol::Encode(a_msg); };
		const auto      typed = as([](const auto& a_msg, MessageType a_type) { return Protocol::Encode(a_msg, a_type); });

		switch (*type) {
		// No form IDs: as they are. The hello goes out before the session's table is known: the server translates its
		// one form ID (the appearance) itself, from the hello's own list.
		case MessageType::kHello:
		case MessageType::kRequestWorldState:
		case MessageType::kReportXp:
		case MessageType::kPingWord:
		case MessageType::kPingWordOf:
		case MessageType::kReportTogether:
		case MessageType::kTogether:
		case MessageType::kReportChat:
		case MessageType::kChat:
		case MessageType::kAskChoice:
		case MessageType::kChoiceAnswer:
		case MessageType::kHeartbeat:
		case MessageType::kRevive:
		case MessageType::kVoice:
		case MessageType::kRename:
		case MessageType::kRequestLoadOrder:
		case MessageType::kWelcome:
		case MessageType::kChallenge:
		case MessageType::kJoinWait:
		case MessageType::kReportVitals:
		case MessageType::kPlayerVitals:
		case MessageType::kPasswordProof:
		case MessageType::kReject:
		case MessageType::kPlayerLeft:
		case MessageType::kStoryOffer:
		case MessageType::kStoryAsk:
		case MessageType::kPlayerReloaded:
		case MessageType::kPartyXp:
		case MessageType::kHeartbeatAck:
		case MessageType::kSessionWorld:
		case MessageType::kSessionRules:
		case MessageType::kRevived:
		case MessageType::kVoiceRelay:
		case MessageType::kRenamed:
		case MessageType::kLoadOrder:
		case MessageType::kPluginTable:
		// Drops by drop ID and nonce, and the host controls: player ids, ban ids and a password.
		case MessageType::kClaimDrop:
		case MessageType::kDropRecord:
		case MessageType::kDropGone:
		case MessageType::kHostCommand:
		case MessageType::kRequestHostInfo:
		case MessageType::kSetBuilders:
		case MessageType::kBuildRight:
		case MessageType::kRemoved:
		case MessageType::kHostInfo:
		// A row of TerminalRules' table and its value.
		case MessageType::kReportTerminalChoice:
		case MessageType::kTerminalChoice:
		// Player ids, VATS and time multipliers.
		case MessageType::kReportTimeScale:
		case MessageType::kTimeScales:
		// A player id, a kind of load and a state's number.
		case MessageType::kReportLoading:
		case MessageType::kPlayerLoading:
		// Player ids and a report's own text.
		case MessageType::kAskReports:
		case MessageType::kReportAsked:
		case MessageType::kReportAnswer:
		case MessageType::kReportPiece:
			break;

		case MessageType::kPlayerState:
			Apply<PlayerState>(a_packet, ctx, DecodePlayerState, [&](PlayerState& m) {
				ctx.Detail(m.platform);  // what they stand on: none where the other side has no such reference
				return ctx.Place(m.cell, m.worldspace);
			}, plain);
			break;
		case MessageType::kPlayerStates:
			Apply<PlayerStates>(a_packet, ctx, DecodePlayerStates, [&](PlayerStates& m) {
				ctx.Entries(m.players, [&](RemoteState& a_entry) {
					ctx.Detail(a_entry.state.platform);
					if (ctx.Place(a_entry.state.cell, a_entry.state.worldspace)) {
						return true;
					}
					ctx.out.placeless.push_back(a_entry.playerId);
					return false;
				});
				return true;
			}, plain);
			break;
		case MessageType::kPlayerJoined:
			Apply<PlayerJoined>(a_packet, ctx, DecodePlayerJoined, [&](PlayerJoined& m) { ctx.Detail(m.appearance); return true; }, plain);
			break;
		case MessageType::kReportDeath:
		case MessageType::kActorDied:
			Apply<ActorDeath>(a_packet, ctx, DecodeActorDeath, [&](ActorDeath& m) { return ctx.Key(m.refId); }, typed);
			break;
		case MessageType::kReportHealth:
		case MessageType::kActorHealth:
			Apply<ActorHealth>(a_packet, ctx, DecodeActorHealth, [&](ActorHealth& m) { return ctx.Key(m.refId); }, typed);
			break;
		case MessageType::kReportDamage:
		case MessageType::kActorDamaged:
			// The NPC whose blow it was is a detail: one of a plugin the other side lacks is none (an NPC's blow all the same,
			// whose killer that game can't name), and the damage still goes.
			Apply<ActorHealth>(a_packet, ctx, DecodeActorHealth, [&](ActorHealth& m) { ctx.Detail(m.by); return ctx.Key(m.refId); }, typed);
			break;
		case MessageType::kReportDamageAnswer:
		case MessageType::kDamageAnswer:
			Apply<DamageAnswer>(a_packet, ctx, DecodeDamageAnswer, [&](DamageAnswer& m) { return ctx.Key(m.refId); }, typed);
			break;
		case MessageType::kReportContainer:
			Apply<ContainerChange>(a_packet, ctx, DecodeContainerChange, [&](ContainerChange& m) { return ctx.Change(m); }, typed);
			break;
		case MessageType::kContainerChanged:
			Apply<IndexedContainerChange>(a_packet, ctx, DecodeIndexedContainerChange, [&](IndexedContainerChange& m) { ctx.Numbered(m); return true; }, plain);
			break;
		case MessageType::kReportPickup:
		case MessageType::kRefPickedUp:
			Apply<RefPickedUp>(a_packet, ctx, DecodeRefPickedUp, [&](RefPickedUp& m) { return ctx.Key(m.refId) && detail::MapPickupPlace(ctx, m); }, typed);
			break;
		case MessageType::kReportRefState:
		case MessageType::kRefStateChanged:
			Apply<RefState>(a_packet, ctx, DecodeRefState, [&](RefState& m) { return ctx.Key(m.refId); }, typed);
			break;
		case MessageType::kEquipment:
		case MessageType::kPlayerEquipment:
			Apply<Equipment>(a_packet, ctx, DecodeEquipment, [&](Equipment& m) { return detail::MapEquipment(ctx, m); }, typed);
			break;
		case MessageType::kClaimActors:
			Apply<std::vector<ActorClaim>>(a_packet, ctx, DecodeClaims, [&](std::vector<ActorClaim>& m) {
				ctx.Entries(m, [&](ActorClaim& a_claim) { return ctx.Key(a_claim.refId); });
				return true;
			}, plain);
			break;
		case MessageType::kReleaseActors:
			Apply<std::vector<std::uint32_t>>(a_packet, ctx, DecodeRelease, [&](std::vector<std::uint32_t>& m) { ctx.Ids(m); return true; }, EncodeRelease);
			break;
		case MessageType::kActorOwners:
			Apply<std::vector<ActorOwner>>(a_packet, ctx, DecodeOwners, [&](std::vector<ActorOwner>& m) {
				ctx.Entries(m, [&](ActorOwner& a_owner) { return ctx.Key(a_owner.refId); });
				return true;
			}, plain);
			break;
		case MessageType::kReportCompanion:
			Apply<CompanionReport>(a_packet, ctx, DecodeCompanionReport, [&](CompanionReport& m) { return ctx.Key(m.refId); }, typed);
			break;
		case MessageType::kCompanionOwner:
			Apply<CompanionOwner>(a_packet, ctx, DecodeCompanionOwner, [&](CompanionOwner& m) { return ctx.Key(m.refId); }, typed);
			break;
		case MessageType::kReportSettlementAttack:
		case MessageType::kSettlementAttack:
			Apply<SettlementAttack>(a_packet, ctx, DecodeSettlementAttack, [&](SettlementAttack& m) {
				if (!ctx.Key(m.workshop)) {
					return false;
				}
				// A roll (kRolled) is a friend's question, which needs only the settlement: the quest of an add-on the other
				// side lacks goes as none, so the host's game still answers whose settlement it is. Every later phase is
				// about the quest: dropped without it.
				if (m.phase == Protocol::AttackPhase::kRolled) {
					ctx.Detail(m.quest);
				} else if (!ctx.Key(m.quest)) {
					return false;
				}
				ctx.Detail(m.location);  // none on the other side: that game finds the settlement's from its workbench
				return true;
			}, typed);
			break;
		case MessageType::kReportSettlers:
		case MessageType::kSettlers:
			// The workbench, or not at all; a settler the other side can't name is left out (its game has no such NPC to offer).
			Apply<BenchSettlers>(a_packet, ctx, DecodeBenchSettlers, [&](BenchSettlers& m) {
				if (!ctx.Key(m.bench)) {
					return false;
				}
				ctx.Ids(m.settlers);
				return true;
			}, typed);
			break;
		case MessageType::kReportSettlerJobs:
		case MessageType::kSettlerJobs:
			// The workbench, or not at all; a settler the other side can't name is left out.
			Apply<SettlerJobs>(a_packet, ctx, DecodeSettlerJobs, [&](SettlerJobs& m) {
				if (!ctx.Key(m.bench)) {
					return false;
				}
				ctx.Entries(m.settlers, [&](SettlerJob& a_entry) { return ctx.Key(a_entry.settler); });
				std::ranges::sort(m.settlers, {}, &SettlerJob::settler);
				return true;
			}, typed);
			break;
		case MessageType::kReportTakenPieces:
		case MessageType::kTakenPieces:
			// The workbench, or not at all; a piece of the settlement's own the other side can't name is left out.
			Apply<TakenPieces>(a_packet, ctx, DecodeTakenPieces, [&](TakenPieces& m) {
				if (!ctx.Key(m.bench)) {
					return false;
				}
				ctx.Ids(m.pieces);
				std::ranges::sort(m.pieces);
				return true;
			}, typed);
			break;
		case MessageType::kReportHostSettlements:
		case MessageType::kHostSettlements:
			// The workbenches the other side has, in its order (a settlement of a plugin it lacks is none it could go to).
			Apply<HostSettlements>(a_packet, ctx, DecodeHostSettlements, [&](HostSettlements& m) {
				ctx.Ids(m.benches);
				std::ranges::sort(m.benches);
				return true;
			}, typed);
			break;
		case MessageType::kReportOwnSettlements:
			// As they are, less those whose workbench or place the other side can't name.
			Apply<OwnSettlements>(a_packet, ctx, DecodeOwnSettlements, [&](OwnSettlements& m) {
				ctx.Entries(m.owned, [&](OwnSettlement& a_entry) { return ctx.Key(a_entry.bench) && ctx.Place(a_entry.cell, a_entry.worldspace); });
				std::ranges::sort(m.owned, {}, &OwnSettlement::bench);
				detail::MapRaids(ctx, m.raids);
				return true;
			}, typed);
			break;
		case MessageType::kSettlementRunners:
			// (A settlement of a plugin the receiver lacks isn't in its world.)
			Apply<SettlementRunners>(a_packet, ctx, DecodeSettlementRunners, [&](SettlementRunners& m) {
				ctx.Entries(m.runners, [&](SettlementRunner& a_entry) { return ctx.Key(a_entry.bench); });
				std::ranges::sort(m.runners, {}, &SettlementRunner::bench);
				detail::MapRaids(ctx, m.raids);
				return true;
			}, typed);
			break;
		case MessageType::kRaidGoals:
			// The workbench, or not at all; a friend without the quest's plugin (Nuka-World) still hears of the raid, with no quest.
			Apply<RaidGoals>(a_packet, ctx, DecodeRaidGoals, [&](RaidGoals& m) {
				ctx.Detail(m.quest);
				return ctx.Key(m.bench);
			}, plain);
			break;
		case MessageType::kReportClearedPieces:
		case MessageType::kClearedPieces:
			// The workbench, or not at all; a piece the other side can't name is left out, and with none left there is no news.
			Apply<ClearedPieces>(a_packet, ctx, DecodeClearedPieces, [&](ClearedPieces& m) {
				if (!ctx.Key(m.bench)) {
					return false;
				}
				ctx.Ids(m.pieces);
				std::ranges::sort(m.pieces);
				return !m.pieces.empty();
			}, typed);
			break;
		case MessageType::kReportSettlementOwner:
		case MessageType::kSettlementOwner:
			Apply<SettlementOwner>(a_packet, ctx, DecodeSettlementOwner, [&](SettlementOwner& m) { return ctx.Key(m.workshop); }, typed);
			break;
		case MessageType::kReportBenchNumbers:
		case MessageType::kBenchNumbers:
			// A settlement whose workbench the other side lacks is left out; when that leaves none, the message is dropped
			// (one with none to begin with says "forget them all" and goes on as it is).
			Apply<BenchNumbers>(a_packet, ctx, DecodeBenchNumbers, [&](BenchNumbers& m) {
				const bool some = !m.benches.empty();
				ctx.Entries(m.benches, [&](Protocol::BenchFigures& a_entry) { return ctx.Key(a_entry.bench); });
				return !some || !m.benches.empty();
			}, typed);
			break;
		case MessageType::kReportQuestReward:
		case MessageType::kQuestReward:
			// The quest and a line's INFO, or nothing; an item the other side lacks is left out (a reward of nothing then
			// is refused by its reader: a game gives nothing it can't name).
			Apply<QuestReward>(a_packet, ctx, DecodeQuestReward, [&](QuestReward& m) {
				if (!ctx.Key(m.quest) || (m.kind == RewardKind::kLine && !ctx.Key(m.source))) {
					return false;
				}
				ctx.Entries(m.items, [&](RewardItem& a_item) { return ctx.Key(a_item.form); });
				return true;
			}, typed);
			break;
		case MessageType::kActorStates:
		case MessageType::kActorStatesRelay:
			Apply<std::vector<ActorState>>(a_packet, ctx, DecodeActorStates, [&](std::vector<ActorState>& m) {
				ctx.Entries(m, [&](ActorState& a_state) { return ctx.Key(a_state.refId) && ctx.Place(a_state.cell, a_state.worldspace); });
				return true;
			}, typed);
			break;
		case MessageType::kPlayerHit:
		case MessageType::kPlayerDamaged:
			// The NPC that hit the stand-in is a detail: a hit by one the other side can't name still hurts the victim
			// (attacker 0: PlayerHits), where dropping it left that NPC unable to hurt them at all.
			// So are the weapon and the explosion it came from: one of a plugin the victim lacks is none, and the victim's game
			// makes the hit with its copy's own weapon, or takes it as the stand-in took it (RealHits).
			Apply<PlayerHit>(a_packet, ctx, DecodePlayerHit, [&](PlayerHit& m) {
				ctx.Detail(m.attacker);
				ctx.Detail(m.weapon);
				ctx.Detail(m.explosion);
				return true;
			}, typed);
			break;
		case MessageType::kReportQuestStage:
		case MessageType::kQuestStage:
			Apply<QuestStage>(a_packet, ctx, DecodeQuestStage, [&](QuestStage& m) { return detail::MapQuestStage(ctx, m); }, typed);
			break;
		// A quest of the host's plan of quest mods' stories: not at all without the quest. A faction, a scene or a line the
		// other side lacks is left out: its files differ, and the fingerprint says so there.
		case MessageType::kReportStoryPlan:
		case MessageType::kStoryPlan:
			Apply<StoryQuest>(a_packet, ctx, DecodeStoryQuest, [&](StoryQuest& m) {
				if (!ctx.Key(m.quest)) {
					return false;
				}
				for (auto& stage : m.stages) {
					ctx.Ids(stage.factions);
				}
				ctx.Entries(m.talks, [&](StoryTalk& a_talk) { return ctx.Key(a_talk.form); });
				ctx.Ids(m.starts);
				return true;
			}, typed);
			break;
		case MessageType::kAliasPiece:
			// (the piece is one made at run time, by its builder's own number for it)
			Apply<AliasPiece>(a_packet, ctx, DecodeAliasPiece, [&](AliasPiece& m) { return m.quest == 0 || ctx.Key(m.quest); }, plain);
			break;
		case MessageType::kReportStoryPicks:
		case MessageType::kStoryPicks:
			Apply<StoryPicks>(a_packet, ctx, DecodeStoryPicks, [&](StoryPicks& m) { return detail::MapStoryPicks(ctx, m); }, typed);
			break;
		// Where it took them must be nameable, or nobody follows (the begun's warning, with no place, goes all the same).
		case MessageType::kReportStoryMove:
		case MessageType::kStoryMove:
			Apply<StoryMove>(a_packet, ctx, DecodeStoryMove, [&](StoryMove& m) { return ctx.Key(m.quest) && ctx.Key(m.source) && ctx.Place(m.cell, m.worldspace); }, typed);
			break;
		case MessageType::kReportShot:
		case MessageType::kShotFired:
			Apply<Shot>(a_packet, ctx, DecodeShot, [&](Shot& m) {
				if (!ctx.Key(m.refId)) {
					return false;  // an NPC we can't name: never the shooter themselves (refId 0)
				}
				ctx.Detail(m.sound);
				ctx.Detail(m.projectile);  // a mod's projectile the other side lacks: none, the receiver goes by its own copy of the gun
				return true;
			}, typed);
			break;
		case MessageType::kReportKillMove:
		case MessageType::kKillMove:
			// Each a key: an NPC or an idle the other side can't name leaves nothing to play (the attacker 0 is the player).
			Apply<KillMove>(a_packet, ctx, DecodeKillMove, [&](KillMove& m) { return ctx.Key(m.attacker) && ctx.Key(m.victim) && ctx.Key(m.idle); }, typed);
			break;
		case MessageType::kReportPlayerGrab:
		case MessageType::kPlayerGrab:
			// As a kill move: nothing to play without the NPC or the idle. The victim is a player's number.
			Apply<PlayerGrab>(a_packet, ctx, DecodePlayerGrab, [&](PlayerGrab& m) {
				if (m.blow) {
					ctx.Detail(m.blow->weapon);
				}
				return ctx.Key(m.attacker) && ctx.Key(m.idle);
			}, typed);
			break;
		case MessageType::kReportStatus:
		case MessageType::kPlayerStatus:
			Apply<PlayerStatus>(a_packet, ctx, DecodePlayerStatus, [&](PlayerStatus& m) { return detail::MapStatus(ctx, m); }, typed);
			break;
		case MessageType::kReportTime:
		case MessageType::kWorldTime:
			Apply<WorldTime>(a_packet, ctx, DecodeWorldTime, [&](WorldTime& m) {
				ctx.Detail(m.worldspace);
				ctx.Detail(m.weather);
				ctx.Detail(m.outgoing);
				ctx.Detail(m.region);
				return true;
			}, typed);
			break;
		// A song or a line one side has no form for: nothing plays, as far as it can tell. Who leads the station it must hear all the same.
		case MessageType::kReportRadio:
		case MessageType::kRadio:
			Apply<RadioState>(a_packet, ctx, DecodeRadioState, [&](RadioState& m) {
				if (!ctx.Key(m.source)) {
					return false;
				}
				const bool song = m.sound != 0;
				const bool line = m.info != 0;
				ctx.Detail(m.sound);
				ctx.Detail(m.info);
				ctx.Detail(m.voiceType);
				if ((song && m.sound == 0) || (line && (m.info == 0 || m.voiceType == 0))) {
					m.Silent();
				}
				return true;
			}, typed);
			break;
		case MessageType::kPing:
		case MessageType::kPinged:
			Apply<Ping>(a_packet, ctx, DecodePing, [&](Ping& m) { return detail::MapPing(ctx, m); }, typed);
			break;
		// The whole group down: a place the reader lacks reads nowhere (nobody else is there, and one told so gets up where they lie).
		case MessageType::kGroupDown:
			Apply<GroupDown>(a_packet, ctx, DecodeGroupDown, [&](GroupDown& m) {
				if (!ctx.Place(m.cell, m.worldspace)) {
					m.cell = m.worldspace = 0;
					++out.fields;
					ctx.changed = true;
				}
				return true;
			}, plain);
			break;
		case MessageType::kReportQuestDone:
		case MessageType::kQuestDone:
			Apply<QuestDone>(a_packet, ctx, DecodeQuestDone, [&](QuestDone& m) { return ctx.Key(m.quest); }, typed);
			break;
		case MessageType::kReportMarkers:
		case MessageType::kMarkersFound:
			Apply<MarkersFound>(a_packet, ctx, DecodeMarkers, [&](MarkersFound& m) {
				ctx.Entries(m.markers, [&](MapMarker& a_marker) { return ctx.Key(a_marker.refId); });
				return true;
			}, typed);
			break;
		case MessageType::kReportLine:
		case MessageType::kLineSpoken:
			Apply<Line>(a_packet, ctx, DecodeLine, [&](Line& m) { return detail::MapLine(ctx, m); }, typed);
			break;
		case MessageType::kBossShield:
			Apply<BossShield>(a_packet, ctx, DecodeBossShield, [&](BossShield& m) { return ctx.Key(m.refId); }, plain);
			break;
		case MessageType::kPlayerFactions:  // a faction the other game doesn't have is left out
			Apply<PlayerFactions>(a_packet, ctx, DecodePlayerFactions, [&](PlayerFactions& m) {
				ctx.Entries(m.factions, [&](FactionRank& a_entry) { return ctx.Key(a_entry.faction); });
				return true;
			}, plain);
			break;
		case MessageType::kSneak:  // an NPC the other game doesn't have is left out
			Apply<Sneak>(a_packet, ctx, DecodeSneak, [&](Sneak& m) {
				ctx.Entries(m.npcs, [&](SneakSight& a_npc) { return ctx.Key(a_npc.refId); });
				return true;
			}, plain);
			break;
		case MessageType::kReportNpcEquipment:
		case MessageType::kNpcEquipment:
			Apply<NpcEquipment>(a_packet, ctx, DecodeNpcEquipment, [&](NpcEquipment& m) {
				if (!ctx.Key(m.refId)) {
					return false;
				}
				const auto worn = m.items.size();
				ctx.Ids(m.items);
				// Its rolled gear (0.25.0) goes whole or not at all too: a friend's copy is given what it lacks and has taken what
				// its owner's has none of, so a list missing one item would have it lose one it should keep. Off, its copy is
				// dressed from its own inventory (GearPlan), as before.
				if (m.rolledRead) {
					const bool whole = m.items.size() == worn && std::ranges::all_of(m.carried, [&](std::uint32_t& a_item) { return ctx.Key(a_item); }) &&
					                   std::ranges::all_of(m.mods, [&](Protocol::ItemMods& a_entry) {
										   return ctx.Key(a_entry.item) && std::ranges::all_of(a_entry.mods, [&](Protocol::ItemMod& a_mod) { return ctx.Key(a_mod.mod); });
									   }) &&
					                   std::ranges::all_of(m.counts, [&](Protocol::ItemCount& a_entry) { return ctx.Key(a_entry.item); });
					if (!whole) {
						m.rolledRead = false;
						m.carried.clear();
						m.mods.clear();
						m.counts.clear();
						++ctx.out.fields;
						ctx.changed = true;
					}
				}
				// The NPC's own mods go whole or not at all: a robot built without one of its parts would be another robot,
				// so its copy keeps its own build then (modsRead off).
				if (m.modsRead && !std::ranges::all_of(m.actorMods, [&](Protocol::ItemMod& a_mod) { return ctx.Key(a_mod.mod); })) {
					m.modsRead = false;
					m.modsChanged = false;
					m.actorMods.clear();
					++ctx.out.fields;
					ctx.changed = true;
				}
				ctx.Detail(m.frame);
				return true;
			}, typed);
			break;
		case MessageType::kReportNpcSeat:
		case MessageType::kNpcSeat:
			Apply<NpcSeat>(a_packet, ctx, DecodeNpcSeat, [&](NpcSeat& m) {
				if (!ctx.Key(m.refId)) {
					return false;
				}
				MapSeat(ctx, m.seat);
				return true;
			}, typed);
			break;
		case MessageType::kReportNpcName:
		case MessageType::kNpcName:
			Apply<NpcName>(a_packet, ctx, DecodeNpcName, [&](NpcName& m) { return ctx.Key(m.refId); }, typed);
			break;
		case MessageType::kReportRackWeapons:
		case MessageType::kRackWeapons:
			// A weapon whose base, a mod or place has no ID on the other side is left out, as a drop of it would be; so is
			// one whose rack's base has none (no rack of it can stand there).
			Apply<RackWeapons>(a_packet, ctx, DecodeRackWeapons, [&](RackWeapons& m) {
				ctx.Entries(m.entries, [&](RackWeapon& a_entry) { return detail::MapDrop(ctx, a_entry.item) && ctx.Key(a_entry.rackBase); });
				return true;
			}, typed);
			break;
		case MessageType::kReportRackGear:
		case MessageType::kRackGear:
			// Armor or a mod with no ID on the other side is left out, and the rest of the rack's shown.
			Apply<RackGears>(a_packet, ctx, DecodeRackGears, [&](RackGears& m) {
				ctx.Entries(m.entries, [&](RackGear& a_entry) { return ctx.Key(a_entry.refId) && detail::MapWorn(ctx, a_entry.items, a_entry.mods); });
				return !m.entries.empty();
			}, typed);
			break;
		case MessageType::kReportNpcIdentity:
		case MessageType::kNpcIdentity:
			Apply<NpcIdentity>(a_packet, ctx, DecodeNpcIdentity, [&](NpcIdentity& m) { return detail::MapIdentity(ctx, m); }, typed);
			break;
		case MessageType::kNpcIdentities:
			Apply<std::vector<NpcIdentity>>(a_packet, ctx, DecodeNpcIdentities, [&](std::vector<NpcIdentity>& m) {
				ctx.Entries(m, [&](NpcIdentity& a_entry) { return detail::MapIdentity(ctx, a_entry); });
				return true;
			}, plain);
			break;
		case MessageType::kRollLives:
			Apply<std::vector<RollLife>>(a_packet, ctx, DecodeRollLives, [&](std::vector<RollLife>& m) {
				ctx.Entries(m, [&](RollLife& a_entry) { return ctx.Key(a_entry.refId); });
				return true;
			}, plain);
			break;
		case MessageType::kReportFace:
		case MessageType::kPlayerFace:
			Apply<Face>(a_packet, ctx, DecodeFace, [&](Face& m) { return detail::MapFace(ctx, m); }, typed);
			break;
		case MessageType::kReportWorkshopItem:
		case MessageType::kWorkshopItem:
			Apply<WorkshopItem>(a_packet, ctx, DecodeWorkshopItem, [&](WorkshopItem& m) { return detail::MapWorkshopItem(ctx, m); }, typed);
			break;
		case MessageType::kWorkshopItems:
		case MessageType::kOwnWorkshopItems:
		case MessageType::kReportWorkshopGone:
			// A piece of ours whose object or workbench this game lacks is left out of kOwnWorkshopItems: never looked for, so
			// never called gone (WorkshopAudit).
			Apply<std::vector<WorkshopItem>>(a_packet, ctx, DecodeWorkshopItems, [&](std::vector<WorkshopItem>& m) {
				ctx.Entries(m, [&](WorkshopItem& a_item) { return detail::MapWorkshopItem(ctx, a_item); });
				return true;
			}, typed);
			break;
		case MessageType::kReportExplosion:
		case MessageType::kExplosion:
			// An NPC's of a plugin we lack: a fight our game can't see, its blast none of ours (Protocol::Explosion).
			Apply<Explosion>(a_packet, ctx, DecodeExplosion, [&](Explosion& m) { return ctx.Key(m.base) && ctx.Place(m.cell, m.worldspace) && ctx.Key(m.source); }, typed);
			break;
		case MessageType::kReportActivation:
		case MessageType::kActivation:
			Apply<Activation>(a_packet, ctx, DecodeActivation, [&](Activation& m) { return ctx.Key(m.refId) && (m.want != BuiltWant::kPart || ctx.Key(m.part)); }, typed);
			break;
		case MessageType::kReportTrap:
			Apply<TrapState>(a_packet, ctx, DecodeTrapState, [&](TrapState& m) { return ctx.Key(m.refId) && ctx.Place(m.cell, m.worldspace); }, plain);
			break;
		case MessageType::kTraps:
			Apply<TrapStates>(a_packet, ctx, DecodeTrapStates, [&](TrapStates& m) {
				ctx.Entries(m.traps, [&](TrapState& a_trap) { return ctx.Key(a_trap.refId) && ctx.Place(a_trap.cell, a_trap.worldspace); });
				return !m.traps.empty();  // a live one whose trap has no ID here is about nothing
			}, plain);
			break;
		case MessageType::kQuestAliasDeaths:
			// The whole list, even with none left: an alias of a quest the other side lacks is no alias there.
			Apply<QuestAliasDeaths>(a_packet, ctx, DecodeQuestAliasDeaths, [&](QuestAliasDeaths& m) {
				ctx.Entries(m.aliases, [&](QuestAliasKey& a_key) { return ctx.Key(a_key.quest); });
				return true;
			}, plain);
			break;
		case MessageType::kReportQuestAliasDeath:
			// The spawn id is the session's own (runtime range).
			Apply<QuestAliasDeath>(a_packet, ctx, DecodeQuestAliasDeath, [&](QuestAliasDeath& m) { return ctx.Key(m.key.quest); }, plain);
			break;
		case MessageType::kReportSpawn:
		case MessageType::kSpawned:
			// The spawn id is the session's own (runtime range): only what to place, and where.
			Apply<Spawn>(a_packet, ctx, DecodeSpawn, [&](Spawn& m) {
				// A quest the other side lacks names no alias there: none (the spawn is copied as any other, a plain one).
				if (!ctx.Detail(m.quest)) {
					m.alias = 0;
					m.kind = SpawnKind::kPlain;
				}
				return ctx.Key(m.base) && ctx.Place(m.cell, m.worldspace);
			}, typed);
			break;
		case MessageType::kReportDrop:
		case MessageType::kDropPlaced:
			Apply<DroppedItem>(a_packet, ctx, DecodeDroppedItem, [&](DroppedItem& m) { return detail::MapDrop(ctx, m); }, typed);
			break;
		case MessageType::kReportTrade:
		case MessageType::kTrade:
			Apply<Trade>(a_packet, ctx, DecodeTrade, [&](Trade& m) { return detail::MapDrop(ctx, m.item); }, typed);
			break;
		case MessageType::kDropList:
			// Its `last` stays: the list still ends where the server's does.
			Apply<DropList>(a_packet, ctx, DecodeDropList, [&](DropList& m) {
				ctx.Entries(m.drops, [&](DroppedItem& a_item) { return detail::MapDrop(ctx, a_item); });
				return true;
			}, plain);
			break;
		case MessageType::kReportObjectHold:
		case MessageType::kObjectHeld:
			Apply<ObjectHold>(a_packet, ctx, DecodeObjectHold, [&](ObjectHold& m) { return ctx.Key(m.refId); }, typed);
			break;
		case MessageType::kPlacing:
			// (an object the reader's game lacks: nothing is shown. The end of the piece before it came on its own.)
			Apply<Placing>(a_packet, ctx, DecodePlacing, [&](Placing& m) { return ctx.Key(m.base) && ctx.Place(m.cell, m.worldspace); }, plain);
			break;
		case MessageType::kVehicle:
			// (one the reader's game lacks: they are told of none, so the one before it goes too.)
			Apply<Vehicle>(a_packet, ctx, DecodeVehicle, [&](Vehicle& m) {
				if (m.base != 0 && !(ctx.Key(m.base) && (m.driving || ctx.Place(m.cell, m.worldspace)))) {
					m = { .playerId = m.playerId, .sequence = m.sequence };
				}
				return true;
			}, plain);
			break;
		case MessageType::kReportObjectRest:
		case MessageType::kObjectRested:
			Apply<ObjectRest>(a_packet, ctx, DecodeObjectRest, [&](ObjectRest& m) { return ctx.Key(m.refId) && ctx.Place(m.cell, m.worldspace); }, typed);
			break;
		case MessageType::kReportDestruction:
		case MessageType::kDestructions:
			Apply<Destructions>(a_packet, ctx, DecodeDestructions, [&](Destructions& m) {
				ctx.Entries(m.entries, [&](Destruction& a_entry) { return ctx.Key(a_entry.refId) && ctx.Place(a_entry.cell, a_entry.worldspace); });
				return !m.entries.empty();
			}, typed);
			break;
		case MessageType::kReportWorkshopPower:
		case MessageType::kWorkshopPower:
			Apply<PowerStates>(a_packet, ctx, DecodePowerStates, [&](PowerStates& m) {
				ctx.Entries(m.entries, [&](PowerState& a_entry) { return ctx.Key(a_entry.refId); });
				return true;
			}, typed);
			break;
		case MessageType::kReportBuiltStates:
		case MessageType::kBuiltStates:
			Apply<BuiltStates>(a_packet, ctx, DecodeBuiltStates, [&](BuiltStates& m) {
				ctx.Entries(m.entries, [&](BuiltState& a_entry) { return ctx.Key(a_entry.refId); });
				return true;
			}, typed);
			break;
		case MessageType::kReportBuiltAnims:
		case MessageType::kBuiltAnims:
			Apply<BuiltAnims>(a_packet, ctx, DecodeBuiltAnims, [&](BuiltAnims& m) {
				ctx.Entries(m.entries, [&](BuiltAnim& a_entry) { return ctx.Key(a_entry.refId); });
				return true;
			}, typed);
			break;
		case MessageType::kReportMachineMoves:
			Apply<MachineMoves>(a_packet, ctx, DecodeMachineMoves, [&](MachineMoves& m) {
				ctx.Entries(m.moves, [&](MachineMove& a_move) { return ctx.Key(a_move.refId) && ctx.Key(a_move.item); });
				return !m.moves.empty();
			}, plain);
			break;
		case MessageType::kBuiltContents:
			Apply<BuiltContents>(a_packet, ctx, DecodeBuiltContents, [&](BuiltContents& m) {
				ctx.Entries(m.items, [&](StorageStack& a_stack) { return ctx.Key(a_stack.item); });
				return ctx.Key(m.refId);
			}, plain);
			break;
		case MessageType::kReportWorkshopDamage:
		case MessageType::kWorkshopDamage:
			Apply<PieceDamages>(a_packet, ctx, DecodePieceDamages, [&](PieceDamages& m) {
				ctx.Entries(m.entries, [&](PieceDamage& a_entry) { return ctx.Key(a_entry.refId); });
				return true;
			}, typed);
			break;
		case MessageType::kReportWorkshopRequest:
		case MessageType::kWorkshopRequest:
			// A build's object, its workbench, a wire's ends, a scrap's or a store's target and an assignment's settler: what the other side lacks drops the request
			// (the host's game could make nothing of it, and the friend's piece stays their own, as before the rule). The asker is told
			// so at once: by the server (handleWorkshopRequest) for what the host's game lacks, by their own game
			// (WorkshopSync::Unsent) for what the session's table lacks.
			Apply<WorkshopRequest>(a_packet, ctx, DecodeWorkshopRequest, [&](WorkshopRequest& m) { return ctx.Key(m.workshop) && ctx.Key(m.base) && ctx.Key(m.wireFrom) && ctx.Key(m.wireTo) && ctx.Key(m.target) && ctx.Key(m.settler) && (ctx.Detail(m.askedCell), ctx.Detail(m.askedWorldspace), true); }, typed);
			break;
		case MessageType::kWaitingPieces:
			Apply<WaitingPieces>(a_packet, ctx, DecodeWaitingPieces, [&](WaitingPieces& m) {
				ctx.Entries(m.pieces, [&](WaitingPiece& a_entry) { return ctx.Key(a_entry.refId) && ctx.Key(a_entry.workshop) && ctx.Key(a_entry.base) && ctx.Key(a_entry.made); });
				return !m.pieces.empty();
			}, plain);
			break;
		case MessageType::kReportWorkshopAnswer:
		case MessageType::kWorkshopAnswer:
			Apply<WorkshopAnswer>(a_packet, ctx, DecodeWorkshopAnswer, [&](WorkshopAnswer& m) {
				// Never dropped: the asker waits for it. Its number says which request it is of, so the workbench is a detail; a
				// piece made that has no ID here can't be adopted, and is a refusal (the asker named all but a piece made at run
				// time, so neither comes of a sound game).
				ctx.Detail(m.workshop);
				if (!ctx.Detail(m.refId) && m.why == WorkshopAnswer::Why::kApplied) {
					m.why = WorkshopAnswer::Why::kFailed;
				}
				return true;
			}, typed);
			break;
		case MessageType::kReportWorkshopResources:
		case MessageType::kWorkshopResources:
			Apply<ResourceStates>(a_packet, ctx, DecodeResourceStates, [&](ResourceStates& m) {
				ctx.Entries(m.entries, [&](ResourceState& a_entry) { return ctx.Key(a_entry.refId); });
				return true;
			}, typed);
			break;
		case MessageType::kReportRadiantStart:
		case MessageType::kRadiantStarted:
			Apply<RadiantStart>(a_packet, ctx, DecodeRadiantStart, [&](RadiantStart& m) { return detail::MapRadiantStart(ctx, m); }, typed);
			break;
		case MessageType::kReportRadiantStage:
		case MessageType::kRadiantStage:
			// origin is a player id, serial that game's own number.
			Apply<RadiantStage>(a_packet, ctx, DecodeRadiantStage, [&](RadiantStage& m) { return ctx.Key(m.quest); }, typed);
			break;
		case MessageType::kWorldState:
			Apply<WorldState>(a_packet, ctx, DecodeWorldState, [&](WorldState& m) { return detail::MapWorldState(ctx, m); }, plain);
			break;
		case MessageType::kReportStorage:
		case MessageType::kStorageContents:
		case MessageType::kStorageEarlier:
			// The container, or not at all; an item the other side lacks is left out of the listing (the viewer can't hold it,
			// so can't take it). A weapon's or armor's number is no form: it stays (kNameGear and kGearTable say what it is).
			Apply<StorageListing>(a_packet, ctx, DecodeStorageListing, [&](StorageListing& m) {
				if (!ctx.Key(m.container)) {
					return false;
				}
				ctx.Entries(m.stacks, [&](StorageStack& a_stack) { return IsGearNumber(a_stack.item) || ctx.Key(a_stack.item); });
				return true;
			}, typed);
			break;
		case MessageType::kViewStorage:
			Apply<StorageView>(a_packet, ctx, DecodeStorageView, [&](StorageView& m) { return ctx.Key(m.container); }, plain);
			break;
		case MessageType::kSetStorageAccess:
			// The container, or not at all; the players are no forms.
			Apply<SetStorageAccess>(a_packet, ctx, DecodeSetStorageAccess, [&](SetStorageAccess& m) { return ctx.Key(m.container); }, plain);
			break;
		case MessageType::kStorageAccess:
			Apply<StorageAccessRight>(a_packet, ctx, DecodeStorageAccessRight, [&](StorageAccessRight& m) { return ctx.Key(m.container); }, plain);
			break;
		case MessageType::kReleaseStorage:
			Apply<StorageRelease>(a_packet, ctx, DecodeStorageRelease, [&](StorageRelease& m) { return ctx.Key(m.container); }, plain);
			break;
		case MessageType::kStorageOwners:
			Apply<StorageOwners>(a_packet, ctx, DecodeStorageOwners, [&](StorageOwners& m) {
				ctx.Entries(m.entries, [&](StorageOwner& a_entry) { return ctx.Key(a_entry.container); });
				return true;
			}, plain);
			break;
		case MessageType::kReportBenchLinks:
		case MessageType::kBenchLinks:
			// The workbench, or not at all; a linked one the other side lacks is left out (its game can't view it).
			Apply<BenchLinks>(a_packet, ctx, DecodeBenchLinks, [&](BenchLinks& m) {
				if (!ctx.Key(m.bench)) {
					return false;
				}
				ctx.Ids(m.links);
				return true;
			}, typed);
			break;
		case MessageType::kStorageRefused:
			// Our own move, so both are ours; the item 0 of a closed view stays 0.
			Apply<StorageRefusal>(a_packet, ctx, DecodeStorageRefusal, [&](StorageRefusal& m) { return ctx.Key(m.container) && ctx.Key(m.item); }, plain);
			break;
		case MessageType::kReportOthersTook:
			// (An item the session can't name is in no listing, and nobody's share.)
			Apply<OthersTook>(a_packet, ctx, DecodeOthersTook, [&](OthersTook& m) { return ctx.Key(m.container) && (IsGearNumber(m.item) || ctx.Key(m.item)); }, plain);
			break;
		case MessageType::kReportStorageShort:
			break;  // a change's number and a count
		case MessageType::kStorageSettle:
			// Our numbered moves (numbers), and the moves of ours the session never numbered: one whose item the session can't
			// name is left out (it never went out in the first place: Storage::Unsent undid it).
			Apply<StorageSettle>(a_packet, ctx, DecodeStorageSettle, [&](StorageSettle& m) {
				ctx.Entries(m.late, [&](ContainerChange& a_change) { return ctx.Change(a_change); });
				ctx.Entries(m.debts, [&](StorageSettle::Debt& a_debt) { return ctx.Key(a_debt.container) && (IsGearNumber(a_debt.item) || ctx.Key(a_debt.item)); });
				return true;
			}, plain);
			break;
		case MessageType::kPileTotals:
			// (An item our game can't name was never in a stash of ours, nor went into a container of ours.)
			Apply<PileTotals>(a_packet, ctx, DecodePileTotals, [&](PileTotals& m) {
				ctx.Entries(m.entries, [&](PileTotals::Entry& a_entry) { return ctx.Key(a_entry.container) && (IsGearNumber(a_entry.item) || ctx.Key(a_entry.item)); });
				return true;
			}, plain);
			break;
		case MessageType::kReportStash:
			// (An item the session can't name stays its player's own: StorageView::Client never sends one.)
			Apply<StashReport>(a_packet, ctx, DecodeStashReport, [&](StashReport& m) {
				if (!ctx.Key(m.container)) {
					return false;
				}
				ctx.Entries(m.stacks, [&](StorageStack& a_stack) { return IsGearNumber(a_stack.item) || ctx.Key(a_stack.item); });
				return !m.stacks.empty();
			}, plain);
			break;
		case MessageType::kStashRefused:
			Apply<StashRefusal>(a_packet, ctx, DecodeStashRefusal, [&](StashRefusal& m) {
				if (!ctx.Key(m.container)) {
					return false;
				}
				ctx.Entries(m.stacks, [&](StorageStack& a_stack) { return IsGearNumber(a_stack.item) || ctx.Key(a_stack.item); });
				return true;
			}, plain);
			break;
		case MessageType::kNameGear:
			// An entry's number is its place, so one the other side lacks stays, blank: left out, every later number would be
			// another gun's.
			Apply<GearNames>(a_packet, ctx, DecodeGearNames, [&](GearNames& m) {
				for (auto& entry : m.entries) {
					if (!detail::MapGear(ctx, entry)) {
						entry = {};
						++ctx.out.entries;
						ctx.changed = true;
					}
				}
				return true;
			}, plain);
			break;
		case MessageType::kGearTable:
			// Each entry says its number, so one the other side lacks is left out: that number stands for nothing there, and its
			// game knows it can't hold the item. With none left there is nothing to say.
			Apply<GearNumbers>(a_packet, ctx, DecodeGearNumbers, [&](GearNumbers& m) {
				ctx.Entries(m.entries, [&](GearNumbers::Numbered& a_entry) { return detail::MapGear(ctx, a_entry.entry); });
				return !m.entries.empty();
			}, plain);
			break;
		case MessageType::kPileMarks:
		case MessageType::kReportPileDone:
		case MessageType::kLeaving:
		case MessageType::kGoodbye:
		case MessageType::kWorldOrigin:  // characters' IDs, no forms
		case MessageType::kPileBook:     // (the session file's: in the session's own numbering)
		case MessageType::kPileRecords:
			break;  // counts and numbers
		case MessageType::kStorageCaughtUp:
		case MessageType::kStorageReversals:
			break;  // counts and numbers
		case MessageType::kBorrowFrame:
		case MessageType::kLoanAsked:
			// (a frame of a plugin the other side lacks can't be asked for there; a spawn id stays)
			Apply<FrameBorrow>(a_packet, ctx, DecodeFrameBorrow, [&](FrameBorrow& m) { return ctx.Key(m.spawnId); }, typed);
			break;
		case MessageType::kFrameUsed:
			// A frame the other side can't name is left out; the list goes on, empty too (it says the sender's game told).
			Apply<FrameUses>(a_packet, ctx, DecodeFrameUses, [&](FrameUses& m) {
				ctx.Entries(m.uses, [&](FrameUse& a_use) { return ctx.Key(a_use.frame) && ctx.Key(a_use.base); });
				return !m.live || !m.uses.empty();
			}, plain);
			break;
		case MessageType::kLendFrame:
		case MessageType::kFrameLent:
			Apply<FrameLending>(a_packet, ctx, DecodeFrameLending, [&](FrameLending& m) { return detail::MapLending(ctx, m); }, typed);
			break;
		case MessageType::kReturnFrame:
		case MessageType::kFrameReturned:
			Apply<FrameReturn>(a_packet, ctx, DecodeFrameReturn, [&](FrameReturn& m) { return detail::MapReturn(ctx, m); }, typed);
			break;
		case MessageType::kReportFrameKit:
		case MessageType::kFrameKit:
			Apply<FrameKit>(a_packet, ctx, DecodeFrameKit, [&](FrameKit& m) { return detail::MapFrameKit(ctx, m); }, typed);
			break;
		case MessageType::kReportRide:
		case MessageType::kPlayerRide:
			Apply<Ride>(a_packet, ctx, DecodeRide, [&](Ride& m) { return detail::MapRide(ctx, m); }, typed);
			break;
		}
		return out;
	}
#ifdef _MSC_VER
#	pragma warning(pop)
#else
#	pragma GCC diagnostic pop
#endif

	// A friend's drop that Translate left out because our game lacks the plugin of its item or of a mod on it: where it lies,
	// in our numbering, and that form, in the session's. Nothing for any other packet, a gift in a container, a drop the
	// server numbered none, or one lying somewhere our game lacks too (our player can't be there).
	struct LackedDrop
	{
		Protocol::DroppedItem item;
		std::uint32_t         form = 0;
	};

	[[nodiscard]] inline std::optional<LackedDrop> LackedDropOf(std::span<const std::uint8_t> a_packet, const FormIds::Mapper& a_mapper)
	{
		if (Protocol::PeekType(a_packet) != Protocol::MessageType::kDropPlaced) {
			return std::nullopt;
		}
		auto item = Protocol::DecodeDroppedItem(a_packet);
		if (!item || item->holder != 0 || item->dropId == 0) {
			return std::nullopt;
		}
		const auto form = detail::LackedOf(*item, a_mapper);
		const auto cell = a_mapper.ToLocal(item->cell);
		const auto worldspace = a_mapper.ToLocal(item->worldspace);
		if (form == 0 || !cell || !worldspace) {
			return std::nullopt;
		}
		item->cell = *cell;
		item->worldspace = *worldspace;
		return LackedDrop{ std::move(*item), form };
	}
}
