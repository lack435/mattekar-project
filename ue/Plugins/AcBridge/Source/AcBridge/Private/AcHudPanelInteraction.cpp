#include "AcHudPanel.h"
#include "AcEditHudDomain.h"
#include "AcHudVisibility.h"
#include "AcUiHudSnap.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiWindowFrame.h"
#include "MattekarCursorSubsystem.h"

#include "Components/CanvasPanelSlot.h"
#include "Components/PanelWidget.h"
#include "Components/SizeBox.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "UObject/UObjectIterator.h"

FReply UAcHudPanel::NativeOnPreviewMouseButtonDown(
	const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// ADR 0046 P2 raise hook, first: any press on an open window's frame brings it to the
	// front and falls through, so the press still reaches its button, drag or item. Overrides
	// must call Super first.
	if (UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(GetWorld()))
	{
		WindowManager->NotifyPointerDown(*this, InMouseEvent.GetScreenSpacePosition());
	}
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton &&
		(IsHudLayoutUnlocked() || IsLayoutInteractionAlwaysEnabled()) &&
		IsResizeHandleHit(InMouseEvent.GetScreenSpacePosition()) && HudLayoutRoot != nullptr &&
		HudLayoutRoot->GetParent() != nullptr && HudResizableRoot != nullptr)
	{
		const FGeometry& ParentGeometry = HudLayoutRoot->GetParent()->GetCachedGeometry();
		ResizeStartPointer = ParentGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
		bResizingLayout = MeasureResizeStart(ResizeStartFacts, ResizeFixedCorner, ResizeChrome);
		ResizeStartSize = ResizeStartFacts.StartSize;
		if (bResizingLayout)
		{
			CaptureLayoutInteractionStart(InMouseEvent.GetScreenSpacePosition());
			return FReply::Handled().CaptureMouse(TakeWidget());
		}
	}
	// ADR 0046 P5-3: in Edit HUD a right press on a HUD element's handle opens its element menu.
	if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton && IsEditHudSnapping() &&
		IsLayoutDragHandleHit(InMouseEvent.GetScreenSpacePosition()))
	{
		if (UAcEditHudDomain* EditHud = UAcEditHudDomain::FindEditing(GetWorld());
			EditHud && EditHud->OpenElementMenu(*this, InMouseEvent.GetScreenSpacePosition()))
		{
			return FReply::Handled();
		}
	}
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton &&
		IsLayoutDragHandleHit(InMouseEvent.GetScreenSpacePosition()) && HudLayoutRoot != nullptr &&
		HudLayoutRoot->GetParent() != nullptr)
	{
		const FGeometry& ParentGeometry = HudLayoutRoot->GetParent()->GetCachedGeometry();
		const FVector2D Pointer = ParentGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
		const FVector2D Panel = ParentGeometry.AbsoluteToLocal(
			HudLayoutRoot->GetCachedGeometry().GetAbsolutePosition());
		DragPointerOffset = Pointer - Panel;
		CaptureLayoutInteractionStart(InMouseEvent.GetScreenSpacePosition());
		bDraggingLayout = true;
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	return Super::NativeOnPreviewMouseButtonDown(InGeometry, InMouseEvent);
}

