// #2590 PR5: gaps between spells in the split view. A window shows its tab as cells (AcSpellBarCells: the spells and the
// gaps the player left, from UAcSpellBarWindows), each slot in its cell and an empty well in each gap. A spell dropped
// into a gap (or a well past the last spell) takes that cell, one dropped on a spell's edge is inserted there; a drop
// that keeps the server's order changes the cells alone, one that changes it sends a PLACE_IN_TAB. A slot key casts the
// spell in its cell, so a gap casts nothing; the spell arrows skip gaps.

#include "AcActionBar.h"

#include "AcActionBarDomain.h"
#include "AcActionBarMetrics.h"
#include "AcActionBarSlotWidget.h"
#include "AcActionBarSpellDrop.h"
#include "AcInputActionCatalog.h"
#include "AcLayoutProfileStore.h"
#include "AcSpellBarCells.h"
#include "AcSpellBarWindows.h"
#include "AcSpellDragOperation.h"
#include "AcUiModel.h"
#include "AcUiSlotGrid.h"
#include "Components/CanvasPanel.h"
#include "Kit/AcUiItemSlot.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static bool AcIsSplitSpellBar(const FAcUiActionBarState& Bar)
{
	return Bar.bValid && Bar.bSpellsValid && Bar.Presentation == EAcUiActionBarPresentation::Spell &&
		Bar.Tabs.IsValidIndex(Bar.ActiveTab);
}

/** Drag is a spell from another split window's tab than Tab (it moves out of that tab). */
static bool AcIsFromOtherTab(const UAcSpellDragOperation& Drag, int32 Tab)
{
	return Drag.Source == EAcSpellDragSource::ActionBar && Drag.SourceTab != Tab &&
		!UAcSpellBarWindows::TabId(Drag.SourceTab).IsEmpty();
}

void UAcActionBarWidget::SyncShownCells()
{
	ShownCells.Reset();
	bShownCellsValid = false;
	const UAcSpellBarWindows* Windows = GetSpellBarWindows();
	if (Windows != nullptr && SplitView.Tabs.IsValidIndex(SplitView.ActiveTab))
	{
		bShownCellsValid = Windows->GetTabCells(SplitView.ActiveTab, SplitView.Tabs[SplitView.ActiveTab], ShownCells);
	}
}

void UAcActionBarWidget::ApplySlotCells(const FAcUiActionBarTab& Tab)
{
	const bool bCells = bSplitViewShown && bShownCellsValid;
	SlotCells.SetNum(Tab.Spells.Num());
	for (int32 Index = 0; Index < Tab.Spells.Num(); ++Index)
	{
		const int32 Cell = bCells ? ShownCells.IndexOfByKey(static_cast<int32>(Tab.Spells[Index].SpellId)) : INDEX_NONE;
		SlotCells[Index] = Cell != INDEX_NONE ? Cell : Index;
		if (SlotWidgets.IsValidIndex(Index) && SlotWidgets[Index] != nullptr)
		{
			SlotWidgets[Index]->SetHotkeyLabel(GetCellKeyLabel(SlotCells[Index]));
		}
	}
}

int32 UAcActionBarWidget::GetFilledCellCount() const
{
	return bSplitViewShown && bShownCellsValid ? FMath::Max(ShownCells.Num(), SlotWidgets.Num()) : SlotWidgets.Num();
}

