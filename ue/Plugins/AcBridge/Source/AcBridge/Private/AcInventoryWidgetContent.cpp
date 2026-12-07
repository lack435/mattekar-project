#include "AcInventoryWidget.h"
#include "AcInventoryDomain.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryWidgetParts.h"
#include "AcTextStyle.h"
#include "AcBridgeLog.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTextField.h"
#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace InvParts = AcInventoryWidgetParts;

/**
 * #2416: shows a pooled grid child at Row, Column. A child already in the grid keeps its slot and only moves:
 * a child taken out of a panel releases its Slate widgets and putting it back rebuilds them, so clearing the
 * grid on every rebuild (a pack, an icon size, a sort) reconstructed each item slot's whole Slate tree.
 */
static UUniformGridSlot* ShowInGrid(UUniformGridPanel& Grid, UWidget& Child, int32 Row, int32 Column)
{
	UUniformGridSlot* GridSlot = Cast<UUniformGridSlot>(Child.Slot);
	if (GridSlot && GridSlot->Parent == &Grid)
	{
		GridSlot->SetRow(Row);
		GridSlot->SetColumn(Column);
	}
	else
	{
		GridSlot = Grid.AddChildToUniformGrid(&Child, Row, Column);
	}
	// Shown as it was made (a parked child was collapsed).
	const ESlateVisibility Shown = Child.GetClass()->GetDefaultObject<UWidget>()->GetVisibility();
	if (Child.GetVisibility() != Shown)
	{
		Child.SetVisibility(Shown);
	}
	return GridSlot;
}

/** #2416: a pooled grid child not shown now stays in the grid, collapsed, on Cell (GridParkCell). */
static void ParkInGrid(const UUniformGridPanel& Grid, UWidget& Child, const FIntPoint& Cell)
{
	UUniformGridSlot* GridSlot = Cast<UUniformGridSlot>(Child.Slot);
	if (!GridSlot || GridSlot->Parent != &Grid)
	{
		return;
	}
	if (Child.GetVisibility() != ESlateVisibility::Collapsed)
	{
		Child.SetVisibility(ESlateVisibility::Collapsed);
	}
	GridSlot->SetRow(Cell.Y);
	GridSlot->SetColumn(Cell.X);
}

FIntPoint UAcInventoryWidget::GridParkCell() const
{
	if (!bListStyle)
	{
		// The grid pitch's cell: it is always in a grid, hidden but laid out, so its row and column stay.
		return FIntPoint(FMath::Max(1, GridColumns) - 1, 0);
	}
	for (const UAcInventoryItemWidget* Widget : ItemWidgets)
	{
		if (const UUniformGridSlot* GridSlot = Widget ? Cast<UUniformGridSlot>(Widget->Slot) : nullptr)
		{
			return FIntPoint(GridSlot->GetColumn(), GridSlot->GetRow());
		}
	}
	// No item shows: the first empty slot's, if any shows.
	return FIntPoint(0, 0);
}