FReply UAcHudPanel::NativeOnMouseMove(
	const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (bResizingLayout && UpdateResize(InMouseEvent.GetScreenSpacePosition()))
	{
		return FReply::Handled();
	}
	if (bDraggingLayout &&
		UpdateDrag(InMouseEvent.GetScreenSpacePosition(), IsSnapBypassHeld(InMouseEvent.GetModifierKeys())))
	{
		return FReply::Handled();
	}
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

FReply UAcHudPanel::NativeOnMouseButtonUp(
	const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if ((bResizingLayout || bDraggingLayout) && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const bool bWasResize = bResizingLayout;
		if (bResizingLayout)
		{
			UpdateResize(InMouseEvent.GetScreenSpacePosition());
		}
		else
		{
			UpdateDrag(InMouseEvent.GetScreenSpacePosition(), IsSnapBypassHeld(InMouseEvent.GetModifierKeys()));
		}
		bResizingLayout = false;
		bDraggingLayout = false;
		const bool bGuest = UAcUiWindowManager::IsDockGuest(GetHudPanelId());
		UAcUiWindowManager* WindowManager = PresentingWindowManager.Get();
		if (bGuest && WindowManager != nullptr)
		{
			WindowManager->ClearDockSnapTarget();
		}
		FVector2D Resized;
		if (bLayoutInteractionMoved && bDockPlaced)
		{
			// ADR 0046 P3-17b: a docked window's resize is its own size, and docking lays it out again
			// at that size; the profile keeps its size only (a docked contextual window saves no place).
			DockOwnSize = GetResizableSize(Resized) ? Resized : DockedRect.GetSize();
			if (WindowManager != nullptr)
			{
				WindowManager->RecordPanelSize(GetHudPanelId(), DockOwnSize);
			}
		}
		else if (bLayoutInteractionMoved && bWasResize && (IsUnplacedDockGuest() || bFreedFromDock))
		{
			// So is the resize of a contextual window the player has not dragged away (nor one its host's drag left
			// in place with Window Docking off, a place for this session only): a size, not a place.
			if (WindowManager != nullptr && GetResizableSize(Resized))
			{
				WindowManager->RecordPanelSize(GetHudPanelId(), Resized);
			}
		}
		else if (bLayoutInteractionMoved && bWasResize && ResizesAboutCentre())
		{
			// #2660: a resize about the centre saves its size alone (as the panel stores it); the place is unchanged.
			UAcUiWindowManager* Recorder = WindowManager != nullptr ? WindowManager : UAcUiWindowManager::Get(GetWorld());
			const UWidget* Canvas = HudLayoutRoot != nullptr ? HudLayoutRoot->GetParent() : nullptr;
			if (Recorder != nullptr && Canvas != nullptr && GetResizableSize(Resized))
			{
				Recorder->RecordPanelSize(GetHudPanelId(),
					ToProfileResizableSize(Resized, FVector2D(Canvas->GetCachedGeometry().GetLocalSize())));
			}
		}
		else if (bLayoutInteractionMoved && !bWasResize && bGuest && bHasDragFrame && WindowManager != nullptr &&
			WindowManager->SnapDockGuest(*this, DragFrame, DragCanvas))
		{
			// Released at its host's edge: it re-docks, and docking places it from the next frame.
			PlacementOrigin = EAcHudPlacementOrigin::Docked;
			bHasProfileLayoutAnchor = false;
		}
		else if (bLayoutInteractionMoved && !bWasResize && bLastDragSnappedHome)
		{
			// ADR 0046 P5-2: dropped on its home zone, a HUD element follows its zone again.
			ReturnToHomeZone();
		}
		else if (bLayoutInteractionMoved)
		{
			// A contextual window's title drag places it away from its host: saved with `detached`. Released, a
			// title drag makes the place the player's, so a window its host's drag left in place is free of that now.
			bFreedFromDock = bFreedFromDock && bWasResize;
			PersistLayout(!bWasResize && bGuest);
		}
		else
		{
			// A click (a press and release in place, or a drag given up before it moved): the
			// window keeps its placement, including a default one, and the profile is not written. Since #2316
			// (review 23: "the drag handle and settings should be two buttons") a left click on the name bar
			// opens nothing: the settings button beside it opens the element menu (a right-click still does).
			RestoreLayoutInteractionStart();
		}
		bCapturedInteractionStart = false;
		bLayoutInteractionMoved = false;
		bHasDragFrame = false;
		bLastDragSnappedHome = false;
		OnHudLayoutPointerCaptureChanged(false);
		return FReply::Handled().ReleaseMouseCapture();
	}
	return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
}

FCursorReply UAcHudPanel::NativeOnCursorQuery(const FGeometry& InGeometry, const FPointerEvent& InCursorEvent)
{
	// #2316: the move cross for the whole of a title drag, as the name bar shows it on hover.
	if (bDraggingLayout)
	{
		return FCursorReply::Cursor(EMouseCursor::CardinalCross);
	}
	if (bResizingLayout)
	{
		const bool bTopRight = WindowFrame == nullptr && GetResizeCorner() == EAcHudResizeCorner::TopRight;
		return FCursorReply::Cursor(bTopRight ? EMouseCursor::ResizeSouthWest : EMouseCursor::ResizeSouthEast);
	}
	return Super::NativeOnCursorQuery(InGeometry, InCursorEvent);
}

/** #2655: above an item slot's or a list row's hover role (500) and a text field's (600): the chrome is on top. */
static constexpr int32 GAcHudLayoutCursorPriority = 700;

uint32 UAcHudPanel::GetLayoutCursorRoleAt(const FVector2D& ScreenPosition) const
{
	if (!IsEffectivelyShown())
	{
		return AC_CURSOR_ROLE_UNKNOWN;
	}
	const bool bUnlocked = IsHudLayoutUnlocked();
	const bool bAlways = IsLayoutInteractionAlwaysEnabled();
	if (!bUnlocked && !bAlways)
	{
		return AC_CURSOR_ROLE_UNKNOWN;
	}
	// #2655, #7752: a framed window shows its diagonal resize cursor over its bottom-right grip at any time,
	// whenever it is not covered by another open window; HUD elements show move and resize cursors in Edit HUD.
	if (bResizingLayout || IsLayoutResizeHandleHit(ScreenPosition))
	{
		if (!bResizingLayout && bAlways)
		{
			if (const UAcUiWindowManager* WindowManager = GetPresentingWindowManager())
			{
				const TArray<UAcHudPanel*> BottomFirst = WindowManager->GetStack();
				for (int32 Index = BottomFirst.Num() - 1; Index >= 0; --Index)
				{
					const UAcHudPanel* Candidate = BottomFirst[Index];
					if (Candidate && Candidate->IsPointerOverShownFrame(ScreenPosition))
					{
						if (Candidate != this)
						{
							return AC_CURSOR_ROLE_UNKNOWN;
						}
						break;
					}
				}
			}
		}
		// A framed window's grip is its bottom-right corner; an injected one sits where GetResizeCorner says.
		const bool bTopRight = WindowFrame == nullptr && GetResizeCorner() == EAcHudResizeCorner::TopRight;
		return bTopRight ? AC_CURSOR_ROLE_RESIZE_NESW : AC_CURSOR_ROLE_RESIZE_NWSE;
	}
	// A window's title bar drags at any time with the plain arrow cursor; Edit HUD shows the move cursor.
	if (bUnlocked && (bDraggingLayout || IsLayoutDragHandleHit(ScreenPosition)))
	{
		return AC_CURSOR_ROLE_DRAG;
	}
	return AC_CURSOR_ROLE_UNKNOWN;
}

void UAcHudPanel::SyncLayoutCursorLease()
{
	uint32 Role = AC_CURSOR_ROLE_UNKNOWN;
	if (FSlateApplication::IsInitialized() &&
		(LayoutCursorRole != AC_CURSOR_ROLE_UNKNOWN || IsHudLayoutUnlocked() || IsLayoutInteractionAlwaysEnabled()))
	{
		Role = GetLayoutCursorRoleAt(FSlateApplication::Get().GetCursorPos());
	}
	if (Role == LayoutCursorRole)
	{
		return;
	}
	ReleaseLayoutCursorLease();
	if (Role == AC_CURSOR_ROLE_UNKNOWN)
	{
		return;
	}
	const UWorld* World = GetWorld();
	const UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
	UMattekarCursorSubsystem* CursorSystem = GameInstance != nullptr
		? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
	if (CursorSystem == nullptr)
	{
		return;
	}
	if (LayoutCursorLeaseOwner.IsNone())
	{
		static uint64 NextLeaseId = 0u;
		check(IsInGameThread());
		LayoutCursorLeaseOwner = FName(*FString::Printf(TEXT("cursor.hud_layout.%llu"), ++NextLeaseId));
	}
	LayoutCursorRole = Role;
	LayoutCursorLeaseSubsystem = CursorSystem;
	CursorSystem->SetRoleLease(LayoutCursorLeaseOwner, Role, GAcHudLayoutCursorPriority);
}

void UAcHudPanel::ReleaseLayoutCursorLease()
{
	if (UMattekarCursorSubsystem* CursorSystem = LayoutCursorLeaseSubsystem.Get())
	{
		CursorSystem->ClearRoleLease(LayoutCursorLeaseOwner);
	}
	LayoutCursorLeaseSubsystem.Reset();
	LayoutCursorRole = AC_CURSOR_ROLE_UNKNOWN;
}

void UAcHudPanel::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	CancelLayoutDrag();
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}

