#include "AcNativeInventory.h"

#include "AcCore/AcInboundMessages.h"
#include "AcCore/AcItemNames.h"
#include "AcCore/AcShadowState.h"
#include "AcNativeCombat.h"
#include "AcNativeDecalChannel.h"
#include "AcNativeSessionWorker.h"
#include "AcNativeWeenieErrorText.h"
#include "Containers/StringConv.h"
#include "Logging/LogMacros.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/ScopeLock.h"

THIRD_PARTY_INCLUDES_START
#include "inventory_player_traits_policy.h"
THIRD_PARTY_INCLUDES_END

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeInventory, Log, All);

static FString AcInventoryStackDisplayName(const AcCore::FShadowState& World, uint32 ItemId,
	const AcCore::FPublicWeenieDesc& Description)
{
	const auto Item = World.GetItems().find(ItemId);
	const uint32 Count = Item == World.GetItems().end() ? Description.StackSize :
		Item->second.StackSize.value_or(Description.StackSize);
	return UTF8_TO_TCHAR(AcCore::FormatItemStackName(Description, Count).c_str());
}

FString AcNativeInventoryRefusalText(const AcCore::FInventoryDecision& Decision, const AcCore::FShadowState& World,
	uint32 ItemId)
{
	using AcCore::EInventoryRefusal;
	switch (Decision.Refusal)
	{
	case EInventoryRefusal::MissingObject: return TEXT("That object is no longer available.");
	case EInventoryRefusal::InvalidItem: return TEXT("That item cannot be used or moved this way.");
	case EInventoryRefusal::UsingOwnTradeOffer:
	case EInventoryRefusal::PartnerTradeOfferNotUseable:
	case EInventoryRefusal::PlacingOwnTradeOffer:
	case EInventoryRefusal::PlacingPartnerTradeOffer:
	{
		const auto Item = World.GetObjects().find(ItemId);
		const FString Name = Item == World.GetObjects().end() ? TEXT("item") :
			AcInventoryStackDisplayName(World, ItemId, Item->second.Description.Weenie);
		if (Decision.Refusal == EInventoryRefusal::UsingOwnTradeOffer)
		{
			return FString::Printf(TEXT("You cannot use the %s because you are trading it"), *Name);
		}
		if (Decision.Refusal == EInventoryRefusal::PartnerTradeOfferNotUseable)
		{
			return FString::Printf(TEXT("The %s cannot be used"), *Name);
		}
		return FString::Printf(TEXT("The %s can't be put in the container"), *Name);
	}
	case EInventoryRefusal::InvalidDestination: return TEXT("Choose an accessible container or a compatible equipment slot.");
	case EInventoryRefusal::ContainerFull: return TEXT("There is no room for that item.");
	case EInventoryRefusal::InvalidQuantity: return TEXT("That item quantity is unavailable.");
	case EInventoryRefusal::RequiresTarget: return TEXT("Choose a target for that item.");
	case EInventoryRefusal::InvalidTarget: return TEXT("That target is incompatible with the item.");
	case EInventoryRefusal::HookIncompatible: return TEXT("That item cannot be placed on the hook.");
	case EInventoryRefusal::AmmoIncompatibleWithLauncher:
	{
		const auto Launcher = World.GetObjects().find(Decision.BlockingItemId);
		const FString Name = Launcher == World.GetObjects().end() ? TEXT("the equipped weapon") :
			UTF8_TO_TCHAR(AcCore::FormatItemDisplayName(Launcher->second.Description.Weenie).c_str());
		return FString::Printf(TEXT("Cannot be used with %s"), *Name);
	}
	case EInventoryRefusal::ClothingOverlap:
	{
		const auto Blocker = World.GetObjects().find(Decision.BlockingItemId);
		if (Blocker != World.GetObjects().end())
		{
			const FString Name = UTF8_TO_TCHAR(AcCore::FormatItemDisplayName(Blocker->second.Description.Weenie).c_str());
			return FString::Printf(TEXT("You must remove your %s to wear that"), *Name);
		}
		return TEXT("You must remove the overlapping item to wear that");
	}
	case EInventoryRefusal::JewellerySlotsOccupied:
	{
		const auto Item = World.GetObjects().find(ItemId);
		constexpr uint32 FingerLocations = 0x000C0000u;
		if (Item != World.GetObjects().end() && (Item->second.Description.Weenie.ValidLocations & FingerLocations) != 0)
		{
			return TEXT("Both ring slots are occupied.");
		}
		return TEXT("You're already wearing jewelry on both wrists.");
	}
	case EInventoryRefusal::OffHandBlockedByReadyWeapon:
	{
		const auto Item = World.GetObjects().find(ItemId);
		if (Item != World.GetObjects().end() && (Item->second.Description.Weenie.ValidLocations & 0x00100000u) != 0)
		{
			const FString Name = UTF8_TO_TCHAR(AcCore::FormatItemDisplayName(Item->second.Description.Weenie).c_str());
			return FString::Printf(TEXT("The %s can't be wielded"), *Name);
		}
		const auto Weapon = World.GetObjects().find(AcCore::FindEquippedWeaponBlockingOffHand(World));
		if (Weapon != World.GetObjects().end())
		{
			const FString Name = UTF8_TO_TCHAR(AcCore::FormatItemDisplayName(Weapon->second.Description.Weenie).c_str());
			return FString::Printf(TEXT("A shield may not be worn with the %s"), *Name);
		}
		return TEXT("A shield may not be worn with the equipped weapon");
	}
	case EInventoryRefusal::DoorNotOperable:
	{
		const auto Door = World.GetObjects().find(ItemId);
		const FString Name = Door == World.GetObjects().end() ? TEXT("Door") :
			UTF8_TO_TCHAR(AcCore::FormatItemDisplayName(Door->second.Description.Weenie).c_str());
		return FString::Printf(TEXT("You can't open or close this %s that way"), *Name);
	}
	default: return TEXT("That item action is unavailable in the native client.");
	}
}

