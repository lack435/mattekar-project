#pragma once

#include "Math/Vector2D.h"

class FSlateWindowElementList;
struct FGeometry;

/**
 * The world Map's player arrow (ADR 0026, #4917): a filled gold arrow on a dark halo, so it reads above whatever it
 * stands on -- a building, a town's symbol -- at every zoom.
 */
namespace AcMapPlayerArrow
{
	/** The halo's radius in local units: what a place name keeps clear of. */
	constexpr double HaloRadius = 13.0;

	/**
	 * Draws the arrow centred at Center (local units) on Layer to Layer + 2 and returns the last layer used. With no
	 * heading it is a diamond; Alpha fades it (a retained, approximate position).
	 */
	int32 Draw(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry, const FVector2D& Center,
		bool bHasHeading, float HeadingDegrees, float Alpha);
}
