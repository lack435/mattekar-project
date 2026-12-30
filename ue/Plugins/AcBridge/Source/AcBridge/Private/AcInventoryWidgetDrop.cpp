// ADR 0046 P3: rearranging the Inventory by drag. One item dropped on another combines with it
// when it is a stack of the same kind with room (in any view: retail's item list merges before it
// places). Otherwise, in Pack order, it goes before the item (the pointer on its leading half) or
// after it (the trailing half) by a real move; in My order it takes that place in the player's own
// order; a sorted view only combines. Dropped between the slots it goes where the pointer is: into
// a gap between two items, after a row's last item from the room at the row's end, and at the end
// of the pack only from below the last row. The slot the drop would land beside shows it while the
// drag is over the grid. Several items dropped on the grid move into the pack, as before.
//
// P3-20a: a worn item dropped on the Inventory leaves the paper doll for a pack by an exact move
// (the server unequips it there): on an item, into that item's pack (at the pointer's place in Pack
// order, at the pack's end in a view whose order is not the pack's); between the slots, at the
// pointer's place in the open pack; on a pack's button or the window's ground, at that pack's end.
// On the paper doll's band it stays worn (P3-20c).
//
// P3-20b: the grid's empty slots take a drop at the pack's end: an owned item moves to the end of
// its pack (Pack order) or of My order, and an item coming in (a loot item, a worn one) goes to the
// end of the open pack, or with every pack shown as one to the first pack with room (an owned item
// there only changes the player's own order). A pack is refused on the grid (retail: "Cannot place
// container in item list"), a container's or one dragged from the pack column (#3484). A pack's slot
// takes items into that pack, and an empty pack slot takes a container's pack; a side pack dragged in
// the column takes another pack's place, or goes after the last from an empty pack slot (#3487). Each
// slot shows its verdict while a drag is over it.
//
// #5403: a stack the retail toolbar's split box has split carries the split: it is what merges into
// another stack, and a drop that would move the stack splits that many off into the place instead.

#include "AcInventoryWidget.h"
#include "AcBridgeLog.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryDomain.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryPackDragOperation.h"
#include "AcInventoryWidgetParts.h"
#include "AcWorldObjectDragOperation.h"
#include "Components/ScrollBox.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"
#include "Layout/FlowDirection.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace InvParts = AcInventoryWidgetParts;

TArray<int64> UAcInventoryWidget::PackOrder(int64 PackIid) const
{
	TArray<int64> Order;
	if (BoundModel != nullptr)
	{
		// GetChildren is in ordinal order.
		for (const FAcUiInventoryItem& Item : BoundModel->GetChildren(PackIid))
		{
			if (!Item.bWielded && !Item.bContainerSlot)
			{
				Order.Add(Item.Iid);
			}
		}
	}
	return Order;
}

void UAcInventoryWidget::PlanReorder(FItemDrop& Drop, int64 PackIid, TFunctionRef<int32(const TArray<int64>&)> PlaceIn,
	EAcInventoryItemDrop Kind, bool bSplitWornStack) const
{
	const bool bPackOrder = CurrentView == EAcInventoryView::PhysicalBags && CurrentSort == EAcInventorySort::Physical;
	FAcUiInventoryItem Source;
	const bool bFound = BoundModel != nullptr && BoundModel->FindItem(Drop.SourceIid, Source);
	// A worn item leaves the doll for the pack in any view: at the pointer's place in Pack order,
	// else at the pack's end. Part of a stack (#5403) goes the same way, a new stack in the pack.
	const bool bWorn = bFound && Source.bWielded;
	const int32 Split = bFound ? DragSplit(Source, bSplitWornStack) : 0;
	const bool bIncoming = bWorn || Split > 0;
	const bool bManual = !bIncoming && CurrentView == EAcInventoryView::OneBag && CurrentSort == EAcInventorySort::Manual;
	if (BoundModel == nullptr || (!bManual && !bPackOrder && !bIncoming))
	{
		// A sorted view only combines: its order is not the pack's.
		return;
	}
	TArray<int64> Order;
	int32 Capacity = 0;
	if (bManual)
	{
		// The player's own order is the whole one-bag view's, whatever a search or filter hides.
		for (const FAcUiInventoryItem& Item : BoundModel->GetViewItems(EAcInventoryView::OneBag, 0,
			EAcInventorySort::Manual, EAcInventoryFilter::All, FString()))
		{
			Order.Add(Item.Iid);
		}
	}
	else
	{
		Order = PackOrder(PackIid);
		FAcUiInventoryItem Pack;
		Capacity = PackIid == static_cast<int64>(BoundModel->GetPlayerIid()) ? BoundModel->GetItemCapacity()
			: BoundModel->FindItem(PackIid, Pack) ? Pack.ItemCapacity : 0;
	}
	const int32 Place = bIncoming && !bPackOrder ? Order.Num() : PlaceIn(Order);
	// A pack that holds no items (a focus) has no room for one coming in (a worn item, or part of a stack).
	const bool bHoldsItems = !bIncoming || Capacity > 0;
	// A split leaves its stack where it is: the new stack goes in at the place, as an item from elsewhere does.
	const InvParts::FPackDrop Plan = Place < 0 || !bHoldsItems ? InvParts::FPackDrop()
		: InvParts::PlanPackDropAt(Order, Split > 0 ? 0 : Drop.SourceIid, Place, Capacity);
	if (!Plan.bMove)
	{
		Drop.bNoRoom = bIncoming && (Plan.bFull || !bHoldsItems);
		return;
	}
	Drop.Quantity = Split;
	if (bManual)
	{
		// Client-local: nothing to wait for.
		Order.Remove(Drop.SourceIid);
		Order.Insert(Drop.SourceIid, Plan.Index);
		Drop.Kind = Kind;
		Drop.ManualOrder = MoveTemp(Order);
		return;
	}
	// While a request runs (or the inventory is still arriving) it waits, and a drop says so.
	const bool bCanAsk = BoundModel->IsComplete() && !BoundModel->IsOperationPending();
	EAcInventoryItemDrop& Planned = bCanAsk ? Drop.Kind : Drop.Waiting;
	Planned = bPackOrder ? Kind : EAcInventoryItemDrop::Into;
	Drop.PackIid = PackIid;
	Drop.Index = Plan.Index;
}