static FString AcNativeInventoryFailureNotice(const AcCore::FInventoryDecision& Request,
	const AcCore::FShadowState& World, uint32 ItemId)
{
	using AcCore::EInventoryActionType;
	const TCHAR* Action = TEXT("used");
	switch (Request.Type)
	{
	case EInventoryActionType::MergeStacks: Action = TEXT("merged"); break;
	case EInventoryActionType::SplitToContainer:
	case EInventoryActionType::SplitToGround:
	case EInventoryActionType::SplitToWield: Action = TEXT("split"); break;
	case EInventoryActionType::PutInContainer:
	{
		const auto Placement = World.GetItems().find(ItemId);
		const auto* Move = std::get_if<AcCore::FPutInContainer>(&Request.Payload);
		const bool bGround = Placement != World.GetItems().end() && !Placement->second.ParentId &&
			!Placement->second.bWielded;
		Action = bGround && Move && Move->ContainerId == World.GetPlayerId() ?
			TEXT("picked up") : TEXT("put in the container");
		break;
	}
	case EInventoryActionType::Drop: Action = TEXT("dropped"); break;
	case EInventoryActionType::GetAndWield: Action = TEXT("wielded"); break;
	case EInventoryActionType::Give: Action = TEXT("given"); break;
	case EInventoryActionType::Buy: Action = TEXT("bought"); break;
	case EInventoryActionType::Sell: Action = TEXT("sold"); break;
	default: break;
	}
	const auto Item = World.GetObjects().find(ItemId);
	const FString Name = Item == World.GetObjects().end() ? FString(TEXT("item")) :
		UTF8_TO_TCHAR(AcCore::FormatItemDisplayName(Item->second.Description.Weenie).c_str());
	return FString::Printf(TEXT("The %s can't be %s"), Name.IsEmpty() ? TEXT("item") : *Name, Action);
}

bool AcChangesNativeInventory(const AcCore::FInboundMessage& Message)
{
	const AcCore::FPrivateQualityUpdate* Quality = std::get_if<AcCore::FPrivateQualityUpdate>(&Message.Payload);
	return std::holds_alternative<AcCore::FPlayerDescription>(Message.Payload) ||
		std::holds_alternative<AcCore::FInventoryEvent>(Message.Payload) ||
		std::holds_alternative<AcCore::FCreateObject>(Message.Payload) ||
		std::holds_alternative<AcCore::FDeleteObject>(Message.Payload) ||
		std::holds_alternative<AcCore::FParentEvent>(Message.Payload) ||
		std::holds_alternative<AcCore::FPickupEvent>(Message.Payload) ||
		std::holds_alternative<AcCore::FQualityDelta>(Message.Payload) ||
		(Quality && Quality->Type == AcCore::EPrivateQualityType::Integer &&
			(Quality->Key == AcInventoryHeritageProperty || Quality->Key == AcInventoryAetheriaProperty ||
				Quality->Key == AcInventoryGenderProperty || Quality->Key == AcInventoryPlayerKillerStatusProperty));
}

void FAcNativeSessionWorker::PostInventoryUseNotice(uint32 ItemId, uint32 TargetId)
{
	const auto& Objects = WorldState.GetObjects();
	const auto Source = Objects.find(ItemId);
	if (Source == Objects.end())
	{
		return;
	}
	const AcCore::FPublicWeenieDesc& SourceDescription = Source->second.Description.Weenie;
	if (TargetId)
	{
		const auto Target = Objects.find(TargetId);
		if (Target == Objects.end())
		{
			return;
		}
		const AcCore::FPublicWeenieDesc& TargetDescription = Target->second.Description.Weenie;
		const FString SourceName = UTF8_TO_TCHAR(AcCore::FormatItemDisplayName(SourceDescription).c_str());
		const FString TargetName = UTF8_TO_TCHAR(AcCore::FormatItemDisplayName(TargetDescription).c_str());
		constexpr uint32 PlayerDescriptionFlag = 0x08;
		const bool bPlayerTarget = (TargetDescription.DescriptionFlags & PlayerDescriptionFlag) != 0;
		PostGameplayNotice(*FString::Printf(TEXT("Using the %s%s%s"), *SourceName,
			bPlayerTarget ? TEXT(" on ") : TEXT(" with the "), *TargetName));
		return;
	}
	const FString SourceName = AcInventoryStackDisplayName(WorldState, ItemId, SourceDescription);
	constexpr uint32 CreatureItemType = 0x10;
	const bool bCreature = (SourceDescription.ItemType & CreatureItemType) != 0;
	PostGameplayNotice(*FString::Printf(TEXT("%s%s"), bCreature ? TEXT("Approaching ") : TEXT("Using the "), *SourceName));
}

static const AcCore::FInventoryEvent* AcFindNativeInventoryResponse(const AcCore::FInboundMessage& Message,
	uint32 PlayerId)
{
	const auto* Event = std::get_if<AcCore::FInventoryEvent>(&Message.Payload);
	return Event && (Event->Envelope.ObjectId == PlayerId || Message.Type.Opcode == static_cast<uint32>(Event->Type))
		? Event : nullptr;
}

FAcNativeInventoryCompletion AcMatchNativeInventoryResponse(const AcCore::FInboundMessage& Message,
	uint32 PlayerId, uint32 ItemId, const AcCore::FInventoryDecision& Pending, bool bClosingExternal)
{
	using AcCore::EInventoryActionType;
	using AcCore::EInventoryEventType;
	const AcCore::FInventoryEvent* Event = AcFindNativeInventoryResponse(Message, PlayerId);
	if (!ItemId || !Event)
	{
		return {};
	}
	if (Event->Type == EInventoryEventType::InventoryFailure)
	{
		const auto& Failure = std::get<AcCore::FInventoryError>(Event->Payload);
		if (Failure.ItemId == ItemId || Failure.ItemId == 0)
		{
			return {true, Failure.ErrorCode, true};
		}
	}
	const uint32* Word = std::get_if<uint32>(&Event->Payload);
	if (bClosingExternal)
	{
		if (Word && Event->Type == EInventoryEventType::UseDone && *Word)
		{
			return {true, *Word};
		}
		return {Event->Type == EInventoryEventType::CloseContainer && Word && *Word == ItemId};
	}
	if (Pending.Type == EInventoryActionType::Use || Pending.Type == EInventoryActionType::UseWithTarget)
	{
		return Event->Type == EInventoryEventType::UseDone && Word ? FAcNativeInventoryCompletion{true, *Word} :
			FAcNativeInventoryCompletion{};
	}
	if (const auto* Move = std::get_if<AcCore::FPutInContainer>(&Pending.Payload))
	{
		const auto* Result = std::get_if<AcCore::FPutInContainerEvent>(&Event->Payload);
		return {Result && Result->Placement.ItemId == ItemId && Result->Placement.ContainerId == Move->ContainerId};
	}
	if (const auto* Wield = std::get_if<AcCore::FWieldItem>(&Pending.Payload))
	{
		const auto* Result = std::get_if<AcCore::FWieldItem>(&Event->Payload);
		return {Result && Result->ItemId == ItemId && (Result->LocationMask & Wield->LocationMask) != 0};
	}
	// #7049: a whole equipped item given away is never removed from the pack. The server dequips it and
	// then places it in the recipient's inventory, so that placement confirms the give.
	if (const auto* Give = std::get_if<AcCore::FGiveItem>(&Pending.Payload))
	{
		const auto* Result = std::get_if<AcCore::FPutInContainerEvent>(&Event->Payload);
		if (Result && Result->Placement.ItemId == ItemId && Result->Placement.ContainerId == Give->RecipientId)
		{
			return {true};
		}
	}
	if (Word && *Word == ItemId)
	{
		if ((Event->Type == EInventoryEventType::Drop && Pending.Type == EInventoryActionType::Drop) ||
			(Event->Type == EInventoryEventType::Remove &&
				(Pending.Type == EInventoryActionType::Give || Pending.Type == EInventoryActionType::MergeStacks)))
		{
			return {true};
		}
	}
	const auto* Stack = std::get_if<AcCore::FStackSizeUpdate>(&Event->Payload);
	// A split equips a new IID. The stack update acknowledges the request's source IID.
	return {Stack && Stack->ItemId == ItemId &&
		(Pending.Type == EInventoryActionType::Give || Pending.Type == EInventoryActionType::MergeStacks ||
			Pending.Type == EInventoryActionType::SplitToContainer || Pending.Type == EInventoryActionType::SplitToGround ||
			Pending.Type == EInventoryActionType::SplitToWield)};
}

