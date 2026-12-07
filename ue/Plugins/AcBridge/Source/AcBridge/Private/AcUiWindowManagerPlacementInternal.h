#pragma once

// ADR 0046 section 4's margin grid (the HUD panels' own places are AcUiHudZones.h), shared by default placement (AcUiWindowManagerPlacement.cpp) and
// docking (AcUiWindowManagerDocking.cpp), and the rule every placement keeps a frame on the viewport
// by (the canvas re-anchor in AcHudPanelLayout.cpp and the layout check's model of it). Layout units.

#include "CoreTypes.h"
#include "Math/Axis.h"
#include "Math/Box2D.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"

/** The shared margin grid, and one cascade step. */
inline constexpr double GAcUiZoneMargin = 24.0;
// A framed title bar is about 50 units tall; a 48-unit step leaves each earlier title legible.
inline constexpr double GAcUiCascadeStep = 48.0;
/** Cascade steps before the next window starts again at the zone's centre. */
inline constexpr int32 GAcUiCascadeSteps = 8;
/** Docking: the shortest a dock host shrinks to make room for a guest below it. */
inline constexpr double GAcUiDockHostMinHeight = 480.0;
/**
 * Docking: how far a fit may miss and still count. The layout viewport carries float noise (a
 * 2560x1440 screen at UI Scale 1.25 is 1535.99993 units wide, where 1920x1080 is 1536 exactly), so
 * an exact fit is compared with this slack.
 */
inline constexpr double GAcUiDockFitTolerance = 0.01;

/**
 * #1921: the near edge (top or left) of a frame at least as long as the viewport on Axis. Taller than
 * the viewport, its top stays on the viewport's top, so its title bar stays in reach for a drag (ADR
 * 0046: a window is always movable by its title bar), and it overflows the bottom; wider, it is centred
 * across, so the middle of its title bar stays in reach. Its size never changes (overlap is accepted,
 * #1856).
 */
inline double AcUiOversizedNearEdge(double ViewportExtent, double Extent, EAxis::Type Axis)
{
	return Axis == EAxis::Y ? 0.0 : (ViewportExtent - Extent) * 0.5;
}

/**
 * Where a saved centre anchor (normalized, as a drag records it) puts a frame of Size's centre in a
 * viewport: the frame kept inside the viewport on each axis it fits, else placed by
 * AcUiOversizedNearEdge. UAcHudPanel::ApplyViewportRelativeLayout places a window by it, and docking
 * and the layout check model that placement with it.
 */
inline FVector2D AcUiClampSavedCentre(const FVector2D& NormalizedAnchor, const FVector2D& ViewportSize,
	const FVector2D& Size)
{
	const auto Centre = [](double Anchor, double ViewportExtent, double Extent, EAxis::Type Axis)
	{
		if (Extent >= ViewportExtent)
		{
			return AcUiOversizedNearEdge(ViewportExtent, Extent, Axis) + Extent * 0.5;
		}
		return FMath::Clamp(Anchor * ViewportExtent, Extent * 0.5, ViewportExtent - Extent * 0.5);
	};
	return FVector2D(Centre(NormalizedAnchor.X, ViewportSize.X, Size.X, EAxis::X),
		Centre(NormalizedAnchor.Y, ViewportSize.Y, Size.Y, EAxis::Y));
}

/**
 * ADR 0046 P5-3: a HUD element's frame laid out at Layout, painted at Scale about its slot's alignment point
 * (normalized in the frame: the centre for a saved place, the zone's corner for a zoned one), so a zoned
 * element grows away from its corner and a placed one about its centre.
 */
inline FBox2D AcUiScaleAboutAlignment(const FBox2D& Layout, const FVector2D& Alignment, double Scale)
{
	const FVector2D Size = Layout.GetSize();
	const FVector2D Pivot = Layout.Min + Alignment * Size;
	return FBox2D(Pivot - Alignment * Size * Scale, Pivot + (FVector2D(1.0, 1.0) - Alignment) * Size * Scale);
}

/**
 * The least move that keeps Rect inside a viewport of ViewportSize on each axis it fits (a scaled element's
 * frame, ADR 0046 P5-3); on an axis it does not fit, its near edge goes where AcUiOversizedNearEdge puts it,
 * as a saved place does (AcUiClampSavedCentre).
 */
inline FVector2D AcUiKeepOnViewportShift(const FBox2D& Rect, const FVector2D& ViewportSize)
{
	const auto Shift = [](double Min, double Extent, double ViewportExtent, EAxis::Type Axis)
	{
		if (Extent >= ViewportExtent)
		{
			return AcUiOversizedNearEdge(ViewportExtent, Extent, Axis) - Min;
		}
		return FMath::Clamp(Min, 0.0, ViewportExtent - Extent) - Min;
	};
	const FVector2D Size = Rect.GetSize();
	return FVector2D(Shift(Rect.Min.X, Size.X, ViewportSize.X, EAxis::X), Shift(Rect.Min.Y, Size.Y, ViewportSize.Y, EAxis::Y));
}