bool UAcActionBarWidget::GetSpellCellDropAt(const FVector2D& ScreenPosition, int32& OutCell, bool& bOutIntoGap) const
{
	OutCell = INDEX_NONE;
	bOutIntoGap = false;
	if (!bSplitViewShown || !bShownCellsValid || SpellSlots == nullptr || AppliedLayout.Shape == FIntPoint::ZeroValue)
	{
		return false;
	}
	// The grid's own space, which follows the scroll (as GetSpellInsertIndexAt reads it).
	const FVector2D Local = FVector2D(SpellSlots->GetCachedGeometry().AbsoluteToLocal(ScreenPosition));
	const EAcUiSlotFill Fill = AppliedLayout.bVertical ? EAcUiSlotFill::RowMajor : EAcUiSlotFill::ColumnMajor;
	const double Pitch = AcActionBarMetrics::SlotSize;
	const int32 Under = AcUiSlotGrid::FindCellIndex(Local, Pitch, AppliedLayout.Shape, Fill);
	const int32 Edge = AcUiSlotGrid::FindInsertIndex(Local, Pitch, AppliedLayout.Shape, Fill, ShownCells.Num());
	const AcSpellBarCells::FDrop Drop = AcSpellBarCells::DropAt(ShownCells, Under, Edge);
	OutCell = Drop.Cell;
	bOutIntoGap = Drop.bIntoGap;
	return OutCell != INDEX_NONE;
}

EAcUiItemSlotDrop UAcActionBarWidget::ResolveCellDrop(const UAcSpellDragOperation& Drag, int32 Cell, bool bIntoGap,
	TArray<int32>& OutCells, int32& OutPosition, bool& bOutOrderChanged) const
{
	OutCells.Reset();
	OutPosition = INDEX_NONE;
	bOutOrderChanged = false;
	if (Drag.SpellId <= 0)
	{
		return EAcUiItemSlotDrop::None;
	}
	// A tab whose spells are not all shown has no cells: a drop there would guess, so it is refused.
	if (!bSplitViewShown || !AcIsSplitSpellBar(SplitView) || !bShownCellsValid || SplitView.bTruncated ||
		Drag.SpellId > AcLayoutProfileFormat::MaxSpellTabSpellId)
	{
		return EAcUiItemSlotDrop::Reject;
	}
	const int32 SpellId = static_cast<int32>(Drag.SpellId);
	// A spell from another window's tab that this tab already holds would be refused by the game (ALREADY_IN_TAB).
	if (AcIsFromOtherTab(Drag, SplitView.ActiveTab) && ShownCells.Contains(SpellId))
	{
		return EAcUiItemSlotDrop::Reject;
	}
	AcSpellBarCells::FEdit Edit;
	if (!AcSpellBarCells::ApplyDrop(ShownCells, SpellId, AcSpellBarCells::FDrop{Cell, bIntoGap}, Edit))
	{
		return EAcUiItemSlotDrop::None;
	}
	OutCells = MoveTemp(Edit.Cells);
	OutPosition = Edit.Position;
	bOutOrderChanged = Edit.bOrderChanged;
	const UAcSpellBarWindows* Windows = GetSpellBarWindows();
	const bool bBlocked = ActionBarDomain == nullptr || Windows == nullptr || ActionBarDomain->IsFavoriteEditPending() ||
		Windows->IsDispatchPending();
	if (bBlocked || ActionBarDomain->GetSpellLearnedState(Drag.SpellId) == 0)
	{
		return EAcUiItemSlotDrop::Reject;
	}
	return EAcUiItemSlotDrop::Accept;
}

EAcUiItemSlotDrop UAcActionBarWidget::GetSpellCellDropVerdict(const UAcSpellDragOperation& Drag, int32 Cell,
	bool bIntoGap) const
{
	TArray<int32> Cells;
	int32 Position = INDEX_NONE;
	bool bOrderChanged = false;
	return ResolveCellDrop(Drag, Cell, bIntoGap, Cells, Position, bOrderChanged);
}