static uint32 AcNativeStackCount(const AcCore::FShadowState& World, uint32 ItemId)
{
	const auto Object = World.GetObjects().find(ItemId);
	if (Object == World.GetObjects().end())
	{
		return 0;
	}
	const uint32 DescribedCount = Object->second.Description.Weenie.StackSize;
	const auto Item = World.GetItems().find(ItemId);
	return FMath::Max(1u, Item != World.GetItems().end() ?
		Item->second.StackSize.value_or(DescribedCount) : DescribedCount);
}

void FAcNativeSessionWorker::TrackStackSelectionLocked(uint32 SourceId, double ResponseDeadline)
{
	if (SourceId != SelectedObjectId)
	{
		return;
	}
	StackSelection = {};
	const auto Source = WorldState.GetItems().find(SourceId);
	const AcCore::FPublicWeenieDesc* Description = FindSelectionDescriptionLocked(SourceId);
	if (!Description || Source == WorldState.GetItems().end())
	{
		return;
	}
	const uint32 Count = Source->second.StackSize.value_or(Description->StackSize);
	if (const auto* Merge = std::get_if<AcCore::FStackMerge>(&PendingInventory.Payload))
	{
		const uint32 Amount = static_cast<uint32>(Merge->Amount);
		if (!Amount || Amount > Count)
		{
			return;
		}
		if (Amount < Count)
		{
			// The inventory planner names the preferred carried stack when a partial
			// external withdrawal can merge. Its source stays in the open container.
			if (!ExternalContainer.GetOpenId() || !Source->second.ParentId || WorldState.IsItemOwned(SourceId) ||
				!WorldState.IsItemOwned(Merge->DestinationId))
			{
				return;
			}
			StackSelection.RemainingAmount = Count - Amount;
			StackSelection.PartialMergeTargetTotal = AcNativeStackCount(WorldState, Merge->DestinationId) + Amount;
		}
		StackSelection.MergeTargetId = Merge->DestinationId;
	}
	else if (const auto* Split = std::get_if<AcCore::FSplitToContainer>(&PendingInventory.Payload))
	{
		StackSelection.SplitContainerId = Split->Placement.ContainerId;
		StackSelection.SplitAmount = static_cast<uint32>(Split->Amount);
	}
	else if (const auto* Ground = std::get_if<AcCore::FSplitToGround>(&PendingInventory.Payload))
	{
		StackSelection.SplitAmount = static_cast<uint32>(Ground->Amount);
	}
	else
	{
		return;
	}
	StackSelection.SourceId = SourceId;
	StackSelection.Deadline = ResponseDeadline;
	if (StackSelection.SplitAmount)
	{
		StackSelection.RemainingAmount = Count - StackSelection.SplitAmount;
	}
	StackSelection.WeenieClassId = Description->WeenieClassId;
}

static bool AcMatchesGroundSplitPosition(const AcCore::FObjectPosition& Player, const AcCore::FObjectPosition& Fragment)
{
	if (!Fragment.CellId || Fragment.CellId != Player.CellId)
	{
		return false;
	}
	constexpr float PositionTolerance = 0.25f;
	const FVector2f Offset{Fragment.Origin.X - Player.Origin.X, Fragment.Origin.Y - Player.Origin.Y};
	if (Offset.IsNearlyZero(PositionTolerance))
	{
		return true;
	}
	// ACE can place the fragment at the player's feet or just ahead of the player's local +Y axis.
	constexpr float ForwardDropMeters = 1.1f;
	const AcCore::FQuaternion& Facing = Player.Rotation;
	const FQuat4f Rotation(Facing.X, Facing.Y, Facing.Z, Facing.W);
	const FVector3f Forward = Rotation.GetNormalized().RotateVector(FVector3f(0.0f, ForwardDropMeters, 0.0f));
	return Offset.Equals(FVector2f(Forward.X, Forward.Y), PositionTolerance);
}