UAcInventoryWidget::FItemDrop UAcInventoryWidget::PlanItemDrop(const UDragDropOperation* Operation, int64 TargetIid,
	bool bTrailingHalf) const
{
	FItemDrop Drop;
	FAcUiInventoryItem Target;
	if (const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(Operation))
	{
		// A pack among the items (the main pack too): the item under it shows the refusal its drop gives (#3484).
		if (BoundModel != nullptr && BoundModel->FindItem(TargetIid, Target))
		{
			Drop.bOneItem = true;
			Drop.SourceIid = PackDrag->PackIid;
			Drop.TargetIid = Target.Iid;
			Drop.MarkIid = Target.Iid;
			Drop.Kind = EAcInventoryItemDrop::Reject;
		}
		return Drop;
	}
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	FAcUiInventoryItem Source;
	if (Drag == nullptr || Drag->SourceIids.Num() != 1 || BoundModel == nullptr ||
		!BoundModel->FindItem(Drag->SourceIids[0], Source) || !BoundModel->FindItem(TargetIid, Target))
	{
		return Drop;
	}
	Drop.bOneItem = true;
	Drop.SourceIid = Source.Iid;
	Drop.TargetIid = Target.Iid;
	Drop.MarkIid = Target.Iid;
	if (Source.Iid == Target.Iid || Source.bContainerSlot || Target.bWielded || Target.bContainerSlot)
	{
		return Drop;
	}
	// Retail merges first (ItemHolder_AttemptMerge): both stackable, the same kind, room in the target;
	// as much of what the drag carries (#5403: the split) as fits joins it.
	const int32 Room = Target.MaxStackSize - FMath::Max(1, Target.StackSize);
	if (Source.MaxStackSize > 1 && Target.MaxStackSize > 1 && Source.Wcid == Target.Wcid && Room > 0)
	{
		const bool bCanAsk = BoundModel->IsComplete() && !BoundModel->IsOperationPending();
		EAcInventoryItemDrop& Planned = bCanAsk ? Drop.Kind : Drop.Waiting;
		Planned = EAcInventoryItemDrop::Merge;
		Drop.Quantity = FMath::Min(DragQuantity(Source), Room);
		return Drop;
	}
	PlanReorder(Drop, Target.ParentIid, [&Target, bTrailingHalf](const TArray<int64>& Order)
	{
		const int32 Index = Order.IndexOfByKey(Target.Iid);
		return Index == INDEX_NONE ? -1 : Index + (bTrailingHalf ? 1 : 0);
	}, bTrailingHalf ? EAcInventoryItemDrop::InsertAfter : EAcInventoryItemDrop::InsertBefore);
	return Drop;
}

UAcInventoryWidget::FItemDrop UAcInventoryWidget::PlanPlaceDrop(const UDragDropOperation* Operation,
	const TArray<int64>& Shown, const TArray<int32>& Slots, int32 Columns, int32 Place, int32 Row) const
{
	FItemDrop Drop;
	// A pack among the items (the main pack too) is refused wherever it is put (#3484).
	const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(Operation);
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	FAcUiInventoryItem Source;
	if (PackDrag == nullptr && (Drag == nullptr || Drag->SourceIids.Num() != 1 || BoundModel == nullptr ||
		!BoundModel->FindItem(Drag->SourceIids[0], Source)))
	{
		return Drop;
	}
	const int32 Count = Shown.Num();
	if (Source.bWielded && Count == 0)
	{
		// An empty pack: the window's ground takes a worn item there.
		return Drop;
	}
	Drop.bOneItem = true;
	Drop.SourceIid = PackDrag != nullptr ? PackDrag->PackIid : Source.Iid;
	if (Count == 0 || Slots.Num() != Count)
	{
		return Drop;
	}
	Place = FMath::Clamp(Place, 0, Count);
	// The bar goes on the pointer's row: after the item before the place when that item is on it (a
	// gap, a row's end) or when nothing follows (below the last row), else before the item after it.
	const auto RowOf = [&Slots, Columns, this](int32 Index) { return bListStyle ? Slots[Index] : Slots[Index] / FMath::Max(1, Columns); };
	const bool bAfterPrevious = Place > 0 && (Place == Count || RowOf(Place - 1) == Row);
	Drop.MarkIid = bAfterPrevious ? Shown[Place - 1] : Shown[Place];
	Drop.TargetIid = Drop.MarkIid;
	if (PackDrag != nullptr)
	{
		// Between the items: the item beside the place shows the refusal.
		Drop.Kind = EAcInventoryItemDrop::Reject;
		return Drop;
	}
	if (Place == Count)
	{
		// Past the last item, not between two: the open pack takes it, as its ground does.
		if (const FItemDrop Join = PlanPackJoin(Source.Iid, SelectedContainerIid, DragQuantity(Source)); Join.bOneItem)
		{
			return Join;
		}
	}
	PlanReorder(Drop, SelectedContainerIid, [&Shown, Place, Count](const TArray<int64>& Order)
	{
		// Before the item after the place, or after the last item shown (a search or filter may hide others).
		if (Place < Count)
		{
			return Order.IndexOfByKey(Shown[Place]);
		}
		const int32 Last = Order.IndexOfByKey(Shown[Count - 1]);
		return Last == INDEX_NONE ? -1 : Last + 1;
	}, bAfterPrevious ? EAcInventoryItemDrop::InsertAfter : EAcInventoryItemDrop::InsertBefore);
	return Drop;
}

UAcInventoryWidget::FItemDrop UAcInventoryWidget::PlanDropAt(const UDragDropOperation* Operation,
	const FVector2D& ScreenPosition) const
{
	if (ItemGrid == nullptr || ItemScroll == nullptr || !ItemScroll->IsVisible() ||
		!ItemScroll->GetCachedGeometry().IsUnderLocation(ScreenPosition))
	{
		return FItemDrop();
	}
	// On an empty slot: the end of the pack.
	if (FindSlotAt(EmptyCellPool, ActiveEmptyCells, ItemScroll, ScreenPosition) != nullptr)
	{
		return PlanEmptyCellDrop(Operation);
	}
	// On a slot: that item's own drop (a merge, or its leading or trailing half).
	for (const UAcInventoryItemWidget* Widget : ItemWidgets)
	{
		if (Widget != nullptr && Widget->GetCachedGeometry().IsUnderLocation(ScreenPosition))
		{
			return PlanItemDrop(Operation, Widget->GetItemIid(),
				Widget->IsTrailingPoint(Widget->GetCachedGeometry(), ScreenPosition));
		}
	}
	// Between the slots: the cells as Slate laid them out (a uniform grid, rows and columns of one pitch).
	int32 Columns = 1;
	int32 Rows = 1;
	for (const UPanelSlot* PanelSlot : ItemGrid->GetSlots())
	{
		if (const UUniformGridSlot* GridSlot = Cast<UUniformGridSlot>(PanelSlot))
		{
			Columns = FMath::Max(Columns, GridSlot->GetColumn() + 1);
			Rows = FMath::Max(Rows, GridSlot->GetRow() + 1);
		}
	}
	TArray<TPair<int32, int64>> Cells;
	// The shown items only: a pooled slot not shown now waits in the grid, collapsed (#2416).
	for (const UAcInventoryItemWidget* Widget : ItemWidgets)
	{
		if (const UUniformGridSlot* GridSlot = Widget != nullptr ? Cast<UUniformGridSlot>(Widget->Slot) : nullptr)
		{
			Cells.Emplace(GridSlot->GetRow() * Columns + GridSlot->GetColumn(), Widget->GetItemIid());
		}
	}
	Cells.Sort([](const TPair<int32, int64>& A, const TPair<int32, int64>& B) { return A.Key < B.Key; });
	TArray<int32> Slots;
	TArray<int64> Shown;
	for (const TPair<int32, int64>& Cell : Cells)
	{
		Slots.Add(Cell.Key);
		Shown.Add(Cell.Value);
	}
	const FGeometry& Grid = ItemGrid->GetCachedGeometry();
	const FVector2D Size = Grid.GetLocalSize();
	if (Size.X <= 0.0 || Size.Y <= 0.0)
	{
		return FItemDrop();
	}
	const InvParts::FGridPlace Place = InvParts::GridDropPlace(Grid.AbsoluteToLocal(ScreenPosition),
		FVector2D(Size.X / Columns, Size.Y / Rows), Columns, Slots,
		FLayoutLocalization::GetLocalizedLayoutDirection() == EFlowDirection::RightToLeft, bListStyle);
	return PlanPlaceDrop(Operation, Shown, Slots, Columns, Place.Place, Place.Row);
}