void UAcActionBarWidget::PreviewSpellCellDrop(const UAcSpellDragOperation* Drag, int32 Cell, bool bIntoGap)
{
	const EAcUiItemSlotDrop Verdict = Drag != nullptr && Cell != INDEX_NONE
		? GetSpellCellDropVerdict(*Drag, Cell, bIntoGap) : EAcUiItemSlotDrop::None;
	const int32 GapCell = Verdict != EAcUiItemSlotDrop::None && bIntoGap ? Cell : INDEX_NONE;
	// Into a gap: its well shows the verdict; at a spell's edge: the bar's insertion marker.
	if (ShownGapCell != INDEX_NONE && ShownGapCell != GapCell)
	{
		const int32 Old = WellCells.IndexOfByKey(ShownGapCell);
		if (EmptyWells.IsValidIndex(Old) && EmptyWells[Old] != nullptr)
		{
			EmptyWells[Old]->SetDropFeedback(EAcUiItemSlotDrop::None);
		}
	}
	ShownGapCell = GapCell;
	if (GapCell != INDEX_NONE)
	{
		const int32 Well = WellCells.IndexOfByKey(GapCell);
		if (EmptyWells.IsValidIndex(Well) && EmptyWells[Well] != nullptr)
		{
			EmptyWells[Well]->SetDropFeedback(Verdict);
		}
	}
	ShownInsertIndex = Verdict != EAcUiItemSlotDrop::None && !bIntoGap ? Cell : INDEX_NONE;
	ShownInsertVerdict = Verdict;
	PlaceInsertMarker();
}

EAcUiItemSlotDrop UAcActionBarWidget::DeliverSpellCellDrop(UAcSpellDragOperation& Drag, int32 Cell, bool bIntoGap)
{
	TArray<int32> Cells;
	int32 Position = INDEX_NONE;
	bool bOrderChanged = false;
	EAcUiItemSlotDrop Verdict = ResolveCellDrop(Drag, Cell, bIntoGap, Cells, Position, bOrderChanged);
	UAcSpellBarWindows* Windows = GetSpellBarWindows();
	const int32 Tab = SplitView.ActiveTab;
	const bool bFromOtherTab = AcIsFromOtherTab(Drag, Tab);
	if (Verdict == EAcUiItemSlotDrop::Accept)
	{
		bool bDone = false;
		if (!bOrderChanged)
		{
			// A slide into a gap: the server's order stands, so only the cells change (nothing is sent).
			bDone = Windows != nullptr && Windows->SetTabCells(Tab, MoveTemp(Cells));
		}
		else if (Windows != nullptr)
		{
			// The server's order changes: one v133 PLACE_IN_TAB (out of its source tab for another window's spell), the
			// cells waiting for its answer.
			bDone = bFromOtherTab ? Windows->MoveSpellBetweenTabs(Drag.SourceTab, Tab, Drag.SpellId, Position, MoveTemp(Cells))
				: Windows->PlaceOnTab(Tab, Drag.SpellId, Position, MoveTemp(Cells));
		}
		if (!bDone)
		{
			Verdict = EAcUiItemSlotDrop::Reject;
		}
	}
	if (Verdict == EAcUiItemSlotDrop::Reject && ActionBarDomain != nullptr)
	{
		const bool bPending = ActionBarDomain->IsFavoriteEditPending() || (Windows != nullptr && Windows->IsDispatchPending());
		const bool bDuplicate = bFromOtherTab && Drag.SpellId <= AcLayoutProfileFormat::MaxSpellTabSpellId &&
			ShownCells.Contains(static_cast<int32>(Drag.SpellId));
		ActionBarDomain->PostFavoriteRefusal(bDuplicate
			? AcActionBarSpellTabDropFeedback(AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB, false)
			: AcActionBarSpellDropRefusal(SplitView, bPending, ActionBarDomain->GetSpellLearnedState(Drag.SpellId)));
	}
	return Verdict;
}

int32 UAcActionBarWidget::FindKeySlot(int32 KeyIndex) const
{
	if (bSplitViewShown && bShownCellsValid)
	{
		// The key casts the spell in its cell: a gap, or a cell past the last spell, casts nothing.
		return ShownCells.IsValidIndex(KeyIndex) && ShownCells[KeyIndex] != 0 ? SlotCells.IndexOfByKey(KeyIndex) : INDEX_NONE;
	}
	return KeyIndex;
}