bool UAcHudPanel::IsDragHandleHit(const FVector2D& ScreenPosition) const
{
	// A framed window drags by its title bar, never by its close control or tabs.
	if (WindowFrame != nullptr)
	{
		return WindowFrame->IsTitleDragHit(ScreenPosition);
	}
	if (HudDragHandle != nullptr)
	{
		return HudDragHandle->GetVisibility() == ESlateVisibility::Visible &&
			HudDragHandle->GetCachedGeometry().IsUnderLocation(ScreenPosition);
	}
	if (HudLayoutRoot == nullptr || !HudLayoutRoot->GetCachedGeometry().IsUnderLocation(ScreenPosition))
	{
		return false;
	}
	const FVector2D Local = HudLayoutRoot->GetCachedGeometry().AbsoluteToLocal(ScreenPosition);
	return Local.Y >= 0.0f && Local.Y <= 18.0f;
}

bool UAcHudPanel::IsLayoutDragHandleHit(const FVector2D& ScreenPosition) const
{
	return (IsHudLayoutUnlocked() || IsLayoutInteractionAlwaysEnabled()) && IsDragHandleHit(ScreenPosition);
}

bool UAcHudPanel::FindLayoutDragPoint(FVector2D& OutScreenPosition, TSharedPtr<SWidget>& OutWidget,
	float& OutLayoutScale) const
{
	OutScreenPosition = FVector2D::ZeroVector;
	OutWidget.Reset();
	OutLayoutScale = 0.0f;
	if (WindowFrame != nullptr)
	{
		// A press on the frame's title bar lands on the frame itself.
		OutWidget = WindowFrame->GetCachedWidget();
		OutLayoutScale = WindowFrame->GetCachedGeometry().GetAccumulatedLayoutTransform().GetScale();
		return WindowFrame->FindTitleDragPoint(OutScreenPosition) && OutWidget.IsValid() && OutLayoutScale > 0.0f;
	}
	// The widget IsDragHandleHit tests: the handle, or without one the frame's top strip.
	const UWidget* Handle = HudDragHandle != nullptr ? HudDragHandle.Get() : HudLayoutRoot.Get();
	if (Handle == nullptr ||
		(HudDragHandle != nullptr && HudDragHandle->GetVisibility() != ESlateVisibility::Visible))
	{
		return false;
	}
	const FGeometry& Geometry = Handle->GetCachedGeometry();
	const FVector2D Size = FVector2D(Geometry.GetLocalSize());
	if (Size.X <= 0.0 || Size.Y <= 0.0)
	{
		return false;
	}
	const FVector2D Local = HudDragHandle != nullptr ? Size * 0.5
		: FVector2D(Size.X * 0.5, FMath::Min(9.0, Size.Y * 0.5));
	OutScreenPosition = FVector2D(Geometry.LocalToAbsolute(Local));
	OutWidget = Handle->GetCachedWidget();
	OutLayoutScale = Geometry.GetAccumulatedLayoutTransform().GetScale();
	return OutWidget.IsValid() && OutLayoutScale > 0.0f;
}

bool UAcHudPanel::IsResizeHandleHit(const FVector2D& ScreenPosition) const
{
	if (WindowFrame != nullptr)
	{
		return HudResizableRoot != nullptr && WindowFrame->IsResizeGripHit(ScreenPosition);
	}
	return HudResizeHandle != nullptr && HudResizeHandle->GetVisibility() == ESlateVisibility::Visible &&
		HudResizeHandle->GetCachedGeometry().IsUnderLocation(ScreenPosition);
}