bool UAcInventoryWidget::ApplyItemDrop(const FItemDrop& Drop)
{
	// A combine or a move that must wait says so; one that would leave the item where it is does not.
	bool bSent = Drop.Waiting == EAcInventoryItemDrop::None && !Drop.bNoRoom;
	switch (Drop.Kind)
	{
	case EAcInventoryItemDrop::Merge:
		bSent = Domain && (Drop.bMergeFromGround
			? Domain->MergeGroundStack(Drop.SourceIid, Drop.TargetIid, Drop.Quantity)
			: Domain->MergeItem(Drop.SourceIid, Drop.TargetIid, Drop.Quantity));
		break;
	case EAcInventoryItemDrop::InsertBefore:
	case EAcInventoryItemDrop::InsertAfter:
	case EAcInventoryItemDrop::Into:
		bSent = !Drop.ManualOrder.IsEmpty() ? BoundModel != nullptr && BoundModel->SetManualOrder(Drop.ManualOrder)
			: Drop.Quantity > 0 ? Domain != nullptr && Domain->SplitItem(Drop.SourceIid, Drop.PackIid, Drop.Index, Drop.Quantity)
			: Domain != nullptr && Domain->MoveItemExact(Drop.SourceIid, Drop.PackIid, Drop.Index);
		break;
	default:
		// Nowhere new to go (a sorted view, or where it already is): it stays.
		break;
	}
	UE_LOG(LogAcInventory, Log,
		TEXT("Inventory drag: item target=0x%08X source=0x%08X drop=%d pack=0x%08X index=%d quantity=%d sent=%s"),
		static_cast<uint32>(Drop.TargetIid), static_cast<uint32>(Drop.SourceIid), static_cast<int32>(Drop.Kind),
		static_cast<uint32>(Drop.PackIid), Drop.Index, Drop.Quantity, bSent ? TEXT("true") : TEXT("false"));
	// A request it sent fades its item until it lands.
	RefreshSelectionPresentation();
	if (!bSent)
	{
		SetFooter(Drop.bNoRoom ? LOCTEXT("DragPackNoRoom", "That pack has no room for it.")
			: Drop.Kind == EAcInventoryItemDrop::Merge || Drop.Waiting == EAcInventoryItemDrop::Merge
			? LOCTEXT("DragMergeUnavailable", "Those stacks can't be combined right now.")
			: LOCTEXT("DragMoveUnavailable", "That item can't move right now."), EAcUiTone::Warning);
	}
	return bSent;
}

int32 UAcInventoryWidget::DragQuantity(const FAcUiInventoryItem& Item) const
{
	const int32 StackSize = FMath::Max(1, Item.StackSize);
	return Domain != nullptr ? Domain->GetDragQuantity(Item.Iid, StackSize) : StackSize;
}

int32 UAcInventoryWidget::DragSplit(const FAcUiInventoryItem& Item, bool bSplitWornStack) const
{
	if (Item.bContainerSlot || (Item.bWielded && !bSplitWornStack))
	{
		return 0;
	}
	const int32 Quantity = DragQuantity(Item);
	return Quantity < FMath::Max(1, Item.StackSize) ? Quantity : 0;
}

UAcInventoryWidget::FItemDrop UAcInventoryWidget::PlanPackJoin(int64 Iid, int64 PackIid, int32 Quantity) const
{
	FItemDrop Drop;
	FAcUiInventoryItem Source;
	if (BoundModel == nullptr || !BoundModel->FindItem(Iid, Source) || Source.bWielded || Source.bContainerSlot ||
		Source.bProtected || Source.ParentIid == PackIid)
	{
		return Drop;
	}
	const int64 TargetIid = BoundModel->FindStackToJoin(Iid, PackIid, Quantity);
	if (TargetIid == 0)
	{
		return Drop;
	}
	Drop.bOneItem = true;
	Drop.SourceIid = Iid;
	Drop.TargetIid = TargetIid;
	Drop.MarkIid = TargetIid;
	Drop.Quantity = Quantity;
	EAcInventoryItemDrop& Planned = BoundModel->IsComplete() && !BoundModel->IsOperationPending() ? Drop.Kind : Drop.Waiting;
	Planned = EAcInventoryItemDrop::Merge;
	return Drop;
}

bool UAcInventoryWidget::DropItemAtPackEnd(int64 Iid, int64 PackIid)
{
	FAcUiInventoryItem Source;
	if (BoundModel != nullptr && BoundModel->FindItem(Iid, Source))
	{
		if (const FItemDrop Join = PlanPackJoin(Iid, PackIid, DragQuantity(Source)); Join.bOneItem)
		{
			return ApplyItemDrop(Join);
		}
	}
	FItemDrop Drop;
	Drop.bOneItem = true;
	Drop.SourceIid = Iid;
	// The end of the pack, whatever the view (a pack's button, the window's ground).
	PlanReorder(Drop, PackIid, [](const TArray<int64>& Order) { return Order.Num(); }, EAcInventoryItemDrop::Into);
	if (Drop.Kind == EAcInventoryItemDrop::None && Drop.Waiting == EAcInventoryItemDrop::None && !Drop.bNoRoom)
	{
		// Nothing to plan (not one of the player's packs): it can't go there.
		Drop.Waiting = EAcInventoryItemDrop::Into;
	}
	return ApplyItemDrop(Drop);
}

