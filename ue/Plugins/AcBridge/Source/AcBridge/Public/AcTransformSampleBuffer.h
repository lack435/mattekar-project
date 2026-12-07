#pragma once

#include "CoreMinimal.h"

/** One client-authored transform observation and the local time it became visible to UE. */
struct FAcTransformSampleV1
{
	double TimeSeconds = 0.0;
	FTransform Transform = FTransform::Identity;
};

/**
 * Small timestamped snapshot buffer for character presentation. AC publishes bridge frames at up
 * to 100 Hz, but its object transforms advance at roughly 20-30 Hz. Rendering a short time behind
 * the newest observation lets UE interpolate between two authoritative poses instead of chasing a
 * piecewise-static target. This owns presentation only; it never predicts or feeds gameplay state.
 */
class ACBRIDGE_API FAcTransformSampleBufferV1
{
public:
	static constexpr int32 Capacity = 8;

	void Reset();
	void Reset(const FTransform& Transform, double TimeSeconds);
	void Push(const FTransform& Transform, double TimeSeconds);
	FTransform Sample(double TimeSeconds) const;
	int32 Num() const { return Samples.Num(); }
	/** The newest observation; false when empty. */
	bool TryGetNewest(FTransform& OutTransform) const;
	/**
	 * The transform that carries a point placed against the newest sample onto Drawn, the pose presented this frame
	 * (Sample of a time behind it): Newest^-1 * Drawn. A client-placed effect on the object (a particle census
	 * position, which is always the newest pose) then rides the drawn body instead of leading it. Identity when empty.
	 */
	FTransform NewestToDrawn(const FTransform& Drawn) const;

private:
	TArray<FAcTransformSampleV1, TInlineAllocator<Capacity>> Samples;
	double LastObservationTimeSeconds = 0.0;
};
