#include "AcUiLayoutCheck.h"
#include "AcUiHudZones.h"
#include "AcUiWindowManager.h"
#include "AcUiWindowManagerPlacementInternal.h"

#include "Containers/Map.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Math/UnrealMathUtility.h"

/** Overlaps and overflows thinner than this (layout units) are rounding, not findings. */
static constexpr double GAcLayoutMinExtent = 1.0;
/** The live model may differ from Slate's arranged rect by this much (layout units). */
static constexpr double GAcLayoutMismatchTolerance = 0.5;

FBox2D AcUiLayoutCheck::ArrangeCanvasSlot(const FAnchors& Anchors, const FMargin& Offsets,
	const FVector2D& Alignment, bool bAutoSize, const FVector2D& DesiredSize, const FVector2D& ParentSize)
{
	// SConstraintCanvas::ArrangeLayeredChildren, term for term.
	const double AnchorLeft = Anchors.Minimum.X * ParentSize.X;
	const double AnchorTop = Anchors.Minimum.Y * ParentSize.Y;
	const double AnchorRight = Anchors.Maximum.X * ParentSize.X;
	const double AnchorBottom = Anchors.Maximum.Y * ParentSize.Y;
	const bool bHorizontalStretch = Anchors.Minimum.X != Anchors.Maximum.X;
	const bool bVerticalStretch = Anchors.Minimum.Y != Anchors.Maximum.Y;
	const FVector2D SlotSize(Offsets.Right, Offsets.Bottom);
	const FVector2D Size = bAutoSize ? DesiredSize : SlotSize;
	const FVector2D AlignmentOffset = Size * Alignment;
	FVector2D Position = FVector2D::ZeroVector;
	FVector2D LocalSize = FVector2D::ZeroVector;
	if (bHorizontalStretch)
	{
		Position.X = AnchorLeft + Offsets.Left;
		LocalSize.X = AnchorRight - Position.X - Offsets.Right;
	}
	else
	{
		Position.X = AnchorLeft + Offsets.Left - AlignmentOffset.X;
		LocalSize.X = Size.X;
	}
	if (bVerticalStretch)
	{
		Position.Y = AnchorTop + Offsets.Top;
		LocalSize.Y = AnchorBottom - Position.Y - Offsets.Bottom;
	}
	else
	{
		Position.Y = AnchorTop + Offsets.Top - AlignmentOffset.Y;
		LocalSize.Y = Size.Y;
	}
	return FBox2D(Position, Position + LocalSize);
}

FBox2D AcUiLayoutCheck::ArrangeSavedAnchor(const FVector2D& Anchor, const FVector2D& Size,
	const FVector2D& ParentSize)
{
	// UAcHudPanel::ApplyViewportRelativeLayout's clamp.
	const FVector2D Centre = AcUiClampSavedCentre(Anchor, ParentSize, Size);
	// The panel then sits on a point anchor at Centre / ParentSize with alignment (0.5, 0.5).
	const FAnchors PointAnchor(static_cast<float>(Centre.X / ParentSize.X), static_cast<float>(Centre.Y / ParentSize.Y));
	return ArrangeCanvasSlot(PointAnchor, FMargin(0.0f),
		FVector2D(0.5, 0.5), true, Size, ParentSize);
}

FVector2D AcUiLayoutCheck::LayoutSizeFor(const FIntPoint& Pixels, float CurveScale, float UiScale)
{
	const double Scale = static_cast<double>(CurveScale) * static_cast<double>(UiScale);
	if (Scale <= 0.0)
	{
		return FVector2D::ZeroVector;
	}
	return FVector2D(Pixels.X / Scale, Pixels.Y / Scale);
}

const TCHAR* AcUiLayoutCheck::FindUnmeasuredReason(const FAcHudPanelLayoutFacts& Facts, ESource Source)
{
	if (!Facts.bHasCanvasRoot)
	{
		return TEXT("no_canvas_root");
	}
	if (!Facts.bCapturedDefault)
	{
		return TEXT("no_captured_default");
	}
	// A panel reads its saved layout on its first shown tick; until then only defaults are known.
	if (Source == ESource::Current && !Facts.bAppliedSavedLayout)
	{
		return TEXT("saved_layout_not_loaded");
	}
	// ADR 0046 P5-3: the player hid it; it takes no room on screen.
	if (Source == ESource::Current && Facts.bElementCollapsed)
	{
		return TEXT("hidden_by_player");
	}
	// A hidden panel's measured size is its current content's, which a closed panel may have
	// collapsed (a hidden action bar measures 720x10); placing that would hide real findings.
	// An authored resizable size does not depend on content, so it is still placed.
	if (!Facts.bShown && Facts.SizeSource == EAcHudLayoutSizeSource::Measured)
	{
		return TEXT("hidden_measured");
	}
	const FVector2D Size = Source == ESource::Default ? Facts.DefaultSize : Facts.CurrentSize;
	if (Size.X <= 0.0 || Size.Y <= 0.0)
	{
		return TEXT("zero_size");
	}
	return nullptr;
}

/**
 * #2402, #2454: the Default layout's size for a frame whose look the HUD's options change (the vitals' row, their
 * Compact style): the shipped HUD's (Standard, Stacked) reserved size, since the measured size is the live look's. A
 * frame's look follows the options when it takes its zone's width or its reserved size differs from the shipped one.
 * False for any other frame.
 */
