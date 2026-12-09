#include "AcNativeSessionWorker.h"

#include "AcNativeGameplay.h"
#include "AcCore/AcSelectionCycle.h"
#include "Misc/ScopeLock.h"

const AcCore::FPublicWeenieDesc* FAcNativeSessionWorker::FindSelectionDescriptionLocked(uint32 ObjectId) const
{
	const auto& Objects = WorldState.GetObjects();
	if (const auto Object = Objects.find(ObjectId); Object != Objects.end() && !Object->second.VisibilityExpiry)
	{
		return &Object->second.Description.Weenie;
	}
	// Vendor stock can have a selectable IID without a corresponding world object.
	const std::optional<AcCore::FVendorInfo>& Stock = WorldState.GetVendor();
	if (Vendor.Id && Stock && Stock->VendorId == Vendor.Id)
	{
		for (const AcCore::FItemProfile& Item : Stock->Items)
		{
			if (Item.ItemId == ObjectId && Item.Amount && Item.Description)
			{
				return &*Item.Description;
			}
		}
	}
	return nullptr;
}

void FAcNativeSessionWorker::SetSelection(uint32 ObjectId)
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load())
	{
		return;
	}
	if (ObjectId && !FindSelectionDescriptionLocked(ObjectId))
	{
		ObjectId = 0;
	}
	bCombatAutoTargetPending = false;
	if (ChangeSelectionLocked(ObjectId))
	{
		GameplayCommands.NotePlayerCommand();
	}
}

// UpdateMutex. Retail's SetSelectedObject (0x58D110): the object a change replaces becomes the previous selection.
bool FAcNativeSessionWorker::ChangeSelectionLocked(uint32 ObjectId)
{
	if (SelectedObjectId == ObjectId)
	{
		return false;
	}
	bCombatAutoTargetPending = false;
	StackSelection = {};
	PreviousSelectedObjectId = SelectedObjectId;
	SelectedObjectId = ObjectId;
	// The release rehearsal's player-path smoke reads this in the packaged game's log (#7371).
	UE_LOG(LogAcNativeSession, Log, TEXT("Native selection 0x%08X"), ObjectId);
	SelectionRange = {};
	SelectionQueries.Refresh(WorldState, SelectedObjectId);
	++SelectionRevision;
	++SelectionIdentityRevision;
	return true;
}

void FAcNativeSessionWorker::LoseSelectionLocked()
{
	if (ChangeSelectionLocked(0))
	{
		bCombatAutoTargetPending = true;
	}
}

void FAcNativeSessionWorker::ObserveSelectionView(uint64 WorldEntrySequence, EAcNativeSelectionViewEvent Event,
	TFunctionRef<bool(uint32)> WasDrawn)
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || Update.WorldEntrySequence != WorldEntrySequence ||
		bCloseRequested.load())
	{
		return;
	}
	bOriginalSelectionView = Event != EAcNativeSelectionViewEvent::Exit;
	if (!bOriginalSelectionView)
	{
		SelectionRange = {};
		bSelectedPartVisible = false;
		bSelectionProbeAwaitingFrame = false;
		return;
	}
	if (Event == EAcNativeSelectionViewEvent::WorldProbe)
	{
		bSelectedPartVisible = false;
		// Wait for the post-probe draw before allowing the transport timer to use the latch.
		bSelectionProbeAwaitingFrame = true;
		return;
	}
	bSelectionProbeAwaitingFrame = false;
	if (!bSelectedPartVisible && SelectedObjectId && WasDrawn(SelectedObjectId))
	{
		bSelectedPartVisible = true;
	}
}

// Transport thread under UpdateMutex. Neither renderer feedback nor selection commands read live movement.
void FAcNativeSessionWorker::PumpSelectionRangeLocked(double Now, bool bInPortal)
{
	if (!bOriginalSelectionView || bSelectionProbeAwaitingFrame || bInPortal ||
		!SelectedObjectId || SelectedObjectId == PlayerId ||
		!SelectionRange.IsDue(Now))
	{
		return;
	}
	uint32 PlacedId = SelectedObjectId;
	const auto& Items = WorldState.GetItems();
	if (const auto Item = Items.find(SelectedObjectId); Item != Items.end() && Item->second.ParentId)
	{
		const uint32 ParentId = Item->second.ParentId;
		if (!Item->second.bWielded || WorldState.IsItemOwned(SelectedObjectId) ||
			ParentId == ExternalContainer.GetOpenId() || ParentId == Vendor.Id ||
			ParentId == WorldState.GetTrade().PartnerId)
		{
			SelectionRange = {};
			return;
		}
		PlacedId = ParentId;
	}
	const auto& Objects = WorldState.GetObjects();
	const auto Target = Objects.find(PlacedId);
	if (Target == Objects.end() || !Target->second.Description.Physics.Position.CellId)
	{
		return;
	}
	AcCore::FObjectPosition Player = PlayerMovement.GetSnapshot().Position;
	if (!Player.CellId)
	{
		if (const auto Object = Objects.find(PlayerId); Object != Objects.end())
		{
			Player = Object->second.Description.Physics.Position;
		}
	}
	if (!SelectionRange.IsRegistered())
	{
		SelectionRange.Register(Player, Now);
	}
	else if (SelectionRange.ShouldClear(Player, Target->second.Description.Physics.Position, Now, bSelectedPartVisible))
	{
		LoseSelectionLocked();
	}
}