bool UAcHudPanel::IsLayoutResizeHandleHit(const FVector2D& ScreenPosition) const
{
	return (IsHudLayoutUnlocked() || IsLayoutInteractionAlwaysEnabled()) && IsResizeHandleHit(ScreenPosition);
}

FVector2D UAcHudPanel::ClampResizeSize(const FVector2D& Desired, const FVector2D& Minimum, const FVector2D& Maximum)
{
	// The minimum gives way to the room the canvas has: a frame near its far edge stays inside it.
	const FVector2D Floor(FMath::Min(Minimum.X, Maximum.X), FMath::Min(Minimum.Y, Maximum.Y));
	return FVector2D(FMath::Clamp(Desired.X, Floor.X, Maximum.X), FMath::Clamp(Desired.Y, Floor.Y, Maximum.Y));
}

bool UAcHudPanel::FindLayoutResizePoint(FAcHudPanelResizeFacts& OutFacts, TSharedPtr<SWidget>& OutWidget) const
{
	OutFacts = FAcHudPanelResizeFacts();
	OutWidget.Reset();
	if (HudResizableRoot == nullptr || HudLayoutRoot == nullptr || HudLayoutRoot->GetParent() == nullptr)
	{
		return false;
	}
	if (WindowFrame != nullptr)
	{
		// A press on the frame's grip lands on the frame itself (it paints the grip).
		OutWidget = WindowFrame->GetCachedWidget();
		if (!WindowFrame->FindResizeGripPoint(OutFacts.PressScreen))
		{
			return false;
		}
	}
	else
	{
		if (HudResizeHandle == nullptr || HudResizeHandle->GetVisibility() != ESlateVisibility::Visible)
		{
			return false;
		}
		const FGeometry& Handle = HudResizeHandle->GetCachedGeometry();
		const FVector2D HandleSize = FVector2D(Handle.GetLocalSize());
		if (HandleSize.X <= 0.0 || HandleSize.Y <= 0.0)
		{
			return false;
		}
		OutWidget = HudResizeHandle->GetCachedWidget();
		OutFacts.PressScreen = FVector2D(Handle.LocalToAbsolute(HandleSize * 0.5));
	}
	// The press's own measures (NativeOnPreviewMouseButtonDown), and UpdateResize's bounds.
	const FVector2D PressScreen = OutFacts.PressScreen;
	FVector2D FixedCorner;
	FVector2D Chrome;
	const bool bMeasured = MeasureResizeStart(OutFacts, FixedCorner, Chrome);
	OutFacts.PressScreen = PressScreen;
	return bMeasured && OutWidget.IsValid();
}

bool UAcHudPanel::MeasureResizeStart(FAcHudPanelResizeFacts& OutFacts, FVector2D& OutFixedCorner,
	FVector2D& OutChrome) const
{
	OutFacts = FAcHudPanelResizeFacts();
	OutFixedCorner = FVector2D::ZeroVector;
	OutChrome = FVector2D::ZeroVector;
	FBox2D Painted;
	if (HudResizableRoot == nullptr || HudLayoutRoot == nullptr || HudLayoutRoot->GetParent() == nullptr ||
		!GetFrameCanvasRect(Painted))
	{
		return false;
	}
	const FGeometry& ParentGeometry = HudLayoutRoot->GetParent()->GetCachedGeometry();
	const FVector2D ParentSize = FVector2D(ParentGeometry.GetLocalSize());
	OutFacts.LayoutScale = ParentGeometry.GetAccumulatedLayoutTransform().GetScale();
	OutFacts.StartSize = FVector2D(HudResizableRoot->GetCachedGeometry().GetLocalSize());
	OutFacts.MinimumSize = ResizeMinimumSize;
	// #2528: a root inside the frame (the bars' slot area in their padding) leaves the frame's chrome around it, and a
	// scaled element (Size %, KeepsScaleWithResize) paints both at its scale.
	OutChrome = (FVector2D(HudLayoutRoot->GetCachedGeometry().GetLocalSize()) - OutFacts.StartSize).ComponentMax(
		FVector2D::ZeroVector);
	OutFacts.ElementScale = FMath::Max(0.01, AppliedElementScale);
	const bool bTopGrip = GetResizeCorner() == EAcHudResizeCorner::TopRight;
	// #2660: a resize about the centre grows both ends by the pointer's travel, so twice it across, and has the room
	// either side of the centre twice over.
	const bool bAboutCentre = ResizesAboutCentre();
	OutFacts.GrowDirection = FVector2D(bAboutCentre ? 2.0 : 1.0, bTopGrip ? -1.0 : 1.0);
	OutFixedCorner = FVector2D(bAboutCentre ? Painted.GetCenter().X : Painted.Min.X, bTopGrip ? Painted.Max.Y : Painted.Min.Y);
	const double RoomAcross = bAboutCentre
		? 2.0 * FMath::Min(OutFixedCorner.X, ParentSize.X - OutFixedCorner.X) : ParentSize.X - OutFixedCorner.X;
	const FVector2D Room(RoomAcross, bTopGrip ? OutFixedCorner.Y : ParentSize.Y - OutFixedCorner.Y);
	OutFacts.MaximumSize = (Room / OutFacts.ElementScale - OutChrome).ComponentMax(FVector2D(1.0, 1.0));
	return OutFacts.LayoutScale > 0.0f && OutFacts.StartSize.X > 1.0 && OutFacts.StartSize.Y > 1.0;
}