static bool FindStackedDefaultSize(FName Id, const FAcHudPanelLayoutFacts& Facts, const FVector2D& ParentSize,
	FVector2D& OutSize)
{
	FAcUiHudZoneSlot Zone;
	if (!AcUiHudZones::FindSlot(Id, ParentSize, Zone, FAcUiHudZoneOptions()))
	{
		return false;
	}
	FAcUiHudZoneSlot Live;
	const bool bResized = AcUiHudZones::FindSlot(Id, ParentSize, Live, Facts.ZoneOptions) &&
		!Live.Reserved.Equals(Zone.Reserved, 0.01);
	if (!Facts.bTakesZoneWidth && !bResized)
	{
		return false;
	}
	OutSize = Zone.Reserved;
	return true;
}

static FBox2D PlaceFacts(FName Id, const FAcHudPanelLayoutFacts& Facts, const FVector2D& ParentSize,
	AcUiLayoutCheck::ESource Source)
{
	if (Source == AcUiLayoutCheck::ESource::Current && Facts.DefaultPlacementCascade != INDEX_NONE)
	{
		// At its default placement, a window is placed again for each viewport (ADR 0046 S13).
		const FVector2D TopLeft = UAcUiWindowManager::ComputeDefaultWindowTopLeft(
			ParentSize, Facts.CurrentSize, Facts.DefaultPlacementCascade);
		return FBox2D(TopLeft, TopLeft + Facts.CurrentSize);
	}
	// ADR 0046 P5-3: the Current layout is the element as it paints, scaled (UAcHudPanel::ApplyElementAppearance).
	const double Scale = Source == AcUiLayoutCheck::ESource::Current ? Facts.ElementScale : 1.0;
	const bool bScaled = !FMath::IsNearlyEqual(Scale, 1.0);
	// The zone for the HUD's options (#2402: the vitals' layout moves the column under them): the live options for the
	// Current layout, the shipped HUD's (Stacked) for the Default one.
	const bool bDefault = Source == AcUiLayoutCheck::ESource::Default;
	FAcUiHudZoneSlot Zone;
	const bool bHasZone = AcUiHudZones::FindSlot(Id, ParentSize, Zone,
		bDefault ? FAcUiHudZoneOptions() : Facts.ZoneOptions);
	FVector2D Size = bDefault ? Facts.DefaultSize : Facts.CurrentSize;
	if (bDefault)
	{
		FindStackedDefaultSize(Id, Facts, ParentSize, Size);
	}
	else if (Facts.bTakesZoneWidth && bHasZone)
	{
		// #2402: the vitals' row is as wide as its zone on each viewport (UAcVitalsWidget).
		Size.X = Zone.Reserved.X;
	}
	if (Source == AcUiLayoutCheck::ESource::Current && Facts.bHasSavedAnchor)
	{
		// The centre is clamped for the scaled frame, which then scales about that centre.
		return AcUiLayoutCheck::ArrangeSavedAnchor(Facts.SavedAnchor, Size * Scale, ParentSize);
	}
	FAnchors Anchors = Facts.DefaultAnchors;
	FMargin Offsets = Facts.DefaultOffsets;
	FVector2D Alignment = Facts.DefaultAlignment;
	if (AcUiHudZones::IsZonePlaceable(Facts.DefaultAnchors) && bHasZone)
	{
		// ADR 0046 P4: a zoned panel at its authored place sits at its zone's slot for this viewport
		// (UAcHudPanel::ApplyHudZoneDefault: the point anchor, alignment and offset; its own size kept).
		// A skin that stretches its frame keeps its authored slot, as the panel does.
		Anchors = FAnchors(static_cast<float>(Zone.Anchor.X), static_cast<float>(Zone.Anchor.Y));
		Offsets = FMargin(static_cast<float>(Zone.Offset.X), static_cast<float>(Zone.Offset.Y),
			Facts.DefaultOffsets.Right, Facts.DefaultOffsets.Bottom);
		Alignment = Zone.Alignment;
	}
	const FBox2D Layout = AcUiLayoutCheck::ArrangeCanvasSlot(Anchors, Offsets, Alignment, Facts.bDefaultAutoSize, Size,
		ParentSize);
	if (!bScaled || !AcUiHudZones::IsZonePlaceable(Anchors))
	{
		return Layout;
	}
	// Scaled away from its slot's alignment point, then kept on the viewport.
	const FBox2D Painted = AcUiScaleAboutAlignment(Layout, Alignment, Scale);
	return Painted.ShiftBy(AcUiKeepOnViewportShift(Painted, ParentSize));
}

bool AcUiLayoutCheck::Place(const FPanelInput& Input, const FVector2D& ParentSize, ESource Source,
	FBox2D& OutRect)
{
	OutRect = FBox2D(ForceInit);
	if (!Input.UnmeasuredReason.IsEmpty() || FindUnmeasuredReason(Input.Facts, Source) != nullptr ||
		ParentSize.X <= 0.0 || ParentSize.Y <= 0.0)
	{
		return false;
	}
	OutRect = PlaceFacts(Input.Id, Input.Facts, ParentSize, Source);
	return true;
}

bool AcUiLayoutCheck::PlaceLive(const FPanelInput& Input, FBox2D& OutRect)
{
	OutRect = FBox2D(ForceInit);
	if (!Input.Facts.bHasLiveRect)
	{
		return false;
	}
	return Place(Input, Input.Facts.LiveParentSize, ESource::Current, OutRect);
}

/** One axis of a child in an overlay slot: returns the start, writes the extent. */
static double AlignInSlot(double FrameMin, double FrameExtent, double PaddingMin, double PaddingMax,
	double ChildExtent, bool bFill, double Fraction, double& OutExtent)
{
	const double Available = FrameExtent - PaddingMin - PaddingMax;
	OutExtent = bFill ? Available : ChildExtent;
	return FrameMin + PaddingMin + (bFill ? 0.0 : (Available - ChildExtent) * Fraction);
}

static double HorizontalFraction(EHorizontalAlignment Alignment)
{
	return Alignment == HAlign_Center ? 0.5 : Alignment == HAlign_Right ? 1.0 : 0.0;
}

