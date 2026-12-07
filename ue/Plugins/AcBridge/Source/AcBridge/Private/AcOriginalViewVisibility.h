#pragma once

#include "AcOriginalViewRaster.h"
#include "Containers/ArrayView.h"

namespace AcOriginalView
{
	using FPortalWindow = TArray<FVector2f>;

	bool IsPortalFacingCamera(uint16 Flags, double PlaneDistanceMeters, bool bAllowCoplanar);
	FPortalWindow MakeFullWindow();
	FPortalWindow ProjectPortalWindow(TConstArrayView<FVector> CameraRelativeOpening,
		const FMatrix44f& ViewProjection);
	FPortalWindow IntersectPortalWindows(FPortalWindow Window, const FPortalWindow& Aperture);
	bool IsPortalWindowContained(const FPortalWindow& Window, const FPortalWindow& Aperture);
	FPortalWindowRange AddPortalWindows(FFrame& Frame, TConstArrayView<FPortalWindow> Windows);
	bool IntersectsPortalWindows(const FFrame& Frame, FPortalWindowRange Windows,
		const FVector3f& CameraRelativeCenter, float Radius);
}
