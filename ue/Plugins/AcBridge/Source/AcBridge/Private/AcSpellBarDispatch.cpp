#include "AcSpellBarWindows.h"

#include "AcActionBarDomain.h"
#include "AcBridgeLog.h"
#include "AcUiModel.h"
#include "HAL/PlatformTime.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #2590 PR3: the split spell bar's dispatch. Each window shows a tab of its own, but retail casts and edits only on
// its open tab, so a cast, selection or edit on another tab is sequenced: the tab switch (v116, the spell-tab keys'
// own path), then, once it answered APPLIED or UNCHANGED and the bar shows that tab open, the request itself (the
// favorite cast v34, a selection, or a REMOVE), through the domain's one request in flight. A switch that is
// refused, or an open tab that moves before the request goes, ends the sequence with nothing sent (fail closed).
// A place, or a move between tabs, needs no switch: v133's PLACE_IN_TAB acts on any tab, the move's removal from
// its source in the same request (PR4).

#define LOCTEXT_NAMESPACE "MattekarSpellBar"

/** How long a step waits for the bar to show the tab its switch opened. */
static constexpr double GAcSpellBarSnapshotWait = 1.0;

static bool AcIsSpellBarShown(const FAcUiActionBarState* Bar)
{
	return Bar != nullptr && Bar->bValid && Bar->bSpellsValid && Bar->Presentation == EAcUiActionBarPresentation::Spell &&
		Bar->Tabs.IsValidIndex(Bar->ActiveTab);
}

bool UAcSpellBarWindows::CastOnTab(int32 Tab, int64 SpellId)
{
	return SpellId > 0 && Enqueue(EStep::Cast, Tab, SpellId, 0);
}

bool UAcSpellBarWindows::SelectOnTab(int32 Tab, int64 SpellId)
{
	return SpellId > 0 && Enqueue(EStep::Select, Tab, SpellId, 0);
}

bool UAcSpellBarWindows::SelectEndowmentOnTab(int32 Tab)
{
	return Enqueue(EStep::SelectEndowment, Tab, 0, 0);
}

bool UAcSpellBarWindows::PlaceOnTab(int32 Tab, int64 SpellId, int32 Position, TArray<int32> Cells)
{
	if (!bSplit || Domain == nullptr || SpellId <= 0 || TabId(Tab).IsEmpty() || !Steps.IsEmpty())
	{
		return false;
	}
	// #2590 PR5: the drop's cells wait for the answer (set before the request goes: it may settle this frame).
	SetPendingCells(Tab, MoveTemp(Cells));
	Steps.Add(FStep{EStep::PlaceInTab, Tab, SpellId, Position, INDEX_NONE});
	StartDispatch();
	return true;
}

bool UAcSpellBarWindows::AppendToTab(int32 Tab, int64 SpellId)
{
	if (!bSplit || Domain == nullptr || SpellId <= 0 || TabId(Tab).IsEmpty() || !Steps.IsEmpty())
	{
		return false;
	}
	Steps.Add(FStep{EStep::Append, Tab, SpellId, 0});
	StartDispatch();
	return true;
}

bool UAcSpellBarWindows::RemoveFromTab(int32 Tab, int64 SpellId)
{
	return SpellId > 0 && Enqueue(EStep::Remove, Tab, SpellId, 0);
}

bool UAcSpellBarWindows::MoveSpellBetweenTabs(int32 FromTab, int32 ToTab, int64 SpellId, int32 Position,
	TArray<int32> Cells)
{
	if (!bSplit || Domain == nullptr || SpellId <= 0 || FromTab == ToTab || TabId(FromTab).IsEmpty() ||
		TabId(ToTab).IsEmpty() || !Steps.IsEmpty())
	{
		return false;
	}
	// One request (v133): the bridge takes it off FromTab and places it on ToTab in the same client frame. Its cell on
	// FromTab becomes a gap when the bar shows it gone (the merge).
	SetPendingCells(ToTab, MoveTemp(Cells));
	Steps.Add(FStep{EStep::PlaceInTab, ToTab, SpellId, Position, FromTab});
	StartDispatch();
	return true;
}

bool UAcSpellBarWindows::CastSlotKey(int32 Tab, int32 Slot)
{
	const FAcUiActionBarState* Bar = Domain != nullptr ? Domain->GetActionBarState() : nullptr;
	if (!AcIsSpellBarShown(Bar) || !Bar->Tabs.IsValidIndex(Tab) || Slot < 0)
	{
		return false;
	}
	const FAcUiActionBarTab& ServerTab = Bar->Tabs[Tab];
	int64 SpellId = 0;
	TArray<int32> Cells;
	if (bSplit && GetTabCells(Tab, ServerTab, Cells))
	{
		// The spell in that cell: a gap (0), or a cell past the last spell, casts nothing.
		SpellId = Cells.IsValidIndex(Slot) ? Cells[Slot] : 0;
	}
	else if (ServerTab.Spells.IsValidIndex(Slot))
	{
		// Single mode (and a tab without cells): retail's dense order.
		SpellId = ServerTab.Spells[Slot].SpellId;
	}
	if (SpellId <= 0)
	{
		return false;
	}
	return Enqueue(EStep::Cast, Tab, SpellId, 0, !bSplit);
}

