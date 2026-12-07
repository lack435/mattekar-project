#include "AcTransformSampleBuffer.h"

namespace
{
	// Smooth at most one ordinary client-sim tick into a reported stationary interval.
	// Faster repeated source reports still share the first knot during ordinary movement.
	// A true transport gap retains the existing bounded catch-up interval.
	constexpr double LongGapSeconds = 0.20;
	constexpr double SeedIntervalSeconds = 0.05;

	bool TransformChanged(const FTransform& A, const FTransform& B)
	{
		return !A.GetLocation().Equals(B.GetLocation(), 0.01) ||
			!A.GetScale3D().Equals(B.GetScale3D(), 0.0001) ||
			!A.GetRotation().Equals(B.GetRotation(), 0.00001);
	}

	FTransform BlendTransform(const FTransform& A, const FTransform& B, double Alpha)
	{
		const float T = static_cast<float>(FMath::Clamp(Alpha, 0.0, 1.0));
		return FTransform(
			FQuat::Slerp(A.GetRotation(), B.GetRotation(), T).GetNormalized(),
			FMath::Lerp(A.GetLocation(), B.GetLocation(), T),
			FMath::Lerp(A.GetScale3D(), B.GetScale3D(), T));
	}
}

void FAcTransformSampleBufferV1::Reset()
{
	Samples.Reset();
	LastObservationTimeSeconds = 0.0;
}

void FAcTransformSampleBufferV1::Reset(const FTransform& Transform, double TimeSeconds)
{
	Samples.Reset();
	Samples.Add({TimeSeconds, Transform});
	LastObservationTimeSeconds = TimeSeconds;
}

void FAcTransformSampleBufferV1::Push(const FTransform& Transform, double TimeSeconds)
{
	if (Samples.IsEmpty())
	{
		Reset(Transform, TimeSeconds);
		return;
	}

	FAcTransformSampleV1& Last = Samples.Last();
	if (TimeSeconds <= LastObservationTimeSeconds)
	{
		return;
	}
	if (!TransformChanged(Last.Transform, Transform))
	{
		LastObservationTimeSeconds = TimeSeconds;
		return;
	}

	const FTransform Previous = Last.Transform;
	if (TimeSeconds - LastObservationTimeSeconds > LongGapSeconds)
	{
		Samples.Reset();
		Samples.Add({TimeSeconds - SeedIntervalSeconds, Previous});
	}
	else
	{
		const double HeldUntil = FMath::Min(LastObservationTimeSeconds, TimeSeconds - SeedIntervalSeconds);
		if (HeldUntil > Last.TimeSeconds)
		{
			Samples.Add({HeldUntil, Previous});
		}
	}
	Samples.Add({TimeSeconds, Transform});
	LastObservationTimeSeconds = TimeSeconds;
	if (Samples.Num() > Capacity)
	{
		Samples.RemoveAt(0, Samples.Num() - Capacity, EAllowShrinking::No);
	}
}

FTransform FAcTransformSampleBufferV1::Sample(double TimeSeconds) const
{
	if (Samples.IsEmpty())
	{
		return FTransform::Identity;
	}
	if (Samples.Num() == 1 || TimeSeconds <= Samples[0].TimeSeconds)
	{
		return Samples[0].Transform;
	}

	for (int32 Index = 1; Index < Samples.Num(); ++Index)
	{
		const FAcTransformSampleV1& Next = Samples[Index];
		if (TimeSeconds <= Next.TimeSeconds)
		{
			const FAcTransformSampleV1& Previous = Samples[Index - 1];
			const double Span = Next.TimeSeconds - Previous.TimeSeconds;
			const double Alpha = Span > UE_SMALL_NUMBER
				? (TimeSeconds - Previous.TimeSeconds) / Span : 1.0;
			return BlendTransform(Previous.Transform, Next.Transform, Alpha);
		}
	}
	return Samples.Last().Transform;
}

bool FAcTransformSampleBufferV1::TryGetNewest(FTransform& OutTransform) const
{
	if (Samples.IsEmpty())
	{
		return false;
	}
	OutTransform = Samples.Last().Transform;
	return true;
}

FTransform FAcTransformSampleBufferV1::NewestToDrawn(const FTransform& Drawn) const
{
	return Samples.IsEmpty() ? FTransform::Identity : Samples.Last().Transform.Inverse() * Drawn;
}