FVector2D UAcHudPanel::ResolveResizeSize(const FAcHudPanelResizeFacts& Facts, const FVector2D& PointerDeltaUnits) const
{
	const FVector2D Grown = Facts.StartSize + PointerDeltaUnits * Facts.GrowDirection / FMath::Max(0.01, Facts.ElementScale);
	return SnapResizeSize(ClampResizeSize(Grown, Facts.MinimumSize, Facts.MaximumSize), Facts.MaximumSize);
}

bool UAcHudPanel::GetResizableSize(FVector2D& OutSize) const
{
	OutSize = FVector2D::ZeroVector;
	if (HudResizableRoot == nullptr)
	{
		return false;
	}
	// The overrides are the size a resize set, current before the next layout pass.
	OutSize = FVector2D(HudResizableRoot->GetWidthOverride(), HudResizableRoot->GetHeightOverride());
	return true;
}

bool UAcHudPanel::HasTravelledLayoutDragDistance(const FVector2D& Press, const FVector2D& Pointer)
{
	const float Trigger = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetDragTriggerDistance() : 5.0f;
	return FVector2D::DistSquared(Pointer, Press) >= FMath::Square(Trigger);
}

bool UAcHudPanel::HasLayoutInteractionMoved(const FVector2D& ScreenPosition)
{
	if (bLayoutInteractionMoved)
	{
		return true;
	}
	if (!HasTravelledLayoutDragDistance(InteractionPressScreen, ScreenPosition) || IsWithinDockHold(ScreenPosition))
	{
		return false;
	}
	// The player places the window from here on; it no longer follows the default placement.
	bLayoutInteractionMoved = true;
	DefaultPlacementCascade = INDEX_NONE;
	if (bResizingLayout && ResizesAboutCentre())
	{
		// #2660: a resize about the centre is a size only; the frame keeps following its zone or its saved place.
		return true;
	}
	if (bResizingLayout && UAcUiWindowManager::IsDockGuest(GetHudPanelId()))
	{
		// ADR 0046 P3-17a: a contextual window's resize is a size, never a placement (only a drag away
		// from its host is): a docked one stays docked, at a size for this session.
		return true;
	}
	if (bDockPlaced)
	{
		// The player takes a docked window: its own size back (a host docking shrank grows back),
		// and from here on docking never moves or resizes it.
		EndDockedPlacement(EAcHudDockEnd::Released);
		if (bResizingLayout)
		{
			ResizeStartSize = DockOwnSize;
		}
	}
	PlacementOrigin = EAcHudPlacementOrigin::Player;
	UAcUiWindowManager* WindowManager = PresentingWindowManager.Get();
	if (WindowManager != nullptr && !WindowManager->IsDockingEnabled() && UAcUiWindowManager::IsDockHost(GetHudPanelId()))
	{
		// Window Docking off: the Inventory moves alone, and the windows docked beside it stay where they are.
		WindowManager->FreeDockGuestsInPlace(GetHudPanelId());
	}
	return true;
}

bool UAcHudPanel::IsUnplacedDockGuest() const
{
	const UAcUiWindowManager* WindowManager = PresentingWindowManager.Get();
	return UAcUiWindowManager::IsDockGuest(GetHudPanelId()) && WindowManager != nullptr &&
		!WindowManager->IsPlacedByPlayer(*this);
}

bool UAcHudPanel::UpdateDrag(const FVector2D& ScreenPosition, bool bBypassSnap)
{
	if (HudLayoutRoot == nullptr || HudLayoutRoot->GetParent() == nullptr)
	{
		return false;
	}
	if (!HasLayoutInteractionMoved(ScreenPosition))
	{
		// ADR 0046 P3-17b: a docked contextual window holds, docked, and its host's edge says so.
		if (IsWithinDockHold(ScreenPosition))
		{
			UpdateDockSnapTarget(DockedRect, DockedCanvas);
		}
		return true;
	}
	UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot);
	if (CanvasSlot == nullptr)
	{
		return false;
	}
	const FGeometry& ParentGeometry = HudLayoutRoot->GetParent()->GetCachedGeometry();
	const FVector2D ParentSize = ParentGeometry.GetLocalSize();
	// The size it is laid out at now: a frame that just left its dock (HasLayoutInteractionMoved) has its own
	// size back, larger than the shrunk one last painted, so the frame tested here is the one painted (#2207).
	const FVector2D PanelSize = GetLaidOutFrameSize();
	const FVector2D Pointer = ParentGeometry.AbsoluteToLocal(ScreenPosition);
	// Kept inside the canvas, and in Edit HUD a HUD element snaps (ADR 0046 P5-2) unless the bypass is held.
	FAcUiHudSnapResult Snap;
	ResolveLayoutDragTopLeft(Pointer - DragPointerOffset, ParentSize, PanelSize, bBypassSnap, Snap);
	const FVector2D Position = Snap.TopLeft;
	bLastDragSnappedHome = Snap.IsHome();
	SavedLayoutAnchor = FVector2D(
		FMath::Clamp((Position.X + PanelSize.X * 0.5f) / ParentSize.X, 0.0f, 1.0f),
		FMath::Clamp((Position.Y + PanelSize.Y * 0.5f) / ParentSize.Y, 0.0f, 1.0f));
	bHasSavedLayoutAnchor = true;
	ApplyViewportRelativeLayout();
	if (UAcUiWindowManager::IsDockGuest(GetHudPanelId()))
	{
		UpdateDockSnapTarget(FBox2D(FVector2D(Position), FVector2D(Position + PanelSize)), FVector2D(ParentSize));
	}
	return true;
}

