#pragma once

#include "AcCore/AcAccountNotices.h"

#include "AcCore/AcConfirmationMessages.h"
#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcContractTracker.h"
#include "AcCore/AcBookEvents.h"
#include "AcCore/AcChessMessages.h"
#include "AcCore/AcCreateObject.h"
#include "AcCore/AcHousingEvents.h"
#include "AcCore/AcInventoryEvents.h"
#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcMagicCombatEvents.h"
#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcPrivateQualities.h"
#include "AcCore/AcQualityDeltas.h"
#include "AcCore/AcRoutineCallbacks.h"
#include "AcCore/AcSocialEvents.h"
#include "AcCore/AcSocialMessages.h"

#include <optional>

namespace AcCore
{
	enum class EInboundDecode : uint8_t
	{
		Unknown,
		Malformed,
		Decoded,
	};

	struct FInboundMessageType
	{
		uint32_t Opcode = 0;
		uint32_t Event = 0;

		static FInboundMessageType FromEvent(uint32_t EventType) { return {GameEventMessageType, EventType}; }
	};

	struct FAdminEnvirons
	{
		uint32_t Mode = 0;
	};

	using FInboundPayload = std::variant<std::monostate, FCreatePlayer, FCreateObject,
		FDeleteObject, FUpdatePosition, FUpdateMotion, FUpdatePositionAndMovement, FParentEvent,
		FPickupEvent, FSetState, FVectorUpdate, FPlayerTeleport, FPlayerDescription,
		FPrivateQualityUpdate, FQualityDelta, FInventoryEvent, FMagicCombatEvent, FFriendsUpdate,
		FCharacterTitleTable, FContractTrackerTable, FContractTrackerUpdate, FAddOrSetCharacterTitle,
		FBookEvent, FHousingEvent, FSocialEvent, FObjectDescriptionUpdate, FChessEvent, FPlayScriptId, FPlayScriptType,
		FSoundEvent, FWorldInfo, FConfirmationEvent, FCommunicationEvent, FAdminEnvirons, FAppraisalResponse,
		FItemManaResponse, FAccountNotice>;

	struct FInboundMessage
	{
		FInboundMessageType Type;
		uint32_t ObjectId = 0;
		const char* Name = nullptr;
		FInboundPayload Payload;
		// Set by the shadow reducer only when this delete actually removes an instance.
		std::optional<FCreateObject> DeletedObject;
		bool bCreatedObjectInstance = false;
	};

	// Decodes the registered inbound families, retaining the payloads needed to build state.
	// An unknown opcode and a rejected known payload are distinct results.
	EInboundDecode DecodeInboundMessage(const uint8_t* Bytes, size_t Size, FInboundMessage& OutMessage);
}