bool UAcInventoryWidget::IsOneWornItem(const UDragDropOperation* Operation, int64& OutIid) const
{
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	FAcUiInventoryItem Item;
	if (Drag == nullptr || Drag->SourceIids.Num() != 1 || BoundModel == nullptr ||
		!BoundModel->FindItem(Drag->SourceIids[0], Item) || !Item.bWielded)
	{
		return false;
	}
	OutIid = Item.Iid;
	return true;
}

bool UAcInventoryWidget::DropOntoItem(UDragDropOperation* Operation, int64 TargetIid, bool bTrailingHalf)
{
	ClearItemDropPreviews();
	if (RefusePackAmongItems(Operation))
	{
		return true;
	}
	const FItemDrop Drop = PlanItemDrop(Operation, TargetIid, bTrailingHalf);
	if (!Drop.bOneItem)
	{
		// Several items go into the item's pack, as they would dropped on the pack; anything else (a
		// loot window's item) is the window ground's, which takes it into the open pack.
		const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
		FAcUiInventoryItem Target;
		if (Drag != nullptr && Drag->SourceIids.Num() > 1 && BoundModel != nullptr &&
			BoundModel->FindItem(TargetIid, Target) && !Target.bWielded)
		{
			// Every pack as one, owned items only change the player's own order: several stay put.
			return CurrentView == EAcInventoryView::OneBag || DropInventoryOperation(Operation, Target.ParentIid);
		}
		return false;
	}
	ApplyItemDrop(Drop);
	return true;
}

bool UAcInventoryWidget::DropOnGrid(UDragDropOperation* Operation, const FVector2D& ScreenPosition)
{
	if (RefusePackAmongItems(Operation))
	{
		ClearItemDropPreviews();
		return true;
	}
	const FItemDrop Drop = PlanDropAt(Operation, ScreenPosition);
	ClearItemDropPreviews();
	if (!Drop.bOneItem)
	{
		return false;
	}
	ApplyItemDrop(Drop);
	return true;
}

bool UAcInventoryWidget::DropOntoRetailItem(UDragDropOperation* Operation, int64 TargetIid)
{
	const UAcWorldObjectDragOperation* World = Cast<UAcWorldObjectDragOperation>(Operation);
	const UAcExternalInventoryDragOperation* External = Cast<UAcExternalInventoryDragOperation>(Operation);
	if (!World && !External)
	{
		return DropOntoItem(Operation, TargetIid, false);
	}
	ClearItemDropPreviews();
	if (RefusePackAmongItems(Operation))
	{
		return true;
	}
	FAcUiInventoryItem Target;
	if (!FindOwnedItem(TargetIid, Target) || Target.bWielded || Target.bContainerSlot || Target.Ordinal < 0)
	{
		return true;
	}
	// Stock uses the occupied slot's ordinal for a pickup on either half.
	if (World)
	{
		const int32 Room = Target.MaxStackSize - FMath::Max(1, Target.StackSize);
		if (Domain && World->SourceWcid > 0 && World->SourceWcid == Target.Wcid &&
			World->SourceStackSize > 0 && Room > 0)
		{
			FItemDrop Merge;
			Merge.Kind = EAcInventoryItemDrop::Merge;
			Merge.SourceIid = World->SourceIid;
			Merge.TargetIid = Target.Iid;
			Merge.Quantity = FMath::Min(Domain->GetDragQuantity(World->SourceIid, World->SourceStackSize), Room);
			Merge.bMergeFromGround = true;
			ApplyItemDrop(Merge);
			return true;
		}
		PickUpWorldObject(*World, Target.ParentIid, false, true, Target.Ordinal);
		return true;
	}
	// A refused exact take still belongs to this slot; the window's fallback can choose another pack.
	DropExternalItem(*External, Target.ParentIid, Target.Ordinal);
	return true;
}

void UAcInventoryWidget::PreviewDropAt(const UDragDropOperation* Operation, const FVector2D& ScreenPosition)
{
	// #1944, #2914: the figure's verdict is a mark centred on it (a place over it shows its own).
	if (IsOverPortrait(ScreenPosition))
	{
		if (DropPreviewIid != 0 || DropPreviewSlot != nullptr || DollHoverIndex != INDEX_NONE)
		{
			ClearItemDropPreviews();
		}
		ShowPortraitVerdict(DollFigureDropVerdict(Operation));
		return;
	}
	ShowPortraitVerdict(EAcUiItemSlotDrop::None);
	// A place on the doll shows its own verdict (the rest keep showing where the drag could go).
	const int32 DollIndex = FindDollSlotAt(ScreenPosition);
	if (DollIndex != INDEX_NONE)
	{
		const EAcUiItemSlotDrop DollVerdict = DollSlotFeedback(Operation, DollIndex);
		if (DollIndex != DollHoverIndex || DollVerdict != DollHoverFeedback)
		{
			ClearItemDropPreviews();
			DollHoverIndex = DollIndex;
			DollHoverFeedback = DollVerdict;
			PaintDollFeedback();
		}
		return;
	}
	if (DollHoverIndex != INDEX_NONE)
	{
		DollHoverIndex = INDEX_NONE;
		DollHoverFeedback = EAcUiItemSlotDrop::None;
		PaintDollFeedback();
	}
	// A pack's slot, an empty pack slot or an empty grid slot shows the verdict on itself.
	UAcUiItemSlot* VerdictSlot = FindSlotAt(PackSlots, ActivePackCount, PackScroll, ScreenPosition);
	EAcUiItemSlotDrop Verdict = VerdictSlot != nullptr
		? PackSlotFeedback(Operation, VerdictSlot->GetPayload().Id, VerdictSlot->GetPayload().Aux != 0)
		: EAcUiItemSlotDrop::None;
	if (VerdictSlot == nullptr)
	{
		VerdictSlot = FindSlotAt(EmptyPackSlots, ActiveEmptySlotCount, PackScroll, ScreenPosition);
		Verdict = VerdictSlot != nullptr ? EmptyPackSlotFeedback(Operation) : EAcUiItemSlotDrop::None;
	}
	if (VerdictSlot == nullptr)
	{
		VerdictSlot = FindSlotAt(EmptyCellPool, ActiveEmptyCells, ItemScroll, ScreenPosition);
		Verdict = VerdictSlot != nullptr ? EmptyCellFeedback(Operation) : EAcUiItemSlotDrop::None;
	}
	if (VerdictSlot != nullptr)
	{
		if (DropPreviewIid != 0)
		{
			ClearItemDropPreviews();
		}
		SetSlotDropPreview(VerdictSlot, Verdict);
		return;
	}
	SetSlotDropPreview(nullptr, EAcUiItemSlotDrop::None);
	const FItemDrop Drop = PlanDropAt(Operation, ScreenPosition);
	const int64 Iid = Drop.Kind != EAcInventoryItemDrop::None ? Drop.MarkIid : 0;
	UAcInventoryItemWidget* Marked = nullptr;
	for (UAcInventoryItemWidget* Widget : ItemWidgets)
	{
		if (Widget != nullptr && Iid != 0 && Widget->GetItemIid() == Iid)
		{
			Marked = Widget;
		}
	}
	// Called on every move of the pointer: repaint only when where it would land changes.
	if (Iid == DropPreviewIid && Drop.Kind == DropPreviewKind &&
		(Marked == nullptr || Marked->GetDropPreview() == Drop.Kind))
	{
		return;
	}
	ClearItemDropPreviews();
	if (Marked != nullptr)
	{
		Marked->SetDropPreview(Drop.Kind);
	}
	DropPreviewIid = Iid;
	DropPreviewKind = Drop.Kind;
}

