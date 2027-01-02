#pragma once

// The server (common/Server.cpp and common/server) built once more, with the messages its handlers take counted by type: that a message was sent does not say
// its handler ever read it. A handler decodes a message only once the join and its checks before that are passed (the welcome,
// the budgets, the host alone), so a decoder that lets one through is counted here. For one source file of a program
// (ServerFuzz.cpp), where Server and Fixture mean the counted ones from here on.

#define Server CountedServer
#define Fixture CountedFixture
#define ServerParts CountedServerParts  // its own, or the two servers' parts would be one to the linker
#include "ServerFixture.h"

#include "SourceTree.h"

// What the server's files include, before the names below change.
#include "Server.h"
#include "AddressAllowList.h"
#include "BanList.h"
#include "DropStore.h"
#include "ModVersions.h"
#include "EnetTransport.h"
#include "FormIds.h"
#include "IdentityBinding.h"
#include "FormTranslate.h"
#include "JoinGuard.h"
#include "JoinProof.h"
#include "WelcomeGate.h"
#include "FarNpcs.h"
#include "NpcHealths.h"
#include "TakeoverWord.h"
#include "Name.h"
#include "AttackBook.h"
#include "BenchNumbersBook.h"
#include "BuiltStock.h"
#include "ClockPace.h"
#include "CompanionBook.h"
#include "TimeScaleBook.h"
#include "RadioBook.h"
#include "ReportBook.h"
#include "RewardBook.h"
#include "WorkshopPace.h"
#include "ObjectMovers.h"
#include "Protocol.h"
#include "Redact.h"
#include "SaveRetry.h"
#include "SessionFile.h"
#include "SessionBuilds.h"
#include "SessionLevel.h"
#include "SettlerRoster.h"
#include "StageAuthority.h"
#include "StoryBook.h"
#include "StorageBook.h"
#include "TokenBucket.h"
#include "VersionCheck.h"
#include "WorkshopStore.h"
#include "ChatRules.h"
#include "ClearedJunk.h"
#include "GameCheck.h"
#include "GearTable.h"
#include "GroupBook.h"
#include "NpcNames.h"
#include "NpcSeats.h"
#include "RaidGoals.h"
#include "SettlementRunners.h"
#include "SettlerJobs.h"
#include "StorageAccess.h"
#include "StoragePile.h"
#include "TakenPieces.h"
#include "TogetherBook.h"
#include "WaitingBuilds.h"
#include "game/PartGuard.h"
#include "XpBook.h"
#include "game/QuestAliasDeaths.h"
#include "game/SettlerSpawns.h"
#include "game/SettlerTransfers.h"
#include "game/SharedRoll.h"
#include "game/SpawnPlaces.h"
#include "net/PlayerHitRules.h"

#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <map>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace
{
	// How many messages of each type a handler has taken.
	std::array<std::atomic<std::uint32_t>, 0x10000> handled{};
}

