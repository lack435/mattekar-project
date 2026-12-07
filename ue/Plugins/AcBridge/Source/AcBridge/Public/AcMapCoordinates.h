#pragma once

#include "CoreMinimal.h"

/** One shared conversion between retail signed map coordinates and AC world normalization. */
namespace AcMapCoordinates
{
	constexpr double SignedWorldSpan = 204.8;
	// Retail's map-coordinate origin: the signed coordinate at normalized 0 (the west/south edge).
	// Using retail's ~101.95 (not the symmetric 102.4 the 256-landblock tile grid would imply) is
	// what aligns coordinate-placed features -- player marker, POIs, cursor readout -- with the
	// terrain tiles, whose grid is anchored to absolute landblock/world position. This is the
	// CONTINUOUS runtime UI mapping, calibrated to live retail readouts. It is distinct from the
	// ACMP pack manifest's frozen data-extent metadata (coordinate_min=-101.9, coordinate_max=102.0,
	// grid_origin/step/bias -- retail's cell-quantized convention), which the runtime validates as a
	// contract but never uses for coordinate conversion; the two agree within retail's 0.1 display
	// quantization. This mapping accepts the padded [-101.95, 102.85] range; user-authored markers/
	// POIs belong inside the pack's -101.9..102.0 data extent (see marker/poi-format docs).
	constexpr double CoordinateOrigin = 101.95;

	// The ACMP pack's content extent (manifest coordinate_min/max). User-authored markers and POIs
	// must fall inside real map content -- a stricter bound than ToNormalized's padded accept range,
	// so a right-click at the padded map edge cannot persist a coordinate outside the shipped world.
	constexpr double ContentExtentMin = -101.9;
	constexpr double ContentExtentMax = 102.0;
	ACBRIDGE_API bool IsWithinContentExtent(double EastWest, double NorthSouth);

	ACBRIDGE_API bool ToNormalized(double EastWest, double NorthSouth, FVector2D& Out);
	ACBRIDGE_API bool FromNormalized(FVector2D Normalized, double& OutEastWest,
		double& OutNorthSouth);
	// Invert the map coordinates to absolute AC east/north metres, keeping altitude in metres.
	ACBRIDGE_API bool ToWorldMeters(double EastWest, double NorthSouth, double Altitude, FVector& Out);
	// Landblock word (0xXXYY) + landblock-local AC meters -> normalized map position and signed
	// map coordinates, in retail's convention (EW from the high byte, NS from the low byte). Lets
	// the marker follow the authoritative sub-cell pose instead of retail's cell-quantized map
	// readout. Returns false on non-finite input or a position outside the exterior world bounds.
	ACBRIDGE_API bool FromLandblockLocal(uint32 LandblockWord, double LocalEastMeters,
		double LocalNorthMeters, FVector2D& OutNormalized, double& OutEastWest,
		double& OutNorthSouth);
	/** "12.3N, 45.6E": a position as retail writes it, north-south first. */
	ACBRIDGE_API FString Format(double NorthSouth, double EastWest);
}
