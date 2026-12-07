#pragma once

#include "HAL/Platform.h"
#include "Misc/Optional.h"

/**
 * The character creator's appearance helpers (#2156), pure. A shade picks one palette of a palette set the way
 * the client does (PalSet::GetPaletteID: stop floor((N - 1e-6) * shade) of N), so a shade strip of N stops
 * shows exactly the stops the client can pick; a stop is asked for by its centre, (k + 0.5) / N, clear of the
 * float edges between stops.
 */
namespace AcPreWorldCreationAppearance
{
	/** The stop (0..StopCount-1) Shade picks; 0 with no stops. */
	int32 ShadeStop(float Shade, int32 StopCount);

	/** The shade that picks Stop: its centre, (Stop + 0.5) / StopCount; 0 with no stops. */
	float StopShade(int32 Stop, int32 StopCount);

	/** One arrow by stop: the shade of the next stop in Direction's sign, or unset at either end or with no stops. */
	TOptional<float> StepStop(float Shade, int32 StopCount, int32 Direction);

	/**
	 * False for the heritages whose face and clothes retail's appearance page hides (gmCGAppearancePage_Update:
	 * the Gear Knight, 6, and the two Olthoi, 12 and 13, have no nose, mouth or clothing choices).
	 */
	bool HasFaceAndClothing(uint32 HeritageKey);

	/**
	 * The Appearance page's Face framing for a heritage: the preview camera's distance and height above the setup
	 * origin. Retail moves its
	 * zoomed-in camera per heritage (gmCGAppearancePage_ZoomIn: 0.55 m off a human face at 1.65 m, 1.85 m off
	 * Olthoi 12's at 1.85 m, 3.05 m off Olthoi 13's at 2.75 m). Here the Gear Knight's helm sits in a larger frame
	 * and the Olthoi's head under its raised claws (12) or over its legs (13). Height is independent of culling bounds.
	 */
	float FaceFramingDistance(uint32 HeritageKey);
	float FaceFramingHeight(uint32 HeritageKey);
}