// Protocol, with the decoders the server calls counted. One missing here leaves its type at nothing, and the count says so.
namespace CountedProtocol
{
	using namespace ::Protocol;

#define COUNTED(a_decoder)                                                          \
	template <class... Args>                                                        \
	auto a_decoder(std::span<const std::uint8_t> a_data, Args... a_args)            \
	{                                                                               \
		auto message = ::Protocol::a_decoder(a_data, a_args...);                    \
		if (message) {                                                              \
			++handled[static_cast<std::uint16_t>(::Protocol::PeekType(a_data).value_or(::Protocol::MessageType{}))]; \
		}                                                                           \
		return message;                                                             \
	}
	COUNTED(DecodeActivation)
	COUNTED(DecodeTogether)
	COUNTED(DecodeGroupDown)
	COUNTED(DecodeActorDeath)
	COUNTED(DecodeActorHealth)
	COUNTED(DecodeActorStates)
	COUNTED(DecodeBenchLinks)
	COUNTED(DecodeBenchNumbers)
	COUNTED(DecodeBenchSettlers)
	COUNTED(DecodeBossShield)
	COUNTED(DecodeGearNames)
	COUNTED(DecodeGoodbye)
	COUNTED(DecodeLeaving)
	COUNTED(DecodeNpcSeat)
	COUNTED(DecodePileDone)
	COUNTED(DecodePlayerFactions)
	COUNTED(DecodeRide)
	COUNTED(DecodeSetStorageAccess)
	COUNTED(DecodeSettlerJobs)
	COUNTED(DecodeStashReport)
	COUNTED(DecodeTakenPieces)
	COUNTED(DecodeBuiltAnims)
	COUNTED(DecodeBuiltStates)
	COUNTED(DecodeChat)
	COUNTED(DecodeClaimDrop)
	COUNTED(DecodeClaims)
	COUNTED(DecodeCompanionReport)
	COUNTED(DecodeContainerChange)
	COUNTED(DecodeDamageAnswer)
	COUNTED(DecodeDestructions)
	COUNTED(DecodeDropRecord)
	COUNTED(DecodeDroppedItem)
	COUNTED(DecodeEquipment)
	COUNTED(DecodeExplosion)
	COUNTED(DecodeFace)
	COUNTED(DecodeFrameBorrow)
	COUNTED(DecodeFrameKit)
	COUNTED(DecodeFrameLending)
	COUNTED(DecodeFrameReturn)
	COUNTED(DecodeHeartbeat)
	COUNTED(DecodeHello)
	COUNTED(DecodeHostCommand)
	COUNTED(DecodeSetBuilders)
	COUNTED(DecodeHostInfoRequest)
	COUNTED(DecodeHostSettlements)
	COUNTED(DecodeOwnSettlements)
	COUNTED(DecodeClearedPieces)
	COUNTED(DecodeKillMove)
	COUNTED(DecodeLine)
	COUNTED(DecodeLoadOrderRequest)
	COUNTED(DecodeLoading)
	COUNTED(DecodeMachineMoves)
	COUNTED(DecodeMarkers)
	COUNTED(DecodeNpcEquipment)
	COUNTED(DecodeNpcIdentity)
	COUNTED(DecodeNpcName)
	COUNTED(DecodeObjectHold)
	COUNTED(DecodeObjectRest)
	COUNTED(DecodePieceDamages)
	COUNTED(DecodePing)
	COUNTED(DecodePingWord)
	COUNTED(DecodePlacing)
	COUNTED(DecodePlayerGrab)
	COUNTED(DecodePlayerVitals)
	COUNTED(DecodePlayerHit)
	COUNTED(DecodePlayerState)
	COUNTED(DecodePlayerStatus)
	COUNTED(DecodePowerStates)
	COUNTED(DecodeQuestAliasDeath)
	COUNTED(DecodeQuestDone)
	COUNTED(DecodeQuestReward)
	COUNTED(DecodeQuestStage)
	COUNTED(DecodeRackGears)
	COUNTED(DecodeRackWeapons)
	COUNTED(DecodeRadiantStage)
	COUNTED(DecodeRadiantStart)
	COUNTED(DecodeRadioState)
	COUNTED(DecodeRefPickedUp)
	COUNTED(DecodeRefState)
	COUNTED(DecodeRelease)
	COUNTED(DecodeRename)
	COUNTED(DecodeReportAnswer)
	COUNTED(DecodeReportAsk)
	COUNTED(DecodeReportPiece)
	COUNTED(DecodeResourceStates)
	COUNTED(DecodeRevive)
	COUNTED(DecodeSettlementAttack)
	COUNTED(DecodeSettlementOwner)
	COUNTED(DecodeShot)
	COUNTED(DecodeSneak)
	COUNTED(DecodeSpawn)
	COUNTED(DecodeStorageListing)
	COUNTED(DecodeStorageRelease)
	COUNTED(DecodeStorageSettle)
	COUNTED(DecodeStorageShort)
	COUNTED(DecodeOthersTook)
	COUNTED(DecodeStorageView)
	COUNTED(DecodeStoryMove)
	COUNTED(DecodeStoryOffer)
	COUNTED(DecodeStoryPicks)
	COUNTED(DecodeStoryQuest)
	COUNTED(DecodeTerminalChoice)
	COUNTED(DecodeTimeScale)
	COUNTED(DecodeTrade)
	COUNTED(DecodeTrapState)
	COUNTED(DecodeVehicle)
	COUNTED(DecodeVoice)
	COUNTED(DecodeWorkshopAnswer)
	COUNTED(DecodeWorkshopItem)
	COUNTED(DecodeWorkshopItems)
	COUNTED(DecodeWorkshopRequest)
	COUNTED(DecodeWorldOrigin)
	COUNTED(DecodeWorldRequest)
	COUNTED(DecodeWorldTime)
	COUNTED(DecodeXpGain)
#undef COUNTED
}

