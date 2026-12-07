#include "AcMapInteraction.h"

bool AcMapInteraction::ShouldYieldWheelToExternalPress(bool bMapOwnsPress,
	int32 PressedButtonCount)
{
	return !bMapOwnsPress && PressedButtonCount > 0;
}

bool AcMapInteraction::ShouldPlacePersonalMarker(bool bRightButton,
	bool bHaveCoordinate, double MovementSquared)
{
	return bRightButton && bHaveCoordinate && FMath::IsFinite(MovementSquared) &&
		MovementSquared <= 9.0;
}

FVector2D AcMapInteraction::AnchorWorldForScreen(double Zoom, FVector2D Center,
	FVector2D SurfaceSize, FVector2D AnchorScreen)
{
	const double World = WorldPixelsForZoomContinuous(Zoom);
	const FVector2D Origin(Center.X * World - SurfaceSize.X * 0.5,
		(1.0 - Center.Y) * World - SurfaceSize.Y * 0.5);
	return FVector2D((Origin.X + AnchorScreen.X) / World,
		1.0 - (Origin.Y + AnchorScreen.Y) / World);
}

FVector2D AcMapInteraction::SolveCenterForAnchor(double Zoom, FVector2D SurfaceSize,
	FVector2D AnchorWorld, FVector2D AnchorScreen)
{
	const double World = WorldPixelsForZoomContinuous(Zoom);
	// Inverse of AnchorWorldForScreen. Clamp to [0,1] exactly like SetCenterNormalized so
	// the animated view can never escape the world bounds near an edge.
	const double CenterX = AnchorWorld.X - (AnchorScreen.X - SurfaceSize.X * 0.5) / World;
	const double CenterY = AnchorWorld.Y + (AnchorScreen.Y - SurfaceSize.Y * 0.5) / World;
	return FVector2D(FMath::Clamp(CenterX, 0.0, 1.0), FMath::Clamp(CenterY, 0.0, 1.0));
}

double AcMapInteraction::EffectivePoiPixelSize(int32 ZoomLevel, bool bCluster)
{
	// Higher zoom-level numbers are the whole-world overview; lower numbers (toward
	// MinimumZoomLevel) are close/magnified detail. Interpolate across that range and
	// clamp both ends so a symbol is never smaller than the accepted overview size nor
	// larger than the detail cap.
	constexpr double DetailZoom = 0.0;
	constexpr double OverviewZoom = 6.0;
	const double T = FMath::Clamp(
		(OverviewZoom - static_cast<double>(ZoomLevel)) / (OverviewZoom - DetailZoom),
		0.0, 1.0);
	const double MinSize = bCluster ? 17.0 : 13.0;
	const double MaxSize = bCluster ? 27.0 : 21.0;
	return FMath::Lerp(MinSize, MaxSize, T);
}

double AcMapInteraction::PoiHitTestPixelRadius(int32 ZoomLevel)
{
	// Match the largest drawn symbol (a group's painted art) so the hoverable/clickable area equals
	// what the player sees, plus a few pixels of touch pad.
	return EffectivePoiPixelSize(ZoomLevel, true) * PoiArtScale * PoiArtInkShare * 0.5 + 2.0;
}

bool AcMapInteraction::CursorCenteredZoom(FVector2D OldCenter, int32 OldLevel,
	int32 NewLevel, FVector2D SurfaceSize, FVector2D Pointer,
	FVector2D& OutCenter)
{
	if (OldLevel < MinimumZoomLevel || OldLevel > MaximumZoomLevel ||
		NewLevel < MinimumZoomLevel || NewLevel > MaximumZoomLevel ||
		OldLevel == NewLevel || SurfaceSize.X <= 0.0 || SurfaceSize.Y <= 0.0 ||
		!FMath::IsFinite(OldCenter.X) || !FMath::IsFinite(OldCenter.Y) ||
		!FMath::IsFinite(Pointer.X) || !FMath::IsFinite(Pointer.Y))
	{
		return false;
	}
	const double OldWorld = WorldPixelsForZoom(OldLevel);
	auto AxisOrigin = [](double CenterPixels, double SurfacePixels)
	{
		return CenterPixels - SurfacePixels * 0.5;
	};
	const FVector2D OldOrigin(
		AxisOrigin(OldCenter.X * OldWorld, SurfaceSize.X),
		AxisOrigin((1.0 - OldCenter.Y) * OldWorld, SurfaceSize.Y));
	const FVector2D Anchor((OldOrigin.X + Pointer.X) / OldWorld,
		1.0 - (OldOrigin.Y + Pointer.Y) / OldWorld);
	const double NewWorld = WorldPixelsForZoom(NewLevel);
	FVector2D Result;
	Result.X = (Anchor.X * NewWorld - Pointer.X + SurfaceSize.X * 0.5) / NewWorld;
	Result.Y = 1.0 -
		((1.0 - Anchor.Y) * NewWorld - Pointer.Y + SurfaceSize.Y * 0.5) / NewWorld;
	if (!FMath::IsFinite(Result.X) || !FMath::IsFinite(Result.Y))
	{
		return false;
	}
	OutCenter = Result;
	return true;
}