static double VerticalFraction(EVerticalAlignment Alignment)
{
	return Alignment == VAlign_Center ? 0.5 : Alignment == VAlign_Bottom ? 1.0 : 0.0;
}

bool AcUiLayoutCheck::PlaceDragHandle(const FAcHudDragHandleFacts& Handle, const FBox2D& Frame,
	FBox2D& OutRect)
{
	OutRect = FBox2D(ForceInit);
	if (Handle.Kind == EAcHudDragHandleKind::PanelOwned && Handle.bHasFrameRelativeRect)
	{
		OutRect = FBox2D(Frame.Min + Handle.FrameRelativeRect.Min, Frame.Min + Handle.FrameRelativeRect.Max);
		return true;
	}
	if (Handle.Kind != EAcHudDragHandleKind::Injected || Handle.Size.X <= 0.0 || Handle.Size.Y <= 0.0)
	{
		return false;
	}
	// The injected grip sits in an overlay that fills the frame (RebuildWidget).
	const FVector2D FrameSize = Frame.GetSize();
	FVector2D Size = FVector2D::ZeroVector;
	const FVector2D Min(
		AlignInSlot(Frame.Min.X, FrameSize.X, Handle.Padding.Left, Handle.Padding.Right, Handle.Size.X,
			Handle.HorizontalAlignment == HAlign_Fill, HorizontalFraction(Handle.HorizontalAlignment), Size.X),
		AlignInSlot(Frame.Min.Y, FrameSize.Y, Handle.Padding.Top, Handle.Padding.Bottom, Handle.Size.Y,
			Handle.VerticalAlignment == VAlign_Fill, VerticalFraction(Handle.VerticalAlignment), Size.Y));
	OutRect = FBox2D(Min, Min + Size);
	return true;
}

AcUiLayoutCheck::ESeverity AcUiLayoutCheck::OverlapSeverity(const FPanelInput& A, const FPanelInput& B)
{
	if (!A.bRegistered || !B.bRegistered)
	{
		return ESeverity::Info;
	}
	constexpr ESeverity Info = ESeverity::Info;
	constexpr ESeverity Warn = ESeverity::Warning;
	constexpr ESeverity Error = ESeverity::Error;
	// Rows and columns in EAcUiTier order: Hud, Window, Contextual, Shell. Shells cover the
	// viewport by design, so anything under one is only informational.
	static constexpr ESeverity Table[4][4] = {
		{Error, Warn, Warn, Info},
		{Warn, Info, Warn, Info},
		{Warn, Warn, Info, Info},
		{Info, Info, Info, Info},
	};
	return Table[static_cast<int32>(A.Tier)][static_cast<int32>(B.Tier)];
}

static bool IntersectRects(const FBox2D& A, const FBox2D& B, FBox2D& OutIntersection)
{
	const FVector2D Min(FMath::Max(A.Min.X, B.Min.X), FMath::Max(A.Min.Y, B.Min.Y));
	const FVector2D Max(FMath::Min(A.Max.X, B.Max.X), FMath::Min(A.Max.Y, B.Max.Y));
	OutIntersection = FBox2D(Min, Max);
	return Max.X - Min.X >= GAcLayoutMinExtent && Max.Y - Min.Y >= GAcLayoutMinExtent;
}

/**
 * A HUD zone set inside another's frame by design (AcUiHudZones::GetHostId: #2248, the link status dot in the
 * radar's corner), wholly inside it here: not a finding to fix, so informational.
 */
static bool IsNestedByDesign(FName A, const FBox2D& RectA, FName B, const FBox2D& RectB)
{
	const auto Inside = [](const FBox2D& Inner, const FBox2D& Outer)
	{
		return Inner.Min.X >= Outer.Min.X - GAcLayoutMinExtent && Inner.Min.Y >= Outer.Min.Y - GAcLayoutMinExtent &&
			Inner.Max.X <= Outer.Max.X + GAcLayoutMinExtent && Inner.Max.Y <= Outer.Max.Y + GAcLayoutMinExtent;
	};
	return (AcUiHudZones::GetHostId(A) == B && !B.IsNone() && Inside(RectA, RectB)) ||
		(AcUiHudZones::GetHostId(B) == A && !A.IsNone() && Inside(RectB, RectA));
}

static double RectArea(const FBox2D& Rect)
{
	const FVector2D Size = Rect.GetSize();
	return FMath::Max(0.0, Size.X) * FMath::Max(0.0, Size.Y);
}

/** Per-edge overflow beyond [0, Viewport]; true when any edge overflows by a whole unit. */
static bool MeasureOverflow(const FBox2D& Rect, const FVector2D& Viewport, AcUiLayoutCheck::FOverflow& OutOverflow)
{
	OutOverflow.Left = FMath::Max(0.0, -Rect.Min.X);
	OutOverflow.Top = FMath::Max(0.0, -Rect.Min.Y);
	OutOverflow.Right = FMath::Max(0.0, Rect.Max.X - Viewport.X);
	OutOverflow.Bottom = FMath::Max(0.0, Rect.Max.Y - Viewport.Y);
	return FMath::Max(FMath::Max(OutOverflow.Left, OutOverflow.Top),
		FMath::Max(OutOverflow.Right, OutOverflow.Bottom)) >= GAcLayoutMinExtent;
}

static bool IsVisibleOnScreen(const FBox2D& Rect, const FVector2D& Viewport)
{
	FBox2D Visible(ForceInit);
	return IntersectRects(Rect, FBox2D(FVector2D::ZeroVector, Viewport), Visible);
}

static double OverflowTotal(const AcUiLayoutCheck::FOverflow& Overflow)
{
	return Overflow.Left + Overflow.Top + Overflow.Right + Overflow.Bottom;
}

