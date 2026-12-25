#pragma once

#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"

/**
 * Retail VividTargetIndicator placement rules (re/offsets/selection-indicator.md), in one 2D
 * space whose origin is the top-left of the screen. Pure functions so the rules are testable
 * without a viewport.
 */
namespace AcSelectionIndicatorLayout
{
	/** Top-left position of each fixed-size corner marker. */
	struct FCorners
	{
		FVector2f TopLeft = FVector2f::ZeroVector;
		FVector2f TopRight = FVector2f::ZeroVector;
		FVector2f BottomLeft = FVector2f::ZeroVector;
		FVector2f BottomRight = FVector2f::ZeroVector;
	};

	/**
	 * Retail OnDraw: each marker sits just outside its corner of TargetRect and never nearer
	 * than Margin to the screen edge, so a target that is partly off-screen pins its markers
	 * to the edge and a tiny or distant target closes them into a square of touching markers.
	 */
	FCorners PlaceCorners(const FBox2f& TargetRect, const FVector2f& MarkerSize,
		const FVector2f& ScreenSize, float Margin);

	/**
	 * Unit direction from each marker toward the middle of the four, so the markers read as
	 * brackets closing on the target (retail draws them pointing straight up and down, which
	 * reads as an axis-aligned box). Order: top-left, top-right, bottom-left, bottom-right.
	 */
	void PointCornersInward(const FCorners& Corners, const FVector2f& MarkerSize,
		FVector2f (&OutDirections)[4]);

	/**
	 * Box the lock-on brackets close (#9506): the four markers' own box at 0, drawn in around the target at 1, and never
	 * so small that opposite brackets touch.
	 */
	FBox2f PlaceLockBrackets(const FCorners& Corners, const FVector2f& MarkerSize, float LockedOn);

	/**
	 * Center of the off-screen arrow: where the ray from the screen center along AngleDegrees
	 * (clockwise from screen-up) meets the screen border inset by Margin plus half the arrow.
	 * Retail snaps the ray to octant edges; this intersection is the continuous equivalent.
	 */
	FVector2f PlaceArrow(float AngleDegrees, const FVector2f& ArrowSize, const FVector2f& ScreenSize,
		float Margin);

	struct FRetailArrow
	{
		uint32 Image = 0;
		FVector2f TopLeft = FVector2f::ZeroVector;
	};

	/** Retail art enum and top-left in physical viewport pixels. */
	FRetailArrow PlaceRetailArrow(float AngleDegrees, const FVector2f& ArrowSize, const FVector2f& ScreenSize);

	/** Apply radar color to the DAT texel's encoded RGB channels, preserving coverage. */
	FColor TintRetailPixel(FColor Pixel, const FLinearColor& RadarTint);

	/**
	 * Retail SmartBox::GetObjectBoundingBox: the target's direction in the view plane, clockwise
	 * from screen-up in [0, 360). A target behind the viewer points straight right or left.
	 */
	float OffscreenAngleDegrees(double Right, double Up, double Forward);
}

/** Paint-time indicator placement in the overlay's local space. */
struct FAcSelectionIndicatorPlacement
{
	bool bOnScreen = false;
	FLinearColor Color = FLinearColor::White;
	/** Valid when bOnScreen. */
	AcSelectionIndicatorLayout::FCorners Corners;
	/** Valid when !bOnScreen. */
	FVector2f ArrowCenter = FVector2f::ZeroVector;
	float ArrowAngleDegrees = 0.0f;
	/** 0 selected, 1 locked on to with a gamepad; between while the markers change into brackets and back. */
	float LockedOn = 0.0f;
	/** Retail art and its positions are expressed in physical pixels, within the 3D view's box: its size here, and its
	 *  top-left corner on the viewport in ViewOrigin (#7206). */
	FVector2f PixelSize = FVector2f::ZeroVector;
	FVector2f ViewOrigin = FVector2f::ZeroVector;
	float PixelToLocal = 1.0f;
};
