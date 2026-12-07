#include "AcUiSlotGrid.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// #2528: a slot bar's grid maths. The shapes the bars are at by default (the spell bar's 720 with its two 36-unit
// tab arrows at pitch 54, the shortcut bar's 362x66 frame with its 14x8 padding at pitch 58), the smallest, the
// shortcut bar's 18-cell cap, both fill orders, where a drop goes at a cell's halves, and a snapped size that reads
// back as the same shape.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSlotGridShapeTest,
	"Mattekar.UI.SlotGrid.ShapeFromSizeAndCap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSlotGridShapeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiSlotGrid;
	TestEqual(TEXT("the spell bar's 720 less its arrows is 12 slots of 54 in one row"),
		ShapeFromSize(FVector2D(720.0, 54.0), 54.0, FVector2D(72.0, 0.0)), FIntPoint(12, 1));
	TestEqual(TEXT("the shortcut bar's 362x66 frame less its padding is 6x1 at 58"),
		ShapeFromSize(FVector2D(362.0, 66.0), 58.0, FVector2D(14.0, 8.0)), FIntPoint(6, 1));
	TestEqual(TEXT("its slot area alone, 348x58, is the same"), ShapeFromSize(FVector2D(348.0, 58.0), 58.0), FIntPoint(6, 1));
	TestEqual(TEXT("and SizeOfShape gives the frame back"), SizeOfShape(FIntPoint(6, 1), 58.0, FVector2D(14.0, 8.0)),
		FVector2D(362.0, 66.0));
	TestEqual(TEXT("less than a cell is still 1x1"), ShapeFromSize(FVector2D(10.0, 0.0), 58.0), FIntPoint(1, 1));
	TestEqual(TEXT("a size between cells rounds to the nearest"), ShapeFromSize(FVector2D(58.0 * 2.6, 58.0 * 1.4), 58.0),
		FIntPoint(3, 1));

	TestEqual(TEXT("18 cells: no more than 18 columns"), ClampShape(FIntPoint(40, 1), 18), FIntPoint(18, 1));
	TestEqual(TEXT("at 2 columns no more than 9 rows"), ClampShape(FIntPoint(2, 30), 18), FIntPoint(2, 9));
	TestEqual(TEXT("at 1 column 18 rows"), ClampShape(FIntPoint(1, 30), 18), FIntPoint(1, 18));
	TestEqual(TEXT("at 6 columns 3 rows"), ClampShape(FIntPoint(6, 5), 18), FIntPoint(6, 3));
	TestEqual(TEXT("never under 1x1"), ClampShape(FIntPoint(0, -2), 18), FIntPoint(1, 1));
	TestEqual(TEXT("6x1 shows 6"), GetVisibleCount(FIntPoint(6, 1), 18), 6);
	TestEqual(TEXT("3x2 shows 6"), GetVisibleCount(FIntPoint(3, 2), 18), 6);
	TestEqual(TEXT("2x9 shows the 18 there are"), GetVisibleCount(FIntPoint(2, 9), 18), 18);
	TestEqual(TEXT("1x1 shows 1"), GetVisibleCount(FIntPoint(1, 1), 18), 1);

	// Snap, then read: the same shape, whatever size it started from.
	for (const FVector2D& Size : {FVector2D(348.0, 58.0), FVector2D(201.0, 99.0), FVector2D(30.0, 30.0),
		FVector2D(130.0, 600.0), FVector2D(2000.0, 40.0)})
	{
		const FVector2D Snapped = SnapSize(Size, 58.0, 18);
		const FIntPoint Shape = ShapeFromSize(Snapped, 58.0);
		TestEqual(FString::Printf(TEXT("%s snaps to whole cells (%s)"), *Size.ToString(), *Snapped.ToString()),
			SizeOfShape(Shape, 58.0), Snapped);
		TestEqual(FString::Printf(TEXT("%s reads back as the shape it snapped to"), *Size.ToString()), Shape,
			ClampShape(ShapeFromSize(Size, 58.0), 18));
		TestEqual(FString::Printf(TEXT("%s snapped again stays"), *Size.ToString()), SizeOfShape(ShapeFromSize(SnapSize(Snapped, 58.0,
			18), 58.0), 58.0), Snapped);
	}
	TestEqual(TEXT("201x99 snaps to 3x2"), SnapSize(FVector2D(201.0, 99.0), 58.0, 18), FVector2D(174.0, 116.0));
	TestEqual(TEXT("130x600 snaps to 2x9 (held to 18 cells)"), SnapSize(FVector2D(130.0, 600.0), 58.0, 18),
		FVector2D(116.0, 522.0));
	TestEqual(TEXT("30x30 snaps to 1x1"), SnapSize(FVector2D(30.0, 30.0), 58.0, 18), FVector2D(58.0, 58.0));
	TestEqual(TEXT("800 wide in 800 of room is 13 slots, not the nearer 14 that would not fit"),
		SnapSize(FVector2D(800.0, 58.0), 58.0, 18, FVector2D(800.0, 900.0)), FVector2D(754.0, 58.0));
	TestEqual(TEXT("and never under one slot, even with less room"),
		SnapSize(FVector2D(40.0, 40.0), 58.0, 18, FVector2D(40.0, 40.0)), FVector2D(58.0, 58.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSlotGridFillTest,
	"Mattekar.UI.SlotGrid.FillOrdersAndInsertIndex",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSlotGridFillTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiSlotGrid;
	const FIntPoint ThreeByTwo(3, 2);
	// Row-major: 0 1 2 / 3 4 5.
	TestEqual(TEXT("row-major: item 2 ends the first row"), CellOfIndex(2, ThreeByTwo, EAcUiSlotFill::RowMajor), FIntPoint(2, 0));
	TestEqual(TEXT("row-major: item 3 starts the second"), CellOfIndex(3, ThreeByTwo, EAcUiSlotFill::RowMajor), FIntPoint(0, 1));
	// Column-major: 0 2 4 / 1 3 5, and on past the shape's columns (a sideways-scrolling bar).
	TestEqual(TEXT("column-major: item 1 is under item 0"), CellOfIndex(1, ThreeByTwo, EAcUiSlotFill::ColumnMajor), FIntPoint(0, 1));
	TestEqual(TEXT("column-major: item 2 starts the next column"), CellOfIndex(2, ThreeByTwo, EAcUiSlotFill::ColumnMajor),
		FIntPoint(1, 0));
	TestEqual(TEXT("column-major: item 7 is past the third column"), CellOfIndex(7, ThreeByTwo, EAcUiSlotFill::ColumnMajor),
		FIntPoint(3, 1));
	for (int32 Index = 0; Index < 12; ++Index)
	{
		for (const EAcUiSlotFill Fill : {EAcUiSlotFill::RowMajor, EAcUiSlotFill::ColumnMajor})
		{
			TestEqual(FString::Printf(TEXT("item %d goes back to its index (%s)"), Index,
				Fill == EAcUiSlotFill::RowMajor ? TEXT("row-major") : TEXT("column-major")),
				IndexOfCell(CellOfIndex(Index, ThreeByTwo, Fill), ThreeByTwo, Fill), Index);
		}
	}

	// Where a drop goes, pitch 58, six items in 3x2.
	constexpr double Pitch = 58.0;
	const auto At = [Pitch](double Column, double Row) { return FVector2D(Column * Pitch, Row * Pitch); };
	TestEqual(TEXT("row-major: the left half of item 4 is before it"),
		FindInsertIndex(At(1.2, 1.5), Pitch, ThreeByTwo, EAcUiSlotFill::RowMajor, 6), 4);
	TestEqual(TEXT("row-major: its right half is after it"),
		FindInsertIndex(At(1.8, 1.5), Pitch, ThreeByTwo, EAcUiSlotFill::RowMajor, 6), 5);
	TestEqual(TEXT("row-major: the lower half of a cell is not after it (the fill runs across)"),
		FindInsertIndex(At(1.2, 1.9), Pitch, ThreeByTwo, EAcUiSlotFill::RowMajor, 6), 4);
	TestEqual(TEXT("row-major: right of the last column, after its row's last item"),
		FindInsertIndex(At(3.4, 0.5), Pitch, ThreeByTwo, EAcUiSlotFill::RowMajor, 6), 3);
	TestEqual(TEXT("column-major: the upper half of item 3 is before it"),
		FindInsertIndex(At(1.9, 1.2), Pitch, ThreeByTwo, EAcUiSlotFill::ColumnMajor, 6), 3);
	TestEqual(TEXT("column-major: its lower half is after it"),
		FindInsertIndex(At(1.1, 1.8), Pitch, ThreeByTwo, EAcUiSlotFill::ColumnMajor, 6), 4);
	TestEqual(TEXT("past the last item: the end"),
		FindInsertIndex(At(2.9, 1.9), Pitch, ThreeByTwo, EAcUiSlotFill::RowMajor, 6), 6);
	TestEqual(TEXT("an empty cell past three items: the end"),
		FindInsertIndex(At(0.2, 1.2), Pitch, ThreeByTwo, EAcUiSlotFill::RowMajor, 3), 3);
	TestEqual(TEXT("left of the grid: the start"),
		FindInsertIndex(FVector2D(-20.0, 10.0), Pitch, ThreeByTwo, EAcUiSlotFill::RowMajor, 6), 0);
	TestEqual(TEXT("one row of 12 at 54 (the spell bar today): the right half of slot 5 is before slot 6"),
		FindInsertIndex(FVector2D(5.7 * 54.0, 20.0), 54.0, FIntPoint(12, 1), EAcUiSlotFill::ColumnMajor, 12), 6);
	return true;
}

// #2528 S2: the spell bar's grid. A 4x3 block that scrolls sideways fills down each column and one that scrolls up and
// down fills across each row; a drop on a cell scrolled into view (the pointer's place in the scrolled content) goes by
// its fill order, its later half along the fill; a one-column edge bar runs down. Its size is held to 16x8 and the room.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSlotGridSpellBarTest,
	"Mattekar.UI.SlotGrid.SpellBarFillsAndCap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSlotGridSpellBarTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiSlotGrid;
	constexpr double Pitch = 54.0;
	const FIntPoint Block(4, 3);
	const auto At = [Pitch](double Column, double Row) { return FVector2D(Column * Pitch, Row * Pitch); };
	// Sideways (column-major, 3 rows), 30 spells: column 6 (scrolled into view) holds 18, 19, 20.
	TestEqual(TEXT("sideways: spell 19 is the middle of column 6"), CellOfIndex(19, Block, EAcUiSlotFill::ColumnMajor),
		FIntPoint(6, 1));
	TestEqual(TEXT("sideways: the upper half of spell 19 is before it"),
		FindInsertIndex(At(6.8, 1.3), Pitch, Block, EAcUiSlotFill::ColumnMajor, 30), 19);
	TestEqual(TEXT("sideways: its lower half is after it, whatever the side"),
		FindInsertIndex(At(6.1, 1.7), Pitch, Block, EAcUiSlotFill::ColumnMajor, 30), 20);
	TestEqual(TEXT("sideways: below the last row is the bottom row"),
		FindInsertIndex(At(6.5, 3.4), Pitch, Block, EAcUiSlotFill::ColumnMajor, 30), 21);
	TestEqual(TEXT("sideways: past the last spell appends"),
		FindInsertIndex(At(11.2, 0.2), Pitch, Block, EAcUiSlotFill::ColumnMajor, 30), 30);
	// Up and down (row-major, 4 columns), 30 spells: row 5 (scrolled into view) holds 20 to 23.
	TestEqual(TEXT("up and down: spell 21 is row 5's second"), CellOfIndex(21, Block, EAcUiSlotFill::RowMajor),
		FIntPoint(1, 5));
	TestEqual(TEXT("up and down: the left half of spell 21 is before it"),
		FindInsertIndex(At(1.3, 5.9), Pitch, Block, EAcUiSlotFill::RowMajor, 30), 21);
	TestEqual(TEXT("up and down: its right half is after it, whatever the height"),
		FindInsertIndex(At(1.7, 5.1), Pitch, Block, EAcUiSlotFill::RowMajor, 30), 22);
	TestEqual(TEXT("up and down: right of the last column, after the row's last"),
		FindInsertIndex(At(4.6, 5.5), Pitch, Block, EAcUiSlotFill::RowMajor, 30), 24);
	// One column, scrolling up and down: an edge bar runs down it.
	const FIntPoint Column(1, 5);
	TestEqual(TEXT("an edge bar: spell 7 is under spell 6"), CellOfIndex(7, Column, EAcUiSlotFill::RowMajor), FIntPoint(0, 7));
	TestEqual(TEXT("an edge bar: the upper half of spell 7 is before it"),
		FindInsertIndex(At(0.9, 7.2), Pitch, Column, EAcUiSlotFill::RowMajor, 12), 7);
	TestEqual(TEXT("an edge bar: its lower half after it"),
		FindInsertIndex(At(0.1, 7.8), Pitch, Column, EAcUiSlotFill::RowMajor, 12), 8);

	// The size: whole cells, at most 16x8, never past the room, at least 1x1.
	TestEqual(TEXT("4x3 stays"), SnapSizeWithin(At(4.2, 2.8), Pitch, FIntPoint(16, 8)), At(4.0, 3.0));
	TestEqual(TEXT("held to 16x8"), SnapSizeWithin(At(30.0, 12.0), Pitch, FIntPoint(16, 8)), At(16.0, 8.0));
	TestEqual(TEXT("and to the room"), SnapSizeWithin(At(30.0, 12.0), Pitch, FIntPoint(16, 8), At(9.5, 2.5)), At(9.0, 2.0));
	TestEqual(TEXT("never under 1x1"), SnapSizeWithin(FVector2D(5.0, 5.0), Pitch, FIntPoint(16, 8)), At(1.0, 1.0));
	return true;
}

