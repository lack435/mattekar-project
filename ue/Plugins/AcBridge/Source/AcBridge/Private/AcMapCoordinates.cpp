#include "AcMapCoordinates.h"

static constexpr double MetersPerCoordinate = 240.0;

bool AcMapCoordinates::IsWithinContentExtent(double EastWest, double NorthSouth)
{
	return FMath::IsFinite(EastWest) && FMath::IsFinite(NorthSouth) &&
		EastWest >= ContentExtentMin && EastWest <= ContentExtentMax &&
		NorthSouth >= ContentExtentMin && NorthSouth <= ContentExtentMax;
}

bool AcMapCoordinates::ToNormalized(double EastWest, double NorthSouth, FVector2D& Out)
{
	if (!FMath::IsFinite(EastWest) || !FMath::IsFinite(NorthSouth))
	{
		return false;
	}
	const FVector2D Value((EastWest + CoordinateOrigin) / SignedWorldSpan,
		(NorthSouth + CoordinateOrigin) / SignedWorldSpan);
	if (Value.X < 0.0 || Value.X > 1.0 || Value.Y < 0.0 || Value.Y > 1.0)
	{
		return false;
	}
	Out = Value;
	return true;
}

bool AcMapCoordinates::FromNormalized(FVector2D Normalized, double& OutEastWest,
	double& OutNorthSouth)
{
	if (!FMath::IsFinite(Normalized.X) || !FMath::IsFinite(Normalized.Y) ||
		Normalized.X < 0.0 || Normalized.X > 1.0 ||
		Normalized.Y < 0.0 || Normalized.Y > 1.0)
	{
		return false;
	}
	OutEastWest = Normalized.X * SignedWorldSpan - CoordinateOrigin;
	OutNorthSouth = Normalized.Y * SignedWorldSpan - CoordinateOrigin;
	return true;
}

bool AcMapCoordinates::ToWorldMeters(double EastWest, double NorthSouth, double Altitude, FVector& Out)
{
	FVector2D Normalized = FVector2D::ZeroVector;
	if (!FMath::IsFinite(Altitude) || !ToNormalized(EastWest, NorthSouth, Normalized))
	{
		return false;
	}
	Out = FVector(Normalized.X * SignedWorldSpan * MetersPerCoordinate,
		Normalized.Y * SignedWorldSpan * MetersPerCoordinate, Altitude);
	return true;
}

bool AcMapCoordinates::FromLandblockLocal(uint32 LandblockWord, double LocalEastMeters,
	double LocalNorthMeters, FVector2D& OutNormalized, double& OutEastWest,
	double& OutNorthSouth)
{
	// Reproduce retail's own map-coordinate convention so the derived marker lands exactly where
	// retail's coordinate would (and shares the POIs' normalization). A landblock is 192 m of 8x8
	// 24 m cells; one map coordinate is 10 cells = 240 m, offset by 101.95. Calibrated against live
	// retail readouts: landblock 0xA9B4 local (142.4, 25.1) -> 33.8 E, 42.2 N; local (74.6, 30.2)
	// -> 33.6 E, 42.2 N. The result is normalized through ToNormalized, identical to retail coords.
	constexpr double LandblockMeters = 192.0;
	if (!FMath::IsFinite(LocalEastMeters) || !FMath::IsFinite(LocalNorthMeters))
	{
		return false;
	}
	// Exterior landblock indices are 0x00..0xFE (0xFF is reserved), and a landblock-local offset is
	// within the half-open [0, 192) m cell grid (192 belongs to the next landblock, matching the
	// streamer's convention). Reject anything outside so a malformed pose falls back to the retail
	// coordinate at the call site rather than resolving to a bogus world-edge position.
	const uint32 LandblockEastIndex = (LandblockWord >> 8) & 0xFFu;
	const uint32 LandblockNorthIndex = LandblockWord & 0xFFu;
	if (LandblockEastIndex > 254u || LandblockNorthIndex > 254u ||
		LocalEastMeters < 0.0 || LocalEastMeters >= LandblockMeters ||
		LocalNorthMeters < 0.0 || LocalNorthMeters >= LandblockMeters)
	{
		return false;
	}
	const double LandblockEast = static_cast<double>(LandblockEastIndex);
	const double LandblockNorth = static_cast<double>(LandblockNorthIndex);
	const double EastWest =
		(LandblockEast * LandblockMeters + LocalEastMeters) / MetersPerCoordinate - CoordinateOrigin;
	const double NorthSouth =
		(LandblockNorth * LandblockMeters + LocalNorthMeters) / MetersPerCoordinate - CoordinateOrigin;
	if (!ToNormalized(EastWest, NorthSouth, OutNormalized))
	{
		return false;
	}
	OutEastWest = EastWest;
	OutNorthSouth = NorthSouth;
	return true;
}

FString AcMapCoordinates::Format(double NorthSouth, double EastWest)
{
	return FString::Printf(TEXT("%.1f%c, %.1f%c"), FMath::Abs(NorthSouth), NorthSouth >= 0.0 ? 'N' : 'S',
		FMath::Abs(EastWest), EastWest >= 0.0 ? 'E' : 'W');
}