void UAcHudPanel::UpdateDockSnapTarget(const FBox2D& Frame, const FVector2D& Canvas)
{
	DragFrame = Frame;
	DragCanvas = Canvas;
	bHasDragFrame = true;
	if (UAcUiWindowManager* WindowManager = PresentingWindowManager.Get())
	{
		WindowManager->UpdateDockSnapTarget(*this, Frame, Canvas);
	}
}

bool UAcHudPanel::IsWithinDockHold(const FVector2D& ScreenPosition) const
{
	if (!bDraggingLayout || !bDockPlaced || !UAcUiWindowManager::IsDockGuest(GetHudPanelId()) ||
		HudLayoutRoot == nullptr || HudLayoutRoot->GetParent() == nullptr)
	{
		return false;
	}
	const UAcUiWindowManager* WindowManager = PresentingWindowManager.Get();
	if (WindowManager == nullptr || !DockedRect.bIsValid)
	{
		return false;
	}
	// Held while the frame, moved with the pointer, would still be in reach of its host's edge: a slide
	// along the edge stays docked (its docked place does not change); a pull out of reach detaches it.
	const FGeometry& ParentGeometry = HudLayoutRoot->GetParent()->GetCachedGeometry();
	const FVector2D Travel = FVector2D(ParentGeometry.AbsoluteToLocal(ScreenPosition)) -
		FVector2D(ParentGeometry.AbsoluteToLocal(InteractionPressScreen));
	FAcUiDockSnap Snap;
	return WindowManager->FindDockSnap(*this, DockedRect.ShiftBy(Travel), DockedCanvas, Snap);
}

void UAcHudPanel::ApplyResizeSize(const FVector2D& Size, float LayoutScale, FVector2D& OutChrome)
{
	HudResizableRoot->SetWidthOverride(Size.X);
	HudResizableRoot->SetHeightOverride(Size.Y);
	if (!ReshapeForResize())
	{
		return;
	}
	// The panel moved chrome for the new shape: measure the frame as it will lay out (its desired size, which the
	// auto-sized canvas slot gives it).
	if (const TSharedPtr<SWidget> Frame = HudLayoutRoot->GetCachedWidget())
	{
		Frame->SlatePrepass(FMath::Max(0.01f, LayoutScale));
		OutChrome = (FVector2D(Frame->GetDesiredSize()) - Size).ComponentMax(FVector2D::ZeroVector);
	}
}

bool UAcHudPanel::UpdateResize(const FVector2D& ScreenPosition)
{
	if (HudLayoutRoot == nullptr || HudLayoutRoot->GetParent() == nullptr || HudResizableRoot == nullptr)
	{
		return false;
	}
	if (!HasLayoutInteractionMoved(ScreenPosition))
	{
		return true;
	}
	const FGeometry& ParentGeometry = HudLayoutRoot->GetParent()->GetCachedGeometry();
	const FVector2D ParentSize = ParentGeometry.GetLocalSize();
	const FVector2D Pointer = ParentGeometry.AbsoluteToLocal(ScreenPosition);
	// A docked window the resize took has its own size back (HasLayoutInteractionMoved).
	FAcHudPanelResizeFacts Facts = ResizeStartFacts;
	Facts.StartSize = ResizeStartSize;
	const FVector2D Delta = Pointer - ResizeStartPointer;
	FVector2D NewSize = ResolveResizeSize(Facts, Delta);
	FVector2D Chrome = ResizeChrome;
	ApplyResizeSize(NewSize, Facts.LayoutScale, Chrome);
	// #2528 S2: the room the frame has (fixed for the drag) less the chrome at the new shape is the root's: chrome the
	// shape shed (the spell bar's row arrows going up into its header) is room it may grow into, once.
	const FVector2D FrameRoom = Facts.MaximumSize + ResizeChrome;
	FVector2D Room = FrameRoom - Chrome;
	if (Room.X > Facts.MaximumSize.X + 0.5 || Room.Y > Facts.MaximumSize.Y + 0.5)
	{
		Facts.MaximumSize = Room.ComponentMax(FVector2D(1.0, 1.0));
		NewSize = ResolveResizeSize(Facts, Delta);
		ApplyResizeSize(NewSize, Facts.LayoutScale, Chrome);
		Room = FrameRoom - Chrome;
	}
	// Chrome the new shape added is room the root no longer has: it gives way to stay on the canvas.
	if (NewSize.X > Room.X + 0.5 || NewSize.Y > Room.Y + 0.5)
	{
		const FVector2D Fits = Room.ComponentMax(FVector2D(1.0, 1.0));
		NewSize = SnapResizeSize(ClampResizeSize(NewSize, Facts.MinimumSize, Fits), Fits);
		ApplyResizeSize(NewSize, Facts.LayoutScale, Chrome);
	}
	if (ResizesAboutCentre())
	{
		// #2660: the frame keeps its slot (its zone's or its saved anchor's, both centred across), so it grows about
		// its centre by itself; the resize places nothing.
		return true;
	}
	// The frame's centre, painted at its scale about it, keeps the fixed corner where it was (#2528: a top grip keeps
	// the bottom-left, the chrome around a root inside the frame counted).
	const FVector2D Half = (NewSize + Chrome) * Facts.ElementScale * 0.5;
	const FVector2D Centre(ResizeFixedCorner.X + Half.X, ResizeFixedCorner.Y + Half.Y * Facts.GrowDirection.Y);
	SavedLayoutAnchor = FVector2D(
		FMath::Clamp(Centre.X / ParentSize.X, 0.0, 1.0),
		FMath::Clamp(Centre.Y / ParentSize.Y, 0.0, 1.0));
	bHasSavedLayoutAnchor = true;
	if (UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot))
	{
		CanvasSlot->SetAnchors(FAnchors(SavedLayoutAnchor.X, SavedLayoutAnchor.Y));
		CanvasSlot->SetAlignment(FVector2D(0.5f, 0.5f));
		CanvasSlot->SetAutoSize(true);
		CanvasSlot->SetPosition(FVector2D::ZeroVector);
	}
	return true;
}