bool UAcInventoryWidget::NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	// Over a slot too: its button leaves the drag to the window, which knows the whole grid. The retail
	// window has no native grid to preview on.
	if (!RetailWindow)
	{
		PreviewDropAt(InOperation, InDragDropEvent.GetScreenSpacePosition());
	}
	return Super::NativeOnDragOver(InGeometry, InDragDropEvent, InOperation);
}

void UAcInventoryWidget::NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	ClearItemDropPreviews();
	Super::NativeOnDragLeave(InDragDropEvent, InOperation);
}

void UAcInventoryWidget::ClearItemDropPreviews()
{
	for (UAcInventoryItemWidget* Widget : ItemWidgets)
	{
		if (Widget != nullptr && Widget->GetDropPreview() != EAcInventoryItemDrop::None)
		{
			Widget->SetDropPreview(EAcInventoryItemDrop::None);
		}
	}
	DropPreviewIid = 0;
	DropPreviewKind = EAcInventoryItemDrop::None;
	SetSlotDropPreview(nullptr, EAcUiItemSlotDrop::None);
	ShowPortraitVerdict(EAcUiItemSlotDrop::None);
	if (DollHoverIndex != INDEX_NONE)
	{
		// The doll keeps its Legal places while the drag runs.
		DollHoverIndex = INDEX_NONE;
		DollHoverFeedback = EAcUiItemSlotDrop::None;
		PaintDollFeedback();
	}
}

void UAcInventoryWidget::SetSlotDropPreview(UAcUiItemSlot* PreviewSlot, EAcUiItemSlotDrop Feedback)
{
	if (DropPreviewSlot != nullptr && DropPreviewSlot != PreviewSlot)
	{
		DropPreviewSlot->SetDropFeedback(EAcUiItemSlotDrop::None);
	}
	DropPreviewSlot = Feedback != EAcUiItemSlotDrop::None ? PreviewSlot : nullptr;
	if (PreviewSlot != nullptr)
	{
		PreviewSlot->SetDropFeedback(Feedback, DropVerdictArt(Feedback));
	}
}

UTexture2D* UAcInventoryWidget::DropVerdictArt(EAcUiItemSlotDrop Verdict) const
{
	return Domain && !OriginalViewAppearance ? Domain->ResolveDropVerdictArt(Verdict) : nullptr;
}

UAcUiItemSlot* UAcInventoryWidget::FindSlotAt(const TArray<TObjectPtr<UAcUiItemSlot>>& Slots, int32 Active,
	const UWidget* Container, const FVector2D& ScreenPosition) const
{
	// A hidden column or grid keeps its slots' last geometry: only a shown one is under the pointer.
	if (Container == nullptr || !Container->IsVisible() || !IsEffectivelyShown() ||
		!Container->GetCachedGeometry().IsUnderLocation(ScreenPosition))
	{
		return nullptr;
	}
	for (int32 Index = 0; Index < Active && Index < Slots.Num(); ++Index)
	{
		UAcUiItemSlot* Candidate = Slots[Index];
		if (Candidate != nullptr && Candidate->IsVisible() && Candidate->GetCachedGeometry().IsUnderLocation(ScreenPosition))
		{
			return Candidate;
		}
	}
	return nullptr;
}

UAcInventoryWidget::FItemDrop UAcInventoryWidget::PlanEmptyCellDrop(const UDragDropOperation* Operation) const
{
	FItemDrop Drop;
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	FAcUiInventoryItem Source;
	if (Drag == nullptr || Drag->SourceIids.Num() != 1 || BoundModel == nullptr ||
		!BoundModel->FindItem(Drag->SourceIids[0], Source) || Source.bContainerSlot)
	{
		return Drop;
	}
	Drop.bOneItem = true;
	Drop.SourceIid = Source.Iid;
	// The end of the open pack; every pack as one: the end of My order, or for a worn item the end
	// of the first pack with room. A sorted view's order is not the pack's: there it only stays.
	const int64 Pack = CurrentView == EAcInventoryView::OneBag
		? (Source.bWielded ? IncomingPack() : Source.ParentIid) : SelectedContainerIid;
	// Stock's own grid puts a stack in the empty cell it is dropped on; only its pack icons combine.
	if (!IsRetailWindowShown())
	{
		if (const FItemDrop Join = PlanPackJoin(Source.Iid, Pack, DragQuantity(Source)); Join.bOneItem)
		{
			return Join;
		}
	}
	// An explicit empty retail grid cell takes the selected split from a worn stack.
	PlanReorder(Drop, Pack, [](const TArray<int64>& Order) { return Order.Num(); }, EAcInventoryItemDrop::Into,
		IsRetailWindowShown());
	return Drop;
}

bool UAcInventoryWidget::PlanManualTailDrop(const UDragDropOperation* Operation, TArray<int64>& OutOrder) const
{
	OutOrder.Reset();
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	if (!Drag || Drag->SourceIids.Num() < 2 || !BoundModel || CurrentView != EAcInventoryView::OneBag ||
		CurrentSort != EAcInventorySort::Manual)
	{
		return false;
	}
	// The whole one-bag view's order, whatever a search or filter hides; the dragged items go to its end.
	TArray<int64> Moving;
	for (const FAcUiInventoryItem& Item : BoundModel->GetViewItems(EAcInventoryView::OneBag, 0,
		EAcInventorySort::Manual, EAcInventoryFilter::All, FString()))
	{
		(Drag->SourceIids.Contains(Item.Iid) ? Moving : OutOrder).Add(Item.Iid);
	}
	if (Moving.IsEmpty())
	{
		OutOrder.Reset();
		return false;
	}
	OutOrder.Append(Moving);
	return true;
}