bool FAcNativeSessionWorker::ObserveStackSelectionLocked(const AcCore::FInboundMessage& Message, double Now)
{
	using AcCore::EInventoryEventType;
	if (!StackSelection.SourceId)
	{
		return false;
	}
	if (Now >= StackSelection.Deadline || bCloseRequested.load())
	{
		StackSelection = {};
		return false;
	}
	const bool bGroundSplit = StackSelection.SplitAmount && !StackSelection.SplitContainerId;
	if (const AcCore::FInventoryEvent* Event = AcFindNativeInventoryResponse(Message, PlayerId))
	{
		if (const auto* Failure = std::get_if<AcCore::FInventoryError>(&Event->Payload);
			Failure && (!Failure->ItemId || Failure->ItemId == StackSelection.SourceId))
		{
			StackSelection = {};
			return false;
		}
		const auto* Size = std::get_if<AcCore::FStackSizeUpdate>(&Event->Payload);
		if (StackSelection.MergeTargetId && WorldState.IsItemOwned(StackSelection.MergeTargetId))
		{
			if (!StackSelection.PartialMergeTargetTotal && Event->Type == EInventoryEventType::Remove &&
				std::get<uint32>(Event->Payload) == StackSelection.SourceId)
			{
				return ChangeSelectionLocked(StackSelection.MergeTargetId);
			}
			if (StackSelection.PartialMergeTargetTotal && Size &&
				(Size->ItemId == StackSelection.SourceId || Size->ItemId == StackSelection.MergeTargetId) &&
				AcNativeStackCount(WorldState, StackSelection.SourceId) == StackSelection.RemainingAmount &&
				AcNativeStackCount(WorldState, StackSelection.MergeTargetId) == StackSelection.PartialMergeTargetTotal)
			{
				return ChangeSelectionLocked(StackSelection.MergeTargetId);
			}
		}
		if (const auto* Put = std::get_if<AcCore::FPutInContainerEvent>(&Event->Payload);
			StackSelection.SplitContainerId && !StackSelection.bSplitConfirmed && Put &&
			!Put->ContainerProperties && Put->Placement.ItemId && Put->Placement.ContainerId == StackSelection.SplitContainerId &&
			!WorldState.GetObjects().count(Put->Placement.ItemId))
		{
			StackSelection.NewStacks.AddUnique(Put->Placement.ItemId);
		}
		if (StackSelection.SplitAmount && !StackSelection.bSplitConfirmed &&
			Size && Size->ItemId == StackSelection.SourceId && Size->StackSize == StackSelection.RemainingAmount)
		{
			const auto Source = WorldState.GetItems().find(Size->ItemId);
			StackSelection.bSplitConfirmed = Source != WorldState.GetItems().end() &&
				Source->second.StackSize == StackSelection.RemainingAmount;
		}
	}
	if (bGroundSplit && Message.bCreatedObjectInstance && Message.Type.Opcode == AcCore::CreateObjectMessageType &&
		Message.ObjectId != StackSelection.SourceId)
	{
		const auto& Objects = WorldState.GetObjects();
		const auto Object = Objects.find(Message.ObjectId);
		const auto Player = Objects.find(PlayerId);
		if (Object != Objects.end() && Player != Objects.end())
		{
			const AcCore::FCreateObject& Created = Object->second.Description;
			if (!Created.Weenie.ContainerId && !Created.Weenie.WielderId &&
				Created.Weenie.WeenieClassId == StackSelection.WeenieClassId &&
				Created.Weenie.StackSize == StackSelection.SplitAmount &&
				AcMatchesGroundSplitPosition(Player->second.Description.Physics.Position, Created.Physics.Position))
			{
				StackSelection.NewStacks.AddUnique(Message.ObjectId);
			}
		}
	}
	if (!StackSelection.bSplitConfirmed || (bGroundSplit && StackSelection.NewStacks.Num() != 1))
	{
		return false;
	}
	for (const uint32 ItemId : StackSelection.NewStacks)
	{
		const auto Object = WorldState.GetObjects().find(ItemId);
		const auto Item = WorldState.GetItems().find(ItemId);
		if (Object != WorldState.GetObjects().end() && Item != WorldState.GetItems().end() &&
			Object->second.Description.Weenie.WeenieClassId == StackSelection.WeenieClassId &&
			Item->second.ParentId == StackSelection.SplitContainerId && Item->second.StackSize == StackSelection.SplitAmount)
		{
			if (!bGroundSplit && StackSelection.NewStacks.Num() == 1)
			{
				StageDecalVendorSplitLocked(StackSelection.SourceId, ItemId, Now);
			}
			if (bGroundSplit)
			{
				UnresolvedGroundSplit = {};
			}
			return ChangeSelectionLocked(ItemId);
		}
	}
	return false;
}

void FAcNativeSessionWorker::TrackSplitPlacementLocked(uint32 SourceId, double ResponseDeadline)
{
	PendingSplitPlacement = {};
	const auto* Split = std::get_if<AcCore::FSplitToContainer>(&PendingInventory.Payload);
	if (!Split || !PendingInventoryRequestId)
	{
		return;
	}
	const auto Source = WorldState.GetItems().find(SourceId);
	const AcCore::FPublicWeenieDesc* Description = FindSelectionDescriptionLocked(SourceId);
	if (!Description || Source == WorldState.GetItems().end())
	{
		return;
	}
	const uint32 Count = Source->second.StackSize.value_or(Description->StackSize);
	const uint32 Amount = static_cast<uint32>(Split->Amount);
	if (Amount && Amount < Count)
	{
		PendingSplitPlacement = {PendingInventoryRequestId, SourceId, Split->Placement.ContainerId,
			Count - Amount, 0, ResponseDeadline};
	}
}

void FAcNativeSessionWorker::ObserveSplitPlacementLocked(const AcCore::FInboundMessage& Message, double Now)
{
	FPendingSplitPlacement& Split = PendingSplitPlacement;
	if (!Split.RequestId)
	{
		return;
	}
	if (Now >= Split.Deadline || bCloseRequested.load())
	{
		Split = {};
		return;
	}
	const AcCore::FInventoryEvent* Event = AcFindNativeInventoryResponse(Message, PlayerId);
	if (!Event)
	{
		return;
	}
	if (const auto* Failure = std::get_if<AcCore::FInventoryError>(&Event->Payload);
		Failure && (!Failure->ItemId || Failure->ItemId == Split.SourceId))
	{
		Split = {};
		return;
	}
	if (const auto* Put = std::get_if<AcCore::FPutInContainerEvent>(&Event->Payload);
		Put && !Put->ContainerProperties && Put->Placement.ItemId && Put->Placement.ContainerId == Split.ContainerId &&
		!WorldState.GetObjects().count(Put->Placement.ItemId))
	{
		Split.bAmbiguous |= Split.CandidateId && Split.CandidateId != Put->Placement.ItemId;
		Split.CandidateId = Put->Placement.ItemId;
	}
	const auto* Size = std::get_if<AcCore::FStackSizeUpdate>(&Event->Payload);
	if (!Size || Size->ItemId != Split.SourceId)
	{
		return;
	}
	const auto Source = WorldState.GetItems().find(Split.SourceId);
	if (Split.CandidateId && !Split.bAmbiguous && Size->StackSize == Split.Remainder &&
		Source != WorldState.GetItems().end() && Source->second.StackSize == Split.Remainder)
	{
		// The source update completes the operation. Preserve its placement even if another request
		// starts or the selection changes before the server describes the placed item.
		Update.InventorySplitPlacements.RemoveAll(
			[Now](const FAcNativeInventorySplitPlacement& Placement) { return Placement.Deadline <= Now; });
		Update.InventorySplitPlacements.Add({Split.RequestId, Split.CandidateId, Split.Deadline});
		++Update.Revision;
	}
	Split = {};
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestInventory(const AcCore::FInventoryIntent& Intent, uint64 RequestId)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	if (IsInventoryBusyLocked())
	{
		if (SpellDeadline > 0.0 && Intent.Kind == AcCore::EInventoryIntent::Use)
		{
			return EAcNativeGameplayResult::BusyCasting;
		}
		return EAcNativeGameplayResult::Busy;
	}
	FAcNativeInventoryCommand Command{Intent, RequestId};
	if (Intent.Presentation == AcCore::EInventoryPresentation::OriginalViewToolbarUse && SelectedObjectId == Intent.ItemId)
	{
		Command.ToolbarSelectionRevision = SelectionIdentityRevision;
	}
	const EAcNativeGameplayResult Result = GameplayCommands.Enqueue(MoveTemp(Command));
	if (Result == EAcNativeGameplayResult::Queued)
	{
		HoldInventoryLocked();
	}
	return Result;
}

