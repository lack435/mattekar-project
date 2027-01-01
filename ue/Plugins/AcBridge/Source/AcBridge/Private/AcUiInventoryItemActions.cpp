#include "AcUiInventory.h"

#include "AcBridgeSubsystem.h"
#include "AcInventoryDomain.h"
#include "AcInventoryTransferPolicy.h"
#include "AcLobbyDomain.h"
#include "AcSettingsModel.h"
#include "AcTargetedUse.h"
#include "AcUiInventoryModel.h"
#include "Math/UnrealMathUtility.h"

static bool AcIsValidModItemId(int64 Iid)
{
	return Iid > 0 && Iid <= 0xFFFFFFFFll;
}

static const TCHAR* AcProtectedModRefusalReason()
{
	return TEXT("That item is protected. Enable 'Allow Mods to Act on Protected Items' in Settings > Interface to allow mods to drop or give protected items.");
}

static FAcUiInventoryTransferDecision AcEvaluateModTransfer(
	UAcInventoryDomain& Domain, FAcUiInventoryTransferRequest& Request, bool bAllowProtected)
{
	Request.bConfirmed = false;
	Request.bForceProtected = bAllowProtected;
	FAcUiInventoryTransferDecision Decision = Domain.EvaluateTransferRequest(Request);
	// Mod actions have no interactive confirmation dialog:
	// - Ordinary drops (EVERY_DROP alone, no risky flags) are confirmed automatically so DropItem
	//   works under Mattekar's default DropConfirmationLevel = 2.
	// - Protected items are confirmed only when the player enabled AllowModsProtectedItems AND no
	//   other risky confirmation reason (equipped, rare, high-value) applies.
	const uint32 AllowedConfirmReasons = AC_INVENTORY_TRANSFER_REASON_EVERY_DROP |
		(bAllowProtected ? AC_INVENTORY_TRANSFER_REASON_PROTECTED : 0u);
	if (!Decision.bAllowed &&
		Decision.Error == static_cast<int32>(AC_INVENTORY_TRANSFER_POLICY_CONFIRMATION_REQUIRED) &&
		Decision.ReasonFlags != 0 &&
		(static_cast<uint32>(Decision.ReasonFlags) & ~AllowedConfirmReasons) == 0u)
	{
		Request.bConfirmed = true;
		Decision = Domain.EvaluateTransferRequest(Request);
	}
	return Decision;
}

bool UAcUiInventory::CanActOnProtectedItems() const
{
	const UAcSettingsModel* Settings = InventoryDomain ? InventoryDomain->GetSettingsModel() : nullptr;
	return Settings != nullptr && Settings->GetCommitted().bAllowModsProtectedItems;
}

bool UAcUiInventory::CanOfferItemTo(int64 RecipientIid) const
{
	if (!AcIsValidModItemId(RecipientIid))
	{
		return false;
	}
	if (TestTransport && TestTransport->CanOfferItemTo)
	{
		return TestTransport->CanOfferItemTo(static_cast<uint32>(RecipientIid));
	}
	if (const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr)
	{
		if (Lobby->IsNativeBackend())
		{
			return Lobby->CanNativeBeOfferedItems(static_cast<uint32>(RecipientIid));
		}
	}
	// On the retail backend without native world state, let the client/server validate the recipient.
	return true;
}

void UAcUiInventory::BeginInFlightOperation(const FQueueEntry& Entry, double Now, int64 InventoryRequestId)
{
	NextAllowedSendSeconds = Now + MinSpacingSeconds;
	InFlight = FInFlightRequest();
	InFlight.Entry = Entry;
	InFlight.Stage = EInFlightStage::AwaitingOperationResult;
	InFlight.InventoryRequestId = InventoryRequestId;
	InFlight.Deadline = Now + ActionTimeoutSeconds;
}

bool UAcUiInventory::MoveItem(int64 ItemIid, int64 DestinationPackIid, int32 SlotIndex, int64& OutRequestId,
	UObject* Owner)
{
	OutRequestId = 0;
	if (!bInWorld || bInPortal || InventoryDomain == nullptr || InventoryModel == nullptr ||
		!AcIsValidModItemId(ItemIid) ||
		(DestinationPackIid != 0 && !AcIsValidModItemId(DestinationPackIid)))
	{
		return false;
	}
	FQueueEntry Entry;
	Entry.Kind = EAcUiItemActionKind::MoveItem;
	Entry.ItemIid = ItemIid;
	Entry.TargetIid = DestinationPackIid;
	Entry.SlotIndex = SlotIndex;
	Entry.Owner = Owner;
	Entry.bHasOwner = Owner != nullptr;
	return EnqueueRequest(MoveTemp(Entry), OutRequestId);
}

