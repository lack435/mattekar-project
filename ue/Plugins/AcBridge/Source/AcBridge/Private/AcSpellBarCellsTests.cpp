#include "AcSpellBarCells.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcLayoutProfileStore.h"
#include "Misc/AutomationTest.h"

// #2590 PR5: a split spell tab's gaps, pure: the merge that keeps cells in step with the server's order, a drop's edit
// and the request it sends, and the spell arrows' step over gaps.

namespace AcSpellBarCellsTests
{
	FString Show(const TArray<int32>& Cells)
	{
		TArray<FString> Parts;
		for (const int32 Cell : Cells)
		{
			Parts.Add(Cell == 0 ? TEXT("_") : FString::FromInt(Cell));
		}
		return FString::Join(Parts, TEXT(" "));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarCellsMergeTest,
	"Mattekar.UI.ActionBar.SpellCells.Merge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarCellsMergeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarCells;
	using AcSpellBarCellsTests::Show;
	const auto Check = [this](const TCHAR* What, const TArray<int32>& Cells, const TArray<int32>& Order,
		const TCHAR* Expected)
	{
		const TArray<int32> Merged = Merge(Cells, Order);
		TestEqual(What, Show(Merged), FString(Expected));
		TestEqual(FString::Printf(TEXT("%s: read without gaps it is the server's order"), What), SpellsOf(Merged), Order);
	};
	Check(TEXT("no saved cells: the server's order, dense"), {}, {10, 20, 30}, TEXT("10 20 30"));
	Check(TEXT("in step: unchanged"), {10, 0, 20, 0, 0, 30}, {10, 20, 30}, TEXT("10 _ 20 _ _ 30"));
	Check(TEXT("a spell removed elsewhere leaves a gap"), {10, 20, 30}, {10, 30}, TEXT("10 _ 30"));
	Check(TEXT("the last spell removed leaves no trailing cell"), {10, 0, 20}, {10}, TEXT("10"));
	Check(TEXT("a spell added at the end goes after its predecessor"), {10, 0, 20}, {10, 20, 30}, TEXT("10 _ 20 30"));
	Check(TEXT("a spell added in the middle takes the gap after its predecessor"), {10, 0, 20}, {10, 15, 20},
		TEXT("10 15 20"));
	Check(TEXT("with no gap after its predecessor it gets a new cell there"), {10, 20, 0, 30}, {10, 15, 20, 30},
		TEXT("10 15 20 _ 30"));
	Check(TEXT("a spell added first takes the first cell when it is a gap"), {0, 10, 20}, {5, 10, 20}, TEXT("5 10 20"));
	// 20 moved after 30: its cell closes, and it takes the gap after 30.
	Check(TEXT("a reorder elsewhere moves only the spell that moved"), {10, 0, 20, 30, 0, 40}, {10, 30, 20, 40},
		TEXT("10 _ 30 20 40"));
	Check(TEXT("a spell moved to the front"), {10, 20, 0, 30}, {30, 10, 20}, TEXT("30 10 20"));
	Check(TEXT("stale cells at login: removed ones gap, added ones fill in"), {10, 99, 0, 20}, {10, 20, 50},
		TEXT("10 _ _ 20 50"));
	Check(TEXT("another character's ids reconcile harmlessly"), {7001, 0, 7002, 7003}, {10, 20}, TEXT("10 20"));
	Check(TEXT("a repeated id keeps one cell"), {10, 10, 20}, {10, 20}, TEXT("10 20"));
	Check(TEXT("an emptied tab has no cells"), {10, 0, 20}, {}, TEXT(""));
	// Cells past the profile's cap fall back to the order itself.
	TArray<int32> Wide;
	Wide.SetNumZeroed(AcLayoutProfileFormat::MaxSpellTabCells);
	Wide.Last() = 10;
	TestEqual(TEXT("a merge that would pass the cap is the order, dense"), Show(Merge(Wide, {10, 20})),
		FString(TEXT("10 20")));
	TestTrue(TEXT("HasGap sees a gap between spells"), HasGap({10, 0, 20}));
	TestFalse(TEXT("and none after the last"), HasGap({10, 20, 0, 0}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarCellsDropTest,
	"Mattekar.UI.ActionBar.SpellCells.Drop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarCellsDropTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarCells;
	using AcSpellBarCellsTests::Show;
	FEdit Edit;

	// A spell dragged to a later empty cell: a gap where it was, and the order changes (it moves last).
	TestTrue(TEXT("10 into the empty cell 5"), ApplyDrop({10, 20, 30}, 10, FDrop{5, true}, Edit));
	TestEqual(TEXT("leaves a gap behind it"), Show(Edit.Cells), FString(TEXT("_ 20 30 _ _ 10")));
	TestTrue(TEXT("the order changes"), Edit.bOrderChanged);
	TestEqual(TEXT("its final index is 2"), Edit.FinalIndex, 2);
	TestEqual(TEXT("so the request (lifted first) names position 3"), Edit.Position, 3);

	// A slide into the adjacent gap keeps the order: nothing to send.
	TestTrue(TEXT("20 slides into the gap before it"), ApplyDrop({10, 0, 20, 30}, 20, FDrop{1, true}, Edit));
	TestEqual(TEXT("the gap moves after it"), Show(Edit.Cells), FString(TEXT("10 20 _ 30")));
	TestFalse(TEXT("same order"), Edit.bOrderChanged);
	TestTrue(TEXT("a slide past the end"), ApplyDrop({10, 20}, 20, FDrop{4, true}, Edit));
	TestEqual(TEXT("makes gaps before it"), Show(Edit.Cells), FString(TEXT("10 _ _ _ 20")));
	TestFalse(TEXT("same order"), Edit.bOrderChanged);

	// A spell moved earlier into a gap names its final index.
	TestTrue(TEXT("30 into the gap at 1"), ApplyDrop({10, 0, 20, 30}, 30, FDrop{1, true}, Edit));
	TestEqual(TEXT("its old cell, the last, is no cell at all"), Show(Edit.Cells), FString(TEXT("10 30 20")));
	TestTrue(TEXT("order changes"), Edit.bOrderChanged);
	TestEqual(TEXT("position 1, before 20"), Edit.Position, 1);

	// An insert between spells is a list insert: the old cell closes, as the dense bar does.
	TestTrue(TEXT("30 before 10"), ApplyDrop({10, 20, 30}, 30, FDrop{0, false}, Edit));
	TestEqual(TEXT("dense"), Show(Edit.Cells), FString(TEXT("30 10 20")));
	TestEqual(TEXT("position 0"), Edit.Position, 0);
	TestTrue(TEXT("10 before 30 (after 20)"), ApplyDrop({10, 0, 20, 30}, 10, FDrop{3, false}, Edit));
	TestEqual(TEXT("its cell closes; the gap stays"), Show(Edit.Cells), FString(TEXT("_ 20 10 30")));
	TestEqual(TEXT("final index 1, so position 2 (lifted first)"), Edit.Position, 2);

	// A new spell (from the spellbook or another tab) into a gap.
	TestTrue(TEXT("50 into the gap"), ApplyDrop({10, 0, 20}, 50, FDrop{1, true}, Edit));
	TestEqual(TEXT("fills it"), Show(Edit.Cells), FString(TEXT("10 50 20")));
	TestTrue(TEXT("order changes"), Edit.bOrderChanged);
	TestEqual(TEXT("position 1"), Edit.Position, 1);

	// Nothing changes.
	TestFalse(TEXT("a spell dropped just before itself"), ApplyDrop({10, 20}, 20, FDrop{1, false}, Edit));
	TestFalse(TEXT("or just after itself"), ApplyDrop({10, 20}, 20, FDrop{2, false}, Edit));
	TestFalse(TEXT("a cell that is not a gap is not dropped into"), ApplyDrop({10, 20}, 30, FDrop{0, true}, Edit));

	// The pointer's drop: a gap or a well is dropped into; a spell's edge is inserted at.
	TestTrue(TEXT("over a gap"), DropAt({10, 0, 20}, 1, 2).bIntoGap);
	TestTrue(TEXT("over a well past the end"), DropAt({10, 0, 20}, 7, 3).bIntoGap && DropAt({10, 0, 20}, 7, 3).Cell == 7);
	const FDrop Edge = DropAt({10, 0, 20}, 2, 3);
	TestTrue(TEXT("over a spell: its edge"), !Edge.bIntoGap && Edge.Cell == 3);
	TestEqual(TEXT("a dense insert index names the spell's cell"), CellOfInsertIndex({10, 0, 20, 0, 30}, 2), 4);
	TestEqual(TEXT("past the last spell, the cell after it"), CellOfInsertIndex({10, 0, 20}, 2), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarCellsStepTest,
	"Mattekar.UI.ActionBar.SpellCells.Step",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarCellsStepTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarCells;
	// One sideways row of 12: 10 _ 20 _ _ 30.
	const TArray<int32> Cells = {10, 0, 20, 0, 0, 30};
	const FIntPoint Row(12, 1);
	TestEqual(TEXT("next from 10 skips the gap to 20"), StepSelection(Cells, 10, Row, EAcUiSlotFill::ColumnMajor, true), 2);
	TestEqual(TEXT("next from 20 skips two gaps to 30"), StepSelection(Cells, 20, Row, EAcUiSlotFill::ColumnMajor, true), 5);
	TestEqual(TEXT("next from 30 wraps to 10"), StepSelection(Cells, 30, Row, EAcUiSlotFill::ColumnMajor, true), 0);
	TestEqual(TEXT("previous from 10 wraps to 30"), StepSelection(Cells, 10, Row, EAcUiSlotFill::ColumnMajor, false), 5);
	TestEqual(TEXT("none selected: the first spell"), StepSelection(Cells, 0, Row, EAcUiSlotFill::ColumnMajor, false), 0);
	TestEqual(TEXT("a leading gap: the first spell after it"), StepSelection({0, 0, 20}, 0, Row, EAcUiSlotFill::ColumnMajor,
		true), 2);
	// A 3x2 block filled across its rows: 10 _ 20 / _ 30 _ reads 10, 20, 30.
	TestEqual(TEXT("in a block, reading order across the row then the next"),
		StepSelection({10, 0, 20, 0, 30}, 20, FIntPoint(3, 2), EAcUiSlotFill::RowMajor, true), 4);
	TestEqual(TEXT("no spells: nothing"), StepSelection({0, 0}, 0, Row, EAcUiSlotFill::ColumnMajor, true), INDEX_NONE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarCellsPutTest, "Mattekar.UI.ActionBar.SpellCells.Put",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarCellsPutTest::RunTest(const FString&)
{
	const auto Check = [this](const TCHAR* What, const TArray<int32>& Cells, int32 SpellId, int32 Cell, bool bGaps, const TCHAR* Expected)
	{
		AcSpellBarCells::FPut Put;
		const bool bPut = AcSpellBarCells::Put(Cells, SpellId, Cell, bGaps, Put);
		TestEqual(What, bPut ? FString::Printf(TEXT("%s, for %d"), *AcSpellBarCellsTests::Show(Put.Edit.Cells), Put.ReplacedId)
			: FString(TEXT("no")), FString(Expected));
	};
	Check(TEXT("a new spell takes a used key, the rest stay"), {10, 20, 30}, 50, 1, false, TEXT("10 50 30, for 20"));
	Check(TEXT("one of the tab trades places"), {10, 20, 30}, 30, 0, false, TEXT("30 20 10, for 10"));
	Check(TEXT("on its own key nothing changes"), {10, 20, 30}, 20, 1, false, TEXT("no"));
	Check(TEXT("the next free key"), {10, 20}, 50, 2, false, TEXT("10 20 50, for 0"));
	Check(TEXT("not past it, as the dense bar has no gaps"), {10, 20}, 50, 3, false, TEXT("no"));
	Check(TEXT("nor one of the tab onto it"), {10, 20}, 10, 2, false, TEXT("no"));
	Check(TEXT("a split bar has them"), {10, 20}, 50, 4, true, TEXT("10 20 _ _ 50, for 0"));
	Check(TEXT("and its gaps stay on a trade"), {10, 0, 20}, 20, 0, true, TEXT("20 _ 10, for 10"));
	return true;
}

#endif