void UAcHudPanel::CancelLayoutDrag()
{
	if (!bDraggingLayout && !bResizingLayout)
	{
		return;
	}
	bDraggingLayout = false;
	bResizingLayout = false;
	bHasDragFrame = false;
	if (UAcUiWindowManager* WindowManager = PresentingWindowManager.Get();
		WindowManager != nullptr && UAcUiWindowManager::IsDockGuest(GetHudPanelId()))
	{
		WindowManager->ClearDockSnapTarget();
	}
	OnHudLayoutPointerCaptureChanged(false);
	RestoreLayoutInteractionStart();
	bLayoutInteractionMoved = false;
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().ReleaseMouseCapture();
	}
}

void UAcHudPanel::RestoreLayoutInteractionStart()
{
	if (!bCapturedInteractionStart)
	{
		return;
	}
	if (UCanvasPanelSlot* CanvasSlot = HudLayoutRoot
		? Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot) : nullptr)
	{
		CanvasSlot->SetAnchors(InteractionStartAnchors);
		CanvasSlot->SetOffsets(InteractionStartOffsets);
		CanvasSlot->SetAlignment(InteractionStartAlignment);
		CanvasSlot->SetAutoSize(bInteractionStartAutoSize);
	}
	if (HudResizableRoot != nullptr && InteractionStartSize.X > 0.0f &&
		InteractionStartSize.Y > 0.0f)
	{
		HudResizableRoot->SetWidthOverride(InteractionStartSize.X);
		HudResizableRoot->SetHeightOverride(InteractionStartSize.Y);
	}
	bHasSavedLayoutAnchor = bInteractionStartHadAnchor;
	SavedLayoutAnchor = InteractionStartSavedAnchor;
	// A window still at its default placement keeps following it (a viewport change re-places it),
	// and a docked one stays docked (its docked size is back above).
	DefaultPlacementCascade = InteractionStartPlacementCascade;
	PlacementOrigin = InteractionStartOrigin;
	bDockPlaced = bInteractionStartDockPlaced;
	bCapturedInteractionStart = false;
}

void UAcHudPanel::CancelHudLayoutPointerInteraction()
{
	CancelLayoutDrag();
}

void UAcHudPanel::CaptureLayoutInteractionStart(const FVector2D& PressScreenPosition)
{
	// Nothing moves until the pointer travels (HasLayoutInteractionMoved).
	InteractionPressScreen = PressScreenPosition;
	bLayoutInteractionMoved = false;
	bLastDragSnappedHome = false;
	InteractionStartPlacementCascade = DefaultPlacementCascade;
	InteractionStartOrigin = PlacementOrigin;
	bInteractionStartDockPlaced = bDockPlaced;
	OnHudLayoutPointerCaptureChanged(true);
	UCanvasPanelSlot* CanvasSlot = HudLayoutRoot
		? Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot) : nullptr;
	if (CanvasSlot == nullptr) return;
	InteractionStartAnchors = CanvasSlot->GetAnchors();
	InteractionStartOffsets = CanvasSlot->GetOffsets();
	InteractionStartAlignment = CanvasSlot->GetAlignment();
	bInteractionStartAutoSize = CanvasSlot->GetAutoSize();
	bInteractionStartHadAnchor = bHasSavedLayoutAnchor;
	InteractionStartSavedAnchor = SavedLayoutAnchor;
	InteractionStartSize = HudResizableRoot != nullptr
		? HudResizableRoot->GetCachedGeometry().GetLocalSize()
		: FVector2D::ZeroVector;
	bCapturedInteractionStart = true;
}

int32 UAcHudPanel::CancelAllLayoutInteractions(UWorld* World)
{
	int32 Cancelled = 0;
	for (TObjectIterator<UAcHudPanel> It; It; ++It)
	{
		UAcHudPanel* Panel = *It;
		if (Panel == nullptr || Panel->GetWorld() != World ||
			(!Panel->bDraggingLayout && !Panel->bResizingLayout)) continue;
		Panel->CancelLayoutDrag();
		++Cancelled;
	}
	return Cancelled;
}

