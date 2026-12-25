#pragma once

#include "AcUiSlotGrid.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/IntPoint.h"

/**
 * #2590 PR5: a split spell tab's cells, pure. A tab's cells are its slots in fill order, each a spell id or 0 for a gap
 * the player left (the profile's `spellTabs[].cells`); read with the gaps skipped they are the server's order for the
 * tab. The server owns the order: every change to it, from here or elsewhere, is reconciled into the cells by Merge;
 * a drop that changes it asks the server (PLACE / PLACE_IN_TAB) and keeps the cells it would make until the answer.
 */
namespace AcSpellBarCells
{
	/** Where a drop lands: into cell Cell (a gap, or a well past the last cell), or before cell Cell (a spell's edge). */
	struct FDrop
	{
		int32 Cell = INDEX_NONE;
		bool bIntoGap = false;
	};

	/** What a drop does to a tab's cells. */
	struct FEdit
	{
		/** The tab's cells after it. */
		TArray<int32> Cells;
		/** The spell's index in the server's order after it (the spells before its cell). */
		int32 FinalIndex = INDEX_NONE;
		/**
		 * The position a PLACE / PLACE_IN_TAB request names to land it there: insert before Position of the tab as it
		 * holds it now, where a spell the tab already holds is lifted first (so one moving later names FinalIndex + 1).
		 */
		int32 Position = INDEX_NONE;
		/** The server's order changes (else the drop is the cells' alone and nothing is sent). */
		bool bOrderChanged = false;
	};

	/** The spells in Cells, gaps skipped: the server order the cells say. */
	TArray<int32> SpellsOf(TConstArrayView<int32> Cells);
	/** Cells holds a gap before its last spell. */
	bool HasGap(TConstArrayView<int32> Cells);
	/** Gaps after the last spell are no cells at all (the grid's wells show the room there). */
	void TrimTrailingGaps(TArray<int32>& Cells);

	/**
	 * Cells reconciled with the server's order Order, moving as little as it can: the longest run of Cells' spells
	 * already in Order's order keeps its cells; a spell no longer on the server leaves a gap; a spell the server moved
	 * elsewhere in the tab leaves its cell (it closes) and, as a new spell does, goes into the gap right after the cell
	 * of its predecessor in Order (the tab's start for the first), or in a new cell there when there is no gap. Cells
	 * from another character, or stale ones, reconcile the same way. The result read with its gaps skipped is Order;
	 * when it would hold more than the profile's MaxSpellTabCells, it is Order itself (no gaps).
	 */
	TArray<int32> Merge(TConstArrayView<int32> Cells, TConstArrayView<int32> Order);

	/**
	 * Drop SpellId on Cells at Drop. Into a gap (or a well past the end): the spell takes that cell, and its old cell (a
	 * spell the tab holds moves) becomes a gap. Before a cell: the spell is inserted there as a list insert, its old cell
	 * closing, so a tab without gaps behaves as the dense bar does. False when it changes nothing, the cell is not a gap,
	 * or the cells would exceed MaxSpellTabCells.
	 */
	bool ApplyDrop(TConstArrayView<int32> Cells, int32 SpellId, const FDrop& Drop, FEdit& OutEdit);

	/** A spell put on the key of one cell (#9506). */
	struct FPut
	{
		FEdit Edit;
		/** The spell whose place it takes; 0 into a gap or past the end, where Edit.Position says where it goes. */
		int32 ReplacedId = 0;
		/** The tab held it already, once as ever: it and the replaced one trade places, else that one leaves the tab. */
		bool bTrades = false;
	};

	/**
	 * Put SpellId on the key of cell Cell, every other spell keeping its own. Without gaps (bGaps, the dense bar) a new
	 * spell also goes on the next free key, and no further. False when it is there already or can't go there.
	 */
	bool Put(TConstArrayView<int32> Cells, int32 SpellId, int32 Cell, bool bGaps, FPut& OutPut);

	/** The cell boundary a dense insert index (before the InsertIndex-th spell; past the last appends) names. */
	int32 CellOfInsertIndex(TConstArrayView<int32> Cells, int32 InsertIndex);

	/**
	 * The drop a pointer makes over cell CellUnder (INDEX_NONE: none) whose insert edge is Boundary (the cell boundary
	 * the pointer's half names): into the cell when it is a gap or past the last cell, else before Boundary.
	 */
	FDrop DropAt(TConstArrayView<int32> Cells, int32 CellUnder, int32 Boundary);

	/**
	 * #2588 over cells: the cell of the spell a previous / next step from the spell SelectedSpellId lands on, in reading
	 * order (AcUiSlotGrid::StepInReadingOrder over every cell), gaps skipped, wrapping; with none selected (or not in
	 * the cells) the first spell in reading order. INDEX_NONE when the cells hold no spell.
	 */
	int32 StepSelection(TConstArrayView<int32> Cells, int64 SelectedSpellId, const FIntPoint& Shape, EAcUiSlotFill Fill,
		bool bNext, bool bRightToLeft = false);
}