/** How bad a finding is within its group: the worst case has the largest. */
static double FindingScore(const AcUiLayoutCheck::FFinding& Finding)
{
	switch (Finding.Kind)
	{
	case AcUiLayoutCheck::EFindingKind::Overlap: return Finding.Area;
	case AcUiLayoutCheck::EFindingKind::Offscreen:
	case AcUiLayoutCheck::EFindingKind::DragHandleOffscreen: return OverflowTotal(Finding.Overflow);
	case AcUiLayoutCheck::EFindingKind::ModelMismatch: return Finding.Delta;
	case AcUiLayoutCheck::EFindingKind::RootHitTestable: return 0.0;
	case AcUiLayoutCheck::EFindingKind::SharedWindowZ: return 0.0;
	case AcUiLayoutCheck::EFindingKind::ContentOverflow: return Finding.Shortfall;
	}
	return 0.0;
}

static bool UiLayoutIsShownWindow(const AcUiLayoutCheck::FPanelInput& Input)
{
	return Input.bRegistered && Input.Facts.bShown && Input.ZOrder != INDEX_NONE &&
		(Input.Tier == EAcUiTier::Window || Input.Tier == EAcUiTier::Contextual);
}

/** Every pair of shown windows at one z-order (a live fact, like a hit-testable root). */
static void UiLayoutCheckSharedWindowZ(const TArray<AcUiLayoutCheck::FPanelInput>& Inputs, int32 CaseIndex,
	TArray<AcUiLayoutCheck::FFinding>& OutFindings)
{
	using namespace AcUiLayoutCheck;
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		if (!UiLayoutIsShownWindow(Inputs[Index]))
		{
			continue;
		}
		for (int32 Other = Index + 1; Other < Inputs.Num(); ++Other)
		{
			if (!UiLayoutIsShownWindow(Inputs[Other]) || Inputs[Other].ZOrder != Inputs[Index].ZOrder)
			{
				continue;
			}
			FFinding Shared;
			Shared.Kind = EFindingKind::SharedWindowZ;
			Shared.Severity = ESeverity::Error;
			Shared.A = Inputs[Index].Id;
			Shared.B = Inputs[Other].Id;
			Shared.WorstCase = CaseIndex;
			Shared.Rect = Inputs[Index].Facts.LiveRectLocal;
			Shared.ZOrder = Inputs[Index].ZOrder;
			OutFindings.Add(Shared);
		}
	}
}

/**
 * ADR 0046 P3: each docked group of the current layout laid out again for a viewport of LayoutSize
 * (bLiveParent: its host's live canvas), exactly as the window manager lays it out
 * (UAcUiWindowManager::MakeDockInputs, ComputeDockedLayout): a movable host and its docked guests
 * take their docked rects there. A guest that does not dock there keeps its own placement.
 */
static void UiLayoutProjectDockGroups(const TArray<AcUiLayoutCheck::FPanelInput>& Inputs, const FVector2D& LayoutSize,
	bool bLiveParent, TArray<FBox2D>& InOutRects, TArray<bool>& InOutPlaced, TSet<int32>& OutProjected)
{
	for (int32 HostIndex = 0; HostIndex < Inputs.Num(); ++HostIndex)
	{
		const AcUiLayoutCheck::FPanelInput& HostInput = Inputs[HostIndex];
		const FVector2D Size = bLiveParent ? HostInput.Facts.LiveParentSize : LayoutSize;
		if (!HostInput.Dock.bHost || !HostInput.Facts.bShown || Size.X <= 0.0 || Size.Y <= 0.0)
		{
			continue;
		}
		FAcUiDockInputs DockInputs = UAcUiWindowManager::MakeDockInputs(HostInput.Dock.Group, Size);
		DockInputs.bQuiet = true;
		const FAcUiDockedLayout Layout = UAcUiWindowManager::ComputeDockedLayout(DockInputs);
		if (!HostInput.Dock.Group.bHostFixed)
		{
			InOutRects[HostIndex] = Layout.HostRect;
			InOutPlaced[HostIndex] = true;
			OutProjected.Add(HostIndex);
		}
		for (const FAcUiDockedWindow& Window : Layout.Guests)
		{
			const int32 GuestIndex = Inputs.IndexOfByPredicate(
				[&Window](const AcUiLayoutCheck::FPanelInput& Input) { return Input.Id == Window.Id; });
			if (GuestIndex != INDEX_NONE && Window.IsDocked())
			{
				InOutRects[GuestIndex] = Window.Rect;
				InOutPlaced[GuestIndex] = true;
				OutProjected.Add(GuestIndex);
			}
		}
	}
}

