#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/NumericLimits.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"

/** #2528: the order a slot bar's grid fills its cells in. */
enum class EAcUiSlotFill : uint8
{
	/** Across each row, then down to the next (the item shortcuts; a spell bar that scrolls up and down). */
	RowMajor,
	/** Down each column, then across to the next (a spell bar that scrolls sideways). */
	ColumnMajor,
};

/**
 * #2528: the shape and index maths of a HUD slot bar's grid (the item shortcuts; the spell bar in S2), pure. A shape is
 * columns x rows (X, Y) of square cells Pitch layout units across; Reserved is the room around the cells that is not
 * cells (a frame's padding, the spell bar's tab arrows).
 */
namespace AcUiSlotGrid
{
	/** The columns x rows of whole cells nearest to Size less Reserved, at least 1x1. */
	FIntPoint ShapeFromSize(const FVector2D& Size, double Pitch, const FVector2D& Reserved = FVector2D::ZeroVector);
	/**
	 * Shape held to MaxCells cells: 1 to MaxCells columns, and no more rows than those columns need to show MaxCells
	 * (ceil(MaxCells / columns)), at least one.
	 */
	FIntPoint ClampShape(const FIntPoint& Shape, int32 MaxCells);
	/** The cells Shape shows of MaxCells: min(MaxCells, columns x rows). */
	int32 GetVisibleCount(const FIntPoint& Shape, int32 MaxCells);
	/** The size of Shape's cells, plus Reserved. */
	FVector2D SizeOfShape(const FIntPoint& Shape, double Pitch, const FVector2D& Reserved = FVector2D::ZeroVector);
	/**
	 * Size snapped to whole cells: the size of the nearest shape, clamped to MaxCells (INDEX_NONE: no cap) and to the
	 * whole cells that fit in Room (at least 1x1; unbounded by default). Reading the snapped size back (ShapeFromSize)
	 * gives the same shape.
	 */
	FVector2D SnapSize(const FVector2D& Size, double Pitch, int32 MaxCells = INDEX_NONE,
		const FVector2D& Room = FVector2D(TNumericLimits<double>::Max()));
	/**
	 * #2528 S2: Size snapped to whole cells as SnapSize does, held to at most MaxShape columns x rows (the spell bar's
	 * 16x8) rather than a cell count.
	 */
	FVector2D SnapSizeWithin(const FVector2D& Size, double Pitch, const FIntPoint& MaxShape,
		const FVector2D& Room = FVector2D(TNumericLimits<double>::Max()));
	/**
	 * The cell (column, row) item Index fills in Fill order. Row-major fills Shape.X columns per row (rows unbounded),
	 * column-major Shape.Y rows per column (columns unbounded), so a scrolling bar's extra items keep going.
	 */
	FIntPoint CellOfIndex(int32 Index, const FIntPoint& Shape, EAcUiSlotFill Fill);
	/** The item index Cell holds in Fill order (CellOfIndex's inverse). */
	int32 IndexOfCell(const FIntPoint& Cell, const FIntPoint& Shape, EAcUiSlotFill Fill);
	/**
	 * #2588: the item a step from Index lands on among Count items laid out in Fill order, stepping in reading order
	 * whatever the fill: across each row (right to left when bRightToLeft), then to the start of the next row; bNext
	 * steps on, else back. A row is every column the items take (a scrolling bar's scrolled-out columns too); empty
	 * cells past the last item are skipped, and the step wraps at either end, as retail's spell-selection step does
	 * (gmSpellcastingUI's Next/PrevSpellSelection). With Index outside the items (none selected): the first item, as
	 * retail's. INDEX_NONE when there are none.
	 */
	int32 StepInReadingOrder(int32 Index, int32 Count, const FIntPoint& Shape, EAcUiSlotFill Fill, bool bNext,
		bool bRightToLeft = false);
	/** #3209: Count items laid out in Fill order, in the reading order StepInReadingOrder steps through. */
	TArray<int32> ReadingOrder(int32 Count, const FIntPoint& Shape, EAcUiSlotFill Fill, bool bRightToLeft = false);
	/**
	 * Where an item dropped at Local (layout units from the first cell's top-left, the scroll offset included) goes
	 * among Count items: before the cell under it, or after it in its later half along the fill axis (right of the
	 * middle row-major, below it column-major; across a single row or down a single column whatever the fill), and
	 * never past Count.
	 */
	int32 FindInsertIndex(const FVector2D& Local, double Pitch, const FIntPoint& Shape, EAcUiSlotFill Fill, int32 Count);
	/**
	 * #2590 PR5: the index of the cell under Local (as FindInsertIndex reads it: the fixed axis held to the shape, the
	 * scrolling axis not), whether or not an item fills it. INDEX_NONE without a pitch.
	 */
	int32 FindCellIndex(const FVector2D& Local, double Pitch, const FIntPoint& Shape, EAcUiSlotFill Fill);
}
