#include "AcUiSlotGrid.h"

#include "Containers/Array.h"
#include "Math/UnrealMathUtility.h"

FIntPoint AcUiSlotGrid::ShapeFromSize(const FVector2D& Size, double Pitch, const FVector2D& Reserved)
{
	if (!(Pitch > 0.0))
	{
		return FIntPoint(1, 1);
	}
	const FVector2D Cells = (Size - Reserved) / Pitch;
	return FIntPoint(FMath::Max(1, FMath::RoundToInt(Cells.X)), FMath::Max(1, FMath::RoundToInt(Cells.Y)));
}

FIntPoint AcUiSlotGrid::ClampShape(const FIntPoint& Shape, int32 MaxCells)
{
	const int32 Cap = FMath::Max(1, MaxCells);
	const int32 Columns = FMath::Clamp(Shape.X, 1, Cap);
	return FIntPoint(Columns, FMath::Clamp(Shape.Y, 1, FMath::DivideAndRoundUp(Cap, Columns)));
}

int32 AcUiSlotGrid::GetVisibleCount(const FIntPoint& Shape, int32 MaxCells)
{
	return FMath::Min(FMath::Max(0, MaxCells), FMath::Max(0, Shape.X) * FMath::Max(0, Shape.Y));
}

FVector2D AcUiSlotGrid::SizeOfShape(const FIntPoint& Shape, double Pitch, const FVector2D& Reserved)
{
	return FVector2D(Shape.X * Pitch, Shape.Y * Pitch) + Reserved;
}

/** Shape held to the whole cells that fit in Room: never rounded up past it (a resize near the canvas's edge keeps its
 * fixed corner), and never under 1x1. */
static FIntPoint FitShapeToRoom(FIntPoint Shape, double Pitch, const FVector2D& Room)
{
	if (Pitch > 0.0)
	{
		const FVector2D Fits = Room / Pitch;
		Shape.X = FMath::Max(1, Fits.X < Shape.X ? FMath::FloorToInt(Fits.X) : Shape.X);
		Shape.Y = FMath::Max(1, Fits.Y < Shape.Y ? FMath::FloorToInt(Fits.Y) : Shape.Y);
	}
	return Shape;
}

FVector2D AcUiSlotGrid::SnapSize(const FVector2D& Size, double Pitch, int32 MaxCells, const FVector2D& Room)
{
	const FIntPoint Shape = FitShapeToRoom(ShapeFromSize(Size, Pitch), Pitch, Room);
	return SizeOfShape(MaxCells == INDEX_NONE ? Shape : ClampShape(Shape, MaxCells), Pitch);
}

FVector2D AcUiSlotGrid::SnapSizeWithin(const FVector2D& Size, double Pitch, const FIntPoint& MaxShape, const FVector2D& Room)
{
	const FIntPoint Shape = ShapeFromSize(Size, Pitch).ComponentMin(MaxShape.ComponentMax(FIntPoint(1, 1)));
	return SizeOfShape(FitShapeToRoom(Shape, Pitch, Room), Pitch);
}

FIntPoint AcUiSlotGrid::CellOfIndex(int32 Index, const FIntPoint& Shape, EAcUiSlotFill Fill)
{
	const int32 Safe = FMath::Max(0, Index);
	if (Fill == EAcUiSlotFill::RowMajor)
	{
		const int32 Columns = FMath::Max(1, Shape.X);
		return FIntPoint(Safe % Columns, Safe / Columns);
	}
	const int32 Rows = FMath::Max(1, Shape.Y);
	return FIntPoint(Safe / Rows, Safe % Rows);
}

int32 AcUiSlotGrid::IndexOfCell(const FIntPoint& Cell, const FIntPoint& Shape, EAcUiSlotFill Fill)
{
	if (Fill == EAcUiSlotFill::RowMajor)
	{
		return FMath::Max(0, Cell.Y) * FMath::Max(1, Shape.X) + FMath::Max(0, Cell.X);
	}
	return FMath::Max(0, Cell.X) * FMath::Max(1, Shape.Y) + FMath::Max(0, Cell.Y);
}

