#include "AcNativeCraftUse.h"

#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcInboundMessages.h"
#include "AcCore/AcShadowState.h"
#include "AcNativeInventory.h"
#include "Logging/LogMacros.h"

#include <variant>

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeCraftUse, Log, All);

void FAcNativeCraftUse::Begin(const AcCore::FUseWithTarget& Use, const AcCore::FShadowState& World)
{
	constexpr uint32 CookingItemType = 0x00400000u;
	*this = {};
	const auto Tool = World.GetObjects().find(Use.ToolId);
	if (Tool != World.GetObjects().end() && (Tool->second.Description.Weenie.ItemType & CookingItemType) != 0 &&
		World.IsItemOwned(Use.ToolId) && World.IsItemOwned(Use.TargetId))
	{
		Sent = Use;
		ToolCount = AcNativeStackCount(World, Use.ToolId);
		TargetCount = AcNativeStackCount(World, Use.TargetId);
	}
}

void FAcNativeCraftUse::Observe(const AcCore::FInboundMessage& Message, uint32 PlayerId, const AcCore::FShadowState& World)
{
	using AcCore::ECommunicationEventType;
	if (const auto* Said = std::get_if<AcCore::FCommunicationEvent>(&Message.Payload))
	{
		switch (Said->Type)
		{
		case ECommunicationEventType::PopUpString:
		case ECommunicationEventType::PopUpStringAlias:
		case ECommunicationEventType::TextboxString:
		case ECommunicationEventType::TransientString:
		case ECommunicationEventType::TransientStringAlias:
		case ECommunicationEventType::WeenieError:
		case ECommunicationEventType::WeenieErrorWithString:
			bServerSpoke = true;
			break;
		default:
			break;
		}
		return;
	}
	const AcCore::FInventoryEvent* Event = AcFindNativeInventoryResponse(Message, PlayerId);
	const auto* Failure = Event && Event->Type == AcCore::EInventoryEventType::InventoryFailure ?
		std::get_if<AcCore::FInventoryError>(&Event->Payload) : nullptr;
	if (Failure && Failure->ItemId && World.GetObjects().count(Failure->ItemId) == 0 &&
		AcIsInventoryFailureExplained(Failure->ErrorCode))
	{
		UE_LOG(LogAcNativeCraftUse, Log, TEXT("A use was refused its new item 0x%08X (code 0x%04X)"),
			Failure->ItemId, Failure->ErrorCode);
		bNewItemRefused = true;
	}
}

AcCore::EInventoryRefusal FAcNativeCraftUse::FindUnsaidRefusal(const AcCore::FShadowState& World, bool bServerExplains) const
{
	using AcCore::EInventoryRefusal;
	if (bServerExplains || bServerSpoke)
	{
		return EInventoryRefusal::None;
	}
	if (bNewItemRefused)
	{
		// The code is no reason: it speaks of gifts.
		return AcCore::IsMainPackFull(World) ? EInventoryRefusal::ContainerFull : EInventoryRefusal::None;
	}
	// The changes that a recipe makes come before the end of the use.
	const bool bNothingChanged = Sent && World.IsItemOwned(Sent->ToolId) && World.IsItemOwned(Sent->TargetId) &&
		AcNativeStackCount(World, Sent->ToolId) == ToolCount && AcNativeStackCount(World, Sent->TargetId) == TargetCount;
	return bNothingChanged ? EInventoryRefusal::InvalidTarget : EInventoryRefusal::None;
}
