#include "AcInventoryWidget.h"
#include "AcBookCodePage.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcWorldDrop.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryDomain.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryPackDragOperation.h"
#include "AcInventoryWidgetParts.h"
#include "AcLobbyDomain.h"
#include "AcRetailToolbarDomain.h"
#include "AcTradeDomain.h"
#include "AcUiModel.h"
#include "Kit/AcUiConfirmation.h"

// ADR 0046 P3-20e: the player's items into the open external container. A drop on the loot window stores
// one owned item (a hook: places it); several are stored one at a time by the bulk move with the
// container as its destination (ADR 0017 s20, 2026-09-28), Protected ones left behind. The selection
// bar's Store in container asks first, as Move here does. The loot window's drop names its destination: the
// container, or one of its packs (the pack shown, or a pack cell dropped on; items only, #1800).

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace InvParts = AcInventoryWidgetParts;

EAcUiItemSlotDrop UAcInventoryWidget::ExternalDropFeedback(const UDragDropOperation* Operation, int64 DestinationIid) const
{
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	if (Drag == nullptr || Domain == nullptr || BoundModel == nullptr || Domain->GetOpenExternalRootIid() <= 0)
	{
		return EAcUiItemSlotDrop::None;
	}
	if (Drag->SourceIids.Num() == 1)
	{
		const int64 Iid = Drag->SourceIids[0];
		const bool bTakes = Domain->IsExternalHookOpen() ? Domain->CanPlaceItemOnHook(Iid) : Domain->CanStoreItem(Iid, DestinationIid);
		return bTakes ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject;
	}
	// Several: a hook holds one; a container takes those it has room for, one at a time.
	if (Domain->IsExternalHookOpen())
	{
		return EAcUiItemSlotDrop::Reject;
	}
	for (const int64 Iid : Drag->SourceIids)
	{
		// As the bulk planner takes them: never a Protected item or a pack.
		FAcUiInventoryItem Item;
		if (BoundModel->FindItem(Iid, Item) && !Item.bProtected && !Item.bContainerSlot && Domain->CanStoreItem(Iid, DestinationIid))
		{
			return EAcUiItemSlotDrop::Accept;
		}
	}
	return EAcUiItemSlotDrop::Reject;
}

bool UAcInventoryWidget::DropOnExternalContainer(UDragDropOperation* Operation, FText& OutRefusal, int64 DestinationIid)
{
	OutRefusal = FText::GetEmpty();
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	if (Drag == nullptr || Domain == nullptr || BoundModel == nullptr || Drag->SourceIids.IsEmpty())
	{
		return false;
	}
	const EAcInventoryLootAllState Looting = Domain->GetLootAllStatus().State;
	if (Looting == EAcInventoryLootAllState::Running || Looting == EAcInventoryLootAllState::Cancelling)
	{
		OutRefusal = LOCTEXT("StoreWhileLooting", "Wait for Loot all to finish.");
		return false;
	}
	const int64 RootIid = Domain->GetOpenExternalRootIid();
	const bool bHook = Domain->IsExternalHookOpen();
	const int64 Destination = DestinationIid > 0 && !bHook ? DestinationIid : RootIid;
	if (RootIid <= 0 || !BoundModel->IsComplete() || BoundModel->IsOperationPending() ||
		Domain->GetBulkMoveStatus().State == EAcInventoryBulkMoveState::Running ||
		Domain->GetBulkMoveStatus().State == EAcInventoryBulkMoveState::Cancelling)
	{
		OutRefusal = LOCTEXT("StoreBusy", "Wait for your last change to finish.");
		return false;
	}
	if (Drag->SourceIids.Num() == 1)
	{
		const int64 Iid = Drag->SourceIids[0];
		FAcUiInventoryItem Item;
		if (!BoundModel->FindItem(Iid, Item))
		{
			OutRefusal = LOCTEXT("StoreNotOwned", "You no longer have that item.");
			return false;
		}
		if (Item.bWielded)
		{
			// Retail refuses a worn item here too (it goes to a pack first).
			OutRefusal = LOCTEXT("StoreWorn", "Take it off before you put it away.");
			return false;
		}
		if (bHook)
		{
			if (Domain->PlaceItemOnHook(Iid))
			{
				return true;
			}
			OutRefusal = Item.bContainerSlot ? LOCTEXT("HookNoPack", "A pack can't go on a hook.")
				: LOCTEXT("HookFull", "The hook already holds something.");
			return false;
		}
		if (Destination != RootIid && Item.bContainerSlot)
		{
			OutRefusal = LOCTEXT("StorePackInPack", "A pack can't go in a pack.");
			return false;
		}
		const int32 Quantity = Domain->GetDragQuantity(Iid, FMath::Max(1, Item.StackSize));
		if (Domain->StoreItemInExternalContainer(Iid, Destination, Quantity))
		{
			RefreshSelectionPresentation();
			return true;
		}
		OutRefusal = Destination != RootIid ? LOCTEXT("StoreNoRoomPack", "There's no room for it in that pack.")
			: LOCTEXT("StoreNoRoom", "There's no room for it in the container.");
		return false;
	}
	if (bHook)
	{
		OutRefusal = LOCTEXT("HookOneItem", "A hook holds one item.");
		return false;
	}
	// Several: stored one at a time, as a move into a pack runs (the drop is the confirmation).
	if (!Domain->PreviewBulkMove(Drag->SourceIids, Destination))
	{
		OutRefusal = LOCTEXT("StoreCantNow", "Those items can't be stored right now.");
		return false;
	}
	if (Domain->GetBulkMoveStatus().PlannedOperations <= 0)
	{
		Domain->CancelBulkMove();
		OutRefusal = LOCTEXT("StoreNothing", "None of those items can go in the container.");
		return false;
	}
	const bool bStarted = Domain->StartBulkMove();
	ApplyOperationStatus();
	return bStarted;
}