void FAcNativeSessionWorker::ObserveInventorySelectionLocked(const AcCore::FInboundMessage& Message,
	uint32 OwnedSelection, uint32 OwnedPreviousSelection, double Now)
{
	if (ObserveStackSelectionLocked(Message, Now))
	{
		return;
	}
	using AcCore::EInventoryEventType;
	const auto* Event = std::get_if<AcCore::FInventoryEvent>(&Message.Payload);
	const uint32 RemovedId = Event && Event->Type == EInventoryEventType::Remove ? std::get<uint32>(Event->Payload) : 0u;
	const uint32 DroppedId = Event && Event->Type == EInventoryEventType::Drop ? std::get<uint32>(Event->Payload) : 0u;
	// Salvage and sales can leave the old description cached. A drop leaves the item available in the world.
	const auto IsLost = [this, RemovedId, DroppedId](uint32 ObjectId, uint32 OwnedBefore)
	{
		return ObjectId && (ObjectId == RemovedId ||
			(ObjectId == OwnedBefore && ObjectId != DroppedId && !WorldState.IsItemOwned(ObjectId)));
	};
	if (IsLost(SelectedObjectId, OwnedSelection))
	{
		LoseSelectionLocked();
		PreviousSelectedObjectId = 0;
	}
	else if (IsLost(PreviousSelectedObjectId, OwnedPreviousSelection))
	{
		PreviousSelectedObjectId = 0;
	}
	if (!SelectedObjectId)
	{
		return;
	}
	if (!FindSelectionDescriptionLocked(SelectedObjectId))
	{
		LoseSelectionLocked();
	}
	else if ((Message.ObjectId == SelectedObjectId && std::holds_alternative<AcCore::FCreateObject>(Message.Payload)) ||
		(Event && Event->Type == EInventoryEventType::VendorInfo && !WorldState.GetObjects().count(SelectedObjectId)))
	{
		++SelectionRevision;
	}
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestSelectionKey(uint32 RetailAction)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld || !AcCore::IsSelectionKey(RetailAction))
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	return GameplayCommands.Enqueue(FAcNativeSelectionKeyCommand{RetailAction});
}

// Transport thread: the world and the player's movement are this thread's; the selection is UpdateMutex's.
void FAcNativeSessionWorker::ApplySelectionKey(uint32 RetailAction)
{
	AcCore::FSelectionKeyContext Context;
	Context.Player = PlayerMovement.GetSnapshot().Position;
	FScopeLock Lock(&UpdateMutex);
	Context.Selection = SelectedObjectId;
	Context.PreviousSelection = PreviousSelectedObjectId;
	if (const std::optional<uint32> Target = AcCore::FindSelectionKeyTarget(WorldState,
		static_cast<AcCore::ESelectionKey>(RetailAction), Context))
	{
		ChangeSelectionLocked(*Target && FindSelectionDescriptionLocked(*Target) ? *Target : 0u);
	}
}

void FAcNativeSessionWorker::ObserveSelectionQueriesLocked(const AcCore::FInboundMessage& Message)
{
	const bool bSelectionChanged = SelectionQueries.Refresh(WorldState, SelectedObjectId);
	const bool bResponseChanged = SelectionQueries.Observe(Message, PlayerId);
	const auto* Inventory = std::get_if<AcCore::FInventoryEvent>(&Message.Payload);
	const auto* Stack = Inventory ? std::get_if<AcCore::FStackSizeUpdate>(&Inventory->Payload) : nullptr;
	const bool bTargetChanged = SelectedObjectId && ((Stack && Stack->ItemId == SelectedObjectId) ||
		(Message.ObjectId == SelectedObjectId && std::holds_alternative<AcCore::FQualityDelta>(Message.Payload)));
	if (bSelectionChanged || bResponseChanged || bTargetChanged)
	{
		++SelectionRevision;
	}
}

bool FAcNativeSessionWorker::PumpSelectionQueries()
{
	// At most two stops and two starts can be pending for the two query channels.
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		std::vector<uint8> Message;
		{
			FScopeLock Lock(&UpdateMutex);
			if (SelectionQueries.Refresh(WorldState, SelectedObjectId))
			{
				++SelectionRevision;
			}
			Message = SelectionQueries.TakeAction(Sequence);
		}
		if (Message.empty())
		{
			return true;
		}
		if (!SendGameAction(Sequence, std::move(Message)))
		{
			return false;
		}
	}
	return true;
}