void FAcNativeSessionWorker::ExpireInventory(double Now)
{
	if (PendingInventory.Type == AcCore::EInventoryActionType::None || Now < InventoryDeadline)
	{
		return;
	}
	if (Decal && (PendingInventory.Type == AcCore::EInventoryActionType::Use
		|| PendingInventory.Type == AcCore::EInventoryActionType::UseWithTarget))
	{
		bUseDoneUncertain = true;
	}
	// Retail has no timeout for a direct Use, so a stalled approach ends without a message.
	FinishInventory(AC_INVENTORY_OPERATION_TIMED_OUT, AC_INVENTORY_ERROR_TIMEOUT, 0,
		IsUseAwaitingDone() ? nullptr : TEXT("The server did not confirm the item action."));
}

void FAcNativeSessionWorker::PublishDecalBusyState()
{
	if (!Decal)
	{
		return;
	}
	// The item is set once the request is sent and cleared with its answer or expiry.
	const uint32 ItemId = PendingInventoryItem;
	const AcDecal::EBusyState Busy = ItemId
		? AcNativeDecalBusyState(PendingInventory.Type, WorldState.IsItemOwned(ItemId))
		: AcDecal::EBusyState::Idle;
	Decal->PublishBusyState(Busy, ItemId);
}

bool FAcNativeSessionWorker::IsInventoryBusyLocked() const
{
	return bInventoryQueued && !bInventoryUseAwaitingDone;
}

void FAcNativeSessionWorker::HoldInventoryLocked()
{
	// Behind a Use awaiting its UseDone, the new action holds the route and releases that wait when it is sent.
	bInventoryUseReplacementQueued = bInventoryUseAwaitingDone;
	bInventoryUseAwaitingDone = false;
	bInventoryQueued = true;
}

void FAcNativeSessionWorker::ReleaseUseAwaitingDone()
{
	{
		FScopeLock Lock(&UpdateMutex);
		if (!bInventoryUseReplacementQueued)
		{
			return;
		}
		bInventoryUseReplacementQueued = false;
		// A UseDone may already have finished it.
		if (PendingInventory.Type == AcCore::EInventoryActionType::None)
		{
			return;
		}
		// Retail records no request for a direct Use: the server, not the client, settles the abandoned approach.
		// An external container it was opening keeps its own deadline, so a late open is still accepted.
		if (PendingInventoryRequestId && !bCloseRequested.load())
		{
			ReleasedUseResult = {PendingInventoryRequestId, AC_INVENTORY_OPERATION_SUCCEEDED, AC_INVENTORY_ERROR_NONE, 0,
				Vendor.Revision};
		}
		bPendingExternalClose = false;
		PendingInventoryRequestId = 0;
	}
	PendingInventory = {};
	PendingInventoryItem = 0;
}

bool FAcNativeSessionWorker::TakeInventoryResult(FAcNativeInventoryResult& Out)
{
	FScopeLock Lock(&UpdateMutex);
	// The older completion first: an abandoned Use settles before the replacement that released it.
	FAcNativeInventoryResult& Next = ReleasedUseResult.RequestId ? ReleasedUseResult : InventoryResult;
	if (!Next.RequestId)
	{
		return false;
	}
	Out = Next;
	Next = {};
	return true;
}

void FAcNativeSessionWorker::FinishInventory(uint32 ResultState, uint32 ResultError, uint32 ServerError, const TCHAR* Text)
{
	const uint32 UseId = PendingInventory.Type == AcCore::EInventoryActionType::Use ? PendingInventoryItem : 0;
	const uint32 ShortcutItemId = bCreateShortcutAfterPickup && ResultState == AC_INVENTORY_OPERATION_SUCCEEDED ?
		PendingInventoryItem : 0;
	const uint32 ToolbarPickupId = PendingToolbarSelectionRevision && ResultState == AC_INVENTORY_OPERATION_SUCCEEDED ?
		PendingInventoryItem : 0;
	bCreateShortcutAfterPickup = false;
	PendingInventoryWield.Reset();
	PendingGroundMerge.Reset();
	PendingInventory = {};
	PendingInventoryItem = 0;
	if (Decal && DecalInventoryTicket && !bCloseRequested.load())
	{
		using AcDecal::EResult;
		EResult Result = EResult::Refused;
		if (ResultState == AC_INVENTORY_OPERATION_SUCCEEDED)
		{
			Result = EResult::Succeeded;
		}
		else if (ResultState == AC_INVENTORY_OPERATION_TIMED_OUT)
		{
			Result = EResult::TimedOut;
		}
		else if (ResultError == AC_INVENTORY_ERROR_NOT_IMPLEMENTED)
		{
			Result = EResult::Unsupported;
		}
		Decal->Reply(DecalInventoryTicket, Result, ServerError ? ServerError : ResultError);
	}
	DecalInventoryTicket = 0;
	if (RynthSend.bActive)
	{
		RynthSend.InventoryError = ResultError;
	}
	{
		FScopeLock Lock(&UpdateMutex);
		if (ToolbarPickupId && SelectedObjectId == ToolbarPickupId &&
			SelectionIdentityRevision == *PendingToolbarSelectionRevision)
		{
			ChangeSelectionLocked(0);
		}
		PendingToolbarSelectionRevision.Reset();
		if (DecalVendorStage.SplitSourceId && ResultState != AC_INVENTORY_OPERATION_SUCCEEDED)
		{
			DecalVendorStage.SplitSourceId = 0;
			++DecalVendorStage.Revision;
		}
		CompleteVendorStageLocked(ResultState);
		if (UseId && ResultState != AC_INVENTORY_OPERATION_SUCCEEDED)
		{
			ExternalContainer.FailUse(UseId, bPendingExternalClose);
		}
		bPendingExternalClose = false;
		if (PendingInventoryRequestId && !bCloseRequested.load())
		{
			InventoryResult = {PendingInventoryRequestId, ResultState, ResultError, ServerError, Vendor.Revision};
		}
		PendingInventoryRequestId = 0;
		bInventoryUseAwaitingDone = false;
		// An action already queued behind a Use keeps the route until it is sent.
		bInventoryQueued = bInventoryUseReplacementQueued;
	}
	if (Text)
	{
		PostGameplayNotice(Text);
	}
	if (ShortcutItemId)
	{
		// The inventory response was applied to the world before it reached this completion.
		CreateItemShortcut(ShortcutItemId, {});
	}
}

