#include "AcHudPanel.h"

#include "AcUiWindowManager.h"

// ADR 0046 P3-27c, #2590: a window that follows a tab's drag (a tab group's window; Chat's, and the split spell
// bar's later). Lifted from Chat's window unchanged; only a panel that opts in (TickWindowFollow,
// GetFollowGrabOrigin) uses it.

void UAcHudPanel::SetInitialWindowScreenPosition(FVector2D InScreenPosition)
{
	InitialWindowScreenPosition = InScreenPosition;
	bHasInitialWindowScreenPosition = true;
	InitialWindowPositionAttempts = 0;
	bInitialWindowPositionFromTooling = FAcUiToolingLayoutScope::IsActive();
	bInitialPositionIsDropPointer = false;
}

bool UAcHudPanel::GetPendingWindowScreenPosition(FVector2D& OutScreenPosition) const
{
	if (!bHasInitialWindowScreenPosition || bInitialPositionIsDropPointer)
	{
		return false;
	}
	OutScreenPosition = InitialWindowScreenPosition;
	return true;
}

void UAcHudPanel::SetInitialDropPointer(FVector2D Pointer)
{
	SetInitialWindowScreenPosition(Pointer);
	bInitialPositionIsDropPointer = true;
}

bool UAcHudPanel::GetFrameScreenRect(FVector2D& OutOrigin, FVector2D& OutSize) const
{
	if (HudLayoutRoot == nullptr || !HudLayoutRoot->GetCachedWidget().IsValid())
	{
		return false;
	}
	const FGeometry& Geometry = HudLayoutRoot->GetCachedGeometry();
	OutOrigin = FVector2D(Geometry.GetAbsolutePosition());
	OutSize = FVector2D(Geometry.GetAbsoluteSize());
	return OutSize.X > 0.0 && OutSize.Y > 0.0;
}

void UAcHudPanel::TickWindowFollow()
{
	if (bDragPreviewPending)
	{
		// A preview created mid-drag has no geometry until its first layout: it follows from then on.
		bDragPreviewPending = !PlaceDragPreview();
	}
	if (bHasInitialWindowScreenPosition)
	{
		bool bPlaced = false;
		// A drag's release is placed as the window followed it: its tab's offset needs its geometry.
		FVector2D FrameOrigin = FVector2D::ZeroVector;
		FVector2D FrameSize = FVector2D::ZeroVector;
		const bool bReady = !bInitialPositionIsDropPointer || GetFrameScreenRect(FrameOrigin, FrameSize);
		const FVector2D Position = bInitialPositionIsDropPointer ? GetDragPreviewPlacement(InitialWindowScreenPosition)
			: InitialWindowScreenPosition;
		if (!bReady)
		{
			bPlaced = false;
		}
		else if (bInitialWindowPositionFromTooling)
		{
			// Preserve the tooling scope across deferred placement attempts.
			const FAcUiToolingLayoutScope ToolingLayout;
			bPlaced = SetHudLayoutScreenPosition(Position);
		}
		else
		{
			bPlaced = SetHudLayoutScreenPosition(Position);
		}
		// Newly presented windows can tick before their first layout. Bound retries for
		// custom windows that never supply usable geometry.
		constexpr int32 MaxInitialWindowPositionAttempts = 8;
		if (++InitialWindowPositionAttempts >= MaxInitialWindowPositionAttempts || bPlaced)
		{
			bHasInitialWindowScreenPosition = false;
			bInitialWindowPositionFromTooling = false;
			bInitialPositionIsDropPointer = false;
		}
	}
}

void UAcHudPanel::BeginDragPreview(const FVector2D& GrabOffset)
{
	bDragPreview = true;
	DragPreviewGrabOffset = GrabOffset;
	bDragPreviewPending = false;
	// It passes the pointer through (the dragged tab's button keeps the capture), and is unseen until
	// it is first placed: before that it would flash at its saved or default place.
	SetVisibility(ESlateVisibility::HitTestInvisible);
	SetRenderOpacity(0.0f);
}

void UAcHudPanel::MoveDragPreview(const FVector2D& Pointer)
{
	if (!bDragPreview)
	{
		return;
	}
	DragPreviewPointer = Pointer;
	bDragPreviewPending = !PlaceDragPreview();
}

void UAcHudPanel::HideDragPreview()
{
	if (bDragPreview)
	{
		bDragPreviewPending = false;
		SetRenderOpacity(0.0f);
	}
}

FVector2D UAcHudPanel::GetDragPreviewPlacement(const FVector2D& Pointer) const
{
	// The grabbed tab sits where this window's first tab is: keep that under the pointer as it was grabbed.
	FVector2D TabOffset = FVector2D::ZeroVector;
	FVector2D FrameOrigin = FVector2D::ZeroVector;
	FVector2D FrameSize = FVector2D::ZeroVector;
	FVector2D TabOrigin = FVector2D::ZeroVector;
	if (GetFrameScreenRect(FrameOrigin, FrameSize) && GetFollowGrabOrigin(TabOrigin))
	{
		TabOffset = TabOrigin - FrameOrigin;
	}
	return Pointer - DragPreviewGrabOffset - TabOffset;
}

bool UAcHudPanel::PlaceDragPreview()
{
	FVector2D FrameOrigin = FVector2D::ZeroVector;
	FVector2D FrameSize = FVector2D::ZeroVector;
	// Its first layout gives the frame (and its tab) geometry; placed before that, the tab would be off.
	if (!GetFrameScreenRect(FrameOrigin, FrameSize) ||
		!SetHudLayoutScreenPosition(GetDragPreviewPlacement(DragPreviewPointer), false))
	{
		return false;
	}
	SetRenderOpacity(1.0f);
	return true;
}

void UAcHudPanel::EndDragPreview()
{
	if (!bDragPreview)
	{
		return;
	}
	bDragPreview = false;
	bDragPreviewPending = false;
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	SetRenderOpacity(1.0f);
}

void UAcHudPanel::BeginWindowDrag(const FVector2D& GrabOffset)
{
	// The window follows as a drag's window does, but it is already shown and keeps the pointer: its
	// dragged tab's button holds the capture, and a pass-through window would drop it.
	bDragPreview = true;
	DragPreviewGrabOffset = GrabOffset;
	bDragPreviewPending = false;
	FVector2D Size = FVector2D::ZeroVector;
	bHasWindowDragStart = GetFrameScreenRect(WindowDragStart, Size);
}

void UAcHudPanel::EndWindowDrag(const FVector2D& Pointer)
{
	EndDragPreview();
	bHasWindowDragStart = false;
	// Placed from the release as it was shown, once its geometry allows (recorded unless tooling ends it).
	SetInitialDropPointer(Pointer);
}

void UAcHudPanel::CancelWindowDrag()
{
	EndDragPreview();
	if (bHasWindowDragStart)
	{
		bHasWindowDragStart = false;
		SetHudLayoutScreenPosition(WindowDragStart, false);
	}
}
