#include "Kit/AcUiTabGroupDrag.h"

#include "AcHudPanel.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiTabGroupWindow.h"

// ADR 0046 P3-27c, #2590: a tab's drag between tab group windows, lifted from Chat's domain unchanged. The owner
// (Chat's domain) makes every edit; the drag decides which one a release makes and moves the windows meanwhile.

/** Window as a tab group window (every window an owner hands the drag is one). */
static IAcUiTabGroupWindow* AcUiAsTabGroupWindow(UAcHudPanel* Window)
{
	return Cast<IAcUiTabGroupWindow>(Window);
}

static const IAcUiTabGroupWindow* AcUiAsTabGroupWindow(const UAcHudPanel* Window)
{
	return Cast<IAcUiTabGroupWindow>(Window);
}

UAcHudPanel* FAcUiTabGroupDrag::ResolveDropTarget(const IAcUiTabGroupOwner& Owner, const FVector2D& ScreenPosition,
	int32& OutGap, const UAcHudPanel* Skip) const
{
	OutGap = INDEX_NONE;
	TArray<UAcHudPanel*> Windows;
	Owner.GetTabGroupWindows(Windows);
	for (UAcHudPanel* Candidate : Windows)
	{
		const IAcUiTabGroupWindow* GroupWindow = AcUiAsTabGroupWindow(Candidate);
		if (GroupWindow != nullptr && Candidate != Skip && Candidate != Preview)
		{
			const int32 Gap = GroupWindow->FindTabInsertIndex(ScreenPosition);
			if (Gap != INDEX_NONE)
			{
				OutGap = Gap;
				return Candidate;
			}
		}
	}
	return nullptr;
}

bool FAcUiTabGroupDrag::IsOwnGap(const UAcHudPanel& Window, int32 Gap) const
{
	const IAcUiTabGroupWindow* GroupWindow = AcUiAsTabGroupWindow(&Window);
	if (Source.Get() != &Window || GroupWindow == nullptr)
	{
		return false;
	}
	const int32 Own = GroupWindow->GetStripTabIds().IndexOfByKey(TabId);
	return Own != INDEX_NONE && (Gap == Own || Gap == Own + 1);
}

void FAcUiTabGroupDrag::ClearInsertMarkers(const IAcUiTabGroupOwner& Owner, const UAcHudPanel* Except)
{
	TArray<UAcHudPanel*> Windows;
	Owner.GetTabGroupWindows(Windows);
	for (UAcHudPanel* Window : Windows)
	{
		if (IAcUiTabGroupWindow* GroupWindow = AcUiAsTabGroupWindow(Window); GroupWindow != nullptr && Window != Except)
		{
			GroupWindow->ClearTabInsertMarker();
		}
	}
}

void FAcUiTabGroupDrag::DestroyPreview()
{
	if (UAcHudPanel* Dropped = Preview)
	{
		Preview = nullptr;
		Dropped->RemoveFromParent();
	}
}

void FAcUiTabGroupDrag::Begin(IAcUiTabGroupOwner& Owner, UAcHudPanel& InSource, const FString& InTabId,
	const FVector2D& PressPosition)
{
	Cancel(Owner);
	IAcUiTabGroupWindow* SourceWindow = AcUiAsTabGroupWindow(&InSource);
	const FString Id = Owner.FindTabGroupTab(InTabId);
	if (SourceWindow == nullptr || Id.IsEmpty())
	{
		return;
	}
	bActive = true;
	TabId = Id;
	Source = &InSource;
	FVector2D TabOrigin = FVector2D::ZeroVector;
	GrabOffset = SourceWindow->GetTabScreenOrigin(TabId, TabOrigin) ? PressPosition - TabOrigin : FVector2D::ZeroVector;
	// A main tab (its window's first) moves its whole window: the tabs right of it follow.
	const TArray<FString>& Strip = SourceWindow->GetStripTabIds();
	bMovesWindow = SourceWindow->IsMovedByMainTab() && !Strip.IsEmpty() && Strip[0].Equals(TabId, ESearchCase::IgnoreCase);
	if (bMovesWindow)
	{
		// The tab goes with its window, so it is not faded (its strip faded it at the drag's start).
		SourceWindow->EndTabDragFeedback();
		InSource.BeginWindowDrag(GrabOffset);
		UAcUiWindowManager::LiftPanel(InSource, true);
		return;
	}
	// The tab stays on its strip, faded, until the drag ends (a press's strip has already done so).
	SourceWindow->BeginTabDragFeedback(TabId);
}

