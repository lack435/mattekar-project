#pragma once

#include "Math/Vector.h"
#include "Math/UnrealMathUtility.h"

namespace AcMineElbow
{
// In the shared 0125 frame, station runs down the (1,1) diagonal
// and depth across it. All dimensions are mesh-local centimetres.
// Soften a fold over a finite interval, keeping both tangents outside.
inline double RoundedMaximum(double A, double B, double Width)
{
	const double Span = FMath::Max(0., Width - FMath::Abs(A - B));
	return FMath::Max(A, B) + Span * Span / (4. * Width);
}

inline FVector BankPoint(double Station, double Height, bool bOuter, double Phase)
{
	// The wall flares from 230 to 267 at the spring, then returns to
	// 230 at the shoulder. Keep the flat tread and roof exposed.
	const double Rise = FMath::Min(Height, 210.) / 210.;
	const double Shoulder = FMath::Max(Height - 210., 0.) / 100.;
	const double Width = 230. + 36.67 * Rise - 36.38 * Shoulder;
	const double Across = FMath::Abs(Station);
	const double Ripple = FMath::Sin(Height * .052 + Station * .038 + Phase) +
		.55 * FMath::Sin(Height * .107 - Station * .081 - Phase);
	const double End = FMath::SmoothStep(0., 38., Height) * (1. - FMath::SmoothStep(246., 303., Height));
	double Depth = 0.;
	if (bOuter)
	{
		// A narrow diagonal cuts off the projecting corner. Round both
		// edges of that cut, staying just proud of the native silhouette.
		const double Cap = (302. + Width) * .5;
		const double Round = RoundedMaximum(Width + Across, Cap, 26. + 4. * Ripple);
		const double Cover = End * (1. - FMath::SmoothStep(48., 92., Across));
		Depth = Round + 2. - Cover * (11.5 + 1.85 * Ripple);
	}
	else
	{
		// Opposite bank: two long faces running from the mouths to a
		// recessed crease. Leave bare earth under the lantern mount.
		const double Tip = 75. + 22.5 * Rise - 50. * Shoulder;
		const double Mouth = (302. + Width) * .5;
		const double Slope = 1. - (Width - Tip) / Mouth;
		const double Face = Slope * RoundedMaximum(Station, -Station, 54.) - Tip;
		const double Round = RoundedMaximum(Face, Across - Width, 22.);
		const double Distance = FMath::Min(Across, FMath::Abs(Across - 275.));
		const double Cover = End * (1. - FMath::SmoothStep(22., 58., Distance));
		Depth = Round - 2. + Cover * (5. + 1.55 * Ripple);
	}
	return FVector(Station - Depth, Station + Depth, Height);
}
}