bool UAcInventoryWidget::DropOnEmptyCell(UDragDropOperation* Operation)
{
	ClearItemDropPreviews();
	if (RefusePackAmongItems(Operation))
	{
		return true;
	}
	const FItemDrop Drop = PlanEmptyCellDrop(Operation);
	if (Drop.bOneItem)
	{
		ApplyItemDrop(Drop);
		RefreshSelectionPresentation();
		return true;
	}
	// Several of the player's own items with every pack as one: to the end of My order (client-local).
	TArray<int64> Order;
	if (PlanManualTailDrop(Operation, Order))
	{
		BoundModel->SetManualOrder(Order);
		RefreshSelectionPresentation();
		return true;
	}
	// Several items, or one coming in from a container: into the pack, as on the window's ground.
	return DropOnGround(Operation);
}

bool UAcInventoryWidget::HandleEmptyCellDrop(UAcUiItemSlot& Cell, UDragDropOperation* Operation,
	const FVector2D& ScreenPosition)
{
	(void)Cell;
	(void)ScreenPosition;
	return DropOnEmptyCell(Operation);
}

bool UAcInventoryWidget::IsPackDrag(const UDragDropOperation* Operation) const
{
	if (Cast<UAcInventoryPackDragOperation>(Operation) != nullptr)
	{
		return true;
	}
	if (const UAcWorldObjectDragOperation* World = Cast<UAcWorldObjectDragOperation>(Operation))
	{
		return World->bPack;
	}
	FAcUiInventoryItem Incoming;
	const UAcExternalInventoryDragOperation* External = Cast<UAcExternalInventoryDragOperation>(Operation);
	return External != nullptr && BoundModel != nullptr && BoundModel->FindExternalItem(External->SourceIid, Incoming) &&
		Incoming.bContainerSlot;
}

bool UAcInventoryWidget::RefusePackAmongItems(const UDragDropOperation* Operation)
{
	if (!IsPackDrag(Operation))
	{
		return false;
	}
	// Retail: "Cannot place container in item list". A pack goes in a pack slot.
	SetFooter(LOCTEXT("PackNotAmongItems", "A pack goes in the pack column, not among your items."), EAcUiTone::Warning);
	return true;
}

bool UAcInventoryWidget::DropOnGround(UDragDropOperation* Operation)
{
	if (RefusePackAmongItems(Operation))
	{
		return true;
	}
	if (const UAcWorldObjectDragOperation* World = Cast<UAcWorldObjectDragOperation>(Operation))
	{
		// #3491: an object off the ground goes to the open pack's end (every pack as one: the first with room).
		PickUpWorldObject(*World, CurrentView == EAcInventoryView::OneBag ? IncomingPack() : SelectedContainerIid, false);
		return true;
	}
	if (CurrentView == EAcInventoryView::OneBag)
	{
		// Every pack as one: an owned item only changes the player's own order (one on the grid does);
		// an item coming in (a loot item, a worn one) goes to the first pack with room.
		int64 WornIid = 0;
		if (Cast<UAcInventoryDragOperation>(Operation) != nullptr && !IsOneWornItem(Operation, WornIid))
		{
			return true;
		}
		const bool bHandled = DropInventoryOperation(Operation, IncomingPack());
		RefreshSelectionPresentation();
		return bHandled;
	}
	const bool bHandled = DropInventoryOperation(Operation, SelectedContainerIid);
	RefreshSelectionPresentation();
	return bHandled;
}

EAcUiItemSlotDrop UAcInventoryWidget::EmptyCellFeedback(const UDragDropOperation* Operation) const
{
	if (BoundModel == nullptr)
	{
		return EAcUiItemSlotDrop::None;
	}
	if (IsPackDrag(Operation))
	{
		return EAcUiItemSlotDrop::Reject;
	}
	if (const UAcWorldObjectDragOperation* World = Cast<UAcWorldObjectDragOperation>(Operation))
	{
		return WorldObjectVerdict(*World, CurrentView == EAcInventoryView::OneBag ? IncomingPack() : SelectedContainerIid, false);
	}
	if (const UAcExternalInventoryDragOperation* External = Cast<UAcExternalInventoryDragOperation>(Operation))
	{
		FAcUiInventoryItem Item;
		return BoundModel->FindExternalItem(External->SourceIid, Item) ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::None;
	}
	// One item: where it would go (nothing where it would stay). Several: the end of My order with every
	// pack as one; otherwise they are in the pack already.
	TArray<int64> Order;
	if (PlanManualTailDrop(Operation, Order))
	{
		return EAcUiItemSlotDrop::Accept;
	}
	const FItemDrop Drop = PlanEmptyCellDrop(Operation);
	return Drop.Kind != EAcInventoryItemDrop::None ? EAcUiItemSlotDrop::Accept
		: Drop.bNoRoom ? EAcUiItemSlotDrop::Reject : EAcUiItemSlotDrop::None;
}

EAcUiItemSlotDrop UAcInventoryWidget::PackSlotFeedback(const UDragDropOperation* Operation, int64 PackIid,
	bool bStorage) const
{
	if (const UAcWorldObjectDragOperation* World = Cast<UAcWorldObjectDragOperation>(Operation))
	{
		return WorldObjectVerdict(*World, PackIid, true, bStorage);
	}
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	const UAcExternalInventoryDragOperation* External = Cast<UAcExternalInventoryDragOperation>(Operation);
	if (BoundModel == nullptr || (Drag == nullptr && External == nullptr))
	{
		return EAcUiItemSlotDrop::None;
	}
	if (const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(Operation))
	{
		int32 Place = INDEX_NONE;
		return PackMoveVerdict(*PackDrag, PackIid, Place);
	}
	// A pack that holds nothing (a focus) takes nothing.
	if (!bStorage)
	{
		return EAcUiItemSlotDrop::Reject;
	}
	bool bRoom = PackFreeRoom(PackIid) > 0;
	if (External != nullptr)
	{
		FAcUiInventoryItem Item;
		if (!BoundModel->FindExternalItem(External->SourceIid, Item))
		{
			return EAcUiItemSlotDrop::None;
		}
		// A container's pack goes into one of the main pack's pack slots, never into a side pack.
		const bool bMain = PackIid == static_cast<int64>(BoundModel->GetPlayerIid());
		return Item.bContainerSlot ? (bMain && ActiveEmptySlotCount > 0 ? EAcUiItemSlotDrop::Into : EAcUiItemSlotDrop::Reject)
			: bRoom ? EAcUiItemSlotDrop::Into : EAcUiItemSlotDrop::Reject;
	}
	bool bAllThere = true;
	for (const int64 Iid : Drag->SourceIids)
	{
		FAcUiInventoryItem Item;
		const bool bFound = BoundModel->FindItem(Iid, Item);
		bAllThere &= bFound && !Item.bWielded && Item.ParentIid == PackIid;
		// A full pack still takes a stack that joins one of its own.
		bRoom = bRoom || (bFound && PlanPackJoin(Iid, PackIid, DragQuantity(Item)).bOneItem);
	}
	// Already in that pack: nothing to show.
	return bAllThere ? EAcUiItemSlotDrop::None : bRoom ? EAcUiItemSlotDrop::Into : EAcUiItemSlotDrop::Reject;
}