bool UAcInventoryWidget::PlanWorldDrop(const UAcInventoryDragOperation& Drag, const FVector2D& ScreenPosition,
	uint32& OutTargetIid, AcCore::FWorldDropDecision& OutDecision) const
{
	OutTargetIid = 0u;
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (!Bridge)
	{
		return false;
	}
	const uint32 PlayerIid = Bridge->GetLastPublishedPlayerId();
	const uint32 GiveTargetIid = Bridge->PickInventoryGiveTargetUnderCursor(PlayerIid, ScreenPosition);
	const UAcLobbyDomain* Lobby = Bridge->GetDomain<UAcLobbyDomain>();
	FAcUiInventoryItem Item;
	// Not the click pick for the player's own body: that prefers anything lying near its feet.
	const uint32 HitIid = Bridge->IsPlayerAt(PlayerIid, ScreenPosition) ? PlayerIid
		: Bridge->PickWorldObjectAt(PlayerIid, ScreenPosition);
	const uint32 ItemIid = static_cast<uint32>(Drag.PrimaryIid);
	if (!Lobby || !BoundModel || !BoundModel->FindItem(Drag.PrimaryIid, Item) ||
		!Lobby->PlanNativeWorldDrop(ItemIid, HitIid, DragQuantity(Item), OutDecision))
	{
		OutTargetIid = GiveTargetIid;
		return false;
	}
	OutTargetIid = HitIid;
	// A creature just beside the pointer still takes an item that would otherwise land on the ground.
	AcCore::FWorldDropDecision Beside;
	if (OutDecision.Route == AcCore::EWorldDropRoute::Ground && GiveTargetIid != 0u && GiveTargetIid != HitIid &&
		Lobby->PlanNativeWorldDrop(ItemIid, GiveTargetIid, DragQuantity(Item), Beside))
	{
		OutTargetIid = GiveTargetIid;
		OutDecision = MoveTemp(Beside);
	}
	return true;
}

void UAcInventoryWidget::ApplyWorldDrop(UAcInventoryDragOperation& Drag, uint32 TargetIid,
	const AcCore::FWorldDropDecision& Decision)
{
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	FString Notice = AcBookCodePage::Decode(Decision.Notice);
	switch (Decision.Route)
	{
	case AcCore::EWorldDropRoute::OwnPack:
		if (!Domain || !UAcRetailToolbarDomain::PlaceInBackpack(*Domain, static_cast<uint32>(Drag.PrimaryIid)))
		{
			Notice = TEXT("You can't move that right now.");
		}
		break;
	case AcCore::EWorldDropRoute::Store:
	{
		FText Refusal;
		if (!DropOnExternalContainer(&Drag, Refusal, 0))
		{
			Notice = Refusal.ToString();
		}
		break;
	}
	case AcCore::EWorldDropRoute::Sell:
		if (Domain)
		{
			Domain->SellDroppedItem(TargetIid, Drag.PrimaryIid);
		}
		break;
	case AcCore::EWorldDropRoute::Trade:
		if (UAcTradeDomain* Trade = Bridge ? Bridge->GetDomain<UAcTradeDomain>() : nullptr)
		{
			Trade->OfferDroppedItem(TargetIid, Drag.PrimaryIid, Drag.IsA<UAcInventoryPackDragOperation>());
		}
		break;
	default:
		break;
	}
	UAcUiModel* UiModel = Bridge ? Bridge->GetUiModel() : nullptr;
	if (UiModel && !Notice.IsEmpty())
	{
		UiModel->ShowLocalNotice(Notice);
	}
}

void UAcInventoryWidget::AskBulkStore()
{
	const int64 RootIid = Domain != nullptr ? Domain->GetOpenExternalRootIid() : 0;
	if (Domain == nullptr || Prompt == nullptr || BulkSelectedIids.IsEmpty() || RootIid <= 0 || Domain->IsExternalHookOpen())
	{
		return;
	}
	ClearPrompt();
	if (!Domain->PreviewBulkMove(GetBulkSelectionArray(), RootIid))
	{
		SetFooter(LOCTEXT("StoreCantNow", "Those items can't be stored right now."), EAcUiTone::Warning);
		return;
	}
	const FAcInventoryBulkMoveStatus Status = Domain->GetBulkMoveStatus();
	if (Status.PlannedOperations <= 0)
	{
		Domain->CancelBulkMove();
		SetFooter(LOCTEXT("StoreNothing", "None of those items can go in the container."), EAcUiTone::Warning);
		return;
	}
	const int32 Skipped = FMath::Max(0, Status.SelectedItems - Status.PlannedOperations);
	FAcUiPayload Payload;
	Payload.Key = InvParts::BulkMovePromptKey;
	Prompt->Ask(Skipped > 0
		? FText::Format(LOCTEXT("StoreAskSome", "Store {0} of the {1} selected items in the container? The rest can't go."),
			Status.PlannedOperations, Status.SelectedItems)
		: FText::Format(LOCTEXT("StoreAsk", "Store {0}|plural(one=the selected item,other=the {0} selected items) in the container?"),
			Status.PlannedOperations),
		LOCTEXT("StoreVerb", "Store"), EAcUiButtonRole::Primary, Payload);
}

#undef LOCTEXT_NAMESPACE