// #2588 (review 29): the spell arrows step in reading order whatever the fill: across a row, then the start of the next
// row, wrapping at either end. A sideways bar's row is every column the spells take (scrolled-out ones too); empty wells
// are skipped; right to left reads each row from its right end.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSlotGridReadingOrderTest,
	"Mattekar.UI.SlotGrid.StepInReadingOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSlotGridReadingOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiSlotGrid;
	constexpr EAcUiSlotFill Sideways = EAcUiSlotFill::ColumnMajor;
	constexpr EAcUiSlotFill UpAndDown = EAcUiSlotFill::RowMajor;
	const auto Next = [](int32 Index, int32 Count, const FIntPoint& Shape, EAcUiSlotFill Fill, bool bRightToLeft = false)
	{
		return StepInReadingOrder(Index, Count, Shape, Fill, true, bRightToLeft);
	};
	const auto Previous = [](int32 Index, int32 Count, const FIntPoint& Shape, EAcUiSlotFill Fill, bool bRightToLeft = false)
	{
		return StepInReadingOrder(Index, Count, Shape, Fill, false, bRightToLeft);
	};
	// 3x2 sideways, 6 spells: the columns hold 0 1 | 2 3 | 4 5, so the rows read 0 2 4, then 1 3 5.
	const FIntPoint Wide(3, 2);
	TestEqual(TEXT("sideways: across the row"), Next(0, 6, Wide, Sideways), 2);
	TestEqual(TEXT("sideways: on along it"), Next(2, 6, Wide, Sideways), 4);
	TestEqual(TEXT("sideways: the row's end goes to the next row's first"), Next(4, 6, Wide, Sideways), 1);
	TestEqual(TEXT("sideways: back from a row's first to the row above's last"), Previous(1, 6, Wide, Sideways), 4);
	TestEqual(TEXT("sideways: the last wraps to the first"), Next(5, 6, Wide, Sideways), 0);
	TestEqual(TEXT("sideways: the first wraps back to the last"), Previous(0, 6, Wide, Sideways), 5);
	// 3x2 sideways, 11 spells: six columns, three of them scrolled out; the rows read 0 2 4 6 8 10, then 1 3 5 7 9.
	TestEqual(TEXT("scrolled: the row runs on past the columns shown"), Next(4, 11, Wide, Sideways), 6);
	TestEqual(TEXT("scrolled: the full row's end goes to the next row's first"), Next(10, 11, Wide, Sideways), 1);
	TestEqual(TEXT("scrolled: the empty well after 9 is skipped, wrapping to the first"), Next(9, 11, Wide, Sideways), 0);
	TestEqual(TEXT("scrolled: back from the first is the last row's last spell"), Previous(0, 11, Wide, Sideways), 9);
	TestEqual(TEXT("scrolled: back from row 2's first is row 1's last"), Previous(1, 11, Wide, Sideways), 10);
	// 3x2 sideways, 5 spells: the last column holds only 4; row 2 reads 1 3.
	TestEqual(TEXT("an empty well is skipped: row 1's end to row 2"), Next(4, 5, Wide, Sideways), 1);
	TestEqual(TEXT("an empty well is skipped: row 2's last wraps to the first"), Next(3, 5, Wide, Sideways), 0);
	TestEqual(TEXT("an empty well is skipped going back"), Previous(0, 5, Wide, Sideways), 3);
	// 2x3 up and down, 5 spells: the rows read 0 1, 2 3, 4.
	const FIntPoint Tall(2, 3);
	TestEqual(TEXT("up and down: across the row"), Next(0, 5, Tall, UpAndDown), 1);
	TestEqual(TEXT("up and down: the row's end goes to the next row's first"), Next(1, 5, Tall, UpAndDown), 2);
	TestEqual(TEXT("up and down: back to the row above's last"), Previous(2, 5, Tall, UpAndDown), 1);
	TestEqual(TEXT("up and down: the last wraps to the first"), Next(4, 5, Tall, UpAndDown), 0);
	TestEqual(TEXT("up and down: the first wraps back to the last"), Previous(0, 5, Tall, UpAndDown), 4);
	// One sideways row: the bar as it always was.
	TestEqual(TEXT("one row: the next spell"), Next(4, 20, FIntPoint(12, 1), Sideways), 5);
	// Right to left: each row reads from its right end, 4 2 0, then 5 3 1.
	TestEqual(TEXT("right to left: across the row leftward"), Next(4, 6, Wide, Sideways, true), 2);
	TestEqual(TEXT("right to left: the row's end goes to the next row's right end"), Next(0, 6, Wide, Sideways, true), 5);
	TestEqual(TEXT("right to left: the first wraps back to the last"), Previous(4, 6, Wide, Sideways, true), 1);
	// None selected, or nothing to select.
	TestEqual(TEXT("none selected: the first, either way"), Previous(INDEX_NONE, 6, Wide, Sideways), 0);
	TestEqual(TEXT("an index past the tab: the first"), Next(9, 6, Wide, Sideways), 0);
	TestEqual(TEXT("an empty tab: nothing"), Next(INDEX_NONE, 0, Wide, Sideways), INDEX_NONE);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