void FAcNativeSessionWorker::ObserveInventory(const AcCore::FInboundMessage& Message)
{
	using AcCore::EInventoryEventType;
	const auto* Event = std::get_if<AcCore::FInventoryEvent>(&Message.Payload);
	const bool bUseDone = Event && Event->Type == EInventoryEventType::UseDone && Event->Envelope.ObjectId == PlayerId;
	if (bUseDone)
	{
		if (const uint32* ErrorCode = std::get_if<uint32>(&Event->Payload); ErrorCode && *ErrorCode)
		{
			FAcNativeGameplayText Notice;
			if (AcFormatNativeWeenieError(*ErrorCode, {}, Notice.Text, Notice.ChatType))
			{
				Notice.bScreen = Notice.ChatType == 0x1A;
				FScopeLock Lock(&UpdateMutex);
				if (!Notice.Text.IsEmpty() && !bCloseRequested.load())
				{
					AppendUiEvent({MoveTemp(Notice)});
				}
			}
			else
			{
				UE_LOG(LogAcNativeInventory, Log, TEXT("Ignored uncased UseDone error=0x%08X"), *ErrorCode);
			}
		}
		if (bUseDoneUncertain)
		{
			bUseDoneUncertain = false;
			return;
		}
		if (SpellDeadline)
		{
			if (const uint32* ErrorCode = std::get_if<uint32>(&Event->Payload))
			{
				FinishSpellCast(*ErrorCode ? AcDecal::EResult::Refused : AcDecal::EResult::Succeeded, *ErrorCode);
				return;
			}
		}
	}
	const bool bVendorOrder = PendingInventory.Type == AcCore::EInventoryActionType::Buy ||
		PendingInventory.Type == AcCore::EInventoryActionType::Sell;
	if (bVendorOrder && Event && Event->Envelope.ObjectId == PlayerId && Event->Type == EInventoryEventType::VendorInfo &&
		Vendor.Id == PendingInventoryItem)
	{
		FinishInventory(AC_INVENTORY_OPERATION_SUCCEEDED, AC_INVENTORY_ERROR_NONE, 0);
		return;
	}
	FAcNativeInventoryCompletion Completion = AcMatchNativeInventoryResponse(
		Message, PlayerId, PendingInventoryItem, PendingInventory, bPendingExternalClose);
	if (PendingGroundMerge && !Completion.HasFailed())
	{
		if (!AcChangesNativeInventory(Message))
		{
			return;
		}
		FScopeLock Lock(&UpdateMutex);
		const AcCore::FStackMerge& Merge = std::get<AcCore::FStackMerge>(PendingInventory.Payload);
		const auto Source = WorldState.GetItems().find(Merge.SourceId);
		const bool bSourceMatches = PendingGroundMerge->SourceRemaining == 0
			? WorldState.GetObjects().count(Merge.SourceId) == 0
			: Source != WorldState.GetItems().end() && !Source->second.ParentId && !Source->second.bWielded &&
				AcNativeStackCount(WorldState, Merge.SourceId) == PendingGroundMerge->SourceRemaining;
		Completion = {bSourceMatches && WorldState.IsItemOwned(Merge.DestinationId) &&
			AcNativeStackCount(WorldState, Merge.DestinationId) == PendingGroundMerge->TargetTotal};
	}
	if (Completion.bComplete)
	{
		if (!Completion.HasFailed() && PendingInventoryWield)
		{
			// The reducer already applied the matching stow. Replan on the next
			// pump, keeping the original request and Decal ticket pending.
			PendingInventory = {};
			PendingInventoryItem = 0;
			return;
		}
		FString ErrorText;
		if (Completion.HasFailed() && !bUseDone)
		{
			UE_LOG(LogAcNativeInventory, Verbose, TEXT("Inventory action 0x%04X for 0x%08X refused (code 0x%08X)"),
				static_cast<uint32>(PendingInventory.Type), PendingInventoryItem, Completion.Error);
			FScopeLock Lock(&UpdateMutex);
			// The active split owns this correlation unless another split overlapped it.
			if (PendingInventory.Type == AcCore::EInventoryActionType::SplitToGround &&
				UnresolvedGroundSplit.SourceId == PendingInventoryItem)
			{
				UnresolvedGroundSplit = {};
			}
			ErrorText = AcNativeInventoryFailureNotice(PendingInventory, WorldState, PendingInventoryItem);
		}
		FinishInventory(Completion.HasFailed() ? AC_INVENTORY_OPERATION_FAILED : AC_INVENTORY_OPERATION_SUCCEEDED,
			Completion.HasFailed() ? AC_INVENTORY_ERROR_SERVER_REFUSED : AC_INVENTORY_ERROR_NONE,
			Completion.Error, ErrorText.IsEmpty() ? nullptr : *ErrorText);
	}
}