EAcUiItemSlotDrop UAcInventoryWidget::PackMoveVerdict(const UAcInventoryPackDragOperation& PackDrag, int64 TargetPackIid,
	int32& OutPlace) const
{
	OutPlace = INDEX_NONE;
	if (TargetPackIid == PackDrag.PackIid)
	{
		return EAcUiItemSlotDrop::None;
	}
	const int64 PlayerIid = BoundModel != nullptr ? static_cast<int64>(BoundModel->GetPlayerIid()) : 0;
	FAcUiInventoryItem Source;
	// The main pack never moves, and nothing takes the main pack's place.
	if (!PackDrag.IsSidePack() || BoundModel == nullptr || TargetPackIid == PlayerIid ||
		!BoundModel->FindItem(PackDrag.PackIid, Source))
	{
		return EAcUiItemSlotDrop::Reject;
	}
	int32 Place = INDEX_NONE;
	if (TargetPackIid == 0)
	{
		// An empty pack slot: after the last pack.
		for (int32 Index = 1; Index < PackItems.Num(); ++Index)
		{
			Place = FMath::Max(Place, PackItems[Index].Ordinal);
		}
	}
	else
	{
		FAcUiInventoryItem Target;
		if (!BoundModel->FindItem(TargetPackIid, Target) || !Target.bContainerSlot || Target.ParentIid != PlayerIid)
		{
			return EAcUiItemSlotDrop::Reject;
		}
		// That pack's place: it and those after it move down one (an insert, live-verified on ACE).
		Place = Target.Ordinal;
	}
	if (Place < 0 || Place == Source.Ordinal)
	{
		return EAcUiItemSlotDrop::None;
	}
	OutPlace = Place;
	return EAcUiItemSlotDrop::Accept;
}

void UAcInventoryWidget::MovePack(const UAcInventoryPackDragOperation& PackDrag, int64 TargetPackIid)
{
	int32 Place = INDEX_NONE;
	if (PackMoveVerdict(PackDrag, TargetPackIid, Place) != EAcUiItemSlotDrop::Accept)
	{
		return;
	}
	const bool bSent = Domain != nullptr && BoundModel != nullptr &&
		Domain->MoveItemExact(PackDrag.PackIid, static_cast<int64>(BoundModel->GetPlayerIid()), Place);
	UE_LOG(LogAcInventory, Log, TEXT("Inventory drag: pack 0x%08X to place %d sent=%s"),
		static_cast<uint32>(PackDrag.PackIid), Place, bSent ? TEXT("true") : TEXT("false"));
	if (!bSent)
	{
		SetFooter(LOCTEXT("PackMoveUnavailable", "That pack can't move right now."), EAcUiTone::Warning);
	}
	RefreshSelectionPresentation();
}

EAcUiItemSlotDrop UAcInventoryWidget::WorldObjectVerdict(const UAcWorldObjectDragOperation& Drag, int64 TargetPackIid,
	bool bPackSlot, bool bStorage) const
{
	if (BoundModel == nullptr || Domain == nullptr || !Domain->IsWorldObject(Drag.SourceIid))
	{
		return EAcUiItemSlotDrop::None;
	}
	if (Drag.bPack)
	{
		// A pack goes in a pack slot, while one is free (retail: "... can carry no more containers!").
		return bPackSlot && ActiveEmptySlotCount > 0 ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject;
	}
	// Anything else into a pack with room; an empty pack slot takes only a pack.
	const int64 PackIid = TargetPackIid > 0 ? TargetPackIid : (bPackSlot ? 0 : static_cast<int64>(BoundModel->GetPlayerIid()));
	if (PackIid <= 0 || !bStorage || PackFreeRoom(PackIid) <= 0)
	{
		return EAcUiItemSlotDrop::Reject;
	}
	return bPackSlot ? EAcUiItemSlotDrop::Into : EAcUiItemSlotDrop::Accept;
}

void UAcInventoryWidget::PickUpWorldObject(const UAcWorldObjectDragOperation& Drag, int64 TargetPackIid, bool bPackSlot,
	bool bStorage, int32 SlotOrdinal)
{
	ClearItemDropPreviews();
	if (WorldObjectVerdict(Drag, TargetPackIid, bPackSlot, bStorage) == EAcUiItemSlotDrop::Reject)
	{
		SetFooter(Drag.bPack ? (bPackSlot ? LOCTEXT("WorldPackNoRoom", "You can't carry another pack.")
				: LOCTEXT("PackNotAmongItems", "A pack goes in the pack column, not among your items."))
			: bPackSlot && TargetPackIid <= 0 ? LOCTEXT("PackSlotHoldsPacks", "Only a pack goes in a pack slot.")
			: LOCTEXT("DragPackNoRoom", "That pack has no room for it."), EAcUiTone::Warning);
		return;
	}
	if (BoundModel == nullptr || Domain == nullptr)
	{
		return;
	}
	const int64 PlayerIid = static_cast<int64>(BoundModel->GetPlayerIid());
	int64 ContainerIid = PlayerIid;
	int32 Place = 0;
	FAcUiInventoryItem Target;
	if (Drag.bPack)
	{
		// That side pack's place (the others move down one), or after the last pack.
		if (TargetPackIid > 0 && TargetPackIid != PlayerIid && BoundModel->FindItem(TargetPackIid, Target) &&
			Target.bContainerSlot && Target.ParentIid == PlayerIid)
		{
			Place = Target.Ordinal;
		}
		else
		{
			for (int32 Index = 1; Index < PackItems.Num(); ++Index)
			{
				Place = FMath::Max(Place, PackItems[Index].Ordinal + 1);
			}
		}
	}
	else
	{
		ContainerIid = TargetPackIid > 0 ? TargetPackIid : PlayerIid;
		Place = SlotOrdinal == INDEX_NONE ? PackOrder(ContainerIid).Num() : SlotOrdinal;
	}
	const int32 Quantity = IsRetailWindowShown()
		? Domain->GetDragQuantity(Drag.SourceIid, FMath::Max(1, Drag.SourceStackSize)) : 1;
	const bool bSent = Domain->PickUpWorldObject(Drag.SourceIid, ContainerIid, Place, Quantity);
	UE_LOG(LogAcInventory, Log, TEXT("Inventory drag: world object 0x%08X into 0x%08X at %d sent=%s"),
		static_cast<uint32>(Drag.SourceIid), static_cast<uint32>(ContainerIid), Place, bSent ? TEXT("true") : TEXT("false"));
	if (!bSent)
	{
		SetFooter(LOCTEXT("WorldPickUpUnavailable", "You can't pick that up right now."), EAcUiTone::Warning);
	}
	RefreshSelectionPresentation();
}