static void CheckOneCase(const TArray<AcUiLayoutCheck::FPanelInput>& Inputs, const AcUiLayoutCheck::FCase& Case,
	int32 CaseIndex, AcUiLayoutCheck::ESource Source, TArray<AcUiLayoutCheck::FFinding>& OutFindings)
{
	using namespace AcUiLayoutCheck;
	TArray<FBox2D> Rects;
	TArray<bool> Placed;
	// A root that takes clicks is a live fact of any constructed panel, placed or not.
	for (const FPanelInput& Input : Inputs)
	{
		if (Case.bLive && Input.Facts.bShown && !Input.Facts.RootHitTestWidget.IsNone())
		{
			FFinding Root;
			Root.Kind = EFindingKind::RootHitTestable;
			Root.Severity = ESeverity::Error;
			Root.A = Input.Id;
			Root.WorstCase = CaseIndex;
			Root.Rect = FBox2D(FVector2D::ZeroVector, Case.LayoutSize);
			Root.Widget = Input.Facts.RootHitTestWidget;
			OutFindings.Add(Root);
		}
	}
	if (Case.bLive)
	{
		UiLayoutCheckSharedWindowZ(Inputs, CaseIndex, OutFindings);
		for (const FPanelInput& Input : Inputs)
		{
			if (!Input.Facts.bShown)
			{
				continue;
			}
			for (const FContentOverflow& Overflow : Input.ContentOverflows)
			{
				FFinding Content;
				Content.Kind = EFindingKind::ContentOverflow;
				Content.Severity = ESeverity::Warning;
				Content.A = Input.Id;
				Content.WorstCase = CaseIndex;
				Content.Rect = Overflow.Rect;
				Content.Text = Overflow.Text;
				Content.Shortfall = Overflow.Shortfall;
				OutFindings.Add(Content);
			}
		}
	}
	for (const FPanelInput& Input : Inputs)
	{
		FBox2D Rect(ForceInit);
		Placed.Add(Place(Input, Case.LayoutSize, Source, Rect));
		Rects.Add(Rect);
	}
	// The current layout's docked groups as docking lays them out in this case, and in the live case
	// what the model says Slate should show now.
	TArray<FBox2D> LiveRects;
	TArray<bool> LivePlaced;
	TSet<int32> Projected;
	TSet<int32> LiveProjected;
	if (Source == ESource::Current)
	{
		UiLayoutProjectDockGroups(Inputs, Case.LayoutSize, false, Rects, Placed, Projected);
		if (Case.bLive)
		{
			LiveRects.Init(FBox2D(ForceInit), Inputs.Num());
			LivePlaced.Init(false, Inputs.Num());
			UiLayoutProjectDockGroups(Inputs, FVector2D::ZeroVector, true, LiveRects, LivePlaced, LiveProjected);
		}
	}
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		if (!Placed[Index])
		{
			continue;
		}
		const FPanelInput& Input = Inputs[Index];
		FFinding Body;
		Body.Kind = EFindingKind::Offscreen;
		Body.A = Input.Id;
		Body.WorstCase = CaseIndex;
		Body.Rect = Rects[Index];
		if (MeasureOverflow(Rects[Index], Case.LayoutSize, Body.Overflow))
		{
			Body.Severity = IsVisibleOnScreen(Rects[Index], Case.LayoutSize) ? ESeverity::Warning : ESeverity::Error;
			OutFindings.Add(Body);
		}
		FFinding Handle;
		Handle.Kind = EFindingKind::DragHandleOffscreen;
		Handle.Severity = ESeverity::Error;
		Handle.A = Input.Id;
		Handle.WorstCase = CaseIndex;
		if (PlaceDragHandle(Input.Facts.DragHandle, Rects[Index], Handle.Rect) &&
			!IsVisibleOnScreen(Handle.Rect, Case.LayoutSize))
		{
			MeasureOverflow(Handle.Rect, Case.LayoutSize, Handle.Overflow);
			OutFindings.Add(Handle);
		}
		for (int32 Other = Index + 1; Other < Inputs.Num(); ++Other)
		{
			FFinding Overlap;
			if (!Placed[Other] || !IntersectRects(Rects[Index], Rects[Other], Overlap.Rect))
			{
				continue;
			}
			Overlap.Kind = EFindingKind::Overlap;
			Overlap.Severity = IsNestedByDesign(Input.Id, Rects[Index], Inputs[Other].Id, Rects[Other])
				? ESeverity::Info : OverlapSeverity(Input, Inputs[Other]);
			Overlap.A = Input.Id;
			Overlap.B = Inputs[Other].Id;
			Overlap.WorstCase = CaseIndex;
			Overlap.Area = RectArea(Overlap.Rect);
			const double Smaller = FMath::Min(RectArea(Rects[Index]), RectArea(Rects[Other]));
			Overlap.Fraction = Smaller > 0.0 ? Overlap.Area / Smaller : 0.0;
			OutFindings.Add(Overlap);
		}
		FFinding Mismatch;
		const bool bLiveProjected = LiveProjected.Contains(Index) && Input.Facts.bHasLiveRect;
		if (bLiveProjected)
		{
			Mismatch.Expected = LiveRects[Index];
		}
		if (Case.bLive && (bLiveProjected || PlaceLive(Input, Mismatch.Expected)))
		{
			const FBox2D& Live = Input.Facts.LiveRectLocal;
			Mismatch.Delta = FMath::Max(
				FMath::Max(FMath::Abs(Live.Min.X - Mismatch.Expected.Min.X), FMath::Abs(Live.Min.Y - Mismatch.Expected.Min.Y)),
				FMath::Max(FMath::Abs(Live.Max.X - Mismatch.Expected.Max.X), FMath::Abs(Live.Max.Y - Mismatch.Expected.Max.Y)));
			if (Mismatch.Delta > GAcLayoutMismatchTolerance)
			{
				Mismatch.Kind = EFindingKind::ModelMismatch;
				Mismatch.Severity = ESeverity::Warning;
				Mismatch.A = Input.Id;
				Mismatch.WorstCase = CaseIndex;
				Mismatch.Rect = Live;
				OutFindings.Add(Mismatch);
			}
		}
	}
}

static bool UiLayoutFindingPassesFilter(const AcUiLayoutCheck::FFinding& Finding, const TArray<FName>& Panels)
{
	return Panels.IsEmpty() || Panels.Contains(Finding.A) || (!Finding.B.IsNone() && Panels.Contains(Finding.B));
}

