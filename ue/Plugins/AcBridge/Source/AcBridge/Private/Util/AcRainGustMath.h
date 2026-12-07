#pragma once

#include "CoreMinimal.h"
#include <cmath>
#include "Util/AcRainMath.h"
#include "AcWindField.ush"

namespace AcRainGustMath
{
	inline FVector Velocity(const FVector2D& Wind, const FVector& AbsolutePosition, float GameTime,
		const FVector2D& PhaseOffset = FVector2D::ZeroVector)
	{
		const double Strength = Wind.Size();
		if (!FMath::IsFinite(Strength) || Strength < 0.0001 ||
			AbsolutePosition.ContainsNaN() || !FMath::IsFinite(GameTime))
		{
			return FVector(0, 0, -AcRainMath::FallSpeed);
		}
		const FVector2D Direction = Wind / Strength;
		const float Along = AbsolutePosition.X * Direction.X + AbsolutePosition.Y * Direction.Y + PhaseOffset.X;
		const float Across = -AbsolutePosition.X * Direction.Y + AbsolutePosition.Y * Direction.X + PhaseOffset.Y;
		const float Scale = AcWindRainScale(Along, Across, GameTime, FMath::Min(Strength, 1.0));
		return FVector(AcRainMath::DriftSpeed(Wind.X) * Scale,
			AcRainMath::DriftSpeed(Wind.Y) * Scale, -AcRainMath::FallSpeed);
	}
}
