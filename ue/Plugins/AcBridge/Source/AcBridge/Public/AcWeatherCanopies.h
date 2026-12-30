#pragma once

#include "Containers/Array.h"
#include "Math/Box.h"
#include "Math/Transform.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcFoliageCanopy;
class UWorld;
struct FCollisionQueryParams;

/**
 * The tree canopies around a weather query. A plant's collision body is only its trunk core, so the
 * camera passes through its leaves; weather still treats the leaves as cover. Gather finds the trees
 * near a region by their trunk bodies on the WeatherBlocker channel and keeps each one's canopy
 * (UAcFoliageCanopy) and placement; Intersect tests a segment against them. The shelter test and the
 * rain drops use it beside their WeatherBlocker traces.
 */
class ACBRIDGE_API FAcWeatherCanopies
{
public:
	/** Farthest a canopy reaches horizontally from its trunk: Gather widens its search by this much. */
	static constexpr double MaxCanopyReachCm = 1500.0;

	/** Replaces the gathered canopies with those whose leaves overlap Region. */
	void Gather(const UWorld& World, const FBox& InRegion, const FCollisionQueryParams& Params);

	/** The earliest fraction of Start -> End inside a gathered canopy's leaves; false when none. */
	bool Intersect(const FVector& Start, const FVector& End, double& OutFraction) const;

	/**
	 * True when the last Gather's region holds Box's footprint, so Intersect sees every canopy along a segment
	 * over it (the region's height only bounds the search).
	 */
	bool HoldsFootprint(const FBox& Box) const
	{
		return Region.IsValid && Box.Min.X >= Region.Min.X && Box.Min.Y >= Region.Min.Y &&
			Box.Max.X <= Region.Max.X && Box.Max.Y <= Region.Max.Y;
	}

	/** The last Gather's region. */
	const FBox& GetRegion() const { return Region; }

	int32 Num() const { return Instances.Num(); }
	void Reset() { Instances.Reset(); Region = FBox(ForceInit); }

private:
	struct FInstance
	{
		FTransform Transform{FTransform::Identity};
		TWeakObjectPtr<const UAcFoliageCanopy> Canopy;
		FBox WorldBounds{ForceInit};
	};

	TArray<FInstance> Instances;
	FBox Region{ForceInit};
};
