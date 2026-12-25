#include "AcSpellBarCells.h"

#include "AcLayoutProfileStore.h"

// #2590 PR5: a split spell tab's gaps (AcSpellBarCells.h). Pure: the service (UAcSpellBarWindows) keeps each tab's cells
// and the widget lays them out.

TArray<int32> AcSpellBarCells::SpellsOf(TConstArrayView<int32> Cells)
{
	TArray<int32> Spells;
	Spells.Reserve(Cells.Num());
	for (const int32 Cell : Cells)
	{
		if (Cell != 0)
		{
			Spells.Add(Cell);
		}
	}
	return Spells;
}

bool AcSpellBarCells::HasGap(TConstArrayView<int32> Cells)
{
	int32 Last = Cells.Num() - 1;
	while (Last >= 0 && Cells[Last] == 0)
	{
		--Last;
	}
	for (int32 Index = 0; Index < Last; ++Index)
	{
		if (Cells[Index] == 0)
		{
			return true;
		}
	}
	return false;
}

void AcSpellBarCells::TrimTrailingGaps(TArray<int32>& Cells)
{
	while (!Cells.IsEmpty() && Cells.Last() == 0)
	{
		Cells.Pop(EAllowShrinking::No);
	}
}

TArray<int32> AcSpellBarCells::Merge(TConstArrayView<int32> Cells, TConstArrayView<int32> Order)
{
	// The cells' spells, with where each sits.
	TArray<int32> Held;
	TArray<int32> HeldCell;
	for (int32 Index = 0; Index < Cells.Num(); ++Index)
	{
		if (Cells[Index] != 0)
		{
			Held.Add(Cells[Index]);
			HeldCell.Add(Index);
		}
	}
	const int32 HeldCount = Held.Num();
	const int32 OrderCount = Order.Num();
	// The longest common subsequence of the held spells and the server's order (at most 256 x 256 here): those keep
	// their cells.
	TArray<int32> Table;
	Table.SetNumZeroed((HeldCount + 1) * (OrderCount + 1));
	const auto At = [OrderCount](int32 Row, int32 Column) { return Row * (OrderCount + 1) + Column; };
	for (int32 Row = HeldCount - 1; Row >= 0; --Row)
	{
		for (int32 Column = OrderCount - 1; Column >= 0; --Column)
		{
			Table[At(Row, Column)] = Held[Row] == Order[Column] ? Table[At(Row + 1, Column + 1)] + 1
				: FMath::Max(Table[At(Row + 1, Column)], Table[At(Row, Column + 1)]);
		}
	}
	TArray<bool> Kept;
	Kept.SetNumZeroed(HeldCount);
	for (int32 Row = 0, Column = 0; Row < HeldCount && Column < OrderCount;)
	{
		if (Held[Row] == Order[Column])
		{
			Kept[Row] = true;
			++Row;
			++Column;
		}
		else if (Table[At(Row + 1, Column)] >= Table[At(Row, Column + 1)])
		{
			++Row;
		}
		else
		{
			++Column;
		}
	}
	// A spell gone from the server leaves a gap; one the server holds elsewhere in its order (or a repeat) leaves its
	// cell, which closes.
	TArray<int32> Result;
	Result.Reserve(Cells.Num() + OrderCount);
	int32 HeldIndex = 0;
	for (int32 Index = 0; Index < Cells.Num(); ++Index)
	{
		if (Cells[Index] == 0)
		{
			Result.Add(0);
			continue;
		}
		const bool bKept = Kept[HeldIndex++];
		if (bKept)
		{
			Result.Add(Cells[Index]);
		}
		else if (!Order.Contains(Cells[Index]))
		{
			Result.Add(0);
		}
	}
	// Each server spell not placed goes into the gap right after its predecessor's cell, else a new cell there.
	int32 Previous = INDEX_NONE;
	for (const int32 Spell : Order)
	{
		const int32 Found = Result.IndexOfByKey(Spell);
		if (Found != INDEX_NONE)
		{
			Previous = Found;
			continue;
		}
		const int32 Target = Previous + 1;
		if (Result.IsValidIndex(Target) && Result[Target] == 0)
		{
			Result[Target] = Spell;
		}
		else
		{
			Result.Insert(Spell, Target);
		}
		Previous = Target;
	}
	TrimTrailingGaps(Result);
	if (Result.Num() > AcLayoutProfileFormat::MaxSpellTabCells)
	{
		return TArray<int32>(Order.GetData(), Order.Num());
	}
	return Result;
}