TArray<int32> AcUiSlotGrid::ReadingOrder(int32 Count, const FIntPoint& Shape, EAcUiSlotFill Fill, bool bRightToLeft)
{
	TArray<int32> Order;
	if (Count <= 0)
	{
		return Order;
	}
	// The rows and columns Count items take: a row-major grid is Shape.X wide and as tall as they need, a column-major one
	// Shape.Y tall and as wide as they need (a sideways bar's whole row, its scrolled-out columns too).
	const bool bRowMajor = Fill == EAcUiSlotFill::RowMajor;
	const int32 Columns = bRowMajor ? FMath::Max(1, Shape.X) : FMath::DivideAndRoundUp(Count, FMath::Max(1, Shape.Y));
	const int32 Rows = bRowMajor ? FMath::DivideAndRoundUp(Count, Columns) : FMath::Max(1, Shape.Y);
	Order.Reserve(Count);
	for (int32 Row = 0; Row < Rows; ++Row)
	{
		for (int32 Step = 0; Step < Columns; ++Step)
		{
			const int32 Column = bRightToLeft ? Columns - 1 - Step : Step;
			const int32 Item = IndexOfCell(FIntPoint(Column, Row), Shape, Fill);
			// An empty well past the last item is skipped.
			if (Item < Count)
			{
				Order.Add(Item);
			}
		}
	}
	return Order;
}

int32 AcUiSlotGrid::StepInReadingOrder(int32 Index, int32 Count, const FIntPoint& Shape, EAcUiSlotFill Fill, bool bNext,
	bool bRightToLeft)
{
	if (Count <= 0)
	{
		return INDEX_NONE;
	}
	if (Index < 0 || Index >= Count)
	{
		return 0;
	}
	const TArray<int32> Order = ReadingOrder(Count, Shape, Fill, bRightToLeft);
	const int32 At = Order.IndexOfByKey(Index);
	if (At == INDEX_NONE)
	{
		return 0;
	}
	const int32 Length = Order.Num();
	return Order[bNext ? (At + 1) % Length : (At + Length - 1) % Length];
}

int32 AcUiSlotGrid::FindInsertIndex(const FVector2D& Local, double Pitch, const FIntPoint& Shape, EAcUiSlotFill Fill,
	int32 Count)
{
	if (!(Pitch > 0.0) || Count <= 0)
	{
		return 0;
	}
	const FVector2D InCells = Local / Pitch;
	// The fixed axis (the columns of a row-major grid, the rows of a column-major one) is held to the shape; the
	// scrolling axis is not.
	FIntPoint Cell(FMath::Max(0, FMath::FloorToInt(InCells.X)), FMath::Max(0, FMath::FloorToInt(InCells.Y)));
	if (Fill == EAcUiSlotFill::RowMajor)
	{
		Cell.X = FMath::Min(Cell.X, FMath::Max(1, Shape.X) - 1);
	}
	else
	{
		Cell.Y = FMath::Min(Cell.Y, FMath::Max(1, Shape.Y) - 1);
	}
	// The later half runs along the fill axis, or across it when the fill has one cell that way (one row filled down
	// its columns runs across, as the spell bar's row does today; one column filled across its rows runs down).
	const bool bAlongX = Fill == EAcUiSlotFill::RowMajor ? Shape.X > 1 : Shape.Y <= 1;
	const double Along = bAlongX ? InCells.X - Cell.X : InCells.Y - Cell.Y;
	const int32 Index = IndexOfCell(Cell, Shape, Fill) + (Along >= 0.5 ? 1 : 0);
	return FMath::Clamp(Index, 0, Count);
}

int32 AcUiSlotGrid::FindCellIndex(const FVector2D& Local, double Pitch, const FIntPoint& Shape, EAcUiSlotFill Fill)
{
	if (!(Pitch > 0.0))
	{
		return INDEX_NONE;
	}
	const FVector2D InCells = Local / Pitch;
	FIntPoint Cell(FMath::Max(0, FMath::FloorToInt(InCells.X)), FMath::Max(0, FMath::FloorToInt(InCells.Y)));
	if (Fill == EAcUiSlotFill::RowMajor)
	{
		Cell.X = FMath::Min(Cell.X, FMath::Max(1, Shape.X) - 1);
	}
	else
	{
		Cell.Y = FMath::Min(Cell.Y, FMath::Max(1, Shape.Y) - 1);
	}
	return IndexOfCell(Cell, Shape, Fill);
}