// JoinProof, with a key that costs nothing: the real one takes its time on purpose, and there are several to an input.
namespace CountedJoinProof
{
	using namespace ::JoinProof;

	inline std::optional<Key> DeriveKey(std::string_view a_password, std::span<const std::uint8_t> a_salt)
	{
		return Hmac(a_salt, { reinterpret_cast<const std::uint8_t*>(a_password.data()), a_password.size() });
	}
}

#define Protocol CountedProtocol
#define JoinProof CountedJoinProof
#include "../../common/Server.cpp"
#include "../../common/server/ServerAccess.cpp"
#include "../../common/server/ServerChoices.cpp"
#include "../../common/server/ServerDeaths.cpp"
#include "../../common/server/ServerHost.cpp"
#include "../../common/server/ServerItems.cpp"
#include "../../common/server/ServerJoin.cpp"
#include "../../common/server/ServerLoop.cpp"
#include "../../common/server/ServerNpcs.cpp"
#include "../../common/server/ServerPlayers.cpp"
#include "../../common/server/ServerQuests.cpp"
#include "../../common/server/ServerSending.cpp"
#include "../../common/server/ServerSession.cpp"
#include "../../common/server/ServerStorage.cpp"
#include "../../common/server/ServerWorkshop.cpp"
#include "../../common/server/ServerWorld.cpp"
#undef JoinProof
#undef Protocol

namespace
{
	// The types the server has a handler for, by name, read where it is written (common/server/ServerLoop.cpp, handlePacket).
	std::map<std::string, std::uint16_t> Handlers()
	{
		const auto root = SourceTree::Root();
		REQUIRE(root);
		const auto protocol = SourceTree::CodeOnly(SourceTree::Read(*root / "common" / "Protocol.h"));
		const auto server = SourceTree::CodeOnly(SourceTree::Read(*root / "common" / "server" / "ServerLoop.cpp"));
		const auto from = server.find("void ServerRun::handlePacket");
		const auto to = server.find("\n\t\tdefault:", from);
		const auto types = protocol.find("enum class MessageType");
		REQUIRE((from != std::string::npos && to != std::string::npos && types != std::string::npos));
		constexpr std::string_view          LABEL = "\n\t\tcase MessageType::";
		std::map<std::string, std::uint16_t> out;
		for (auto at = server.find(LABEL, from); at < to; at = server.find(LABEL, at + 1)) {
			const auto begin = at + LABEL.size();
			const auto name = server.substr(begin, server.find(':', begin) - begin);
			const auto value = protocol.find("\t" + name + " = ", types);
			REQUIRE(value != std::string::npos);
			out[name] = static_cast<std::uint16_t>(std::atoi(protocol.c_str() + value + name.size() + 4));
		}
		REQUIRE(!out.empty());
		return out;
	}
}