void FAcNativeSessionWorker::ResumeInventoryWield(double Now)
{
	if (!PendingInventoryWield || PendingInventory.Type != AcCore::EInventoryActionType::None)
	{
		return;
	}
	const AcCore::FInventoryIntent Intent = *PendingInventoryWield;
	{
		FScopeLock Lock(&UpdateMutex);
		PendingInventory = AcCore::PlanInventoryAction(WorldState, Intent, ExternalContainer.GetOpenId(), &Salvage);
	}
	if (PendingInventory.Refusal != AcCore::EInventoryRefusal::None || Combat.IsAttacking())
	{
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED, 0,
			TEXT("The equipment changed before the new item could be wielded."));
		return;
	}
	uint32 ItemId = Intent.ItemId;
	if (const AcCore::FPutInContainer* Stow = std::get_if<AcCore::FPutInContainer>(&PendingInventory.Payload);
		Stow && Stow->ItemId != Intent.ItemId)
	{
		ItemId = Stow->ItemId;
	}
	else
	{
		PendingInventoryWield.Reset();
	}
	SendInventoryDecision(ItemId, Now);
}

void FAcNativeSessionWorker::SendInventory(const FAcNativeInventoryCommand& Command, double Now)
{
	ReleaseUseAwaitingDone();
	PendingInventoryRequestId = Command.RequestId;
	AcCore::FInventoryIntent Intent = Command.Intent;
	bPendingExternalClose = Intent.Kind == AcCore::EInventoryIntent::CloseContainer;
	const bool bEndowment = Intent.Kind == AcCore::EInventoryIntent::UseEndowment;
	const bool bUse = Intent.Kind == AcCore::EInventoryIntent::Use || Intent.Kind == AcCore::EInventoryIntent::UseOnTarget ||
		bEndowment;
	if (Combat.IsAttacking() || (bUse && (bUseDoneUncertain || Now < LastItemUse + ItemUseInterval)))
	{
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_NOT_READY, 0,
			Combat.IsAttacking() ? TEXT("You cannot move or use an item while attacking.") : TEXT("Wait before using another item."));
		return;
	}
	FString SentNotice;
	{
		FScopeLock Lock(&UpdateMutex);
		if (bEndowment)
		{
			Intent.TargetId = SelectedObjectId;
		}
		if (IsPlayerOptionEnabled(AcCore::MainPackPreferredOptionId))
		{
			Intent.OpenPackId = 0;
		}
		PendingInventory = AcCore::PlanInventoryAction(WorldState, Intent, ExternalContainer.GetOpenId(), &Salvage);
		if (Command.ToolbarSelectionRevision && PendingInventory.Type == AcCore::EInventoryActionType::PutInContainer)
		{
			const auto Object = WorldState.GetObjects().find(Intent.ItemId);
			if (Object != WorldState.GetObjects().end() && Object->second.Description.Weenie.MaxStackSize <= 1)
			{
				const AcCore::FPublicWeenieDesc& Description = Object->second.Description.Weenie;
				const auto Placement = WorldState.GetItems().find(Intent.ItemId);
				const bool bOnGround = Placement != WorldState.GetItems().end() ?
					!Placement->second.ParentId && !Placement->second.bWielded : !Description.ContainerId && !Description.WielderId;
				if (bOnGround)
				{
					PendingToolbarSelectionRevision = Command.ToolbarSelectionRevision;
				}
			}
		}
		if (const auto* Merge = std::get_if<AcCore::FStackMerge>(&PendingInventory.Payload);
			Intent.Kind == AcCore::EInventoryIntent::MergeFromGround && Merge)
		{
			const uint32 Amount = static_cast<uint32>(Merge->Amount);
			PendingGroundMerge = FPendingGroundMerge{AcNativeStackCount(WorldState, Merge->SourceId) - Amount,
				AcNativeStackCount(WorldState, Merge->DestinationId) + Amount};
		}
		if (bEndowment && PendingInventory.Type == AcCore::EInventoryActionType::UseWithTarget)
		{
			const auto& Objects = WorldState.GetObjects();
			const auto Item = Objects.find(Intent.ItemId);
			const auto Target = Objects.find(Intent.TargetId);
			if (Item != Objects.end() && Target != Objects.end())
			{
				const FString ItemName = AcDecodeNativeCombatNarrowText(
					AcCore::FormatItemDisplayName(Item->second.Description.Weenie));
				const FString TargetName = AcDecodeNativeCombatNarrowText(
					AcCore::FormatItemDisplayName(Target->second.Description.Weenie));
				if (!ItemName.IsEmpty() && !TargetName.IsEmpty())
				{
					SentNotice = FString::Printf(TEXT("Using the %s with the %s"), *ItemName, *TargetName);
				}
			}
		}
	}
	if (Intent.Kind == AcCore::EInventoryIntent::Use &&
		PendingInventory.Refusal == AcCore::EInventoryRefusal::None && ConfirmItemUse(Command))
	{
		return;
	}
	if (bUse && WorldState.GetObjects().count(Intent.ItemId) != 0)
	{
		LastItemUse = Now;
	}
	if (PendingInventory.Refusal != AcCore::EInventoryRefusal::None)
	{
		const FString RefusalText = AcNativeInventoryRefusalText(PendingInventory, WorldState, Intent.ItemId);
		if (PendingInventory.Refusal == AcCore::EInventoryRefusal::PlacingPartnerTradeOffer)
		{
			PostGameplayNotice(TEXT("Source item not found!"));
		}
		if (DecalInventoryTicket)
		{
			UE_LOG(LogAcNativeInventory, Warning,
				TEXT("Decal inventory intent %u refused for item 0x%08x, target 0x%08x: %u (%s)"),
				static_cast<uint32>(Intent.Kind), Intent.ItemId, Intent.TargetId,
				static_cast<uint32>(PendingInventory.Refusal), *RefusalText);
		}
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED, 0,
			*RefusalText);
		return;
	}
	if (PendingInventory.LocalAction == AcCore::EInventoryLocalAction::NoOp)
	{
		UE_LOG(LogAcNativeInventory, Verbose, TEXT("Inventory action completed locally for item 0x%08x"),
			Intent.ItemId);
		FinishInventory(AC_INVENTORY_OPERATION_SUCCEEDED, AC_INVENTORY_ERROR_NONE, 0);
		return;
	}
	if (PendingInventory.LocalAction != AcCore::EInventoryLocalAction::None)
	{
		if (DecalInventoryTicket && PendingInventory.LocalAction != AcCore::EInventoryLocalAction::OpenSalvage)
		{
			FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NOT_IMPLEMENTED, 0);
			return;
		}
		bool bHandled = true;
		if (PendingInventory.LocalAction == AcCore::EInventoryLocalAction::BeginChess)
		{
			bHandled = UseChessBoard(Intent.ItemId);
		}
		else
		{
			OpenSalvage(Intent.ItemId);
		}
		FinishInventory(bHandled ? AC_INVENTORY_OPERATION_SUCCEEDED : AC_INVENTORY_OPERATION_FAILED,
			bHandled ? AC_INVENTORY_ERROR_NONE : AC_INVENTORY_ERROR_NATIVE_NOT_READY, 0);
		return;
	}
	if (Intent.Kind == AcCore::EInventoryIntent::UseOnTarget && !PlanTargetedInventoryUse(Intent, Now))
	{
		return;
	}
	uint32 ItemId = Intent.ItemId;
	if (const AcCore::FPutInContainer* Stow = std::get_if<AcCore::FPutInContainer>(&PendingInventory.Payload);
		Stow && Stow->ItemId != Intent.ItemId)
	{
		PendingInventoryWield = Intent;
		if (Intent.Kind == AcCore::EInventoryIntent::Use || PendingInventory.bChooseWieldSlotAfterStow)
		{
			PendingInventoryWield->Kind = AcCore::EInventoryIntent::Wield;
		}
		if (PendingInventory.bChooseWieldSlotAfterStow)
		{
			PendingInventoryWield->Slot = 0;
		}
		if (PendingInventory.bAnnounceWieldStow)
		{
			const auto Blocker = WorldState.GetObjects().find(Stow->ItemId);
			if (Stow->ContainerId == WorldState.GetPlayerId() && Blocker != WorldState.GetObjects().end())
			{
				const FString Name = UTF8_TO_TCHAR(AcCore::FormatItemDisplayName(Blocker->second.Description.Weenie).c_str());
				SentNotice = FString::Printf(TEXT("Moving %s to your backpack"), *Name);
			}
		}
		ItemId = Stow->ItemId;
	}
	if (SendInventoryDecision(ItemId, Now, !bEndowment))
	{
		if (bPendingExternalClose && Intent.Presentation == AcCore::EInventoryPresentation::OriginalViewExternalClose)
		{
			PostInventoryUseNotice(ItemId);
		}
		if (!SentNotice.IsEmpty())
		{
			PostGameplayNotice(*SentNotice);
		}
	}
}