void UAcInventoryWidget::ApplyModel()
{
	if (Prompt != nullptr && Prompt->IsPending() && BoundModel != nullptr &&
		(IsPromptPending(EPrompt::Transfer) || IsPromptPending(EPrompt::ForceProtected)) &&
		(PendingTransferRequest.ExpectedBridgeEpoch != BoundModel->GetBridgeEpochForRequest() ||
		 PendingTransferRequest.ExpectedPlayerEpoch != BoundModel->GetPlayerEpochForRequest() ||
		 PendingTransferRequest.ExpectedInventoryGeneration != BoundModel->GetGeneration()))
	{
		// The inventory moved under the question: what it asked about may no longer hold.
		ClearPrompt();
	}
	const bool bLayoutReady = WindowChrome != nullptr && SearchField != nullptr &&
		SortDropdown != nullptr && FilterDropdown != nullptr && ItemScroll != nullptr &&
		ItemGrid != nullptr && DollSection != nullptr && DollCanvas != nullptr &&
		PackList != nullptr && BurdenPercent != nullptr && SettingsMenu != nullptr &&
		SelectionBar != nullptr && Prompt != nullptr && NoMatchState != nullptr;
	if (!bLayoutReady)
	{
		if (!bLoggedInvalidLayout)
		{
			bLoggedInvalidLayout = true;
			UE_LOG(LogAcInventory, Error,
				TEXT("Inventory: configured widget class is missing the required native layout; hiding it"));
		}
		SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	const bool bValid = BoundModel != nullptr && BoundModel->IsValid();
	SetVisibility(bInventoryOpen && bValid
		? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (!bValid)
	{
		return;
	}
	PruneBulkSelection();
	if (SelectedContainerIid == 0)
	{
		SelectedContainerIid = BoundModel->GetPlayerIid();
	}
	FAcUiInventoryItem Selected;
	if (SelectedItemIid != 0 && !BoundModel->FindItem(SelectedItemIid, Selected) &&
		!BoundModel->FindExternalItem(SelectedItemIid, Selected))
	{
		SelectedItemIid = 0;
	}
	ApplyBurden();
	// ADR 0017 P9a: the pack column, the item grid and the doll are the expensive half of
	// this function (every slot is ~35 UWidgets). Rebuild them only when something
	// they render actually changed. An ApplyModel whose key is unchanged -- window
	// toggles, widget construction, a palette refresh, a redundant re-apply -- now
	// costs the burden update above and nothing else.
	//
	// The counter and the key are maintained inside RebuildItems, not
	// here: this is NOT the only caller. Sort, filter, search, container selection and
	// view switching all rebuild the grid directly, and instrumenting only this branch
	// under-reported real rebuilds while leaving LastContentKey stale (so the next
	// ApplyModel rebuilt the same content again).
	++ContentApplyCount;
	const FContentKey ContentKey = BuildContentKey();
	if (!bHasBuiltContent || ContentKey != LastContentKey)
	{
		// A drop on a grid item, an empty cell or a pack changes the pack order inside Slate's
		// routing of that drop, whose path holds the pooled slot this rebuild takes out (#1928).
		if (ContentRebuild.DeferWhileRoutingInput(*this, [this]() { ApplyModel(); }))
		{
			return;
		}
		RebuildPacks();
		RebuildItems();
		RebuildDoll();
	}
	// Selection and pending overlays are not generation-driven: they change on click and on
	// appraisal arrival, so they stay outside the gate.
	RefreshSelectionPresentation();
	ApplyOperationStatus();
}

void UAcInventoryWidget::MarkContentRebuilt()
{
	++ContentRebuildCount;
	LastContentKey = BuildContentKey();
	bHasBuiltContent = true;
}

bool UAcInventoryWidget::FContentKey::operator==(const FContentKey& Other) const
{
	return Generation == Other.Generation && BridgeEpoch == Other.BridgeEpoch &&
		PlayerEpoch == Other.PlayerEpoch && LocalRevision == Other.LocalRevision &&
		ContainerIid == Other.ContainerIid && SearchHash == Other.SearchHash &&
		IconSize == Other.IconSize && View == Other.View && Sort == Other.Sort &&
		Filter == Other.Filter && bComplete == Other.bComplete && bList == Other.bList &&
		Aetheria == Other.Aetheria && Heritage == Other.Heritage && bAetheriaKnown == Other.bAetheriaKnown;
}

UAcInventoryWidget::FContentKey UAcInventoryWidget::BuildContentKey() const
{
	FContentKey Key;
	if (BoundModel != nullptr)
	{
		Key.Generation = BoundModel->GetGeneration();
		Key.BridgeEpoch = BoundModel->GetBridgeEpochForRequest();
		Key.PlayerEpoch = BoundModel->GetPlayerEpochForRequest();
		Key.LocalRevision = BoundModel->GetLocalRevision();
		// IsComplete drives the disabled-action presentation baked into each slot, so it
		// has to invalidate the grid on its own: it can flip while the generation stands still.
		Key.bComplete = BoundModel->IsComplete();
		Key.Aetheria = BoundModel->GetAetheriaBitfield();
		Key.Heritage = BoundModel->GetHeritageGroup();
		Key.bAetheriaKnown = BoundModel->IsAetheriaKnown();
	}
	Key.ContainerIid = SelectedContainerIid;
	Key.SearchHash = GetTypeHash(SearchText);
	Key.IconSize = CurrentIconSize;
	Key.View = static_cast<uint8>(CurrentView);
	Key.Sort = static_cast<uint8>(CurrentSort);
	Key.Filter = static_cast<uint8>(CurrentFilter);
	Key.bList = bListStyle;
	return Key;
}

int32 UAcInventoryWidget::ColumnsForWidth(float Width) const
{
	if (bListStyle)
	{
		return 1;
	}
	// The slots abut, so the pitch is the tile. The scroll bar keeps its room beside the grid, shown or not.
	const float Pitch = static_cast<float>(CurrentIconSize) + 2.0f * InvParts::GridSlotPadding;
	return FMath::Max(1, FMath::FloorToInt32((Width - FMath::Max(8.0f, GridBarRoom)) / Pitch));
}

int32 UAcInventoryWidget::PackFreeRoom(int64 PackIid) const
{
	if (BoundModel == nullptr || PackIid <= 0)
	{
		return 0;
	}
	FAcUiInventoryItem Pack;
	const bool bMain = PackIid == static_cast<int64>(BoundModel->GetPlayerIid());
	const int32 Capacity = bMain ? BoundModel->GetItemCapacity() : BoundModel->FindItem(PackIid, Pack) ? Pack.ItemCapacity : 0;
	int32 Used = 0;
	for (const FAcUiInventoryItem& Child : BoundModel->GetChildren(PackIid))
	{
		Used += !Child.bContainerSlot && !Child.bWielded ? 1 : 0;
	}
	return FMath::Max(0, Capacity - Used);
}

int64 UAcInventoryWidget::IncomingPack() const
{
	if (BoundModel == nullptr)
	{
		return 0;
	}
	// The main pack, then the side packs in the order they sit in its pack slots (the column's).
	const int64 MainPackIid = static_cast<int64>(BoundModel->GetPlayerIid());
	if (PackFreeRoom(MainPackIid) > 0)
	{
		return MainPackIid;
	}
	TArray<FAcUiInventoryItem> Packs;
	for (const FAcUiInventoryItem& Item : BoundModel->GetItems())
	{
		if (Item.bContainerSlot && !Item.bWielded && Item.ParentIid == MainPackIid)
		{
			Packs.Add(Item);
		}
	}
	Packs.StableSort([](const FAcUiInventoryItem& A, const FAcUiInventoryItem& B) { return A.Ordinal < B.Ordinal; });
	for (const FAcUiInventoryItem& Pack : Packs)
	{
		if (PackFreeRoom(Pack.Iid) > 0)
		{
			return Pack.Iid;
		}
	}
	// No room anywhere: the main pack, whose refusal the game gives.
	return MainPackIid;
}

int32 UAcInventoryWidget::GridFreeRoom() const
{
	if (BoundModel == nullptr || !BoundModel->IsComplete())
	{
		return 0;
	}
	if (CurrentView != EAcInventoryView::OneBag)
	{
		return PackFreeRoom(SelectedContainerIid);
	}
	// Every pack as one: the room in all of them.
	const int64 MainPackIid = static_cast<int64>(BoundModel->GetPlayerIid());
	int32 Room = PackFreeRoom(MainPackIid);
	for (const FAcUiInventoryItem& Item : BoundModel->GetItems())
	{
		if (Item.bContainerSlot && !Item.bWielded && Item.ParentIid == MainPackIid)
		{
			Room += PackFreeRoom(Item.Iid);
		}
	}
	return Room;
}

void UAcInventoryWidget::UpdateEmptyCells()
{
	if (ItemGrid == nullptr || ItemScroll == nullptr)
	{
		return;
	}
	for (int32 Index = 0; Index < ActiveEmptyCells && Index < EmptyCellPool.Num(); ++Index)
	{
		if (EmptyCellPool[Index] != nullptr)
		{
			EmptyCellPool[Index]->SetDropFeedback(EAcUiItemSlotDrop::None);
		}
	}
	const int32 Columns = FMath::Max(1, bListStyle ? 1 : GridColumns);
	// The display slots the shown items take (a manual layout may leave gaps, which empty slots fill first).
	TSet<int32> Taken;
	for (const UAcInventoryItemWidget* Widget : ItemWidgets)
	{
		if (const UUniformGridSlot* GridSlot = Widget ? Cast<UUniformGridSlot>(Widget->Slot) : nullptr)
		{
			Taken.Add(GridSlot->GetRow() * Columns + GridSlot->GetColumn());
		}
	}
	// #3485: as retail, every free slot in the pack shows, past the view as the scroll bar reaches; a list keeps one
	// empty row.
	const int32 FreeRoom = ItemScroll->IsVisible() ? GridFreeRoom() : 0;
	ActiveEmptyCells = FreeRoom <= 0 ? 0 : bListStyle ? 1 : FreeRoom;
	int32 Next = 0;
	for (int32 Index = 0; Index < ActiveEmptyCells; ++Index)
	{
		if (!EmptyCellPool.IsValidIndex(Index) || EmptyCellPool[Index] == nullptr)
		{
			UAcUiItemSlot* Created = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(),
				*FString::Printf(TEXT("InventoryEmpty%d"), Index));
			Created->SetDropHandler(FAcUiItemSlotDropHandler::CreateUObject(this, &UAcInventoryWidget::HandleEmptyCellDrop));
			if (EmptyCellPool.IsValidIndex(Index))
			{
				EmptyCellPool[Index] = Created;
			}
			else
			{
				EmptyCellPool.Add(Created);
			}
		}
		UAcUiItemSlot* Cell = EmptyCellPool[Index];
		// #4010: as the item slots, through the grid (SetRepaintThrough).
		Cell->SetRepaintThrough(ItemGrid);
		Cell->ClearArt();
		// A pooled slot carries no verdict from a drag over its last place (a rebuild skips the loop above).
		Cell->SetDropFeedback(EAcUiItemSlotDrop::None);
		Cell->SetTileSize(CurrentIconSize);
		while (Taken.Contains(Next))
		{
			++Next;
		}
		if (UUniformGridSlot* GridSlot = ShowInGrid(*ItemGrid, *Cell, Next / Columns, Next % Columns))
		{
			// A list's empty row is a tile at the row's start.
			GridSlot->SetHorizontalAlignment(bListStyle ? HAlign_Left : HAlign_Center);
			GridSlot->SetVerticalAlignment(VAlign_Center);
		}
		++Next;
	}
	const FIntPoint Park = GridParkCell();
	for (int32 Index = ActiveEmptyCells; Index < EmptyCellPool.Num(); ++Index)
	{
		if (EmptyCellPool[Index] != nullptr)
		{
			ParkInGrid(*ItemGrid, *EmptyCellPool[Index], Park);
		}
	}
}

void UAcInventoryWidget::RelayoutGrid()
{
	if (ItemGrid == nullptr)
	{
		return;
	}
	// The grid is laid out in slot order; a manual layout's saved slots keep their order and gaps.
	const int32 Columns = FMath::Max(1, GridColumns);
	for (UPanelSlot* PanelSlot : ItemGrid->GetSlots())
	{
		UUniformGridSlot* GridSlot = Cast<UUniformGridSlot>(PanelSlot);
		if (GridSlot == nullptr || GridSlot->Content == nullptr)
		{
			continue;
		}
		// The pitch, and a parked pooled child (#2416) with it, keep the last column of the first row.
		if (GridSlot->Content == GridPitch || GridSlot->Content->GetVisibility() == ESlateVisibility::Collapsed)
		{
			GridSlot->SetRow(0);
			GridSlot->SetColumn(Columns - 1);
			continue;
		}
		const int32 Linear = GridSlot->GetRow() * FMath::Max(1, LastGridColumns) + GridSlot->GetColumn();
		GridSlot->SetRow(Linear / Columns);
		GridSlot->SetColumn(Linear % Columns);
	}
	LastGridColumns = Columns;
}

void UAcInventoryWidget::RebuildItems()
{
	if (ItemGrid == nullptr || ItemScroll == nullptr || BoundModel == nullptr)
	{
		return;
	}
	// #2475: the next paint fits the grid to its view (an icon size or a pack the view's columns change with).
	RequestLayoutSettle();
	// The drag verdicts' art builds on a worker the first time it is asked for: ask while the window
	// shows, so the first drag's slots have it.
	if (Domain != nullptr)
	{
		Domain->PrewarmDropVerdictArt();
	}
	// ADR 0017 P9a: the slot widgets are retained and re-targeted below. Each one is roughly
	// 20 UWidgets after the context menu went lazy, so recreating them per rebuild dominated
	// the cost of a Loot All or a Compaction pass. #2416: they also stay in the grid (moved, or
	// parked when not shown), so their Slate widgets are not rebuilt either (ShowInGrid).
	TArray<FAcUiInventoryItem> Items = BoundModel->GetViewItems(CurrentView,
		SelectedContainerIid, CurrentSort, CurrentFilter, SearchText);
	// Nothing left by a search or a filter says so; an empty pack is just an empty grid.
	const bool bNoMatch = Items.IsEmpty() && (!SearchText.IsEmpty() || CurrentFilter != EAcInventoryFilter::All);
	ItemScroll->SetVisibility(bNoMatch ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	NoMatchState->SetVisibility(bNoMatch ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	const int32 Columns = FMath::Max(1, bListStyle ? 1 : GridColumns);
	LastGridColumns = Columns;
	ItemGrid->SetMinDesiredSlotWidth(bListStyle ? InvParts::ListRowWidth : static_cast<float>(CurrentIconSize));
	ItemGrid->SetMinDesiredSlotHeight(static_cast<float>(CurrentIconSize));
	TSet<int32> UsedSlots;
	int32 TailSlot = 0;
	const bool bManualLayout = CurrentView == EAcInventoryView::OneBag && CurrentSort == EAcInventorySort::Manual;
	if (bManualLayout)
	{
		for (const FAcUiInventoryItem& Item : Items)
		{
			const int32 SavedGridSlot = BoundModel->GetManualSlot(Item.Iid);
			if (SavedGridSlot >= 0 && SavedGridSlot < 10000)
			{
				UsedSlots.Add(SavedGridSlot);
				TailSlot = FMath::Max(TailSlot, SavedGridSlot + 1);
			}
		}
	}
	// The grid's slots come from its pool, named by slot (InventoryItem0, ...) so tooling finds them,
	// and never dropped, so a name is made once.
	ItemWidgets.Reset();
	for (int32 Index = 0; Index < Items.Num(); ++Index)
	{
		if (!GridItemPool.IsValidIndex(Index) || GridItemPool[Index] == nullptr)
		{
			UAcInventoryItemWidget* Created = CreateWidget<UAcInventoryItemWidget>(this,
				UAcInventoryItemWidget::StaticClass(), *FString::Printf(TEXT("InventoryItem%d"), Index));
			if (GridItemPool.IsValidIndex(Index))
			{
				GridItemPool[Index] = Created;
			}
			else
			{
				GridItemPool.Add(Created);
			}
		}
		UAcInventoryItemWidget* Widget = GridItemPool[Index];
		ItemWidgets.Add(Widget);
		// InitializeItem re-assigns every field the presentation reads and calls
		// ApplyItem, which re-applies the tooltip, all five icon layers, stack, name,
		// markers, the drag back-pointer, and selection. The context menu reads
		// Item.Iid when it opens. So a reused widget carries nothing from its previous
		// item -- that is the invariant the pooling lifecycle test pins.
		// #4010: a slot the scroll box culls repaints through the grid, whose paint leaves it out.
		Widget->SetRepaintThrough(ItemGrid);
		Widget->InitializeItem(this, Items[Index], bListStyle, CurrentIconSize);
		Widget->SetSelected(Items[Index].Iid == SelectedItemIid);
		Widget->SetCheckMark(!bSelectionMode ? EAcUiItemSlotCheck::None
			: BulkSelectedIids.Contains(Items[Index].Iid) ? EAcUiItemSlotCheck::Checked : EAcUiItemSlotCheck::Hollow);
		// A pooled widget shown for another item must not keep the last one's fade.
		Widget->SetPending(BoundModel->IsItemRequestPending(Items[Index].Iid));
		int32 DisplaySlot = Index;
		if (bManualLayout)
		{
			const int32 SavedSlot = BoundModel->GetManualSlot(Items[Index].Iid);
			if (SavedSlot >= 0 && SavedSlot < 10000)
			{
				DisplaySlot = SavedSlot;
			}
			else
			{
				while (UsedSlots.Contains(TailSlot)) ++TailSlot;
				DisplaySlot = TailSlot++;
				UsedSlots.Add(DisplaySlot);
			}
		}
		if (UUniformGridSlot* GridSlot = ShowInGrid(*ItemGrid, *Widget, DisplaySlot / Columns, DisplaySlot % Columns))
		{
			GridSlot->SetHorizontalAlignment(HAlign_Center);
			GridSlot->SetVerticalAlignment(VAlign_Center);
		}
		// P3-23: the open salvage window's rule, and #2658 the open vendor's refusals, on a pooled slot too.
		Widget->SetDimmed(IsItemDimmed(Items[Index]));
	}
	// #2682: the sell list's marks, on pooled slots too.
	ApplySellStagedMarks();
	// The item menu is the window's, keyed on its item (not on a pooled slot): it closes only when its item goes.
	CloseStaleItemMenu();
	MarkContentRebuilt();
	if (!bListStyle)
	{
		// Holds the grid at its full column width however few slots a row has.
		if (GridPitch == nullptr)
		{
			GridPitch = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("InventoryGridPitch"));
		}
		GridPitch->SetWidthOverride(static_cast<float>(CurrentIconSize));
		GridPitch->SetHeightOverride(static_cast<float>(CurrentIconSize));
		GridPitch->SetVisibility(ESlateVisibility::Hidden);
		UUniformGridSlot* PitchSlot = Cast<UUniformGridSlot>(GridPitch->Slot);
		if (PitchSlot && PitchSlot->Parent == ItemGrid)
		{
			PitchSlot->SetRow(0);
			PitchSlot->SetColumn(Columns - 1);
		}
		else
		{
			ItemGrid->AddChildToUniformGrid(GridPitch, 0, Columns - 1);
		}
	}
	else if (GridPitch != nullptr && GridPitch->Slot != nullptr && GridPitch->Slot->Parent == ItemGrid)
	{
		// A list has no pitch.
		ItemGrid->RemoveChild(GridPitch);
	}
	// The pooled item slots not shown now wait in the grid, collapsed, as the empty slots do.
	const FIntPoint Park = GridParkCell();
	for (int32 Index = Items.Num(); Index < GridItemPool.Num(); ++Index)
	{
		if (GridItemPool[Index] != nullptr)
		{
			ParkInGrid(*ItemGrid, *GridItemPool[Index], Park);
		}
	}
	UpdateEmptyCells();
}

#undef LOCTEXT_NAMESPACE