bool UAcUiInventory::SplitStack(int64 ItemIid, int32 Quantity, int64 DestinationPackIid, int32 SlotIndex,
	int64& OutRequestId, UObject* Owner)
{
	OutRequestId = 0;
	if (!bInWorld || bInPortal || InventoryDomain == nullptr || InventoryModel == nullptr ||
		!AcIsValidModItemId(ItemIid) || Quantity <= 0 ||
		(DestinationPackIid != 0 && !AcIsValidModItemId(DestinationPackIid)))
	{
		return false;
	}
	FQueueEntry Entry;
	Entry.Kind = EAcUiItemActionKind::SplitStack;
	Entry.ItemIid = ItemIid;
	Entry.TargetIid = DestinationPackIid;
	Entry.Quantity = Quantity;
	Entry.SlotIndex = SlotIndex;
	Entry.Owner = Owner;
	Entry.bHasOwner = Owner != nullptr;
	return EnqueueRequest(MoveTemp(Entry), OutRequestId);
}

bool UAcUiInventory::MergeStacks(int64 SourceItemIid, int64 TargetItemIid, int32 Quantity, int64& OutRequestId,
	UObject* Owner)
{
	OutRequestId = 0;
	if (!bInWorld || bInPortal || InventoryDomain == nullptr || InventoryModel == nullptr ||
		!AcIsValidModItemId(SourceItemIid) || !AcIsValidModItemId(TargetItemIid) ||
		SourceItemIid == TargetItemIid || Quantity < 0)
	{
		return false;
	}
	FQueueEntry Entry;
	Entry.Kind = EAcUiItemActionKind::MergeStacks;
	Entry.ItemIid = SourceItemIid;
	Entry.TargetIid = TargetItemIid;
	Entry.Quantity = Quantity;
	Entry.Owner = Owner;
	Entry.bHasOwner = Owner != nullptr;
	return EnqueueRequest(MoveTemp(Entry), OutRequestId);
}

bool UAcUiInventory::UseItem(int64 ItemIid, int64& OutRequestId, UObject* Owner)
{
	OutRequestId = 0;
	if (!bInWorld || bInPortal || InventoryDomain == nullptr || InventoryModel == nullptr ||
		!AcIsValidModItemId(ItemIid))
	{
		return false;
	}
	FQueueEntry Entry;
	Entry.Kind = EAcUiItemActionKind::UseItem;
	Entry.ItemIid = ItemIid;
	Entry.Owner = Owner;
	Entry.bHasOwner = Owner != nullptr;
	return EnqueueRequest(MoveTemp(Entry), OutRequestId);
}

bool UAcUiInventory::UseItemOnTarget(int64 SourceItemIid, int64 TargetIid, int64& OutRequestId, UObject* Owner)
{
	OutRequestId = 0;
	if (!bInWorld || bInPortal || InventoryDomain == nullptr || InventoryModel == nullptr ||
		!AcIsValidModItemId(SourceItemIid) || !AcIsValidModItemId(TargetIid) || SourceItemIid == TargetIid)
	{
		return false;
	}
	FQueueEntry Entry;
	Entry.Kind = EAcUiItemActionKind::UseItemOnTarget;
	Entry.ItemIid = SourceItemIid;
	Entry.TargetIid = TargetIid;
	Entry.Owner = Owner;
	Entry.bHasOwner = Owner != nullptr;
	return EnqueueRequest(MoveTemp(Entry), OutRequestId);
}

bool UAcUiInventory::DropItem(int64 ItemIid, int32 Quantity, int64& OutRequestId, UObject* Owner)
{
	OutRequestId = 0;
	if (!bInWorld || bInPortal || InventoryDomain == nullptr || InventoryModel == nullptr ||
		!AcIsValidModItemId(ItemIid) || Quantity < 0)
	{
		return false;
	}
	FAcUiInventoryItem CurrentItem;
	if (InventoryModel->FindItem(ItemIid, CurrentItem) && CurrentItem.bProtected && !CanActOnProtectedItems())
	{
		return false;
	}
	FQueueEntry Entry;
	Entry.Kind = EAcUiItemActionKind::DropItem;
	Entry.ItemIid = ItemIid;
	Entry.Quantity = Quantity;
	Entry.Owner = Owner;
	Entry.bHasOwner = Owner != nullptr;
	return EnqueueRequest(MoveTemp(Entry), OutRequestId);
}