bool FAcNativeSessionWorker::SendInventoryDecision(uint32 ItemId, double Now, bool bObserveWorldUse)
{
	const bool bWorldUse = bObserveWorldUse && PendingInventory.Type == AcCore::EInventoryActionType::Use;
	if (bWorldUse && Book.IsWaitingForContents(ItemId))
	{
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_NOT_READY, 0,
			TEXT("This book is still waiting for its contents."));
		return false;
	}
	const uint32 Sequence = LastActionSequence.load() + 1u;
	std::vector<uint8_t> Bytes = AcCore::EncodeInventoryAction(Sequence, PendingInventory.Type, PendingInventory.Payload);
	if (Bytes.empty())
	{
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NOT_IMPLEMENTED, 0,
			TEXT("That item action is unavailable in the native client."));
		return false;
	}
	PendingInventoryItem = ItemId;
	InventoryDeadline = Now + InventoryResponseSeconds;
	if (PendingInventory.Type == AcCore::EInventoryActionType::UseWithTarget)
	{
		CraftingRequestDeadline = Now + CraftQuestionSeconds;
	}
	if (!SendGameAction(Sequence, std::move(Bytes)))
	{
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_NOT_READY, 0);
		return false;
	}
	const AcCore::EInventoryActionType Type = PendingInventory.Type;
	const bool bGroundSplit = Type == AcCore::EInventoryActionType::SplitToGround;
	const bool bTrackPlacement = Type == AcCore::EInventoryActionType::SplitToContainer ||
		Type == AcCore::EInventoryActionType::MergeStacks;
	if (PendingGroundMerge)
	{
		FScopeLock Lock(&UpdateMutex);
		if (SelectedObjectId == ItemId)
		{
			const AcCore::FStackMerge& Merge = std::get<AcCore::FStackMerge>(PendingInventory.Payload);
			ChangeSelectionLocked(Merge.DestinationId);
		}
	}
	else if (bTrackPlacement || bGroundSplit)
	{
		FScopeLock Lock(&UpdateMutex);
		const bool bOverlappingGroundSplit = bGroundSplit && Now < UnresolvedGroundSplit.Deadline;
		if (bGroundSplit)
		{
			UnresolvedGroundSplit = {bOverlappingGroundSplit ? 0u : ItemId, InventoryDeadline};
		}
		if (bOverlappingGroundSplit)
		{
			// A late ground object carries no split request identity. Allow both requests without retargeting.
			StackSelection = {};
		}
		else
		{
			TrackStackSelectionLocked(ItemId, InventoryDeadline);
		}
		if (bTrackPlacement)
		{
			TrackSplitPlacementLocked(ItemId, InventoryDeadline);
		}
	}
	if (DecalInventoryTicket && (bDecalInventoryRepliesOnSend || Type == AcCore::EInventoryActionType::Drop ||
		Type == AcCore::EInventoryActionType::SplitToGround))
	{
		// Stock returns after submission, an automatic wield's swap included. The inventory lane stays
		// pending for the server response and any wield continuation.
		Decal->Reply(DecalInventoryTicket, AcDecal::EResult::Succeeded);
		DecalInventoryTicket = 0;
	}
	if (bWorldUse)
	{
		if (!bPendingExternalClose)
		{
			PostInventoryUseNotice(ItemId);
		}
		FScopeLock Lock(&UpdateMutex);
		ExternalContainer.BeginUse(WorldState, ItemId, bPendingExternalClose, InventoryDeadline);
		Housing.ExpectUse(ItemId, InventoryDeadline);
		Book.ExpectUse(ItemId, InventoryDeadline);
	}
	if (IsUseAwaitingDone())
	{
		FScopeLock Lock(&UpdateMutex);
		bInventoryUseAwaitingDone = true;
	}
	return true;
}

bool FAcNativeSessionWorker::IsUseAwaitingDone() const
{
	// A plugin's Use keeps the route until its one reply.
	return !DecalInventoryTicket && (PendingInventory.Type == AcCore::EInventoryActionType::Use ||
		PendingInventory.Type == AcCore::EInventoryActionType::UseWithTarget);
}