void FAcUiTabGroupDrag::Update(IAcUiTabGroupOwner& Owner, const FVector2D& ScreenPosition)
{
	if (!bActive)
	{
		return;
	}
	UAcHudPanel* SourcePanel = Source.Get();
	const IAcUiTabGroupWindow* SourceWindow = AcUiAsTabGroupWindow(SourcePanel);
	if (SourceWindow == nullptr || Owner.FindTabGroupTab(TabId).IsEmpty())
	{
		Cancel(Owner);
		return;
	}
	int32 Gap = INDEX_NONE;
	if (bMovesWindow)
	{
		// The primary window only moves (it never merges); another window may land on a strip, whole.
		UAcHudPanel* Target = SourceWindow->IsPrimaryWindow() ? nullptr : ResolveDropTarget(Owner, ScreenPosition, Gap, SourcePanel);
		ClearInsertMarkers(Owner, Target);
		if (Target != nullptr)
		{
			AcUiAsTabGroupWindow(Target)->UpdateTabInsertMarker(ScreenPosition);
			SourcePanel->HideDragPreview();
		}
		else
		{
			SourcePanel->MoveDragPreview(ScreenPosition);
		}
		return;
	}
	UAcHudPanel* Target = ResolveDropTarget(Owner, ScreenPosition, Gap, nullptr);
	const bool bShowsBar = Target != nullptr && !IsOwnGap(*Target, Gap);
	// Over a strip the bar shows where it lands (nothing, where a drop changes nothing); every other goes.
	ClearInsertMarkers(Owner, bShowsBar ? Target : nullptr);
	if (Target != nullptr)
	{
		if (bShowsBar)
		{
			AcUiAsTabGroupWindow(Target)->UpdateTabInsertMarker(ScreenPosition);
		}
		if (Preview != nullptr)
		{
			Preview->HideDragPreview();
		}
		return;
	}
	// Off every strip: a tab that may pop out shows as its own window, under the pointer.
	if (!Owner.CanDetachTabGroupTab(TabId))
	{
		return;
	}
	if (Preview == nullptr)
	{
		Preview = Owner.CreateTabGroupDragWindow(TabId);
		if (Preview == nullptr)
		{
			return;
		}
		Preview->BeginDragPreview(GrabOffset);
		UAcUiWindowManager::LiftPanel(*Preview, true);
	}
	Preview->MoveDragPreview(ScreenPosition);
}

bool FAcUiTabGroupDrag::End(IAcUiTabGroupOwner& Owner, const FVector2D& ScreenPosition)
{
	if (!bActive)
	{
		return false;
	}
	UAcHudPanel* SourcePanel = Source.Get();
	IAcUiTabGroupWindow* SourceWindow = AcUiAsTabGroupWindow(SourcePanel);
	const FString DraggedTabId = TabId;
	const bool bMoved = bMovesWindow;
	int32 Gap = INDEX_NONE;
	UAcHudPanel* Target = nullptr;
	if (!bMoved)
	{
		Target = ResolveDropTarget(Owner, ScreenPosition, Gap, nullptr);
	}
	else if (SourceWindow != nullptr && !SourceWindow->IsPrimaryWindow())
	{
		Target = ResolveDropTarget(Owner, ScreenPosition, Gap, SourcePanel);
	}
	const bool bOwnGap = Target != nullptr && IsOwnGap(*Target, Gap);
	const FVector2D DragGrabOffset = GrabOffset;
	UAcHudPanel* Following = Preview;
	// The drag is over before anything changes: the edits below may rebuild the strips.
	Preview = nullptr;
	bActive = false;
	bMovesWindow = false;
	TabId.Reset();
	Source.Reset();
	ClearInsertMarkers(Owner);
	if (SourceWindow != nullptr)
	{
		SourceWindow->EndTabDragFeedback();
	}
	if (bMoved)
	{
		if (SourceWindow == nullptr)
		{
			return false;
		}
		UAcUiWindowManager::LiftPanel(*SourcePanel, false);
		if (Target != nullptr)
		{
			// Its whole window lands in the gap: the window goes back first, in case the merge is refused.
			SourcePanel->CancelWindowDrag();
			return Owner.MergeTabGroupWindow(SourceWindow->GetWindowKey(), AcUiAsTabGroupWindow(Target)->GetWindowKey(), Gap);
		}
		// The window stays where it was shown (the player's move is recorded).
		SourcePanel->EndWindowDrag(ScreenPosition);
		return true;
	}
	bool bChanged = false;
	if (Target != nullptr)
	{
		if (!bOwnGap)
		{
			bChanged = Owner.MoveTabGroupTab(DraggedTabId, AcUiAsTabGroupWindow(Target)->GetWindowKey(), Gap);
		}
	}
	else if (Owner.CanDetachTabGroupTab(DraggedTabId))
	{
		if (Following == nullptr)
		{
			// Released before a window followed it: the window is made now, and placed as it would have followed.
			Following = Owner.CreateTabGroupDragWindow(DraggedTabId);
			if (Following != nullptr)
			{
				Following->BeginDragPreview(DragGrabOffset);
			}
		}
		// The window is placed from the release point, with the grabbed tab under it (as it was shown).
		const FVector2D Placement = Following != nullptr ? ScreenPosition : ScreenPosition - DragGrabOffset;
		bChanged = Owner.DetachTabGroupTab(DraggedTabId, Placement, Following);
		if (bChanged)
		{
			Following = nullptr;
		}
	}
	if (Following != nullptr)
	{
		Following->RemoveFromParent();
	}
	return bChanged;
}

void FAcUiTabGroupDrag::Cancel(IAcUiTabGroupOwner& Owner)
{
	if (!bActive)
	{
		return;
	}
	UAcHudPanel* SourcePanel = Source.Get();
	IAcUiTabGroupWindow* SourceWindow = AcUiAsTabGroupWindow(SourcePanel);
	const bool bMoved = bMovesWindow;
	bActive = false;
	bMovesWindow = false;
	TabId.Reset();
	Source.Reset();
	ClearInsertMarkers(Owner);
	if (SourceWindow != nullptr)
	{
		SourceWindow->EndTabDragFeedback();
		if (bMoved)
		{
			// The moved window goes back where it was, recorded nowhere.
			SourcePanel->CancelWindowDrag();
			UAcUiWindowManager::LiftPanel(*SourcePanel, false);
		}
	}
	DestroyPreview();
}
