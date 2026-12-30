#include "AcNativeInventoryStacks.h"

#include "AcNativeInventory.h"
#include "AcCore/AcInboundMessages.h"
#include "AcCore/AcShadowState.h"
#include "AcNativeSessionWorker.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

// Which stack a split or a merge leaves the player with, read from the server's answers.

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

// The server may describe a new stack before or after it places it.
static bool AcIsNewStack(const AcCore::FShadowState& World, const TArray<uint32>& CreatedObjects, uint32 ItemId)
{
	return !World.GetObjects().count(ItemId) || CreatedObjects.Contains(ItemId);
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
	if (TakenMergeTotal && StackSelection.MergeTargetId && StackSelection.SourceId == PendingInventoryItem)
	{
		if (IsTakenMergeDone())
		{
			return ChangeSelectionLocked(StackSelection.MergeTargetId);
		}
		if (Message.DeletedObject && Message.ObjectId == StackSelection.SourceId)
		{
			// The carried stack's count can still follow. Until then nothing is selected, and a newer choice stands.
			const FAcNativeStackSelection Kept = StackSelection;
			LoseSelectionLocked();
			StackSelection = Kept;
			return true;
		}
	}
	const bool bGroundSplit = StackSelection.SplitAmount && !StackSelection.SplitContainerId;
	if (Message.bCreatedObjectInstance && StackSelection.SplitContainerId)
	{
		StackSelection.CreatedObjects.AddUnique(Message.ObjectId);
	}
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
			AcIsNewStack(WorldState, StackSelection.CreatedObjects, Put->Placement.ItemId))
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
	FAcNativePendingSplitPlacement& Split = PendingSplitPlacement;
	if (!Split.RequestId)
	{
		return;
	}
	if (Now >= Split.Deadline || bCloseRequested.load())
	{
		Split = {};
		return;
	}
	if (Message.bCreatedObjectInstance)
	{
		Split.CreatedObjects.AddUnique(Message.ObjectId);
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
		AcIsNewStack(WorldState, Split.CreatedObjects, Put->Placement.ItemId))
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

void FAcNativeSessionWorker::TrackTakenMerge()
{
	TakenMergeTotal.Reset();
	const auto* Merge = std::get_if<AcCore::FStackMerge>(&PendingInventory.Payload);
	if (!Merge || PendingGroundMerge || WorldState.IsItemOwned(Merge->SourceId))
	{
		return;
	}
	const uint32 Amount = static_cast<uint32>(Merge->Amount);
	if (Amount == AcNativeStackCount(WorldState, Merge->SourceId))
	{
		TakenMergeTotal = AcNativeStackCount(WorldState, Merge->DestinationId) + Amount;
	}
}

// For a stack merged from the ground, a Classic Dereth server only changes the carried stack's count and deletes the
// ground object. Neither confirms the request, so the two together show that the merge is over (#10238).
bool FAcNativeSessionWorker::IsTakenMergeDone() const
{
	const auto* Merge = std::get_if<AcCore::FStackMerge>(&PendingInventory.Payload);
	return TakenMergeTotal && Merge && !WorldState.GetObjects().count(Merge->SourceId) &&
		WorldState.IsItemOwned(Merge->DestinationId) &&
		AcNativeStackCount(WorldState, Merge->DestinationId) >= *TakenMergeTotal;
}