#if WITH_EDITOR
namespace
{
	UAcHudPanel* FindLayoutProbePanel(UWorld* World, FName PanelId)
	{
		for (TObjectIterator<UAcHudPanel> It; It; ++It)
		{
			UAcHudPanel* Panel = *It;
			if (Panel != nullptr && Panel->GetWorld() == World &&
				Panel->GetHudPanelId() == PanelId &&
				AcHudVisibility::IsEffectivelyVisibleForWorld(
					Panel->IsVisible(), Panel->GetWorld()))
			{
				return Panel;
			}
		}
		return nullptr;
	}

}

FString UAcHudPanel::BeginLayoutCancellationProbe(
	UWorld* World, FName PanelId, bool bResize, FVector2D Delta)
{
	UAcHudPanel* Panel = FindLayoutProbePanel(World, PanelId);
	if (Panel == nullptr || Panel->HudLayoutRoot == nullptr ||
		Panel->HudLayoutRoot->GetParent() == nullptr)
	{
		return TEXT("REFUSED panel_unavailable");
	}
	Panel->CancelLayoutDrag();
	const FString Before = GetLayoutCancellationProbeState(World, PanelId);
	const FGeometry& ParentGeometry = Panel->HudLayoutRoot->GetParent()->GetCachedGeometry();
	if (bResize)
	{
		if (Panel->HudResizableRoot == nullptr)
		{
			return TEXT("REFUSED panel_not_resizable");
		}
		Panel->MeasureResizeStart(Panel->ResizeStartFacts, Panel->ResizeFixedCorner, Panel->ResizeChrome);
		Panel->ResizeStartSize = Panel->ResizeStartFacts.StartSize;
		Panel->ResizeStartPointer = Panel->ResizeFixedCorner + Panel->ResizeStartSize;
		Panel->CaptureLayoutInteractionStart(ParentGeometry.LocalToAbsolute(Panel->ResizeStartPointer));
		// The probe stands for a resize already under way.
		Panel->bLayoutInteractionMoved = true;
		Panel->bResizingLayout = true;
		Panel->UpdateResize(ParentGeometry.LocalToAbsolute(Panel->ResizeStartPointer + Delta));
	}
	else
	{
		const FVector2D PanelPosition = ParentGeometry.AbsoluteToLocal(
			Panel->HudLayoutRoot->GetCachedGeometry().GetAbsolutePosition());
		Panel->DragPointerOffset = FVector2D(5.0f, 5.0f);
		Panel->CaptureLayoutInteractionStart(
			ParentGeometry.LocalToAbsolute(PanelPosition + Panel->DragPointerOffset));
		// The probe stands for a drag already under way.
		Panel->bLayoutInteractionMoved = true;
		Panel->bDraggingLayout = true;
		Panel->UpdateDrag(ParentGeometry.LocalToAbsolute(
			PanelPosition + Panel->DragPointerOffset + Delta), true);
	}
	return FString::Printf(TEXT("OK before={%s} during={%s}"),
		*Before, *GetLayoutCancellationProbeState(World, PanelId));
}

FString UAcHudPanel::GetLayoutCancellationProbeState(UWorld* World, FName PanelId)
{
	const UAcHudPanel* Panel = FindLayoutProbePanel(World, PanelId);
	if (Panel == nullptr || Panel->HudLayoutRoot == nullptr)
	{
		return TEXT("missing");
	}
	const UCanvasPanelSlot* CanvasSlot =
		Cast<UCanvasPanelSlot>(Panel->HudLayoutRoot->Slot);
	const FVector2D Position = Panel->HudLayoutRoot->GetCachedGeometry().GetAbsolutePosition();
	const FVector2D Size = Panel->HudResizableRoot != nullptr
		? Panel->HudResizableRoot->GetCachedGeometry().GetLocalSize()
		: Panel->HudLayoutRoot->GetCachedGeometry().GetLocalSize();
	const FString Anchors = CanvasSlot != nullptr
		? FString::Printf(TEXT("(%.3f,%.3f)-(%.3f,%.3f)"),
			CanvasSlot->GetAnchors().Minimum.X, CanvasSlot->GetAnchors().Minimum.Y,
			CanvasSlot->GetAnchors().Maximum.X, CanvasSlot->GetAnchors().Maximum.Y)
		: TEXT("none");
	const FString Offsets = CanvasSlot != nullptr
		? FString::Printf(TEXT("(%.3f,%.3f,%.3f,%.3f)"),
			CanvasSlot->GetOffsets().Left, CanvasSlot->GetOffsets().Top,
			CanvasSlot->GetOffsets().Right, CanvasSlot->GetOffsets().Bottom)
		: TEXT("none");
	const FString Alignment = CanvasSlot != nullptr
		? CanvasSlot->GetAlignment().ToString() : TEXT("none");
	return FString::Printf(
		TEXT("panel=%s dragging=%d resizing=%d captured=%d position=(%.3f,%.3f) "
			 "size=(%.3f,%.3f) anchors=%s offsets=%s alignment=%s auto_size=%d"),
		*Panel->GetHudPanelId().ToString(), Panel->bDraggingLayout ? 1 : 0,
		Panel->bResizingLayout ? 1 : 0, Panel->bCapturedInteractionStart ? 1 : 0,
		Position.X, Position.Y, Size.X, Size.Y,
		*Anchors, *Offsets, *Alignment,
		CanvasSlot != nullptr && CanvasSlot->GetAutoSize() ? 1 : 0);
}
#endif