AcUiLayoutCheck::FReport AcUiLayoutCheck::Check(TArray<FPanelInput> Inputs, TArray<FCase> Cases,
	const FOptions& Options)
{
	FReport Report;
	Report.Options = Options;
	for (FPanelInput& Input : Inputs)
	{
		if (Input.UnmeasuredReason.IsEmpty())
		{
			if (const TCHAR* Reason = FindUnmeasuredReason(Input.Facts, Options.Source))
			{
				Input.UnmeasuredReason = Reason;
			}
		}
	}
	Report.Inputs = MoveTemp(Inputs);
	Report.Cases = MoveTemp(Cases);

	TMap<FString, int32> GroupIndex;
	for (int32 CaseIndex = 0; CaseIndex < Report.Cases.Num(); ++CaseIndex)
	{
		TArray<FFinding> CaseFindings;
		CheckOneCase(Report.Inputs, Report.Cases[CaseIndex], CaseIndex, Options.Source, CaseFindings);
		int32 Count = 0;
		for (const FFinding& Finding : CaseFindings)
		{
			if (!UiLayoutFindingPassesFilter(Finding, Options.Panels))
			{
				continue;
			}
			++Count;
			// A panel can cut off several texts, the same text in two places among them: each
			// is its own finding. Content overflow is live-only, so its box is stable.
			FString Key = FString::Printf(TEXT("%d|%s|%s"), static_cast<int32>(Finding.Kind),
				*Finding.A.ToString(), *Finding.B.ToString());
			if (Finding.Kind == EFindingKind::ContentOverflow)
			{
				Key += FString::Printf(TEXT("|%s|%.0f,%.0f"), *Finding.Text, Finding.Rect.Min.X, Finding.Rect.Min.Y);
			}
			if (const int32* Existing = GroupIndex.Find(Key))
			{
				FFinding& Group = Report.Findings[*Existing];
				const ESeverity Severity = FMath::Max(Group.Severity, Finding.Severity);
				const int32 CaseCount = Group.CaseCount + 1;
				if (FindingScore(Finding) > FindingScore(Group))
				{
					Group = Finding;
				}
				Group.Severity = Severity;
				Group.CaseCount = CaseCount;
				continue;
			}
			GroupIndex.Add(Key, Report.Findings.Add(Finding));
		}
		Report.CaseFindingCounts.Add(Count);
	}
	for (const FFinding& Finding : Report.Findings)
	{
		switch (Finding.Severity)
		{
		case ESeverity::Error: ++Report.ErrorCount; break;
		case ESeverity::Warning: ++Report.WarningCount; break;
		case ESeverity::Info: ++Report.InfoCount; break;
		}
	}
	return Report;
}

const TCHAR* AcUiLayoutCheck::SourceJsonName(ESource Source)
{
	return Source == ESource::Current ? TEXT("current") : TEXT("default");
}

const TCHAR* AcUiLayoutCheck::FindingKindJsonName(EFindingKind Kind)
{
	switch (Kind)
	{
	case EFindingKind::Overlap: return TEXT("overlap");
	case EFindingKind::Offscreen: return TEXT("offscreen");
	case EFindingKind::DragHandleOffscreen: return TEXT("drag_handle_offscreen");
	case EFindingKind::ModelMismatch: return TEXT("model_mismatch");
	case EFindingKind::RootHitTestable: return TEXT("root_hit_testable");
	case EFindingKind::SharedWindowZ: return TEXT("shared_window_z");
	case EFindingKind::ContentOverflow: return TEXT("content_overflow");
	}
	return TEXT("overlap");
}

const TCHAR* AcUiLayoutCheck::SeverityJsonName(ESeverity Severity)
{
	switch (Severity)
	{
	case ESeverity::Error: return TEXT("error");
	case ESeverity::Warning: return TEXT("warning");
	case ESeverity::Info: return TEXT("info");
	}
	return TEXT("info");
}

static const TCHAR* UiTierName(EAcUiTier Tier)
{
	switch (Tier)
	{
	case EAcUiTier::Hud: return TEXT("hud");
	case EAcUiTier::Window: return TEXT("window");
	case EAcUiTier::Contextual: return TEXT("contextual");
	case EAcUiTier::Shell: return TEXT("shell");
	}
	return TEXT("hud");
}

static const TCHAR* UiAlignmentName(EHorizontalAlignment Alignment)
{
	switch (Alignment)
	{
	case HAlign_Left: return TEXT("left");
	case HAlign_Center: return TEXT("center");
	case HAlign_Right: return TEXT("right");
	case HAlign_Fill: return TEXT("fill");
	}
	return TEXT("fill");
}

static const TCHAR* UiAlignmentName(EVerticalAlignment Alignment)
{
	switch (Alignment)
	{
	case VAlign_Top: return TEXT("top");
	case VAlign_Center: return TEXT("center");
	case VAlign_Bottom: return TEXT("bottom");
	case VAlign_Fill: return TEXT("fill");
	}
	return TEXT("fill");
}

/** Numbers with a fixed number of decimals (the JSON writer would print 17 digits). */
static TSharedPtr<FJsonValue> UiLayoutNumber(double Value, int32 Decimals = 1)
{
	const FString Text = Decimals >= 3 ? FString::Printf(TEXT("%.3f"), Value)
		: Decimals == 2 ? FString::Printf(TEXT("%.2f"), Value) : FString::Printf(TEXT("%.1f"), Value);
	return MakeShared<FJsonValueNumberString>(Text);
}

static TArray<TSharedPtr<FJsonValue>> UiLayoutNumbers(std::initializer_list<double> Values, int32 Decimals = 1)
{
	TArray<TSharedPtr<FJsonValue>> Array;
	for (const double Value : Values)
	{
		Array.Add(UiLayoutNumber(Value, Decimals));
	}
	return Array;
}

static TArray<TSharedPtr<FJsonValue>> UiLayoutRect(const FBox2D& Rect)
{
	const FVector2D Size = Rect.GetSize();
	return UiLayoutNumbers({Rect.Min.X, Rect.Min.Y, Size.X, Size.Y});
}