bool AcSpellBarCells::ApplyDrop(TConstArrayView<int32> Cells, int32 SpellId, const FDrop& Drop, FEdit& OutEdit)
{
	if (SpellId <= 0 || Drop.Cell < 0)
	{
		return false;
	}
	TArray<int32> Next(Cells.GetData(), Cells.Num());
	TrimTrailingGaps(Next);
	const TArray<int32> Before = SpellsOf(Next);
	const int32 Old = Next.IndexOfByKey(SpellId);
	int32 Target = Drop.Cell;
	if (Drop.bIntoGap)
	{
		if (Next.IsValidIndex(Target) && Next[Target] != 0)
		{
			return false;
		}
		if (Old != INDEX_NONE)
		{
			Next[Old] = 0;
		}
		if (Target >= Next.Num())
		{
			Next.SetNumZeroed(Target + 1);
		}
		Next[Target] = SpellId;
	}
	else
	{
		Target = FMath::Clamp(Target, 0, Next.Num());
		if (Old != INDEX_NONE)
		{
			Next.RemoveAt(Old);
			if (Old < Target)
			{
				--Target;
			}
		}
		Next.Insert(SpellId, Target);
	}
	TrimTrailingGaps(Next);
	TArray<int32> Current(Cells.GetData(), Cells.Num());
	TrimTrailingGaps(Current);
	if (Next == Current || Next.Num() > AcLayoutProfileFormat::MaxSpellTabCells)
	{
		return false;
	}
	OutEdit.Cells = MoveTemp(Next);
	OutEdit.FinalIndex = 0;
	for (int32 Index = 0; Index < Target; ++Index)
	{
		OutEdit.FinalIndex += OutEdit.Cells[Index] != 0 ? 1 : 0;
	}
	// The request's rule (retail's AddFavorite): a spell the tab holds is lifted first, so one moving later names the
	// place after its final one.
	const int32 OldIndex = Before.IndexOfByKey(SpellId);
	OutEdit.Position = OldIndex != INDEX_NONE && OldIndex < OutEdit.FinalIndex ? OutEdit.FinalIndex + 1 : OutEdit.FinalIndex;
	OutEdit.bOrderChanged = SpellsOf(OutEdit.Cells) != Before;
	return true;
}

bool AcSpellBarCells::Put(TConstArrayView<int32> Cells, int32 SpellId, int32 Cell, bool bGaps, FPut& OutPut)
{
	TArray<int32> Next(Cells.GetData(), Cells.Num());
	TrimTrailingGaps(Next);
	const int32 Old = Next.IndexOfByKey(SpellId);
	const int32 Replaced = Next.IsValidIndex(Cell) ? Next[Cell] : 0;
	if (Replaced == 0)
	{
		const bool bNextFree = Cell == Next.Num() && Old == INDEX_NONE;
		return (bGaps || bNextFree) && ApplyDrop(Next, SpellId, {Cell, true}, OutPut.Edit);
	}
	if (SpellId <= 0 || Old == Cell)
	{
		return false;
	}
	Next[Cell] = SpellId;
	if (Old != INDEX_NONE)
	{
		Next[Old] = Replaced;
	}
	OutPut.ReplacedId = Replaced;
	OutPut.bTrades = Old != INDEX_NONE;
	OutPut.Edit.FinalIndex = SpellsOf(Next).IndexOfByKey(SpellId);
	OutPut.Edit.Position = OutPut.Edit.FinalIndex;
	OutPut.Edit.bOrderChanged = true;
	OutPut.Edit.Cells = MoveTemp(Next);
	return true;
}

int32 AcSpellBarCells::CellOfInsertIndex(TConstArrayView<int32> Cells, int32 InsertIndex)
{
	int32 Seen = 0;
	int32 End = 0;
	for (int32 Index = 0; Index < Cells.Num(); ++Index)
	{
		if (Cells[Index] == 0)
		{
			continue;
		}
		if (Seen == InsertIndex)
		{
			return Index;
		}
		++Seen;
		End = Index + 1;
	}
	return End;
}

AcSpellBarCells::FDrop AcSpellBarCells::DropAt(TConstArrayView<int32> Cells, int32 CellUnder, int32 Boundary)
{
	FDrop Drop;
	if (CellUnder != INDEX_NONE && (CellUnder >= Cells.Num() || Cells[CellUnder] == 0))
	{
		Drop.Cell = CellUnder;
		Drop.bIntoGap = true;
		return Drop;
	}
	Drop.Cell = FMath::Clamp(Boundary, 0, Cells.Num());
	return Drop;
}

int32 AcSpellBarCells::StepSelection(TConstArrayView<int32> Cells, int64 SelectedSpellId, const FIntPoint& Shape,
	EAcUiSlotFill Fill, bool bNext, bool bRightToLeft)
{
	const int32 Count = Cells.Num();
	if (SpellsOf(Cells).IsEmpty())
	{
		return INDEX_NONE;
	}
	int32 Cell = SelectedSpellId > 0 ? Cells.IndexOfByKey(static_cast<int32>(SelectedSpellId)) : INDEX_NONE;
	bool bStepNext = bNext;
	if (Cell == INDEX_NONE)
	{
		// None selected: the first spell in reading order (the first cell, else the next spell after it).
		Cell = AcUiSlotGrid::StepInReadingOrder(INDEX_NONE, Count, Shape, Fill, true, bRightToLeft);
		if (Cells.IsValidIndex(Cell) && Cells[Cell] != 0)
		{
			return Cell;
		}
		bStepNext = true;
	}
	for (int32 Guard = 0; Guard < Count; ++Guard)
	{
		Cell = AcUiSlotGrid::StepInReadingOrder(Cell, Count, Shape, Fill, bStepNext, bRightToLeft);
		if (Cells.IsValidIndex(Cell) && Cells[Cell] != 0)
		{
			return Cell;
		}
	}
	return INDEX_NONE;
}
