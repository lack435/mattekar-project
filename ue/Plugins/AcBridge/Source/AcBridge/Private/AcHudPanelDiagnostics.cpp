#include "AcHudPanel.h"
#include "Kit/AcUiWindowFrame.h"

#include "Components/CanvasPanelSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/PanelWidget.h"
#include "Components/SizeBox.h"
#include "Components/Widget.h"
#include "Layout/Geometry.h"
#include "Layout/SlateRect.h"

FAcHudPanelDiagnostics UAcHudPanel::GetHudPanelDiagnostics() const
{
	FAcHudPanelDiagnostics Diagnostics;
	// A panel that takes no HUD layout reports the widget it names (SetHudReportFrame), so tooling finds it.
	if (const UWidget* Reported = HudLayoutRoot != nullptr ? HudLayoutRoot.Get() : HudReportFrame.Get())
	{
		const FGeometry& Frame = Reported->GetCachedGeometry();
		Diagnostics.bHasFrame = true;
		Diagnostics.FrameAbsolutePosition = FVector2D(Frame.GetAbsolutePosition());
		Diagnostics.FrameAbsoluteSize = FVector2D(Frame.GetAbsoluteSize());
	}
	Diagnostics.bAlwaysMovable = IsLayoutInteractionAlwaysEnabled();
	Diagnostics.bResizable = HudResizableRoot != nullptr;
	Diagnostics.bInteractionActive = bDraggingLayout || bResizingLayout;
	// The same predicate NativePaint uses to draw the name strip over fallback chrome.
	Diagnostics.bPaintsNameStrip = (IsHudLayoutUnlocked() || Diagnostics.bAlwaysMovable) &&
		HudLayoutRoot != nullptr && HudDragHandle == nullptr && WindowFrame == nullptr;
	Diagnostics.bCapturedDefaultResizableSize = bCapturedDefaultResizableSize;
	Diagnostics.DefaultResizableSize = DefaultResizableSize;
	return Diagnostics;
}

/**
 * The drag handle's placement relative to the frame. The injected grip is read from its own
 * overlay slot (RebuildWidget), so its constants live in one place; a panel-owned handle is
 * measured from cached geometry, which is only current while the panel and handle are shown.
 */
static void DescribeHudDragHandle(const UWidget* Handle, const UWidget& Frame, bool bShown,
	FAcHudDragHandleFacts& OutFacts)
{
	OutFacts = FAcHudDragHandleFacts();
	if (Handle == nullptr)
	{
		return;
	}
	const USizeBox* HandleBox = Cast<USizeBox>(Handle);
	const UOverlaySlot* OverlaySlot = Cast<UOverlaySlot>(Handle->Slot);
	const UPanelWidget* Parent = Handle->GetParent();
	if (HandleBox != nullptr && OverlaySlot != nullptr && Parent != nullptr &&
		Parent->GetFName() == TEXT("HudLayoutOverlay"))
	{
		OutFacts.Kind = EAcHudDragHandleKind::Injected;
		OutFacts.Size = FVector2D(HandleBox->GetWidthOverride(), HandleBox->GetHeightOverride());
		OutFacts.HorizontalAlignment = OverlaySlot->GetHorizontalAlignment();
		OutFacts.VerticalAlignment = OverlaySlot->GetVerticalAlignment();
		OutFacts.Padding = OverlaySlot->GetPadding();
		return;
	}
	OutFacts.Kind = EAcHudDragHandleKind::PanelOwned;
	if (!bShown || !Handle->IsVisible())
	{
		return;
	}
	const FGeometry& HandleGeometry = Handle->GetCachedGeometry();
	const FVector2D Size = FVector2D(HandleGeometry.GetLocalSize());
	if (Size.X <= 0.0 || Size.Y <= 0.0)
	{
		return;
	}
	const FVector2D Position = FVector2D(
		Frame.GetCachedGeometry().AbsoluteToLocal(HandleGeometry.GetAbsolutePosition()));
	OutFacts.bHasFrameRelativeRect = true;
	OutFacts.FrameRelativeRect = FBox2D(Position, Position + Size);
}

/** A framed window's handle is the frame's title bar, measured like a panel-owned handle. */
static void DescribeWindowFrameTitle(const UAcUiWindowFrame& WindowFrame, const UWidget& Frame, bool bShown,
	FAcHudDragHandleFacts& OutFacts)
{
	OutFacts = FAcHudDragHandleFacts();
	OutFacts.Kind = EAcHudDragHandleKind::PanelOwned;
	const FSlateRect Title = WindowFrame.GetTitleBarRect();
	if (!bShown || Title.GetSize().X <= 0.0f || Title.GetSize().Y <= 0.0f)
	{
		return;
	}
	const FGeometry& FrameGeometry = Frame.GetCachedGeometry();
	const FVector2D Min = FVector2D(FrameGeometry.AbsoluteToLocal(Title.GetTopLeft()));
	const FVector2D Max = FVector2D(FrameGeometry.AbsoluteToLocal(Title.GetBottomRight()));
	OutFacts.bHasFrameRelativeRect = true;
	OutFacts.FrameRelativeRect = FBox2D(Min, Max);
}

/**
 * The first widget from the panel inward to its frame (exclusive) that takes clicks itself
 * outside the frame, or none. Each of them contains the frame, so it reaches outside unless
 * its arranged rect is the frame's own, which is known only once both are laid out. The
 * panel itself is named by its class, the widgets in its tree by their names.
 */
