#pragma once

// Engine-free (ADR 0059 section 2). See re/wire/social-events.md.
#include "AcCore/AcCoreApi.h"
#include "AcCore/AcGameEnvelopes.h"
#include "AcCore/AcPhysicsMessages.h"

#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace AcCore
{
	constexpr uint32_t AllegianceUpdateEventType = 0x0020u;
	constexpr uint32_t AllegianceUpdateAbortedEventType = 0x0003u;
	constexpr uint32_t AllegianceLoginNotificationEventType = 0x027Au;
	constexpr uint32_t AllegianceInfoResponseEventType = 0x027Cu;
	constexpr uint32_t FellowshipFullUpdateEventType = 0x02BEu;
	constexpr uint32_t FellowshipDisbandEventType = 0x02BFu;
	constexpr uint32_t FellowshipUpdateFellowEventType = 0x02C0u;
	constexpr uint32_t FellowshipQuitEventType = 0x00A3u;
	constexpr uint32_t FellowshipDismissEventType = 0x00A4u;
	constexpr uint32_t FellowshipFellowUpdateDoneEventType = 0x01C9u;
	constexpr uint32_t FellowshipFellowStatsDoneEventType = 0x01CAu;

	struct FAllegianceNode
	{
		uint32_t ParentId = 0;
		uint32_t CharacterId = 0;
		uint32_t CachedExperience = 0;
		uint32_t TithedExperience = 0;
		uint32_t Flags = 0;
		uint8_t Gender = 0;
		uint8_t Heritage = 0;
		uint16_t Rank = 0;
		std::optional<uint32_t> Level;
		uint16_t Loyalty = 0;
		uint16_t Leadership = 0;
		int32_t OnlineTime = 0;
		int32_t AllegianceAge = 0;
		std::optional<double> LegacyOnlineTime;
		std::string Name;
	};

	struct FAllegianceOfficer
	{
		uint32_t CharacterId = 0;
		uint32_t Level = 0;
	};

	struct FAllegianceBindPosition
	{
		uint32_t CellId = 0;
		FVector3 Origin;
		FQuaternion Rotation;
	};

	struct FAllegianceProfile
	{
		uint32_t TotalMembers = 0;
		uint32_t TotalVassals = 0;
		uint16_t Version = 0;
		uint32_t ObsoleteSpokespersonId = 0;
		uint8_t OfficerBucketSizeIndex = 0;
		std::vector<FAllegianceOfficer> Officers;
		std::vector<std::string> OfficerTitles;
		int32_t MonarchBroadcastTime = 0;
		uint32_t MonarchBroadcastCount = 0;
		int32_t SpokespersonBroadcastTime = 0;
		uint32_t SpokespersonBroadcastCount = 0;
		std::string MessageOfTheDay;
		std::string MessageOfTheDaySetter;
		uint32_t ChatRoomId = 0;
		FAllegianceBindPosition BindPosition;
		std::string Name;
		int32_t NameLastSetTime = 0;
		int32_t Locked = 0;
		uint32_t ApprovedVassalId = 0;
		std::vector<FAllegianceNode> Nodes;
	};

	struct FAllegianceUpdate
	{
		uint32_t Context = 0;
		FAllegianceProfile Profile;
	};

	struct FAllegianceUpdateAborted
	{
		uint32_t Context = 0;
	};

	struct FAllegianceInfoResponse
	{
		uint32_t CharacterId = 0;
		FAllegianceProfile Profile;
	};

	struct FAllegianceLoginNotification
	{
		uint32_t CharacterId = 0;
		int32_t LoginFlag = 0;
	};

	struct FFellowshipMember
	{
		uint32_t CharacterId = 0;
		uint32_t CachedExperience = 0;
		uint32_t CachedLuminance = 0;
		uint32_t Level = 0;
		uint32_t MaximumHealth = 0;
		uint32_t MaximumStamina = 0;
		uint32_t MaximumMana = 0;
		uint32_t CurrentHealth = 0;
		uint32_t CurrentStamina = 0;
		uint32_t CurrentMana = 0;
		int32_t ShareLoot = 0;
		std::string Name;
	};

	struct FFellowshipDepartedMember
	{
		uint32_t CharacterId = 0;
		int32_t Value = 0;
	};

	struct FFellowshipFullUpdate
	{
		uint16_t MemberBucketCount = 0;
		std::vector<FFellowshipMember> Members;
		std::string Name;
		uint32_t LeaderId = 0;
		int32_t ShareExperience = 0;
		int32_t EvenExperienceSplit = 0;
		int32_t Open = 0;
		int32_t Locked = 0;
		uint16_t DepartedBucketCount = 0;
		std::vector<FFellowshipDepartedMember> DepartedMembers;
	};

	struct FFellowshipMemberUpdate
	{
		FFellowshipMember Member;
		uint32_t UpdateKind = 0;
	};

	struct FFellowshipCharacterNotice
	{
		uint32_t CharacterId = 0;
	};

	using FSocialEventPayload = std::variant<std::monostate, FAllegianceUpdate,
		FAllegianceUpdateAborted, FAllegianceInfoResponse, FAllegianceLoginNotification,
		FFellowshipFullUpdate, FFellowshipMemberUpdate, FFellowshipCharacterNotice>;

	struct FSocialEvent
	{
		FGameEventEnvelope Envelope;
		FSocialEventPayload Payload;
	};

	// Decode one enveloped event. Disband and empty update completion carry std::monostate.
	// Failure resets OutEvent.
	AC_CORE_API bool DecodeSocialEvent(const uint8_t* Message, size_t Size, FSocialEvent& OutEvent);
}
