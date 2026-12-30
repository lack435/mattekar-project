#include "AcRetailToolbarDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryDomain.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryHelpers.h"
#include "AcItemShortcutDomain.h"
#include "AcItemShortcutDragOperation.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailWindowSurface.h"
#include "AcToolbarRetailLayout.h"
#include "AcUiInventoryModel.h"
#include "Blueprint/DragDropOperation.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "MattekarCursorSubsystem.h"

// Drags onto, off and between the shortcuts and onto the Inventory button (re/wire/ui-toolbar.md, "Shortcuts").

int32 UAcRetailToolbarDomain::FindShortcutSlot(uint32 ListId)
{
	for (int32 SlotIndex = 0; SlotIndex < UE_ARRAY_COUNT(AcToolbarRetail::ShortcutLists); ++SlotIndex)
	{
		if (AcToolbarRetail::ShortcutLists[SlotIndex] == ListId)
		{
			return SlotIndex;
		}
	}
	return INDEX_NONE;
}

int32 UAcRetailToolbarDomain::FindDropSlot(const FIntPoint& Pixel) const
{
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	return Window && Window->FindItemSlotAt(Pixel, ListId, Index) ? FindShortcutSlot(ListId) : INDEX_NONE;
}

bool UAcRetailToolbarDomain::IsOverInventoryButton(const FIntPoint& Pixel) const
{
	FIntRect Rect;
	return Window && Window->FindElementRect(AcToolbarRetail::InventoryButton, Rect) && Rect.Contains(Pixel);
}

UDragDropOperation* UAcRetailToolbarDomain::BeginShortcutDrag(uint32 ListId)
{
	// RecvNotice_ItemListBeginDrag: a shortcut's item drags off its slot; a press that picked a target drags nothing.
	const int32 SlotIndex = FindShortcutSlot(ListId);
	UAcItemShortcutDomain* Shortcuts = Subsystem ? Subsystem->GetDomain<UAcItemShortcutDomain>() : nullptr;
	FAcUiInventoryItem Item;
	if ((TargetPickList != 0 && TargetPickList == ListId) || SlotIndex == INDEX_NONE || !Shortcuts ||
		!Shortcuts->GetState().Slots.IsValidIndex(SlotIndex))
	{
		return nullptr;
	}
	const FAcItemShortcutSlotState& Shortcut = Shortcuts->GetState().Slots[SlotIndex];
	if (Shortcut.Kind != AC_ITEM_SHORTCUT_ITEM || Shortcut.ObjectIid == 0u || !Shortcuts->FindItem(Shortcut.ObjectIid, Item))
	{
		return nullptr;
	}
	UAcItemShortcutDragOperation* Operation = NewObject<UAcItemShortcutDragOperation>(this);
	Operation->SourceSlotIndex = SlotIndex;
	Operation->ObjectIid = Shortcut.ObjectIid;
	UWorld* World = Subsystem->GetWorld();
	if (UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr)
	{
		if (UMattekarCursorSubsystem* Cursor = GameInstance->GetSubsystem<UMattekarCursorSubsystem>())
		{
			Operation->BeginCursorLease(*Cursor, TEXT("retail_shortcut_drag"));
		}
	}
	// Retail's drag picture: the item's own icon at the slot's size, up-left of the pointer.
	UAcInventoryDomain* Inventory = Shortcuts->GetInventoryDomain();
	AcInventoryHelpers::AttachDragPicture(*Operation, AcInventoryHelpers::MakeDragPicture(*Operation,
		MakeArrayView(&Item, 1), 1, [Inventory](int64 Did, bool bRequired)
		{
			return Inventory && Did > 0 && Did <= 0xFFFFFFFFll
				? Inventory->ResolveItemIcon(static_cast<uint32>(Did), bRequired) : nullptr;
		}, 32));
	return Operation;
}

void UAcRetailToolbarDomain::HandleDragCancelled(UDragDropOperation& Operation, bool bReleased)
{
	// Retail takes the shortcut off as its drag starts; let go where nothing takes it, it stays off. A true
	// cancellation (Escape) keeps it, as the Mattekar item bar does.
	const UAcItemShortcutDragOperation* Drag = Cast<UAcItemShortcutDragOperation>(&Operation);
	UAcItemShortcutDomain* Shortcuts = Subsystem ? Subsystem->GetDomain<UAcItemShortcutDomain>() : nullptr;
	ClearDragMarks();
	if (bReleased && Drag && !Drag->bDropHandled && Shortcuts && Shortcuts->GetState().Slots.IsValidIndex(Drag->SourceSlotIndex) &&
		Shortcuts->GetState().Slots[Drag->SourceSlotIndex].ObjectIid == Drag->ObjectIid)
	{
		Shortcuts->RemoveSlot(Drag->SourceSlotIndex);
	}
}