bool UAcUiInventory::GiveItem(int64 ItemIid, int64 RecipientIid, int32 Quantity, int64& OutRequestId, UObject* Owner)
{
	OutRequestId = 0;
	if (!bInWorld || bInPortal || InventoryDomain == nullptr || InventoryModel == nullptr ||
		!AcIsValidModItemId(ItemIid) || !AcIsValidModItemId(RecipientIid) ||
		ItemIid == RecipientIid || Quantity < 0)
	{
		return false;
	}
	FAcUiInventoryItem CurrentItem;
	if (InventoryModel->FindItem(ItemIid, CurrentItem) && CurrentItem.bProtected && !CanActOnProtectedItems())
	{
		return false;
	}
	FQueueEntry Entry;
	Entry.Kind = EAcUiItemActionKind::GiveItem;
	Entry.ItemIid = ItemIid;
	Entry.TargetIid = RecipientIid;
	Entry.Quantity = Quantity;
	Entry.Owner = Owner;
	Entry.bHasOwner = Owner != nullptr;
	return EnqueueRequest(MoveTemp(Entry), OutRequestId);
}

bool UAcUiInventory::DispatchMoveItem(const FQueueEntry& Entry, double Now)
{
	if (!InventoryDomain || !InventoryModel)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("Inventory is unavailable."));
		return false;
	}
	FAcUiInventoryItem Item;
	if (!InventoryModel->FindItem(Entry.ItemIid, Item))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("That item is no longer in your inventory."));
		return false;
	}
	if (Item.bWielded)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Unequip that item before moving it."));
		return false;
	}
	if (InventoryModel->IsOfferedInTrade(Item.Iid))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("That item is currently offered in trade."));
		return false;
	}

	const int64 PlayerIid = static_cast<int64>(InventoryModel->GetPlayerIid());
	const int64 DestPackIid = Entry.TargetIid == 0 ? PlayerIid : Entry.TargetIid;
	const bool bIsMainPack = DestPackIid == PlayerIid;
	FAcUiInventoryItem DestPack;
	const bool bIsOwnedSidePack = !bIsMainPack && InventoryModel->FindItem(DestPackIid, DestPack) &&
		DestPack.bContainerSlot && DestPack.ParentIid == PlayerIid && !DestPack.bWielded;
	if (!bIsMainPack && !bIsOwnedSidePack)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Choose an accessible pack."));
		return false;
	}
	if (Item.bContainerSlot && !bIsMainPack)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Packs can only go into your main pack."));
		return false;
	}
	if (Item.bContainerSlot && Item.Iid == DestPackIid)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Cannot move a pack into itself."));
		return false;
	}

	const int32 Capacity = bIsMainPack
		? (Item.bContainerSlot ? InventoryModel->GetContainerCapacity() : InventoryModel->GetItemCapacity())
		: DestPack.ItemCapacity;
	int32 Ordinal = Entry.SlotIndex;
	if (Ordinal < 0)
	{
		Ordinal = InventoryModel->GetFirstFreeOrdinal(DestPackIid, Item.bContainerSlot);
		if (Ordinal < 0)
		{
			BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("That pack is full."));
			return false;
		}
	}
	else
	{
		if (Capacity > 0 && Ordinal >= Capacity)
		{
			BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
				TEXT("That slot index is out of range for that pack."));
			return false;
		}
		if (Item.ParentIid != DestPackIid &&
			InventoryModel->GetFirstFreeOrdinal(DestPackIid, Item.bContainerSlot) < 0)
		{
			BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("That pack is full."));
			return false;
		}
	}

	if (!InventoryDomain->MoveItemExact(Item.Iid, DestPackIid, Ordinal))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Could not move that item right now."));
		return false;
	}
	BeginInFlightOperation(Entry, Now, InventoryModel->GetPendingRequestId());
	return true;
}