static TArray<TSharedPtr<FJsonValue>> UiLayoutIntegers(const FIntPoint& Point)
{
	TArray<TSharedPtr<FJsonValue>> Array;
	Array.Add(MakeShared<FJsonValueNumber>(Point.X));
	Array.Add(MakeShared<FJsonValueNumber>(Point.Y));
	return Array;
}

static TSharedRef<FJsonObject> DragHandleToJson(const FAcHudDragHandleFacts& Handle)
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	switch (Handle.Kind)
	{
	case EAcHudDragHandleKind::None:
		Json->SetStringField(TEXT("kind"), TEXT("none"));
		break;
	case EAcHudDragHandleKind::Injected:
		Json->SetStringField(TEXT("kind"), TEXT("injected"));
		Json->SetArrayField(TEXT("size"), UiLayoutNumbers({Handle.Size.X, Handle.Size.Y}));
		Json->SetStringField(TEXT("h_align"), UiAlignmentName(Handle.HorizontalAlignment));
		Json->SetStringField(TEXT("v_align"), UiAlignmentName(Handle.VerticalAlignment));
		Json->SetArrayField(TEXT("padding"), UiLayoutNumbers({Handle.Padding.Left, Handle.Padding.Top,
			Handle.Padding.Right, Handle.Padding.Bottom}));
		break;
	case EAcHudDragHandleKind::PanelOwned:
		Json->SetStringField(TEXT("kind"), TEXT("panel_owned"));
		// Measured only while the panel and its handle are shown; unmodelled otherwise.
		if (Handle.bHasFrameRelativeRect)
		{
			Json->SetArrayField(TEXT("frame_rect"), UiLayoutRect(Handle.FrameRelativeRect));
		}
		else
		{
			Json->SetField(TEXT("frame_rect"), MakeShared<FJsonValueNull>());
		}
		break;
	}
	return Json;
}

static TSharedRef<FJsonObject> UiLayoutPanelToJson(const AcUiLayoutCheck::FPanelInput& Input,
	AcUiLayoutCheck::ESource Source)
{
	const FAcHudPanelLayoutFacts& Facts = Input.Facts;
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("id"), Input.Id.ToString());
	if (Input.bRegistered)
	{
		Json->SetStringField(TEXT("tier"), UiTierName(Input.Tier));
	}
	else
	{
		Json->SetField(TEXT("tier"), MakeShared<FJsonValueNull>());
	}
	Json->SetBoolField(TEXT("shown"), Facts.bShown);
	const bool bDefault = Source == AcUiLayoutCheck::ESource::Default;
	FVector2D Size = bDefault ? Facts.DefaultSize : Facts.CurrentSize;
	// #2402: the Default layout reports the stacked vitals it places (their size does not depend on the viewport).
	const bool bStackedDefault = bDefault &&
		FindStackedDefaultSize(Input.Id, Facts, AcUiHudZones::GReferenceViewport, Size);
	Json->SetArrayField(TEXT("size"), UiLayoutNumbers({Size.X, Size.Y}));
	Json->SetStringField(TEXT("size_source"), bStackedDefault ? TEXT("zone_default")
		: bDefault && Facts.SizeSource == EAcHudLayoutSizeSource::ResizableDefault
		? TEXT("resizable_default") : TEXT("measured"));
	Json->SetArrayField(TEXT("anchors"), UiLayoutNumbers({Facts.DefaultAnchors.Minimum.X,
		Facts.DefaultAnchors.Minimum.Y, Facts.DefaultAnchors.Maximum.X, Facts.DefaultAnchors.Maximum.Y}, 3));
	Json->SetArrayField(TEXT("offsets"), UiLayoutNumbers({Facts.DefaultOffsets.Left, Facts.DefaultOffsets.Top,
		Facts.DefaultOffsets.Right, Facts.DefaultOffsets.Bottom}));
	Json->SetArrayField(TEXT("alignment"), UiLayoutNumbers({Facts.DefaultAlignment.X, Facts.DefaultAlignment.Y}, 3));
	Json->SetBoolField(TEXT("auto_size"), Facts.bDefaultAutoSize);
	if (Facts.DefaultPlacementCascade != INDEX_NONE)
	{
		Json->SetNumberField(TEXT("default_placement"), Facts.DefaultPlacementCascade);
	}
	if (Facts.bHasSavedAnchor)
	{
		Json->SetArrayField(TEXT("saved_anchor"), UiLayoutNumbers({Facts.SavedAnchor.X, Facts.SavedAnchor.Y}, 3));
	}
	else
	{
		Json->SetField(TEXT("saved_anchor"), MakeShared<FJsonValueNull>());
	}
	Json->SetObjectField(TEXT("drag_handle"), DragHandleToJson(Facts.DragHandle));
	if (Input.ZOrder == INDEX_NONE)
	{
		Json->SetField(TEXT("z"), MakeShared<FJsonValueNull>());
	}
	else
	{
		Json->SetNumberField(TEXT("z"), Input.ZOrder);
	}
	return Json;
}