void UAcActionBarWidget::CastKeySlot(int32 KeyIndex)
{
	const int32 SlotIndex = FindKeySlot(KeyIndex);
	if (SlotIndex != INDEX_NONE)
	{
		CastSlot(SlotIndex);
	}
}

//~ #2590 PR6: the slot keys' labels, the cast-selected key and the window last used

FText UAcActionBarWidget::GetCellKeyLabel(int32 Cell) const
{
	// The spell bar's action bar keys cast its cells too (the shown tab's): theirs first where one is bound.
	if (!bSpellBarWindow && HotkeyLabels.IsValidIndex(Cell) && !HotkeyLabels[Cell].IsEmpty())
	{
		return HotkeyLabels[Cell];
	}
	if (SlotLabelTab < 0 || SlotLabelTab >= AcInputActionCatalog::SpellBarSlotKeyTabs || Cell < 0 ||
		Cell >= AcInputActionCatalog::SpellBarSlotKeysPerTab)
	{
		return FText::GetEmpty();
	}
	const int32 Index = SlotLabelTab * AcInputActionCatalog::SpellBarSlotKeysPerTab + Cell;
	return SlotKeyLabels.IsValidIndex(Index) ? SlotKeyLabels[Index] : FText::GetEmpty();
}

void UAcActionBarWidget::SetSlotKeyLabels(const TArray<FText>& Labels)
{
	SlotKeyLabels = Labels;
	for (int32 Index = 0; Index < SlotWidgets.Num(); ++Index)
	{
		if (SlotWidgets[Index] != nullptr)
		{
			SlotWidgets[Index]->SetHotkeyLabel(GetCellKeyLabel(GetSlotCell(Index)));
		}
	}
}

bool UAcActionBarWidget::CastSelectedSpell()
{
	if (IsSplitView())
	{
		if (!bSplitViewShown)
		{
			RefreshSplitView();
		}
		if (IsEndowmentShown() && SplitView.Endowment.IsSelectedOn(SplitView.ActiveTab))
		{
			// #3209: the shown tab's selection is the endowment.
			return CastEndowment();
		}
		UAcSpellBarWindows* Windows = GetSpellBarWindows();
		const FAcUiActionBarTab* Tab = SplitView.Tabs.IsValidIndex(SplitView.ActiveTab)
			? &SplitView.Tabs[SplitView.ActiveTab] : nullptr;
		const int64 Selected = Tab != nullptr ? Tab->SelectedSpellId : 0;
		const bool bOnTab = Tab != nullptr && Selected > 0 &&
			Tab->Spells.ContainsByPredicate([Selected](const FAcUiActionBarSpell& Spell) { return Spell.SpellId == Selected; });
		return bOnTab && Windows != nullptr && Windows->CastOnTab(SplitView.ActiveTab, Selected);
	}
	const FAcUiActionBarState* Bar = GetShownBar();
	if (ActionBarDomain == nullptr || Bar == nullptr || !AcIsSplitSpellBar(*Bar))
	{
		return false;
	}
	if (IsEndowmentShown() && Bar->Endowment.IsSelectedOn(Bar->ActiveTab))
	{
		// #3209: the open tab's selection is the endowment.
		return CastEndowment();
	}
	const FAcUiActionBarTab& Tab = Bar->Tabs[Bar->ActiveTab];
	const int64 Selected = Tab.SelectedSpellId;
	const int32 SlotIndex = Selected > 0
		? Tab.Spells.IndexOfByPredicate([Selected](const FAcUiActionBarSpell& Spell) { return Spell.SpellId == Selected; })
		: INDEX_NONE;
	// The open tab's selection, cast as its slot's double-click casts it.
	return SlotIndex != INDEX_NONE && ActionBarDomain->SendFavoriteSpellCast(Selected);
}

void UAcActionBarWidget::NoteSplitWindowUsed()
{
	if (UAcSpellBarWindows* Windows = IsSplitView() ? GetSpellBarWindows() : nullptr)
	{
		Windows->NoteWindowUsed(GetWindowKey());
	}
}