static FName FindRootHitTestWidget(const UUserWidget& Panel, const UWidget& Frame)
{
	TArray<const UWidget*> Chain;
	for (const UPanelWidget* Parent = Frame.GetParent(); Parent != nullptr; Parent = Parent->GetParent())
	{
		Chain.Insert(Parent, 0);
	}
	Chain.Insert(&Panel, 0);
	const FSlateRect FrameRect = Frame.GetCachedGeometry().GetLayoutBoundingRect();
	const bool bFrameLaidOut = FrameRect.GetSize().X > 0.0f && FrameRect.GetSize().Y > 0.0f;
	for (const UWidget* Widget : Chain)
	{
		if (Widget->GetVisibility() != ESlateVisibility::Visible)
		{
			continue;
		}
		const FSlateRect Rect = Widget->GetCachedGeometry().GetLayoutBoundingRect();
		if (bFrameLaidOut && Rect.GetSize().X > 0.0f && Rect.GetSize().Y > 0.0f &&
			Rect.Left >= FrameRect.Left - 1.0f && Rect.Top >= FrameRect.Top - 1.0f &&
			Rect.Right <= FrameRect.Right + 1.0f && Rect.Bottom <= FrameRect.Bottom + 1.0f)
		{
			continue;
		}
		return Widget == &Panel ? Panel.GetClass()->GetFName() : Widget->GetFName();
	}
	return NAME_None;
}

FAcHudPanelLayoutFacts UAcHudPanel::MeasureLayoutFacts()
{
	FAcHudPanelLayoutFacts Facts;
	Facts.bShown = IsEffectivelyShown();
	if (HudLayoutRoot != nullptr)
	{
		Facts.RootHitTestWidget = FindRootHitTestWidget(*this, *HudLayoutRoot);
	}
	Facts.bHasSavedAnchor = bHasSavedLayoutAnchor;
	Facts.SavedAnchor = SavedLayoutAnchor;
	Facts.bAppliedSavedLayout = bAppliedSavedLayout;
	Facts.DefaultPlacementCascade = DefaultPlacementCascade;
	Facts.ElementScale = GetElementScale();
	Facts.bElementCollapsed = IsElementCollapsed();
	Facts.ZoneOptions = GetHudZoneOptions();
	Facts.bTakesZoneWidth = TakesZoneWidth();
	const UCanvasPanelSlot* CanvasSlot = HudLayoutRoot != nullptr
		? Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot) : nullptr;
	if (CanvasSlot == nullptr)
	{
		return Facts;
	}
	Facts.bHasCanvasRoot = true;
	Facts.bCapturedDefault = bCapturedDefaultLayout;
	Facts.DefaultAnchors = DefaultAnchors;
	Facts.DefaultOffsets = DefaultOffsets;
	Facts.DefaultAlignment = DefaultAlignment;
	Facts.bDefaultAutoSize = bDefaultAutoSize;

	// The canvas sizes an auto-size slot by its child's desired size, so measure exactly that.
	HudLayoutRoot->ForceLayoutPrepass();
	Facts.CurrentSize = FVector2D(HudLayoutRoot->GetDesiredSize());
	// A resized window's desired size is its current size; its default is the authored one.
	if (HudResizableRoot.Get() == HudLayoutRoot.Get() && bCapturedDefaultResizableSize)
	{
		Facts.DefaultSize = DefaultResizableSize;
		Facts.SizeSource = EAcHudLayoutSizeSource::ResizableDefault;
	}
	else
	{
		Facts.DefaultSize = Facts.CurrentSize;
		Facts.SizeSource = EAcHudLayoutSizeSource::Measured;
	}

	// The live rect as PersistLayout reads it: the frame in its parent canvas's local space.
	if (Facts.bShown && !Facts.bElementCollapsed && HudLayoutRoot->GetParent())
	{
		const FGeometry& ParentGeometry = HudLayoutRoot->GetParent()->GetCachedGeometry();
		const FGeometry& FrameGeometry = HudLayoutRoot->GetCachedGeometry();
		const FVector2D ParentSize = FVector2D(ParentGeometry.GetLocalSize());
		// As painted: a scaled element's render transform scales its frame (ADR 0046 P5-3).
		const FVector2D Size = FVector2D(FrameGeometry.GetLocalSize()) * AppliedElementScale;
		if (ParentSize.X > 0.0 && ParentSize.Y > 0.0 && Size.X > 0.0 && Size.Y > 0.0)
		{
			const FVector2D Position = FVector2D(
				ParentGeometry.AbsoluteToLocal(FrameGeometry.GetAbsolutePosition()));
			Facts.bHasLiveRect = true;
			Facts.LiveRectLocal = FBox2D(Position, Position + Size);
			Facts.LiveParentSize = ParentSize;
		}
	}
	if (WindowFrame != nullptr)
	{
		DescribeWindowFrameTitle(*WindowFrame, *HudLayoutRoot, Facts.bShown, Facts.DragHandle);
	}
	else
	{
		DescribeHudDragHandle(HudDragHandle, *HudLayoutRoot, Facts.bShown, Facts.DragHandle);
	}
	if (Facts.DragHandle.bHasFrameRelativeRect)
	{
		// Measured in the frame's own (unscaled) space; the frame paints scaled (ADR 0046 P5-3).
		Facts.DragHandle.FrameRelativeRect = FBox2D(Facts.DragHandle.FrameRelativeRect.Min * AppliedElementScale,
			Facts.DragHandle.FrameRelativeRect.Max * AppliedElementScale);
	}
	return Facts;
}