static TSharedRef<FJsonObject> UiLayoutFindingToJson(const AcUiLayoutCheck::FFinding& Finding,
	const TArray<AcUiLayoutCheck::FCase>& Cases)
{
	using namespace AcUiLayoutCheck;
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("kind"), FindingKindJsonName(Finding.Kind));
	Json->SetStringField(TEXT("severity"), SeverityJsonName(Finding.Severity));
	Json->SetStringField(TEXT("a"), Finding.A.ToString());
	if (Finding.B.IsNone())
	{
		Json->SetField(TEXT("b"), MakeShared<FJsonValueNull>());
	}
	else
	{
		Json->SetStringField(TEXT("b"), Finding.B.ToString());
	}
	Json->SetNumberField(TEXT("cases"), Finding.CaseCount);
	Json->SetStringField(TEXT("worst_case"),
		Cases.IsValidIndex(Finding.WorstCase) ? Cases[Finding.WorstCase].Label : FString());
	Json->SetArrayField(TEXT("rect"), UiLayoutRect(Finding.Rect));
	switch (Finding.Kind)
	{
	case EFindingKind::Overlap:
		Json->SetField(TEXT("area"), UiLayoutNumber(Finding.Area));
		Json->SetField(TEXT("fraction"), UiLayoutNumber(Finding.Fraction, 3));
		break;
	case EFindingKind::Offscreen:
	case EFindingKind::DragHandleOffscreen:
	{
		const TSharedRef<FJsonObject> Overflow = MakeShared<FJsonObject>();
		Overflow->SetField(TEXT("left"), UiLayoutNumber(Finding.Overflow.Left));
		Overflow->SetField(TEXT("top"), UiLayoutNumber(Finding.Overflow.Top));
		Overflow->SetField(TEXT("right"), UiLayoutNumber(Finding.Overflow.Right));
		Overflow->SetField(TEXT("bottom"), UiLayoutNumber(Finding.Overflow.Bottom));
		Json->SetObjectField(TEXT("overflow"), Overflow);
		break;
	}
	case EFindingKind::ModelMismatch:
		Json->SetArrayField(TEXT("expected"), UiLayoutRect(Finding.Expected));
		Json->SetField(TEXT("delta"), UiLayoutNumber(Finding.Delta, 2));
		break;
	case EFindingKind::RootHitTestable:
		Json->SetStringField(TEXT("widget"), Finding.Widget.ToString());
		break;
	case EFindingKind::SharedWindowZ:
		Json->SetNumberField(TEXT("z"), Finding.ZOrder);
		break;
	case EFindingKind::ContentOverflow:
		Json->SetStringField(TEXT("text"), Finding.Text);
		Json->SetField(TEXT("shortfall"), UiLayoutNumber(Finding.Shortfall));
		break;
	}
	return Json;
}

TSharedRef<FJsonObject> AcUiLayoutCheck::ToJson(const FReport& Report)
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("op"), TEXT("layout_check"));
	Json->SetStringField(TEXT("layout"), SourceJsonName(Report.Options.Source));
	if (const FCase* Live = Report.Cases.FindByPredicate([](const FCase& Case) { return Case.bLive; }))
	{
		const TSharedRef<FJsonObject> LiveJson = MakeShared<FJsonObject>();
		LiveJson->SetArrayField(TEXT("viewport_px"), UiLayoutIntegers(Live->Pixels));
		LiveJson->SetArrayField(TEXT("viewport_units"), UiLayoutNumbers({Live->LayoutSize.X, Live->LayoutSize.Y}));
		LiveJson->SetField(TEXT("ui_scale"), UiLayoutNumber(Live->UiScale, 2));
		Json->SetObjectField(TEXT("live"), LiveJson);
	}
	else
	{
		Json->SetField(TEXT("live"), MakeShared<FJsonValueNull>());
	}
	TArray<TSharedPtr<FJsonValue>> Panels;
	TArray<TSharedPtr<FJsonValue>> Unmeasured;
	for (const FPanelInput& Input : Report.Inputs)
	{
		if (Input.UnmeasuredReason.IsEmpty())
		{
			Panels.Add(MakeShared<FJsonValueObject>(UiLayoutPanelToJson(Input, Report.Options.Source)));
			continue;
		}
		const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("id"), Input.Id.ToString());
		Entry->SetStringField(TEXT("reason"), Input.UnmeasuredReason);
		Unmeasured.Add(MakeShared<FJsonValueObject>(Entry));
	}
	Json->SetArrayField(TEXT("panels"), Panels);
	Json->SetArrayField(TEXT("unmeasured"), Unmeasured);
	TArray<TSharedPtr<FJsonValue>> Cases;
	for (int32 Index = 0; Index < Report.Cases.Num(); ++Index)
	{
		const FCase& Case = Report.Cases[Index];
		const TSharedRef<FJsonObject> CaseJson = MakeShared<FJsonObject>();
		CaseJson->SetStringField(TEXT("label"), Case.Label);
		CaseJson->SetArrayField(TEXT("pixels"), UiLayoutIntegers(Case.Pixels));
		CaseJson->SetField(TEXT("ui_scale"), UiLayoutNumber(Case.UiScale, 2));
		CaseJson->SetArrayField(TEXT("layout"), UiLayoutNumbers({Case.LayoutSize.X, Case.LayoutSize.Y}));
		CaseJson->SetBoolField(TEXT("live"), Case.bLive);
		CaseJson->SetNumberField(TEXT("finding_count"),
			Report.CaseFindingCounts.IsValidIndex(Index) ? Report.CaseFindingCounts[Index] : 0);
		Cases.Add(MakeShared<FJsonValueObject>(CaseJson));
	}
	Json->SetArrayField(TEXT("cases"), Cases);
	TArray<TSharedPtr<FJsonValue>> Findings;
	for (const FFinding& Finding : Report.Findings)
	{
		Findings.Add(MakeShared<FJsonValueObject>(UiLayoutFindingToJson(Finding, Report.Cases)));
	}
	Json->SetArrayField(TEXT("findings"), Findings);
	const TSharedRef<FJsonObject> Totals = MakeShared<FJsonObject>();
	Totals->SetNumberField(TEXT("error"), Report.ErrorCount);
	Totals->SetNumberField(TEXT("warning"), Report.WarningCount);
	Totals->SetNumberField(TEXT("info"), Report.InfoCount);
	Json->SetObjectField(TEXT("totals"), Totals);
	return Json;
}
