// UAcActionBarWidget for a gamepad that puts spells on the bar (#9506): the places of the open tab, by the same insert index
// a mouse's drop uses.

#include "AcActionBar.h"

#include "AcActionBarDomain.h"
#include "AcActionBarMetrics.h"
#include "AcGamepadStops.h"
#include "AcSpellBarCells.h"
#include "AcUiModel.h"
#include "AcUiSlotGrid.h"
#include "Components/CanvasPanel.h"
#include "Components/ScrollBox.h"
#include "Layout/FlowDirection.h"

TArray<int32> UAcActionBarWidget::ReadPlaces() const
{
	const FAcUiActionBarState* Bar = GetShownBar();
	if (!Bar || !Bar->Tabs.IsValidIndex(Bar->ActiveTab))
	{
		return {};
	}
	const bool bUnshaped = AppliedLayout.Shape == FIntPoint::ZeroValue;
	const EAcUiSlotFill Fill = (bUnshaped ? IsVerticalScroll() : AppliedLayout.bVertical) ? EAcUiSlotFill::RowMajor
		: EAcUiSlotFill::ColumnMajor;
	const int32 Count = Bar->Tabs[Bar->ActiveTab].Spells.Num();
	const bool bCells = bSplitViewShown && bShownCellsValid;
	const TArray<int32> Order = AcUiSlotGrid::ReadingOrder(bCells ? ShownCells.Num() : Count + 1,
		bUnshaped ? GetGridShape() : AppliedLayout.Shape, Fill,
		FLayoutLocalization::GetLocalizedLayoutDirection() == EFlowDirection::RightToLeft);
	if (!bCells)
	{
		return Order;
	}
	TArray<int32> Places;
	for (const int32 Cell : Order)
	{
		if (ShownCells.IsValidIndex(Cell) && ShownCells[Cell] != 0)
		{
			int32 Place = 0;
			for (int32 Before = 0; Before < Cell; ++Before)
			{
				Place += ShownCells[Before] != 0 ? 1 : 0;
			}
			Places.Add(Place);
		}
	}
	Places.Add(Count);
	return Places;
}

TOptional<FBox2D> UAcActionBarWidget::FindPlaceRect(int32 Place) const
{
	if (!SpellSlots || !SpellScroll || Place < 0 || AppliedLayout.Shape == FIntPoint::ZeroValue)
	{
		return {};
	}
	const int32 Cell = bSplitViewShown && bShownCellsValid ? AcSpellBarCells::CellOfInsertIndex(ShownCells, Place) : Place;
	const FVector2D At = FVector2D(AcUiSlotGrid::CellOfIndex(Cell, AppliedLayout.Shape,
		AppliedLayout.bVertical ? EAcUiSlotFill::RowMajor : EAcUiSlotFill::ColumnMajor)) * AcActionBarMetrics::SlotSize;
	const FGeometry& Grid = SpellSlots->GetCachedGeometry();
	const FBox2D Rect(FVector2D(Grid.LocalToAbsolute(At)),
		FVector2D(Grid.LocalToAbsolute(At + FVector2D(AcActionBarMetrics::SlotSize, AcActionBarMetrics::SlotSize))));
	const FBox2D View = AcGamepadStops::FindRect(SpellScroll->GetCachedGeometry());
	if (!View.bIsValid || !View.Intersect(Rect))
	{
		return {};
	}
	const FBox2D Seen = View.Overlap(Rect);
	return Seen.bIsValid && Seen.GetSize().GetMin() > 1.0 ? Seen : TOptional<FBox2D>();
}

void UAcActionBarWidget::ShowPlace(const UAcSpellDragOperation* Drag, int32 Place)
{
	PreviewSpellDrop(Drag, Drag ? Place : INDEX_NONE);
	if (Place >= 0)
	{
		ScrollSpellIntoView(bSplitViewShown && bShownCellsValid ? AcSpellBarCells::CellOfInsertIndex(ShownCells, Place) : Place);
	}
}