EAcUiItemSlotDrop UAcInventoryWidget::EmptyPackSlotFeedback(const UDragDropOperation* Operation) const
{
	FAcUiInventoryItem Item;
	if (const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(Operation))
	{
		int32 Place = INDEX_NONE;
		return PackMoveVerdict(*PackDrag, 0, Place);
	}
	if (const UAcWorldObjectDragOperation* World = Cast<UAcWorldObjectDragOperation>(Operation))
	{
		return WorldObjectVerdict(*World, 0, true);
	}
	if (const UAcExternalInventoryDragOperation* External = Cast<UAcExternalInventoryDragOperation>(Operation))
	{
		return BoundModel == nullptr || !BoundModel->FindExternalItem(External->SourceIid, Item) ? EAcUiItemSlotDrop::None
			: Item.bContainerSlot ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject;
	}
	return Cast<UAcInventoryDragOperation>(Operation) != nullptr ? EAcUiItemSlotDrop::Reject : EAcUiItemSlotDrop::None;
}

bool UAcInventoryWidget::HandlePackSlotDrop(UAcUiItemSlot& PackSlot, UDragDropOperation* Operation,
	const FVector2D& ScreenPosition)
{
	(void)ScreenPosition;
	return DropOnPack(PackSlot.GetPayload().Id, PackSlot.GetPayload().Aux != 0, Operation);
}

UAcInventoryWidget::FItemDrop UAcInventoryWidget::PlanRetailPackIconDrop(
	const UDragDropOperation* Operation, int64 PackIid) const
{
	FAcUiInventoryItem Source;
	if (!IsOneOwnedItem(Operation, Source) || Source.bContainerSlot || Source.bProtected ||
		Source.ParentIid <= 0 || (!Source.bWielded && Source.ParentIid == PackIid) || DragSplit(Source, true) > 0)
	{
		return {};
	}

	// An automatic placement combines only if the whole dragged stack fits.
	if (const FItemDrop Join = PlanPackJoin(Source.Iid, PackIid, FMath::Max(1, Source.StackSize)); Join.bOneItem)
	{
		return Join;
	}

	// Otherwise the item goes to the pack's first slot, ahead of what it holds, for a side pack as for the
	// Backpack (stock inserts first on any pack icon, carried or worn).
	FItemDrop Drop;
	Drop.bOneItem = true;
	Drop.SourceIid = Source.Iid;
	Drop.PackIid = PackIid;
	Drop.Index = 0;
	Drop.bNoRoom = PackFreeRoom(PackIid) <= 0;
	if (!Drop.bNoRoom)
	{
		EAcInventoryItemDrop& Planned = BoundModel->IsComplete() && !BoundModel->IsOperationPending()
			? Drop.Kind : Drop.Waiting;
		Planned = EAcInventoryItemDrop::Into;
	}
	return Drop;
}

bool UAcInventoryWidget::DropOnRetailPackIcon(int64 PackIid, bool bStorage, UDragDropOperation* Operation)
{
	const FItemDrop Drop = bStorage ? PlanRetailPackIconDrop(Operation, PackIid) : FItemDrop();
	if (!Drop.bOneItem)
	{
		return DropOnPack(PackIid, bStorage, Operation);
	}
	ClearItemDropPreviews();
	ApplyItemDrop(Drop);
	return true;
}

bool UAcInventoryWidget::DropOnPack(int64 PackIid, bool bStorage, UDragDropOperation* Operation)
{
	ClearItemDropPreviews();
	if (const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(Operation))
	{
		// #3487: a side pack takes this pack's place (retail's drop in the pack column).
		MovePack(*PackDrag, PackIid);
		return true;
	}
	if (const UAcWorldObjectDragOperation* World = Cast<UAcWorldObjectDragOperation>(Operation))
	{
		// #3491: off the ground: a pack takes this pack's place, anything else goes into this pack.
		PickUpWorldObject(*World, PackIid, true, bStorage);
		return true;
	}
	const bool bInventoryPayload = Cast<UAcInventoryDragOperation>(Operation) != nullptr ||
		Cast<UAcExternalInventoryDragOperation>(Operation) != nullptr;
	if (!bStorage)
	{
		// A pack that holds nothing (a focus): the drop is its, and nothing happens.
		UE_LOG(LogAcInventory, Log, TEXT("Inventory drag: non-storage container slot 0x%08X consumed=%s payload=%s"),
			static_cast<uint32>(PackIid), bInventoryPayload ? TEXT("yes") : TEXT("no"),
			Operation != nullptr ? *Operation->GetClass()->GetName() : TEXT("none"));
		return bInventoryPayload;
	}
	const bool bHandled = DropInventoryOperation(Operation, PackIid);
	UE_LOG(LogAcInventory, Log, TEXT("Inventory drag: pack-slot drop target=0x%08X payload=%s handled=%s"),
		static_cast<uint32>(PackIid), Operation != nullptr ? *Operation->GetClass()->GetName() : TEXT("none"),
		bHandled ? TEXT("true") : TEXT("false"));
	RefreshSelectionPresentation();
	return bHandled;
}

bool UAcInventoryWidget::HandleEmptyPackSlotDrop(UAcUiItemSlot& PackSlot, UDragDropOperation* Operation,
	const FVector2D& ScreenPosition)
{
	(void)PackSlot;
	(void)ScreenPosition;
	return DropOnEmptyPackSlot(Operation);
}

bool UAcInventoryWidget::DropOnEmptyPackSlot(UDragDropOperation* Operation)
{
	ClearItemDropPreviews();
	if (const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(Operation))
	{
		// #3487: a side pack goes after the last pack.
		MovePack(*PackDrag, 0);
		return true;
	}
	if (const UAcWorldObjectDragOperation* World = Cast<UAcWorldObjectDragOperation>(Operation))
	{
		// #3491: a pack off the ground goes after the last pack.
		PickUpWorldObject(*World, 0, true);
		return true;
	}
	FAcUiInventoryItem Item;
	const UAcExternalInventoryDragOperation* External = Cast<UAcExternalInventoryDragOperation>(Operation);
	if (External != nullptr && BoundModel != nullptr && BoundModel->FindExternalItem(External->SourceIid, Item) &&
		Item.bContainerSlot)
	{
		// A container's pack: into the main pack's first free pack slot (an exact take).
		return DropInventoryOperation(Operation, static_cast<int64>(BoundModel->GetPlayerIid()));
	}
	if (External != nullptr || Cast<UAcInventoryDragOperation>(Operation) != nullptr)
	{
		// A pack slot holds only a pack (and an owned pack is not moved between slots).
		SetFooter(LOCTEXT("PackSlotHoldsPacks", "Only a pack goes in a pack slot."), EAcUiTone::Warning);
		return true;
	}
	return false;
}

#undef LOCTEXT_NAMESPACE
