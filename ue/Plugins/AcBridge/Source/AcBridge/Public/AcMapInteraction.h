#pragma once

#include "CoreMinimal.h"

/** Pure interaction math and press-origin policy for the ADR 0026 map surface. */
namespace AcMapInteraction
{
	/** Display edge of one 192 m landblock at the most detailed zoom level. */
	inline constexpr double TileDisplayPixels = 256.0;
	inline constexpr int32 MinimumZoomLevel = -2;
	inline constexpr int32 MaximumZoomLevel = 8;

	inline int32 TileLevelForZoom(int32 ZoomLevel)
	{
		return FMath::Clamp(ZoomLevel, 0, MaximumZoomLevel);
	}

	inline double TilePixelsForZoom(int32 ZoomLevel)
	{
		return TileDisplayPixels * static_cast<double>(
			1 << FMath::Clamp(-ZoomLevel, 0, -MinimumZoomLevel));
	}

	inline double WorldPixelsForZoom(int32 ZoomLevel)
	{
		const int32 TileLevel = TileLevelForZoom(ZoomLevel);
		return static_cast<double>(1 << (8 - TileLevel)) * TilePixelsForZoom(ZoomLevel);
	}

	/**
	 * Continuous form of WorldPixelsForZoom for a fractional (mid-animation) zoom.
	 * Every integer step doubles the world size, so the whole [-2, 8] range is the
	 * single smooth curve 256 * 2^(8 - z); it equals WorldPixelsForZoom at integers.
	 */
	inline double WorldPixelsForZoomContinuous(double ZoomLevel)
	{
		const double Clamped = FMath::Clamp(ZoomLevel,
			static_cast<double>(MinimumZoomLevel), static_cast<double>(MaximumZoomLevel));
		return TileDisplayPixels * FMath::Pow(2.0, 8.0 - Clamped);
	}

	// P7B visual ease is exponential (FInterpTo-style): each frame the visual view moves a
	// fraction clamp(dt * speed, 0, 1) of the remaining distance toward the target, giving a
	// fast start and a soft settle. FlyTo pans slower so the motion reads as a glide.
	inline constexpr double ZoomInterpSpeed = 9.0;
	inline constexpr double FlyToInterpSpeed = 5.0;
	// Base speed for the fly-to (click) zoom, before it is normalized by the jump distance.
	// Set above ZoomInterpSpeed so a click zoom is snappier than a per-level wheel zoom.
	inline constexpr double FlyToZoomSpeed = 15.0;
	// Snap-and-stop tolerances so the exponential tail does not animate imperceptibly.
	inline constexpr double ZoomSnapThreshold = 0.02;
	inline constexpr double CenterSnapThreshold = 0.0008;
	// Fly-to pan settles by on-screen pixel distance (not normalized), so the snap is tight
	// at every zoom -- a normalized tolerance would be hundreds of pixels when zoomed in.
	inline constexpr double CenterSnapPixels = 0.5;
	// Fraction of a fly-to pan covered before the zoom begins; the rest of the pan overlaps
	// the zoom (screen-space corrected). Here the zoom starts once 70% of the pan is done.
	inline constexpr double FlyToPanHandoff = 0.7;

	ACBRIDGE_API bool ShouldYieldWheelToExternalPress(bool bMapOwnsPress,
		int32 PressedButtonCount);
	ACBRIDGE_API bool CursorCenteredZoom(FVector2D OldCenter, int32 OldLevel,
		int32 NewLevel, FVector2D SurfaceSize, FVector2D Pointer,
		FVector2D& OutCenter);
	ACBRIDGE_API bool ShouldPlacePersonalMarker(bool bRightButton,
		bool bHaveCoordinate, double MovementSquared);

	/**
	 * The normalized world point that sits under AnchorScreen when the view is centered
	 * on Center at the given (possibly fractional) zoom. Y is north-up normalized.
	 */
	ACBRIDGE_API FVector2D AnchorWorldForScreen(double Zoom, FVector2D Center,
		FVector2D SurfaceSize, FVector2D AnchorScreen);

	/**
	 * Inverse of AnchorWorldForScreen: the clamped view center that keeps AnchorWorld
	 * under AnchorScreen at the given zoom. Driving the P7B ease through this keeps the
	 * cursor's world anchor fixed across the whole animation and lands exactly on the
	 * model target at the final zoom (no end snap).
	 */
	ACBRIDGE_API FVector2D SolveCenterForAnchor(double Zoom, FVector2D SurfaceSize,
		FVector2D AnchorWorld, FVector2D AnchorScreen);

	/**
	 * Bounded icon-size curve (device-independent pixels). Symbols grow from the
	 * overview toward detail zoom so they stay legible up close without dominating the
	 * overview. One value feeds drawing, hover radius, click hit testing, cluster
	 * separation, and focused-feature geometry so they can never disagree.
	 */
	ACBRIDGE_API double EffectivePoiPixelSize(int32 ZoomLevel, bool bCluster);

	/** The painted symbols (AcMapAtlas) are drawn this much larger than EffectivePoiPixelSize, in a square... */
	inline constexpr double PoiArtScale = 1.6;
	/** ...whose ink fills about this share of its side (the art keeps a margin). */
	inline constexpr double PoiArtInkShare = 0.9;

	/** Hover/click hit radius (pixels) matched to the largest drawn symbol plus a pad. */
	ACBRIDGE_API double PoiHitTestPixelRadius(int32 ZoomLevel);
}