uint32 UAcRetailToolbarDomain::FindDraggedOwnedItem(const UDragDropOperation& Operation) const
{
	const UAcInventoryDragOperation* Owned = Cast<UAcInventoryDragOperation>(&Operation);
	const UAcItemShortcutDomain* Shortcuts = Subsystem ? Subsystem->GetDomain<UAcItemShortcutDomain>() : nullptr;
	FAcUiInventoryItem Item;
	if (!Owned || !Shortcuts || Owned->PrimaryIid <= 0 || Owned->PrimaryIid > MAX_uint32 || Owned->SourceIids.Num() != 1 ||
		Owned->SourceIids[0] != Owned->PrimaryIid || !Shortcuts->FindItem(static_cast<uint32>(Owned->PrimaryIid), Item))
	{
		return 0u;
	}
	return static_cast<uint32>(Owned->PrimaryIid);
}

// The open container's item a drag carries (picked up into the player on the Inventory button), or 0.
static uint32 FindDraggedContainerItem(const UDragDropOperation& Operation)
{
	const UAcExternalInventoryDragOperation* External = Cast<UAcExternalInventoryDragOperation>(&Operation);
	return External && External->SourceIid > 0 && External->SourceIid <= MAX_uint32 ? static_cast<uint32>(External->SourceIid) : 0u;
}

void UAcRetailToolbarDomain::ClearDragMarks()
{
	if (Window && MarkedSlotList != 0u)
	{
		Window->SetItemSlotDragState(MarkedSlotList, 0, AcToolbarRetail::DragNormalState);
	}
	if (Window && bBackpackMarked)
	{
		Window->SetState(AcToolbarRetail::BackpackDragMark, AcToolbarRetail::DragNormalState);
	}
	MarkedSlotList = 0u;
	bBackpackMarked = false;
	if (Surface)
	{
		Surface->Present();
	}
}

bool UAcRetailToolbarDomain::HandleDragOver(UDragDropOperation& Operation, const FIntPoint& Pixel)
{
	// OnItemListDragOver: a real item or a shortcut alias marks the slot under it Accept.
	// HandleInventoryButtonDragOver: a real item marks the backpack DropIn.
	// A shortcut takes the player's own item; the Inventory button also an open container's (picked up).
	const bool bShortcut = Cast<UAcItemShortcutDragOperation>(&Operation) != nullptr;
	const bool bOwned = FindDraggedOwnedItem(Operation) != 0u;
	const UAcItemShortcutDomain* Shortcuts = Subsystem ? Subsystem->GetDomain<UAcItemShortcutDomain>() : nullptr;
	const uint32 ShortcutObject = AcInventoryHelpers::ShortcutDropObject(&Operation);
	FAcUiInventoryItem Item;
	const bool bCanAssign = bOwned || (ShortcutObject != 0u && Shortcuts && Shortcuts->FindItem(ShortcutObject, Item));
	int32 SlotIndex = bCanAssign || bShortcut ? FindDropSlot(Pixel) : INDEX_NONE;
	// A shortcut moves only while an edit can go at once (none under way, the mailbox clear), and never onto a spell
	// shortcut (MoveOrSwapSlot).
	if (bShortcut && SlotIndex != INDEX_NONE && (!Shortcuts || !Shortcuts->IsReadyForEdit() ||
		!Shortcuts->GetState().Slots.IsValidIndex(SlotIndex) ||
		Shortcuts->GetState().Slots[SlotIndex].Kind == AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL))
	{
		SlotIndex = INDEX_NONE;
	}
	const uint32 ListId = SlotIndex != INDEX_NONE ? AcToolbarRetail::ShortcutLists[SlotIndex] : 0u;
	const bool bBackpack = (bOwned || FindDraggedContainerItem(Operation) != 0u) && SlotIndex == INDEX_NONE &&
		IsOverInventoryButton(Pixel);
	if (ListId != MarkedSlotList || bBackpack != bBackpackMarked)
	{
		ClearDragMarks();
		if (ListId != 0u)
		{
			Window->SetItemSlotDragState(ListId, 0, AcToolbarRetail::DragAcceptState);
		}
		if (bBackpack)
		{
			Window->SetState(AcToolbarRetail::BackpackDragMark, AcToolbarRetail::DragDropInState);
		}
		MarkedSlotList = ListId;
		bBackpackMarked = bBackpack;
		Surface->Present();
	}
	return ListId != 0u || bBackpack;
}

