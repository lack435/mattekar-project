#include "AcSpellBarWindows.h"

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcActionBarSpellDrop.h"
#include "AcBridgeLog.h"
#include "AcSpellBarCells.h"
#include "AcUiModel.h"
#include "HAL/PlatformTime.h"

// #2590 PR5: gaps between spells in Split mode. Each tab keeps its cells (AcSpellBarCells: spell ids in fill order, 0 a
// gap the player left), saved in the profile's `spellTabs[].cells` while the tab has a gap. The server owns the order:
// whenever a tab's order changes (here or elsewhere) its cells are merged with it, so a spell removed elsewhere leaves a
// gap; a drop that changes the order asks the server (PLACE_IN_TAB) and its cells wait for the answer: APPLIED keeps
// them, anything else drops them. A slide into a gap that keeps the order is the cells' alone and sends nothing.

/** Tab's spells as the server orders them, when the bar shows them all and each fits a cell (0-65535). */
static bool AcReadTabOrder(const FAcUiActionBarTab& ServerTab, TArray<int32>& OutOrder)
{
	OutOrder.Reset();
	if (ServerTab.SourceCount != ServerTab.Spells.Num())
	{
		return false;
	}
	for (const FAcUiActionBarSpell& Spell : ServerTab.Spells)
	{
		if (Spell.SpellId <= 0 || Spell.SpellId > AcLayoutProfileFormat::MaxSpellTabSpellId)
		{
			return false;
		}
		OutOrder.Add(static_cast<int32>(Spell.SpellId));
	}
	return true;
}

bool UAcSpellBarWindows::GetTabCells(int32 Tab, const FAcUiActionBarTab& ServerTab, TArray<int32>& OutCells) const
{
	OutCells.Reset();
	TArray<int32> Order;
	if (!bSplit || TabId(Tab).IsEmpty() || !AcReadTabOrder(ServerTab, Order))
	{
		return false;
	}
	// A drop's cells while its request waits, once the bar shows the order they say; until then the tab's own, so the
	// window moves when the game does, as the dense bar does.
	const bool bPendingShown = PendingCellsTab == Tab && AcSpellBarCells::SpellsOf(PendingCells) == Order;
	const TArray<int32>* Base = bPendingShown ? &PendingCells : TabCells.Find(Tab);
	OutCells = AcSpellBarCells::Merge(Base != nullptr ? *Base : TArray<int32>(), Order);
	return true;
}

void UAcSpellBarWindows::ReconcileCells(const FAcUiActionBarState& Bar)
{
	if (!bSplit || !Bar.bValid || !Bar.bSpellsValid)
	{
		return;
	}
	if (PendingCellsTab != INDEX_NONE && ExpectedCellsUntil > 0.0 && Bar.Tabs.IsValidIndex(PendingCellsTab))
	{
		TArray<int32> Order;
		const bool bShown = AcReadTabOrder(Bar.Tabs[PendingCellsTab], Order) && AcSpellBarCells::SpellsOf(PendingCells) == Order;
		if (bShown || FPlatformTime::Seconds() >= ExpectedCellsUntil)
		{
			SettlePendingCells(PendingCellsTab, bShown);
		}
	}
	bool bChanged = false;
	for (int32 Tab = 0; Tab < FMath::Min(Bar.Tabs.Num(), AcLayoutProfileFormat::MaxSpellTabs); ++Tab)
	{
		TArray<int32> Order;
		if (!AcReadTabOrder(Bar.Tabs[Tab], Order))
		{
			continue;
		}
		const TArray<int32>* Seen = SeenOrders.Find(Tab);
		if (Seen != nullptr && *Seen == Order)
		{
			continue;
		}
		TArray<int32>& Held = TabCells.FindOrAdd(Tab);
		TArray<int32> Merged = AcSpellBarCells::Merge(Held, Order);
		if (Merged != Held)
		{
			UE_LOG(LogAcUi, Verbose, TEXT("Spell bar: tab %d's cells follow its server order (%d spells)"), Tab + 1,
				Order.Num());
			Held = MoveTemp(Merged);
			bChanged = true;
		}
		SeenOrders.Add(Tab, MoveTemp(Order));
	}
	if (bChanged)
	{
		RecordCells();
		NotifyWindows();
	}
}

