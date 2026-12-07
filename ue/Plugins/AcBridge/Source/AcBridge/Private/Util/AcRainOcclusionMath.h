#pragma once

#include "CoreMinimal.h"

namespace AcRainOcclusionMath
{
	struct FProjection
	{
		FVector Origin;
		FVector Forward;
		FVector Right;
		FVector Down;

		FVector Project(const FVector& Position, double Extent) const
		{
			const FVector Delta = Position - Origin;
			return FVector(0.5 + FVector::DotProduct(Delta, Right) / Extent,
				0.5 + FVector::DotProduct(Delta, Down) / Extent,
				FVector::DotProduct(Delta, Forward));
		}
	};

	inline FProjection MakeProjection(const FVector& Center, const FVector& Velocity, double Distance)
	{
		FProjection Result;
		Result.Forward = Velocity.GetSafeNormal();
		if (Result.Forward.ContainsNaN() || Result.Forward.Z >= -0.1)
		{
			Result.Forward = FVector(0.0, 0.0, -1.0);
		}
		// Stable even at zero lateral wind; rain is always predominantly downward.
		Result.Right = FVector::CrossProduct(Result.Forward, FVector::YAxisVector).GetSafeNormal();
		Result.Down = FVector::CrossProduct(Result.Right, Result.Forward);
		Result.Origin = Center - Result.Forward * Distance;
		return Result;
	}
}