FString UAcSpellBarWindows::GetLastUsedWindow() const
{
	return bSplit && Mains.Contains(LastUsedWindow) ? LastUsedWindow : FString();
}

bool UAcSpellBarWindows::Enqueue(EStep Kind, int32 Tab, int64 SpellId, int32 Position, bool bSingleMode)
{
	if ((!bSplit && !bSingleMode) || Domain == nullptr || TabId(Tab).IsEmpty())
	{
		return false;
	}
	if (!Steps.IsEmpty())
	{
		// A double-click is a click (a selection) and then a cast: the cast takes the place of a selection on the same
		// tab still waiting for its tab, as a newer click does (#3209: the endowment's too). Anything else waits for the
		// running sequence.
		FStep& Last = Steps.Last();
		const bool bSelection = Kind == EStep::Select || Kind == EStep::SelectEndowment;
		const bool bLastSelection = Last.Kind == EStep::Select || Last.Kind == EStep::SelectEndowment;
		if ((Kind == EStep::Cast || bSelection) && bLastSelection && Last.Tab == Tab)
		{
			Last = FStep{Kind, Tab, SpellId, Position};
			return true;
		}
		return false;
	}
	// The step acts on the open tab: the switch comes first (nothing is sent when that tab is open already).
	Steps.Add(FStep{EStep::SelectTab, Tab, 0, 0});
	Steps.Add(FStep{Kind, Tab, SpellId, Position});
	StartDispatch();
	return true;
}

void UAcSpellBarWindows::StartDispatch()
{
	SequenceStartedAt = FPlatformTime::Seconds();
	bSequenceSwitched = false;
	bSequenceSplit = ReadSplitMode();
	// Nothing waits: a step on the open tab goes now, as Single mode's would.
	TickDispatch(SequenceStartedAt);
}

void UAcSpellBarWindows::TickDispatch(double Now)
{
	if (!Steps.IsEmpty() && ReadSplitMode() != bSequenceSplit)
	{
		// The mode changed (read here, before the windows' tick sees it): nothing queued in the other mode goes.
		FailDispatch(FText::GetEmpty());
		return;
	}
	// A sequence is a handful of steps; each that finishes lets the next go in the same frame.
	for (int32 Guard = 0; Guard < 8 && !Steps.IsEmpty(); ++Guard)
	{
		if (!AdvanceStep(Now))
		{
			return;
		}
	}
}

void UAcSpellBarWindows::FailDispatch(const FText& Text)
{
	UE_LOG(LogAcUi, Display, TEXT("Spell bar: a split sequence ended with %d step(s) unsent"), Steps.Num());
	Steps.Reset();
	SentSeq = 0u;
	// #2590 PR5: a drop's cells go with the request that failed.
	if (PendingCellsTab != INDEX_NONE)
	{
		SettlePendingCells(PendingCellsTab, false);
	}
	if (Domain != nullptr && !Text.IsEmpty())
	{
		Domain->PostFavoriteRefusal(Text);
	}
}

bool UAcSpellBarWindows::NoteSent()
{
	SentSeq = Domain->GetPendingRequestSeq();
	if (SentSeq != 0u)
	{
		return false;
	}
	// The native session has it, and answers only through the bar: a drop's cells wait for the order they say.
	if (PendingCellsTab != INDEX_NONE)
	{
		ExpectedCellsUntil = FPlatformTime::Seconds() + FAcSpellFavoriteEditTracker::TimeoutSeconds;
	}
	Steps.RemoveAt(0);
	return true;
}