bool UAcSpellBarWindows::SetTabCells(int32 Tab, TArray<int32> Cells)
{
	if (!bSplit || TabId(Tab).IsEmpty() || PendingCellsTab == Tab)
	{
		return false;
	}
	AcSpellBarCells::TrimTrailingGaps(Cells);
	TabCells.Add(Tab, MoveTemp(Cells));
	RecordCells();
	NotifyWindows();
	return true;
}

void UAcSpellBarWindows::ReadCellsFromProfile()
{
	TabCells.Reset();
	SeenOrders.Reset();
	// Another profile (a reset, revert or copy) owns the cells now: a drop's cells still waiting were the old profile's,
	// so its answer keeps nothing and the server's order reconciles against the cells read here.
	PendingCellsTab = INDEX_NONE;
	PendingCells.Reset();
	for (const TPair<FString, FAcLayoutSpellTab>& Held : ProfileTabs)
	{
		const int32 Tab = TabIndex(Held.Key);
		if (Tab != INDEX_NONE && Held.Value.bHasCells)
		{
			TArray<int32> Cells = Held.Value.Cells;
			AcSpellBarCells::TrimTrailingGaps(Cells);
			TabCells.Add(Tab, MoveTemp(Cells));
		}
	}
}

void UAcSpellBarWindows::ExpectTabCells(int32 Tab, TArray<int32> Cells)
{
	if (bSplit && !TabId(Tab).IsEmpty())
	{
		SetPendingCells(Tab, MoveTemp(Cells));
		ExpectedCellsUntil = FPlatformTime::Seconds() + FAcSpellFavoriteEditTracker::TimeoutSeconds;
	}
}

void UAcSpellBarWindows::SetPendingCells(int32 Tab, TArray<int32> Cells)
{
	ExpectedCellsUntil = 0.0;
	PendingCellsTab = Cells.IsEmpty() ? INDEX_NONE : Tab;
	PendingCells = MoveTemp(Cells);
	if (PendingCellsTab != INDEX_NONE)
	{
		NotifyWindows();
	}
}

void UAcSpellBarWindows::SettlePendingCells(int32 Tab, bool bApplied)
{
	if (PendingCellsTab == INDEX_NONE || PendingCellsTab != Tab)
	{
		return;
	}
	TArray<int32> Cells = MoveTemp(PendingCells);
	PendingCells.Reset();
	PendingCellsTab = INDEX_NONE;
	if (bApplied)
	{
		// The server took the order these cells say: they are the tab's now (a bar still showing the old order merges
		// back to it on the window until its next snapshot, and then shows these).
		AcSpellBarCells::TrimTrailingGaps(Cells);
		TabCells.Add(Tab, MoveTemp(Cells));
		RecordCells();
	}
	NotifyWindows();
}

void UAcSpellBarWindows::RecordCells()
{
	bool bDiffers = false;
	for (int32 Tab = 0; Tab < AcLayoutProfileFormat::MaxSpellTabs; ++Tab)
	{
		const TArray<int32>* Held = TabCells.Find(Tab);
		const bool bGaps = Held != nullptr && AcSpellBarCells::HasGap(*Held);
		const FString Id = TabId(Tab);
		const FAcLayoutSpellTab* Saved = ProfileTabs.Find(Id);
		const bool bSaved = Saved != nullptr && Saved->bHasCells;
		if (bGaps == bSaved && (!bGaps || Saved->Cells == *Held))
		{
			continue;
		}
		// Written only while the tab has a gap: a tab without one is the server's order, nothing to keep.
		FAcLayoutSpellTab& Entry = ProfileTabs.FindOrAdd(Id);
		Entry.Tab = Tab + 1;
		Entry.bHasCells = bGaps;
		Entry.Cells = bGaps ? *Held : TArray<int32>();
		bDiffers = true;
	}
	if (bDiffers)
	{
		RecordTabs();
	}
}