bool UAcUiInventory::DispatchSplitStack(const FQueueEntry& Entry, double Now)
{
	if (!InventoryDomain || !InventoryModel)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("Inventory is unavailable."));
		return false;
	}
	FAcUiInventoryItem Item;
	if (!InventoryModel->FindItem(Entry.ItemIid, Item))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("That item is no longer in your inventory."));
		return false;
	}
	if (Item.bWielded)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Unequip that item before splitting it."));
		return false;
	}
	if (Item.bContainerSlot)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Packs cannot be split."));
		return false;
	}
	if (InventoryModel->IsOfferedInTrade(Item.Iid))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("That item is currently offered in trade."));
		return false;
	}
	if (Item.StackSize <= 1 || Entry.Quantity <= 0 || Entry.Quantity >= Item.StackSize)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
			TEXT("Split quantity must be between 1 and one less than the stack size."));
		return false;
	}

	const int64 PlayerIid = static_cast<int64>(InventoryModel->GetPlayerIid());
	const int64 DestPackIid = Entry.TargetIid == 0 ? Item.ParentIid : Entry.TargetIid;
	const bool bIsMainPack = DestPackIid == PlayerIid;
	FAcUiInventoryItem DestPack;
	const bool bIsOwnedSidePack = !bIsMainPack && InventoryModel->FindItem(DestPackIid, DestPack) &&
		DestPack.bContainerSlot && DestPack.ParentIid == PlayerIid && !DestPack.bWielded;
	if (!bIsMainPack && !bIsOwnedSidePack)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Choose an accessible pack."));
		return false;
	}
	const int32 FirstFree = InventoryModel->GetFirstFreeOrdinal(DestPackIid, /*bContainerSlot=*/false);
	if (FirstFree < 0)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("That pack is full."));
		return false;
	}
	const int32 Capacity = bIsMainPack ? InventoryModel->GetItemCapacity() : DestPack.ItemCapacity;
	int32 Ordinal = Entry.SlotIndex < 0 ? FirstFree : Entry.SlotIndex;
	if (Capacity > 0 && Ordinal >= Capacity)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
			TEXT("That slot index is out of range for that pack."));
		return false;
	}

	if (!InventoryDomain->SplitItem(Item.Iid, DestPackIid, Ordinal, Entry.Quantity))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Could not split that stack right now."));
		return false;
	}
	BeginInFlightOperation(Entry, Now, InventoryModel->GetPendingRequestId());
	return true;
}

bool UAcUiInventory::DispatchMergeStacks(const FQueueEntry& Entry, double Now)
{
	if (!InventoryDomain || !InventoryModel)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("Inventory is unavailable."));
		return false;
	}
	FAcUiInventoryItem Source;
	if (!InventoryModel->FindItem(Entry.ItemIid, Source))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("That item is no longer in your inventory."));
		return false;
	}
	FAcUiInventoryItem Target;
	if (!InventoryModel->FindItem(Entry.TargetIid, Target))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0,
			TEXT("The destination stack is no longer in your inventory."));
		return false;
	}
	if (Source.bWielded || Target.bWielded || Source.bContainerSlot || Target.bContainerSlot)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
			TEXT("Only unequipped stackable items can be merged."));
		return false;
	}
	if (InventoryModel->IsOfferedInTrade(Source.Iid) || InventoryModel->IsOfferedInTrade(Target.Iid))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
			TEXT("Items offered in trade cannot be merged."));
		return false;
	}
	if (Source.Wcid == 0 || Source.Wcid != Target.Wcid || Source.MaxStackSize <= 1 || Target.MaxStackSize <= 1)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Those items cannot be stacked together."));
		return false;
	}
	const int32 Room = FMath::Max(0, Target.MaxStackSize - Target.StackSize);
	if (Room <= 0)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("The destination stack is already full."));
		return false;
	}
	const int32 LiveSource = FMath::Max(1, Source.StackSize);
	const int32 EffectiveQty = Entry.Quantity == 0 ? FMath::Min(LiveSource, Room) : Entry.Quantity;
	if (EffectiveQty <= 0 || EffectiveQty > LiveSource || EffectiveQty > Room)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
			TEXT("That merge quantity does not fit in the destination stack."));
		return false;
	}

	if (!InventoryDomain->MergeItem(Source.Iid, Target.Iid, EffectiveQty))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Could not merge those stacks right now."));
		return false;
	}
	BeginInFlightOperation(Entry, Now, InventoryModel->GetPendingRequestId());
	return true;
}

bool UAcUiInventory::DispatchUseItem(const FQueueEntry& Entry, double Now)
{
	if (!InventoryDomain || !InventoryModel)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("Inventory is unavailable."));
		return false;
	}
	FAcUiInventoryItem Item;
	if (!InventoryModel->FindItem(Entry.ItemIid, Item))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("That item is no longer in your inventory."));
		return false;
	}
	if (AcTargetedUse::NeedsTarget(Item))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
			TEXT("That item requires a target; call UseItemOnTarget instead."));
		return false;
	}
	if (!InventoryDomain->UseItemWithoutTargetMode(Item.Iid))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Could not use that item right now."));
		return false;
	}
	BeginInFlightOperation(Entry, Now, InventoryModel->GetPendingRequestId());
	return true;
}