bool UAcSpellBarWindows::AdvanceStep(double Now)
{
	const FStep Step = Steps[0];
	if (SentSeq != 0u)
	{
		if (Domain->GetPendingRequestSeq() == SentSeq)
		{
			return false;
		}
		// It settled: the domain posted what a refusal or no answer means, so a failure here says nothing more.
		const uint32 Result = Domain->GetLastSettledSeq() == SentSeq ? Domain->GetLastSettledResult()
			: static_cast<uint32>(AC_SPELL_FAVORITE_RESULT_NONE);
		SentSeq = 0u;
		if (Step.Kind == EStep::PlaceInTab)
		{
			// #2590 PR5: APPLIED keeps the drop's cells (the order they say is the server's now); anything else drops them.
			SettlePendingCells(Step.Tab, Result == AC_SPELL_FAVORITE_RESULT_APPLIED);
		}
		if (Result != AC_SPELL_FAVORITE_RESULT_APPLIED && Result != AC_SPELL_FAVORITE_RESULT_UNCHANGED)
		{
			FailDispatch(FText::GetEmpty());
			return false;
		}
		if (Step.Kind == EStep::SelectTab)
		{
			SwitchSettledAt = Now;
		}
		Steps.RemoveAt(0);
		return true;
	}
	if (Domain->IsFavoriteEditPending())
	{
		// Another request (a tab key, an edit) is in flight: this step goes after it.
		return false;
	}
	const FAcUiActionBarState* Bar = Domain->GetActionBarState();
	if (!AcIsSpellBarShown(Bar))
	{
		FailDispatch(FText::GetEmpty());
		return false;
	}
	if (Step.Kind == EStep::SelectTab)
	{
		if (Bar->ActiveTab == Step.Tab)
		{
			TabBeforeSwitch = Step.Tab;
			SwitchSettledAt = Now;
			Steps.RemoveAt(0);
			return true;
		}
		TabBeforeSwitch = Bar->ActiveTab;
		if (!Domain->RequestSelectSpellTab(Step.Tab))
		{
			FailDispatch(LOCTEXT("SwitchRefused", "The spell tab couldn't be opened. Try again."));
			return false;
		}
		SentSeq = Domain->GetPendingRequestSeq();
		bSequenceSwitched = true;
		return false;
	}
	if (Step.Kind == EStep::PlaceInTab)
	{
		if (!Domain->RequestPlaceInTab(Step.SpellId, Step.Tab, Step.Position, Step.SourceTab))
		{
			FailDispatch(Step.SourceTab == INDEX_NONE
				? LOCTEXT("PlaceRefused", "The spell couldn't be placed on that tab.")
				: LOCTEXT("MoveRefused", "The spell couldn't be moved to that tab."));
			return false;
		}
		return NoteSent();
	}
	if (Step.Kind == EStep::Append)
	{
		// To another tab without opening it (v119); onto the open tab it is a PLACE at its end.
		const bool bSent = Bar->ActiveTab == Step.Tab
			? Domain->RequestPlaceFavorite(Step.SpellId, Bar->Tabs[Step.Tab].Spells.Num())
			: Domain->RequestAppendToTab(Step.SpellId, Step.Tab, false);
		if (!bSent)
		{
			FailDispatch(LOCTEXT("AppendRefused", "The spell couldn't be added to that tab."));
			return false;
		}
		return NoteSent();
	}
	if (Bar->ActiveTab != Step.Tab)
	{
		// The switch answered, but the bar does not show the tab open yet: wait for it, unless the open tab moved
		// elsewhere meanwhile (a tab key, another window) or it never comes. Nothing is sent on a tab that moved.
		if (Bar->ActiveTab != TabBeforeSwitch || Now - SwitchSettledAt > GAcSpellBarSnapshotWait)
		{
			UE_LOG(LogAcUi, Display, TEXT("Spell bar: tab %d was not shown open (open tab %d) before the request on it "
				"went; nothing sent"), Step.Tab, Bar->ActiveTab);
			FailDispatch(Step.Kind == EStep::Cast
				? LOCTEXT("CastTabMoved", "The spell tab changed before the spell was cast.")
				: LOCTEXT("EditTabMoved", "The spell tab changed, so the spell bar wasn't changed."));
		}
		return false;
	}
	switch (Step.Kind)
	{
	case EStep::Remove:
	{
		if (!Domain->RequestRemoveFavorite(Step.SpellId))
		{
			FailDispatch(LOCTEXT("RemoveRefused", "The spell couldn't be taken off its tab."));
			return false;
		}
		return NoteSent();
	}
	case EStep::Cast:
	{
		const bool bSent = Domain->SendFavoriteSpellCast(Step.SpellId);
		Steps.RemoveAt(0);
		if (bSent && bSequenceSplit)
		{
			// PR6: the window holding the tab is the one cast from (the spell-selection keys act on it next), once the
			// cast has gone: a refused or failed sequence moves nothing.
			NoteWindowUsed(GetTabWindow(Step.Tab));
		}
		if (bSent && bSequenceSwitched)
		{
			LastCastLatencyMs = (Now - SequenceStartedAt) * 1000.0;
			UE_LOG(LogAcUi, Display, TEXT("Spell bar: cast of spell %lld from tab %d went %.1f ms after the request "
				"(tab switch first)"), Step.SpellId, Step.Tab, LastCastLatencyMs);
		}
		return true;
	}
	case EStep::Select:
		Domain->SendSpellSelection(Step.SpellId);
		Steps.RemoveAt(0);
		return true;
	case EStep::SelectEndowment:
		Domain->SendEndowmentSelection(Step.Tab);
		Steps.RemoveAt(0);
		return true;
	default:
		Steps.RemoveAt(0);
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