bool UAcRetailToolbarDomain::HandleDrop(UDragDropOperation& Operation, const FIntPoint& Pixel)
{
	// HandleDropRelease (the Inventory button's mark back to normal first).
	ClearDragMarks();
	const int32 SlotIndex = FindDropSlot(Pixel);
	UAcItemShortcutDomain* Shortcuts = Subsystem ? Subsystem->GetDomain<UAcItemShortcutDomain>() : nullptr;
	if (UAcItemShortcutDragOperation* Drag = Cast<UAcItemShortcutDragOperation>(&Operation))
	{
		// A shortcut alias replaces the slot, and a displaced other item goes to the slot the drag left.
		if (SlotIndex == INDEX_NONE || !Shortcuts)
		{
			return false;
		}
		// Dropped on a slot, the shortcut stays put even when the move is refused (its drag is not let go over nothing).
		Drag->bDropHandled = true;
		return Shortcuts->MoveOrSwapSlot(Drag->SourceSlotIndex, SlotIndex);
	}
	if (SlotIndex != INDEX_NONE)
	{
		const uint32 ShortcutObject = AcInventoryHelpers::ShortcutDropObject(&Operation);
		return ShortcutObject != 0u && DropItemOnSlot(SlotIndex, ShortcutObject);
	}
	const uint32 OwnedIid = FindDraggedOwnedItem(Operation);
	const uint32 Iid = OwnedIid != 0u ? OwnedIid : FindDraggedContainerItem(Operation);
	if (Iid == 0u || !IsOverInventoryButton(Pixel))
	{
		return false;
	}
	UAcInventoryDomain* Inventory = Subsystem->GetInventoryDomain();
	return Inventory && PlaceInBackpack(*Inventory, Iid);
}

bool UAcRetailToolbarDomain::PlaceInBackpack(UAcInventoryDomain& Inventory, uint32 Iid)
{
	// The Inventory button: a carried item goes to the main pack (PlaceInBackpack), another is picked up into the
	// player (AttemptToPlaceInContainer). Either applies the selected stack's split (the split box's).
	const UAcUiInventoryModel* Model = Inventory.GetModel();
	if (!Model)
	{
		return false;
	}
	const int64 PlayerIid = static_cast<int64>(Model->GetPlayerIid());
	FAcUiInventoryItem Item;
	if (Model->FindItem(Iid, Item))
	{
		// A split stack in a pack splits that many off to the main pack's end (STOW's own target); a worn stack and a
		// pack go whole, as the Inventory's drags have them.
		const int32 StackSize = FMath::Max(1, Item.StackSize);
		const int32 Quantity = Inventory.GetDragQuantity(Iid, StackSize);
		if (Quantity < StackSize && !Item.bWielded && !Item.bContainerSlot)
		{
			// #10294: from another pack they join the main pack's first stack of their kind with room for them, as stock's
			// button does. Split off within the main pack they stay a stack of their own; a protected stack joins none.
			if (Item.ParentIid != PlayerIid && !Item.bProtected)
			{
				if (const int64 TargetIid = Model->FindStackToJoin(Iid, PlayerIid, Quantity))
				{
					return Inventory.MergeItem(Iid, TargetIid, Quantity);
				}
			}
			return Inventory.SplitItem(Iid, PlayerIid, Model->GetItemSlotCount(PlayerIid), Quantity);
		}
		return Inventory.StowItem(Iid);
	}
	if (Model->FindExternalItem(Iid, Item))
	{
		const int32 StackSize = FMath::Max(1, Item.StackSize);
		const int32 Quantity = Inventory.GetDragQuantity(Iid, StackSize);
		if (Quantity < StackSize)
		{
			return Inventory.TakePartOfStack(Iid, Quantity, StackSize);
		}
	}
	return Inventory.TakeItemExact(Iid, PlayerIid, 0);
}

bool UAcRetailToolbarDomain::DropItemOnSlot(int32 SlotIndex, uint32 Iid)
{
	UAcItemShortcutDomain* Shortcuts = Subsystem ? Subsystem->GetDomain<UAcItemShortcutDomain>() : nullptr;
	if (!Shortcuts || !Shortcuts->GetState().Slots.IsValidIndex(SlotIndex))
	{
		return false;
	}
	const TArray<FAcItemShortcutSlotState>& Slots = Shortcuts->GetState().Slots;
	const FAcItemShortcutSlotState& Before = Slots[SlotIndex];
	const uint32 Displaced = Before.Kind == AC_ITEM_SHORTCUT_ITEM ? Before.ObjectIid : 0u;
	// CreateShortcutToItem puts the item in the slot (off any other slot it had); a displaced different item then goes
	// to the first empty slot to the right, wrapping (GetFirstEmptyShortcutToTheRightOf).
	const int32 Empty = Displaced != 0u && Displaced != Iid
		? AcToolbarRetail::FindFirstEmptyToTheRight(SlotIndex, Slots.Num(), [&Slots, Iid](int32 Index)
		{
			return Slots[Index].Kind == AC_ITEM_SHORTCUT_EMPTY ||
				(Slots[Index].Kind == AC_ITEM_SHORTCUT_ITEM && Slots[Index].ObjectIid == Iid);
		})
		: INDEX_NONE;
	// The displaced item's edit waits behind the first, and the shortcut domain holds one edit behind a running one:
	// unless the first can go at once the pair cannot both go, so the drop is refused.
	if (Empty != INDEX_NONE && !Shortcuts->IsReadyForEdit())
	{
		return false;
	}
	if (!Shortcuts->AssignItem(SlotIndex, Iid))
	{
		return false;
	}
	if (Empty != INDEX_NONE)
	{
		Shortcuts->AssignItem(Empty, Displaced);
	}
	return true;
}