bool UAcUiInventory::DispatchUseItemOnTarget(const FQueueEntry& Entry, double Now)
{
	if (!InventoryDomain || !InventoryModel)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("Inventory is unavailable."));
		return false;
	}
	FAcUiInventoryItem Source;
	if (!InventoryModel->FindItem(Entry.ItemIid, Source))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("That item is no longer in your inventory."));
		return false;
	}
	if (!InventoryDomain->UseSourceOnTarget(Source.Iid, Entry.TargetIid))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
			TEXT("Could not use that item on that target right now."));
		return false;
	}
	BeginInFlightOperation(Entry, Now, InventoryModel->GetPendingRequestId());
	return true;
}

bool UAcUiInventory::DispatchDropItem(const FQueueEntry& Entry, double Now)
{
	if (!InventoryDomain || !InventoryModel)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("Inventory is unavailable."));
		return false;
	}
	FAcUiInventoryItem Item;
	if (!InventoryModel->FindItem(Entry.ItemIid, Item))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("That item is no longer in your inventory."));
		return false;
	}
	if (InventoryModel->IsOfferedInTrade(Item.Iid))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("That item is currently offered in trade."));
		return false;
	}
	const bool bAllowProtected = CanActOnProtectedItems();
	if (Item.bProtected && !bAllowProtected)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, AcProtectedModRefusalReason());
		return false;
	}
	const int32 LiveStack = FMath::Max(1, Item.StackSize);
	const int32 EffectiveQty = Entry.Quantity == 0 ? LiveStack : Entry.Quantity;
	if (EffectiveQty <= 0 || EffectiveQty > LiveStack)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
			TEXT("Drop quantity must be between 1 and the stack size."));
		return false;
	}

	FAcUiInventoryTransferRequest Request = InventoryModel->MakeTransferRequest(
		EAcInventoryTransferAction::Drop, Item.Iid, 0, EffectiveQty);
	const FAcUiInventoryTransferDecision Decision =
		AcEvaluateModTransfer(*InventoryDomain, Request, bAllowProtected);
	if (!Decision.bAllowed)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
			Decision.Message.IsEmpty() ? TEXT("Could not drop that item.") : Decision.Message);
		return false;
	}
	if (!InventoryDomain->SubmitTransferRequest(Request))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Could not drop that item right now."));
		return false;
	}
	BeginInFlightOperation(Entry, Now, InventoryModel->GetPendingRequestId());
	return true;
}

bool UAcUiInventory::DispatchGiveItem(const FQueueEntry& Entry, double Now)
{
	if (!InventoryDomain || !InventoryModel)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("Inventory is unavailable."));
		return false;
	}
	FAcUiInventoryItem Item;
	if (!InventoryModel->FindItem(Entry.ItemIid, Item))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Gone, 0, TEXT("That item is no longer in your inventory."));
		return false;
	}
	if (InventoryModel->IsOfferedInTrade(Item.Iid))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("That item is currently offered in trade."));
		return false;
	}
	const int64 PlayerIid = static_cast<int64>(InventoryModel->GetPlayerIid());
	if (Entry.TargetIid == PlayerIid)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("You cannot give an item to yourself."));
		return false;
	}
	const bool bAllowProtected = CanActOnProtectedItems();
	if (Item.bProtected && !bAllowProtected)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, AcProtectedModRefusalReason());
		return false;
	}
	if (!CanOfferItemTo(Entry.TargetIid))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("That target cannot be given items."));
		return false;
	}
	const int32 LiveStack = FMath::Max(1, Item.StackSize);
	const int32 EffectiveQty = Entry.Quantity == 0 ? LiveStack : Entry.Quantity;
	if (EffectiveQty <= 0 || EffectiveQty > LiveStack)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
			TEXT("Give quantity must be between 1 and the stack size."));
		return false;
	}

	FAcUiInventoryTransferRequest Request = InventoryModel->MakeTransferRequest(
		EAcInventoryTransferAction::Give, Item.Iid, Entry.TargetIid, EffectiveQty);
	const FAcUiInventoryTransferDecision Decision =
		AcEvaluateModTransfer(*InventoryDomain, Request, bAllowProtected);
	if (!Decision.bAllowed)
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0,
			Decision.Message.IsEmpty() ? TEXT("Could not give that item.") : Decision.Message);
		return false;
	}
	if (!InventoryDomain->SubmitTransferRequest(Request))
	{
		BroadcastActionResult(Entry, EAcUiItemActionStatus::Refused, 0, TEXT("Could not give that item right now."));
		return false;
	}
	BeginInFlightOperation(Entry, Now, InventoryModel->GetPendingRequestId());
	return true;
}
